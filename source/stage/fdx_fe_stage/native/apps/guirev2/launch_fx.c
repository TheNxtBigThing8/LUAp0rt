/* REV3.15g3a launch experience: sound synthesis, splash plate, fade pass. See launch_fx.h. */
#include "launch_fx.h"
#include "space_r2.h"
#include "fx_simd.h"
/* S1P1 LOADBAR BEGIN */
#if GUIREV2_LOADBAR
#include "../../include/luaport_loadbar.h"   /* S1P1 change 2: the shared straight loading bar replaces the neon line */
#endif
/* S1P1 LOADBAR END */
/* UX2 LOADING IDENTITY BEGIN */
#if GUIREV2_UX2_LOADING_IDENTITY
#include "ui_logic.h"                        /* UX2: ui_load_title_fit */
#endif
/* UX2 LOADING IDENTITY END */

/* ============================================================== sound ==== */
/* sin(2*pi*phase), phase Q32 turns -> Q15. Parabolic approximation with the
 * standard 0.225 correction (third harmonic about -60 dB): inaudible here. */
static s32 lfx_sin(u32 ph) {
    s32 x = (s32)ph >> 16;                                   /* Q15 over [-1, 1) = one turn */
    s32 ax = x < 0 ? -x : x;
    s32 y = (s32)(((s64)4 * x * (32768 - ax)) >> 15);
    s32 ay = y < 0 ? -y : y;
    y += (s32)(((s64)7373 * ((((s64)y * ay) >> 15) - y)) >> 15);
    return y > 32767 ? 32767 : y < -32767 ? -32767 : y;
}
#define LFX_HZ(f_milli) ((u32)(((u64)(f_milli) << 32) / (1000ull * LFX_SND_RATE)))   /* phase increment for f in mHz */

/* A warm click, a pitch-drop "pop", a short bass accent and a shimmer of three
 * consonant high partials (E7 / B7 / E8, slightly detuned between the channels).
 * Every layer is generated here from oscillators and one noise source. */
void lfx_synth_launch(s16 *out) {
    u32 ph_pop = 0, ph_pop2 = 0, ph_bass = 0, ph_sh[3][2] = { { 0, 0 }, { 0, 0 }, { 0, 0 } };
    static const u32 sh_mhz[3] = { 2637020u, 3951070u, 5274040u };
    u32 seed = 0x13579BDFu; s32 lp = 0;
    u32 e_pop = 0, e_bass = 0, e_sh = 0;                     /* envelopes: Q30 state (no truncation in the tails), used as Q15 */
    for (u32 n = 0; n < LFX_SND_FRAMES; n++) {
        s32 L = 0, R = 0;

        if (n < 336u) {                                      /* click: 7 ms of low-passed noise, squared decay */
            seed = seed * 1664525u + 1013904223u;
            s32 nz = (s32)(seed >> 16) - 32768;
            lp += (nz - lp) >> 2;
            s32 k = (s32)(336u - n); s32 env = (k * k * 29) / 100;      /* Q15 at n = 0, squared decay to 0 */
            s32 v = (s32)(((s64)lp * env) >> 15); v = (v * 7) >> 5;         /* 0.22 */
            L += v; R += v;
        }

        {   /* pop: 880 -> 440 Hz over 60 ms, 1 ms attack, ~35 ms decay; a quiet octave above adds warmth */
            u32 f_mhz = 440000u;
            if (n < 2880u) { u32 k = 2880u - n; f_mhz += (u32)(((u64)440000u * k * k) / (2880ull * 2880ull)); }
            ph_pop += LFX_HZ(f_mhz); ph_pop2 += LFX_HZ(f_mhz * 2u);
            if (n < 48u) e_pop = ((n + 1u) * 682u) << 15; else e_pop = (u32)(((u64)e_pop * 65497u) >> 16);
            s32 v = (s32)(((s64)lfx_sin(ph_pop) * (s32)(e_pop >> 15)) >> 15);
            s32 w = (s32)(((s64)lfx_sin(ph_pop2) * (s32)(e_pop >> 15)) >> 15);
            v = (v * 25) >> 6; w = (w * 5) >> 6;                           /* 0.39 + 0.08 */
            L += v + w; R += v + w;
        }

        {   /* bass accent: 90 -> 55 Hz over 180 ms, 2 ms attack, ~75 ms decay */
            u32 f_mhz = 55000u;
            if (n < 8640u) { u32 k = 8640u - n; f_mhz += (u32)(((u64)35000u * k * k) / (8640ull * 8640ull)); }
            ph_bass += LFX_HZ(f_mhz);
            if (n < 96u) e_bass = ((n + 1u) * 341u) << 15; else e_bass = (u32)(((u64)e_bass * 65518u) >> 16);
            s32 v = (s32)(((s64)lfx_sin(ph_bass) * (s32)(e_bass >> 15)) >> 15); v = (v * 21) >> 6;   /* 0.33 */
            L += v; R += v;
        }

        if (n >= 720u) {                                     /* shimmer: enters at 15 ms, 20 ms attack, ~150 ms decay */
            u32 m = n - 720u;
            if (m < 960u) e_sh = ((m + 1u) * 34u) << 15; else e_sh = (u32)(((u64)e_sh * 65528u) >> 16);
            for (int p = 0; p < 3; p++) {
                ph_sh[p][0] += LFX_HZ(sh_mhz[p]);
                ph_sh[p][1] += LFX_HZ(sh_mhz[p] + sh_mhz[p] / 250u);        /* right channel +0.4 %: slow, wide beating */
                s32 a = (p == 0) ? 22 : (p == 1) ? 16 : 12;                 /* /256: 0.086, 0.063, 0.047 */
                L += (s32)(((s64)lfx_sin(ph_sh[p][0]) * (s32)(e_sh >> 15)) >> 15) * a >> 8;
                R += (s32)(((s64)lfx_sin(ph_sh[p][1]) * (s32)(e_sh >> 15)) >> 15) * a >> 8;
            }
        }

        if (n + 1440u >= LFX_SND_FRAMES) {                   /* 30 ms tail fade to exact silence */
            s32 k = (s32)(LFX_SND_FRAMES - n);
            L = (L * k) / 1440; R = (R * k) / 1440;
        }
        L = (L * 154) >> 8; R = (R * 154) >> 8;              /* overall level: peak about 45 % of full scale, a little above the pack's whoosh, so it reads as the
                                                                 loudest interface sound without jumping out of the mix */
        if (L > 30000) L = 30000 + ((L - 30000) >> 3);       /* gentle knee; the peak sits below it by design */
        if (L < -30000) L = -30000 + ((L + 30000) >> 3);
        if (R > 30000) R = 30000 + ((R - 30000) >> 3);
        if (R < -30000) R = -30000 + ((R + 30000) >> 3);
        out[2 * n]     = (s16)(L > 32767 ? 32767 : L < -32767 ? -32767 : L);
        out[2 * n + 1] = (s16)(R > 32767 ? 32767 : R < -32767 ? -32767 : R);
    }
}

/* ============================================================= splash ==== */
static inline u32 lfx_lerp_rgb(u32 a, u32 b, int t /* 0..256 */) {
    u32 ar = (a >> 16) & 0xFF, ag = (a >> 8) & 0xFF, ab = a & 0xFF, br = (b >> 16) & 0xFF, bg = (b >> 8) & 0xFF, bb = b & 0xFF;
    return ((ar + (((int)br - (int)ar) * t >> 8)) << 16) | ((ag + (((int)bg - (int)ag) * t >> 8)) << 8) | (ab + (((int)bb - (int)ab) * t >> 8));
}
/* "lighten" blend: toward `rgb` by cov (0..256), never darker than what is there.
 * Overlapping stamps of a dense stroke therefore do not accumulate. */
static inline void lfx_lighten(u32 *d, u32 rgb, int cov) {
    if (cov <= 0) return;
    if (cov > 256) cov = 256;
    u32 v = *d;
    u32 r = (v >> 16) & 0xFF, g = (v >> 8) & 0xFF, b = v & 0xFF;
    u32 nr = r + (((int)((rgb >> 16) & 0xFF) - (int)r) * cov >> 8);
    u32 ng = g + (((int)((rgb >> 8) & 0xFF) - (int)g) * cov >> 8);
    u32 nb = b + (((int)(rgb & 0xFF) - (int)b) * cov >> 8);
    *d = 0xFF000000u | ((nr > r ? nr : r) << 16) | ((ng > g ? ng : g) << 8) | (nb > b ? nb : b);
}
static int lfx_isqrt(int v) { int r = 0, b = 1 << 28; if (v <= 0) return 0; while (b > v) b >>= 2; while (b) { int t = r + b; r >>= 1; if (v >= t) { v -= t; r += b; } b >>= 2; } return r; }

/* soft round stamp at a sub-pixel centre (Q4): a solid core of radius `core_q4`
 * with a one-pixel anti-aliased edge, or -- when halo != 0 -- a quadratic falloff
 * to nothing at `rad_q4` scaled by `peak` (0..256). */
static void lfx_stamp(fb_t *fb, int cx_q4, int cy_q4, int rad_q4, u32 rgb, int peak, int halo) {
    int x0 = (cx_q4 - rad_q4) >> 4, x1 = ((cx_q4 + rad_q4) >> 4) + 1, y0 = (cy_q4 - rad_q4) >> 4, y1 = ((cy_q4 + rad_q4) >> 4) + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= fb->w) x1 = fb->w - 1;
    if (y1 >= fb->h) y1 = fb->h - 1;
    for (int y = y0; y <= y1; y++) {
        u32 *row = fb->pixels + (ptrdiff_t)y * fb->pitch;
        int dy = (y << 4) + 8 - cy_q4;
        for (int x = x0; x <= x1; x++) {
            int dx = (x << 4) + 8 - cx_q4, d2 = dx * dx + dy * dy;
            if (d2 >= rad_q4 * rad_q4) continue;
            int cov;
            if (halo) { int f = 256 - (int)(((s64)d2 * 256) / ((s64)rad_q4 * rad_q4)); cov = (((f * f) >> 8) * peak) >> 8; }
            else      { int d = lfx_isqrt(d2); cov = ((rad_q4 - d) * 16); if (cov > 256) cov = 256; cov = (cov * peak) >> 8; }
            lfx_lighten(&row[x], rgb, cov);
        }
    }
}

/* S1P1 LOADBAR BEGIN */
#if !GUIREV2_LOADBAR
/* S1P1 LOADBAR END */
/* The neon line of the reference: a smooth wave rising to the right, as a
 * Catmull-Rom spline through nine points (1920x1080 coordinates). */
#define LFX_CURVE_N 9
static const short lfx_cx[LFX_CURVE_N] = { 258, 480, 720, 912, 1128, 1260, 1380, 1536, 1656 };
static const short lfx_cy[LFX_CURVE_N] = { 622, 564, 408, 350,  442,  510,  541,  474,  298 };
#define LFX_SEG_STEPS 512                      /* per segment: well under half a pixel per step */
#define LFX_TRACER_SEG 4                       /* the tracer rests ON the fifth control point ... */
#define LFX_TRACER_T   0                       /* ... i.e. at parameter (segment 4, t 0)          */

static void lfx_curve_point(int seg, int t_q10, int *x_q4, int *y_q4) {
    int i0 = seg > 0 ? seg - 1 : 0, i1 = seg, i2 = seg + 1, i3 = seg + 2 < LFX_CURVE_N ? seg + 2 : LFX_CURVE_N - 1;
    s64 t = t_q10, t2 = (t * t) >> 10, t3 = (t2 * t) >> 10;
    for (int k = 0; k < 2; k++) {
        const short *p = k ? lfx_cy : lfx_cx;
        s64 p0 = p[i0], p1 = p[i1], p2 = p[i2], p3 = p[i3];
        s64 v = 2 * p1 * 1024 + (-p0 + p2) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t2 + (-p0 + 3 * p1 - 3 * p2 + p3) * t3;   /* x 2 x Q10 */
        int q4 = (int)((v * 16) / 2048);
        if (k) *y_q4 = q4; else *x_q4 = q4;
    }
}
/* S1P1 LOADBAR BEGIN */
#endif
/* S1P1 LOADBAR END */

#define LFX_C_VIOLET  0x5B4FD6u
#define LFX_C_CYAN    0x8FE4FFu
#define LFX_C_WHITE   0xF2F6FFu
#define LFX_C_TEXT    0xEEF1FFu
#define LFX_C_SOFT    0xA9AFD0u

static u8 lfx_cov[560 * 128];                  /* the wordmark's coverage at its native size, for the smooth enlargement */
static struct { int valid, word_w, word_h, scale_q8, ox, oy, dw, dh; } lfx_wm;   /* C4R2: where the last bake put the wordmark */
static u8 *lfx_halo;                           /* C4R2: blurred copy of lfx_cov (560 x 128, caller-owned direct memory), 0 = no halo */
void lfx_set_halo_buffer(void *buf) { lfx_halo = (u8 *)buf; }
/* separable box blur (radius 5, two passes ~ a soft bell) of the wordmark coverage into lfx_halo; runs once per
   bake, on the thread that bakes (the loader), never per frame */
static void lfx_bake_halo(int ww, int wh) {
    if (!lfx_halo || ww <= 0 || wh <= 0) return;
    static u16 tmp[560];
    for (int y = 0; y < 128; y++) for (int x = 0; x < 560; x++) lfx_halo[y * 560 + x] = (y < wh && x < ww) ? lfx_cov[y * 560 + x] : 0;
    const int R = 5, N = 2 * R + 1;
    for (int pass = 0; pass < 2; pass++) {
        for (int y = 0; y < wh; y++) {                                           /* horizontal */
            u8 *row = lfx_halo + y * 560; int acc = 0;
            for (int x = -R; x <= R; x++) acc += (x >= 0 && x < ww) ? row[x] : 0;
            for (int x = 0; x < ww; x++) { tmp[x] = (u16)(acc / N); int a0 = x - R, a1 = x + R + 1; acc += (a1 < ww ? row[a1] : 0) - (a0 >= 0 ? row[a0] : 0); }
            for (int x = 0; x < ww; x++) row[x] = (u8)tmp[x];
        }
        for (int x = 0; x < ww; x++) {                                           /* vertical */
            int acc = 0;
            for (int y = -R; y <= R; y++) acc += (y >= 0 && y < wh) ? lfx_halo[y * 560 + x] : 0;
            for (int y = 0; y < wh; y++) { tmp[y] = (u16)(acc / N); int a0 = y - R, a1 = y + R + 1; acc += (a1 < wh ? lfx_halo[a1 * 560 + x] : 0) - (a0 >= 0 ? lfx_halo[a0 * 560 + x] : 0); }
            for (int y = 0; y < wh; y++) lfx_halo[y * 560 + x] = (u8)tmp[y];
        }
    }
}

void lfx_bake_splash(fb_t *d, const lfx_text_t *tx) {
    const int W = d->w, H = d->h;
    int word_w = 0, word_h = 0;
    lfx_wm.valid = 0;

    /* ---- 0. the wordmark's coverage: drawn white on black at native size, then lifted
     *         into an 8-bit mask BEFORE the background is painted over the same pixels ---- */
    if (tx && tx->text && W >= 560 && H >= 128) {
        for (int y = 0; y < 128; y++) { u32 *row = d->pixels + (ptrdiff_t)y * d->pitch; for (int x = 0; x < 560; x++) row[x] = 0xFF000000u; }
        word_w = tx->text(d, tx->kind_title, 8, 8, "LUAp0rt", 0xFFFFFFFFu) + 16;
        word_h = tx->line_h(tx->kind_title) + 16;
        if (word_w > 560) word_w = 560;
        if (word_h > 128) word_h = 128;
        for (int y = 0; y < word_h; y++) { const u32 *row = d->pixels + (ptrdiff_t)y * d->pitch; for (int x = 0; x < word_w; x++) lfx_cov[y * 560 + x] = (u8)((row[x] >> 8) & 0xFF); }
    }

    /* ---- 1. background: deep navy with a soft, slightly wide lift at the centre; ordered
     *         dither so the long dark ramp does not band on a TV ---- */
    {
        static const u8 bayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
        const int cx = (W * 47) / 100, cy = (H * 48) / 100;
        const s64 R2 = (s64)(W * 62 / 100) * (W * 62 / 100);
        const s64 inv_q24 = ((s64)256 << 24) / R2;                             /* one multiply per pixel instead of a division */
        const int c0r = 13 * 256, c0g = 24 * 256, c0b = 66 * 256;            /* centre */
        const int c1r = 4 * 256,  c1g = 6 * 256,  c1b = 19 * 256;            /* far field */
        for (int y = 0; y < H; y++) {
            u32 *row = d->pixels + (ptrdiff_t)y * d->pitch;
            s64 dy = ((s64)(y - cy) * 5) / 4;                                 /* the lift is wider than it is tall */
            for (int x = 0; x < W; x++) {
                s64 dx = x - cx, d2 = dx * dx + dy * dy;
                int f = d2 >= R2 ? 256 : (int)((d2 * inv_q24) >> 24);
                f = 256 - (((256 - f) * (256 - f)) >> 8);                     /* ease: gentle near the centre, settled at the edge */
                int th = bayer[y & 3][x & 3] * 16;                            /* 0..240 of one 8-bit step */
                int r = (c0r + (((c1r - c0r) * f) >> 8) + th) >> 8, g = (c0g + (((c1g - c0g) * f) >> 8) + th) >> 8, b = (c0b + (((c1b - c0b) * f) >> 8) + th) >> 8;
                row[x] = 0xFF000000u | ((u32)r << 16) | ((u32)g << 8) | (u32)b;
            }
        }
    }

/* S1P1 LOADBAR BEGIN */
#if !GUIREV2_LOADBAR
/* S1P1 LOADBAR END */
    /* ---- 2. the neon line: a faint halo, then a thin core. Violet along its length,
     *         warming to cyan-white over the stretch that leads into the tracer ---- */
    {
        const int total = (LFX_CURVE_N - 1) * LFX_SEG_STEPS, at = LFX_TRACER_SEG * LFX_SEG_STEPS + ((LFX_TRACER_T * LFX_SEG_STEPS) >> 10);
        const int trail = (LFX_SEG_STEPS * 5) / 4, lead = LFX_SEG_STEPS / 3;      /* in curve steps */
        for (int pass = 0; pass < 2; pass++) {
            for (int s = 0; s <= total; s += pass ? 1 : 4) {
                int seg = s / LFX_SEG_STEPS, tq = ((s % LFX_SEG_STEPS) * 1024) / LFX_SEG_STEPS, x, y;
                if (seg >= LFX_CURVE_N - 1) { seg = LFX_CURVE_N - 2; tq = 1024; }
                lfx_curve_point(seg, tq, &x, &y);
                int w = 0;                                                       /* 0..256: how much of the tracer's light this point carries */
                if (s <= at && at - s < trail) { w = 256 - ((at - s) * 256) / trail; w = (w * w) >> 8; }
                else if (s > at && s - at < lead) { w = 256 - ((s - at) * 256) / lead; w = (w * w) >> 9; }
                u32 col = lfx_lerp_rgb(LFX_C_VIOLET, LFX_C_CYAN, w);
                int ends = s < 96 ? (s * 256) / 96 : (total - s) < 96 ? ((total - s) * 256) / 96 : 256;   /* the line tapers in and out */
                if (!pass) lfx_stamp(d, x, y, 7 * 16, col, ((24 + (w * 50 >> 8)) * ends) >> 8, 1);
                else       lfx_stamp(d, x, y, 17 + (w * 7 >> 8), col, ((210 + (w * 46 >> 8)) * ends) >> 8, 0);
            }
        }
        /* ---- 3. the tracer at rest: soft bloom, a cyan ring, a white heart ---- */
        {
            int x, y; lfx_curve_point(LFX_TRACER_SEG, LFX_TRACER_T, &x, &y);
            lfx_stamp(d, x, y, 46 * 16, 0x3FA8FFu, 72, 1);
            lfx_stamp(d, x, y, 20 * 16, LFX_C_CYAN, 150, 1);
            lfx_stamp(d, x, y, 9 * 16, LFX_C_CYAN, 256, 0);
            lfx_stamp(d, x, y, 6 * 16, 0x123A66u, 256, 0);                       /* the ring's dark inner band */
            { int x0 = (x >> 4) - 7, y0 = (y >> 4) - 7;                          /* (lighten cannot darken: paint the band directly) */
              for (int yy = y0; yy <= y0 + 14; yy++) for (int xx = x0; xx <= x0 + 14; xx++) {
                  if (xx < 0 || yy < 0 || xx >= W || yy >= H) continue;
                  int dx = (xx << 4) + 8 - x, dy = (yy << 4) + 8 - y, dd = lfx_isqrt(dx * dx + dy * dy);
                  int in = (6 * 16 - dd) * 16; if (in <= 0) continue; if (in > 256) in = 256;
                  u32 *p = d->pixels + (ptrdiff_t)yy * d->pitch + xx;
                  *p = 0xFF000000u | lfx_lerp_rgb(*p & 0xFFFFFFu, 0x1B4F86u, in);
              } }
            lfx_stamp(d, x, y, 4 * 16, LFX_C_WHITE, 256, 0);
        }
    }
/* S1P1 LOADBAR BEGIN */
#endif
/* S1P1 LOADBAR END */

    /* ---- 4. branding and text ---- */
    if (word_w > 0) {
        /* enlarge the wordmark to the reference's proportion: about a fifth of the screen width */
        int scale_q8 = ((W / 5) * 256) / (word_w > 16 ? word_w - 16 : 1);
        if (scale_q8 < 256) scale_q8 = 256;
        if (scale_q8 > 640) scale_q8 = 640;
        const int dw = (word_w * scale_q8) >> 8, dh = (word_h * scale_q8) >> 8;
        const int ox = (W - dw) / 2, oy = (H * 675) / 1000 - dh / 2;
        lfx_wm.word_w = word_w; lfx_wm.word_h = word_h; lfx_wm.scale_q8 = scale_q8; lfx_wm.ox = ox; lfx_wm.oy = oy; lfx_wm.dw = dw; lfx_wm.dh = dh; lfx_wm.valid = 1;
        lfx_bake_halo(word_w, word_h);
        for (int y = 0; y < dh; y++) {
            int py = oy + y; if (py < 0 || py >= H) continue;
            u32 *row = d->pixels + (ptrdiff_t)py * d->pitch;
            int syq = (y * 65536) / scale_q8, sy = syq >> 8, fy = syq & 255;      /* source row + fraction (bilinear) */
            if (sy >= word_h - 1) { sy = word_h - 1; fy = 0; }
            for (int x = 0; x < dw; x++) {
                int px = ox + x; if (px < 0 || px >= W) continue;
                int sxq = (x * 65536) / scale_q8, sx = sxq >> 8, fx = sxq & 255;
                if (sx >= word_w - 1) { sx = word_w - 1; fx = 0; }
                const u8 *c = &lfx_cov[sy * 560 + sx];
                int a0 = c[0] + (((int)c[fx ? 1 : 0] - c[0]) * fx >> 8);
                int a1 = c[fy ? 560 : 0] + (((int)c[(fy ? 560 : 0) + (fx ? 1 : 0)] - c[fy ? 560 : 0]) * fx >> 8);
                int a = a0 + ((a1 - a0) * fy >> 8);
                if (a <= 0) continue;
                a = a + (a >> 7);                                                /* 255 -> 256 */
                u32 v = row[px];
                row[px] = 0xFF000000u | lfx_lerp_rgb(v & 0xFFFFFFu, LFX_C_TEXT, a > 256 ? 256 : a);
            }
        }
/* UX2 LOADING IDENTITY BEGIN */
#if GUIREV2_UX2_LOADING_IDENTITY
        {   /* UX2: the game's identity, centred above the wordmark -- its title in the largest of three text sizes
               that fits 62 % of the width (cut with "..." beyond that), then its system's name in that system's
               accent. Nothing is read from storage: the title is the launch block's, the name the consumer row's.
               "Starting game..." remains only as the title's fallback. Baked once with the plate; nothing per frame. */
            char line[100];
            const int kinds[3] = { tx->kind_title, tx->kind_tile, tx->kind_ui };
            const int kd = kinds[ui_load_title_fit(tx->title, "Starting game...", (W * 62) / 100, tx->text_w, kinds, 3, line, (int)sizeof line)];
            const int lh = tx->line_h(kd), top = (H * 43) / 100 - (lh + 10 + tx->line_h(tx->kind_ui)) / 2;
            tx->text(d, kd, (W - tx->text_w(kd, line)) / 2, top, line, 0xFF000000u | LFX_C_TEXT);
            if (tx->system && tx->system[0])
                tx->text(d, tx->kind_ui, (W - tx->text_w(tx->kind_ui, tx->system)) / 2, top + lh + 10, tx->system, 0xFF000000u | (tx->system_rgb & 0xFFFFFFu));
        }
#else
/* UX2 LOADING IDENTITY END */
        {
            const char *msg = "Starting game...";
            int tw = tx->text_w(tx->kind_ui, msg);
            tx->text(d, tx->kind_ui, (W - tw) / 2, (H * 776) / 1000 - tx->line_h(tx->kind_ui) / 2, msg, 0xFF000000u | LFX_C_SOFT);
        }
/* UX2 LOADING IDENTITY BEGIN */
#endif
/* UX2 LOADING IDENTITY END */
    }
    {   /* three quiet dots under the text: the middle one lit */
        int y = ((H * 835) / 1000) << 4, cx = (W / 2) << 4;
        lfx_stamp(d, cx - 19 * 16, y, 3 * 16 + 4, 0x6A5FD0u, 200, 0);
        lfx_stamp(d, cx, y, 10 * 16, LFX_C_CYAN, 60, 1);
        lfx_stamp(d, cx, y, 3 * 16 + 8, LFX_C_CYAN, 256, 0);
        lfx_stamp(d, cx + 19 * 16, y, 3 * 16 + 4, 0x4E4AA8u, 200, 0);
    }
/* S1P1 LOADBAR BEGIN */
#if GUIREV2_LOADBAR
    /* ---- 5. S1P1 change 2: the shared straight loading bar, at rest (luaport_loadbar.h), near the bottom centre ---- */
    lb_draw(d->pixels, W, H, d->pitch, LB_REST);
#endif
/* S1P1 LOADBAR END */
}

/* ================================================================ fade ==== */
LP_R2_STRIP
void lfx_fade(u32 *dst, const u32 *from, const u32 *to, u32 npx, int a) {
    if (a <= 0) { for (u32 i = 0; i < npx; i++) dst[i] = from[i]; return; }
    if (a >= 256) { for (u32 i = 0; i < npx; i++) dst[i] = to[i]; return; }
    const u32 ia = (u32)(256 - a), ua = (u32)a;
    for (u32 i = 0; i < npx; i++) {
        u32 f = from[i], t = to[i];
        u32 rb = (((f & 0x00FF00FFu) * ia + (t & 0x00FF00FFu) * ua) >> 8) & 0x00FF00FFu;
        u32 g  = (((f & 0x0000FF00u) * ia + (t & 0x0000FF00u) * ua) >> 8) & 0x0000FF00u;
        dst[i] = 0xFF000000u | rb | g;
    }
}


/* ===================================================================== C4R2 */
static inline void lfx_add(u32 *p, u32 rgb, int amt) {
    if (amt <= 0) return;
    if (amt > 256) amt = 256;
    u32 v = *p, o = 0xFF000000u;
    for (int c = 0; c < 24; c += 8) { u32 x = ((v >> c) & 0xFF) + ((((rgb >> c) & 0xFF) * (u32)amt) >> 8); o |= (x > 255 ? 255 : x) << c; }
    *p = o;
}
static inline u32 lfx_mixc(u32 a, u32 b, int t) {                              /* a -> b by t/256, opaque */
    if (t <= 0) return a | 0xFF000000u;
    if (t >= 256) return b | 0xFF000000u;
    u32 o = 0xFF000000u;
    for (int c = 0; c < 24; c += 8) { int x = (int)((a >> c) & 0xFF) + ((((int)((b >> c) & 0xFF) - (int)((a >> c) & 0xFF)) * t) >> 8); o |= (u32)x << c; }
    return o;
}
/* one row of the wordmark mask (lfx_cov or lfx_halo) at scale sc (Q8 of native), centred on the plate's word box:
   the source row and its fraction are set up once per row; per pixel it is one multiply + a bilinear tap */
typedef struct { const u8 *m; int ok, ox, dw, sy, fy, inv, ww; } lfx_crow_t;
static void lfx_crow(lfx_crow_t *c, const u8 *mask, int y, int sc) {
    const int word_w = lfx_wm.word_w, word_h = lfx_wm.word_h;
    const int dw = (word_w * sc) >> 8, dh = (word_h * sc) >> 8;
    const int ox = lfx_wm.ox + lfx_wm.dw / 2 - dw / 2, oy = lfx_wm.oy + lfx_wm.dh / 2 - dh / 2, ry = y - oy;
    c->m = mask; c->ok = mask && ry >= 0 && ry < dh && dw > 0; c->ox = ox; c->dw = dw; c->ww = word_w;
    if (!c->ok) return;
    int syq = (ry * 65536) / sc; c->sy = syq >> 8; c->fy = syq & 255;
    if (c->sy >= word_h - 1) { c->sy = word_h - 1; c->fy = 0; }
    c->inv = (65536 * 256) / sc;                                              /* source px per output px, Q16 */
}
static inline int lfx_ctap(const lfx_crow_t *c, int x) {
    if (!c->ok) return 0;
    int rx = x - c->ox; if (rx < 0 || rx >= c->dw) return 0;
    int sxq = (rx * c->inv) >> 8, sx = sxq >> 8, fx = sxq & 255;
    if (sx >= c->ww - 1) { sx = c->ww - 1; fx = 0; }
    const u8 *p = c->m + c->sy * 560 + sx;
    int a0 = p[0] + (((int)p[fx ? 1 : 0] - p[0]) * fx >> 8);
    int a1 = p[c->fy ? 560 : 0] + (((int)p[(c->fy ? 560 : 0) + (fx ? 1 : 0)] - p[c->fy ? 560 : 0]) * fx >> 8);
    int a = a0 + ((a1 - a0) * c->fy >> 8);
    return a <= 0 ? 0 : a + (a >> 7);
}
LP_R2_STRIP
int lfx_arrival_rest(const lfx_arrival_t *a) {
    return a->logo_rel == 256 && a->logo_alpha >= 256 && a->bloom <= 0 && a->shine <= 0 && a->dot[0] <= 0 && a->dot[1] <= 0 && a->dot[2] <= 0;
}
int lfx_logo_row(u32 *prow, int y, int w, const lfx_arrival_t *A) {
    if (!lfx_wm.valid || !prow) return 0;
    if (A->logo_rel == 256 && A->logo_alpha >= 256 && A->bloom <= 0 && A->shine <= 0) return 0;
    const int base = lfx_wm.scale_q8, sc = (base * A->logo_rel) >> 8;
    const int big = sc > base ? sc : base, bw = (lfx_wm.word_w * ((big * 300) >> 8)) >> 8, bh = (lfx_wm.word_h * ((big * 300) >> 8)) >> 8;   /* room for the bloom */
    const int cx = lfx_wm.ox + lfx_wm.dw / 2, cy = lfx_wm.oy + lfx_wm.dh / 2;
    if (y < cy - bh / 2 || y >= cy + bh / 2) return 0;
    int x0 = cx - bw / 2, x1 = cx + bw / 2;
    if (x0 < 1) x0 = 1;
    if (x1 > w - 1) x1 = w - 1;
    /* the background without letters: interpolated between the two ends of the plate's word box row (no letter there) */
    int lx = lfx_wm.ox, rx = lfx_wm.ox + lfx_wm.dw - 1; if (lx < 0) lx = 0; if (rx >= w) rx = w - 1;
    u32 bl = prow[lx], br = prow[rx];
    lfx_crow_t cp, cs_, ch; lfx_crow(&cp, lfx_cov, y, base); lfx_crow(&cs_, lfx_cov, y, sc); lfx_crow(&ch, A->bloom > 0 ? lfx_halo : 0, y, (sc * 270) >> 8);
    int la = A->logo_alpha > 256 ? 256 : A->logo_alpha;
    for (int x = x0; x < x1; x++) {
        u32 v = prow[x];
        if (lfx_ctap(&cp, x) > 0) v = lfx_mixc(bl, br, rx > lx ? ((x - lx) * 256) / (rx - lx) : 0);   /* lift the baked letters out */
        int cs = lfx_ctap(&cs_, x);
        if (cs > 0 && la > 0) v = lfx_mixc(v, LFX_C_TEXT, (cs * la) >> 8);                          /* ... and draw them back, animated */
        if (ch.ok) { int hv = lfx_ctap(&ch, x); if (hv > 0) lfx_add(&v, 0x6FB8FFu, (hv * A->bloom) >> 8); }   /* a soft halo (pre-blurred mask) */
        if (A->shine > 0 && cs > 0) { int d = x - A->shine_cx; if (d < 0) d = -d; if (d < 96) { int t = 256 - (d * 256) / 96; lfx_add(&v, 0xFFFFFFu, (cs * ((((t * t) >> 8) * A->shine) >> 8)) >> 8); } }
        prow[x] = v;
    }
    return 1;
}
void lfx_glow_row(u32 *row, int y, int w, int cx_q4, int cy_q4, int rad_q4, u32 rgb, int peak) {
    if (!row || peak <= 0) return;
    fb_t one = { .pixels = row, .w = w, .h = 1, .pitch = w };
    lfx_stamp(&one, cx_q4, cy_q4 - (y << 4), rad_q4, rgb, peak, 1);        /* the same stamp the bake uses, clipped to this row */
}
LP_R2_STRIP
int lfx_splash_marks(int W, int H, int *wm_x, int *wm_y, int *wm_w, int *wm_h, int *dot_cx, int *dot_cy, int *dot_gap) {
    if (wm_x) *wm_x = lfx_wm.ox;
    if (wm_y) *wm_y = lfx_wm.oy;
    if (wm_w) *wm_w = lfx_wm.dw;
    if (wm_h) *wm_h = lfx_wm.dh;
    if (dot_cx) *dot_cx = W / 2;
    if (dot_cy) *dot_cy = (H * 835) / 1000;                                 /* the bake's three dots */
    if (dot_gap) *dot_gap = 19;
    return lfx_wm.valid;
}
static inline int lfx_bump(int u) { if (u <= 0 || u >= 256) return 0; return (u * (256 - u)) >> 6; }      /* 4u(1-u) */
static inline int lfx_win(int t, int start, int len) { if (len < 1) len = 1; int u = (t - start) * 256 / len; return u < 0 ? 0 : u > 256 ? 256 : u; }
static inline int lfx_ease_out(int p) { if (p < 0) p = 0; if (p > 256) p = 256; return 256 - (((256 - p) * (256 - p)) >> 8); }
static inline int lfx_smoother(int p) { if (p <= 0) return 0; if (p >= 256) return 256; long long t = p, v = t * t * t * (t * (t * 6 - 15 * 256) + 10 * 65536); return (int)(v >> 32); }
void lfx_arrival(int p, int p_wm, int wm_x, int wm_w, lfx_arrival_t *o) {
    if (p_wm > 170) p_wm = 170;                                              /* leave the logo at least a third of the fade */
    int g0 = p_wm - 20, tg = lfx_win(p, g0, 226 - g0);                       /* the logo lands while the reveal passes it */
    int e = lfx_smoother(tg);
    o->logo_rel = 256 + (((256 - e) * 34) >> 8);                             /* 1.13x -> its plate size */
    o->logo_alpha = lfx_ease_out(lfx_win(p, g0, (226 - g0) / 2));          /* fades in over the first half of the landing */
    o->bloom = (lfx_bump(tg) * 170) >> 8;                                    /* a halo that swells and settles */
    int ts = lfx_win(p, 200, 46);
    o->shine = (lfx_bump(ts) * 220) >> 8;                                    /* then a shine sweeps across the letters */
    o->shine_cx = wm_x - 90 + (((wm_w + 180) * lfx_smoother(ts)) >> 8);
    for (int i = 0; i < 3; i++) o->dot[i] = (lfx_bump(lfx_win(p, 176 + 24 * i, 32)) * 200) >> 8;   /* the loading dots pulse left to right */
    if (tg >= 256) { o->logo_rel = 256; o->logo_alpha = 256; o->bloom = 0; }
    if (p >= 256) { o->logo_rel = 256; o->logo_alpha = 256; o->bloom = 0; o->shine = 0; o->dot[0] = o->dot[1] = o->dot[2] = 0; }
}
void lfx_arrival_frame(u32 *dst, const u32 *page, const u32 *plate, int W, int H, const u16 *w1, int p,
                       u32 *scratch, int feather, int glow_h, int glow, const lfx_beam_t *beam) {
    int wx = 0, wy = 0, ww = 0, wh = 0, dcx = 0, dcy = 0, dgap = 0;
    int marks = scratch && lfx_splash_marks(W, H, &wx, &wy, &ww, &wh, &dcx, &dcy, &dgap);
    int p_wm = ((wy + wh / 2) * 256) / (H + feather);                       /* the reveal front reaches the wordmark */
    lfx_arrival_t A; lfx_arrival(p, p_wm, wx, ww, &A);
    int dots = A.dot[0] > 0 || A.dot[1] > 0 || A.dot[2] > 0, logo = !(A.logo_rel == 256 && A.logo_alpha >= 256 && A.bloom <= 0 && A.shine <= 0);
    int cyw = wy + wh / 2, half_h = (wh * 300 / 256) / 2 + 2;               /* the bloom's rows (1.17x of the box) */
    int wm_y0 = cyw - half_h, wm_y1 = cyw + half_h, dot_y0 = dcy - 14, dot_y1 = dcy + 14;
    int bm_y0 = 1 << 30, bm_y1 = -1;                                         /* C4R3: rows the beam's stamps touch */
    if (scratch && beam) for (int i = 0; i < beam->n; i++) {
        if (beam->cy[i] - LFX_TRACER_R < bm_y0) bm_y0 = beam->cy[i] - LFX_TRACER_R;
        if (beam->cy[i] + LFX_TRACER_R > bm_y1) bm_y1 = beam->cy[i] + LFX_TRACER_R;
    }
    for (int y = 0; y < H; y++) {
        int ra, rb; fx_reveal_row(y, H, p, feather, glow_h, glow, &ra, &rb);
        u32 *d = dst + (ptrdiff_t)y * W; const u32 *pa = page + (ptrdiff_t)y * W, *pb = plate + (ptrdiff_t)y * W;
        int in_wm = marks && logo && y >= wm_y0 && y < wm_y1, in_dots = marks && dots && y >= dot_y0 && y <= dot_y1, in_bm = y >= bm_y0 && y <= bm_y1;
        if (rb <= 0) { in_wm = 0; in_dots = 0; }                                /* (plate not visible yet: nothing of it to animate) */
        if (!in_wm && !in_dots && !in_bm) { fx_mix_row(d, pa, pb, W, w1, ra, rb); continue; }
        if (in_bm) {                                                           /* C4R3: the beam goes ON TOP of the mixed row (2nd scratch row) */
            u32 *out = scratch + W; const u32 *src = pb;
            if (in_wm || in_dots) {
                for (int x = 0; x < W; x++) scratch[x] = pb[x];
                if (in_wm) lfx_logo_row(scratch, y, W, &A);
                if (in_dots) for (int i = 0; i < 3; i++) lfx_glow_row(scratch, y, W, (dcx + (i - 1) * dgap) << 4, dcy << 4, 13 * 16, 0x8FE4FFu, A.dot[i]);
                src = scratch;
            }
            fx_mix_row(out, pa, src, W, w1, ra, rb);
            for (int i = beam->n - 1; i >= 0; i--) lfx_tracer_stamp(out, W, 1, W, beam->cx[i], beam->cy[i] - y, beam->argb[i]);   /* trail first, head last */
            for (int x = 0; x < W; x++) d[x] = out[x];
            continue;
        }
        for (int x = 0; x < W; x++) scratch[x] = pb[x];

        if (in_wm) lfx_logo_row(scratch, y, W, &A);
        if (in_dots) for (int i = 0; i < 3; i++) lfx_glow_row(scratch, y, W, (dcx + (i - 1) * dgap) << 4, dcy << 4, 13 * 16, 0x8FE4FFu, A.dot[i]);
        fx_mix_row(d, pa, scratch, W, w1, ra, rb);
    }
}

/* ===================================================================== C4R3: the loading beam */
#define LFX_BEAM_STEPS 32                                                      /* samples per spline segment (2 KB of .bss: the RW span stays at its hardware-proven size) */
#define LFX_BEAM_N ((LFXT_CURVE_N - 1) * LFX_BEAM_STEPS + 1)
static short lfx_bx[LFX_BEAM_N], lfx_by[LFX_BEAM_N];
static int   lfx_bl[LFX_BEAM_N];                                               /* cumulative arc length, 1/16 px */
static int   lfx_beam_ready;
static void lfx_beam_init(void) {
    if (lfx_beam_ready) return;
    for (int i = 0; i < LFX_BEAM_N; i++) {
        int seg = i / LFX_BEAM_STEPS, tq = ((i % LFX_BEAM_STEPS) * 1024) / LFX_BEAM_STEPS;
        if (seg >= LFXT_CURVE_N - 1) { seg = LFXT_CURVE_N - 2; tq = 1024; }
        int i0 = seg > 0 ? seg - 1 : 0, i1 = seg, i2 = seg + 1, i3 = seg + 2 < LFXT_CURVE_N ? seg + 2 : LFXT_CURVE_N - 1;
        lfx_bx[i] = (short)lfxt__catmull_q10(lfxt_cx[i0], lfxt_cx[i1], lfxt_cx[i2], lfxt_cx[i3], tq);   /* the tracer's own math */
        lfx_by[i] = (short)lfxt__catmull_q10(lfxt_cy[i0], lfxt_cy[i1], lfxt_cy[i2], lfxt_cy[i3], tq);
        if (!i) { lfx_bl[0] = 0; continue; }
        int dx = (lfx_bx[i] - lfx_bx[i - 1]) * 16, dy = (lfx_by[i] - lfx_by[i - 1]) * 16;
        lfx_bl[i] = lfx_bl[i - 1] + lfx_isqrt(dx * dx + dy * dy);
    }
    lfx_beam_ready = 1;
}
void lfx_beam_point(int s, int *cx, int *cy) {
    lfx_beam_init();
    if (s < 0) s = 0;
    if (s > 65536) s = 65536;
    int L = lfx_bl[LFX_BEAM_N - 1], d = (int)(((long long)L * s) >> 16), lo = 0, hi = LFX_BEAM_N - 1;
    while (hi - lo > 1) { int mid = (lo + hi) / 2; if (lfx_bl[mid] <= d) lo = mid; else hi = mid; }
    int span = lfx_bl[hi] - lfx_bl[lo], f = span > 0 ? ((d - lfx_bl[lo]) * 256) / span : 0;
    *cx = lfx_bx[lo] + (((lfx_bx[hi] - lfx_bx[lo]) * f + 128) >> 8);
    *cy = lfx_by[lo] + (((lfx_by[hi] - lfx_by[lo]) * f + 128) >> 8);
}
LP_R2_STRIP
int lfx_beam_anchor(void) {
    lfx_beam_init();
    return (int)(((long long)lfx_bl[4 * LFX_BEAM_STEPS] << 16) / lfx_bl[LFX_BEAM_N - 1]);   /* control point 4 */
}
static inline u32 lfx_scale_argb(u32 c, int a) {
    if (a <= 0) return 0xFF000000u;
    if (a > 256) a = 256;
    return 0xFF000000u | (((((c >> 16) & 0xFF) * (u32)a) >> 8) << 16) | (((((c >> 8) & 0xFF) * (u32)a) >> 8) << 8) | (((c & 0xFF) * (u32)a) >> 8);
}
/* where the consumer's tracer stands at elapsed 0 -- computed with ITS function (luaport_tracer.h), because
   that is where it will resume. (Its time->segment mapping rounds by half a step, so this is halfway along the
   first segment, not the curve's first point.) Colour: trc_color_start. */
static int lfx_rest_x, lfx_rest_y, lfx_rest_s = -1;
void lfx_beam_rest(int *cx, int *cy) {
    if (lfx_rest_s < 0) {
        struct lpl_block blk; u8 *z = (u8 *)&blk; for (u32 i = 0; i < sizeof blk; i++) z[i] = 0;
        blk.trc_magic = LPL_TRACER_MAGIC; blk.trc_cycle_us = LPL_TRACER_CYCLE_US; blk.trc_start_us = 1000000ull;
        unsigned int c; lfx_tracer_dot(&blk, 1000000ull, &lfx_rest_x, &lfx_rest_y, &c);
        lfx_beam_init();
        long long best = -1; int bi = 0;                                       /* its arc position on the sampled curve */
        for (int i = 0; i < LFX_BEAM_N; i++) { long long dx = lfx_bx[i] - lfx_rest_x, dy = lfx_by[i] - lfx_rest_y, d = dx * dx + dy * dy; if (best < 0 || d < best) { best = d; bi = i; } }
        lfx_rest_s = (int)(((long long)lfx_bl[bi] << 16) / lfx_bl[LFX_BEAM_N - 1]);
    }
    if (cx) *cx = lfx_rest_x;
    if (cy) *cy = lfx_rest_y;
}
#define LFX_BEAM_SWEEP_PX 450                                                 /* how far back along the curve the frontend's sweep begins */
static int lfx_beam_from(void) {                                               /* arc fraction (Q16) the sweep starts at */
    lfx_beam_rest(0, 0);
    int s = lfx_rest_s + (int)(((long long)LFX_BEAM_SWEEP_PX * 16 << 16) / lfx_bl[LFX_BEAM_N - 1]);
    return s > 65536 ? 65536 : s;
}
static int lfx_beam_s(int f_ms, int fade_ms) {                                /* arc fraction (Q16) at fade time f */
    int t = f_ms <= 0 ? 0 : f_ms >= fade_ms ? 256 : (f_ms * 256) / fade_ms;
    int sa = lfx_beam_from(), sr = lfx_rest_s;
    return sr + (int)(((long long)(sa - sr) * (256 - lfx_smoother(t))) >> 8);  /* zero speed at both ends */
}
void lfx_beam_at(int f_ms, int fade_ms, u32 c0, u32 c1, lfx_beam_t *b) {
    if (fade_ms < 120) fade_ms = 120;
    int s = lfx_beam_s(f_ms, fade_ms);
    lfx_beam_point(s, &b->cx[0], &b->cy[0]);
    int sr = lfx_rest_s, sa = lfx_beam_from(), cu = sa > sr ? (int)(((long long)(s - sr) << 16) / (sa - sr)) : 0;   /* 0 at rest .. 1 where the sweep began */
    int fin = f_ms >= 100 ? 256 : f_ms <= 0 ? 0 : (f_ms * 256) / 100;          /* fades in over the first 100 ms (no pop) */
    b->argb[0] = lfx_scale_argb(lfxt__lerp_argb(c0, c1, cu >> 1), fin);       /* toward violet on the way, exactly the start colour at rest */
    b->n = 1;
    if (f_ms >= fade_ms) { lfx_beam_rest(&b->cx[0], &b->cy[0]); b->argb[0] = c0 | 0xFF000000u; return; }   /* at rest: the consumer's own point and colour */
    /* the trail: earlier positions, fainter with age, scaled by how far the head moved over the trail's span
       (so a resting beam has none -- the hand-off frame carries exactly the standard stamp) */
    int span = lfx_beam_s(f_ms - 96, fade_ms) - s; if (span < 0) span = -span;
    int px = (int)(((long long)span * lfx_bl[LFX_BEAM_N - 1]) >> 20);          /* pixels moved in 96 ms */
    int vel = px >= 72 ? 256 : (px * 256) / 72;
    if (vel <= 8 || f_ms >= fade_ms) return;
    for (int k = 1; k < LFX_BEAM_MAX; k++) {
        int sk = lfx_beam_s(f_ms - k * 12, fade_ms), a = 256 - (k * 256) / LFX_BEAM_MAX;
        a = (((((a * a) >> 8) * vel * 150) >> 16) * fin) >> 8;                    /* up to ~59 % of the head, fading quadratically */
        if (a < 6) break;
        lfx_beam_point(sk, &b->cx[b->n], &b->cy[b->n]);
        int ck = sa > sr ? (int)(((long long)(sk - sr) << 16) / (sa - sr)) : 0;
        b->argb[b->n] = lfx_scale_argb(lfxt__lerp_argb(c0, c1, ck >> 1), a);
        b->n++;
    }
}
