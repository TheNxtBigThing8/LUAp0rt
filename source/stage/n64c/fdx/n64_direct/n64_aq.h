/* N64 R3 (EXPERIMENTAL, Claude 2026-11-27) -- the audio queue: the emulation thread hands 256-frame grains to a bounded
 * ring; one output worker thread drains it into the PS5 audio port (sceAudioOutOutput blocks there, not in the frame).
 * GPL-2.0-or-later. */
#ifndef N64_AQ_H
#define N64_AQ_H
#include <stdint.h>

#define N64AQ_GRAIN_FRAMES 256u                     /* one PS5 port grain: 256 stereo s16 frames */
#define N64AQ_MAX_GRAINS   32u
#ifndef N64AQ_PRIO
#define N64AQ_PRIO         600                       /* the audio worker: more urgent than the default 700 (lower = sooner) */
#endif

struct n64aq_stats {
    uint32_t capacity;                               /* grains the ring holds */
    int      worker;                                 /* 1 = output worker running (else grains go straight to the port) */
    uint32_t joined;                                 /* 1 = worker joined at stop */
    uint64_t grains_in, grains_out;                  /* grains queued by the emulation / written to the port */
    uint64_t full_waits, full_ticks;                 /* the emulation waited for room (pacing: it ran ahead of real time) */
    uint64_t empty_waits, empty_ticks;               /* the worker found the ring empty after the first grain (emulation behind) */
    uint64_t fill_sum, fill_n;                       /* ring fill sampled at every push (average = fill_sum / fill_n) */
    uint32_t fill_min, fill_max;
    uint64_t dropped;                                /* grains discarded at stop (never played) */
};

/* sink: the blocking port write (console: plat_audio_submit). capacity: ring size in grains (2..N64AQ_MAX_GRAINS).
 * Returns 0 with the worker running, -1 without (threads unavailable): n64aq_push then writes straight to the sink. */
int  n64aq_start(int (*sink)(const int16_t *grain), uint32_t capacity);   /* worker stack from n64t_stack_alloc */
int  n64aq_push(const int16_t *grain);              /* the n64_audio.c sink while the queue runs */
void n64aq_stop(void);                              /* stop and join the worker; unplayed grains are dropped */
void n64aq_get_stats(struct n64aq_stats *s);
void n64aq_window_reset(void);                       /* restart fill_min / fill_max for the next log window */
/*<C9*/void n64aq_n2_window(uint32_t frames);               /* V1_C9 N2c: the 30 s window line (measurement only) */
/*C9>*/#endif
