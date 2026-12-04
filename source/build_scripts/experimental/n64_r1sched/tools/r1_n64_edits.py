#!/usr/bin/env python3
"""LUAp0rt R1 -- the experimental N64 render-thread placement (Claude Opus 5.5, 2026-12-03): V1_C10's adapter edits
(v1_c10/n64/tools/c10_n64_edits.py, sealed, imported and applied unchanged, which apply V1_C9's) plus R1's.

R1 moves ONLY SoftRDP's three render threads (the executor and render lanes 1 and 2) off CPUs 0-2, where V1_C10 runs
them on the emulation thread's CPUs at priority 500 / 600 and displaces the emulation thread (N64 R3R). The CPU policy is
the operator's, from the AFF2R3 HW1 measurements (first PS5, 2026-12-03, verdict INCOMPLETE, preserved):
  CPUs 0-2  the existing runtime (the emulation thread, the VI workers, the sound worker, the host): never changed
  CPU 3, 4  the primary worker CPUs (A767 0.959 / 0.956, longest interruption 2.03 / 1.58 ms)
  CPU 5     secondary (A767 0.727, host-needed): only placement C uses it
  CPU 6     never (BUSY: A767 0.430, 376 interruptions)
  CPU 7     never (a thread pinned there cannot be created: 0x80020001). No request ever names it.
Placements: A = V1_C10's (every render thread on the emulation thread's mask); B = executor CPU 3, lane 1 CPU 4, lane 2
(used only by inline batches) CPU 3; C = executor CPU 3, lane 1 CPU 4, lane 2 CPU 5, the executor renders with 3 lanes.
A request that is refused or does not read back puts every render thread back on the emulation thread's mask and stops
the placement for the session (no request is repeated). No thread, stack, queue or heap block is added; no priority is
changed; no host thread is touched.

  sr_threads_luaport.c  the placement (n64sr_r1_init / place / snapshot), the guarded affinity call (r1_set_mask, the
                        ONLY n64t_set_affinity call R1 makes), lane / wake / wait counters, the lane-0 spin on r1_left
  n64_softrdp.c         E1 fixed on (console default), the schedule: A, B, C, A, ... switched at log windows once a
                        placement has run N64_R1_PHASE_S seconds (console); fixed or per-window on the PC (env)
  main.c                n64sr_r1_window after V1_C10's window call
  n64_r1.h              (new file) the interface
  PC thread shim        the CPU policy ENFORCED (virtual PS5 masks, violation = exit 86, fault injection)

INSERT-ONLY with /*<R1*/ ... /*R1>*/ markers (V1_C10's and V1_C9's keep theirs). --prove strips all three back to V1_C6's
staged source; --prove-c10 proves the R1 stage minus R1's markers is V1_C10's stage byte for byte.
Usage: r1_n64_edits.py --stage DIR [--console] [--pc-thr SRC OUT] | --prove ORIG_C6 EDITED | --prove-c10 C10_DIR R1_DIR"""
import argparse, importlib.util, os, re, sys

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
_s = importlib.util.spec_from_file_location("c10_n64_edits", os.path.normpath(os.path.join(HERE, "..", "..", "v1_c10", "n64", "tools", "c10_n64_edits.py")))
C10 = importlib.util.module_from_spec(_s); _s.loader.exec_module(C10)
C9, C8, C7 = C10.C9, C10.C8, C10.C7
L, R = "/*<R1*/", "/*R1>*/"
MARKED = re.compile(re.escape(L) + r".*?" + re.escape(R), re.S)


def ins(anchor, text):
    return (anchor, L + text + R)


HEADER = r'''/* LUAp0rt R1 (Claude Opus 5.5, 2026-12-03; staged by n64_r1sched/tools/r1_n64_edits.py) -- EXPERIMENTAL.
 * The SoftRDP render-thread placement (sr_threads_luaport.c) for the adapter's schedule (n64_softrdp.c).
 * Placements: A = V1_C10's (every render thread on the emulation thread's CPUs 0-2); B = the executor on CPU 3, render
 * lane 1 on CPU 4 (lane 2, used only by inline batches, on CPU 3); C = B with lane 2 on CPU 5 and 3 executor lanes.
 * CPUs 6 and 7 are never requested. Only the emulation thread calls these, between frames. GPL-2.0-or-later. */
#ifndef N64_R1_H
#define N64_R1_H
#include <stdint.h>
enum { N64_R1_A = 0, N64_R1_B = 1, N64_R1_C = 2 };
struct n64sr_r1_snap {
    int ok, place, latched, last_rc, spin, lanes3;
    uint32_t requests, refusals, guards, restores, restore_fail, postponed;
    uint64_t emu, home, emu_mask, th[3], mask[3];
    /* counters (ticks of n64t_ticks; monotonic over the process) */
    uint64_t busy[3], wake[3], runs[3];           /* render lanes 1..2 on their workers: in the batch, post -> start, batches */
    uint64_t exec_job, exec_jobs;                 /* the executor: ticks in jobs, jobs */
    uint64_t lane0[2], batches[2], wait[2];       /* [0] inline (emulation thread), [1] executor: lane 0, batches, waits */
    uint64_t done, waited;                        /* executor batches whose lanes finished within the spin / not */
    uint64_t sync, syncs;                         /* the emulation thread waiting for the executor */
};
int  n64sr_r1_init(void);                         /* RomOpen: placement A; 1 = the placement may run (home within CPUs 0-2) */
int  n64sr_r1_place(int want);                    /* the placement in effect afterwards */
void n64sr_r1_reset(void);                        /* RomClosed: back to A's state (the threads are already joined) */
void n64sr_r1_snapshot(struct n64sr_r1_snap *s, int read_masks);
#endif
'''

# ---------------- sr_threads_luaport.c ----------------
THR_HEAD = r'''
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
'''

THR_SPIN = (
    "        if (was_lane && !hi)\n"
    "            for (uint32_t i = 0; i < N64_SR_SPIN && __atomic_load_n(&p->gen, __ATOMIC_ACQUIRE) == seen\n"
    "                                 && !__atomic_load_n(&p->quit, __ATOMIC_ACQUIRE); i++) cpu_pause();\n")

THR = [
    ins("static inline void cpu_pause(void) { __asm__ __volatile__(\"pause\" ::: \"memory\"); }\n", THR_HEAD),
    ins("    uint32_t slot[SR_THREADS_MAX];\n",
        "    unsigned r1_left;                               /* R1: workers still busy (mirror of remaining, written under mtx) */\n"
        "    uint32_t r1_pub;                                /* R1: workers whose handle may be read (release / acquire) */\n"
        "    uint64_t r1_post;                               /* R1: when the generation was posted (under mtx) */\n"),
    ins(THR_SPIN,
        "        else if (was_lane && p == &g_render && __atomic_load_n(&r1_spin, __ATOMIC_RELAXED))   /* R1 B / C: the hi lane too */\n"
        "            for (uint32_t i = 0; i < N64_SR_SPIN && __atomic_load_n(&p->gen, __ATOMIC_ACQUIRE) == seen\n"
        "                                 && !__atomic_load_n(&p->quit, __ATOMIC_ACQUIRE); i++) cpu_pause();\n"),
    ins("        uint32_t active = p->active;                /* lanes of this generation (V1_C5P: may be fewer than count) */\n",
        "        uint64_t r1_post = p->r1_post;              /* LUAp0rt R1 */\n"),
    ins("        if (!was_lane) continue;                    /* not a lane of this generation: stay parked */\n",
        "        uint64_t r1_t0 = p == &g_render ? n64t_ticks() : 0u;   /* LUAp0rt R1 */\n"),
    ins("        fn(ctx, id, active);\n",
        "        if (r1_t0 && id < 3u) {                     /* LUAp0rt R1: render lanes 1..2 */\n"
        "            uint64_t r1_t1 = n64t_ticks();\n"
        "            r1_add(&r1c.busy[id], r1_t1 - r1_t0); r1_add(&r1c.wake[id], r1_t0 > r1_post ? r1_t0 - r1_post : 0u);\n"
        "            r1_add(&r1c.runs[id], 1u);\n"
        "        }\n"),
    ins("        if (--p->remaining == 0u) n64t_cond_signal(&p->cv_done);\n",
        "        if (p == &g_render) __atomic_store_n(&p->r1_left, p->remaining, __ATOMIC_RELEASE);   /* LUAp0rt R1 */\n"),
    ins("        p->nthreads++;\n",
        "        __atomic_store_n(&p->r1_pub, p->nthreads, __ATOMIC_RELEASE);   /* LUAp0rt R1: this worker's handle is readable */\n"),
    ins("    if (p->caller_lane && sr_tls_slot() != 0u && n > N64_SR_ASYNC_LANES) n = N64_SR_ASYNC_LANES;\n",
        "    if (p == &g_render && n == N64_SR_ASYNC_LANES && p->count >= 3u && __atomic_load_n(&r1_lanes3, __ATOMIC_ACQUIRE)\n"
        "        && sr_tls_slot() != 0u) n = 3u;             /* LUAp0rt R1 C: the executor renders with 3 lanes */\n"),
    ins("    p->remaining = p->caller_lane ? active - 1u : active;\n",
        "    if (p == &g_render) { __atomic_store_n(&p->r1_left, p->remaining, __ATOMIC_RELAXED); p->r1_post = n64t_ticks(); }   /* LUAp0rt R1 */\n"),
    ins("    if (active > p->hi_from) n64t_cond_broadcast(&p->cv_hi);   /* only batches that use the hi lanes wake them */\n"
        "    n64t_mutex_unlock(&p->mtx);\n",
        "    const int r1_r = p == &g_render, r1_x = r1_r && sr_tls_slot() != 0u;   /* LUAp0rt R1: render pool; on the executor */\n"
        "    uint64_t r1_t1 = 0u;\n"),
    ins("    if (p->caller_lane) fn(ctx, 0u, active);\n",
        "    if (r1_r) {                                     /* LUAp0rt R1: lane 0's time; B / C: the executor spins for lanes 1-2 */\n"
        "        r1_t1 = n64t_ticks();\n"
        "        r1_add(&r1c.lane0[r1_x], r1_t1 > p->r1_post ? r1_t1 - p->r1_post : 0u); r1_add(&r1c.batches[r1_x], 1u);\n"
        "        if (r1_x && __atomic_load_n(&r1_spin, __ATOMIC_RELAXED)) {\n"
        "            for (uint32_t i = 0; i < N64_SR_SPIN && __atomic_load_n(&p->r1_left, __ATOMIC_ACQUIRE); i++) cpu_pause();\n"
        "            r1_add(__atomic_load_n(&p->r1_left, __ATOMIC_ACQUIRE) ? &r1c.waited : &r1c.done, 1u);\n"
        "        }\n"
        "    }\n"),
    ins("    while (p->remaining) n64t_cond_wait(&p->cv_done, &p->mtx);\n    n64t_mutex_unlock(&p->mtx);\n",
        "    if (r1_t1) r1_add(&r1c.wait[r1_x], n64t_ticks() - r1_t1);   /* LUAp0rt R1 */\n"),
    ins("static void pool_shutdown(sr_pool *p)\n{\n",
        "    __atomic_store_n(&p->r1_pub, 0u, __ATOMIC_RELEASE);   /* LUAp0rt R1: no handle of this pool is read from here on */\n"),
    ins("        void *payload = q->jobs[slot].payload;\n        n64t_mutex_unlock(&q->mtx);\n",
        "        uint64_t r1_t0 = n64t_ticks();              /* LUAp0rt R1 */\n"),
    ins("        fn(payload);\n",
        "        r1_add(&r1c.exec_job, n64t_ticks() - r1_t0); r1_add(&r1c.exec_jobs, 1u);   /* LUAp0rt R1 */\n"),
    ins("    SRT(\"SRTRACE async_create: thread rc %d\\n\", rc);\n",
        "    if (rc == 0) __atomic_store_n(&r1_exec, q, __ATOMIC_RELEASE);   /* LUAp0rt R1: the executor, for the placement */\n"),
    ins("void sr_async_wait(sr_async *q)\n{\n    if (!q) return;\n",
        "    uint64_t r1_t0 = sr_tls_slot() ? 0u : n64t_ticks();   /* LUAp0rt R1: the emulation thread's waits */\n"),
    ins("    while (q->completed != q->submitted) n64t_cond_wait(&q->changed, &q->mtx);\n    n64t_mutex_unlock(&q->mtx);\n",
        "    if (r1_t0) { r1_add(&r1c.sync, n64t_ticks() - r1_t0); r1_add(&r1c.syncs, 1u); }   /* LUAp0rt R1 */\n"),
    ins("void sr_async_destroy(sr_async *q)\n{\n    if (!q) return;\n",
        "    { sr_async *e = q; (void)__atomic_compare_exchange_n(&r1_exec, &e, (sr_async *)0, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED); }   /* LUAp0rt R1 */\n"),
]

THR_PLACE = r'''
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
    __atomic_store_n(&r1_spin, 0, __ATOMIC_RELAXED);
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
    if (r1.place == N64_R1_A)                      /* leaving home: every render thread must be exactly at home */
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
#ifdef N64_R1_TEST                                 /* PC unit test only (r1_unit.c); never in the console image */
int n64sr_r1_try_mask(uint64_t th, uint64_t mask) { return r1_set_mask(th, mask); }
uint64_t n64sr_r1_vi_thread(void) { return __atomic_load_n(&g_vi.nthreads, __ATOMIC_ACQUIRE) ? g_vi.th[0].h : 0u; }
#endif
'''
THR.append(("__APPEND__", L + THR_PLACE + R))

# ---------------- n64_softrdp.c ----------------
SW_E1 = r'''
/* LUAp0rt R1: E1 fixed on (V1_C10's hardware-proven B mask); V1_C10's A / B / A is not run -- R1's schedule is the
 * experiment. The PC keeps V1_C10's environment switch (N64_SR_PERF=1 for E1). */
#ifndef N64_SR_PERF_ABA
#define N64_SR_PERF_ABA 0u
#endif
#ifndef N64_SR_PERF_FIXED
#define N64_SR_PERF_FIXED 1u
#endif
'''

SW_SCHED = r'''/* ---- LUAp0rt R1 (staged by n64_r1sched/tools/r1_n64_edits.py): the render-thread placement schedule ----
 * Placements (sr_threads_luaport.c, n64_r1.h): A = V1_C10's; B = executor CPU 3, lane 1 CPU 4; C = B + lane 2 on CPU 5
 * and 3 executor lanes. CPUs 6 and 7 are never requested; the emulation thread, VI workers, sound worker and every host
 * thread keep their CPUs; no priority changes. Console: the benchmark cycle A, B, C, A, ... -- a placement changes only
 * at a log window (main.c calls n64sr_r1_window after the PROFILE / PACING / SR PERF lines) once the current one has run
 * N64_R1_PHASE_S seconds; each window prints what ran (masks read back). A refused or unverified request returns every
 * render thread to the emulation thread's CPUs (A) and stops the cycle for the session. After a switch the render-mode
 * controller decides again from the executor. PC: N64_R1_PLACE=a|b|c (fixed) or N64_R1_CYCLE=1 (a switch at every
 * window), windows every N64_SR_PERF_WINDOW frames (default 300). */
#include "n64_r1.h"
#ifndef N64_R1_PHASE_S
#define N64_R1_PHASE_S 55u
#endif
#ifndef N64_R1_CYCLE
#define N64_R1_CYCLE 1
#endif
static const char *const r1_pname[3] = { "A", "B", "C" };
static struct {
    int on, cycle, fixed, stopped, open_ok;
    uint32_t from, pc_window, switches, inline_from, probes_from;
    uint64_t t_from, t_phase, phase_ticks, flex_open;
    uint64_t ticks[3];
    uint32_t frames[3];
    struct n64sr_r1_snap last;
} r1w;
static uint32_t r1_us(uint64_t ticks, uint64_t per)  /* microseconds per `per` (frames or batches) */
{
    uint64_t hz = n64t_ticks_per_sec();
    if (!hz || !per) return 0u;
    uint64_t v = ticks / per * 1000000u / hz + (ticks % per) * 1000000u / hz / per;
    return v > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)v;
}
static uint32_t r1_tenths_us(uint64_t ticks, uint64_t per)
{
    uint64_t hz = n64t_ticks_per_sec();
    if (!hz || !per) return 0u;
    uint64_t v = ticks / per * 10000000u / hz + (ticks % per) * 10000000u / hz / per;
    return v > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)v;
}
static void r1_ctl_restart(void)                     /* a new placement: the controller decides again, from the executor */
{
    if (!N64_SR_ADAPTIVE || n64sr_ctl_forced || g_workers < 3u) return;
    ctl.evaluating = 0; ctl.mode = ctl.held = 0; ctl.chk_sum = 0; ctl.chk_frames = 0;
    ctl.phase = CTL_HOLD;                            /* the next check that misses the frame budget evaluates both modes */
    n64sr_set_render_inline(0);
}
static void r1_lines(uint32_t frames, uint64_t dt, const struct n64sr_r1_snap *s, const struct n64sr_r1_snap *p)
{
    uint32_t nf = frames - r1w.from, us = r1_us(dt, nf);
    uint64_t hz = n64t_ticks_per_sec();
    uint32_t vi100 = (hz && dt) ? (uint32_t)((uint64_t)nf * 100u * hz / dt) : 0u;
    printf("N64 R1: frames %u-%u: placement %s%s, %u.%02u ms/frame, %u.%02u VI/s; executor lanes %u; render: %u of %u frames inline, %u probe(s)\n",
           (unsigned)r1w.from + 1u, (unsigned)frames, r1_pname[p->place], p->latched ? " (latched)" : "", us / 1000u, (us % 1000u) / 10u,
           vi100 / 100u, vi100 % 100u, p->lanes3 ? 3u : 2u, (unsigned)(ctl.frames_inline - r1w.inline_from), (unsigned)nf,
           (unsigned)(ctl.probes - r1w.probes_from));
    printf("N64 R1 LANES: frames %u-%u: executor %u us/f (%llu jobs); lane 0 %u us/f executor (%llu), %u us/f inline (%llu); "
           "lane 1 %u us/f, wake %u.%u us (%llu); lane 2 %u us/f, wake %u.%u us (%llu)\n",
           (unsigned)r1w.from + 1u, (unsigned)frames, r1_us(s->exec_job - p->exec_job, nf), (unsigned long long)(s->exec_jobs - p->exec_jobs),
           r1_us(s->lane0[1] - p->lane0[1], nf), (unsigned long long)(s->batches[1] - p->batches[1]),
           r1_us(s->lane0[0] - p->lane0[0], nf), (unsigned long long)(s->batches[0] - p->batches[0]),
           r1_us(s->busy[1] - p->busy[1], nf), r1_tenths_us(s->wake[1] - p->wake[1], s->runs[1] - p->runs[1]) / 10u,
           r1_tenths_us(s->wake[1] - p->wake[1], s->runs[1] - p->runs[1]) % 10u, (unsigned long long)(s->runs[1] - p->runs[1]),
           r1_us(s->busy[2] - p->busy[2], nf), r1_tenths_us(s->wake[2] - p->wake[2], s->runs[2] - p->runs[2]) / 10u,
           r1_tenths_us(s->wake[2] - p->wake[2], s->runs[2] - p->runs[2]) % 10u, (unsigned long long)(s->runs[2] - p->runs[2]));
    printf("N64 R1 SYNC: frames %u-%u: lane 0 waited %u us/f executor, %u us/f inline; spin %llu done, %llu waited; "
           "emulation waited for the executor %u us/f (%llu); masks emu 0x%llx exec 0x%llx l1 0x%llx l2 0x%llx; flex %llu B\n",
           (unsigned)r1w.from + 1u, (unsigned)frames, r1_us(s->wait[1] - p->wait[1], nf), r1_us(s->wait[0] - p->wait[0], nf),
           (unsigned long long)(s->done - p->done), (unsigned long long)(s->waited - p->waited), r1_us(s->sync - p->sync, nf),
           (unsigned long long)(s->syncs - p->syncs), (unsigned long long)s->emu_mask, (unsigned long long)s->mask[0],
           (unsigned long long)s->mask[1], (unsigned long long)s->mask[2], (unsigned long long)n64t_flex_avail());
}
void n64sr_r1_window(uint32_t frames)                 /* at a log window, on the emulation thread */
{
    if (!r1w.on) return;
    uint64_t now = n64t_ticks();
    struct n64sr_r1_snap s;
    n64sr_r1_snapshot(&s, 1);
    if (r1w.t_from && frames > r1w.from) {
        r1_lines(frames, now - r1w.t_from, &s, &r1w.last);
        r1w.ticks[r1w.last.place] += now - r1w.t_from; r1w.frames[r1w.last.place] += frames - r1w.from;
    } else if (!r1w.t_from) {
        printf("N64 R1: measuring from frame %u: placement %s; masks emu 0x%llx exec 0x%llx l1 0x%llx l2 0x%llx (read back)\n",
               (unsigned)frames, r1_pname[s.place], (unsigned long long)s.emu_mask, (unsigned long long)s.mask[0],
               (unsigned long long)s.mask[1], (unsigned long long)s.mask[2]);
        r1w.t_phase = now;
    }
    r1w.last = s; r1w.from = frames; r1w.t_from = now;
    r1w.inline_from = ctl.frames_inline; r1w.probes_from = ctl.probes;
    if (r1w.stopped || !r1w.open_ok) return;
    int want = s.place;
    if (r1w.cycle) { if (now - r1w.t_phase >= r1w.phase_ticks) want = (s.place + 1) % 3; }
    else want = r1w.fixed;
    if (want == s.place) return;
    uint32_t req0 = s.requests;
    int got = n64sr_r1_place(want);
    struct n64sr_r1_snap a;
    n64sr_r1_snapshot(&a, 1);
    if (got == want) {
        printf("N64 R1: after frame %u: placement %s -> %s (%u request(s)); masks exec 0x%llx l1 0x%llx l2 0x%llx (read back); executor lanes %u\n",
               (unsigned)frames, r1_pname[s.place], r1_pname[got], (unsigned)(a.requests - req0), (unsigned long long)a.mask[0],
               (unsigned long long)a.mask[1], (unsigned long long)a.mask[2], a.lanes3 ? 3u : 2u);
        r1w.switches++; r1w.t_phase = now; r1_ctl_restart();
    } else if (a.latched) {
        printf("N64 R1: after frame %u: placement %s REFUSED (rc %d; %u refused, %u restored, %u restore(s) failed): masks exec 0x%llx l1 0x%llx l2 0x%llx; placement A for the rest of the session, no further request\n",
               (unsigned)frames, r1_pname[want], a.last_rc, (unsigned)a.refusals, (unsigned)a.restores, (unsigned)a.restore_fail,
               (unsigned long long)a.mask[0], (unsigned long long)a.mask[1], (unsigned long long)a.mask[2]);
        r1w.stopped = 1; r1w.t_phase = now;
        if (s.place != N64_R1_A) r1_ctl_restart();
    } else {
        printf("N64 R1: after frame %u: placement %s postponed (the render threads are not all running)\n", (unsigned)frames, r1_pname[want]);
    }
    r1w.last = a;
}
static void r1_open(void)                            /* RomOpen, after the renderer and V1_C10's switch */
{
    memset(&r1w, 0, sizeof r1w);
    int ok = n64sr_r1_init();
    r1w.on = 1; r1w.cycle = N64_R1_CYCLE; r1w.fixed = N64_R1_A;
    r1w.phase_ticks = (uint64_t)N64_R1_PHASE_S * n64t_ticks_per_sec();
#ifdef N64_SR_PC                                     /* PC tests: off unless asked */
    {
        const char *p = getenv("N64_R1_PLACE"), *c = getenv("N64_R1_CYCLE"), *w = getenv("N64_SR_PERF_WINDOW");
        r1w.cycle = c && atoi(c) == 1;
        r1w.fixed = p ? (p[0] == 'c' ? N64_R1_C : p[0] == 'b' ? N64_R1_B : N64_R1_A) : N64_R1_A;
        r1w.pc_window = (p || r1w.cycle) ? (w ? (uint32_t)atoi(w) : 300u) : 0u;
        r1w.phase_ticks = 0u;
        r1w.on = r1w.pc_window != 0u;
    }
#endif
    r1w.open_ok = ok && g_workers >= 3u;
    r1w.flex_open = n64t_flex_avail();
    struct n64sr_r1_snap s;
    n64sr_r1_snapshot(&s, 1);
    if (!r1w.on) { printf("N64 R1: off (PC: N64_R1_PLACE / N64_R1_CYCLE not set)\n"); return; }
    if (!r1w.open_ok)
        printf("N64 R1: OFF -- placement A only (V1_C10's), no affinity request: emulation thread mask 0x%llx (rc %d), %u render worker(s)%s\n",
               (unsigned long long)s.home, s.last_rc, (unsigned)g_workers, ok ? "" : " (the mask is not within CPUs 0-2)");
    else if (r1w.cycle)
        printf("N64 R1: CPU policy: runtime CPUs 0x%llx (emulation thread, read back), workers CPU 3 + 4, CPU 5 in C only, CPUs 6 and 7 never; "
               "cycle A / B / C, >= %u s each, at the log windows\n", (unsigned long long)s.home, (unsigned)N64_R1_PHASE_S);
    else
        printf("N64 R1: CPU policy: runtime CPUs 0x%llx (emulation thread, read back), workers CPU 3 + 4, CPU 5 in C only, CPUs 6 and 7 never; "
               "fixed placement %s\n", (unsigned long long)s.home, r1_pname[r1w.fixed]);
}
static void r1_close(void)                           /* RomClosed, after the renderer is destroyed (threads joined) */
{
    if (!r1w.on) return;
    struct n64sr_r1_snap s;
    n64sr_r1_snapshot(&s, 0);
    uint64_t hz = n64t_ticks_per_sec();
    printf("N64 R1 SESSION: placements A %u s / %u frames, B %u s / %u frames, C %u s / %u frames; %u switch(es)%s; "
           "affinity requests %u, refused %u, guarded %u, restores %u (%u failed), postponed %u; flex %llu B at open, %llu B now\n",
           hz ? (unsigned)(r1w.ticks[0] / hz) : 0u, (unsigned)r1w.frames[0], hz ? (unsigned)(r1w.ticks[1] / hz) : 0u,
           (unsigned)r1w.frames[1], hz ? (unsigned)(r1w.ticks[2] / hz) : 0u, (unsigned)r1w.frames[2], (unsigned)r1w.switches,
           r1w.stopped ? ", stopped by a refusal" : "", (unsigned)s.requests, (unsigned)s.refusals, (unsigned)s.guards,
           (unsigned)s.restores, (unsigned)s.restore_fail, (unsigned)s.postponed, (unsigned long long)r1w.flex_open,
           (unsigned long long)n64t_flex_avail());
    n64sr_r1_reset();
}
'''

ADAPTER = [
    ins("uint32_t n64sr_ctl_forced = 0;                      /* PC tests: 1 = executor only, 2 = inline only, 0 = adaptive */\n", SW_E1),
    ins("    ctl.mode = ctl.held = n64sr_ctl_forced == 2u;\n}\n", SW_SCHED),
    ins("    if (c10.pc_window && ctl.frame % c10.pc_window == 0u) n64sr_perf_window(ctl.frame);   /* LUAp0rt V1_C10: PC windows */\n",
        "    if (r1w.pc_window && ctl.frame % r1w.pc_window == 0u) n64sr_r1_window(ctl.frame);   /* LUAp0rt R1: PC windows */\n"),
    ins("    c10_open();                                      /* LUAp0rt V1_C10 */\n/*C10>*/",
        "    r1_open();                                       /* LUAp0rt R1 */\n"),
    ins("    c10_close();                                     /* LUAp0rt V1_C10 */\n/*C10>*/",
        "    r1_close();                                      /* LUAp0rt R1 */\n"),
]
MAIN = [
    ins("/*<C10*/                if (frames >= 60u) { void n64sr_perf_window(uint32_t); n64sr_perf_window(frames); }   /* LUAp0rt V1_C10: the window's mask; A / B / A switch */\n/*C10>*/",
        "                if (frames >= 60u) { void n64sr_r1_window(uint32_t); n64sr_r1_window(frames); }   /* LUAp0rt R1: placement line; A / B / C cycle */\n"),
]

# ---------------- PC thread shim: the CPU policy, enforced ----------------
PC_RENAME = r'''/* LUAp0rt R1 (PC only): the policy mock below replaces these five */
#define n64t_get_affinity r1pc_real_get_affinity
#define n64t_set_affinity r1pc_real_set_affinity
#define n64t_thread_create_stack r1pc_real_create_stack
#define n64t_thread_create r1pc_real_create
#define n64t_set_priority_h r1pc_real_set_priority_h
#define n64t_set_priority r1pc_real_set_priority
int r1pc_real_get_affinity(uint64_t th, uint64_t *mask);
int r1pc_real_set_affinity(uint64_t th, uint64_t mask);
int r1pc_real_create_stack(n64t_thread *t, void *(*fn)(void *), void *arg, const char *name, void *stack, uint32_t bytes);
int r1pc_real_create(n64t_thread *t, void *(*fn)(void *), void *arg, const char *name);
int r1pc_real_set_priority_h(uint64_t th, int prio);
int r1pc_real_set_priority(n64t_thread t, int prio);
'''

PC_MOCK = r'''
/* ---- LUAp0rt R1 (PC only): the PS5 CPU policy, ENFORCED on the PC harness ----
 * Masks are VIRTUAL, in the PS5's numbering: a thread created through the thread service starts with its creator's mask
 * (as on the console); every other thread -- the harness's own, i.e. the host's -- has the home mask (N64_R1_PC_HOME,
 * default 0x7). A POLICY VIOLATION is printed, the request fails and the harness exits 86 for: an affinity mask with CPU 6
 * or 7, an empty mask, a mask that is neither home nor within CPUs 3-5, the calling thread, any thread not created by
 * the thread service (a host thread); and a priority change of a host thread. Fault injection: N64_R1_PC_REFUSE=<hex>
 * (a request touching those CPUs fails, as a kernel refusal would); N64_R1_PC_MISMATCH=1 (requests return 0, nothing
 * changes). N64_R1_PC_REAL="3:6,4:8,5:10" also pins the real threads (virtual CPU -> host CPU; home -> the process's
 * starting CPUs), for PC timing only. N64_R1_PC_LOG=1 prints every request. */
#undef n64t_get_affinity
#undef n64t_set_affinity
#undef n64t_thread_create_stack
#undef n64t_thread_create
#undef n64t_set_priority_h
#undef n64t_set_priority
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sched.h>
enum { R1PC_MAX = 512 };
static struct { uint64_t th, mask; } r1pc_t[R1PC_MAX];
static pthread_mutex_t r1pc_mx = PTHREAD_MUTEX_INITIALIZER;
static unsigned r1pc_n, r1pc_requests, r1pc_refused, r1pc_viol, r1pc_prio;
static uint64_t r1pc_home = 0x7u, r1pc_refuse;
static int r1pc_mismatch, r1pc_log, r1pc_real, r1pc_map[8];
static cpu_set_t r1pc_start;
__attribute__((constructor)) static void r1pc_ctor(void)
{
    const char *h = getenv("N64_R1_PC_HOME"), *r = getenv("N64_R1_PC_REFUSE"), *m = getenv("N64_R1_PC_MISMATCH");
    const char *l = getenv("N64_R1_PC_LOG"), *x = getenv("N64_R1_PC_REAL");
    if (h) r1pc_home = strtoull(h, 0, 16);
    if (r) r1pc_refuse = strtoull(r, 0, 16);
    r1pc_mismatch = m && atoi(m) == 1; r1pc_log = l && atoi(l) == 1;
    for (int i = 0; i < 8; i++) r1pc_map[i] = -1;
    if (x) {
        const char *p = x;
        while (*p) {
            int v = -1, c = -1, n = 0;
            if (sscanf(p, "%d:%d%n", &v, &c, &n) != 2 || v < 0 || v > 7) break;
            r1pc_map[v] = c; r1pc_real = 1; p += n; if (*p == ',') p++;
        }
    }
    CPU_ZERO(&r1pc_start);
    (void)sched_getaffinity(0, sizeof r1pc_start, &r1pc_start);
}
__attribute__((destructor)) static void r1pc_dtor(void)
{
    printf("R1PC: affinity requests %u, refused %u, policy violations %u, priority changes %u\n", r1pc_requests, r1pc_refused,
           r1pc_viol, r1pc_prio);
    fflush(stdout);
    if (r1pc_viol) _exit(86);
}
static int r1pc_find(uint64_t th) { for (unsigned i = 0; i < r1pc_n; i++) if (r1pc_t[i].th == th) return (int)i; return -1; }
static void r1pc_violation(const char *what, uint64_t th, uint64_t v)
{
    r1pc_viol++;
    printf("R1PC POLICY VIOLATION: %s (thread %llx, value 0x%llx)\n", what, (unsigned long long)th, (unsigned long long)v);
    fflush(stdout);
}
void r1pc_config(uint64_t home, uint64_t refuse, int mismatch)   /* r1_unit */
{
    pthread_mutex_lock(&r1pc_mx); r1pc_home = home; r1pc_refuse = refuse; r1pc_mismatch = mismatch; pthread_mutex_unlock(&r1pc_mx);
}
void r1pc_counts(unsigned *requests, unsigned *refused, unsigned *violations)
{
    pthread_mutex_lock(&r1pc_mx); *requests = r1pc_requests; *refused = r1pc_refused; *violations = r1pc_viol; pthread_mutex_unlock(&r1pc_mx);
}
int r1pc_is_service_thread(uint64_t th)
{
    pthread_mutex_lock(&r1pc_mx); int i = r1pc_find(th); pthread_mutex_unlock(&r1pc_mx); return i >= 0;
}
static void r1pc_register(uint64_t child, uint64_t mask)
{
    pthread_mutex_lock(&r1pc_mx);
    int i = r1pc_find(child);                         /* a handle reused after a join: a new thread */
    if (i < 0 && r1pc_n < R1PC_MAX) i = (int)r1pc_n++;
    if (i >= 0) { r1pc_t[i].th = child; r1pc_t[i].mask = mask; }
    pthread_mutex_unlock(&r1pc_mx);
}
static uint64_t r1pc_mask_locked(uint64_t th) { int i = r1pc_find(th); return i >= 0 ? r1pc_t[i].mask : r1pc_home; }
int n64t_thread_create_stack(n64t_thread *t, void *(*fn)(void *), void *arg, const char *name, void *stack, uint32_t bytes)
{
    pthread_mutex_lock(&r1pc_mx); uint64_t m = r1pc_mask_locked((uint64_t)pthread_self()); pthread_mutex_unlock(&r1pc_mx);
    int rc = r1pc_real_create_stack(t, fn, arg, name, stack, bytes);
    if (rc == 0) r1pc_register(t->h, m);
    return rc;
}
int n64t_thread_create(n64t_thread *t, void *(*fn)(void *), void *arg, const char *name) { return n64t_thread_create_stack(t, fn, arg, name, 0, 0); }
int n64t_get_affinity(uint64_t th, uint64_t *mask)
{
    if (!th) { *mask = 0; return -1; }
    pthread_mutex_lock(&r1pc_mx); *mask = r1pc_mask_locked(th); pthread_mutex_unlock(&r1pc_mx);
    return 0;
}
int n64t_set_affinity(uint64_t th, uint64_t mask)
{
    pthread_mutex_lock(&r1pc_mx);
    r1pc_requests++;
    int i = r1pc_find(th);
    const char *why = !mask ? "an empty CPU mask" : (mask & 0xC0u) ? "a CPU mask with CPU 6 or 7"
                    : (mask != r1pc_home && (mask & ~(uint64_t)0x38u)) ? "a CPU mask neither home nor within CPUs 3-5"
                    : th == (uint64_t)pthread_self() ? "the calling thread's CPU mask"
                    : i < 0 ? "the CPU mask of a thread the thread service did not create (a host thread)" : 0;
    if (why) { r1pc_violation(why, th, mask); pthread_mutex_unlock(&r1pc_mx); return -1; }
    if (mask & r1pc_refuse) {
        r1pc_refused++; pthread_mutex_unlock(&r1pc_mx);
        if (r1pc_log) printf("R1PC: affinity 0x%llx for thread %llx REFUSED (injected)\n", (unsigned long long)mask, (unsigned long long)th);
        return -1;
    }
    uint64_t was = r1pc_t[i].mask;
    if (!r1pc_mismatch) r1pc_t[i].mask = mask;
    uint64_t home = r1pc_home; int mism = r1pc_mismatch;
    pthread_mutex_unlock(&r1pc_mx);
    if (r1pc_log) printf("R1PC: affinity thread %llx 0x%llx -> 0x%llx%s\n", (unsigned long long)th, (unsigned long long)was,
                         (unsigned long long)mask, mism ? " (mismatch injected: unchanged)" : "");
    if (r1pc_real && !mism) {
        cpu_set_t s;
        if (mask == home) s = r1pc_start;
        else { CPU_ZERO(&s); for (int c = 0; c < 8; c++) if ((mask >> c & 1u) && r1pc_map[c] >= 0) CPU_SET(r1pc_map[c], &s); }
        if (CPU_COUNT(&s)) (void)pthread_setaffinity_np((pthread_t)th, sizeof s, &s);
    }
    return 0;
}
int n64t_set_priority_h(uint64_t th, int prio)
{
    pthread_mutex_lock(&r1pc_mx);
    int ours = r1pc_find(th) >= 0;
    if (!ours) r1pc_violation("a priority change of a thread the thread service did not create (a host thread)", th, (uint64_t)(int64_t)prio);
    else r1pc_prio++;
    pthread_mutex_unlock(&r1pc_mx);
    return ours ? r1pc_real_set_priority_h(th, prio) : -1;
}
int n64t_set_priority(n64t_thread t, int prio) { return n64t_set_priority_h(t.h, prio); }
'''
PC_THR = [
    ins('#include "n64_thr.h"\n', PC_RENAME),
    ("__APPEND__", L + PC_MOCK + R),
]


def strip(s):
    return C9.MARKED.sub("", C10.MARKED.sub("", MARKED.sub("", s)))


def prove(orig_dir, new_dir):
    """R1 + V1_C10 + V1_C9 markers stripped = V1_C6's staged adapter (n64_r1.h = R1's one new file)."""
    bad = n = k = 0
    for f in sorted(os.listdir(new_dir)):
        p = os.path.join(new_dir, f); o = os.path.join(orig_dir, f)
        if not os.path.isfile(p): continue
        s = open(p, "rb").read().decode("utf-8", "surrogateescape")
        if f == "n64_r1.h":
            ok = s == HEADER and not os.path.exists(o)
            print(f"  {'ok  ' if ok else 'FAIL'}  {f}: R1's new header {'(the tool text)' if ok else 'DIFFERS / pre-existing'}")
            bad += 0 if ok else 1; continue
        m = len(MARKED.findall(s))
        if not m and not C10.MARKED.findall(s) and not C9.MARKED.findall(s):
            if f == "Makefile" and os.path.isfile(o) and open(o, "rb").read() != open(p, "rb").read():
                print(f"  note  {f}: V1_C7's D1 Makefile edit (console only; a replacement, as in V1_C7-V1_C10)"); continue
            if os.path.isfile(o) and open(o, "rb").read() != open(p, "rb").read():
                print(f"  FAIL  {f}: changed without markers"); bad += 1
            continue
        if not os.path.isfile(o): print(f"  FAIL  {f}: not in the original"); bad += 1; continue
        n += 1; k += m; st = strip(s)
        same = st.encode("utf-8", "surrogateescape") == open(o, "rb").read() and L not in st and R not in st
        print(f"  {'ok  ' if same else 'FAIL'}  {f}: {m} R1 insertion(s) (+ V1_C10's / V1_C9's); minus all = the original "
              f"{'byte for byte' if same else 'DIFFERS'}")
        bad += 0 if same else 1
    print(f"R1 N64 INSERT-ONLY PROOF (vs V1_C6): {n} file(s), {k} R1 insertion(s): {'PASS' if not bad and n else 'FAIL'}")
    return 1 if bad or not n else 0


def prove_c10(c10_dir, r1_dir):
    """The R1 stage minus R1's markers = V1_C10's stage, file for file, byte for byte (+ n64_r1.h)."""
    bad = k = 0; files = set()
    for f in sorted(os.listdir(r1_dir)):
        p = os.path.join(r1_dir, f)
        if not os.path.isfile(p): continue
        files.add(f); o = os.path.join(c10_dir, f)
        s = open(p, "rb").read().decode("utf-8", "surrogateescape")
        if f == "n64_r1.h":
            ok = s == HEADER and not os.path.exists(o); bad += 0 if ok else 1
            print(f"  {'ok  ' if ok else 'FAIL'}  {f}: new"); continue
        if not os.path.isfile(o): print(f"  FAIL  {f}: not in V1_C10's stage"); bad += 1; continue
        m = len(MARKED.findall(s)); k += m
        st = MARKED.sub("", s)
        same = st.encode("utf-8", "surrogateescape") == open(o, "rb").read() and L not in st and R not in st
        if m or not same:
            print(f"  {'ok  ' if same else 'FAIL'}  {f}: {m} R1 insertion(s); minus them = V1_C10's {'byte for byte' if same else 'DIFFERS'}")
        bad += 0 if same else 1
    for f in sorted(os.listdir(c10_dir)):
        if os.path.isfile(os.path.join(c10_dir, f)) and f not in files: print(f"  FAIL  {f}: missing from the R1 stage"); bad += 1
    print(f"R1 N64 INSERT-ONLY PROOF (vs V1_C10): {len(files)} file(s), {k} R1 insertion(s): {'PASS' if not bad else 'FAIL'}")
    return 1 if bad else 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--stage"); ap.add_argument("--console", action="store_true"); ap.add_argument("--pc-thr", nargs=2)
    ap.add_argument("--prove", nargs=2); ap.add_argument("--prove-c10", nargs=2)
    a = ap.parse_args()
    if a.prove: return prove(*a.prove)
    if a.prove_c10: return prove_c10(*a.prove_c10)
    n9 = n10 = n = 0
    if a.pc_thr:                                     # V1_C9's PC thread shim (as c10_n64_edits.py stages it), then R1's mock
        src, out = a.pc_thr
        open(out, "w", encoding="utf-8", newline="\n").write(open(src, encoding="utf-8").read())
        n9 += C7.apply(out, C7.PC_THR, "PC-THR (V1_C7's)")
        n9 += C7.apply(out, C8.PC_SETPRIO, "PC-THR (V1_C8's)")
        n += C8.apply(out, PC_THR, "R1-PC-POLICY")
    if a.stage:                                      # c10_n64_edits.py main()'s sequence, then R1's
        n9 += C8.apply(os.path.join(a.stage, "sr_threads_luaport.c"), C9.THR, "N2a")
        n9 += C8.apply(os.path.join(a.stage, "n64_aq.c"), C9.AQ, "N2c")
        n9 += C8.apply(os.path.join(a.stage, "n64_aq.h"), C9.HDR, "HDR")
        n9 += C8.apply(os.path.join(a.stage, "main.c"), C9.MAIN, "N2W")
        if a.console:
            n9 += C7.apply(os.path.join(a.stage, "Makefile"), C7.MK, "D1-MK (V1_C7's)")
        n10 += C8.apply(os.path.join(a.stage, "n64_softrdp.c"), C10.ADAPTER, "C10-SW")
        n10 += C8.apply(os.path.join(a.stage, "main.c"), C10.MAIN, "C10-WIN")
        n += C8.apply(os.path.join(a.stage, "sr_threads_luaport.c"), THR, "R1-THR")
        n += C8.apply(os.path.join(a.stage, "n64_softrdp.c"), ADAPTER, "R1-SCHED")
        n += C8.apply(os.path.join(a.stage, "main.c"), MAIN, "R1-WIN")
        hp = os.path.join(a.stage, "n64_r1.h")
        if os.path.exists(hp): sys.exit("FAIL: n64_r1.h already exists in the stage")
        open(hp, "w", encoding="utf-8", newline="\n").write(HEADER)
        print("  R1-HDR n64_r1.h: new file")
    if not n9 and not n10 and not n: sys.exit("nothing to do")
    print(f"V1_C9 N64 edits: {n9} applied")
    print(f"V1_C10 N64 edits: {n10} applied")
    print(f"R1 N64 edits: {n} applied")


if __name__ == "__main__":
    sys.exit(main())
