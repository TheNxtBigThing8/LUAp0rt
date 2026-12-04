/* N64 R3 (EXPERIMENTAL, Claude 2026-11-27) -- presentation scheduling (n64_vsched.h).
 *
 * R2 presented through the shared runtime's plat_video_present: queue the flip, then block on the flip event until the
 * vblank -- every emulated frame. Super Mario 64 draws at 30 fps on a 60 Hz VI, so its frames alternate light and heavy;
 * a heavy frame past 16.7 ms then lost the rest of a refresh (R2 Session G: 7.5-10.7 ms per frame in that wait, and
 * frames 12,601-14,400 showed emulation -2.0 ms, present +2.0 ms, wall unchanged).
 *
 * Here the emulation loop never waits for the display:
 *   - the core's picture is copied to a staging buffer when it is delivered (n64v_frame);
 *   - after the emulated frame (n64v_present) the newest picture is blitted and flipped ONLY if the previous flip has
 *     completed (flip status, read without waiting); otherwise it stays staged and the next frame tries again, and a
 *     newer picture replaces it (counted). So at most one flip is ever queued: the buffer being drawn is never the one
 *     on screen or the one queued -- no tearing -- and pictures are never submitted faster than the display shows them;
 *   - what keeps the GAME at the right speed is the audio clock (n64_aq.c: the emulation waits when the audio ring is
 *     full), not the display. N64 VI frames (60.0/s at full speed) and the game's own drawn frames (counted separately
 *     in the log: RSP graphics tasks) keep their emulated timing; presentation only decides which picture is shown.
 * GPL-2.0-or-later. */
#include <stdint.h>
#include <string.h>
#include "n64_vsched.h"

static struct {
    const struct n64v_ops *ops;
    uint8_t *staging; size_t staging_bytes;
    unsigned w, h; size_t pitch;
    int have_new;                                    /* a staged picture not yet shown */
    int back;                                        /* framebuffer to draw next */
    uint64_t arg_submitted, completed0, last_submit, pending_since;
    int64_t last_arg_done;
    struct n64v_stats st;
} S;
/*<R2*/
/* ---- LUAp0rt R2 (staged by n64_r2dc/tools/r2_n64_edits.py): the display path, decoupled ----
 * Mode 0 = R1 / V1_C10 exactly: n64v_frame copies the picture to the staging buffer, n64v_present (above, unchanged)
 * shows it on the emulation thread after the frame. R2's switches (n64v_r2_set, at a log window, emulation thread):
 *   N64_R2_ZC     zero-copy: n64v_frame keeps a pointer to the renderer's output buffer instead of copying it. The
 *                 renderer calls n64v_r2_release() before it rewrites, reallocates or frees that buffer; a picture not
 *                 yet shown is then copied to the staging buffer (the copy R1 always makes, so the same picture is
 *                 shown), counted as rescued. A shown picture is simply let go.
 *   N64_R2_ASYNC  the present (flip status read, blit into the display buffer, flip) runs on one worker thread and
 *                 overlaps the next emulated frame. The emulation thread waits for the worker (normally idle long
 *                 before) ahead of anything the worker reads: the next picture, the renderer's buffer, the counters,
 *                 a mode change, the stop. At most one present is in flight; the decision rule is R3's (above).
 * If the worker cannot be started the presents stay on the emulation thread (logged; mode keeps ZC only). */
#include "n64_r2.h"
#include "n64_thr.h"
int printf(const char *fmt, ...);
#ifndef N64_R2_PRES_PRIO
#define N64_R2_PRES_PRIO 600                         /* = N64AQ_PRIO and the VI workers: the adapter's worker value */
#endif
static struct {
    unsigned mode;
    const uint8_t *src; size_t pitch;                /* the borrowed picture (zero-copy); 0 = the staging buffer */
    int quit, job, emu_waiting;
    n64t_mutex mtx; n64t_cond cv_job, cv_idle;
    n64t_thread th; void *stack; uint32_t stack_bytes;
    struct n64v_r2_stats st;
} R2;

static void r2_wait_idle(void)                       /* emulation thread: the worker is not reading S / R2 afterwards */
{
    if (!R2.st.worker) return;
    n64t_mutex_lock(&R2.mtx);
    if (R2.job) {
        uint64_t t0 = n64t_ticks();
        R2.st.waits++;
        R2.emu_waiting = 1;
        while (R2.job) n64t_cond_wait(&R2.cv_idle, &R2.mtx);
        R2.emu_waiting = 0;
        R2.st.wait_ticks += n64t_ticks() - t0;
    }
    n64t_mutex_unlock(&R2.mtx);
}

static void r2_rescue(void)                          /* the worker is idle: a borrowed, unshown picture -> staging */
{
    if (R2.src && S.have_new && S.staging) {
        size_t row = (size_t)S.w * 4u;
        for (unsigned y = 0; y < S.h; y++) memcpy(S.staging + (size_t)y * row, R2.src + (size_t)y * R2.pitch, row);
        S.pitch = row;
        R2.st.rescued++;
    }
    R2.src = 0;
}

/* R3's n64v_present, reading the borrowed picture when there is one. Runs on the worker (ASYNC) or the emulation thread. */
static void r2_present_body(void)
{
    uint64_t done = 0, now;
    int64_t prev = 0;
    if (!S.ops || !S.have_new) return;
    const uint8_t *src = R2.src ? R2.src : S.staging;
    size_t pitch = R2.src ? R2.pitch : S.pitch;
    now = S.ops->ticks();
    if (S.ops->status(&done, &prev) == 0) { S.st.flips_done = done - S.completed0; S.last_arg_done = prev; }
    if (S.arg_submitted && (uint64_t)S.last_arg_done != S.arg_submitted) {   /* the previous flip is still queued */
        S.st.waits_pending++;
        if (!S.pending_since) S.pending_since = now;
        else if (now - S.pending_since > S.ops->ticks_per_sec / 4u) { S.st.stuck++; S.pending_since = now; }
        return;
    }
    S.pending_since = 0;
    S.ops->blit(S.ops->fb(S.back), src, S.w, S.h, pitch);
    if (S.ops->submit(S.back, S.arg_submitted + 1u) != 0) { S.st.submit_fail++; return; }   /* keep it, retry */
    S.arg_submitted++;
    if (S.last_submit) {
        uint64_t gap = now - S.last_submit;
        if (gap > S.st.max_gap) S.st.max_gap = gap;
        if (gap > S.ops->ticks_per_sec / 30u) S.st.gaps_over_2v++;
    }
    S.last_submit = now;
    S.back ^= 1; S.have_new = 0; S.st.presented++;
}

static void *r2_worker(void *arg)
{
    (void)arg;
    n64t_mutex_lock(&R2.mtx);
    for (;;) {
        while (!R2.job && !R2.quit) n64t_cond_wait(&R2.cv_job, &R2.mtx);
        if (!R2.job) break;                          /* quit, nothing pending */
        n64t_mutex_unlock(&R2.mtx);
        uint64_t t0 = n64t_ticks();
        r2_present_body();
        uint64_t t1 = n64t_ticks();
        n64t_mutex_lock(&R2.mtx);
        R2.st.worker_ticks += t1 - t0; R2.st.worker_runs++;
        R2.job = 0;
        if (R2.emu_waiting) n64t_cond_signal(&R2.cv_idle);
    }
    n64t_mutex_unlock(&R2.mtx);
    return 0;
}

static void r2_start(void)                           /* once per session, on the first ASYNC request */
{
    if (!n64t_ready() || n64t_mutex_init(&R2.mtx) != 0) { R2.st.worker_failed = 1; return; }
    if (n64t_cond_init(&R2.cv_job) != 0) { n64t_mutex_destroy(&R2.mtx); R2.st.worker_failed = 1; return; }
    if (n64t_cond_init(&R2.cv_idle) != 0) { n64t_cond_destroy(&R2.cv_job); n64t_mutex_destroy(&R2.mtx); R2.st.worker_failed = 1; return; }
    R2.quit = 0; R2.job = 0; R2.emu_waiting = 0;
    R2.stack_bytes = 0; R2.stack = n64t_stack_alloc(&R2.stack_bytes);
    if (n64t_thread_create_stack(&R2.th, r2_worker, 0, "n64_present", R2.stack, R2.stack_bytes) != 0) {
        n64t_cond_destroy(&R2.cv_idle); n64t_cond_destroy(&R2.cv_job); n64t_mutex_destroy(&R2.mtx);
        n64t_stack_free(R2.stack); R2.stack = 0; R2.st.worker_failed = 1;
        printf("N64 R2 DISPLAY: the present worker could not be started -- presents stay on the emulation thread\n");
        return;
    }
    R2.st.worker = 1;
    R2.st.prio_rc = n64t_set_priority_h(R2.th.h, N64_R2_PRES_PRIO);
    { int p = -1; R2.st.prio = n64t_get_priority(R2.th.h, &p) == 0 ? p : -1; }
    {
        uint64_t m = 0; int mr = n64t_get_affinity(R2.th.h, &m);
        printf("N64 R2 DISPLAY: present worker started: priority %d requested (rc %d), %d read back; CPU mask 0x%llx (rc %d, the "
               "creator's -- no affinity request); stack %s, %u B\n", N64_R2_PRES_PRIO, (int)R2.st.prio_rc, (int)R2.st.prio,
               (unsigned long long)m, mr, R2.stack ? "N64 heap" : "system", (unsigned)(R2.stack ? R2.stack_bytes : 0u));
    }
}

static void r2_present(void)                         /* n64v_present when R2's mode is not 0 */
{
    r2_wait_idle();
    if (!(R2.mode & N64_R2_ASYNC) || !R2.st.worker) { r2_present_body(); R2.st.inline_runs++; return; }
    if (!S.ops || !S.have_new) return;
    n64t_mutex_lock(&R2.mtx);
    R2.job = 1; R2.st.posted++;
    n64t_cond_signal(&R2.cv_job);
    n64t_mutex_unlock(&R2.mtx);
}

int n64v_r2_set(unsigned mode)
{
    r2_wait_idle();
    mode &= N64_R2_ZC | N64_R2_ASYNC;
    if (!S.ops) { r2_rescue(); R2.mode = 0; return 0; }   /* no scheduled presentation: R2 has nothing to change */
    if (!(mode & N64_R2_ZC)) r2_rescue();               /* leaving zero-copy: an unshown picture goes to staging */
    if ((mode & N64_R2_ASYNC) && !R2.st.worker && !R2.st.worker_failed) r2_start();
    if (!R2.st.worker) mode &= ~(unsigned)N64_R2_ASYNC;
    R2.mode = mode;
    return (int)mode;
}
unsigned n64v_r2_mode(void) { return R2.mode; }
void n64v_r2_release(void) { r2_wait_idle(); R2.st.releases++; r2_rescue(); }
void n64v_r2_get_stats(struct n64v_r2_stats *s) { r2_wait_idle(); *s = R2.st; }
void n64v_r2_stop(void)
{
    if (R2.st.worker) {
        n64t_mutex_lock(&R2.mtx);
        R2.quit = 1;                                 /* a pending present runs first, then the worker ends */
        n64t_cond_signal(&R2.cv_job);
        n64t_mutex_unlock(&R2.mtx);
        if (n64t_thread_join(R2.th) == 0) { R2.st.joined = 1; n64t_stack_free(R2.stack); R2.stack = 0; }
        n64t_cond_destroy(&R2.cv_idle); n64t_cond_destroy(&R2.cv_job); n64t_mutex_destroy(&R2.mtx);
        R2.st.worker = 0;
    }
    r2_rescue();
    if (R2.mode || R2.st.posted || R2.st.borrowed || R2.st.inline_runs)
        printf("N64 R2 DISPLAY: stopped: pictures borrowed %llu, copied %llu, rescued %llu; presents on the worker %llu, on the "
               "emulation thread %llu; emulation waited for the worker %llu time(s); worker %s\n",
               (unsigned long long)R2.st.borrowed, (unsigned long long)R2.st.copied, (unsigned long long)R2.st.rescued,
               (unsigned long long)R2.st.worker_runs, (unsigned long long)R2.st.inline_runs, (unsigned long long)R2.st.waits,
               R2.st.joined ? "joined" : R2.st.worker_failed ? "never started (failed)" : R2.st.posted ? "NOT JOINED" : "not used");
    R2.mode = 0;
}
/*R2>*/
int n64v_start(const struct n64v_ops *ops, void *staging, size_t staging_bytes)
{
    uint64_t c = 0; int64_t a = 0;
    memset(&S, 0, sizeof S);
    if (!ops || !staging || !staging_bytes) return -1;
    S.ops = ops; S.staging = (uint8_t *)staging; S.staging_bytes = staging_bytes;
    if (ops->status(&c, &a) != 0) return -1;
    S.completed0 = c; S.last_arg_done = a;
    S.arg_submitted = (uint64_t)(a > 0 ? a : 0);     /* flip arguments continue from whatever the display last showed */
    return 0;
}

void n64v_frame(const void *src, unsigned w, unsigned h, size_t pitch)
{
    size_t row = (size_t)w * 4u;
    if (!src || !w || !h) return;
/*<R2*/    r2_wait_idle();                                  /* LUAp0rt R2: the worker is not reading the picture now */
/*R2>*/    if (row * h > S.staging_bytes) { S.st.oversize++; return; }   /* R4: counted (the log shows it); never copied */
    if (S.have_new) S.st.replaced++;
/*<R2*/    R2.src = (R2.mode & N64_R2_ZC) ? (const uint8_t *)src : 0; R2.pitch = pitch;   /* LUAp0rt R2: zero-copy */
    if (R2.src) R2.st.borrowed++; else R2.st.copied++;
    if (!R2.src)
/*R2>*/    for (unsigned y = 0; y < h; y++) memcpy(S.staging + (size_t)y * row, (const uint8_t *)src + (size_t)y * pitch, row);
    S.w = w; S.h = h; S.pitch = row; S.have_new = 1;
    S.st.frames_in++;
}

void n64v_present(void)
{
/*<R2*/    if (R2.mode) { r2_present(); return; }           /* LUAp0rt R2 */
/*R2>*/    uint64_t done = 0, now;
    int64_t last = 0;
    if (!S.ops || !S.have_new) return;
    now = S.ops->ticks();
    if (S.ops->status(&done, &last) == 0) { S.st.flips_done = done - S.completed0; S.last_arg_done = last; }
    if (S.arg_submitted && (uint64_t)S.last_arg_done != S.arg_submitted) {   /* the previous flip is still queued */
        S.st.waits_pending++;
        if (!S.pending_since) S.pending_since = now;
        else if (now - S.pending_since > S.ops->ticks_per_sec / 4u) { S.st.stuck++; S.pending_since = now; }
        return;
    }
    S.pending_since = 0;
    S.ops->blit(S.ops->fb(S.back), S.staging, S.w, S.h, S.pitch);
    if (S.ops->submit(S.back, S.arg_submitted + 1u) != 0) { S.st.submit_fail++; return; }   /* keep it staged, retry */
    S.arg_submitted++;
    if (S.last_submit) {
        uint64_t gap = now - S.last_submit;
        if (gap > S.st.max_gap) S.st.max_gap = gap;
        if (gap > S.ops->ticks_per_sec / 30u) S.st.gaps_over_2v++;
    }
    S.last_submit = now;
    S.back ^= 1; S.have_new = 0; S.st.presented++;
}

void n64v_get_stats(struct n64v_stats *s) {/*<R2*/ r2_wait_idle(); /*R2>*/ *s = S.st; }
void n64v_window_reset(void) {/*<R2*/ r2_wait_idle(); /*R2>*/ S.st.max_gap = 0; }
