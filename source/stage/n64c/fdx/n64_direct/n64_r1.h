/* LUAp0rt R1 (Claude Opus 5.5, 2026-12-03; staged by n64_r1sched/tools/r1_n64_edits.py) -- EXPERIMENTAL.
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
