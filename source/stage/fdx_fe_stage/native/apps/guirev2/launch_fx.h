#ifndef GUIREV2_LAUNCH_FX_H
#define GUIREV2_LAUNCH_FX_H

/* REV3.15g3a: the launch experience's three self-contained pieces --
 *   1. the ORIGINAL LUAp0rt launch sound, synthesised by integer DSP (nothing sampled),
 *   2. the universal loading splash, baked once per launch into a full-screen plate,
 *   3. the frozen-frame cross-fade pass that replaces the final copy to the screen.
 * Pure functions on caller-owned buffers: no globals shared with the frame loop, no
 * allocation, no platform calls. The same file builds on the PC for the previews.
 *
 * REV3.17g3b: the universal neon tracer adds three more pure functions --
 *   4. lfx_tracer_dot      -- compute dot position + color at a given time,
 *   5. lfx_tracer_stamp    -- additive core + halo stamp onto any ARGB32 buffer,
 *   6. lfx_tracer_restore  -- copy a small square from a pristine source back
 *                             into the stamp canvas (undraw the previous dot).
 * No allocation. No platform calls. Universal across consumers (GBA, SNES,
 * Dreamcast, GameCube); each consumer just calls these three inside its own
 * launch-splash held loop. See native/include/luaport_launch.h for the shared
 * `struct lpl_tracer` record. */

#include "assets.h"
#include "../../include/luaport_launch.h"

#define LFX_SND_RATE    48000u
#define LFX_SND_FRAMES  28800u          /* 0.6 s, stereo s16 interleaved -> 115,200 bytes */

/* out: LFX_SND_FRAMES * 2 samples */
void lfx_synth_launch(s16 *out);

/* text access, so this module does not depend on the frame loop's typography statics */
typedef struct {
    int (*text)(fb_t *fb, int kind, int x, int y, const char *s, u32 color);   /* y = top of the line box; returns advance */
    int (*text_w)(int kind, const char *s);
    int (*line_h)(int kind);
    int kind_title, kind_ui;
/* UX2 LOADING IDENTITY BEGIN */
#if GUIREV2_UX2_LOADING_IDENTITY
    int kind_tile;                        /* the middle text size, for a title too wide at kind_title */
    const char *title, *system;           /* the launched game's title and its system's name (either may be 0) */
    u32 system_rgb;                       /* that system's accent colour */
#endif
/* UX2 LOADING IDENTITY END */
} lfx_text_t;

/* Paints the whole plate (dst->w x dst->h, normally 1920x1080). tx may be 0 (no text). */
void lfx_bake_splash(fb_t *dst, const lfx_text_t *tx);

/* C4R2: the splash's arrival (fade phase). All drawing happens on a cached copy of a PLATE row (never on the
 * framebuffer), which is then mixed with the frozen page; when every amount reaches its rest value the plate
 * row is used untouched, so the fade still ends on the baked plate exactly.
 *   lfx_arrival       amounts at fade progress p (Q8): the wordmark's scale (logo_rel, 256 = plate size) and
 *                     opacity (logo_alpha, 256 = as baked), a bloom around it, a shine across it, and three
 *                     pulses over the loading dots. At p >= 256 everything is at rest (identity).
 *   lfx_logo_row      redraws the wordmark row y of a plate-row copy with those amounts: the plate's letters
 *                     are lifted out (background interpolated across the word box), then drawn back at
 *                     logo_rel / logo_alpha, plus bloom and shine. Returns 0 when it changed nothing.
 *   lfx_glow_row      a soft round glow (the bake's stamp) clipped to row y.
 *   lfx_splash_marks  the wordmark box and the loading dots' centre/spacing of the last bake (0 if none). */
typedef struct { int logo_rel, logo_alpha, bloom, shine, shine_cx, dot[3]; } lfx_arrival_t;
void lfx_arrival(int p, int p_wm, int wm_x, int wm_w, lfx_arrival_t *o);
int  lfx_arrival_rest(const lfx_arrival_t *a);
int  lfx_logo_row(u32 *prow, int y, int w, const lfx_arrival_t *a);
void lfx_glow_row(u32 *row, int y, int w, int cx_q4, int cy_q4, int rad_q4, u32 rgb, int peak);
int  lfx_splash_marks(int W, int H, int *wm_x, int *wm_y, int *wm_w, int *wm_h, int *dot_cx, int *dot_cy, int *dot_gap);
/* a 560 x 128 byte buffer for the wordmark's pre-blurred halo, filled by each bake (0: no halo is drawn) */
#define LFX_HALO_BYTES (560u * 128u)
void lfx_set_halo_buffer(void *buf);
/* One fade frame (C4R2): the plate is revealed top-down (fx_reveal_row: feather / glow) over the frozen page,
   which keeps its spotlight (w1, one weight per column) while it dips out. Plate rows with the wordmark or the
   loading dots are copied to `scratch` (a cached W-pixel row; 0 = no animation), animated there, and mixed
   from it -- dst (the framebuffer) is only ever written, never read. p = 0 gives the last pop frame, p = 256
   the plate exactly. */
/* C4R3: the loading beam -- the neon dot on the splash's curve (the same Catmull-Rom spline the consumer's
 * tracer follows, luaport_tracer.h). The frontend's part is drawn per ARC LENGTH, so it moves at an even
 * speed whatever the segment lengths, with a short comet trail scaled by its speed (0 at rest).
 *   lfx_beam_point   point at arc fraction s (Q16, 0 = the curve's start, 65536 = its end)
 *   lfx_beam_anchor  arc fraction of the baked tracer at rest (control point 4), Q16
 *   lfx_beam_at      the beam at fade time f_ms of fade_ms: it fades in ~450 px along the curve, sweeps back
 *                    with smootherstep easing (zero speed at both ends) and rests from fade_ms on exactly where,
 *                    and in the colour, the consumer's own tracer starts its ping-pong -- so the motion turns
 *                    there seamlessly. Drawn on top of the arrival, every frame.
 *                    b->n stamps: [0] = the head (standard tracer stamp), then the trail. */
#define LFX_BEAM_MAX 9
typedef struct { int n; int cx[LFX_BEAM_MAX], cy[LFX_BEAM_MAX]; u32 argb[LFX_BEAM_MAX]; } lfx_beam_t;
void lfx_beam_point(int s_q16, int *cx, int *cy);
int  lfx_beam_anchor(void);
void lfx_beam_rest(int *cx, int *cy);              /* the consumer tracer's position at elapsed 0 (where the beam rests) */
void lfx_beam_at(int f_ms, int fade_ms, u32 c0, u32 c1, lfx_beam_t *b);
/* note: lfx_arrival_frame's scratch must hold 2 x W pixels when a beam is passed (plate row + output row) */
void lfx_arrival_frame(u32 *dst, const u32 *page, const u32 *plate, int W, int H, const u16 *w1, int p,
                       u32 *scratch, int feather, int glow_h, int glow, const lfx_beam_t *beam);

/* dst = from * (256 - a) + to * a, a in 0..256; dst is write-only (it may be the framebuffer) */
void lfx_fade(u32 *dst, const u32 *from, const u32 *to, u32 npx, int a_q8);

/* G3b universal neon tracer -- the three functions (lfx_tracer_dot,
   lfx_tracer_stamp, lfx_tracer_restore) live as header-only static inlines
   in native/include/luaport_tracer.h so that any emulator consumer can
   include that one header without pulling in guirev2's typography and
   asset dependencies. The frontend includes it here for convenience. */
#include "../../include/luaport_tracer.h"

#endif
