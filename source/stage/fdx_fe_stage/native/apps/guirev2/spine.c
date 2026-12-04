/* LUAp0rt GUI — constructed retail spine textures (REV3.12g..i, REV3.12j
 * authenticity rework). See spine.h.
 *
 * REV3.12j: a real spine is the same printed material as the cover, not a
 * separate coloured strip. The texture is built from the cover itself: for
 * every row the colour of the cover's outer 6 % of columns is averaged and
 * smoothed along the spine, so the side face continues the cover's colours
 * row by row (continuous at the fold) without smearing pixels; plastic cases
 * keep it slightly darker than the front (the side is in its own shadow),
 * cardboard boxes pull it toward charcoal board print. On that material the
 * system code (upright, top), the platform wordmark (condensed to its
 * printed length) and the title are printed directly in light or dark ink
 * chosen by the material's luminance, with a soft contrast vignette behind
 * the title instead of a label box. Plastic: lit rim at the fold, darker
 * back edge, dark corners. Cardboard: light folded board edge, dark cut
 * edge, a printed hairline under the wordmark. No scans, logos or ratings. */
#include "spine.h"

static u32 lerp3(u32 a, u32 b, int t) {                                        /* t Q8 */
    u32 r = (((a >> 16) & 0xFF) * (256 - t) + ((b >> 16) & 0xFF) * t) >> 8;
    u32 g = (((a >> 8) & 0xFF) * (256 - t) + ((b >> 8) & 0xFF) * t) >> 8;
    u32 bl = ((a & 0xFF) * (256 - t) + (b & 0xFF) * t) >> 8;
    return (r << 16) | (g << 8) | bl;
}
static u32 addc(u32 c, int n) {
    int r = (int)((c >> 16) & 0xFF) + n, g = (int)((c >> 8) & 0xFF) + n, b = (int)(c & 0xFF) + n;
    r = r < 0 ? 0 : r > 255 ? 255 : r; g = g < 0 ? 0 : g > 255 ? 255 : g; b = b < 0 ? 0 : b > 255 ? 255 : b;
    return ((u32)r << 16) | ((u32)g << 8) | (u32)b;
}
static u32 lum(u32 c) { return (((c >> 16) & 0xFF) * 77 + ((c >> 8) & 0xFF) * 150 + (c & 0xFF) * 29) >> 8; }
static int font_ok(const spine_font_t *f, int SH) { return f && f->tf && f->wf && f->line_h > 0 && SH >= f->line_h; }

/* The platform wordmark along the spine in [x0, x1): printed at full size when it fits; otherwise rendered
 * at full size into the scratch buffer (band colour background) and box-sampled along the spine so the
 * whole wordmark fits the band, condensed by up to 45 % -- the look of the narrow wordmarks printed on
 * real spines. Narrower than that: the short code. Returns 1 when something was printed. */
static int spine_wordmark(fb_t *sfb, u32 *scratch, int SW, int SH, int x0, int x1, const spine_font_t *bf,
                          const char *brand, const char *brand_short, u32 band_rgb, u32 text_rgb)
{
    (void)band_rgb;
    int room = x1 - x0 - 10; if (room < 8) return 0;
    const char *s = brand; int tw = brand && brand[0] ? bf->wf(brand, bf->ctx) : 0;
    if (tw <= 0 || tw * 55 > room * 100) { s = brand_short; tw = s && s[0] ? bf->wf(s, bf->ctx) : 0; if (tw <= 0 || tw > room) return 0; }
    int ty = (SH - bf->line_h) / 2;
    if (tw <= room) { int px = x0 + (x1 - x0 - tw) / 2; bf->tf(sfb, px, ty, s, 0xFF000000u | text_rgb, bf->ctx); bf->tf(sfb, px + 1, ty, s, 0xFF000000u | text_rgb, bf->ctx); return 1; }   /* printed twice, 1 px apart: the heavier weight of a printed wordmark */
    /* coverage pass: white text on black, box-sampled along the spine, then lerped onto the strip's own
     * material so the condensed wordmark sits on the continuous background (REV3.12j) */
    int sw = tw + 2; if (sw > SW) sw = SW;
    fb_t t; t.pixels = scratch; t.pitch = sw; t.w = sw; t.h = SH;
    for (int i = 0; i < sw * SH; i++) scratch[i] = 0xFF000000u;
    bf->tf(&t, 1, ty, s, 0xFFFFFFFFu, bf->ctx); bf->tf(&t, 2, ty, s, 0xFFFFFFFFu, bf->ctx);   /* faux bold before condensing */
    int dw = room, dx0 = x0 + (x1 - x0 - dw) / 2;
    for (int y = 0; y < SH; y++) for (int x = 0; x < dw; x++) {
        int s0 = x * sw / dw, s1 = (x + 1) * sw / dw; if (s1 <= s0) s1 = s0 + 1; if (s1 > sw) s1 = sw;
        u32 cov = 0, n = 0;
        for (int k = s0; k < s1; k++) { cov += scratch[y * sw + k] & 0xFF; n++; }
        cov /= n; if (!cov) continue;
        u32 *d = &sfb->pixels[y * sfb->pitch + dx0 + x];
        *d = 0xFF000000u | lerp3(*d & 0xFFFFFFu, text_rgb & 0xFFFFFFu, (int)(cov * 256 / 255));
    }
    return 1;
}
void spine_bake(u32 *out, int w, int h, const spine_profile_t *p, const char *title, u32 tint_rgb,
                const asset_img_t *cover, int fold_right,
                const spine_font_t *bf, const spine_font_t *tf, u32 *strip)
{
    if (!out || !strip || !p || w < 2 || h < 16) return;
    const int SW = h, SH = w;                                                    /* strip: along the spine x thickness */
    const int card = p->kind == 1;
    u32 base = lerp3(tint_rgb & 0xFFFFFFu, p->paper_rgb & 0xFFFFFFu, p->paper_mix_q8);
    int use_cover = cover && cover->px && cover->w >= 16 && cover->h >= 16;
    int wrap_cols = use_cover ? (int)cover->w * 6 / 100 : 0; if (wrap_cols < 3) wrap_cols = 3;
    /* 1. material: one colour per row = the cover's outer columns averaged (3 rows x wrap_cols), then two
     *    box-smoothing passes along the spine (in `out`, free scratch until the rotation) */
    u32 *rowc = out;                                                             /* SW entries */
    for (int x = 0; x < SW; x++) {
        u32 c = base;
        if (use_cover) {
            int cy = (int)((s64)x * cover->h / SW); if (cy >= (int)cover->h) cy = cover->h - 1;
            u32 r = 0, g = 0, b = 0, n = 0;
            for (int k = 0; k < wrap_cols; k += 2) { int cx = fold_right ? k : (int)cover->w - 1 - k; u32 s = cover->px[(u32)cy * cover->w + (u32)cx];   /* REV3.12n: half-res sampling */
                r += (s >> 16) & 0xFF; g += (s >> 8) & 0xFF; b += s & 0xFF; n++; }
            if (n) c = ((r / n) << 16) | ((g / n) << 8) | (b / n);
        }
        rowc[x] = c;
    }
    for (int pass = 0; pass < 2; pass++) {
        u32 prev = rowc[0];
        for (int x = 0; x < SW; x++) {
            int x0 = x - 6 < 0 ? 0 : x - 6, x1 = x + 6 >= SW ? SW - 1 : x + 6; u32 r = 0, g = 0, b = 0, n = 0;
            for (int k = x0; k <= x1; k++) { u32 c = k < x ? (k == x - 1 ? prev : rowc[k]) : rowc[k]; r += (c >> 16) & 0xFF; g += (c >> 8) & 0xFF; b += c & 0xFF; n++; }
            prev = rowc[x]; rowc[x] = ((r / n) << 16) | ((g / n) << 8) | (b / n);
        }
    }
    u64 lum_sum = 0;
    for (int x = 0; x < SW; x++) {
        u32 c = rowc[x];
        if (use_cover) c = lerp3(c, base, card ? 120 : 36);                      /* cardboard: board print carrying the front's tones; plastic: the front's own colour */
        c = lerp3(c, 0x0A0C14u, card ? 112 : 136);                               /* REV3.12o addendum: a predominantly dark material, the cover's tones only as a subtle tint */
        rowc[x] = c; lum_sum += lum(c);
    }
    u32 L = (u32)(lum_sum / (u32)SW);
    int light = L > 140;
    u32 ink = light ? 0x1E1C28u : 0xF2F2F6u, ink_soft = light ? 0x3A3848u : 0xD8DAE4u, shadow = light ? 0x60FFFFFFu : 0x90000000u;
    /* 2. REV3.12m: no printed layout on the side any more -- the spine is the front carried round the hinge; only
     *    the title is set along it, quietly, for readability (no code mark, no wordmark, no label art) */
    int cap = 0, wm1 = SW / 10;
    /* 3. paint the material with the fold / edge treatment and grain */
    u32 seed = 0x9E3779B9u ^ tint_rgb;
    for (int y = 0; y < SH; y++) {
        int dist = fold_right ? y : SH - 1 - y;                                  /* distance from the fold across the thickness */
        for (int x = 0; x < SW; x++) {
            u32 c = rowc[x];
            u32 hsh = (u32)x * 374761393u + (u32)y * 668265263u + seed; hsh = (hsh ^ (hsh >> 13)) * 1274126177u;
            int n = (int)((hsh >> 29) & 3) - 1; if (card) n += (int)((hsh >> 27) & 3) - 1 + ((x % 3) == 0 ? -2 : 0);   /* faint print grain; board: coarser + a faint fibre line every 3rd row */
            if (!card) { int gd = dist - (SH * 3) / 10; if (gd < 0) gd = -gd; if (gd < 2) n += 3 - gd; }                      /* plastic: a faint gloss line at 30 % of the thickness */
            int fold;
            if (!card) fold = dist == 0 ? 14 : dist == 1 ? 4 : dist == SH - 1 ? -30 : dist == SH - 2 ? -12 : -(dist * 10) / (SH > 1 ? SH - 1 : 1);   /* plastic: gentle hinge rim, darker toward the back */
            else       fold = dist == 0 ? 14 : dist == 1 ? -6 : dist == SH - 1 ? -30 : dist == SH - 2 ? 4 : 0;                                      /* board: light folded edge, dark cut edge */
            c = addc(c, n + fold);
            if (x < 2 || x >= SW - 2) c = addc(c, card ? -36 : -30);              /* box ends */
            else if (card && (x == 2 || x == SW - 3)) c = addc(c, 12);           /* cardboard: board face line at the ends */
            (void)wm1;
            strip[y * SW + x] = 0xFF000000u | c;
        }
    }
    /* 4. print: code mark (upright later), wordmark, title with a soft contrast vignette */
    (void)bf; (void)tf; (void)title; (void)ink; (void)ink_soft; (void)shadow; (void)light;
    if (0) {   /* REV3.12m final: NO print on the side -- reflection / continuation of the front only */
        fb_t sfb; sfb.pixels = strip; sfb.pitch = SW; sfb.w = SW; sfb.h = SH;
        (void)ink_soft; (void)tf;
        const spine_font_t *f = bf;                                               /* the small face only: a quiet printed title, not a label */
        char t[84]; int n = 0;
        while (title && title[n] && n < 79) { t[n] = title[n]; n++; }
        t[n] = 0;
        int t0 = SW / 10, avail = SW - t0 - SW / 10;                               /* centred along the spine */
        if (n > 0 && avail > 20) {
            int tw = f->wf(t, f->ctx);
            if (tw > avail && f != bf) { f = bf; tw = f->wf(t, f->ctx); }         /* try the smaller face before truncating */
            while (tw > avail && n > 1) {                                         /* safe truncation with an ellipsis */
                n--; t[n] = 0; char tmp[88]; int k = 0;
                while (t[k]) { tmp[k] = t[k]; k++; }
                tmp[k] = '.'; tmp[k + 1] = '.'; tmp[k + 2] = '.'; tmp[k + 3] = 0;
                tw = f->wf(tmp, f->ctx);
                if (tw <= avail) { for (int q = 0; q <= k + 3; q++) t[q] = tmp[q]; break; }
            }
            int tx = t0 + (avail - tw) / 2;
            int fty = (SH - f->line_h) / 2;
            u32 qink = lerp3(ink, rowc[tx + tw / 2 < SW ? tx + tw / 2 : SW - 1], 72);   /* quiet ink: pulled toward the material */
            f->tf(&sfb, tx + 1, fty + 1, t, (shadow & 0xFFFFFFu) | 0x50000000u, f->ctx);
            f->tf(&sfb, tx, fty, t, 0xFF000000u | qink, f->ctx);
        }
    }
    /* rotate clockwise into the spine texture: the strip start (code, wordmark) is at
     * the top of the spine and the text reads top to bottom */
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            out[y * w + x] = strip[(w - 1 - x) * SW + y];
    (void)cap;                                                                   /* REV3.12m: no code mark on the side */
}

void spine_default_cover(u32 *out, int w, int h, const cover_profile_t *p, u32 accent_rgb,
                         spine_text_fn tf, spine_textw_fn wf, int line_h, void *ctx, u32 *strip)
{
    /* REV3.12m: fallback packaging after the operator's reference -- a printed retail box whose main face is a LARGE
     * GREY TITLE FIELD: platform band (vertical silver band with the code box for the handheld profile, light top band
     * for the console profiles), a dark printed border tinted by the game's accent, the grey field (matte paper, soft
     * top-left light, faint grain) that carries the bold title, a darker bottom strip for the small print and the code
     * badge, box edges. The caller prints the title and badge (dcov_print). Table driven as in REV3.12l. */
    if (!out || !p || w < 32 || h < 32) return;
    u32 base = lerp3(p->base_rgb & 0xFFFFFFu, accent_rgb & 0xFFFFFFu, p->base_mix_q8);   /* border / box print */
    int bw = (p->band_vertical ? w : h) * p->band_pct / 100;
    int strip_y = h - h * 12 / 100;
    int fx0 = (p->band_vertical ? bw : 0) + 12, fy0 = (p->band_vertical ? 0 : bw) + 12, fx1 = w - 12, fy1 = strip_y - 8;   /* the grey field */
    int gx = fx0 + (fx1 - fx0) * 28 / 100, gy = fy0 + (fy1 - fy0) * 22 / 100, gr = (fx1 - fx0) * 70 / 100;              /* paper light */
    u32 seed = 0x7F4A7C15u ^ accent_rgb;
    u32 *rowc = strip;                                                            /* field grey per row */
    int fh = fy1 - fy0 > 0 ? fy1 - fy0 : 1;
    for (int y = 0; y < h; y++) { int t = y < fy0 ? 0 : y > fy1 ? 256 : (y - fy0) * 256 / fh; rowc[y] = lerp3(0xB4B8C2u, 0x8E929Cu, t); }   /* REV3.12p: a step darker, more premium */
    u32 bandc[400]; int bn = bw > 400 ? 400 : bw;
    for (int i = 0; i < bn; i++) {
        if (p->band_vertical) {                                                  /* REV3.12p: brushed metal -- dark edge, bright highlight at 38 %, mid-dark edge */
            int t = i * 256 / (bw > 1 ? bw : 1), hi = 97; u32 lo = addc(p->band_rgb & 0xFFFFFFu, -70), br = addc(p->band_rgb & 0xFFFFFFu, 30), lo2 = addc(p->band_rgb & 0xFFFFFFu, -46);
            bandc[i] = t < hi ? lerp3(lo, br, t * 256 / hi) : lerp3(br, lo2, (t - hi) * 256 / (256 - hi));
        } else bandc[i] = lerp3(addc(p->band_rgb & 0xFFFFFFu, 14), addc(p->band_rgb & 0xFFFFFFu, -18), i * 256 / (bw > 1 ? bw : 1));
    }
    u32 glut[520]; s64 r2 = (s64)gr * gr; int gn = (int)(r2 >> 7) + 1; if (gn > 520) gn = 520;
    for (int i = 0; i < gn; i++) { s64 d2 = (s64)i << 7; int t = (int)(256 - d2 * 256 / (r2 > 0 ? r2 : 1)); if (t < 0) t = 0; t = (t * t) >> 8; glut[i] = (u32)((t * 40) >> 8); }
    int dx2[400]; for (int x = 0; x < w && x < 400; x++) { int dx = x - gx; dx2[x] = dx * dx; }
    u32 border_top = addc(base, 10), border_bot = addc(base, -24);
    for (int y = 0; y < h; y++) {
        int dy = y - gy, dy2 = dy * dy; u32 *row = out + (ptrdiff_t)y * w;
        u32 bcol = lerp3(border_top, border_bot, y * 256 / (h > 1 ? h : 1));
        for (int x = 0; x < w; x++) {
            int in_band = p->band_vertical ? x < bw : y < bw;
            int in_field = !in_band && x >= fx0 && x < fx1 && y >= fy0 && y < fy1;
            u32 c;
            if (in_band) { int bi = p->band_vertical ? x : y; c = bandc[bi < bn ? bi : bn - 1]; }
            else if (in_field) {
                c = rowc[y];
                int d2 = dx2[x < 400 ? x : 399] + dy2; if ((s64)d2 < r2) { int gi = d2 >> 7; if (gi < gn) { u32 a = glut[gi]; if (a) c = lerp3(c, 0xFFFFFFu, (int)a); } }
                if (x == fx0 || x == fx1 - 1 || y == fy0 || y == fy1 - 1) c = addc(c, -34);     /* the field's cut edge */
                else if (x == fx0 + 1 || y == fy0 + 1) c = addc(c, 16);                          /* paper lip catching the light */
            } else {
                c = bcol;
                { int dx0 = fx0 - 1 - x, dx1 = x - fx1, dy0 = fy0 - 1 - y, dy1 = y - fy1;          /* REV3.12p: silver frame 2 px outside the field */
                  int near = (x >= fx0 - 3 && x < fx1 + 3 && y >= fy0 - 3 && y < fy1 + 3) && (dx0 >= 1 || dx1 >= 1 || dy0 >= 1 || dy1 >= 1);
                  if (near) c = lerp3(c, 0xB8BCC6u, 170); }
                if (y >= strip_y) c = lerp3(c, 0x000000u, 70);                     /* bottom strip: small-print area */
                if (y == strip_y) c = addc(c, 22);
            }
            u32 hsh = (u32)x * 374761393u + (u32)y * 668265263u + seed; hsh = (hsh ^ (hsh >> 13)) * 1274126177u;
            c = addc(c, (int)((hsh >> 28) & 7) - 3);                                  /* paper grain */
            if (!p->band_vertical && !in_band && (y % 3) == 0) c = addc(c, -2);      /* board texture (console profiles) */
            int e = p->band_vertical ? x - bw : y - bw;                              /* band edge: dark rule + light line */
            if (!p->band_vertical) { if (e >= 0 && e < 3) c = lerp3(c, 0xC01C26u, 220); else if (e == 3 || e == 4) c = lerp3(c, 0x000000u, 160); else if (in_band && y < 2) c = lerp3(c, 0x3A3A44u, 120); }   /* REV3.12p: red accent rule under the black header, soft top edge */
            else { if (e == 0 || e == 1) c = addc(c, -44); else if (e == 2) c = addc(c, 18); }
            if (x < 2 || y < 2 || x >= w - 2 || y >= h - 2) c = addc(c, -46);        /* box edge */
            row[x] = 0xFF000000u | c;
        }
    }
    if (!tf || !wf || line_h <= 0) return;
    const char *br = p->brand;
    if (p->band_vertical) {                                                      /* code box at the top of the band, then the wordmark top -> bottom */
        fb_t ofb; ofb.pixels = out; ofb.pitch = w; ofb.w = w; ofb.h = h;
        int box = bw - 8, by0 = 8;
        for (int y = by0; y < by0 + box && y < h; y++) for (int x = 4; x < 4 + box && x < w; x++) {
            int rx = x - 4 < 6 ? 6 - (x - 4) : x - 4 >= box - 6 ? x - 4 - (box - 7) : 0, ry = y - by0 < 6 ? 6 - (y - by0) : y - by0 >= box - 6 ? y - by0 - (box - 7) : 0;
            if (rx * rx + ry * ry > 36) continue;
            out[y * w + x] = 0xFF000000u | lerp3(out[y * w + x] & 0xFFFFFFu, p->band_text_rgb & 0xFFFFFFu, 230);
        }
        if (p->brand_short && p->brand_short[0]) { int cw = wf(p->brand_short, ctx); if (cw <= box) tf(&ofb, 4 + (box - cw) / 2, by0 + (box - line_h) / 2, p->brand_short, 0xFF000000u | p->band_rgb, ctx); }
        int SW = h - (by0 + box + 16) - 8, SH = bw - 8; if (SH < line_h || SW < 16 || !strip) return;
        for (int i = 0; i < SW * SH; i++) strip[i] = 0;
        fb_t sfb; sfb.pixels = strip; sfb.pitch = SW; sfb.w = SW; sfb.h = SH;
        if (!br || wf(br, ctx) > SW - 24) br = p->brand_short;
        if (br && br[0]) { int tw = wf(br, ctx); int px = (SW - tw) / 2, py = (SH - line_h) / 2;
            tf(&sfb, px - 1, py - 1, br, 0xFFF2F4F8u, ctx); tf(&sfb, px, py - 1, br, 0xFFF2F4F8u, ctx);   /* REV3.12p emboss: light edge up-left ... */
            tf(&sfb, px, py, br, 0xFF000000u | p->band_text_rgb, ctx); tf(&sfb, px + 1, py, br, 0xFF000000u | p->band_text_rgb, ctx); }   /* ... under bold dark lettering */
        for (int y = 0; y < SW; y++) for (int x = 0; x < SH; x++) {              /* out(x,y) = strip(sx = y, sy = SH-1-x): tops to the right, reads downward */
            u32 c = strip[(SH - 1 - x) * SW + y]; if (!c) continue;
            int ox = 4 + x, oy = by0 + box + 16 + y; if (ox < w && oy < h) out[oy * w + ox] = c;
        }
    } else {
        fb_t ofb; ofb.pixels = out; ofb.pitch = w; ofb.w = w; ofb.h = h;
        if (!br || wf(br, ctx) > w - 40) br = p->brand_short;
        if (br && br[0]) { int tw = wf(br, ctx); int px = (w - tw) / 2; tf(&ofb, px, (bw - line_h) / 2, br, 0xFF000000u | p->band_text_rgb, ctx); tf(&ofb, px + 1, (bw - line_h) / 2, br, 0xFF000000u | p->band_text_rgb, ctx); }
    }
}
