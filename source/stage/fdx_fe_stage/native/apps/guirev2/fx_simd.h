#ifndef GUIREV2_FX_SIMD_H
#define GUIREV2_FX_SIMD_H

/* C4: SSE2 full-screen kernels for the launch transition.
 *
 * C3 hardware (FRONTEND_UI_POLISH_C3, 2026-11-18 UDP log) measured the launch:
 *   POP   frames 33 ms (cpu ~18.2 ms vs ~13.6 ms idle on the same page): the C3
 *         spotlight was a scalar per-pixel pass over the whole frame, PLUS the
 *         usual shadow->framebuffer copy -- two full-screen passes.
 *   FADE  ~37 ms per frame: a scalar two-source blend of 2,073,600 pixels.
 * These kernels do 4 pixels per step with 16-bit lanes (pmullw), and FUSE the
 * spotlight into the copy that already happens every frame.
 *
 * Weights are Q8 (0..256), one u16 per column (C4R1: was 4 per column; the
 * kernel now expands them in registers -- 3.75 KB instead of 15 KB of .bss).
 * Overflow rule for the mix: wa + wb <= 256 -> every 16-bit lane stays
 * <= 255*256 = 65280. Output alpha is always 0xFF (opaque framebuffer).
 * Pure functions; the hosted harness compares them with the scalar
 * references bit for bit. */

#ifdef LUAPORT_UI_HOSTED
#include "tools/ui_harness_shim.h"
#else
#include "../../../../LUAp0rtRuntimePOC/LUAport_Reusable_Runtime_layer/runtime/core.h"
#endif

/* Spotlight weights: columns inside [cx-half, cx+half] keep 256; beyond, the
 * weight falls over `ramp` px to 256-depth. Each weight is then scaled by
 * scale/256 (scale 256 = spotlight only). w1 holds w entries.
 * Returns the band [*x0, *x1) whose combined weight is exactly 256 (copy as is). */
void fx_cols_spot(u16 *w1, int w, int cx, int half, int ramp, int depth, int scale, int *x0, int *x1);

/* dst = src * w1[x] / 256 per channel, except [x0, x1) which is copied as is. */
void fx_copy_cols(u32 *dst, const u32 *src, int w, int h, int pitch, const u16 *w1, int x0, int x1);

/* dst = (a * wa1[x] + b * wb) / 256 per channel; wa1[x] + wb <= 256. */
void fx_mix_cols(u32 *dst, const u32 *a, const u32 *b, int w, int h, int pitch, const u16 *wa1, int wb);

/* ---- C4R2: descending light sweep in the pop (fused into the same copy) ----
 * A soft horizontal band of light travels down the screen. Its row profile is a
 * comet: a long tail rising toward the head, a short fall after it. Each lit row
 * adds light where the spotlight is open: W = w + (w - base) * g_c / 256 per
 * channel (g_c = gain x tint), so the side columns (w = base) get none and the
 * selected cover gets the most. Rows the band does not touch run the unchanged
 * C4R1 path; only the band's rows x the open span pay for the extra multiply. */
typedef struct {
    int on;                 /* 0: identical to fx_copy_cols */
    int head_y;             /* band head row */
    int tail, lead;         /* profile extent above / below the head (rows, >= 1) */
    int gain;               /* peak gain, Q8 (0..256 = up to +100 % of the open span) */
    int tint_r, tint_g, tint_b;   /* per-channel share of the gain, Q8 */
    int add_r, add_g, add_b;      /* additive light at full strength on the open centre (0..255), scaled like the gain */
    int base;               /* the spotlight's outer weight (256 - depth) */
    int lx0, lx1;           /* columns that can be lit: the open span incl. its ramps */
} fx_light_t;
int  fx_light_row(const fx_light_t *L, int y);           /* gain for row y, 0..L->gain */
int  fx_smoother_q8(int p);                               /* smootherstep, Q8 in/out */
/* the pop's sweep at pop_ms of pop_total_ms: head eases from above the screen to end_y; strength rises
   over the first fifth and is exactly 0 from pop_total_ms on (L->on = 0) */
void fx_sweep(fx_light_t *L, int pop_ms, int pop_total_ms, int end_y, int gain, int tail, int lead,
              int cx, int half, int ramp, int depth);
void fx_copy_spot(u32 *dst, const u32 *src, int w, int h, int pitch, const u16 *w1, int x0, int x1, const fx_light_t *L);

/* ---- C4R2: the splash arrives as a descending reveal (fade phase) ----
 * One row at a time: dst = sat(a * ((wa1[x] * ra) >> 8) / 256 + b * rb / 256),
 * ra 0..256 (page weight of this row, before the per-column spotlight),
 * rb 0..512 (splash weight of this row; > 256 = the glowing reveal front).
 * fx_reveal_row gives (ra, rb) for row y at progress p (Q8): the front moves from
 * above the screen (p 0: ra 256, rb 0 everywhere) to below it (p 256: ra 0,
 * rb 256 everywhere), so the first frame equals the last pop frame and the last
 * equals the splash exactly. */
void fx_mix_row(u32 *dst, const u32 *a, const u32 *b, int w, const u16 *wa1, int ra, int rb);
void fx_reveal_row(int y, int h, int p_q8, int feather, int glow_h, int glow_q8, int *ra, int *rb);
/* the reveal's progress for linear time t (Q8): half linear, half smoothstep -- the front enters at once and
   moves at a steady pace, settling gently (0 -> 0, 256 -> 256, monotonic) */
int  fx_reveal_ease(int t_q8);

/* scalar references (harness) */
void fx_ref_copy_spot(u32 *dst, const u32 *src, int w, int h, int pitch, const u16 *w1, int x0, int x1, const fx_light_t *L);
void fx_ref_mix_row(u32 *dst, const u32 *a, const u32 *b, int w, const u16 *wa1, int ra, int rb);
void fx_ref_copy_cols(u32 *dst, const u32 *src, int w, int h, int pitch, const u16 *w1, int x0, int x1);
void fx_ref_mix_cols(u32 *dst, const u32 *a, const u32 *b, int w, int h, int pitch, const u16 *wa1, int wb);

#endif
