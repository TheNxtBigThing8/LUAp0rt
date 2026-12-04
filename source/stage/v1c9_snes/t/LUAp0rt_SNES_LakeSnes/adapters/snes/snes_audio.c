/* LUAp0rt SNES -- adapters/snes/snes_audio.c  (see snes_audio.h)
 *
 * The core's dsp_getSamples() resamples its own ~32 kHz DSP output to ANY
 * requested frame count, so this adapter asks for the host rate directly and
 * needs no resampler of its own: 48000 / 60 = 800 stereo frames per video
 * frame, nudged by a few frames per call to hold the ring near its target
 * fill. The ring, the grain staging buffer and every counter are SNES-owned
 * statics; hardware is reached only through runtime/audio.h's
 * plat_audio_submit(). No sceAudioOut name appears in this file. */
#include <stdint.h>
#include <stdbool.h>

#include "snes.h"           /* snes_setSamples (core public API)             */
#include "audio.h"          /* plat_audio_submit (frozen generic audio port) */
#include "snes_audio.h"
/*<C9*//* V1_C9 C9 (Claude Opus 5.5, 2026-12-02): continuous sound resampling -- see snes_audio_pull below. */
#ifndef SNES_C9_CONTINUOUS
#define SNES_C9_CONTINUOUS 1
#endif
#if SNES_C9_CONTINUOUS
#include <stdio.h>
#include "apu.h"            /* Apu.dsp (read-only)                                  */
#include "dsp.h"            /* Dsp.sampleBuffer / sampleOffset: the chip's own ring  */
#define SNES_C9_RING 1024u  /* Dsp.sampleBuffer holds 0x400 stereo samples         */
static struct {
    u32 started, resyncs, lost, in, out;      /* resyncs, chip samples lost to them, consumed, frames pushed (totals) */
    u32 w_n, w_in, w_out, w_min, w_max;       /* the current 600-pull window                    */
    uint16_t rd;                              /* the next chip sample to read                  */
    double pos;                               /* fractional read position in the unread samples */
} C9;
#endif
/*C9>*/
#define RING_MASK (SNES_AUDIO_RING_FRAMES - 1u)

static s16 ring[SNES_AUDIO_RING_FRAMES * 2u];
static u32 ring_head;               /* free-running; fill == head - tail */
static u32 ring_tail;

static s16 pull_buf[SNES_AUDIO_FRAME_MAX * 2u];
static s16 grain_buf[SNES_AUDIO_GRAIN_FRAMES * 2u];

static struct snes_audio_stats S;
static u32 prefilled;

static u32 ring_fill(void) { return (u32)(ring_head - ring_tail); }

static void ring_push(s16 l, s16 r)
{
    u32 i;
    s32 al, ar;
    if (ring_fill() >= SNES_AUDIO_RING_FRAMES) {
        /* Drop the NEWEST frame: dropping the oldest could move the tail off a
           grain boundary and swap L/R. */
        S.overruns++;
        return;
    }
    i = (ring_head & RING_MASK) * 2u;
    ring[i + 0u] = l;
    ring[i + 1u] = r;
    ring_head++;
    S.produced++;
    al = (l < 0) ? -(s32)l : (s32)l;
    ar = (r < 0) ? -(s32)r : (s32)r;
    if ((u32)al > S.peak) S.peak = (u32)al;
    if ((u32)ar > S.peak) S.peak = (u32)ar;
    if (l) S.nonzero++;
    if (r) S.nonzero++;
}

void snes_audio_reset(void)
{
    u32 i;
    ring_head = 0u; ring_tail = 0u; prefilled = 0u;
    for (i = 0; i < SNES_AUDIO_RING_FRAMES * 2u; i++) ring[i] = 0;
    S.produced = 0u; S.consumed = 0u; S.grains = 0u; S.underruns = 0u;
    S.overruns = 0u; S.fill = 0u; S.fill_min = 0xFFFFFFFFu; S.fill_max = 0u;
    S.nonzero = 0u; S.peak = 0u; S.requested_last = 0u;
/*<C9*/#if SNES_C9_CONTINUOUS
    C9.started = 0u; C9.resyncs = 0u; C9.lost = 0u; C9.in = 0u; C9.out = 0u; C9.w_n = 0u; C9.w_in = 0u; C9.w_out = 0u; C9.w_min = 0u; C9.w_max = 0u;   /* V1_C9 C9 */
#endif
/*C9>*/}

/*<C9*/#if SNES_C9_CONTINUOUS
unsigned snes_audio_pull(Snes *s)
{
    u32 fill, req, n, pushed = 0u;
    s32 err;
    uint16_t now;
    double step;
    const int16_t *buf;

    (void)pull_buf;
    if (!s || !s->apu || !s->apu->dsp) return 0u;

    /* The servo, exactly as before: +-4 frames per video frame (0.5 %) from the ring fill. */
    fill = ring_fill();
    err  = (s32)fill - (s32)SNES_AUDIO_TARGET_FILL;
    req  = SNES_AUDIO_FRAME_NOMINAL;
    if (err < -256)      req = SNES_AUDIO_FRAME_NOMINAL + 4u;
    else if (err > 256)  req = SNES_AUDIO_FRAME_NOMINAL - 4u;
    if (req < SNES_AUDIO_FRAME_MIN) req = SNES_AUDIO_FRAME_MIN;
    if (req > SNES_AUDIO_FRAME_MAX) req = SNES_AUDIO_FRAME_MAX;
    step = (s->palTiming ? 641.0 : 534.0) / (double)req;   /* dsp_getSamples' ratio: 534 chip samples -> req frames */

    buf = s->apu->dsp->sampleBuffer;
    now = s->apu->dsp->sampleOffset;
    if (!C9.started) {
        C9.started = 1u;
        C9.rd = (uint16_t)(now - (s->palTiming ? 641u : 534u));   /* the first pull: the last frame's samples, as before */
        C9.pos = 0.0;
        printf("SNES C9: continuous sound resampling ON -- every sound-chip sample once, in order (no fixed 534-sample window)\n");
    }
    n = (u32)(uint16_t)(now - C9.rd);
    if (n > SNES_C9_RING - 16u) {
        /* One emulated frame produced more than the chip's ring holds (seen in Super Mario RPG scene changes: up to 1757
         * samples in one snes_runFrame). The oldest are already overwritten -- in the old path too. Take every sample the
         * ring still holds (the newest RING - 16), in order, and count the rest as lost. */
        C9.resyncs++;
        C9.lost += n - (SNES_C9_RING - 16u);
        n = SNES_C9_RING - 16u;
        C9.rd = (uint16_t)(now - n);
    }
    while (C9.pos < (double)n) {                    /* sample-and-hold, as dsp_getSamples: the chip sample at (int) pos */
        u32 k = ((u32)(uint16_t)(C9.rd + (u32)C9.pos) & (SNES_C9_RING - 1u)) * 2u;
        ring_push(buf[k + 0u], buf[k + 1u]);
        pushed++;
        C9.pos += step;
    }
    C9.pos -= (double)n;
    C9.rd = now;

    C9.in += n; C9.out += pushed;
    if (!C9.w_n || n < C9.w_min) C9.w_min = n;
    if (n > C9.w_max) C9.w_max = n;
    C9.w_in += n; C9.w_out += pushed;
    if (++C9.w_n == 600u) {
        printf("SNES C9: 600 frames: sound-chip samples in %u (per frame %u-%u), frames out %u, resyncs %u (samples lost %u)\n",
               C9.w_in, C9.w_min, C9.w_max, C9.w_out, C9.resyncs, C9.lost);
        C9.w_n = 0u; C9.w_in = 0u; C9.w_out = 0u; C9.w_min = 0u; C9.w_max = 0u;
    }
    S.requested_last = req;
    return (unsigned)req;                           /* the servo's request size, as before (SNES-A1 counts it) */
}

void snes_audio_c9_stats(struct snes_c9_stats *out)
{
    if (!out) return;
    out->started = C9.started; out->resyncs = C9.resyncs; out->lost = C9.lost; out->in = C9.in; out->out = C9.out;
    out->rd = C9.rd; out->pos = C9.pos;
}
#else
/*C9>*/unsigned snes_audio_pull(Snes *s)
{
    u32 fill, req, i;
    s32 err;

    if (!s) return 0u;

    /* Rate adaptation: the core will hand out whatever count is asked for, so
       the request itself is the servo. +-4 frames per video frame is 0.5%,
       inaudible as pitch and enough to cancel the 60 Hz vs. real vsync drift. */
    fill = ring_fill();
    err  = (s32)fill - (s32)SNES_AUDIO_TARGET_FILL;
    req  = SNES_AUDIO_FRAME_NOMINAL;
    if (err < -256)      req = SNES_AUDIO_FRAME_NOMINAL + 4u;
    else if (err > 256)  req = SNES_AUDIO_FRAME_NOMINAL - 4u;
    if (req < SNES_AUDIO_FRAME_MIN) req = SNES_AUDIO_FRAME_MIN;
    if (req > SNES_AUDIO_FRAME_MAX) req = SNES_AUDIO_FRAME_MAX;

    snes_setSamples(s, pull_buf, (int)req);
    S.requested_last = req;

    for (i = 0; i < req; i++)
        ring_push(pull_buf[i * 2u + 0u], pull_buf[i * 2u + 1u]);

    return (unsigned)req;
}
/*<C9*/#endif /* SNES_C9_CONTINUOUS (V1_C9 C9) */
/*C9>*/
unsigned snes_audio_drain(unsigned max_grains)
{
    unsigned sent = 0u;
    u32 i;

    /* One-shot prefill gate: build the cushion once, then never wait again. */
    if (!prefilled) {
        if (ring_fill() < SNES_AUDIO_TARGET_FILL) {
            S.fill = ring_fill();
            if (S.fill > S.fill_max) S.fill_max = S.fill;
            return 0u;
        }
        prefilled = 1u;
    }

    while (sent < max_grains) {
        if (ring_fill() < SNES_AUDIO_GRAIN_FRAMES) break;
        for (i = 0; i < SNES_AUDIO_GRAIN_FRAMES; i++) {
            u32 k = ((ring_tail + i) & RING_MASK) * 2u;
            grain_buf[i * 2u + 0u] = ring[k + 0u];
            grain_buf[i * 2u + 1u] = ring[k + 1u];
        }
        ring_tail += SNES_AUDIO_GRAIN_FRAMES;
        S.consumed += SNES_AUDIO_GRAIN_FRAMES;
        /* The frames leave the ring whether or not the port accepts them;
           failures are counted by runtime/audio.c. */
        if (plat_audio_submit(grain_buf) == 0) S.grains++;
        sent++;
    }
    if (sent == 0u) S.underruns++;

    S.fill = ring_fill();
    if (S.fill < S.fill_min) S.fill_min = S.fill;
    if (S.fill > S.fill_max) S.fill_max = S.fill;
    return sent;
}

void snes_audio_stats(struct snes_audio_stats *out)
{
    if (out) *out = S;
}
