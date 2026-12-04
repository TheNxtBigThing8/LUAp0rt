/*
 * LUAp0rt GUI — constructed retail spine textures (REV3.12g; REV3.12i
 * addendum: cap mark, printed title label, plastic / cardboard profiles).
 *
 * A spine texture is BUILT, not scanned: a per-system packaging profile
 * (platform band colour, band text, paper tint, case material) plus the
 * catalogue title and the cover's own edge give a printed-looking side face.
 * The texture is in screen orientation (column 0 = screen-left, text reads
 * top to bottom) so the perspective mapper uses it unchanged on either side
 * of the shelf; the front/back edge lighting is the renderer's job (shade
 * gradient + lit edge column), not the texture's. Nothing here claims to be
 * original art, a logo or a rating mark.
 */
#ifndef LUAPORT_SPINE_H
#define LUAPORT_SPINE_H
#include "flow3d.h"

typedef struct {
    u32         band_rgb, band_text_rgb;   /* platform band and the wordmark printed on it      */
    int         band_pct;                  /* band length, percent of the spine height           */
    u32         paper_rgb;                 /* print base is the cover tint pulled toward ...     */
    int         paper_mix_q8;              /* ... this paper colour by paper_mix_q8/256          */
    const char *brand;                     /* platform wordmark text (consumer name)             */
    const char *brand_short;               /* system code: the cap mark; wordmark fallback        */
    int         kind;                      /* 0 = plastic case (gloss, dark crease, rounded corners)
                                              1 = cardboard box (matte board edges, light fold)  */
    int         cap_pct;                   /* top cap block with the upright system code, percent of
                                              the spine height (0 = none)                        */
    u32         cap_rgb, cap_text_rgb;
} spine_profile_t;

/* text callbacks: draw upright text into a horizontal strip, measure it */
typedef int (*spine_text_fn)(fb_t *fb, int x, int y, const char *s, u32 argb, void *ctx);
typedef int (*spine_textw_fn)(const char *s, void *ctx);
typedef struct { spine_text_fn tf; spine_textw_fn wf; int line_h; void *ctx; } spine_font_t;

/* out: w*h pixels (w = thickness, h = spine height). strip: scratch of w*h
 * pixels. band_font prints the wordmark and the cap mark; title_font prints
 * the game title (falls back to band_font when the title does not fit).
 * cover: the front art whose edge wraps onto the spine (0 = tinted paper);
 * fold_right: 1 when the cover is to the RIGHT of the spine (left-shelf cases),
 * so the spine's right column is the fold and the cover's LEFT edge continues
 * onto it; 0 = cover on the left, the cover's RIGHT edge continues. */
void spine_bake(u32 *out, int w, int h, const spine_profile_t *p, const char *title, u32 tint_rgb,
                const asset_img_t *cover, int fold_right,
                const spine_font_t *band_font, const spine_font_t *title_font, u32 *strip);

/* REV3.12i: default retail box front for a game with no artwork (texture of
 * w*h pixels): system paper tinted by the game's accent, the platform band
 * (vertical on the left for GBA/PS2/GC, across the top otherwise) with the
 * wordmark, a printed frame and grain. The caller prints the title/code on
 * top. strip: scratch of at least max(w,h)*64 pixels. Constructed, not scanned. */
typedef struct {
    u32 base_rgb; int base_mix_q8;         /* paper tint toward the game accent */
    u32 band_rgb, band_text_rgb; int band_vertical, band_pct;
    const char *brand, *brand_short;
} cover_profile_t;
void spine_default_cover(u32 *out, int w, int h, const cover_profile_t *p, u32 accent_rgb,
                         spine_text_fn tf, spine_textw_fn wf, int line_h, void *ctx, u32 *strip);

#endif
