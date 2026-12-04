#ifndef LUAPORT_TRACER_H
#define LUAPORT_TRACER_H

/* REV3.17g3b -- universal neon-tracer runtime, shared between the frontend and
 * every emulator consumer. Header-only (static inline) so no Makefile edits
 * are needed for future consumers: include this header, call the three
 * functions, and the launch block's tracer record (see luaport_launch.h) is
 * the shared contract.
 *
 * Scalar fb parameters (pixels / w / h / pitch) instead of a local fb struct
 * so we avoid pulling in each caller's own fb_t typedef. All functions are
 * pure on their inputs except the one explicitly mutated buffer; no globals,
 * no allocation, no platform calls. */

#include "luaport_launch.h"

#define LFX_TRACER_R     28                /* stamp bbox half-size; see restore/stamp */

/* The baked splash's neon line is a Catmull-Rom spline (tension 0.5) through
   nine fixed control points, defined in native/apps/guirev2/launch_fx.c under
   lfx_cx[]/lfx_cy[]. The tracer dot MUST traverse the same spline so it rests
   on the baked line pixel-exact rather than swinging through its own curve.
   Keep these two tables in lockstep with launch_fx.c (verified by both the
   g3b hardware video and the offline alignment regression). */
#define LFXT_CURVE_N 9
static const short lfxt_cx[LFXT_CURVE_N] = { 258, 480, 720, 912, 1128, 1260, 1380, 1536, 1656 };
static const short lfxt_cy[LFXT_CURVE_N] = { 622, 564, 408, 350,  442,  510,  541,  474,  298 };

/* ---- 32-bit integer helpers (bit-exact across compilers) ----------------- */

static inline int lfxt__clamp_q16(int v) {
    if (v < 0) return 0;
    if (v > 65536) return 65536;
    return v;
}

/* Catmull-Rom (tension 0.5) through (P0, P1, P2, P3) at t in Q10 [0..1024].
   Returns the component in integer pixels, matching launch_fx.c's
   lfx_curve_point exactly. The bake and the tracer use the same math so that
   the animated dot lies on the baked line within the sub-pixel coverage of
   the bake. */
static inline int lfxt__catmull_q10(int P0, int P1, int P2, int P3, int t_q10) {
    long long t  = t_q10;
    long long t2 = (t * t) >> 10;
    long long t3 = (t2 * t) >> 10;
    long long p0 = P0, p1 = P1, p2 = P2, p3 = P3;
    long long v  = 2 * p1 * 1024
                 + (-p0 + p2) * t
                 + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t2
                 + (-p0 + 3 * p1 - 3 * p2 + p3) * t3;
    /* v is 2 x pixel x Q10 = pixel x 2048; return integer pixel. */
    return (int)(v / 2048);
}

static inline int lfxt__smoothstep_q16(int x) {
    x = lfxt__clamp_q16(x);
    long long x2 = ((long long)x * x) >> 16;
    long long three_minus_two_x = (long long)(3 * 65536) - 2 * (long long)x;
    long long v = (x2 * three_minus_two_x) >> 16;
    if (v < 0) v = 0;
    if (v > 65536) v = 65536;
    return (int)v;
}

static inline unsigned int lfxt__lerp_argb(unsigned int a, unsigned int b, int u_q16) {
    unsigned int ua = (unsigned int)lfxt__clamp_q16(u_q16);
    unsigned int ia = (unsigned int)(65536 - (int)ua);
    unsigned int rb_a = a & 0x00FF00FFu, rb_b = b & 0x00FF00FFu;
    unsigned int g_a  = a & 0x0000FF00u, g_b  = b & 0x0000FF00u;
    unsigned int rb = ((rb_a * ia + rb_b * ua) >> 16) & 0x00FF00FFu;
    unsigned int g  = ((g_a  * ia + g_b  * ua) >> 16) & 0x0000FF00u;
    return 0xFF000000u | rb | g;
}

/* ---- API ----------------------------------------------------------------- */

/* Compute the dot center (in splash-plate pixels) and color at absolute time
   now_us. Ping-pong motion over the ENTIRE Catmull-Rom spline (eight segments
   between the nine points) whose control points are duplicated above from
   launch_fx.c. Period = trc_cycle_us (1.8 s by default; half forward, half
   back). The trc_path_x / trc_path_y fields of the launch-block record are
   unused by this version -- the shape is defined by the shared tables so the
   animated dot sits exactly on the baked line. */
static inline void lfx_tracer_dot(const struct lpl_block *blk,
                                  unsigned long long now_us,
                                  int *out_cx, int *out_cy,
                                  unsigned int *out_argb) {
    /* Default (if the record is absent): rest on the baked tracer anchor. */
    int cx = lfxt_cx[4], cy = lfxt_cy[4];
    unsigned int argb = 0xFF00E5FFu;
    if (blk && blk->trc_magic == LPL_TRACER_MAGIC && blk->trc_cycle_us) {
        unsigned long long elapsed_us =
            (now_us > blk->trc_start_us) ? (now_us - blk->trc_start_us) : 0;
        unsigned int cyc = blk->trc_cycle_us;
        unsigned long long phase_us = elapsed_us % cyc;
        int u_q16 = (int)((phase_us * 65536ull + (cyc / 2)) / cyc);
        if (u_q16 > 65536) u_q16 = 65536;
        int tri_q16 = (u_q16 < 32768) ? (u_q16 * 2) : ((65536 - u_q16) * 2);
        if (tri_q16 < 0) tri_q16 = 0;
        if (tri_q16 > 65536) tri_q16 = 65536;
        int t_q16 = lfxt__smoothstep_q16(tri_q16);
        /* Map t in [0, 1] to (segment index, t within segment) across all
           LFXT_CURVE_N - 1 = 8 segments of the spline. */
        int scaled = (int)(((long long)t_q16 * (LFXT_CURVE_N - 1) + 32768) >> 0);  /* Q16 scaled by 8 */
        int seg = scaled / 65536;
        int t_in_seg_q16 = scaled - seg * 65536;
        if (seg >= LFXT_CURVE_N - 1) { seg = LFXT_CURVE_N - 2; t_in_seg_q16 = 65536; }
        int t_in_seg_q10 = t_in_seg_q16 >> 6;                       /* Q16 -> Q10 */
        int i0 = seg > 0 ? seg - 1 : 0;
        int i1 = seg;
        int i2 = seg + 1;
        int i3 = (seg + 2 < LFXT_CURVE_N) ? (seg + 2) : (LFXT_CURVE_N - 1);
        cx = lfxt__catmull_q10(lfxt_cx[i0], lfxt_cx[i1], lfxt_cx[i2], lfxt_cx[i3], t_in_seg_q10);
        cy = lfxt__catmull_q10(lfxt_cy[i0], lfxt_cy[i1], lfxt_cy[i2], lfxt_cy[i3], t_in_seg_q10);
        argb = lfxt__lerp_argb(blk->trc_color_start, blk->trc_color_end, t_q16);
    }
    if (out_cx)  *out_cx  = cx;
    if (out_cy)  *out_cy  = cy;
    if (out_argb) *out_argb = argb;
}

/* Stamp the dot (10-px core + smoothstep halo to LFX_TRACER_R) at (cx, cy) on
   dst, additive-saturate with whatever is already there. Clipped to dst bounds.
   Caller supplies dst in scalar form (pixels + w + h + pitch in pixels). */
static inline void lfx_tracer_stamp(unsigned int *dst_pixels,
                                    int w, int h, int pitch,
                                    int cx, int cy, unsigned int argb) {
    if (!dst_pixels) return;
    const int R = LFX_TRACER_R;
    const int R2 = R * R;
    int x0 = cx - R, y0 = cy - R, x1 = cx + R, y1 = cy + R;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= w) x1 = w - 1;
    if (y1 >= h) y1 = h - 1;
    if (x0 > x1 || y0 > y1) return;
    unsigned int cr = (argb >> 16) & 0xFFu;
    unsigned int cg = (argb >>  8) & 0xFFu;
    unsigned int cb = (argb      ) & 0xFFu;
    for (int y = y0; y <= y1; y++) {
        unsigned int *row = dst_pixels + (long long)y * pitch;
        for (int x = x0; x <= x1; x++) {
            int dx = x - cx, dy = y - cy;
            int d2 = dx * dx + dy * dy;
            if (d2 > R2) continue;
            int a_q8;
            if (d2 <= 100) {
                a_q8 = 256;
            } else {
                int u_q8 = ((R2 - d2) * 256) / (R2 - 100);
                if (u_q8 < 0) u_q8 = 0;
                if (u_q8 > 256) u_q8 = 256;
                int s = (u_q8 * u_q8) >> 8;
                s = (s * (768 - 2 * u_q8)) >> 8;
                if (s < 0) s = 0;
                if (s > 256) s = 256;
                a_q8 = (s * 180) >> 8;
            }
            if (a_q8 <= 0) continue;
            unsigned int p = row[x];
            unsigned int pr = (p >> 16) & 0xFFu;
            unsigned int pg = (p >>  8) & 0xFFu;
            unsigned int pb = (p      ) & 0xFFu;
            unsigned int nr = pr + ((cr * (unsigned int)a_q8) >> 8); if (nr > 255) nr = 255;
            unsigned int ng = pg + ((cg * (unsigned int)a_q8) >> 8); if (ng > 255) ng = 255;
            unsigned int nb = pb + ((cb * (unsigned int)a_q8) >> 8); if (nb > 255) nb = 255;
            row[x] = 0xFF000000u | (nr << 16) | (ng << 8) | nb;
        }
    }
}

/* Copy a (2 * LFX_TRACER_R + 1)^2 square centered at (cx, cy) from src to
   dst. Both buffers must share w/h/pitch. Clipped. Used to undraw the
   previous dot by restoring pristine pixels from fb1 onto fb0. */
static inline void lfx_tracer_restore(unsigned int *dst_pixels,
                                      const unsigned int *src_pixels,
                                      int w, int h, int pitch,
                                      int cx, int cy) {
    if (!dst_pixels || !src_pixels) return;
    const int R = LFX_TRACER_R;
    int x0 = cx - R, y0 = cy - R, x1 = cx + R, y1 = cy + R;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= w) x1 = w - 1;
    if (y1 >= h) y1 = h - 1;
    if (x0 > x1 || y0 > y1) return;
    int row_bytes = (x1 - x0 + 1) * (int)sizeof(unsigned int);
    for (int y = y0; y <= y1; y++) {
        unsigned int *d = dst_pixels + (long long)y * pitch + x0;
        const unsigned int *s = src_pixels + (long long)y * pitch + x0;
        __builtin_memcpy(d, s, row_bytes);
    }
}

#endif
