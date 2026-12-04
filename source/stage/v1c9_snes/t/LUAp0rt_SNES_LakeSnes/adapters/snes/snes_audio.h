/* LUAp0rt SNES -- adapters/snes/snes_audio.h
 *
 * The SNES -> PS5 audio bridge. The core hands out one frame of stereo s16 at
 * ANY requested count (dsp_getSamples resamples its ~32 kHz output to the
 * count asked for), so this adapter asks for the host rate directly: 48000 Hz
 * / 60 = 800 frames per video frame, nudged by +-4 to hold the ring near its
 * target fill. No separate resampler is needed. Grains of SAMPLES_PER_BUF
 * (256) frames go to runtime/audio.h's plat_audio_submit(), at most a few per
 * video frame so the blocking submit never becomes the frame pacer.
 *
 * Hardware is reached ONLY through plat_audio_submit. No sceAudioOut name here. */
#ifndef LUAPORT_SNES_AUDIO_H
#define LUAPORT_SNES_AUDIO_H

#include "core.h"
#include "snes_core.h"

#define SNES_AUDIO_HOST_HZ       48000u
#define SNES_AUDIO_FRAME_NOMINAL 800u      /* 48000 / 60                    */
#define SNES_AUDIO_FRAME_MIN     780u
#define SNES_AUDIO_FRAME_MAX     820u
#define SNES_AUDIO_RING_FRAMES   8192u     /* power of two                  */
#define SNES_AUDIO_GRAIN_FRAMES  256u      /* == SAMPLES_PER_BUF            */
#define SNES_AUDIO_TARGET_FILL   1536u     /* ~32 ms cushion                */
#define SNES_AUDIO_MAX_GRAINS    4u

struct snes_audio_stats {
    u32 produced, consumed, grains, underruns, overruns;
    u32 fill, fill_min, fill_max, nonzero, peak, requested_last;
};

void     snes_audio_reset(void);
/* Pull one video frame's worth of samples from the core into the ring. */
unsigned snes_audio_pull(Snes *s);
/* Submit up to max_grains whole grains. Returns grains sent. */
unsigned snes_audio_drain(unsigned max_grains);
void     snes_audio_stats(struct snes_audio_stats *out);
/*<C9*//* V1_C9 C9: the continuous resampler's totals (tests and diagnostics). */
struct snes_c9_stats { u32 started, resyncs, lost, in, out, rd; double pos; };
void     snes_audio_c9_stats(struct snes_c9_stats *out);
/*C9>*/
#endif
