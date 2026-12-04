#!/usr/bin/env python3
"""LUAp0rt R2 -- the N64 display path, decoupled (Claude Opus 5.5, 2026-12-03): R1's adapter edits
(n64_r1sched/tools/r1_n64_edits.py, sealed, run unchanged -- it applies V1_C10's and V1_C9's) plus R2's.

What R2 changes (evidence: n64_r2dc/R2_WORKING_NOTES.md). On the PS5 every emulated frame ends with a serial display
chain on the emulation thread while the render threads (placement C: CPUs 3-5) sit idle:
  1. the renderer's picture is copied into the presentation staging buffer (n64v_frame: 0.46 ms Native, 1.84 ms 2x);
  2. after the frame the staged picture is scaled into the display buffer and flipped (n64v_present: 0.48 / 0.55 ms).
R2 removes the copy (zero-copy hand-off) and moves the scale + flip to a present worker thread that overlaps the next
emulated frame. Nothing the game computes changes: the core, the RSP, the renderer, the VI and the sound are untouched;
only where and when the finished picture is written to the screen changes. The present decision rule (show a picture
only once the previous flip is done; newest wins) is R3's, unchanged.

  n64_vsched.c   R2's display path (n64v_r2_set / release / stop / stats): mode 0 = R1 exactly; N64_R2_ZC = zero-copy;
                 N64_R2_ASYNC = the present worker ("n64_present": priority 600 like the sound worker and the VI workers,
                 the creator's CPU mask = CPUs 0-2, stack from the N64 heap). No affinity request, no host thread touched.
  n64_softrdp.c  n64v_r2_release() before the renderer rewrites, reallocates or frees its output buffer (a picture not
                 yet shown is copied to the staging buffer first: the old copy, so the same picture is shown); the
                 benchmark phases A, C, R2, C, ... on R1's log windows (R1 keeps the placement mechanics and its refusal
                 latch; a refusal also turns R2's display path off: V1_C10's behaviour is the fallback)
  main.c         the present worker is joined first at exit
  n64_r2.h       (new file) the interface

INSERT-ONLY with /*<R2*/ ... /*R2>*/ markers (R1's, V1_C10's and V1_C9's keep theirs). --prove-r1 proves the R2 stage
minus R2's markers is R1's stage byte for byte (n64_r2.h = R2's one new file).
Usage: r2_n64_edits.py --stage DIR [--console] [--pc-thr SRC OUT] | --prove-r1 R1_DIR R2_DIR"""
import argparse, importlib.util, os, re, subprocess, sys

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
R1_SCRIPT = os.path.normpath(os.path.join(HERE, "..", "..", "n64_r1sched", "tools", "r1_n64_edits.py"))
_s = importlib.util.spec_from_file_location("r1_n64_edits", R1_SCRIPT)
R1 = importlib.util.module_from_spec(_s); _s.loader.exec_module(R1)
L, R = "/*<R2*/", "/*R2>*/"
MARKED = re.compile(re.escape(L) + r".*?" + re.escape(R), re.S)


def ins(anchor, text):
    return (anchor, L + text + R)


HEADER = r'''/* LUAp0rt R2 (Claude Opus 5.5, 2026-12-03; staged by n64_r2dc/tools/r2_n64_edits.py) -- EXPERIMENTAL.
 * The N64 display path, decoupled (n64_vsched.c). Mode 0 = R1 / V1_C10 exactly. Switched only at a log window, on the
 * emulation thread (n64_softrdp.c: the benchmark phases). GPL-2.0-or-later. */
#ifndef N64_R2_H
#define N64_R2_H
#include <stdint.h>

enum { N64_R2_ZC = 1u, N64_R2_ASYNC = 2u };          /* zero-copy hand-off; present on the worker thread */

struct n64v_r2_stats {
    uint64_t borrowed;                               /* pictures handed over without a copy (zero-copy) */
    uint64_t copied;                                 /* pictures copied to the staging buffer (as R1) */
    uint64_t rescued;                                /* borrowed pictures copied to staging because the renderer was about
                                                        to rewrite its buffer before they were shown */
    uint64_t releases;                               /* release calls from the renderer */
    uint64_t posted;                                 /* presents handed to the worker */
    uint64_t inline_runs;                            /* R2 presents run on the emulation thread (no worker) */
    uint64_t worker_runs;                            /* presents the worker ran */
    uint64_t worker_ticks;                           /* the worker's busy time */
    uint64_t waits;                                  /* times the emulation thread found the worker busy and waited */
    uint64_t wait_ticks;                             /* ... and how long */
    uint32_t worker;                                 /* 1 = the worker is running */
    uint32_t worker_failed;                          /* 1 = it could not be started (presents stay on the emulation thread) */
    uint32_t joined;                                 /* 1 = joined at stop */
    int32_t  prio_rc, prio;                          /* the worker's priority request and read-back */
};

int      n64v_r2_set(unsigned mode);                 /* the mode in effect afterwards (0 when no scheduled presentation) */
unsigned n64v_r2_mode(void);
void     n64v_r2_release(void);                      /* the renderer is about to rewrite / reallocate / free its output */
void     n64v_r2_stop(void);                         /* join the worker; mode 0 (main.c, first thing at exit) */
void     n64v_r2_get_stats(struct n64v_r2_stats *s);
#endif
'''

# ---------------------------------------------------------------- n64_vsched.c
VS_BLOCK = r'''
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
'''

VSCHED = [
    # n64v_frame: wait for the worker, then zero-copy keeps the pointer instead of the copy loop
    ins("    if (!src || !w || !h) return;\n",
        "    r2_wait_idle();                                  /* LUAp0rt R2: the worker is not reading the picture now */\n"),
    ins("    if (S.have_new) S.st.replaced++;\n",
        "    R2.src = (R2.mode & N64_R2_ZC) ? (const uint8_t *)src : 0; R2.pitch = pitch;   /* LUAp0rt R2: zero-copy */\n"
        "    if (R2.src) R2.st.borrowed++; else R2.st.copied++;\n"
        "    if (!R2.src)\n"),
    # n64v_present: R2's path when a mode is on (mode 0 runs R3's body below, unchanged)
    ins("void n64v_present(void)\n{\n",
        "    if (R2.mode) { r2_present(); return; }           /* LUAp0rt R2 */\n"),
    # the counters: never read while the worker writes them
    ins("void n64v_get_stats(struct n64v_stats *s) {", " r2_wait_idle(); "),
    ins("void n64v_window_reset(void) {", " r2_wait_idle(); "),
    # the block itself, after S (applied last: its text repeats some of the anchors above)
    ins("    struct n64v_stats st;\n} S;\n", VS_BLOCK),
]

# ---------------------------------------------------------------- n64_softrdp.c
SW_PHASES = r'''
/* ---- LUAp0rt R2 (staged by n64_r2dc/tools/r2_n64_edits.py): the benchmark phases ----
 * Console: A, C, R2, C, A, C, R2, ... on R1's log windows; a phase runs at least N64_R1_PHASE_S seconds (R1's rule).
 *   A  = V1_C10's placement, display path off       C  = R1's placement C, display path off
 *   R2 = placement C + the decoupled display path (zero-copy + present worker)
 * R1 keeps the placement mechanics: the request, the read-back and the refusal latch. A refusal stops R1 (placement A for
 * the session); R2 then turns the display path off and stops too, so the fallback is V1_C10's behaviour.
 * PC (only when asked): N64_R2_PHASE=a|c|r2|zc|as (fixed; zc = C + zero-copy only, as = C + present worker only) or
 * N64_R2_CYCLE=1 (a switch at every window, N64_SR_PERF_WINDOW frames, default 300). Without them R1 behaves as R1. */
#ifndef N64_R2_CYCLE
#define N64_R2_CYCLE 1
#endif
#include "n64_r2.h"
enum { R2P_A = 0, R2P_C = 1, R2P_R2 = 2, R2P_ZC = 3, R2P_AS = 4, R2P_N = 5 };
static const char *const r2_phname[R2P_N] = { "A", "C", "R2", "C+ZC", "C+AS" };
static const int r2_place_of[R2P_N] = { N64_R1_A, N64_R1_C, N64_R1_C, N64_R1_C, N64_R1_C };
static const unsigned r2_mode_of[R2P_N] = { 0u, 0u, N64_R2_ZC | N64_R2_ASYNC, N64_R2_ZC, N64_R2_ASYNC };
static const int r2_cycle[4] = { R2P_A, R2P_C, R2P_R2, R2P_C };
static struct {
    int on, cycle, fixed, phase, pos, stopped, started;
    unsigned mode;                                   /* the display-path mode in effect (as n64v_r2_set answered) */
    uint64_t t_phase;
    uint64_t ticks[R2P_N];
    uint32_t frames[R2P_N], switches;
    struct n64v_r2_stats last;
} r2w;
static const char *r2_mname(unsigned m)
{
    return m == (N64_R2_ZC | N64_R2_ASYNC) ? "zero-copy + present worker" : m == N64_R2_ZC ? "zero-copy"
         : m == N64_R2_ASYNC ? "present worker" : "off (R1)";
}
static void r2_apply(uint32_t frames)
{
    unsigned want = r2_mode_of[r2w.phase];
    r2w.mode = (unsigned)n64v_r2_set(want);
    printf("N64 R2: after frame %u: phase %s -- placement %s, display path %s%s\n", (unsigned)frames, r2_phname[r2w.phase],
           r1_pname[r2_place_of[r2w.phase]], r2_mname(r2w.mode), r2w.mode == want ? "" : " (NOT the phase's: not available here)");
}
static int r2_want(uint64_t now, uint32_t frames)    /* inside n64sr_r1_window: the placement R1 should apply */
{
    if (!r2w.started) { r2w.started = 1; r2w.t_phase = now; r2_apply(frames); }
    else if (r2w.cycle && now - r2w.t_phase >= r1w.phase_ticks) {
        r2w.pos = (r2w.pos + 1) % 4; r2w.phase = r2_cycle[r2w.pos]; r2w.t_phase = now; r2w.switches++;
        r2_apply(frames);
    }
    return r2_place_of[r2w.phase];
}
static void r2_lines(uint32_t frames, uint64_t dt)   /* inside n64sr_r1_window, after R1's lines for the same window */
{
    if (!r2w.on || !r2w.started) return;
    struct n64v_r2_stats v;
    n64v_r2_get_stats(&v);
    uint32_t nf = frames - r1w.from;
    r2w.ticks[r2w.phase] += dt; r2w.frames[r2w.phase] += nf;
    printf("N64 R2 PHASE: frames %u-%u phase %s (display path %s): pictures borrowed %llu, copied %llu, rescued %llu; presents "
           "on the worker %llu (busy %u us/frame), on the emulation thread %llu; emulation waited for the worker %llu time(s), "
           "%u us/frame\n", (unsigned)r1w.from + 1u, (unsigned)frames, r2_phname[r2w.phase], r2_mname(r2w.mode),
           (unsigned long long)(v.borrowed - r2w.last.borrowed), (unsigned long long)(v.copied - r2w.last.copied),
           (unsigned long long)(v.rescued - r2w.last.rescued), (unsigned long long)(v.worker_runs - r2w.last.worker_runs),
           r1_us(v.worker_ticks - r2w.last.worker_ticks, nf), (unsigned long long)(v.inline_runs - r2w.last.inline_runs),
           (unsigned long long)(v.waits - r2w.last.waits), r1_us(v.wait_ticks - r2w.last.wait_ticks, nf));
    r2w.last = v;
}
static void r2_refused(void)                         /* R1 latched A after a refusal: R2 falls back to V1_C10's path */
{
    if (!r2w.on || r2w.stopped) return;
    r2w.stopped = 1; r2w.phase = R2P_A; r2w.mode = (unsigned)n64v_r2_set(0u);
    printf("N64 R2: placement refused -- display path off and placement A (V1_C10's) for the rest of the session\n");
}
static void r2_open(void)                            /* inside r1_open, before R1 decides and prints */
{
    memset(&r2w, 0, sizeof r2w);
    r2w.on = 1; r2w.cycle = N64_R2_CYCLE; r2w.fixed = R2P_A;
#ifdef N64_SR_PC                                     /* PC tests: off unless asked (R1's env then works as in R1) */
    {
        const char *p = getenv("N64_R2_PHASE"), *c = getenv("N64_R2_CYCLE"), *w = getenv("N64_SR_PERF_WINDOW");
        r2w.cycle = c && atoi(c) == 1;
        r2w.fixed = !p ? R2P_A : !strcmp(p, "c") ? R2P_C : !strcmp(p, "r2") ? R2P_R2 : !strcmp(p, "zc") ? R2P_ZC
                  : !strcmp(p, "as") ? R2P_AS : R2P_A;
        r2w.on = p || r2w.cycle;
        if (r2w.on) { r1w.on = 1; r1w.pc_window = w ? (uint32_t)atoi(w) : 300u; r1w.phase_ticks = 0u; }
    }
#endif
    if (!r2w.on) return;
    r1w.cycle = 0; r1w.fixed = N64_R1_A;             /* R2 names the placement at every window */
    r2w.phase = r2w.cycle ? R2P_A : r2w.fixed;
    printf("N64 R2: %s; the display path is switched with the phase (zero-copy hand-off + present worker in R2)\n",
           r2w.cycle ? "benchmark phases A, C, R2, C, ... at R1's log windows" : r2_phname[r2w.fixed]);
}
static void r2_close(void)                           /* RomClosed, after R1's session line */
{
    if (!r2w.on) return;
    struct n64v_r2_stats v;
    n64v_r2_get_stats(&v);
    uint64_t hz = n64t_ticks_per_sec();
    printf("N64 R2 SESSION: phases A %u s / %u frames, C %u s / %u frames, R2 %u s / %u frames, C+ZC %u s / %u frames, C+AS %u s / "
           "%u frames; %u switch(es)%s; pictures borrowed %llu, copied %llu, rescued %llu; worker presents %llu, %s\n",
           hz ? (unsigned)(r2w.ticks[0] / hz) : 0u, (unsigned)r2w.frames[0], hz ? (unsigned)(r2w.ticks[1] / hz) : 0u,
           (unsigned)r2w.frames[1], hz ? (unsigned)(r2w.ticks[2] / hz) : 0u, (unsigned)r2w.frames[2],
           hz ? (unsigned)(r2w.ticks[3] / hz) : 0u, (unsigned)r2w.frames[3], hz ? (unsigned)(r2w.ticks[4] / hz) : 0u,
           (unsigned)r2w.frames[4], (unsigned)r2w.switches, r2w.stopped ? ", stopped by a refusal" : "",
           (unsigned long long)v.borrowed, (unsigned long long)v.copied, (unsigned long long)v.rescued,
           (unsigned long long)v.worker_runs, v.worker ? "worker running" : v.joined ? "worker joined"
           : v.worker_failed ? "worker never started (failed)" : "no worker");
    r2w.mode = (unsigned)n64v_r2_set(0u);
}
'''

ADAPTER = [
    # the phase controller, before n64sr_r1_window (it uses r1w and r1_pname / r1_us from R1's block)
    ins("(unsigned long long)s->mask[1], (unsigned long long)s->mask[2], (unsigned long long)n64t_flex_avail());\n}\n", SW_PHASES),
    ins("        r1_lines(frames, now - r1w.t_from, &s, &r1w.last);\n",
        "        r2_lines(frames, now - r1w.t_from);         /* LUAp0rt R2 */\n"),
    ins("    else want = r1w.fixed;\n",
        "    if (r2w.on && !r2w.stopped) want = r2_want(now, frames);   /* LUAp0rt R2: the phase names the placement */\n"),
    ins("        r1w.stopped = 1; r1w.t_phase = now;\n",
        "        r2_refused();                                /* LUAp0rt R2 */\n"),
    ins("        r1w.on = r1w.pc_window != 0u;\n    }\n#endif\n",
        "    r2_open();                                       /* LUAp0rt R2 */\n"),
    ins("    r1_close();                                      /* LUAp0rt R1 */\n/*R1>*/",
        "    r2_close();                                      /* LUAp0rt R2 */\n"),
    # the renderer's output buffer: let go of (or copy) a borrowed picture before it is rewritten / reallocated / freed
    ins("    free(g_rgba); g_rgba = NULL; g_rgba_cap = 0;\n",
        "    n64v_r2_release();                               /* LUAp0rt R2: before the 2x buffer is freed */\n"),
    ins("            uint32_t w = fb.width;\n",
        "            n64v_r2_release();                       /* LUAp0rt R2: before `out` is rewritten / reallocated */\n"),
    ins("        uint32_t w = g_out_w ? g_out_w : 640u * (s_scale == 2u ? 2u : 1u), h = g_out_h ? g_out_h : 480u * (s_scale == 2u ? 2u : 1u);\n",
        "        n64v_r2_release();                           /* LUAp0rt R2: before the black frame is written */\n"),
]

MAIN = [
    ins('#include "n64_vsched.h"\n', '#include "n64_r2.h"                                /* LUAp0rt R2 */\n'),
    ins("finish:\n    ext->step = 1020;\n",
        "    n64v_r2_stop();                                  /* LUAp0rt R2: the present worker is joined first */\n"),
]


def apply(path, edits, tag):
    s = open(path, encoding="utf-8").read()
    for old, new in edits:
        n = s.count(old)
        if n != 1:
            sys.exit(f"FAIL: {tag} {os.path.basename(path)}: expected 1 match, found {n}: {old[:80]!r}")
        s = s.replace(old, old + new)
    open(path, "w", encoding="utf-8", newline="\n").write(s)
    print(f"  {tag} {os.path.basename(path)}: {len(edits)} insertion(s)")
    return len(edits)


def prove_r1(r1_dir, r2_dir):
    """The R2 stage minus R2's markers = R1's stage, file for file, byte for byte (+ n64_r2.h)."""
    bad = k = 0; files = set()
    for f in sorted(os.listdir(r2_dir)):
        p = os.path.join(r2_dir, f)
        if not os.path.isfile(p): continue
        files.add(f); o = os.path.join(r1_dir, f)
        s = open(p, "rb").read().decode("utf-8", "surrogateescape")
        if f == "n64_r2.h":
            ok = s == HEADER and not os.path.exists(o); bad += 0 if ok else 1
            print(f"  {'ok  ' if ok else 'FAIL'}  {f}: new"); continue
        if not os.path.isfile(o): print(f"  FAIL  {f}: not in R1's stage"); bad += 1; continue
        m = len(MARKED.findall(s)); k += m
        st = MARKED.sub("", s)
        same = st.encode("utf-8", "surrogateescape") == open(o, "rb").read() and L not in st and R not in st
        if m or not same:
            print(f"  {'ok  ' if same else 'FAIL'}  {f}: {m} R2 insertion(s); minus them = R1's {'byte for byte' if same else 'DIFFERS'}")
        bad += 0 if same else 1
    for f in sorted(os.listdir(r1_dir)):
        if os.path.isfile(os.path.join(r1_dir, f)) and f not in files: print(f"  FAIL  {f}: missing from the R2 stage"); bad += 1
    print(f"R2 N64 INSERT-ONLY PROOF (vs R1): {len(files)} file(s), {k} R2 insertion(s): {'PASS' if not bad and k else 'FAIL'}")
    return 1 if bad or not k else 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--stage"); ap.add_argument("--console", action="store_true"); ap.add_argument("--pc-thr", nargs=2)
    ap.add_argument("--prove-r1", nargs=2)
    a = ap.parse_args()
    if a.prove_r1: return prove_r1(*a.prove_r1)
    if not a.stage: sys.exit("nothing to do")
    cmd = [sys.executable, "-B", R1_SCRIPT, "--stage", a.stage]          # R1's sequence, unchanged (its own output)
    if a.console: cmd.append("--console")
    if a.pc_thr: cmd += ["--pc-thr"] + list(a.pc_thr)
    r = subprocess.run(cmd, capture_output=True, text=True)
    sys.stdout.write(r.stdout); sys.stdout.write(r.stderr)
    if r.returncode != 0: sys.exit("FAIL: R1's edits")
    n = 0
    n += apply(os.path.join(a.stage, "n64_vsched.c"), VSCHED, "R2-VS")
    n += apply(os.path.join(a.stage, "n64_softrdp.c"), ADAPTER, "R2-SW")
    n += apply(os.path.join(a.stage, "main.c"), MAIN, "R2-MAIN")
    hp = os.path.join(a.stage, "n64_r2.h")
    if os.path.exists(hp): sys.exit("FAIL: n64_r2.h already exists in the stage")
    open(hp, "w", encoding="utf-8", newline="\n").write(HEADER)
    print("  R2-HDR n64_r2.h: new file")
    print(f"R2 N64 edits: {n} applied")


if __name__ == "__main__":
    sys.exit(main())
