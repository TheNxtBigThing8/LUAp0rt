/* LUAp0rt V1_C5 (Claude Opus 5.5, 2026-11-30) -- the N64 heap made thread-safe for the SoftRDP image.
 *
 * The N64 heap (n64_heap.c, hardware-validated since R1) has no lock: in the angrylion image only the emulation thread
 * allocates. SoftRDP's executor frees the command buffers it was handed and reallocates its 2x bookkeeping while the
 * emulation thread (core and SoftRDP) allocates; unserialised, that corrupted the heap on the PC (two intermittent
 * crashes in ~40 runs: a NULL command buffer in replay_run, a broken block table in the core's cached interpreter).
 *
 * This file compiles n64_heap.c UNCHANGED (included below) with its public entry points renamed, and puts each of them
 * behind one lock. Internal calls (calloc -> malloc, realloc -> malloc/free, memalign -> posix_memalign) reach the
 * renamed, unlocked versions, so the lock is never taken twice. The lock is a test-and-set spinlock with `pause`: it
 * needs no OS service (the heap serves requests before threads exist) and its critical sections are a few hundred ns.
 * Every build variant of n64_heap.c (N64H_CONSOLE, N64H_HOSTMAP, N64H_BUMP) is covered. GPL-2.0-or-later. */
#define malloc             n64h_u_malloc
#define free               n64h_u_free
#define calloc             n64h_u_calloc
#define realloc            n64h_u_realloc
#define posix_memalign     n64h_u_posix_memalign
#define memalign           n64h_u_memalign
#define aligned_alloc      n64h_u_aligned_alloc
#define malloc_usable_size n64h_u_malloc_usable_size
#define n64h_get_stats     n64h_u_get_stats
#define n64h_check         n64h_u_check
#include "n64_heap.c"
#undef malloc
#undef free
#undef calloc
#undef realloc
#undef posix_memalign
#undef memalign
#undef aligned_alloc
#undef malloc_usable_size
#undef n64h_get_stats
#undef n64h_check

static int n64h_lock_word;
#ifdef N64H_LOCK_STATS            /* PC measurement only: how often the lock is taken, found busy, and spun on */
#include <stdio.h>
#include <stdlib.h>
static unsigned long long lk_n, lk_busy, lk_spins;
static void lk_report(void) { printf("N64 HEAP LOCK: %llu acquisitions, %llu found busy (%.4f %%), %llu spin iterations\n",
                                    lk_n, lk_busy, lk_n ? 100.0 * (double)lk_busy / (double)lk_n : 0.0, lk_spins); }
static inline void lk(void)
{
    static int reg;
    if (__atomic_test_and_set(&n64h_lock_word, __ATOMIC_ACQUIRE)) {
        __atomic_fetch_add(&lk_busy, 1ull, __ATOMIC_RELAXED);
        do {
            while (__atomic_load_n(&n64h_lock_word, __ATOMIC_RELAXED)) { __atomic_fetch_add(&lk_spins, 1ull, __ATOMIC_RELAXED); __asm__ __volatile__("pause" ::: "memory"); }
        } while (__atomic_test_and_set(&n64h_lock_word, __ATOMIC_ACQUIRE));
    }
    lk_n++;                                         /* under the lock */
    if (!reg) { reg = 1; atexit(lk_report); }
}
#else
static inline void lk(void)
{
    while (__atomic_test_and_set(&n64h_lock_word, __ATOMIC_ACQUIRE))
        while (__atomic_load_n(&n64h_lock_word, __ATOMIC_RELAXED)) __asm__ __volatile__("pause" ::: "memory");
}
#endif
static inline void ul(void) { __atomic_clear(&n64h_lock_word, __ATOMIC_RELEASE); }

void *malloc(size_t n) { lk(); void *p = n64h_u_malloc(n); ul(); return p; }
void free(void *p) { lk(); n64h_u_free(p); ul(); }
void *calloc(size_t n, size_t sz) { lk(); void *p = n64h_u_calloc(n, sz); ul(); return p; }
void *realloc(void *p, size_t n) { lk(); void *q = n64h_u_realloc(p, n); ul(); return q; }
int posix_memalign(void **out, size_t al, size_t n) { lk(); int r = n64h_u_posix_memalign(out, al, n); ul(); return r; }
void *memalign(size_t al, size_t n) { lk(); void *p = n64h_u_memalign(al, n); ul(); return p; }
void *aligned_alloc(size_t al, size_t n) { lk(); void *p = n64h_u_aligned_alloc(al, n); ul(); return p; }
size_t malloc_usable_size(void *p) { lk(); size_t s = n64h_u_malloc_usable_size(p); ul(); return s; }
void n64h_get_stats(struct n64h_stats *s) { lk(); n64h_u_get_stats(s); ul(); }
int n64h_check(char *why, size_t why_n) { lk(); int r = n64h_u_check(why, why_n); ul(); return r; }
