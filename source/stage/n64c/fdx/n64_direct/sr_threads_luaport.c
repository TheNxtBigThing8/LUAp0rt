/* LUAp0rt V1_C5 (Claude Opus 5.5, 2026-11-30) -- SoftRDP's platform layer on the LUAp0rt N64 thread service.
 *
 * Implements src/core/sr_threads.h (the render pool and the VI pool) and src/core/sr_async.h (the one executor thread)
 * on n64_thr.h: console scePthread threads, mutexes and condition variables (n64_thr.c), POSIX on the PC
 * (tools/n64_thr_host.c). It replaces upstream's sr_threads_posix.c / sr_threads_win32.c / sr_threads_vi.c / sr_async.c,
 * which are not compiled: their pthread calls do not exist in the console image.
 *
 * Semantics kept from the headers:
 *   - sr_threads_run: fn(ctx, id, count) for every id in [0, count); id 0 runs on the caller; returns when all are
 *     done. Release/acquire: the generation is published and the completion counted under the pool mutex.
 *   - init is idempotent; count clamped to [1, SR_THREADS_MAX]; a worker that cannot start leaves the pool smaller
 *     (at worst 1 = the caller alone); shutdown joins every worker and leaves the pool re-initialisable.
 *   - sr_async: a bounded FIFO (8 jobs) with one executor thread; submit blocks while full, wait covers every
 *     submission, destroy waits, stops and joins. Without a thread (none could be created) the job runs inline.
 * Worker stacks come from the N64 heap when the platform allows (n64t_stack_alloc), as the angrylion pool's did.
 * Threads that render get the priority step the hardware-proven N64 M3 policy gives its render lanes (100 above the
 * creating thread), when the priority is readable; otherwise they keep the inherited one. No thread is pinned.
 * Workers never print. GPL-2.0-or-later (LUAp0rt N64 integration). */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "n64_thr.h"
#include "core/sr_threads.h"
#include "core/sr_async.h"
/*<C9*/#include <stdio.h>
/*C9>*/#ifdef N64_SR_TRACE
#include <stdio.h>
#endif

#ifndef N64_SR_SPIN
#define N64_SR_SPIN 4000u                          /* pause iterations before a worker blocks (a few microseconds) */
#endif
#ifndef N64_SR_ASYNC_LANES
#define N64_SR_ASYNC_LANES 2u                      /* the executor's lanes (V1_C5P); the emulation thread gets all */
#endif
#ifndef N64_SR_PRIO_STEP
#define N64_SR_PRIO_STEP 100                       /* the M3 render-lane step (lower number = more urgent) */
#endif

static inline void cpu_pause(void) { __asm__ __volatile__("pause" ::: "memory"); }
/*<R1*/
/* ---- LUAp0rt R1 (staged by n64_r1sched/tools/r1_n64_edits.py): SoftRDP's render-thread placement ----
 * The CPU policy (AFF2R3 HW1, first PS5, 2026-12-03): CPUs 0-2 are the existing runtime's (the emulation thread's mask
 * is the home of every render thread); CPUs 3 and 4 the primary worker CPUs; CPU 5 secondary (placement C only); CPUs 6
 * and 7 are never requested. */
#define R1_CPU_HOME_MAX 0x07u
#define R1_CPU_3 0x08u
#define R1_CPU_4 0x10u
#define R1_CPU_5 0x20u
#define R1_CPU_WORKER (R1_CPU_3 | R1_CPU_4 | R1_CPU_5)
#define R1_CPU_NEVER 0xC0u
_Static_assert(R1_CPU_WORKER == 0x38u && R1_CPU_NEVER == 0xC0u, "R1: the AFF2R3 CPU policy");
_Static_assert((R1_CPU_WORKER & R1_CPU_NEVER) == 0u && (R1_CPU_WORKER & R1_CPU_HOME_MAX) == 0u, "R1: CPU sets overlap");
static int r1_spin;                                /* B / C: lane 0 on the executor spins for lanes 1-2; lane 2 spins too */
static int r1_lanes3;                              /* C: the executor renders with 3 lanes */
static sr_async *r1_exec;                          /* the executor (one at a time in LUAp0rt) */
static struct {
    uint64_t busy[3], wake[3], runs[3];
    uint64_t exec_job, exec_jobs;
    uint64_t lane0[2], batches[2], wait[2];
    uint64_t done, waited;
    uint64_t sync, syncs;
} r1c;                                             /* counters only (relaxed atomics); nothing reads them to decide */
static inline void r1_add(uint64_t *c, uint64_t v) { __atomic_fetch_add(c, v, __ATOMIC_RELAXED); }
/*<R2F*//* ---- LUAp0rt R2F (staged by n64_r2f/tools/r2f_edits.py): render lane 3 ----
 * The render pool has a 4th lane (N64_RDP_LANES 4). Lane 3 is created like lanes 1-2 and keeps its creator's CPU mask
 * (the runtime's CPUs 0-2): R2F never requests an affinity, and D is refused if lane 3's read-back mask leaves CPUs 0-2.
 * It asks ONE priority, N64_R2F_L3_PRIO, read back (instead of the M3 step). Only phase D / DX renders on 4 lanes
 * (r2f_lanes4, set by the emulation thread with the executor drained, like R1's r1_lanes3); otherwise every caller
 * keeps R2's lane count and lane 3 stays parked. */
#ifndef N64_R2F_L3_PRIO
#define N64_R2F_L3_PRIO 650
#endif
_Static_assert(N64_R2F_L3_PRIO > 600 && N64_R2F_L3_PRIO < 700, "R2F: lane 3 sits between the 600 workers and the emulation thread");
static int r2f_lanes4;
static struct { int rc, prio, ok; } r2f_l3 = { 1, -1, 0 };
static struct { uint64_t busy, wake, runs, batches4; } r2fc;
static n64t_cond r2f_cv3;                         /* lane 3 sleeps here: only 4-lane batches wake it (R2's 3-lane ones do not) */
static int r2f_cv3_ok;                            /* set before the workers start, cleared after they are joined */
static void r2f_l3_prio(n64t_thread t)             /* lane 3's one priority request, read back (never repeated) */
{
    int p = -1, rc = n64t_set_priority_h(t.h, N64_R2F_L3_PRIO);
    if (n64t_get_priority(t.h, &p) != 0) { p = -1; if (rc == 0) rc = -3; }
    else if (rc == 0 && p != N64_R2F_L3_PRIO) rc = -3;
    r2f_l3.rc = rc; r2f_l3.prio = p;
    __atomic_store_n(&r2f_l3.ok, rc == 0, __ATOMIC_RELEASE);
}
/*R2F>*//*R1>*/
static void prio_boost(n64t_thread t)
{
#if N64_SR_PRIO_STEP
    int mp = -1;
    uint64_t self = n64t_self();
    if (self && n64t_get_priority(self, &mp) == 0 && mp - N64_SR_PRIO_STEP >= 256 && mp <= 767)
        (void)n64t_set_priority_h(t.h, mp - N64_SR_PRIO_STEP);
#else
    (void)t;
#endif
}
/*<C9*/
/* V1_C9 N2a (Claude Opus 5.5, 2026-12-02): V1_C6's placement is kept exactly (prio_boost above, no pin). After it, each
 * SoftRDP thread's ACTUAL priority and CPU mask are read back and printed by the thread that created it. */
#define N2AF "N64 SCHED: SoftRDP %s: V1_C6 placement (M3 not applied): priority %d (rc 0x%x), CPU affinity 0x%llx (rc 0x%x), read back\n"
#ifdef C9_FMT_LITERAL
#define C9S(x) x
#else
#define C9S(x) c9s_##x
#endif
#ifndef C9_FMT_LITERAL
static char c9s_N2AF[] = N2AF;
#endif
__attribute__((cold)) static void n2a_note(n64t_thread t, const char *who)
{
    int p = -1;
    uint64_t m = 0;
    int rp = n64t_get_priority(t.h, &p), ra = n64t_get_affinity(t.h, &m);
    printf(C9S(N2AF), who, p, (unsigned)rp, (unsigned long long)m, (unsigned)ra);
}
/*C9>*/
/* ---- per-thread storage without TLS (sr_tls.h, staged edits E2/E3) ----
 * Slot 0: every thread SoftRDP did not create (in LUAp0rt, only the emulation thread calls into it). Slots 1..: the
 * executor and the pool workers, each on a heap stack registered here BEFORE the thread starts (thread creation
 * orders the write before the thread's first read) and unregistered after it is joined. A reader compares its stack
 * pointer with the registered ranges; `size` is published last and cleared first, so a range being written never
 * matches. A thread that gets no slot or no heap stack is not created: the pool stays smaller (at worst the caller
 * alone), which is always correct. */
#include "core/sr_tls.h"
static struct { uintptr_t lo; uintptr_t size; } g_slot[SR_TLS_SLOTS];

uint32_t sr_tls_slot(void)
{
    uintptr_t sp = (uintptr_t)__builtin_frame_address(0);
    for (uint32_t i = 1; i < SR_TLS_SLOTS; i++) {
        uintptr_t size = __atomic_load_n(&g_slot[i].size, __ATOMIC_ACQUIRE);
        if (size && sp - __atomic_load_n(&g_slot[i].lo, __ATOMIC_RELAXED) < size) return i;
    }
    return 0u;
}

/* Claims are lock-free (the two pools start on different threads): a slot is taken by a compare-and-swap on its claim
 * word, then its range is published (lo, then size with release). Release clears size first, then the claim. */
static int g_slot_claimed[SR_TLS_SLOTS];
static uint32_t slot_claim(void *stack, uint32_t bytes)
{
    for (uint32_t i = 1; i < SR_TLS_SLOTS; i++) {
        int expect = 0;
        if (__atomic_compare_exchange_n(&g_slot_claimed[i], &expect, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
            __atomic_store_n(&g_slot[i].lo, (uintptr_t)stack, __ATOMIC_RELAXED);
            __atomic_store_n(&g_slot[i].size, (uintptr_t)bytes, __ATOMIC_RELEASE);
            return i;
        }
    }
    return 0;
}
static void slot_release(uint32_t i)
{
    if (!i) return;
    __atomic_store_n(&g_slot[i].size, (uintptr_t)0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_slot_claimed[i], 0, __ATOMIC_RELEASE);
}

static int start_thread(n64t_thread *t, void *(*fn)(void *), void *arg, const char *name, void **stack, uint32_t *slot)
{
    uint32_t bytes = N64T_STACK_BYTES;
    *slot = 0;
    *stack = n64t_stack_alloc(&bytes);
    if (!*stack || !bytes) { *stack = NULL; return -1; }    /* the slot needs a known stack range */
    if (!(*slot = slot_claim(*stack, bytes))) { n64t_stack_free(*stack); *stack = NULL; return -1; }
    int rc = n64t_thread_create_stack(t, fn, arg, name, *stack, bytes);
    if (rc != 0) { slot_release(*slot); *slot = 0; n64t_stack_free(*stack); *stack = NULL; }
    return rc;
}

/* ---------------- worker pools ---------------- */
struct sr_pool;
struct pool_arg { struct sr_pool *p; uint32_t id; };
typedef struct sr_pool {
    const char *name;
    int caller_lane;                                /* 1: lane 0 runs on the caller; 0: every lane runs on a worker */
    uint32_t count;                                 /* lanes (1 = no workers: the caller runs everything) */
    uint32_t nthreads;                              /* worker threads running */
    uint32_t active;                                /* lanes of the current generation (<= count; under mtx) */
    uint32_t hi_from;                               /* worker ids >= this wait on cv_hi (render pool: the executor's lane count) */
    n64t_cond cv_hi;
    int live, quit;
    unsigned gen;                                   /* written under mtx; read lock-free (acquire) by spinning workers */
    unsigned remaining;                             /* workers still busy in this generation (under mtx) */
    void (*fn)(void *, uint32_t, uint32_t);
    void *ctx;
    n64t_mutex mtx;
    n64t_cond cv_work, cv_done;
    n64t_thread th[SR_THREADS_MAX];
    void *stack[SR_THREADS_MAX];
    uint32_t slot[SR_THREADS_MAX];
/*<R1*/    unsigned r1_left;                               /* R1: workers still busy (mirror of remaining, written under mtx) */
    uint32_t r1_pub;                                /* R1: workers whose handle may be read (release / acquire) */
    uint64_t r1_post;                               /* R1: when the generation was posted (under mtx) */
/*R1>*/    struct pool_arg arg[SR_THREADS_MAX];
} sr_pool;

/* The render pool runs lane 0 on its caller (the executor, a SoftRDP thread with a 256 KiB heap stack). The VI pool runs
 * EVERY lane on its own workers: its caller is the emulation thread, whose stack is the host's (size not known to the
 * image), and a VI row function needs up to 128 KiB of stack at Enhanced 2x (gcc -fstack-usage: vi_execute_filtered_rows
 * / vi_execute_identity_rows 131,344 B at 2x, 33,024 B at Native). Only when no VI worker can be started does the
 * emulation thread run the rows itself. */
static sr_pool g_render = { "SR render", 1 }, g_vi = { "SR vi", 0 };

static void *pool_worker(void *a)
{
    sr_pool *p = ((struct pool_arg *)a)->p;
    uint32_t id = ((struct pool_arg *)a)->id;
    /* The generation the pool had when this worker was created: pool_init resets it to 0 and finishes creating every
     * worker before the first pool_run, so a worker that starts late still sees that first generation as new. (Reading
     * p->gen here instead would skip a generation already posted, and its caller would wait forever.) */
    unsigned seen = 0;
    int was_lane = 1;
    const int hi = id >= p->hi_from;                /* a lane only the emulation thread's batches use */
    for (;;) {
        /* Spin briefly only if this worker was a lane of the last generation. A "hi" worker (beyond the executor's lane
         * count) sleeps on its own condition variable and is woken only by a batch that includes it, so it takes no
         * CPU from the emulation thread while the executor renders. */
        if (was_lane && !hi)
            for (uint32_t i = 0; i < N64_SR_SPIN && __atomic_load_n(&p->gen, __ATOMIC_ACQUIRE) == seen
                                 && !__atomic_load_n(&p->quit, __ATOMIC_ACQUIRE); i++) cpu_pause();
/*<R1*/        else if (was_lane && p == &g_render && __atomic_load_n(&r1_spin, __ATOMIC_RELAXED))   /* R1 B / C: the hi lane too */
            for (uint32_t i = 0; i < N64_SR_SPIN && __atomic_load_n(&p->gen, __ATOMIC_ACQUIRE) == seen
                                 && !__atomic_load_n(&p->quit, __ATOMIC_ACQUIRE); i++) cpu_pause();
/*R1>*/        n64t_mutex_lock(&p->mtx);
/*<R2F*/        if (hi && p == &g_render && id == 3u && r2f_cv3_ok)   /* LUAp0rt R2F: lane 3 on its own condition variable */
            while (!p->quit && (p->gen == seen || p->active <= id)) n64t_cond_wait(&r2f_cv3, &p->mtx);
        else
/*R2F>*/        if (hi) while (!p->quit && (p->gen == seen || p->active <= id)) n64t_cond_wait(&p->cv_hi, &p->mtx);
        else    while (p->gen == seen && !p->quit) n64t_cond_wait(&p->cv_work, &p->mtx);
        if (p->quit) { n64t_mutex_unlock(&p->mtx); break; }
        seen = p->gen;
        void (*fn)(void *, uint32_t, uint32_t) = p->fn;
        void *ctx = p->ctx;
        uint32_t active = p->active;                /* lanes of this generation (V1_C5P: may be fewer than count) */
/*<R1*/        uint64_t r1_post = p->r1_post;              /* LUAp0rt R1 */
/*R1>*/        n64t_mutex_unlock(&p->mtx);
        was_lane = id < active;
        if (!was_lane) continue;                    /* not a lane of this generation: stay parked */
/*<R1*/        uint64_t r1_t0 = p == &g_render ? n64t_ticks() : 0u;   /* LUAp0rt R1 */
/*R1>*/        fn(ctx, id, active);
/*<R1*/        if (r1_t0 && id < 3u) {                     /* LUAp0rt R1: render lanes 1..2 */
            uint64_t r1_t1 = n64t_ticks();
            r1_add(&r1c.busy[id], r1_t1 - r1_t0); r1_add(&r1c.wake[id], r1_t0 > r1_post ? r1_t0 - r1_post : 0u);
            r1_add(&r1c.runs[id], 1u);
        }
/*<R2F*/        else if (r1_t0 && id == 3u) {               /* LUAp0rt R2F: render lane 3 */
            uint64_t t1 = n64t_ticks();
            r1_add(&r2fc.busy, t1 - r1_t0); r1_add(&r2fc.wake, r1_t0 > r1_post ? r1_t0 - r1_post : 0u); r1_add(&r2fc.runs, 1u);
        }
/*R2F>*//*R1>*/        n64t_mutex_lock(&p->mtx);
        if (--p->remaining == 0u) n64t_cond_signal(&p->cv_done);
/*<R1*/        if (p == &g_render) __atomic_store_n(&p->r1_left, p->remaining, __ATOMIC_RELEASE);   /* LUAp0rt R1 */
/*R1>*/        n64t_mutex_unlock(&p->mtx);
    }
    return NULL;
}

static void pool_init(sr_pool *p, uint32_t n)
{
#ifdef N64_SR_TRACE
    static unsigned ntr;
    if (ntr++ < 6u) printf("SRTRACE pool_init %s: n %u live %d count %u\n", p->name, (unsigned)n, p->live, (unsigned)p->count);
#endif
    if (p->live) return;                            /* idempotent until shutdown */
    if (n < 1u) n = 1u;
    if (n > SR_THREADS_MAX) n = SR_THREADS_MAX;
    p->count = 1u; p->nthreads = 0; p->quit = 0; p->gen = 0; p->remaining = 0;
    if (n == 1u || !n64t_ready()) { p->live = 0; return; }
    if (n64t_mutex_init(&p->mtx) != 0) return;
    if (n64t_cond_init(&p->cv_work) != 0) { n64t_mutex_destroy(&p->mtx); return; }
    if (n64t_cond_init(&p->cv_done) != 0) { n64t_cond_destroy(&p->cv_work); n64t_mutex_destroy(&p->mtx); return; }
    if (n64t_cond_init(&p->cv_hi) != 0) { n64t_cond_destroy(&p->cv_done); n64t_cond_destroy(&p->cv_work); n64t_mutex_destroy(&p->mtx); return; }
/*<R2F*/    if (p == &g_render) r2f_cv3_ok = n64t_cond_init(&r2f_cv3) == 0;   /* LUAp0rt R2F: else lane 3 waits on cv_hi */
/*R2F>*/    p->live = 1;
    p->hi_from = p->caller_lane ? N64_SR_ASYNC_LANES : SR_THREADS_MAX;   /* the VI pool has no hi lanes */
    p->active = 0;
    uint32_t first = p->caller_lane ? 1u : 0u;      /* worker ids: [first, n) */
    for (uint32_t i = first; i < n; i++) {
        p->arg[i].p = p; p->arg[i].id = i;
        if (start_thread(&p->th[i], pool_worker, &p->arg[i], p->name, &p->stack[i], &p->slot[i]) != 0) break;
/*<R2F*/        if (p == &g_render && i == 3u) r2f_l3_prio(p->th[i]); else   /* LUAp0rt R2F: lane 3 */
/*R2F>*/        prio_boost(p->th[i]);/*<C9*/
        n2a_note(p->th[i], p->name);   /* V1_C9 N2a *//*C9>*/
        p->nthreads++;
/*<R1*/        __atomic_store_n(&p->r1_pub, p->nthreads, __ATOMIC_RELEASE);   /* LUAp0rt R1: this worker's handle is readable */
/*R1>*/    }
    p->count = p->caller_lane ? 1u + p->nthreads : (p->nthreads ? p->nthreads : 1u);
}

/* V1_C5P: the lanes a caller gets. The VI pool and the emulation thread (slot 0) get the whole pool; any SoftRDP thread
 * (the executor, rendering during emulation) gets at most N64_SR_ASYNC_LANES, so that the executor's lanes plus the
 * emulation thread never exceed the 3 cores. In inline mode (staged edit E5) the emulation thread renders each batch
 * itself, on every lane. */
#ifndef N64_SR_ASYNC_LANES
#define N64_SR_ASYNC_LANES 2u
#endif
/* V1_C5P: the render mode SoftRDP asks for each batch (staged edit E5): 0 = hand it to the executor (upstream), 1 =
 * render it on the calling (emulation) thread with every lane. Read and written only on the emulation thread
 * (cmdbuf_flush runs there; the glue's controller sets it between frames). */
static int g_render_inline;
int sr_render_inline(void) { return __atomic_load_n(&g_render_inline, __ATOMIC_RELAXED); }
void n64sr_set_render_inline(int on) { __atomic_store_n(&g_render_inline, on ? 1 : 0, __ATOMIC_RELAXED); }
static uint32_t lanes_for_caller(const sr_pool *p)
{
    uint32_t n = p->count;
    if (p->caller_lane && sr_tls_slot() != 0u && n > N64_SR_ASYNC_LANES) n = N64_SR_ASYNC_LANES;
/*<R1*/    if (p == &g_render && n == N64_SR_ASYNC_LANES && p->count >= 3u && __atomic_load_n(&r1_lanes3, __ATOMIC_ACQUIRE)
        && sr_tls_slot() != 0u) n = 3u;             /* LUAp0rt R1 C: the executor renders with 3 lanes */
/*R1>*//*<R2F*/    if (p == &g_render && n > 3u) n = 3u;           /* LUAp0rt R2F: R2's lane count, except in phase D / DX */
    if (p == &g_render && n == 3u && p->count >= 4u && __atomic_load_n(&r2f_lanes4, __ATOMIC_ACQUIRE)) n = 4u;
/*R2F>*/    return n;
}

static void pool_run(sr_pool *p, void (*fn)(void *, uint32_t, uint32_t), void *ctx)
{
    if (!p->live || !p->nthreads) { fn(ctx, 0u, 1u); return; }   /* no worker: the caller runs everything */
    uint32_t active = lanes_for_caller(p);
    if (active <= 1u) { fn(ctx, 0u, 1u); return; }
    n64t_mutex_lock(&p->mtx);
    p->fn = fn; p->ctx = ctx; p->active = active;
/*<R2F*/    if (p == &g_render && active >= 4u) r1_add(&r2fc.batches4, 1u);   /* LUAp0rt R2F */
/*R2F>*/    p->remaining = p->caller_lane ? active - 1u : active;
/*<R1*/    if (p == &g_render) { __atomic_store_n(&p->r1_left, p->remaining, __ATOMIC_RELAXED); p->r1_post = n64t_ticks(); }   /* LUAp0rt R1 */
/*R1>*/    __atomic_store_n(&p->gen, p->gen + 1u, __ATOMIC_RELEASE);
    n64t_cond_broadcast(&p->cv_work);
    if (active > p->hi_from) n64t_cond_broadcast(&p->cv_hi);   /* only batches that use the hi lanes wake them */
/*<R2F*/    if (p == &g_render && active > 3u && r2f_cv3_ok) n64t_cond_broadcast(&r2f_cv3);   /* LUAp0rt R2F: lane 3 */
/*R2F>*/    n64t_mutex_unlock(&p->mtx);
/*<R1*/    const int r1_r = p == &g_render, r1_x = r1_r && sr_tls_slot() != 0u;   /* LUAp0rt R1: render pool; on the executor */
    uint64_t r1_t1 = 0u;
/*R1>*/    if (p->caller_lane) fn(ctx, 0u, active);
/*<R1*/    if (r1_r) {                                     /* LUAp0rt R1: lane 0's time; B / C: the executor spins for lanes 1-2 */
        r1_t1 = n64t_ticks();
        r1_add(&r1c.lane0[r1_x], r1_t1 > p->r1_post ? r1_t1 - p->r1_post : 0u); r1_add(&r1c.batches[r1_x], 1u);
        if (r1_x && __atomic_load_n(&r1_spin, __ATOMIC_RELAXED)) {
            for (uint32_t i = 0; i < N64_SR_SPIN && __atomic_load_n(&p->r1_left, __ATOMIC_ACQUIRE); i++) cpu_pause();
            r1_add(__atomic_load_n(&p->r1_left, __ATOMIC_ACQUIRE) ? &r1c.waited : &r1c.done, 1u);
        }
    }
/*R1>*/    n64t_mutex_lock(&p->mtx);
    while (p->remaining) n64t_cond_wait(&p->cv_done, &p->mtx);
    n64t_mutex_unlock(&p->mtx);
/*<R1*/    if (r1_t1) r1_add(&r1c.wait[r1_x], n64t_ticks() - r1_t1);   /* LUAp0rt R1 */
/*R1>*/}

static void pool_shutdown(sr_pool *p)
{
/*<R1*/    __atomic_store_n(&p->r1_pub, 0u, __ATOMIC_RELEASE);   /* LUAp0rt R1: no handle of this pool is read from here on */
/*R1>*/    if (!p->live) { p->count = 1u; p->nthreads = 0; return; }
    n64t_mutex_lock(&p->mtx);
    __atomic_store_n(&p->quit, 1, __ATOMIC_RELEASE);
    n64t_cond_broadcast(&p->cv_work);
    n64t_cond_broadcast(&p->cv_hi);
/*<R2F*/    if (p == &g_render && r2f_cv3_ok) n64t_cond_broadcast(&r2f_cv3);   /* LUAp0rt R2F */
/*R2F>*/    n64t_mutex_unlock(&p->mtx);
    uint32_t first = p->caller_lane ? 1u : 0u;
    for (uint32_t i = first; i < first + p->nthreads; i++) {
        (void)n64t_thread_join(p->th[i]);
        slot_release(p->slot[i]); p->slot[i] = 0;
        if (p->stack[i]) { n64t_stack_free(p->stack[i]); p->stack[i] = NULL; }
    }
    n64t_cond_destroy(&p->cv_hi); n64t_cond_destroy(&p->cv_done); n64t_cond_destroy(&p->cv_work); n64t_mutex_destroy(&p->mtx);
/*<R2F*/    if (p == &g_render && r2f_cv3_ok) { n64t_cond_destroy(&r2f_cv3); r2f_cv3_ok = 0; }   /* LUAp0rt R2F */
/*R2F>*/    p->live = 0; p->count = 1u; p->nthreads = 0; p->quit = 0;
}

/* The console's 3 cores: the topology SoftRDP's auto setting would read. Callers pass an explicit count. */
uint32_t sr_threads_physical_cores(void) { return 3u; }
uint32_t sr_vi_threads_physical_cores(void) { return 3u; }

void sr_threads_init(uint32_t n) { pool_init(&g_render, n); }
uint32_t sr_threads_count(void) { return g_render.live && g_render.nthreads ? lanes_for_caller(&g_render) : 1u; }
uint32_t n64sr_vi_threads(void) { return g_vi.nthreads; }        /* for the log and the tests */
void sr_threads_run(void (*fn)(void *, uint32_t, uint32_t), void *ctx) { pool_run(&g_render, fn, ctx); }
void sr_threads_shutdown(void) { pool_shutdown(&g_render); }

/* The VI pool's width (vi.c asks for 3 = the caller + 2). A build parameter: the VI runs on the emulation thread while
 * the executor may still be rendering, so its workers compete with the render threads for the 3 cores. */
#ifndef N64_SR_VI_LANES
#define N64_SR_VI_LANES 3u
#endif
void sr_vi_threads_init(uint32_t n) { pool_init(&g_vi, n < N64_SR_VI_LANES ? n : N64_SR_VI_LANES); }
uint32_t sr_vi_threads_count(void) { return g_vi.live ? g_vi.count : 1u; }
void sr_vi_threads_run(void (*fn)(void *, uint32_t, uint32_t), void *ctx) { pool_run(&g_vi, fn, ctx); }
void sr_vi_threads_shutdown(void) { pool_shutdown(&g_vi); }

/* ---------------- the executor ---------------- */
enum { QUEUE_SIZE = 8 };
struct sr_async {
    n64t_mutex mtx;
    n64t_cond changed;
    struct { void (*fn)(void *); void *payload; } jobs[QUEUE_SIZE];
    uint64_t submitted, completed;
    int stop;
    n64t_thread th;
    void *stack;
    uint32_t slot;
};

static void *execute(void *opaque)
{
    sr_async *q = (sr_async *)opaque;
    n64t_mutex_lock(&q->mtx);
    for (;;) {
        while (q->completed == q->submitted && !q->stop) n64t_cond_wait(&q->changed, &q->mtx);
        if (q->stop) break;
        unsigned slot = (unsigned)(q->completed % QUEUE_SIZE);
        void (*fn)(void *) = q->jobs[slot].fn;
        void *payload = q->jobs[slot].payload;
        n64t_mutex_unlock(&q->mtx);
/*<R1*/        uint64_t r1_t0 = n64t_ticks();              /* LUAp0rt R1 */
/*R1>*/        fn(payload);
/*<R1*/        r1_add(&r1c.exec_job, n64t_ticks() - r1_t0); r1_add(&r1c.exec_jobs, 1u);   /* LUAp0rt R1 */
/*R1>*/        n64t_mutex_lock(&q->mtx);
        q->completed++;
        n64t_cond_broadcast(&q->changed);
    }
    n64t_mutex_unlock(&q->mtx);
    return NULL;
}

#ifdef N64_SR_TRACE
#include <stdio.h>
#define SRT(...) printf(__VA_ARGS__)
#else
#define SRT(...) ((void)0)
#endif
sr_async *sr_async_create(void)
{
    SRT("SRTRACE async_create: ready %d\n", n64t_ready());
    if (!n64t_ready()) return NULL;
    sr_async *q = (sr_async *)calloc(1, sizeof *q);
    if (!q) return NULL;
    if (n64t_mutex_init(&q->mtx) != 0) { free(q); return NULL; }
    if (n64t_cond_init(&q->changed) != 0) { n64t_mutex_destroy(&q->mtx); free(q); return NULL; }
    int rc = start_thread(&q->th, execute, q, "SR executor", &q->stack, &q->slot);
    SRT("SRTRACE async_create: thread rc %d\n", rc);
/*<R1*/    if (rc == 0) __atomic_store_n(&r1_exec, q, __ATOMIC_RELEASE);   /* LUAp0rt R1: the executor, for the placement */
/*R1>*/    if (rc == 0) { prio_boost(q->th); /*<C9*/n2a_note(q->th, "SR executor"); /*C9>*/return q; }
    n64t_cond_destroy(&q->changed); n64t_mutex_destroy(&q->mtx); free(q);
    return NULL;                                     /* sr.c then renders inline on the caller */
}

void sr_async_submit(sr_async *q, void (*fn)(void *), void *payload)
{
    if (!q) { fn(payload); return; }
    n64t_mutex_lock(&q->mtx);
    while (q->submitted - q->completed == QUEUE_SIZE) n64t_cond_wait(&q->changed, &q->mtx);
    unsigned slot = (unsigned)(q->submitted % QUEUE_SIZE);
    q->jobs[slot].fn = fn; q->jobs[slot].payload = payload;
    q->submitted++;
    n64t_cond_broadcast(&q->changed);
    n64t_mutex_unlock(&q->mtx);
}

void sr_async_wait(sr_async *q)
{
    if (!q) return;
/*<R1*/    uint64_t r1_t0 = sr_tls_slot() ? 0u : n64t_ticks();   /* LUAp0rt R1: the emulation thread's waits */
/*R1>*/    n64t_mutex_lock(&q->mtx);
    while (q->completed != q->submitted) n64t_cond_wait(&q->changed, &q->mtx);
    n64t_mutex_unlock(&q->mtx);
/*<R1*/    if (r1_t0) { r1_add(&r1c.sync, n64t_ticks() - r1_t0); r1_add(&r1c.syncs, 1u); }   /* LUAp0rt R1 */
/*R1>*/}

void sr_async_destroy(sr_async *q)
{
    if (!q) return;
/*<R1*/    { sr_async *e = q; (void)__atomic_compare_exchange_n(&r1_exec, &e, (sr_async *)0, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED); }   /* LUAp0rt R1 */
/*R1>*/    sr_async_wait(q);
    n64t_mutex_lock(&q->mtx);
    q->stop = 1;
    n64t_cond_broadcast(&q->changed);
    n64t_mutex_unlock(&q->mtx);
    (void)n64t_thread_join(q->th);
    slot_release(q->slot);
    if (q->stack) n64t_stack_free(q->stack);
    n64t_cond_destroy(&q->changed); n64t_mutex_destroy(&q->mtx);
    free(q);
}
/*<R1*/
/* ---- LUAp0rt R1: the placement (n64_r1.h). Only the emulation thread calls it, between frames. ----
 * Every render thread's home is the emulation thread's CPU mask (V1_C10's placement: SoftRDP's threads inherit it). A
 * placement first drains the executor (no batch renders while lanes or CPUs change), then requests only the masks that
 * differ, each read back. Any refusal or mismatch: every render thread not at home is requested home once, the
 * placement is latched at A for the session and nothing is ever requested again. */
#include "n64_r1.h"
static struct {
    int ok, place, latched, last_rc;
    uint64_t emu, home;
    uint32_t requests, refusals, guards, restores, restore_fail, postponed;
} r1;
static const uint64_t r1_target[3][3] = {          /* [placement][executor, lane 1, lane 2]; 0 = home */
    { 0u, 0u, 0u },                                /* A: V1_C10's */
    { R1_CPU_3, R1_CPU_4, R1_CPU_3 },              /* B: CPUs 3 + 4 only (lane 2 serves inline batches only) */
    { R1_CPU_3, R1_CPU_4, R1_CPU_5 },              /* C: + CPU 5 (secondary); 3 executor lanes */
};
_Static_assert(((R1_CPU_3 | R1_CPU_4 | R1_CPU_5) & R1_CPU_NEVER) == 0u, "R1: a target names CPU 6 or 7");
static void r1_threads(uint64_t h[3])              /* the executor, render lanes 1 and 2 (0 = not running) */
{
    sr_async *q = __atomic_load_n(&r1_exec, __ATOMIC_ACQUIRE);
    uint32_t pub = __atomic_load_n(&g_render.r1_pub, __ATOMIC_ACQUIRE);
    h[0] = q ? q->th.h : 0u;
    h[1] = pub >= 1u ? g_render.th[1].h : 0u;
    h[2] = pub >= 2u ? g_render.th[2].h : 0u;
}
/* THE ONLY n64t_set_affinity CALL R1 MAKES. Refused before any request (-2): R1 not enabled, a thread that is not one of
 * SoftRDP's three render threads (the emulation thread, VI workers, the sound worker and every host thread are never
 * targets), the calling thread, an empty mask, any mask with CPU 6 or 7, and any mask that is neither home nor within
 * CPUs 3-5. A request that fails (-1) or does not read back (-3) counts as refused. */
static int r1_set_mask(uint64_t th, uint64_t mask)
{
    uint64_t h[3];
    r1_threads(h);
    if (!r1.ok || !th || (th != h[0] && th != h[1] && th != h[2]) || th == r1.emu || th == n64t_self() || !mask
        || (mask & (uint64_t)R1_CPU_NEVER) || (mask != r1.home && (mask & ~(uint64_t)R1_CPU_WORKER))) {
        r1.guards++; return -2;
    }
    r1.requests++;
    int rc = n64t_set_affinity(th, mask);
    uint64_t back = 0;
    if (rc == 0 && (n64t_get_affinity(th, &back) != 0 || back != mask)) rc = -3;
    if (rc != 0) { r1.refusals++; r1.last_rc = rc; }
    return rc;
}
int n64sr_r1_init(void)
{
    memset(&r1, 0, sizeof r1);
    __atomic_store_n(&r1_spin, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&r1_lanes3, 0, __ATOMIC_RELEASE);
    r1.place = N64_R1_A;
    r1.emu = n64t_self();
    uint64_t m = 0;
    int rc = r1.emu ? n64t_get_affinity(r1.emu, &m) : -1;
    r1.home = m; r1.last_rc = rc;
    r1.ok = rc == 0 && m != 0u && (m & ~(uint64_t)R1_CPU_HOME_MAX) == 0u;   /* the runtime's CPUs 0-2 only */
    return r1.ok;
}
void n64sr_r1_reset(void)
{
/*<R2F*/    __atomic_store_n(&r2f_lanes4, 0, __ATOMIC_RELEASE);   /* LUAp0rt R2F */
/*R2F>*/    __atomic_store_n(&r1_spin, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&r1_lanes3, 0, __ATOMIC_RELEASE);
    r1.place = N64_R1_A;
}
int n64sr_r1_place(int want)
{
    if (want < N64_R1_A || want > N64_R1_C) want = N64_R1_A;
    if (!r1.ok || r1.latched || want == r1.place) return r1.place;
    if (n64t_self() != r1.emu) { r1.guards++; return r1.place; }   /* only the emulation thread (the drain would block) */
    uint64_t h[3], m;
    r1_threads(h);
    if (want != N64_R1_A && (!h[0] || !h[1] || !h[2])) { r1.postponed++; return r1.place; }   /* not all running yet */
    sr_async *q = __atomic_load_n(&r1_exec, __ATOMIC_ACQUIRE);
    if (q) sr_async_wait(q);                       /* the drain: the executor is idle until this thread submits again */
    __atomic_store_n(&r1_lanes3, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&r1_spin, 0, __ATOMIC_RELAXED);
    r1_threads(h);
/*<R2F*/    __atomic_store_n(&r2f_lanes4, 0, __ATOMIC_RELEASE);   /* LUAp0rt R2F: drained; a placement change ends D */
/*R2F>*/    if (r1.place == N64_R1_A)                      /* leaving home: every render thread must be exactly at home */
        for (int i = 0; i < 3; i++)
            if (h[i] && (n64t_get_affinity(h[i], &m) != 0 || m != r1.home)) { r1.latched = 1; r1.last_rc = -4; return r1.place; }
    int fail = 0;
    for (int i = 0; i < 3 && !fail; i++) {
        if (!h[i]) continue;
        uint64_t t = r1_target[want][i] ? r1_target[want][i] : r1.home;
        if (n64t_get_affinity(h[i], &m) == 0 && m == t) continue;
        if (r1_set_mask(h[i], t) != 0) fail = 1;
    }
    if (fail) {                                    /* back to the existing configuration, once; never again this session */
        for (int i = 0; i < 3; i++)
            if (h[i] && (n64t_get_affinity(h[i], &m) != 0 || m != r1.home)) {
                r1.restores++;
                if (r1_set_mask(h[i], r1.home) != 0) r1.restore_fail++;
            }
        r1.latched = 1; r1.place = N64_R1_A;
        return r1.place;
    }
    r1.place = want;
    __atomic_store_n(&r1_spin, want != N64_R1_A, __ATOMIC_RELAXED);
    __atomic_store_n(&r1_lanes3, want == N64_R1_C, __ATOMIC_RELEASE);
    return r1.place;
}
void n64sr_r1_snapshot(struct n64sr_r1_snap *s, int read_masks)
{
    memset(s, 0, sizeof *s);
    s->ok = r1.ok; s->place = r1.place; s->latched = r1.latched; s->last_rc = r1.last_rc;
    s->spin = __atomic_load_n(&r1_spin, __ATOMIC_RELAXED); s->lanes3 = __atomic_load_n(&r1_lanes3, __ATOMIC_ACQUIRE);
    s->requests = r1.requests; s->refusals = r1.refusals; s->guards = r1.guards; s->restores = r1.restores;
    s->restore_fail = r1.restore_fail; s->postponed = r1.postponed; s->emu = r1.emu; s->home = r1.home;
    r1_threads(s->th);
    if (read_masks) {
        if (r1.emu) (void)n64t_get_affinity(r1.emu, &s->emu_mask);
        for (int i = 0; i < 3; i++) if (s->th[i]) (void)n64t_get_affinity(s->th[i], &s->mask[i]);
    }
    for (int i = 0; i < 3; i++) {
        s->busy[i] = __atomic_load_n(&r1c.busy[i], __ATOMIC_RELAXED); s->wake[i] = __atomic_load_n(&r1c.wake[i], __ATOMIC_RELAXED);
        s->runs[i] = __atomic_load_n(&r1c.runs[i], __ATOMIC_RELAXED);
    }
    for (int i = 0; i < 2; i++) {
        s->lane0[i] = __atomic_load_n(&r1c.lane0[i], __ATOMIC_RELAXED); s->batches[i] = __atomic_load_n(&r1c.batches[i], __ATOMIC_RELAXED);
        s->wait[i] = __atomic_load_n(&r1c.wait[i], __ATOMIC_RELAXED);
    }
    s->exec_job = __atomic_load_n(&r1c.exec_job, __ATOMIC_RELAXED); s->exec_jobs = __atomic_load_n(&r1c.exec_jobs, __ATOMIC_RELAXED);
    s->done = __atomic_load_n(&r1c.done, __ATOMIC_RELAXED); s->waited = __atomic_load_n(&r1c.waited, __ATOMIC_RELAXED);
    s->sync = __atomic_load_n(&r1c.sync, __ATOMIC_RELAXED); s->syncs = __atomic_load_n(&r1c.syncs, __ATOMIC_RELAXED);
}
/*<R2F*//* LUAp0rt R2F: phase D / DX. Only the emulation thread changes the lane count, between frames, with the executor
 * drained first (as R1 does). Lane 3 renders only while R1's placement C is in effect, its one priority request read
 * back, and its read-back CPU mask lies within CPUs 0-2. Returns the state in effect. */
int n64sr_r2f_lanes4(int on)
{
    int cur = __atomic_load_n(&r2f_lanes4, __ATOMIC_ACQUIRE);
    if (n64t_self() != r1.emu) return cur;
    if (on) {
        uint64_t m = 0;
        if (!r1.ok || r1.latched || r1.place != N64_R1_C || !__atomic_load_n(&r2f_l3.ok, __ATOMIC_ACQUIRE)
            || __atomic_load_n(&g_render.r1_pub, __ATOMIC_ACQUIRE) < 3u
            || n64t_get_affinity(g_render.th[3].h, &m) != 0 || !m || (m & ~(uint64_t)R1_CPU_HOME_MAX)) on = 0;
    }
    if (on != cur) {
        sr_async *q = __atomic_load_n(&r1_exec, __ATOMIC_ACQUIRE);
        if (q) sr_async_wait(q);                   /* the drain: no batch renders while the lane count changes */
        __atomic_store_n(&r2f_lanes4, on, __ATOMIC_RELEASE);
    }
    return on;
}
void n64sr_r2f_get(uint64_t v[4], int info[4], uint64_t *mask3)
{
    v[0] = __atomic_load_n(&r2fc.busy, __ATOMIC_RELAXED); v[1] = __atomic_load_n(&r2fc.wake, __ATOMIC_RELAXED);
    v[2] = __atomic_load_n(&r2fc.runs, __ATOMIC_RELAXED); v[3] = __atomic_load_n(&r2fc.batches4, __ATOMIC_RELAXED);
    info[2] = __atomic_load_n(&r2f_l3.ok, __ATOMIC_ACQUIRE);
    info[0] = r2f_l3.rc; info[1] = r2f_l3.prio; info[3] = __atomic_load_n(&r2f_lanes4, __ATOMIC_ACQUIRE);
    *mask3 = 0;
    if (__atomic_load_n(&g_render.r1_pub, __ATOMIC_ACQUIRE) >= 3u) (void)n64t_get_affinity(g_render.th[3].h, mask3);
}
/*R2F>*/#ifdef N64_R1_TEST                                 /* PC unit test only (r1_unit.c); never in the console image */
int n64sr_r1_try_mask(uint64_t th, uint64_t mask) { return r1_set_mask(th, mask); }
uint64_t n64sr_r1_vi_thread(void) { return __atomic_load_n(&g_vi.nthreads, __ATOMIC_ACQUIRE) ? g_vi.th[0].h : 0u; }
#endif
/*R1>*/