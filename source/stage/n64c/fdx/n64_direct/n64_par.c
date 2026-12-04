/* N64 R2/R3 (EXPERIMENTAL, Claude 2026-11-27) -- the angrylion renderer's worker pool, replacing parallel_al.c.
 *
 * Same API as mupen64plus-video-angrylion/parallel_al.h (parallel_alinit / parallel_run / parallel_num_workers /
 * parallel_close); linked before libpn64.a, so the archive's parallel_al.o -- and with it libretro-common's rthreads and
 * eventcount, whose Linux build parks threads with the Linux futex syscall, a different call on the PS5's kernel -- is
 * never part of the image. Built only on n64_thr.h: console scePthread mutex/condvar (n64_thr.c), PC POSIX threads.
 *
 * Every parallel_run() is a generation: the caller publishes the task, bumps the generation, runs lane 0 itself and
 * waits for the other lanes. A lane spins briefly for the next generation, then blocks on the condition variable. The
 * generation is bumped under the mutex and the waits re-check under it: no wake-up can be lost.
 *
 * R3: the core restarts the renderer (n64video_close + n64video_init) during start-up -- three times in R2 Session G,
 * each time stopping and creating the workers anew. Now parallel_close() only parks the pool: a later parallel_alinit()
 * with the same lane count reuses the running workers, and the workers are stopped and joined once, by n64p_shutdown()
 * (main.c, after n64g_unload). Worker stacks come from the N64 heap when the platform allows (n64t_stack_alloc).
 * If a worker thread cannot be started, the pool keeps the lanes that did start (at worst 1 = the calling thread).
 * Workers never print. GPL-2.0-or-later. */
#include <stdint.h>
#include <string.h>
#include "n64_thr.h"

#ifndef N64_PAR_SPIN
#define N64_PAR_SPIN 4000u                          /* pause iterations before a wait blocks (a few microseconds) */
#endif

void parallel_alinit(uint32_t num);
void parallel_run(void task(uint32_t));
uint32_t parallel_num_workers(void);
void parallel_close(void);

static struct {
    void (*task)(uint32_t);
    uint32_t lanes;                                 /* lanes of the running pool (1 = no workers) */
    int live;                                       /* workers exist (running or parked) */
    int quit;
    unsigned gen;                                   /* written under mtx; read lock-free (acquire) by spinning lanes */
    unsigned remaining;                             /* workers still busy in this generation (atomic) */
    unsigned sleepers;                              /* workers blocked on cv_work (under mtx) */
    int caller_sleeping;                            /* the caller blocked on cv_done (under mtx) */
    n64t_mutex mtx;
    n64t_cond cv_work, cv_done;
    n64t_thread th[N64_AL_MAX_WORKERS];
    void *stack[N64_AL_MAX_WORKERS];
    uint32_t ids[N64_AL_MAX_WORKERS];
    struct n64p_stats st;
} P;

static inline void cpu_pause(void) { __asm__ __volatile__("pause" ::: "memory"); }
/* S1 SCHED BEGIN */
#include <stdio.h>
uint32_t n64p_sched_mode;                           /* set by main.c from the request (bits 13-14); 0 = R4 */
static uint64_t s1_t_post;                         /* ticks when the current batch was posted (before the gen release) */
static uint64_t s1_main_th, s1_main_mask;          /* PIN: the main thread and its inherited mask, restored at shutdown */
static int s1_main_pinned;
/* M3 DEFAULT BEGIN */
#ifndef N64_M3_DEFAULT
#define N64_M3_DEFAULT 0
#endif
#if N64_M3_DEFAULT
/* N64 M3: the hardware-proven S1 mode 3 as the default, hardened (tools/m3_apply.py has the rules). */
struct n64p_sched_result n64p_sched;               /* the last outcome: tests and the log */
static uint64_t m3_lane_mask[N64_AL_MAX_WORKERS];  /* each lane's own mask, read before it is pinned (for the undo) */
uint32_t n64p_sched_mode_from_request(uint32_t req_flags)
{
    static const uint32_t map[4] = { 3u, 0u, 2u, 1u };   /* bits 13-14: 0 = M3 default, 1 = M0, 2 = M2, 3 = M1 */
    return map[(req_flags >> 13) & 3u];
}
const char *n64p_sched_name(uint32_t mode)
{
    static const char *nm[4] = { "M0 (R4: inherited mask and priority)", "M1 pin only (diagnostic)", "M2 priority only",
                                 "M3 pin + priority (default)" };
    return nm[mode & 3u];
}
static void s1_apply_sched(void)
{
    uint64_t self = n64t_self(), mask = 0;
    int mp = -1, prio_ok = 0, pin_ok = 0, old[N64_AL_MAX_WORKERS];
    uint32_t i, cores[64], n = 0, mode = n64p_sched_mode & 3u, set = 0, done = 0, eff;
    memset(&n64p_sched, 0, sizeof n64p_sched);
    n64p_sched.requested = mode;
    if (!mode) { printf("N64 SCHED: %s -- nothing changed\n", n64p_sched_name(0)); return; }
    if (P.lanes <= 1u) { printf("N64 SCHED: %s requested, one lane -- nothing to schedule\n", n64p_sched_name(mode)); return; }
    if (!self || n64t_get_affinity(self, &mask) != 0 || !mask || n64t_get_priority(self, &mp) != 0 || mp < 256 || mp > 767) {
        printf("N64 SCHED: %s requested: the main thread's mask 0x%llx / priority %d is unreadable or out of range -- left as R4 (M0)\n",
               n64p_sched_name(mode), (unsigned long long)mask, mp);
        return;
    }
    for (i = 0; i < 64; i++) if (mask >> i & 1u) cores[n++] = i;
    printf("N64 SCHED: %s requested: main thread mask 0x%llx (%u cores), priority %d, %u lanes\n", n64p_sched_name(mode),
           (unsigned long long)mask, (unsigned)n, mp, (unsigned)P.lanes);
    if (mode & 2u) {                                 /* PRIO first: pinning without it was measured slower (S1 M1) */
        int wp = mp - 100;
        if (wp < 256) printf("N64 SCHED: PRIO skipped: main priority %d leaves no step above it\n", mp);
        else {
            prio_ok = 1;
            for (i = 1; i < P.lanes; i++) {
                int r;
                if (n64t_get_priority(P.th[i].h, &old[i]) != 0) {
                    printf("N64 SCHED: PRIO lane %u: its priority is unreadable -- not changed\n", (unsigned)i); prio_ok = 0; break; }
                r = n64t_set_priority_h(P.th[i].h, wp);
                printf("N64 SCHED: PRIO lane %u %d -> %d rc 0x%x\n", (unsigned)i, old[i], wp, (unsigned)r);
                if (r != 0) { prio_ok = 0; break; }
                set = i;
            }
            if (!prio_ok)
                for (i = 1; i <= set; i++)
                    printf("N64 SCHED: PRIO undone: lane %u back to %d rc 0x%x\n", (unsigned)i, old[i],
                           (unsigned)n64t_set_priority_h(P.th[i].h, old[i]));
        }
    }
    if (mode & 1u) {
        if ((mode & 2u) && !prio_ok) printf("N64 SCHED: PIN skipped: the priority step did not hold (pinning alone was measured slower)\n");
        else if (n != P.lanes) printf("N64 SCHED: PIN skipped: %u core(s) in the inherited mask for %u threads -- pinning only in the validated topology (one core per thread)\n",
                                      (unsigned)n, (unsigned)P.lanes);
        else {
            int r;
            pin_ok = 1;
            for (i = 1; i < P.lanes; i++)
                if (n64t_get_affinity(P.th[i].h, &m3_lane_mask[i]) != 0 || !m3_lane_mask[i]) {
                    printf("N64 SCHED: PIN skipped: lane %u's mask is unreadable\n", (unsigned)i); pin_ok = 0; break; }
            if (pin_ok) {
                r = n64t_set_affinity(self, 1ull << cores[0]);
                printf("N64 SCHED: PIN main thread -> core %u (0x%llx) rc 0x%x\n", (unsigned)cores[0], 1ull << cores[0], (unsigned)r);
                if (r != 0) pin_ok = 0;
                else {
                    s1_main_th = self; s1_main_mask = mask; s1_main_pinned = 1;
                    for (i = 1; i < P.lanes; i++) {
                        r = n64t_set_affinity(P.th[i].h, 1ull << cores[i]);
                        printf("N64 SCHED: PIN lane %u -> core %u (0x%llx) rc 0x%x\n", (unsigned)i, (unsigned)cores[i], 1ull << cores[i], (unsigned)r);
                        if (r != 0) { pin_ok = 0; break; }
                        done = i;
                    }
                }
                if (!pin_ok) {
                    for (i = 1; i <= done; i++)
                        printf("N64 SCHED: PIN undone: lane %u back to 0x%llx rc 0x%x\n", (unsigned)i, (unsigned long long)m3_lane_mask[i],
                               (unsigned)n64t_set_affinity(P.th[i].h, m3_lane_mask[i]));
                    if (s1_main_pinned) {
                        r = n64t_set_affinity(self, mask);
                        printf("N64 SCHED: PIN undone: main thread back to 0x%llx rc 0x%x%s\n", (unsigned long long)mask, (unsigned)r,
                               r ? " -- the shutdown restore will try again" : "");
                        if (r == 0) s1_main_pinned = 0;
                    }
                }
            }
        }
    }
    eff = (pin_ok ? 1u : 0u) | (prio_ok ? 2u : 0u);
    n64p_sched.effective = eff; n64p_sched.prio = prio_ok; n64p_sched.pin = pin_ok;
    printf("N64 SCHED: result %s%s\n", n64p_sched_name(eff), eff != mode ? " -- fell back from the requested mode" : "");
    n64t_sched_note("main thread (M3)", self);
    for (i = 1; i < P.lanes; i++) n64t_sched_note("n64_rdp (M3)", P.th[i].h);
}
#else
/* M3 DEFAULT END */
static void s1_apply_sched(void)
{
    static const char *nm[4] = { "R4 (inherited mask and priority)", "PIN", "PRIO", "PIN+PRIO" };
    uint64_t self = n64t_self(), mask = 0; int mp = -1;
    uint32_t i, cores[64], n = 0;
    if (!n64p_sched_mode) return;
    if (!self || n64t_get_affinity(self, &mask) != 0 || !mask) { printf("N64 SCHED: mode %u %s: the main thread's mask is unreadable -- left as R4\n", (unsigned)n64p_sched_mode, nm[n64p_sched_mode & 3u]); return; }
    (void)n64t_get_priority(self, &mp);
    for (i = 0; i < 64; i++) if (mask >> i & 1u) cores[n++] = i;
    printf("N64 SCHED: mode %u %s: main thread mask 0x%llx (%u cores), priority %d, %u lanes\n", (unsigned)n64p_sched_mode,
           nm[n64p_sched_mode & 3u], (unsigned long long)mask, (unsigned)n, mp, (unsigned)P.lanes);
    if (n64p_sched_mode & 1u) {
        if (n < 2u) printf("N64 SCHED: PIN skipped: only %u core(s) in the mask\n", (unsigned)n);
        else {
            int r = n64t_set_affinity(self, 1ull << cores[0]);
            if (r == 0) { s1_main_th = self; s1_main_mask = mask; s1_main_pinned = 1; }
            printf("N64 SCHED: PIN main thread -> core %u (0x%llx) rc 0x%x\n", (unsigned)cores[0], 1ull << cores[0], (unsigned)r);
            for (i = 1; i < P.lanes; i++) {
                uint32_t c = cores[1u + (i - 1u) % (n - 1u)];
                r = n64t_set_affinity(P.th[i].h, 1ull << c);
                printf("N64 SCHED: PIN lane %u -> core %u (0x%llx) rc 0x%x\n", (unsigned)i, (unsigned)c, 1ull << c, (unsigned)r);
            }
        }
    }
    if (n64p_sched_mode & 2u) {
        if (mp <= 0) printf("N64 SCHED: PRIO skipped: the main thread's priority is unreadable\n");
        else {
            int wp = mp - 100 < 256 ? 256 : mp - 100;
            for (i = 1; i < P.lanes; i++) printf("N64 SCHED: PRIO lane %u -> %d rc 0x%x\n", (unsigned)i, wp, (unsigned)n64t_set_priority_h(P.th[i].h, wp));
        }
    }
    n64t_sched_note("main thread (S1)", self);
    for (i = 1; i < P.lanes; i++) n64t_sched_note("n64_rdp (S1)", P.th[i].h);
}
/* M3 DEFAULT BEGIN */
#endif
/* M3 DEFAULT END */
/* S1 SCHED END */

static void *worker(void *arg)
{
    uint32_t id = *(const uint32_t *)arg;
    unsigned seen = 0u, g = 0u;                   /* workers are only created right after the pool state is zeroed (gen 0) */
    for (;;) {
        unsigned i;
        for (i = 0; i < N64_PAR_SPIN; i++) {
            g = __atomic_load_n(&P.gen, __ATOMIC_ACQUIRE);
            if (g != seen) break;
            cpu_pause();
        }
        if (g == seen) {
            n64t_mutex_lock(&P.mtx);
            while ((g = __atomic_load_n(&P.gen, __ATOMIC_ACQUIRE)) == seen) {
                P.sleepers++; P.st.sleeps++;
                n64t_cond_wait(&P.cv_work, &P.mtx);
                P.sleepers--;
            }
            n64t_mutex_unlock(&P.mtx);
        }
        seen = g;
        if (__atomic_load_n(&P.quit, __ATOMIC_ACQUIRE)) break;
        {
            uint64_t t0 = n64t_ticks();
/* S1 SCHED BEGIN */
            __atomic_add_fetch(&P.st.start_lat[id], t0 - s1_t_post, __ATOMIC_RELAXED);   /* posted before the gen release we acquired */
/* S1 SCHED END */
            P.task(id);
            __atomic_add_fetch(&P.st.busy[id], n64t_ticks() - t0, __ATOMIC_RELAXED);
        }
        if (__atomic_sub_fetch(&P.remaining, 1u, __ATOMIC_ACQ_REL) == 0u) {
            n64t_mutex_lock(&P.mtx);
            if (P.caller_sleeping) n64t_cond_signal(&P.cv_done);
            n64t_mutex_unlock(&P.mtx);
        }
    }
    return 0;
}

static void pool_start(uint32_t num)
{
    uint32_t i;
    P.lanes = 1u;
/* M3 DEFAULT BEGIN */
#if N64_M3_DEFAULT
    memset(&n64p_sched, 0, sizeof n64p_sched);    /* every pool start reports afresh (also with one lane, no call) */
    n64p_sched.requested = n64p_sched_mode & 3u;
#endif
/* M3 DEFAULT END */
    if (num <= 1u) return;
    if (!n64t_ready()) { P.st.threads_failed = num - 1u; return; }
    if (n64t_mutex_init(&P.mtx) != 0) { P.st.threads_failed = num - 1u; return; }
    if (n64t_cond_init(&P.cv_work) != 0) { n64t_mutex_destroy(&P.mtx); P.st.threads_failed = num - 1u; return; }
    if (n64t_cond_init(&P.cv_done) != 0) { n64t_cond_destroy(&P.cv_work); n64t_mutex_destroy(&P.mtx); P.st.threads_failed = num - 1u; return; }
    P.live = 1; P.quit = 0; P.st.pool_starts++;
    for (i = 0; i < num; i++) P.ids[i] = i;
    for (i = 1; i < num; i++) {
        uint32_t bytes = 0;
        P.stack[i] = n64t_stack_alloc(&bytes);
        if (n64t_thread_create_stack(&P.th[i], worker, &P.ids[i], "n64_rdp", P.stack[i], bytes) != 0) {
            n64t_stack_free(P.stack[i]); P.stack[i] = 0;
            P.st.threads_failed = num - i; break;
        }
        if (P.stack[i]) P.st.heap_stacks++;
        P.st.started++;
        P.lanes = i + 1u;
    }
/* S1 SCHED BEGIN */
    s1_apply_sched();
/* S1 SCHED END */
}

void parallel_alinit(uint32_t num)
{
    if (num == 0u) num = 1u;                         /* no automatic count here: the glue asks for a number */
    if (num > N64_AL_MAX_WORKERS) num = N64_AL_MAX_WORKERS;
    if (P.live && P.st.requested == num) {           /* R3: the renderer restarted -- keep the parked workers */
        P.st.pool_reuses++;
        return;
    }
    if (P.live) n64p_shutdown();                     /* a different lane count: stop the old pool first */
    {
        struct n64p_stats keep = P.st;               /* session totals survive a resize */
        memset(&P, 0, sizeof P);
        P.st.pool_starts = keep.pool_starts; P.st.pool_reuses = keep.pool_reuses;
        P.st.started = keep.started; P.st.joined = keep.joined; P.st.heap_stacks = keep.heap_stacks;
    }
    P.st.requested = num;
    pool_start(num);
    P.st.lanes = P.lanes;
}

void parallel_run(void task(uint32_t))
{
    uint64_t t0;
    unsigned i;
    P.st.runs++;
    if (P.lanes <= 1u) {
        t0 = n64t_ticks(); task(0); P.st.busy[0] += n64t_ticks() - t0;
        return;
    }
    P.task = task;
    __atomic_store_n(&P.remaining, P.lanes - 1u, __ATOMIC_RELEASE);
    n64t_mutex_lock(&P.mtx);
/* S1 SCHED BEGIN */
    s1_t_post = n64t_ticks();
/* S1 SCHED END */
    __atomic_store_n(&P.gen, P.gen + 1u, __ATOMIC_RELEASE);
    if (P.sleepers) n64t_cond_broadcast(&P.cv_work);
    n64t_mutex_unlock(&P.mtx);
    t0 = n64t_ticks(); task(0);
    {
        uint64_t t1 = n64t_ticks();
        P.st.busy[0] += t1 - t0;
        for (i = 0; i < N64_PAR_SPIN; i++) {
            if (__atomic_load_n(&P.remaining, __ATOMIC_ACQUIRE) == 0u) break;
            cpu_pause();
        }
        if (__atomic_load_n(&P.remaining, __ATOMIC_ACQUIRE) != 0u) {
            n64t_mutex_lock(&P.mtx);
            while (__atomic_load_n(&P.remaining, __ATOMIC_ACQUIRE) != 0u) {
                P.caller_sleeping = 1;
                n64t_cond_wait(&P.cv_done, &P.mtx);
                P.caller_sleeping = 0;
            }
            n64t_mutex_unlock(&P.mtx);
        }
        P.st.caller_wait += n64t_ticks() - t1;
    }
}

uint32_t parallel_num_workers(void) { return P.lanes ? P.lanes : 1u; }

/* R3: the renderer closing (also at its restarts) only parks the pool; n64p_shutdown() ends it */
void parallel_close(void) { }

void n64p_shutdown(void)
{
    uint32_t i, lanes = P.lanes;
    if (!P.live) { P.lanes = 1u; return; }
    n64t_mutex_lock(&P.mtx);
    __atomic_store_n(&P.quit, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&P.gen, P.gen + 1u, __ATOMIC_RELEASE);
    n64t_cond_broadcast(&P.cv_work);
    n64t_mutex_unlock(&P.mtx);
    for (i = 1; i < lanes; i++) {
        if (n64t_thread_join(P.th[i]) == 0) { P.st.joined++; n64t_stack_free(P.stack[i]); }   /* free only after the join */
        P.stack[i] = 0;
    }
    n64t_cond_destroy(&P.cv_done); n64t_cond_destroy(&P.cv_work); n64t_mutex_destroy(&P.mtx);
    P.live = 0; P.lanes = 1u;
/* S1 SCHED BEGIN */
/* M3 DEFAULT BEGIN */
#if N64_M3_DEFAULT
    if (s1_main_pinned) {                            /* the main thread is the host's: give its mask back, verified */
        uint64_t now = 0;
        int r = n64t_set_affinity(s1_main_th, s1_main_mask), g = n64t_get_affinity(s1_main_th, &now), tries = 1;
        if (r != 0 || g != 0 || now != s1_main_mask) {
            r = n64t_set_affinity(s1_main_th, s1_main_mask); g = n64t_get_affinity(s1_main_th, &now); tries = 2; }
        n64p_sched.restored = (r == 0 && g == 0 && now == s1_main_mask) ? 1 : -1;
        printf("N64 SCHED: main thread mask restored to 0x%llx rc 0x%x, read back 0x%llx (%d attempt%s) -> %s\n",
               (unsigned long long)s1_main_mask, (unsigned)r, (unsigned long long)now, tries, tries > 1 ? "s" : "",
               n64p_sched.restored == 1 ? "VERIFIED" : "NOT VERIFIED");
        n64t_sched_note("main thread (M3, restored)", s1_main_th);
        s1_main_pinned = 0;
    }
#else
/* M3 DEFAULT END */
    if (s1_main_pinned) {                            /* the main thread is the host's: give its mask back */
        int r = n64t_set_affinity(s1_main_th, s1_main_mask);
        printf("N64 SCHED: main thread mask restored to 0x%llx rc 0x%x\n", (unsigned long long)s1_main_mask, (unsigned)r);
        n64t_sched_note("main thread (S1, restored)", s1_main_th);
        s1_main_pinned = 0;
    }
/* M3 DEFAULT BEGIN */
#endif
/* M3 DEFAULT END */
/* S1 SCHED END */
}

void n64p_get_stats(struct n64p_stats *s)
{
    *s = P.st;
    for (uint32_t i = 0; i < N64_AL_MAX_WORKERS; i++) s->busy[i] = __atomic_load_n(&P.st.busy[i], __ATOMIC_RELAXED);
/* S1 SCHED BEGIN */
    for (uint32_t i = 0; i < N64_AL_MAX_WORKERS; i++) s->start_lat[i] = __atomic_load_n(&P.st.start_lat[i], __ATOMIC_RELAXED);
/* S1 SCHED END */
}
