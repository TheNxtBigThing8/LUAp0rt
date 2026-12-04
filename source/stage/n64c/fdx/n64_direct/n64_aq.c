/* N64 R3 (EXPERIMENTAL, Claude 2026-11-27) -- the audio queue (n64_aq.h).
 *
 * R2 called sceAudioOutOutput (plat_audio_submit) for every grain from inside the emulated frame; the port blocks while
 * its queue is full, so the emulation thread waited 2.3-6.5 ms per frame on the audio port (R2 Session G timing record).
 * Here the emulation thread only copies the grain into a bounded ring; one output worker writes the ring to the port in
 * order, and the port's own clock (48 kHz) is what it waits on. Sample order and pitch are unchanged: every grain the
 * resampler produced is written once, in order (grains_in == grains_out + dropped).
 *   ring full  -> the emulation thread waits for room. That IS the real-time pacing when emulation runs ahead
 *                 (counted as full_waits: pacing, not an error). No grain is ever dropped while running.
 *   ring empty -> the worker waits for the next grain (counted as empty_waits after the first grain: the emulation
 *                 is behind real time; the port then plays silence until the next grain -- an underrun).
 *   stop       -> the worker is told to quit, woken and joined; grains still queued are dropped (counted).
 * All waits are on one mutex and two condition variables (n64_thr.h); a wait re-checks its predicate under the mutex,
 * so no wake-up is lost. The worker never prints. GPL-2.0-or-later. */
#include <stdint.h>
#include <string.h>
#include "n64_thr.h"
#include "n64_aq.h"
/*<C9*/#include <stdio.h>
/*C9>*/
static struct {
    int16_t ring[N64AQ_MAX_GRAINS][N64AQ_GRAIN_FRAMES * 2];
    uint32_t cap, head, tail, count;
    int quit, live, started_output;
    int worker_waiting, emu_waiting;
    int (*sink)(const int16_t *grain);
    n64t_mutex mtx;
    n64t_cond cv_data, cv_space;
    n64t_thread th;
    void *stack; uint32_t stack_bytes;
    struct n64aq_stats st;
} Q;
/*<C9*/
/* V1_C9 N2c (Claude Opus 5.5, 2026-12-02): measurement only. All counters are written and read under Q.mtx.
 *   gap      from the port's return (the sink) to the worker's next port call; over one 256-frame block (5.33 ms) the
 *            port may have run dry. Split by cause: e = ring empty (the emulation thread was late), l = grains waiting
 *            (the worker itself was late).
 *   wake     from the grain that woke a waiting worker to the worker running again.
 * The worker keeps V1_C6's priority (N64AQ_PRIO, 600, set by n64aq_start as before); it is only read back here. */
#define N2WF "N64 AUDIO N2: frames %u-%u: port gaps over 5.3 ms: ring empty %u (longest %llu us), grains waiting %u (longest %llu us); longest worker wake-up %llu us; sound worker priority %d (rc 0x%x)\n"
#define N2SF "N64 AUDIO N2 SESSION: port gaps over 5.3 ms: ring empty %u (longest %llu us), grains waiting %u (longest %llu us); longest worker wake-up %llu us\n"
#define N2XF "N64 AUDIO N2: at the stop: sound worker priority %d (rc 0x%x), V1_C6's %d -> %s\n"
#ifdef C9_FMT_LITERAL
#define C9S(x) x
#else
#define C9S(x) c9s_##x
#endif
#ifndef C9_FMT_LITERAL
static char c9s_N2WF[] = N2WF, c9s_N2SF[] = N2SF, c9s_N2XF[] = N2XF;
#endif
struct n2c { uint32_t e, l; uint64_t emax, lmax, wmax; };
static struct { uint64_t thr, hz, tsig; uint32_t from; struct n2c w, s; } N2;
static void n2_start(void), n2_stop(void), n2_session(void);
__attribute__((cold, noinline)) static void n2_fold(uint64_t gap, int empty)   /* under Q.mtx; rare */
{
    if (empty) { N2.w.e++; N2.s.e++; if (gap > N2.w.emax) N2.w.emax = gap; if (gap > N2.s.emax) N2.s.emax = gap; }
    else       { N2.w.l++; N2.s.l++; if (gap > N2.w.lmax) N2.w.lmax = gap; if (gap > N2.s.lmax) N2.s.lmax = gap; }
}
__attribute__((cold, noinline)) static void n2_wake(uint64_t d)   /* under Q.mtx; only after the ring ran empty */
{
    if (d > N2.w.wmax) N2.w.wmax = d;
    if (d > N2.s.wmax) N2.s.wmax = d;
    N2.tsig = 0;
}
/*C9>*/
static void *aq_worker(void *arg)
{
    static int16_t local[N64AQ_GRAIN_FRAMES * 2];
    (void)arg;
/*<C9*/    uint64_t n2_ret = 0, n2_gap = 0; int n2_empty = 0;   /* V1_C9 N2c */
/*C9>*/    n64t_mutex_lock(&Q.mtx);
    for (;;) {
        if (Q.count == 0u && !Q.quit) {
            uint64_t t0 = n64t_ticks();
            if (Q.started_output) Q.st.empty_waits++;
/*<C9*/            n2_empty = 1;                           /* V1_C9 N2c */
/*C9>*/            while (Q.count == 0u && !Q.quit) {
                Q.worker_waiting = 1;
                n64t_cond_wait(&Q.cv_data, &Q.mtx);
                Q.worker_waiting = 0;
            }
            if (Q.started_output) Q.st.empty_ticks += n64t_ticks() - t0;
/*<C9*/            if (N2.tsig && !Q.quit) n2_wake(n64t_ticks() - N2.tsig);   /* V1_C9 N2c */
/*C9>*/        }
        if (Q.quit) { Q.st.dropped += Q.count; Q.count = 0u; break; }
        memcpy(local, Q.ring[Q.tail], sizeof local);
        Q.tail = (Q.tail + 1u) % Q.cap; Q.count--;
        if (Q.emu_waiting) n64t_cond_signal(&Q.cv_space);
        n64t_mutex_unlock(&Q.mtx);
/*<C9*/        if (n2_ret) n2_gap = n64t_ticks() - n2_ret;   /* V1_C9 N2c: from the last port return to this call */
/*C9>*/        (void)Q.sink(local);                         /* blocks on the port: outside the lock */
/*<C9*/        n2_ret = n64t_ticks();                      /* V1_C9 N2c */
/*C9>*/        n64t_mutex_lock(&Q.mtx);
        Q.started_output = 1;
        Q.st.grains_out++;
/*<C9*/        if (n2_gap > N2.thr) n2_fold(n2_gap, n2_empty);   /* V1_C9 N2c */
        n2_empty = 0; n2_gap = 0;
/*C9>*/    }
    n64t_mutex_unlock(&Q.mtx);
    return 0;
}

int n64aq_start(int (*sink)(const int16_t *grain), uint32_t capacity)
{
    memset(&Q, 0, sizeof Q);
    Q.sink = sink;
/*<C9*/    n2_start();                                      /* V1_C9 N2c: before the worker exists */
/*C9>*/    if (capacity < 2u) capacity = 2u;
    if (capacity > N64AQ_MAX_GRAINS) capacity = N64AQ_MAX_GRAINS;
    Q.cap = capacity; Q.st.capacity = capacity; Q.st.fill_min = 0xFFFFFFFFu;
    if (!n64t_ready() || n64t_mutex_init(&Q.mtx) != 0) return -1;
    if (n64t_cond_init(&Q.cv_data) != 0) { n64t_mutex_destroy(&Q.mtx); return -1; }
    if (n64t_cond_init(&Q.cv_space) != 0) { n64t_cond_destroy(&Q.cv_data); n64t_mutex_destroy(&Q.mtx); return -1; }
    Q.stack_bytes = 0; Q.stack = n64t_stack_alloc(&Q.stack_bytes);
    if (n64t_thread_create_stack(&Q.th, aq_worker, 0, "n64_audio", Q.stack, Q.stack_bytes) != 0) {
        n64t_cond_destroy(&Q.cv_space); n64t_cond_destroy(&Q.cv_data); n64t_mutex_destroy(&Q.mtx);
        n64t_stack_free(Q.stack); Q.stack = 0;
        return -1;
    }
    Q.live = 1; Q.st.worker = 1;
    (void)n64t_set_priority(Q.th, N64AQ_PRIO);       /* refill the 1-grain port queue promptly; mostly blocked */
    return 0;
}

int n64aq_push(const int16_t *grain)
{
    if (!Q.live) { Q.st.grains_in++; Q.st.grains_out++; return Q.sink ? Q.sink(grain) : 0; }
    n64t_mutex_lock(&Q.mtx);
    Q.st.grains_in++;
    if (Q.count == Q.cap) {
        uint64_t t0 = n64t_ticks();
        Q.st.full_waits++;
        while (Q.count == Q.cap && !Q.quit) {
            Q.emu_waiting = 1;
            n64t_cond_wait(&Q.cv_space, &Q.mtx);
            Q.emu_waiting = 0;
        }
        Q.st.full_ticks += n64t_ticks() - t0;
    }
    if (!Q.quit) {
        memcpy(Q.ring[Q.head], grain, sizeof Q.ring[0]);
        Q.head = (Q.head + 1u) % Q.cap; Q.count++;
/*<C9*/        if (Q.worker_waiting) N2.tsig = n64t_ticks();   /* V1_C9 N2c: the worker's wake-up starts here */
/*C9>*/        if (Q.worker_waiting) n64t_cond_signal(&Q.cv_data);
    } else Q.st.dropped++;
    Q.st.fill_sum += Q.count; Q.st.fill_n++;
    if (Q.count < Q.st.fill_min) Q.st.fill_min = Q.count;
    if (Q.count > Q.st.fill_max) Q.st.fill_max = Q.count;
    n64t_mutex_unlock(&Q.mtx);
    return 0;
}

void n64aq_stop(void)
{
    if (!Q.live) return;
/*<C9*/    n2_stop();                                       /* V1_C9 N2c: the worker's priority read back (only) */
/*C9>*/    n64t_mutex_lock(&Q.mtx);
    Q.quit = 1;
    n64t_cond_broadcast(&Q.cv_data);
    n64t_cond_broadcast(&Q.cv_space);
    n64t_mutex_unlock(&Q.mtx);
    if (n64t_thread_join(Q.th) == 0) Q.st.joined = 1;
/*<C9*/    n2_session();                                    /* V1_C9 N2c */
/*C9>*/    n64t_cond_destroy(&Q.cv_space); n64t_cond_destroy(&Q.cv_data); n64t_mutex_destroy(&Q.mtx);
    if (Q.st.joined) { n64t_stack_free(Q.stack); Q.stack = 0; }   /* never free a stack a live thread may still use */
    Q.live = 0;
}

void n64aq_get_stats(struct n64aq_stats *s)
{
    if (!Q.live) { *s = Q.st; return; }
    n64t_mutex_lock(&Q.mtx); *s = Q.st; n64t_mutex_unlock(&Q.mtx);
}

void n64aq_window_reset(void)
{
    if (Q.live) n64t_mutex_lock(&Q.mtx);
    Q.st.fill_min = 0xFFFFFFFFu; Q.st.fill_max = 0;
    if (Q.live) n64t_mutex_unlock(&Q.mtx);
}
/*<C9*/
/* ---- V1_C9 N2c: reports (measurement only; the worker's priority is never changed here) ---- */
__attribute__((cold, noinline)) static unsigned long long n2_us(uint64_t t) { return N2.hz ? (unsigned long long)(t * 1000000ull / N2.hz) : 0ull; }
__attribute__((cold)) static void n2_start(void)     /* n64aq_start, before the worker is created */
{
    memset(&N2, 0, sizeof N2);
    N2.hz = n64t_ticks_per_sec();
    N2.thr = N2.hz * 256u / 48000u;                  /* one 256-frame block: 5.33 ms (D1's threshold) */
    N2.from = 1u;
}
__attribute__((cold)) void n64aq_n2_window(uint32_t frames)   /* the emulation thread, at each pacing report */
{
    struct n2c w;
    int p = -1, rc;
    if (!Q.live) return;
    n64t_mutex_lock(&Q.mtx); w = N2.w; memset(&N2.w, 0, sizeof N2.w); n64t_mutex_unlock(&Q.mtx);
    rc = n64t_get_priority(Q.th.h, &p);
    printf(C9S(N2WF), (unsigned)N2.from, (unsigned)frames, (unsigned)w.e, n2_us(w.emax), (unsigned)w.l, n2_us(w.lmax), n2_us(w.wmax), p, (unsigned)rc);
    N2.from = frames + 1u;
}
__attribute__((cold)) static void n2_stop(void)       /* n64aq_stop, before the worker is told to quit: read back only */
{
    int p = -1, rc = n64t_get_priority(Q.th.h, &p);
    printf(C9S(N2XF), p, (unsigned)rc, N64AQ_PRIO, rc == 0 && p == N64AQ_PRIO ? "VERIFIED" : "NOT VERIFIED");
}
__attribute__((cold)) static void n2_session(void)   /* n64aq_stop, after the worker was joined */
{
    printf(C9S(N2SF), (unsigned)N2.s.e, n2_us(N2.s.emax), (unsigned)N2.s.l, n2_us(N2.s.lmax), n2_us(N2.s.wmax));
}
/*C9>*/