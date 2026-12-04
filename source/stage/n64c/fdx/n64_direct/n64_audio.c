/* N64 CONSOLE (EXPERIMENTAL, Claude 2026-11-27) -- the core's stereo s16 output, resampled to LUAp0rt's 48 kHz session
 * audio port in 256-frame grains (plat_audio_submit, runtime_patch/audio.c; the same service the PS1 and SNES
 * consumers feed). The core reports its rate in retro_get_system_av_info (and again through SET_SYSTEM_AV_INFO when a
 * game changes the AI rate); linear interpolation, one phase accumulator, no state lost across calls.
 * plat_audio_submit blocks until the port has room, so audio paces the emulation, as for PS1.
 * R3: grains go to n64_audio_set_sink()'s sink -- the audio queue, whose worker does the blocking port write.
 * GPL-2.0-or-later. */
#include <stdint.h>
#include <stddef.h>

int plat_audio_submit(const int16_t *grain);
/* R3: where finished grains go -- the audio queue (n64_aq.c) while it runs, else the port directly (R2) */
static int (*sink)(const int16_t *grain) = plat_audio_submit;
void n64_audio_set_sink(int (*s)(const int16_t *grain)) { sink = s ? s : plat_audio_submit; }

#define N64A_OUT_RATE 48000.0
#define N64A_GRAIN    256

static int16_t grain[N64A_GRAIN * 2];
static unsigned fill;
static double phase;                  /* position of the next output frame between prev (0) and cur (1) */
static int16_t prev_l, prev_r;
static int up;
static unsigned long long frames_in, frames_out, grains;

void n64_audio_begin(int port_up) { up = port_up; fill = 0; phase = 0.0; prev_l = prev_r = 0; frames_in = frames_out = grains = 0; }

/* rate: the core's current output rate (Hz). Returns frames (always all of them: never back-pressure the core). */
size_t n64_audio_push(const int16_t *s, size_t frames, double rate)
{
    double step = (rate > 1000.0 ? rate : 32000.0) / N64A_OUT_RATE;   /* input frames per output frame */
    frames_in += frames;
    if (!up) return frames;
    for (size_t i = 0; i < frames; i++) {
        int16_t l = s[2 * i], r = s[2 * i + 1];
        while (phase < 1.0) {
            grain[2 * fill]     = (int16_t)(prev_l + (l - prev_l) * phase);
            grain[2 * fill + 1] = (int16_t)(prev_r + (r - prev_r) * phase);
            phase += step; frames_out++;
            if (++fill == N64A_GRAIN) { (void)sink(grain); fill = 0; grains++; }
        }
        phase -= 1.0;
        prev_l = l; prev_r = r;
    }
    return frames;
}

void n64_audio_stats(unsigned long long *in, unsigned long long *out, unsigned long long *g)
{ if (in) *in = frames_in; if (out) *out = frames_out; if (g) *g = grains; }
