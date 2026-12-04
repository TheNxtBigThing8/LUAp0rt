#ifndef GUIREV2_FLOW3D_H
#define GUIREV2_FLOW3D_H

/* REV3.12: perspective cover-flow cases as physical objects on the CPU
 * framebuffer.
 *
 * A case is a box rotated about its vertical axis by theta at depth z0 in
 * front of a pinhole camera (focal f). Front = perspective trapezoid with
 * perspective-correct column mapping; the near side face (spine, thickness
 * per media type) = thin trapezoid with a depth-shade gradient. Material:
 * per-column lighting (lit near edge -> dark far edge) times a baked
 * per-row sheen (vertical gloss profile), bevelled corners, a 2-px lit top
 * edge and darkened bottom edge, a soft contact shadow on the floor, a
 * glossy fading reflection with shimmer, and on the selected case a moving
 * diagonal light sweep. Rasterisation tabulates per-column parameters and
 * writes row-major. No libm; the projection uses a few float ops. */

#include "assets.h"

typedef struct {
    s32 x0, x1;          /* front trapezoid columns [x0, x1)                  */
    s32 yc;              /* vertical centre line (camera height)             */
    s32 h0, h1;          /* projected height at x0 / x1                      */
    s32 iz0, iz1;        /* 1/z at x0 / x1, Q24                              */
    s32 sh0, sh1;        /* shade Q8 at x0 / x1                              */
    s32 sx0, sx1;        /* side (spine) trapezoid columns, sx0 >= sx1 => none */
    s32 sh_side0, sh_side1, ssh0, ssh1;
    s32 siz0, siz1;
    s32 near_x;          /* screen column of the near edge (rim light)       */
} case_geom_t;

typedef struct {
    u8  vrow[256];       /* per-row sheen, Q8 (256 = neutral), row 0 = top   */
    s32 corner_r;        /* bevel radius in px at scale 1 (0 = square)       */
    s32 sweep_q16;       /* diagonal light sweep position (u+v, Q16), <0 off */
    s32 sweep_w_q16;     /* sweep half-width (Q16)                           */
    u8  sweep_peak;      /* additive white at the sweep centre (0..255)      */
    u8  sweep_tbl[64];   /* eased bump profile (built by flow3d_style)        */
    u8  stripe;          /* placeholder: accent header stripe height % (0 = none) */
    u8  top_edge;        /* lit top edge alpha (0 = off)                     */
    u8  contact;         /* contact shadow alpha (0 = off)                   */
    u8  refl_pct;        /* reflection height %                              */
    u8  refl_alpha;
    u8  edge_scale;      /* REV3.12n: scales the fixed edge lights (fold column, hinge) 0..255; fades dim them too */
    u8  plain_spine;     /* REV3.12k: 1 = the side face is one plain colour (no printed cap/band stripes): the
                            selected case's narrow reflective edge                       */
} flow3d_style_t;

/* theta_deg_q8: signed rotation (positive = left edge nearer).
 * cam_x: screen column of the camera axis; persp_q8: how much of the true
 * off-axis (vanishing-point) term to apply (256 = exact pinhole, 0 = each
 * case projected about its own centre). With it, every case on the shelf
 * recedes toward the same vanishing point whichever side it is on. */
void flow3d_geom(case_geom_t *g, s32 cx, s32 yc, s32 W, s32 H, s32 thick, s32 theta_deg_q8, s32 z0_q8, s32 f, s32 cam_x, s32 persp_q8);
/* Fills a style: kind 0 = matte case (neutral), 1 = glossy case (sheen + top highlight), 2 = placeholder (label band). */
void flow3d_style(flow3d_style_t *st, int kind);
/* art may be NULL -> fill_rgb with the same perspective and material. */
/* spine_img: constructed spine texture in screen orientation (0 = flat spine_rgb). */
void flow3d_draw(fb_t *fb, const case_geom_t *g, const asset_img_t *art, u32 fill_rgb, u32 spine_rgb, const asset_img_t *spine_img,
                 u8 alpha, const flow3d_style_t *st, u32 wobble_phase, u32 rim_rgb);
/* Column clip for occluded cases: a side case hidden behind a nearer, opaque
 * neighbour only draws the columns [x0, x1) that can show (x1 exclusive).
 * flow3d_set_clip(0, 0) restores the full width. */
void flow3d_set_clip(s32 x0, s32 x1);
/* REV3.12o addendum: outer column bounds every case draw (front, spine, contact shadow, reflection) is
 * scissored to; flow3d_set_clip() intersects with them and set_clip(0,0) restores them. set_bounds(0,0) = no bounds. */
void flow3d_set_bounds(s32 x0, s32 x1);
/* Soft, feathered halo wrapping the whole case silhouette (front, spine,
 * bottom): a bright 2-px edge in core_rgb, then halo_rgb falling off
 * quadratically to zero at radius px (4..63). Only pixels OUTSIDE the
 * silhouette are touched, so the case's opaque fast path is untouched; draw
 * it right before the case. strength_q8 scales everything (pulse). */
void flow3d_halo(fb_t *fb, const case_geom_t *g, s32 radius, u32 core_rgb, u32 halo_rgb, u32 strength_q8);
/* REV3.12i: the same halo around a rounded rectangle (x0,y0,w,h, corner rho),
 * evaluated per 2x2 block and ADDED to the frame (saturating, no multiply per
 * pixel) — about a third of the per-pixel blend cost; the shape's corners are
 * round, so the glow has no squared-off corners. Used for the dashboard tile
 * and, through flow3d_halo, for the focused case. */
void flow3d_halo_rrect(fb_t *fb, s32 x0, s32 y0, s32 w, s32 h, s32 rho, s32 radius, u32 core_rgb, u32 halo_rgb, u32 strength_q8);
u32  flow3d_pixels(const case_geom_t *g, int refl_pct);
/* REV3.12p: a brighter light that travels clockwise around the halo's perimeter. phase_q8 = head position
 * (0..255, 0 = right, 64 = bottom, 128 = left, 192 = top), gain_q8 = extra brightness at the head (0 = off).
 * Applies to the next flow3d_halo_rrect / flow3d_halo calls until set to 0. Cheap: one pseudo-angle per 2x2 block. */
void flow3d_halo_orbit(u32 phase_q8, u32 gain_q8);
/* REV3.12p: per-pixel distance for the bright inner band of the halo (removes the 2-px steps at the corners). */
void flow3d_halo_fine(int on);
void flow3d_halo_angle_cache(int on);   /* REV3.12r: exact per-block orbit angle cache (experiment; default off) */
/* C6R1: a cover that just arrived in the art cache fades in by BRIGHTENING on the opaque path (the case's shades x
 * this Q8 factor, as the REV3.12n page fade does) instead of alpha-blending it: the blended path costs ~1.8x per
 * pixel and, with artwork for every game, several cases were blending at once during scrolls and page entries
 * (C6 hardware session: 731 slow frames). 0..256 fade -> 96..256 brightness; 256 is exactly the settled case. */
static inline s32 flow3d_fade_dim_q8(s32 a_q8) { if (a_q8 >= 256) return 256; if (a_q8 < 0) a_q8 = 0; return 96 + ((160 * a_q8) >> 8); }

#endif
