/* LUAp0rt V1_C7 D1 (Claude Opus 5.5, 2026-12-01) -- the PS5 sound-port deadline meter. DIAGNOSTIC ONLY.
 *
 * Included by the V1_C7 staged copy of native/runtime_patch/audio.c (tools/d1_patch.py); the PC unit test
 * (tests/d1_meter_test.c) includes it with a synthetic clock. Nothing that is played changes: the meter reads the clock
 * before and after each blocking port submit and counts. Freestanding: no libc.
 *
 * Why (hw/AUD1_INVESTIGATION.md, E12): the PS5 port holds at most two 256-frame blocks (~10.7 ms) and sceAudioOutOutput
 * blocks until the previous block has been taken. A producer that comes back late is audible, yet leaves no trace in any
 * of our own queue counters. The meter measures the producer's side of that deadline, per port submit:
 *   gap       the time from one submit RETURNING to the next submit being CALLED: the producer's own time (mixing,
 *             emulating, waiting on its own queue). During a gap the port plays only what it already holds.
 *   > 1 block  (5.33 ms)  the port's cushion fell below one block: a near miss;
 *   > 2 blocks (10.67 ms) the port ran dry -- it holds at most two blocks -- an audible gap; "excess" sums the time past
 *             two blocks (a lower bound of the silence);
 *   no wait   a submit that returned in under 0.5 ms: the port had room, i.e. it was not full (the producer was behind).
 * One producer thread submits at a time (the frontend mixer, the N64 sound worker, the SNES main loop); it only adds to
 * counters (relaxed atomics) and never prints. Reports run on the main thread. */
#ifndef LUAPORT_D1_METER_H
#define LUAPORT_D1_METER_H

typedef unsigned long long d1u64;
struct d1_counts { d1u64 calls, nowait, late1, late2, excess; };   /* excess in ticks */
struct d1_meter {
    d1u64 hz, b1, b2, t_nowait;      /* ticks per second; one block, two blocks, the no-wait threshold (ticks) */
    d1u64 last;                      /* the previous submit's return (0 = none yet) */
    struct d1_counts tot, seen;      /* totals; the totals at the last window report */
    d1u64 gmax, wmax;                /* the longest gap: whole run, current window (ticks) */
    unsigned ticks;                  /* window report decimation (main thread) */
};

#define D1_LD(x) __atomic_load_n(&(x), __ATOMIC_RELAXED)
#define D1_ADD(x, v) ((void)__atomic_add_fetch(&(x), (v), __ATOMIC_RELAXED))

static inline void d1_init(struct d1_meter *m, d1u64 hz)   /* m: a zeroed (static) meter */
{
    m->hz = hz;
    m->b1 = hz * 256u / 48000u;      /* one 256-frame block at 48 kHz: 5.333 ms */
    m->b2 = 2u * m->b1;
    m->t_nowait = hz / 2000u;        /* 0.5 ms */
}

/* the producer, after each submit: t0 = clock before the call, t1 = clock after it returned */
static inline void d1_note(struct d1_meter *m, d1u64 t0, d1u64 t1)
{
    if (!m->hz) return;
    if (m->last && t0 > m->last) {
        d1u64 g = t0 - m->last;
        if (g > m->b1) D1_ADD(m->tot.late1, 1u);
        if (g > m->b2) { D1_ADD(m->tot.late2, 1u); D1_ADD(m->tot.excess, g - m->b2); }
        if (g > D1_LD(m->gmax)) __atomic_store_n(&m->gmax, g, __ATOMIC_RELAXED);
        if (g > D1_LD(m->wmax)) __atomic_store_n(&m->wmax, g, __ATOMIC_RELAXED);
    }
    if (t1 - t0 < m->t_nowait) D1_ADD(m->tot.nowait, 1u);
    D1_ADD(m->tot.calls, 1u);
    m->last = t1;
}

static inline d1u64 d1_us(const struct d1_meter *m, d1u64 ticks) { return m->hz ? ticks * 1000000ull / m->hz : 0u; }

/* the main thread: the counts since the previous window; returns the window's longest gap (ticks) and starts a new one */
static inline d1u64 d1_window(struct d1_meter *m, struct d1_counts *w)
{
    struct d1_counts now;
    now.calls = D1_LD(m->tot.calls); now.nowait = D1_LD(m->tot.nowait); now.late1 = D1_LD(m->tot.late1);
    now.late2 = D1_LD(m->tot.late2); now.excess = D1_LD(m->tot.excess);
    w->calls = now.calls - m->seen.calls; w->nowait = now.nowait - m->seen.nowait; w->late1 = now.late1 - m->seen.late1;
    w->late2 = now.late2 - m->seen.late2; w->excess = now.excess - m->seen.excess;
    m->seen = now;
    return __atomic_exchange_n(&m->wmax, 0u, __ATOMIC_RELAXED);
}

/* the main thread, after the producer has stopped: the whole run */
static inline d1u64 d1_total(struct d1_meter *m, struct d1_counts *t)
{
    t->calls = D1_LD(m->tot.calls); t->nowait = D1_LD(m->tot.nowait); t->late1 = D1_LD(m->tot.late1);
    t->late2 = D1_LD(m->tot.late2); t->excess = D1_LD(m->tot.excess);
    return D1_LD(m->gmax);
}

#endif
