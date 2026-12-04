/* LUAp0rt PS1 consumer (EXPERIMENTAL): LuaPSX src/psxaudio.c with ONE change -- the drain hands each 256-frame
 * grain to LUAp0rt's session audio service (plat_audio_submit, runtime_patch/audio.c: the port the frontend opened
 * and the consumers adopt) instead of calling sceAudioOutOutput itself. Pacing is unchanged: the submit blocks the
 * same way. GPL-2.0-or-later (derived from LuaPSX). */
/* dfsound output driver for the PS5, and the 44100 -> 48000 resampler.
 *
 * dfsound hands us finished stereo frames through a tiny interface (out.h):
 * init / finish / busy / feed. feed() is called from INSIDE the emulator, part
 * way through psxCpu->Execute(), several times per video frame and with
 * whatever sample count the SPU happened to produce. sceAudioOutOutput, on the
 * other hand, wants a fixed 256-frame grain and blocks until the buffer is
 * consumed.
 *
 * So the two cannot be connected directly: feed() fills a ring, and the main
 * loop drains whole grains from it once per frame. Anything left over stays in
 * the ring, which is what makes the rate mismatch self-correcting rather than
 * cumulative.
 *
 * The rate conversion is INTERPOLATION, not the box-filter decimation LuaMD
 * uses. That distinction matters: the Mega Drive's chips run FASTER than
 * 48kHz (53267 and 223721), so averaging groups of input samples both converts
 * the rate and anti-aliases. The PSX SPU runs SLOWER at 44100, so there are no
 * groups to average -- 48000/44100 = 1.088 output frames per input frame, and
 * a box filter would simply repeat samples, which is audible as a rough,
 * aliased edge on sustained tones. Linear interpolation between neighbouring
 * input frames is the cheap correct answer for upsampling.
 */

#include "core.h"
#include "shim.h"

#include <string.h>

#include "dfsound/out.h"

int plat_audio_submit(const s16 *grain);   /* LUAp0rt runtime (runtime_patch/audio.c) */

#define PSX_RATE  44100
#define OUT_RATE  SAMPLE_RATE      /* 48000 */

/* ~170ms of slack at 48kHz. The SPU bursts several times per frame and the
   drain happens once per frame, so the ring has to absorb a whole frame's
   production plus whatever the previous frame could not round off into a
   complete grain. */
#define RING_FRAMES 8192

static s16 ring[RING_FRAMES * 2];
static u32 ring_head, ring_tail;

/* Interpolator state: the previous input frame, and a phase accumulator
   measured in units of 1/OUT_RATE. */
static s32 prev_l, prev_r;
static u32 phase;
static int have_prev;
/* PS1 A2 BEGIN */
#ifndef PS1_A2_RATE
#define PS1_A2_RATE 0
#endif
#if PS1_A2_RATE
/* PS1-A2 audio pace. The phase is kept in units of 1/(OUT_RATE x 600); each output frame advances it by PSX_RATE x 600
   (pace 60.00: today's ratio, the same samples) or PSX_RATE x 599 (pace 59.90: 600/599 more output). The unit is the
   same for both, so the pace can change at any input frame without a discontinuity. */
#define A2_OUT  ((u32)OUT_RATE * 600u)         /* 28,800,000 */
static u32 a2_step = (u32)PSX_RATE * 600u;
void psx_a2_set_pace(int on) { a2_step = (u32)PSX_RATE * (on ? 599u : 600u); }
#endif
/* PS1 A2 END */

/* Totals, so the console log can show the ratio is right rather than merely
   that something came out. in:out should settle at 44100:48000 = 0.919. */
u64 psx_aud_in, psx_aud_out;

/* Loudest sample handed to sceAudioOut. A resampler faithfully converting
   silence passes every ratio check there is, so level is checked separately. */
s32 psx_aud_peak;

/* Filled in by main.c once sceAudioOut is open. */
static struct {
    void *gadget;
    void *audio_out;
    s32   handle;
} AUD;

void psx_audio_init(void *gadget, void *audio_out, s32 handle) {
    AUD.gadget = gadget;
    AUD.audio_out = audio_out;
    AUD.handle = handle;
}

static s16 clamp16(s32 v) {
    if (v >  32767) return  32767;
    if (v < -32768) return -32768;
    return (s16)v;
}

static void ring_push(s32 l, s32 r) {
    if (ring_head - ring_tail >= RING_FRAMES) return;   /* overrun: drop */
    u32 i = (ring_head % RING_FRAMES) * 2;
    ring[i + 0] = clamp16(l);
    ring[i + 1] = clamp16(r);
    ring_head++;
    psx_aud_out++;

    s32 al = l < 0 ? -l : l;
    s32 ar = r < 0 ? -r : r;
    if (al > psx_aud_peak) psx_aud_peak = al;
    if (ar > psx_aud_peak) psx_aud_peak = ar;
}

/* One input frame at 44100 in, zero or more output frames at 48000 out.
 *
 * Emit while the phase is short of a full output period, interpolating between
 * the previous input frame and this one; each emission advances the phase by
 * one input period. Because OUT_RATE > PSX_RATE this usually emits once and
 * occasionally twice, averaging 1.088. */
static void push_frame(s32 l, s32 r) {
    psx_aud_in++;

    if (!have_prev) {
        prev_l = l; prev_r = r;
        have_prev = 1;
        return;
    }

/* PS1 A2 BEGIN */
#if PS1_A2_RATE
    while (phase < A2_OUT) {
        s32 il = (s32)(((s64)prev_l * (A2_OUT - phase) + (s64)l * phase) / A2_OUT);
        s32 ir = (s32)(((s64)prev_r * (A2_OUT - phase) + (s64)r * phase) / A2_OUT);
        ring_push(il, ir);
        phase += a2_step;
    }
    phase -= A2_OUT;
#else
/* PS1 A2 END */
    while (phase < OUT_RATE) {
        s32 il = (s32)(((s64)prev_l * (OUT_RATE - phase) + (s64)l * phase) / OUT_RATE);
        s32 ir = (s32)(((s64)prev_r * (OUT_RATE - phase) + (s64)r * phase) / OUT_RATE);
        ring_push(il, ir);
        phase += PSX_RATE;
    }
    phase -= OUT_RATE;
/* PS1 A2 BEGIN */
#endif
/* PS1 A2 END */

    prev_l = l;
    prev_r = r;
}

/* ------------------------------------------------------- out_driver ------ */

static int ps5_init(void) {
    ring_head = ring_tail = 0;
    phase = 0;
    have_prev = 0;
    psx_aud_in = psx_aud_out = 0;
    psx_aud_peak = 0;
    memset(ring, 0, sizeof(ring));
    /* Returning 0 means "selected". SetupSound picks the first driver whose
       init succeeds, and this one is registered first. */
    return 0;
}

static void ps5_finish(void) { }

/* Bytes currently buffered. dfsound uses this to decide how much more to
   produce, so reporting a constant (as the null driver does) would make it
   produce blindly. */
static int ps5_busy(void) {
    return (int)((ring_head - ring_tail) * 4);
}

/* dfsound's buffer is signed 16-bit stereo interleaved at 44100. */
static void ps5_feed(void *buf, int bytes) {
    const s16 *p = (const s16 *)buf;
    int frames = bytes / 4;
    for (int i = 0; i < frames; i++)
        push_frame(p[i * 2 + 0], p[i * 2 + 1]);
}

void out_register_ps5(struct out_driver *drv) {
    drv->name   = "ps5";
    drv->init   = ps5_init;
    drv->finish = ps5_finish;
    drv->busy   = ps5_busy;
    drv->feed   = ps5_feed;
}

/* ----------------------------------------------------------- drain ------- */

/* Called once per video frame from the main loop. Only whole grains go out;
   the remainder stays in the ring, so a frame that produced 801.2 frames worth
   of audio does not lose the 0.2.
 *
 * sceAudioOutOutput BLOCKS until the buffer is consumed, which is what paces
 * the emulator to 59.94Hz rather than the display's 60. Returns the number of
 * grains submitted. */
int psx_lp_audio_flush(void) {
    static s16 grain[SAMPLES_PER_BUF * 2];
    int sent = 0;

    while (ring_head - ring_tail >= SAMPLES_PER_BUF) {
        for (int i = 0; i < SAMPLES_PER_BUF; i++) {
            u32 s = ((ring_tail + (u32)i) % RING_FRAMES) * 2;
            grain[i * 2 + 0] = ring[s + 0];
            grain[i * 2 + 1] = ring[s + 1];
        }
        ring_tail += SAMPLES_PER_BUF;

        if (AUD.handle >= 0) (void)plat_audio_submit(grain);   /* LUAp0rt: the session audio port */
        sent++;
    }
    return sent;
}

u32 psx_audio_queued(void) { return ring_head - ring_tail; }
