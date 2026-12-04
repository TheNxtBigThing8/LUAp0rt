/* N64 R1 (EXPERIMENTAL, Claude 2026-11-27) -- the N64 image's own heap. GPL-2.0-or-later (links parallel-n64).
 * Replaces, for the N64 image only, the runtime shim's bump arena (whose free() does nothing): Session G on the PS5
 * grew that arena by ~20 KB per frame until it would have run out after ~6 minutes of Super Mario 64.
 * Design: two-level segregated fit (TLSF-style), 16-byte headers with boundary tags, immediate coalescing,
 * O(1) malloc/free, in-place realloc where the next block is free, memalign by splitting. Single-threaded (the N64
 * program runs one thread; the core's pthread calls are stubs). The region is ONE block taken once from the shim's
 * arena (console) or from mmap (PC harness); the shared runtime is not modified. */
#ifndef N64_HEAP_H
#define N64_HEAP_H
#include <stddef.h>

struct n64h_stats {
    size_t region;            /* bytes managed */
    size_t in_use, peak;      /* bytes in allocated blocks (headers included), and its maximum */
    size_t high_water;        /* furthest byte of the region ever handed out (what the old bump arena's "used" was) */
    size_t free_bytes, largest_free;
    unsigned long long n_malloc, n_free, n_realloc, n_realloc_inplace, n_calloc, n_memalign;
    unsigned long long n_fail, n_foreign_free, n_bad_free;
    size_t largest_fail;      /* the largest request that could not be met */
};

int  n64h_init(void *mem, size_t size);       /* 0 on success; the region must stay mapped for the session */
int  n64h_ready(void);
void n64h_get_stats(struct n64h_stats *s);
int  n64h_check(char *why, size_t why_n);     /* full walk + bin cross-check; 0 = consistent (tests, end of session) */
void n64h_reset_marks(void);                  /* tests only: peak = in use, high water restarts */

#endif
