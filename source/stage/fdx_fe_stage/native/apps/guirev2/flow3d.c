/* REV3.12 perspective cases with material. See flow3d.h. SPDX: original work. */
/* FABLE FE4 BEGIN switch */
#ifndef GUIREV2_FE4
#define GUIREV2_FE4 0
#endif
/* FABLE FE4 END */
#include "flow3d.h"
#include "space_r2.h"

static s16 g_sin[1024]; static int g_sin_ok;
static void build_sin(void) {
    const s32 M = 512;
    for (s32 i = 0; i < M; i++) {
        s64 u = (s64)i * (M - i), num = 16 * u * 16384, den = 5 * (s64)M * M - 4 * u;
        s32 v = (s32)(num / den); g_sin[i] = (s16)v; g_sin[i + M] = (s16)(-v);
    }
    g_sin_ok = 1;
}
static inline s32 sin_q14(u32 phase) { return g_sin[phase >> 22]; }
static s32 sinq(s32 deg_q8) { s64 ph = ((s64)deg_q8 * 4294967296ll) / (360 * 256); return sin_q14((u32)ph); }
static s32 cosq(s32 deg_q8) { return sinq(deg_q8 + 90 * 256); }
static s32 isqrt32(s32 v) { s32 r = 0, b = 1 << 28; if (v < 0) return 0; while (b > v) b >>= 2; while (b) { s32 t = r + b; r >>= 1; if (v >= t) { v -= t; r += b; } b >>= 2; } return r; }

void flow3d_geom(case_geom_t *g, s32 cx, s32 yc, s32 W, s32 H, s32 thick, s32 theta_deg_q8, s32 z0_q8, s32 f, s32 cam_x, s32 persp_q8)
{
    if (!g_sin_ok) build_sin();
    float s = sinq(theta_deg_q8) / 16384.0f, c = cosq(theta_deg_q8) / 16384.0f;
    float z0 = z0_q8 / 256.0f, ff = (float)f;
    float xl = -0.5f * W * c, zl = z0 - 0.5f * W * s;
    float xr =  0.5f * W * c, zr = z0 + 0.5f * W * s;
    if (zl < 64.0f) zl = 64.0f;
    if (zr < 64.0f) zr = 64.0f;
    /* off-axis term: a point at depth z on a case whose centre sits at screen
     * column cx is pulled toward the camera axis by (cx - cam_x) * (z0/z - 1) */
    float vp = (float)(cx - cam_x) * (persp_q8 / 256.0f);
    g->x0 = cx + (s32)(ff * xl / zl + vp * (z0 / zl - 1.0f)); g->x1 = cx + (s32)(ff * xr / zr + vp * (z0 / zr - 1.0f));
    g->h0 = (s32)(ff * H / zl);       g->h1 = (s32)(ff * H / zr);
    g->iz0 = (s32)(16777216.0f / zl); g->iz1 = (s32)(16777216.0f / zr);
    g->yc = yc;
    float as = s < 0 ? -s : s;
    s32 far = 256 - (s32)(90.0f * as);
    if (s > 0) { g->sh0 = 256; g->sh1 = far; } else { g->sh0 = far; g->sh1 = 256; }
    g->sx0 = g->sx1 = 0; g->near_x = s >= 0 ? g->x0 : g->x1 - 1;
    if (thick > 0) {
        int right_face = as > 0.02f ? (s < 0) : (cx < cam_x);                   /* frontal: the face toward the camera axis */
        float ex = right_face ? xr : xl, ez = right_face ? zr : zl;
        float bx = ex - thick * s, bz = ez + thick * c;
        if (bz < 64.0f) bz = 64.0f;
        s32 pa = cx + (s32)(ff * ex / ez + vp * (z0 / ez - 1.0f)), pb = cx + (s32)(ff * bx / bz + vp * (z0 / bz - 1.0f));
        s32 ha = (s32)(ff * H / ez), hb = (s32)(ff * H / bz);
        /* side face shade: lit at the near (front) edge, darker toward the back */
        if (pb < pa - 1) { g->sx0 = pb; g->sx1 = pa; g->sh_side0 = hb; g->sh_side1 = ha; g->siz0 = (s32)(16777216.0f / bz); g->siz1 = (s32)(16777216.0f / ez); g->ssh0 = 80; g->ssh1 = 170; }
        else if (pb > pa + 1) { g->sx0 = pa; g->sx1 = pb; g->sh_side0 = ha; g->sh_side1 = hb; g->siz0 = (s32)(16777216.0f / ez); g->siz1 = (s32)(16777216.0f / bz); g->ssh0 = 170; g->ssh1 = 80; }
    }
}

void flow3d_style(flow3d_style_t *st, int kind)
{
    for (int i = 0; i < 256; i++) {
        s32 v = 256;
        if (kind == 1) {                                   /* glossy: brighter top third, soft specular band */
            v = 236 + (256 - i) * 30 / 256;                /* 266 top -> 236 bottom (capped below) */
            s32 d = i - 76; if (d < 0) d = -d; if (d < 64) v += (64 - d) * 14 / 64;   /* broad, soft specular */
        } else if (kind == 2) {                            /* placeholder: printed-box material */
            v = 196 + (256 - i) * 44 / 256;                /* satin gradient, lighter toward the top */
            if (i < 40) v = 250;                           /* header stripe (accent, see stripe)       */
            if (i >= 150 && i < 222) v = 255;              /* label band                               */
            if (i == 150 || i == 221 || i == 40) v = 120;  /* printed rules                            */
        }
        st->vrow[i] = (u8)(v > 255 ? 255 : v);
    }
    for (int i = 0; i < 64; i++) { float t = i / 63.0f, b = (1.0f - t * t); st->sweep_tbl[i] = (u8)(255.0f * b * b); }   /* eased bump */
    st->stripe = kind == 2 ? 16 : 0;
    st->corner_r = kind == 2 ? 10 : 8;
    st->sweep_q16 = -(1 << 30); st->sweep_w_q16 = 120 << 16; st->sweep_peak = 0;   /* sweep_q16: screen x (Q16) of the light, off = -(1<<30) */
    st->top_edge = kind == 1 ? 0x70 : 0x40;
    st->contact = 0x80;
    st->refl_pct = 26; st->refl_alpha = 0x84;
    st->plain_spine = 0; st->edge_scale = 255;
}

static inline void blend_shade(u32 *dst, u32 s, u32 a, u32 shade) {
    if (a == 0) return;
    if (a >= 255 && shade == 256) { *dst = 0xFF000000u | (s & 0x00FFFFFFu); return; }
    u32 sr = (((s >> 16) & 0xFF) * shade) >> 8, sg = (((s >> 8) & 0xFF) * shade) >> 8, sb = ((s & 0xFF) * shade) >> 8;
    if (sr > 255) sr = 255;
    if (sg > 255) sg = 255;
    if (sb > 255) sb = 255;
    if (a >= 255) { *dst = 0xFF000000u | (sr << 16) | (sg << 8) | sb; return; }
    u32 d = *dst, inv = 255 - a;
    u32 r = (sr * a + ((d >> 16) & 0xFF) * inv) >> 8, gg = (sg * a + ((d >> 8) & 0xFF) * inv) >> 8, b = (sb * a + (d & 0xFF) * inv) >> 8;
    *dst = 0xFF000000u | (r << 16) | (gg << 8) | b;
}
static inline u32 add_white(u32 d, u32 w) {
    u32 r = ((d >> 16) & 0xFF) + w, g = ((d >> 8) & 0xFF) + w, b = (d & 0xFF) + w;
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

#define TRAP_MAX_COLS 1920
static s32 t_top[TRAP_MAX_COLS], t_h[TRAP_MAX_COLS], t_col[TRAP_MAX_COLS], t_sh[TRAP_MAX_COLS], t_vs[TRAP_MAX_COLS], t_v256[TRAP_MAX_COLS], t_u8[TRAP_MAX_COLS];
static s32 t_ry[TRAP_MAX_COLS], t_rn[TRAP_MAX_COLS], t_cut[TRAP_MAX_COLS];
static s32 g_cl0 = -(1 << 29), g_cl1 = 1 << 29;                                    /* occlusion clip (columns) */
static s32 g_b0 = -(1 << 29), g_b1 = 1 << 29;                                      /* REV3.12o addendum: outer bounds (the shelf stops before the info panel) */
void flow3d_set_bounds(s32 x0, s32 x1) { if (x1 <= x0) { g_b0 = -(1 << 29); g_b1 = 1 << 29; } else { g_b0 = x0; g_b1 = x1; } g_cl0 = g_b0; g_cl1 = g_b1; }
void flow3d_set_clip(s32 x0, s32 x1) { if (x1 <= x0) { g_cl0 = g_b0; g_cl1 = g_b1; } else { g_cl0 = x0 < g_b0 ? g_b0 : x0; g_cl1 = x1 > g_b1 ? g_b1 : x1; } }

/* one trapezoid with material: per-column tables, then row-major writes.
 * Corner bevel cuts rows at the top/bottom of the edge columns; sheen =
 * vrow[row]; the sweep adds white on a diagonal band of u+v. */
static void draw_trap(fb_t *fb, const asset_img_t *img, u32 fill, s32 x0, s32 x1, s32 yc, s32 h0, s32 h1,
                      s32 iz0, s32 iz1, s32 sh0, s32 sh1, u32 alpha, const flow3d_style_t *st, u32 wobble_phase, int is_front, int bevel)
{
    if (x1 <= x0) return;
    s32 cx0 = x0 < 0 ? 0 : x0, cx1 = x1 > fb->w ? fb->w : x1;
    if (cx0 < g_cl0) cx0 = g_cl0;
    if (cx1 > g_cl1) cx1 = g_cl1;
    if (cx0 >= cx1) return;
    if (cx1 - cx0 > TRAP_MAX_COLS) cx1 = cx0 + TRAP_MAX_COLS;
    s32 span = x1 - x0, ncol = cx1 - cx0;
    u32 iw = img ? img->w : 1, ih = img ? img->h : 1;
    s32 ymin = 1 << 30, ymax = -(1 << 30), rmin = 1 << 30, rmax = -(1 << 30);
    s32 r_px = (st->corner_r * (h0 + h1) / 2) / 256; if (!is_front) r_px = (r_px * 5) >> 3;   /* bevel scales with the case; the spine's back edge a little tighter */
    if (r_px < 0 || !bevel) r_px = 0;
    int refl = st->refl_pct;                                                   /* spine included: the whole box reflects */
    for (s32 i = 0; i < ncol; i++) {
        s32 x = cx0 + i;
        s32 t = (s32)(((s64)(x - x0) << 16) / span);
        s32 h = h0 + (s32)(((s64)(h1 - h0) * t) >> 16); if (h < 2) h = 2;
        s32 iz = iz0 + (s32)(((s64)(iz1 - iz0) * t) >> 16); if (iz < 1) iz = 1;
        s32 u = (s32)(((s64)t * iz1) / iz);
        if (u < 0) u = 0;
        if (u > 65535) u = 65535;
        t_col[i] = (s32)(((u32)u * (iw - 1)) >> 16);
        t_u8[i]  = u >> 8;
        t_sh[i]  = sh0 + (s32)(((s64)(sh1 - sh0) * t) >> 16);
        t_h[i]   = h; t_top[i] = yc - h / 2; t_vs[i] = (s32)((ih << 16) / (u32)h); t_v256[i] = (s32)((256u << 16) / (u32)h);
        s32 dx = 1 << 29, cut = 0;                                              /* distance to the nearest ROUNDED edge only */
        if ((bevel & 1) && x - x0 < dx) dx = x - x0;
        if ((bevel & 2) && x1 - 1 - x < dx) dx = x1 - 1 - x;
        if (r_px > 0 && dx < r_px) { s32 q = r_px - dx; cut = r_px - isqrt32(r_px * r_px - q * q); }
        t_cut[i] = cut;
        if (t_top[i] < ymin) ymin = t_top[i];
        if (t_top[i] + h > ymax) ymax = t_top[i] + h;
        if (refl > 0 && st->refl_alpha > 0) {
            s32 n = h * refl / 100, wob = (sin_q14(wobble_phase + (u32)x * 0x01000000u) * 3) >> 14;
            t_ry[i] = t_top[i] + h + 3 + wob; t_rn[i] = n;
            if (t_ry[i] < rmin) rmin = t_ry[i];
            if (t_ry[i] + n > rmax) rmax = t_ry[i] + n;
        } else { t_ry[i] = 0; t_rn[i] = 0; }
    }
    /* contact shadow on the floor (under the body, before the reflection) */
    if (is_front && st->contact) {
        s32 sy0 = ymax, sy1 = ymax + 10;
        s32 ex0 = cx0 - 6 < 0 ? 0 : cx0 - 6, ex1 = cx1 + 6 > fb->w ? fb->w : cx1 + 6;
        if (ex0 < g_cl0) ex0 = g_cl0;
        if (ex1 > g_cl1) ex1 = g_cl1;
        for (s32 y = (sy0 < 0 ? 0 : sy0); y < (sy1 > fb->h ? fb->h : sy1); y++) {
            u32 a = ((u32)st->contact * (u32)(sy1 - y) / 10u) * alpha >> 8;
            u32 *row = fb->pixels + (ptrdiff_t)y * fb->pitch;
            for (s32 x = ex0; x < ex1; x++) blend_shade(&row[x], 0x000000u, a, 256);
        }
    }
    /* body */
    s32 y0 = ymin < 0 ? 0 : ymin, y1 = ymax > fb->h ? fb->h : ymax;
    int sweep = st->sweep_q16 > -(1 << 30) && st->sweep_peak;                 /* front and spine: one light source */
    s32 swp = st->sweep_q16 >> 16, sww = st->sweep_w_q16 >> 16; if (sww < 1) sww = 1;   /* screen px */
    if (sweep) {                                                                /* band entirely off this trapezoid? skip the post-pass */
        if (swp + sww < cx0 || swp - sww - 128 > cx1) sweep = 0;
    }
    /* the sheen is a per-ROW factor (screen rows of the trapezoid), so the
     * inner loop pays one multiply for it instead of a lookup chain */
    s32 span_y = ymax - ymin; if (span_y < 1) span_y = 1;
    u32 stripe_c = fill, band_c = fill, cap_c = fill;
    if (!is_front) {                                                            /* spine print: title band (lighter) and a darker cap */
        u32 r = (fill >> 16) & 0xFF, gg = (fill >> 8) & 0xFF, b = fill & 0xFF;
        band_c = ((r + (255 - r) * 36 / 100) << 16) | ((gg + (255 - gg) * 36 / 100) << 8) | (b + (255 - b) * 36 / 100);
        cap_c = ((r * 68 / 100) << 16) | ((gg * 68 / 100) << 8) | (b * 68 / 100);
    }
    s32 edge_i = !is_front ? (sh1 > sh0 ? ncol - 1 : 0) : -1;                    /* spine column that meets the cover */
    s32 fold_i = -1;                                                              /* REV3.12j: front column at the fold (plastic hinge line) */
    if (is_front && bevel == 2 && cx0 == x0) fold_i = 0;
    if (is_front && bevel == 1 && cx1 == x1) fold_i = ncol - 1;
    if (edge_i >= 0 && ((sh1 > sh0 && cx1 != x1) || (sh1 < sh0 && cx0 != x0))) edge_i = -1;   /* clipped away */
    if (!img && st->stripe) {                                                   /* placeholder header: lighter accent print */
        u32 r = ((fill >> 16) & 0xFF) + 70, gg = ((fill >> 8) & 0xFF) + 70, b = (fill & 0xFF) + 90;
        stripe_c = ((r > 255 ? 255 : r) << 16) | ((gg > 255 ? 255 : gg) << 8) | (b > 255 ? 255 : b);
    }
    for (s32 y = y0; y < y1; y++) {
        u32 *row = fb->pixels + (ptrdiff_t)y * fb->pitch + cx0;
        u32 vi = ((u32)(y - ymin) * 256u) / (u32)span_y; if (vi > 255) vi = 255;
        u32 sheen = st->vrow[vi];
        u32 fillr = (!img && st->stripe && vi < (u32)st->stripe * 256u / 100u) ? stripe_c : fill;
        if (!is_front) fillr = st->plain_spine ? fill : vi < 22 ? cap_c : (vi >= 92 && vi < 164) ? band_c : fill;
        if (img && alpha >= 255) {
            for (s32 i = 0; i < ncol; i++) {
                s32 k = y - t_top[i], h = t_h[i], c = t_cut[i];
                if (k < c || k >= h - c) continue;
                u32 shade = ((u32)t_sh[i] * sheen) >> 8;
                u32 sv = ((u32)k * (u32)t_vs[i]) >> 16; if (sv >= ih) sv = ih - 1;
                u32 s = img->px[sv * iw + (u32)t_col[i]];
                if (k == h - 1 - c) shade = (shade * 150) >> 8;
                if ((s >> 24) == 255) {                                              /* opaque: shaded store, no clamps needed (shade <= 255) */
                    row[i] = 0xFF000000u | (((((s >> 16) & 0xFF) * shade) >> 8) << 16) | (((((s >> 8) & 0xFF) * shade) >> 8) << 8) | (((s & 0xFF) * shade) >> 8);
                } else blend_shade(&row[i], s, s >> 24, shade);
                if (is_front && st->top_edge && k - c < 2) row[i] = add_white(row[i], (u32)st->top_edge * (u32)(2 - (k - c)) / 2u);
                else if (!is_front) {                                                 /* spine: lit fold column + 1-row top edge (clean case edges) */
                    if (i == edge_i) row[i] = add_white(row[i], 36u * st->edge_scale >> 8);
                    if (st->top_edge && k - c < 1) row[i] = add_white(row[i], (u32)st->top_edge >> 1);
                }
                if (i == fold_i) row[i] = add_white(row[i], 30u * st->edge_scale >> 8);   /* front side of the hinge */
            }
            if (sweep) {                                                        /* band post-pass: only the columns where |x + v/2 - pos| < w */
                s32 i0 = swp - sww - (s32)(vi >> 1) - cx0, i1 = swp + sww - (s32)(vi >> 1) - cx0 + 1;
                if (i0 < 0) i0 = 0;
                if (i1 > ncol) i1 = ncol;
                for (s32 i = i0; i < i1; i++) {
                    s32 k = y - t_top[i], h = t_h[i], c = t_cut[i];
                    if (k < c || k >= h - c) continue;
                    s32 dd = (cx0 + i) + (s32)(vi >> 1) - swp; if (dd < 0) dd = -dd;
                    if (dd >= sww) continue;
                    row[i] = add_white(row[i], (u32)st->sweep_peak * (u32)st->sweep_tbl[dd * 63 / sww] >> 8);
                }
            }
            continue;
        }
        for (s32 i = 0; i < ncol; i++) {
            s32 k = y - t_top[i], h = t_h[i], c = t_cut[i];
            if (k < c || k >= h - c) continue;
            u32 shade = ((u32)t_sh[i] * sheen) >> 8;
            u32 s = fillr;
            if (img) { u32 sv = ((u32)k * (u32)t_vs[i]) >> 16; if (sv >= ih) sv = ih - 1; s = img->px[sv * iw + (u32)t_col[i]]; }
            u32 a = img ? (((s >> 24) * alpha) >> 8) : alpha;
            if (k == h - 1 - c) shade = (shade * 150) >> 8;                          /* darkened bottom edge */
            blend_shade(&row[i], s, a, shade);
            if (st->top_edge && k - c < 2) row[i] = add_white(row[i], ((u32)st->top_edge * (is_front ? 2u : 1u) * (u32)(2 - (k - c)) / 4u) * alpha >> 8);
            if (i == edge_i) row[i] = add_white(row[i], (36u * st->edge_scale >> 8) * alpha >> 8);   /* lit front edge of the spine */
            if (i == fold_i) row[i] = add_white(row[i], (30u * st->edge_scale >> 8) * alpha >> 8);   /* front side of the hinge */
            if (sweep) {
                s32 dd = (cx0 + i) + (s32)(vi >> 1) - swp; if (dd < 0) dd = -dd;
                if (dd < sww) row[i] = add_white(row[i], ((u32)st->sweep_peak * (u32)st->sweep_tbl[dd * 63 / sww] >> 8) * alpha >> 8);
            }
        }
    }
    /* reflection */
    if (refl > 0 && st->refl_alpha > 0 && rmax > rmin) {
        s32 r0 = rmin < 0 ? 0 : rmin, r1 = rmax > fb->h ? fb->h : rmax;
        for (s32 y = r0; y < r1; y++) {
            u32 *row = fb->pixels + (ptrdiff_t)y * fb->pitch + cx0;
            for (s32 i = 0; i < ncol; i++) {
                s32 k = y - t_ry[i], n = t_rn[i]; if (n <= 0 || (u32)k >= (u32)n) continue;
                u32 f = (u32)(n - k) * 256u / (u32)n; f = (f * f) >> 8;              /* quadratic fade: rich at the base, soft tail */
                u32 a = (((u32)st->refl_alpha * f) >> 8) * alpha >> 8;
                u32 rshade = ((u32)t_sh[i] * 140) >> 8;
                if (img) {
                    u32 sv = ((u32)(t_h[i] - 1 - k) * ih) / (u32)t_h[i]; if (sv >= ih) sv = ih - 1;
                    u32 s = img->px[sv * iw + (u32)t_col[i]];
                    blend_shade(&row[i], s, (a * (s >> 24)) >> 8, rshade);
                } else blend_shade(&row[i], fill, a, rshade);
            }
        }
    }
}

void flow3d_draw(fb_t *fb, const case_geom_t *g, const asset_img_t *art, u32 fill_rgb, u32 spine_rgb, const asset_img_t *spine_img,
                 u8 alpha, const flow3d_style_t *st, u32 wobble_phase, u32 rim_rgb)
{
    if (!fb || !fb->pixels || !g || !st) return;
    /* corner bevels: only the OUTER edges are rounded; the fold between the front and the spine is a
     * straight crease (REV3.12i addendum: no notch where the two faces meet) */
    int sp = g->sx1 > g->sx0, sp_left = sp && g->sx1 <= g->x0 + 1, sp_right = sp && g->sx0 >= g->x1 - 1;
    int fb_bevel = 3 & ~(sp_left ? 1 : 0) & ~(sp_right ? 2 : 0);
    if (sp)
        draw_trap(fb, spine_img && spine_img->px ? spine_img : 0, spine_rgb, g->sx0, g->sx1, g->yc, g->sh_side0, g->sh_side1, g->siz0, g->siz1, g->ssh0, g->ssh1, alpha, st, wobble_phase, 0, sp_left ? 1 : sp_right ? 2 : 0);
    draw_trap(fb, art, fill_rgb, g->x0, g->x1, g->yc, g->h0, g->h1, g->iz0, g->iz1, g->sh0, g->sh1, alpha, st, wobble_phase, 1, fb_bevel);
    if (rim_rgb && g->near_x >= 0 && g->near_x + 1 < fb->w) {
        s32 h = g->near_x == g->x0 ? g->h0 : g->h1, top = g->yc - h / 2, y0 = top < 0 ? 0 : top, y1 = top + h > fb->h ? fb->h : top + h;
        for (s32 y = y0; y < y1; y++) { u32 *p = fb->pixels + (ptrdiff_t)y * fb->pitch + g->near_x; blend_shade(p, rim_rgb, (u32)alpha * 150 >> 8, 256); blend_shade(p + 1, rim_rgb, (u32)alpha * 70 >> 8, 256); }
    }
}

static u8  g_halo_lut[64];                                                  /* alpha by distance in px (0..63) */
static u32 g_orbit_phase, g_orbit_gain; static int g_halo_fine_on;           /* REV3.12p */
#ifdef FLOW3D_ANGLE_CACHE_EXPERIMENT                                        /* REV3.12r: orbit angle cache -- measured in the harness only (-8.6 % of the halo, ~0.04 ms PS5): REJECTED, not built into the engine */
static u16 g_ac_tab[256 * 256]; static s32 g_ac_key[6] = { 0x7FFFFFFF }; static int g_ac_on, g_ac_w;
void flow3d_halo_angle_cache(int on) { g_ac_on = on; g_ac_key[0] = 0x7FFFFFFF; }
#else
void flow3d_halo_angle_cache(int on) { (void)on; }
#endif
static u8  g_orbit_trail[256]; static int g_orbit_trail_ok;
void flow3d_halo_orbit(u32 phase_q8, u32 gain_q8) { g_orbit_phase = phase_q8 & 255; g_orbit_gain = gain_q8 > 255 ? 255 : gain_q8; }
void flow3d_halo_fine(int on) { g_halo_fine_on = on; }
static void orbit_trail_lut(void) {                                            /* brightness behind the head: soft head (gaussian-ish, +-14) + exponential trail over ~110 steps */
    for (int dl = 0; dl < 256; dl++) {
        int behind = dl, ahead = 256 - dl;                                       /* dl = head - angle: 0 at the head, grows behind it */
        int head = 0; if (dl <= 14) head = 255 - dl * dl * 255 / 196; else if (ahead <= 10) head = 255 - ahead * ahead * 255 / 100;
        int tail = behind < 120 ? (int)(200 * (120 - behind) * (120 - behind) / (120 * 120)) : 0;
        int v = head > tail ? head : tail; g_orbit_trail[dl] = (u8)(v > 255 ? 255 : v);
    }
    g_orbit_trail_ok = 1;
}
/* 0..255 clockwise on screen (0 = right, 64 = bottom, 128 = left, 192 = top); one small division */
static u16 g_rcp[1024]; static int g_rcp_ok;                                 /* REV3.12q: 65536 / n for n in 1..1023 -- no per-block division */
static void rcp_lut(void) { g_rcp[0] = 0; for (int n = 1; n < 1024; n++) g_rcp[n] = (u16)(65535 / n); g_rcp_ok = 1; }
static inline u32 pseudo_angle(s32 dx, s32 dy) {
    s32 ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    if (ax >= ay) { s32 t = ax ? (s32)(((s64)dy * 32 * g_rcp[ax < 1024 ? ax : 1023]) >> 16) : 0; return (u32)(dx >= 0 ? t : 128 - t) & 255; }   /* right half: -32..32 ; left half: 96..160 */
    else { s32 t = (s32)(((s64)dx * 32 * g_rcp[ay < 1024 ? ay : 1023]) >> 16); return (u32)(dy >= 0 ? 64 - t : 192 + t) & 255; }               /* bottom: 32..96 ; top: 160..224 */
}
static s32 g_halo_r;
static inline u32 sat_add_px(u32 p, u32 c) {                                    /* saturating per-channel add, no multiplies */
    u32 rb = (p & 0x00FF00FFu) + (c & 0x00FF00FFu), m = rb & 0x01000100u;
    rb = (rb | (m - (m >> 8))) & 0x00FF00FFu;
    u32 g = (p & 0x0000FF00u) + (c & 0x0000FF00u); if (g & 0x00010000u) g = 0x0000FF00u;
    return 0xFF000000u | rb | g;
}
#define HALO_D2_MAX 32768
static u8  g_halo_d2[2][HALO_D2_MAX];                                            /* d2 (doubled units) -> distance index 0..R, 255 = outside */
static s32 g_halo_d2_key[2] = { -1, -1 }, g_halo_d2_last;
static const u8 *halo_d2_lut(s32 R, s32 rho) {
    s32 key = R * 256 + rho;
    for (int i = 0; i < 2; i++) if (g_halo_d2_key[i] == key) return g_halo_d2[i];
    int slot = g_halo_d2_last ^ 1; g_halo_d2_last = slot;
    s32 rho2 = 2 * rho, R2 = 2 * R;
    for (s32 d2 = 0; d2 < HALO_D2_MAX; d2++) {
        s32 dd2 = isqrt32(d2) - rho2;
        g_halo_d2[slot][d2] = (u8)((dd2 < 0 || dd2 >= R2) ? 255 : (dd2 >> 1));
    }
    g_halo_d2_key[slot] = key;
    return g_halo_d2[slot];
}
static void halo_lut(s32 R) {
    if (g_halo_r == R) return;
    for (s32 dd = 0; dd < 64; dd++) {                                           /* REV3.12q: 6-px core band (232 -> 196), then a SMOOTHSTEP falloff to R: zero slope at the band join and at the outer end -> no ring, no hard rim */
        s32 a;
        if (dd >= R) a = 0;
        else if (dd <= 6 || R <= 8) a = 232 - dd * 6;
        else { s32 u = 256 - (dd - 6) * 256 / (R - 6); if (u < 0) u = 0; s32 u2 = (u * u) >> 8, ss = (u2 * (768 - 2 * u)) >> 8; a = (196 * ss) >> 8; }
        g_halo_lut[dd] = (u8)(a < 0 ? 0 : a > 255 ? 255 : a);
    }
    g_halo_r = R;
}
void flow3d_halo_rrect(fb_t *fb, s32 x0, s32 y0, s32 w, s32 h, s32 rho, s32 R, u32 core_rgb, u32 halo_rgb, u32 strength_q8)
{
    if (!fb || !fb->pixels || w < 4 || h < 4 || R < 4 || R > 63 || !strength_q8) return;
    if (rho < 1) rho = 1;
    if (rho * 2 > w) rho = w / 2;
    if (rho * 2 > h) rho = h / 2;
    halo_lut(R);
    const u8 *d2lut = halo_d2_lut(R, rho);
    /* pre-scaled colours per distance (0..R): avoids per-pixel multiplies */
    u32 col[64], ocol[64]; int orbit = g_orbit_gain > 0;
    if (orbit && !g_orbit_trail_ok) orbit_trail_lut();
    if (orbit && !g_rcp_ok) rcp_lut();
    for (s32 dd = 0; dd <= R && dd < 64; dd++) {
        u32 a = ((u32)g_halo_lut[dd] * strength_q8) >> 8, c = dd <= 3 ? core_rgb : halo_rgb;
        col[dd] = ((((c >> 16) & 0xFF) * a >> 8) << 16) | ((((c >> 8) & 0xFF) * a >> 8) << 8) | ((c & 0xFF) * a >> 8);
        u32 oa = (((u32)g_halo_lut[dd >> 1] * strength_q8 >> 8) * g_orbit_gain) >> 8, oc = 0xE4F6FFu;   /* orbit head: blue-white, profile sampled at HALF distance (reaches ~2x further out), scaled by the gain */
        ocol[dd] = ((((oc >> 16) & 0xFF) * oa >> 8) << 16) | ((((oc >> 8) & 0xFF) * oa >> 8) << 8) | ((oc & 0xFF) * oa >> 8);
    }
    s32 x1 = x0 + w, y1 = y0 + h;
    s32 bx0 = (x0 - R) >> 1, bx1 = (x1 + R + 1) >> 1, by0 = (y0 - R) >> 1, by1 = (y1 + R + 1) >> 1;
    s32 cl0 = g_cl0 > 0 ? g_cl0 : 0, cl1 = g_cl1 < fb->w ? g_cl1 : fb->w;
    if (bx0 < cl0 / 2) bx0 = cl0 / 2;
    if (bx1 > cl1 / 2) bx1 = cl1 / 2;
    if (by0 < 0) by0 = 0;
    if (by1 > fb->h / 2) by1 = fb->h / 2;
    /* doubled coordinates keep the block centre at half-pixel precision */
    s32 cx2 = x0 + x1 - 1, cy2 = y0 + y1 - 1, ex2 = w - 1 - 2 * rho, ey2 = h - 1 - 2 * rho;
#ifdef FLOW3D_ANGLE_CACHE_EXPERIMENT
    int use_ac = g_ac_on && orbit && bx1 > bx0 && bx1 - bx0 <= 256 && by1 > by0 && by1 - by0 <= 256;   /* per-block pseudo-angle cached by geometry */
    if (use_ac) {
        if (g_ac_key[0] != cx2 || g_ac_key[1] != cy2 || g_ac_key[2] != bx0 || g_ac_key[3] != by0 || g_ac_key[4] != bx1 || g_ac_key[5] != by1) {
            g_ac_key[0] = cx2; g_ac_key[1] = cy2; g_ac_key[2] = bx0; g_ac_key[3] = by0; g_ac_key[4] = bx1; g_ac_key[5] = by1;
            u32 *t = (u32 *)g_ac_tab; for (u32 i = 0; i < sizeof(g_ac_tab) / 4; i++) t[i] = 0xFFFFFFFFu;   /* lazily filled: only ring blocks are ever computed */
        }
        g_ac_w = bx1 - bx0;
    }
#else
    const int use_ac = 0;
#endif
    for (s32 by = by0; by < by1; by++) {
        s32 Y2s = 4 * by + 1 - cy2, Y2 = Y2s < 0 ? -Y2s : Y2s;
        s32 dY = Y2 - ey2; if (dY < 0) dY = 0;
        int row_inside = (4 * by + 1 >= 2 * (y0 + rho)) && (4 * by + 1 < 2 * (y1 - rho));   /* only the left/right rings have halo */
        u32 *r0 = fb->pixels + (ptrdiff_t)(2 * by) * fb->pitch, *r1 = r0 + fb->pitch;
        for (int side = 0; side < 2; side++) {
            s32 a0 = bx0, a1 = bx1;
            if (row_inside) {
                if (side == 0) { a1 = (x0 + rho + 1) >> 1; if (a1 > bx1) a1 = bx1; }
                else { a0 = (x1 - rho) >> 1; if (a0 < bx0) a0 = bx0; }
            } else if (side == 1) break;
            for (s32 bx = a0; bx < a1; bx++) {
                s32 X2s = 4 * bx + 1 - cx2, X2 = X2s < 0 ? -X2s : X2s;
                s32 dX = X2 - ex2; if (dX < 0) dX = 0;
                s32 d2 = dX * dX + dY * dY; if (d2 >= HALO_D2_MAX) continue;
                u32 di = d2lut[d2]; if (di == 255) continue;                      /* inside or beyond the feather */
                u32 c = col[di]; if (!c) continue;
                u32 tr = 0;
                if (orbit) {                                                      /* REV3.12p: the travelling light -- brightness by angular distance behind the head */
                    u32 ang;
#ifdef FLOW3D_ANGLE_CACHE_EXPERIMENT
                    if (use_ac) { u16 *e = &g_ac_tab[(by - by0) * g_ac_w + (bx - bx0)]; if (*e == 0xFFFF) *e = (u16)pseudo_angle(X2s, Y2s); ang = *e; } else ang = pseudo_angle(X2s, Y2s);
#else
                    ang = pseudo_angle(X2s, Y2s); (void)use_ac;
#endif
                    tr = g_orbit_trail[(g_orbit_phase - ang) & 255];
                    if (tr) { u32 oc = ocol[di]; c = sat_add_px(c, ((((oc >> 16) & 0xFF) * tr >> 8) << 16) | ((((oc >> 8) & 0xFF) * tr >> 8) << 8) | ((oc & 0xFF) * tr >> 8)); }
                }
                s32 px = 2 * bx;
/* FABLE FE4 BEGIN F-7 halo: every corner block of the glow is per-pixel */
#if !GUIREV2_FE4
/* FABLE FE4 END */
                if (g_halo_fine_on && di <= 7 && dX > 0 && dY > 0) {               /* REV3.12q: per-pixel distance only in the CORNER blocks of the bright band (the straight sides are exact already) */
/* FABLE FE4 BEGIN F-7 halo: every corner block of the glow is per-pixel (end) */
#else
                /* F-7: the glow is computed in 2 x 2 blocks; along a corner's curve that shows as a staircase over the whole
                   feather, not only in the bright band. Every corner block is now resolved per pixel (the straight sides
                   stay in blocks: a block there is exact across the edge already). */
                if (g_halo_fine_on && dX > 0 && dY > 0) {
#endif
/* FABLE FE4 END */
                    for (int k = 0; k < 4; k++) {
                        s32 qx = 4 * bx + (k & 1) * 2 - cx2, qy = 4 * by + (k >> 1) * 2 - cy2; if (qx < 0) qx = -qx; if (qy < 0) qy = -qy;
                        s32 fx = qx - ex2, fy = qy - ey2; if (fx < 0) fx = 0; if (fy < 0) fy = 0;
                        s32 f2 = fx * fx + fy * fy; if (f2 >= HALO_D2_MAX) continue; u32 fi = d2lut[f2]; if (fi == 255) continue;
                        u32 fc = col[fi]; if (tr) { u32 oc = ocol[fi]; fc = sat_add_px(fc, ((((oc >> 16) & 0xFF) * tr >> 8) << 16) | ((((oc >> 8) & 0xFF) * tr >> 8) << 8) | ((oc & 0xFF) * tr >> 8)); }
                        u32 *rr = (k >> 1) ? r1 : r0; rr[px + (k & 1)] = sat_add_px(rr[px + (k & 1)], fc);
                    }
                    continue;
                }
                r0[px] = sat_add_px(r0[px], c); r0[px + 1] = sat_add_px(r0[px + 1], c);
                r1[px] = sat_add_px(r1[px], c); r1[px + 1] = sat_add_px(r1[px + 1], c);
            }
        }
    }
}
void flow3d_halo(fb_t *fb, const case_geom_t *g, s32 R, u32 core_rgb, u32 halo_rgb, u32 strength_q8)
{
    if (!fb || !g) return;
    s32 ax0 = g->x0, ax1 = g->x1, hmax = g->h0 > g->h1 ? g->h0 : g->h1;
    if (g->sx1 > g->sx0) { if (g->sx0 < ax0) ax0 = g->sx0; if (g->sx1 > ax1) ax1 = g->sx1; }
    if (ax1 <= ax0) return;
    int fine = g_halo_fine_on; g_halo_fine_on = 1;
    flow3d_halo_rrect(fb, ax0, g->yc - hmax / 2, ax1 - ax0, hmax, 14, R, core_rgb, halo_rgb, strength_q8);   /* corner 14: matches the case bevel + feathers it */
    g_halo_fine_on = fine;
}

LP_R2_STRIP
u32 flow3d_pixels(const case_geom_t *g, int refl_pct) {
    s64 front = (s64)(g->x1 - g->x0) * (g->h0 + g->h1) / 2;
    s64 side = g->sx1 > g->sx0 ? (s64)(g->sx1 - g->sx0) * (g->sh_side0 + g->sh_side1) / 2 : 0;
    s64 tot = front + side; tot += front * refl_pct / 100;
    return tot < 0 ? 0 : (u32)tot;
}
