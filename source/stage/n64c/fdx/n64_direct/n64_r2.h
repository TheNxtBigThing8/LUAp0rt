/* LUAp0rt R2 (Claude Opus 5.5, 2026-12-03; staged by n64_r2dc/tools/r2_n64_edits.py) -- EXPERIMENTAL.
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
