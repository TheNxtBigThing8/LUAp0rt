/* REV3.10-anim: animated background layer. See anim.h. SPDX: original work. */
#include "anim.h"

/* ------------------------------------------------------------ sine LUT -- */
#define SIN_N 1024
static s16 g_sin[SIN_N];                    /* Q14, one full turn            */
static inline s32 sin_q14(u32 phase)        /* phase: Q32 turns              */
{ return g_sin[phase >> 22]; }

/* Bhaskara I rational approximation, integer only (max err ~0.16 %). */
static void build_sin(void) {
    const s32 M = SIN_N / 2;
    for (s32 i = 0; i < M; i++) {
        s64 u = (s64)i * (M - i);
        s64 num = 16 * u * 16384, den = 5 * (s64)M * M - 4 * u;
        s32 v = (s32)(num / den);
        g_sin[i] = (s16)v; g_sin[i + M] = (s16)(-v);
    }
}

/* ---------------------------------------------------- SWAR additive add -- */
/* dst 0xFFRRGGBB + src 0x00RRGGBB, each channel saturating at 0xFF. */
static inline u32 add_sat(u32 a, u32 b) {
    u32 s  = (a & 0x7F7F7F7Fu) + (b & 0x7F7F7F7Fu);
    u32 t  = (a ^ b) & 0x80808080u;
    u32 r  = s ^ t;
    u32 ov = ((a & b) | ((a | b) & ~r)) & 0x80808080u;
    return r | ((ov >> 7) * 0xFFu);
}
/* same, two pixels at once (8-byte aligned pair) */
static inline u64 add_sat64(u64 a, u64 b) {
    u64 s  = (a & 0x7F7F7F7F7F7F7F7Full) + (b & 0x7F7F7F7F7F7F7F7Full);
    u64 t  = (a ^ b) & 0x8080808080808080ull;
    u64 r  = s ^ t;
    u64 ov = ((a & b) | ((a | b) & ~r)) & 0x8080808080808080ull;
    return r | ((ov >> 7) * 0xFFull);
}
static inline u64 dup2(u32 v) { return (u64)v | ((u64)v << 32); }
static inline u32 lcg(u32 *s) { *s = *s * 1664525u + 1013904223u; return *s >> 8; }
static inline u32 turns_per_ms(u32 period_ms) { return 0xFFFFFFFFu / period_ms; }
static inline u32 scale_rgb(u32 rgb, u32 q8) {        /* q8: 0..256 */
    u32 r = (((rgb >> 16) & 0xFF) * q8) >> 8, g = (((rgb >> 8) & 0xFF) * q8) >> 8, b = ((rgb & 0xFF) * q8) >> 8;
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return (r << 16) | (g << 8) | b;
}
static inline u32 lerp_rgb(u32 a, u32 b, u32 t_q8) {
    s32 ar = (s32)((a >> 16) & 0xFF), ag = (s32)((a >> 8) & 0xFF), ab = (s32)(a & 0xFF);
    s32 br = (s32)((b >> 16) & 0xFF), bg = (s32)((b >> 8) & 0xFF), bb = (s32)(b & 0xFF);
    s32 t = (s32)t_q8;
    return ((u32)(ar + (((br - ar) * t) >> 8)) << 16) |
           ((u32)(ag + (((bg - ag) * t) >> 8)) << 8) |
            (u32)(ab + (((bb - ab) * t) >> 8));
}

/* -------------------------------------------------------------- ribbons -- */
#define N_RIB      4
#define RIB_MAX_H  56
#define RIB_LEVELS 8
typedef struct {
    s32 base_y, slope_q10, a1, a2, bob;       /* px, slope = px per 1024 px */
    u32 k1, k2, kb;                           /* phase step per pixel (Q32) */
    u32 v1, v2, vb, vbob;                     /* phase step per ms (Q32)    */
    s32 H, h;                                 /* glow / core half-width     */
    s32 Heff;                                 /* rows actually drawn: outer  */
                                              /* glow < 3 LSB is skipped     */
    u32 rgb, core; s32 peak_q8;
    u32 tbl[RIB_LEVELS][2 * RIB_MAX_H + 1];   /* premultiplied additive     */
} ribbon_t;
static ribbon_t g_rib[N_RIB];

/* --------------------------------------------------------------- nebula -- */
#define N_NEB      2
#define NEB_MAX_R  256
#define NEB_TBL    ((NEB_MAX_R * NEB_MAX_R) / 256 + 2)
#define NEB_LEVELS 8
typedef struct {
    s32 cx, cy, r, drift; u32 rgb; s32 peak_q8;
    u32 v_breath, v_drift;
    u32 tbl[NEB_LEVELS][NEB_TBL];             /* index = d^2 >> 8           */
} nebula_t;
static nebula_t g_neb[N_NEB];

/* ---------------------------------------------------- stars / particles -- */
#define N_STARS 56
#define N_PART  28
typedef struct { s32 x, y; u32 phase0, v; u32 rgb; s32 peak_q8; } star_t;
typedef struct { s32 x0, y0, wobble, speed_px_s, size; u32 vw, phase0, rgb; s32 peak_q8; } particle_t;
static star_t     g_star[N_STARS];
static particle_t g_part[N_PART];

/* ---------------------------------------------------------- tint state -- */
static struct {
    u32 t_ms, last_ms, init;
    u32 accent_cur, accent_tgt;               /* 0x00RRGGBB                 */
    s32 inten_cur, inten_tgt;                 /* Q8                         */
    u32 built_accent; s32 built_inten;        /* what the tables hold       */
} S;

#define TINT_MIX_Q8 64                        /* ribbons take 25 % accent   */

static void build_ribbon_tables(void) {
    for (int n = 0; n < N_RIB; n++) {
        ribbon_t *R = &g_rib[n];
        u32 rgb = lerp_rgb(R->rgb, S.accent_cur, TINT_MIX_Q8);
        for (int L = 0; L < RIB_LEVELS; L++) {
            /* brightness level 0..7 -> 50 %..100 %, times global intensity */
            s32 f = ((128 + (128 * L) / (RIB_LEVELS - 1)) * S.inten_cur) >> 8;   /* Q8 */
            for (s32 d = -R->H; d <= R->H; d++) {
                s32 ad = d < 0 ? -d : d;
                s32 g = 256;                                                   /* glow weight Q8 */
                if (ad > R->h) { s32 t = 256 - ((ad - R->h) * 256) / (R->H - R->h + 1); g = (t * t) >> 8; }
                s32 c = ad <= R->h ? 256 - (ad * 256) / (R->h + 1) : 0;        /* core weight Q8 */
                u32 col = 0;
                for (int ch = 0; ch < 3; ch++) {
                    s32 cc = (s32)((R->core >> (16 - 8 * ch)) & 0xFF), rc = (s32)((rgb >> (16 - 8 * ch)) & 0xFF);
                    s32 v = ((cc * c + rc * g) >> 8);           /* 0..~510 */
                    v = (v * R->peak_q8) >> 8; v = (v * f) >> 8;
                    if (v > 255) v = 255;
                    if (v < 0) v = 0;
                    col |= (u32)v << (16 - 8 * ch);
                }
                R->tbl[L][d + R->H] = col;
            }
        }
        /* effective half-width: outermost row where the brightest level still
         * adds >= 3 LSB on some channel (below that the glow is invisible) */
        s32 he = 1;
        for (s32 d = R->H; d >= 1; d--) {
            u32 c = R->tbl[RIB_LEVELS - 1][d + R->H];
            if (((c >> 16) & 0xFF) >= 3 || ((c >> 8) & 0xFF) >= 3 || (c & 0xFF) >= 3) { he = d; break; }
        }
        R->Heff = he;
    }
}
static void build_nebula_tables(void) {
    for (int n = 0; n < N_NEB; n++) {
        nebula_t *N = &g_neb[n];
        u32 rgb = lerp_rgb(N->rgb, S.accent_cur, 40);
        s32 r2 = N->r * N->r;
        for (int L = 0; L < NEB_LEVELS; L++) {
            s32 f = ((160 + (96 * L) / (NEB_LEVELS - 1)) * S.inten_cur) >> 8;   /* breath 62..100 % */
            for (s32 i = 0; i < NEB_TBL; i++) {
                s32 d2 = i << 8; u32 col = 0;
                if (d2 < r2) {
                    s32 t = 256 - (s32)(((s64)d2 * 256) / r2); s32 k = (t * t) >> 8;   /* (1-d2/r2)^2 */
                    k = (k * N->peak_q8) >> 8; k = (k * f) >> 8;
                    col = scale_rgb(rgb, (u32)k);
                }
                N->tbl[L][i] = col;
            }
        }
    }
}

static void rib_set(int i, s32 base, s32 slope, s32 a1, u32 l1, u32 p1_ms, s32 a2, u32 l2, u32 p2_ms,
                    u32 lb, u32 pb_ms, s32 bob, u32 pbob_ms, s32 H, s32 h, u32 rgb, u32 core, s32 peak) {
    ribbon_t *R = &g_rib[i];
    R->base_y = base; R->slope_q10 = slope; R->a1 = a1; R->a2 = a2; R->bob = bob;
    R->k1 = 0xFFFFFFFFu / l1; R->k2 = 0xFFFFFFFFu / l2; R->kb = 0xFFFFFFFFu / lb;
    R->v1 = turns_per_ms(p1_ms); R->v2 = (u32)(0u - turns_per_ms(p2_ms));   /* 2nd harmonic drifts the other way */
    R->vb = turns_per_ms(pb_ms); R->vbob = turns_per_ms(pbob_ms);
    R->H = H > RIB_MAX_H ? RIB_MAX_H : H; R->h = h; R->rgb = rgb; R->core = core; R->peak_q8 = peak;
}
static void neb_set(int i, s32 cx, s32 cy, s32 r, u32 rgb, s32 peak, u32 pbreath_ms, s32 drift, u32 pdrift_ms) {
    nebula_t *N = &g_neb[i];
    N->cx = cx; N->cy = cy; N->r = r > NEB_MAX_R ? NEB_MAX_R : r; N->rgb = rgb; N->peak_q8 = peak;
    N->v_breath = turns_per_ms(pbreath_ms); N->drift = drift; N->v_drift = turns_per_ms(pdrift_ms);
}

void anim_init(u32 seed) {
    build_sin();
    /* Four ribbons sweeping lower-left -> upper-right behind the tile row.
     *       base  slope  a1   l1   p1(ms)  a2  l2   p2(ms) lb   pb(ms) bob pbob  H   h  hue       core      peak */
    rib_set(0, 600, -290, 120, 1500, 23000, 38, 620, 14000, 900, 9000, 28, 13000, 56, 9, 0x38B0FFu, 0xC8F4FFu, 0x5C);
    rib_set(1, 700, -240, 150, 1900, 31000, 44, 760, 19000, 1100, 7000, 34, 17000, 44, 6, 0x8A5CFFu, 0xE0D0FFu, 0x52);
    rib_set(2, 520, -330, 90,  1250, 17000, 30, 520, 11000, 700,  5600, 22, 11000, 40, 5, 0x3C6CFFu, 0xA8C0FFu, 0x4A);
    rib_set(3, 790, -200, 170, 2300, 41000, 50, 880, 26000, 1300, 8200, 40, 21000, 30, 4, 0xA050E0u, 0xE8C8FFu, 0x40);
    /*      cx    cy   r    hue       peak  breath(ms) drift pdrift(ms) */
    neb_set(0, 1560, 250, 220, 0x6A3CFFu, 0x20, 7300, 36, 23000);
    neb_set(1,  300, 820, 190, 0x3A60FFu, 0x1C, 11000, 30, 31000);

    u32 s = seed ? seed : 0xA51C3u;
    for (int i = 0; i < N_STARS; i++) {
        star_t *st = &g_star[i];
        st->x = (s32)(lcg(&s) % 1920u); st->y = 16 + (s32)(lcg(&s) % 640u);
        st->phase0 = lcg(&s) << 8; st->v = turns_per_ms(1700 + lcg(&s) % 2800u);
        st->rgb = (i & 3) == 0 ? 0xB8D8FFu : (i & 3) == 1 ? 0xE8E0FFu : 0xF0F4FFu;
        st->peak_q8 = 0x48 + (s32)(lcg(&s) % 0x40u);
    }
    for (int i = 0; i < N_PART; i++) {
        particle_t *p = &g_part[i];
        p->x0 = 40 + (s32)(lcg(&s) % 1840u); p->y0 = (s32)(lcg(&s) % 1120u);
        p->wobble = 8 + (s32)(lcg(&s) % 10u); p->speed_px_s = 9 + (s32)(lcg(&s) % 12u);
        p->size = (i % 5 == 0) ? 2 : 1;
        p->vw = turns_per_ms(4000 + lcg(&s) % 5000u); p->phase0 = lcg(&s) << 8;
        p->rgb = (i & 1) ? 0x9AD8FFu : 0xC8B0FFu; p->peak_q8 = 0x40 + (s32)(lcg(&s) % 0x28u);
    }
    S.t_ms = 0; S.last_ms = 0; S.init = 1;
    S.accent_cur = S.accent_tgt = 0x4A8CFFu; S.inten_cur = S.inten_tgt = 256;
    S.built_accent = ~0u; S.built_inten = -1;
    build_ribbon_tables(); build_nebula_tables();
    S.built_accent = S.accent_cur; S.built_inten = S.inten_cur;
}

void anim_set_target(u32 accent_rgb, int intensity_q8) {
    S.accent_tgt = accent_rgb & 0x00FFFFFFu;
    S.inten_tgt = intensity_q8 < 0 ? 0 : intensity_q8 > 256 ? 256 : intensity_q8;
}

void anim_update(u32 t_ms) {
    u32 dt = t_ms - S.last_ms; if (dt > 100) dt = 100;
    S.last_ms = t_ms; S.t_ms = t_ms;
    if (S.accent_cur != S.accent_tgt || S.inten_cur != S.inten_tgt) {
        /* time-based ease: full move in ~320 ms, exponential-ish */
        s32 a = (s32)(dt * 256u / 320u);
        if (a > 256) a = 256;
        if (a < 8) a = 8;
        S.accent_cur = lerp_rgb(S.accent_cur, S.accent_tgt, (u32)a);
        S.inten_cur += ((S.inten_tgt - S.inten_cur) * a) >> 8;
        if (S.inten_tgt - S.inten_cur < 3 && S.inten_cur - S.inten_tgt < 3) S.inten_cur = S.inten_tgt;
        if (a >= 256) S.accent_cur = S.accent_tgt;
        /* lerp_rgb can stall 1 LSB short of the target; snap when close */
        {
            s32 dr = (s32)((S.accent_cur >> 16) & 0xFF) - (s32)((S.accent_tgt >> 16) & 0xFF);
            s32 dg = (s32)((S.accent_cur >> 8) & 0xFF) - (s32)((S.accent_tgt >> 8) & 0xFF);
            s32 db = (s32)(S.accent_cur & 0xFF) - (s32)(S.accent_tgt & 0xFF);
            if (dr < 0) dr = -dr;
            if (dg < 0) dg = -dg;
            if (db < 0) db = -db;
            if (dr <= 2 && dg <= 2 && db <= 2) S.accent_cur = S.accent_tgt;
        }
    }
    if (S.accent_cur != S.built_accent || S.inten_cur != S.built_inten) {
        build_ribbon_tables(); build_nebula_tables();
        S.built_accent = S.accent_cur; S.built_inten = S.inten_cur;
    }
}

/* ribbon centre line for column x at the current clock */
static inline s32 rib_cy(const ribbon_t *R, s32 x) {
    u32 t = S.t_ms;
    s32 y = R->base_y + ((R->slope_q10 * (x - 960)) >> 10);
    y += (R->bob * sin_q14(t * R->vbob)) >> 14;
    y += (R->a1 * sin_q14(t * R->v1 + R->k1 * (u32)x) + R->a2 * sin_q14(t * R->v2 + R->k2 * (u32)x)) >> 14;
    return y;
}
static inline s32 rib_level(const ribbon_t *R, s32 x) {
    s32 sv = sin_q14(S.t_ms * R->vb + R->kb * (u32)x);           /* -16384..16384 */
    s32 L = ((sv + 16384) * RIB_LEVELS) >> 15;                     /* 0..8 */
    return L > RIB_LEVELS - 1 ? RIB_LEVELS - 1 : L;
}

/* 16-px column strips = 8 pixel PAIRS. The centre line and brightness are
 * evaluated once per pair (the glow has no 1-px horizontal detail; the
 * ~0.3 px/px slope makes the half-pixel step invisible) and each pair is
 * added with one 64-bit SWAR op. Requires an even pitch and an even w (1920;
 * a trailing odd column would be left untouched). fb->pixels comes from
 * mmap / the shadow buffer, so pairs are 8-byte aligned. */
static void draw_ribbon(fb_t *fb, const ribbon_t *R) {
    const s32 H = R->H, He = R->Heff, span = 2 * He, base = H - He;
    const s32 wpairs = fb->w / 2;
    for (s32 sp = 0; sp < wpairs; sp += 8) {
        s32 n = wpairs - sp; if (n > 8) n = 8;
        s32 cyv[8]; const u32 *tb[8]; s32 ymin = 0x7FFFFFFF, ymax = -0x7FFFFFFF;
        for (s32 k = 0; k < n; k++) {
            s32 x = (sp + k) * 2 + 1, cy = rib_cy(R, x);
            cyv[k] = cy; tb[k] = R->tbl[rib_level(R, x)] + base;
            if (cy < ymin) ymin = cy;
            if (cy > ymax) ymax = cy;
        }
        s32 y0 = ymin - He, y1 = ymax + He;
        if (y0 < 0) y0 = 0;
        if (y1 > fb->h - 1) y1 = fb->h - 1;
        for (s32 y = y0; y <= y1; y++) {
            u64 *row = (u64 *)(fb->pixels + (ptrdiff_t)y * fb->pitch) + sp;
            for (s32 k = 0; k < n; k++) {
                u32 d = (u32)(y - cyv[k] + He);
                if (d <= (u32)span) row[k] = add_sat64(row[k], dup2(tb[k][d]));
            }
        }
    }
}

static s32 isqrt32(s32 v) {            /* floor(sqrt(v)), 0 <= v < 2^30 */
    s32 r = 0, b = 1 << 28;            /* must start at a power of FOUR */
    while (b > v) b >>= 2;
    while (b) { s32 t = r + b; r >>= 1; if (v >= t) { v -= t; r += b; } b >>= 2; }
    return r;
}
static void draw_nebula(fb_t *fb, const nebula_t *N) {
    u32 t = S.t_ms;
    s32 sb = sin_q14(t * N->v_breath);                               /* breathing */
    s32 L = ((sb + 16384) * NEB_LEVELS) >> 15; if (L > NEB_LEVELS - 1) L = NEB_LEVELS - 1;
    const u32 *tb = N->tbl[L];
    s32 cx = N->cx + ((N->drift * sin_q14(t * N->v_drift)) >> 14);
    s32 cy = N->cy + ((N->drift * sin_q14(t * N->v_drift + 0x40000000u)) >> 15);
    s32 r = N->r, r2 = r * r;
    s32 y0 = cy - r, y1 = cy + r;
    if (y0 < 0) y0 = 0;
    if (y1 > fb->h - 1) y1 = fb->h - 1;
    /* 4-px runs (two aligned pairs) share one table value: the blob's
     * gradient changes by < 1 LSB per 4 px, so this is invisible. Runs are
     * clipped to the row and to the chord rounded out to the 4-px grid; the
     * table is zero beyond r (index guarded), so the rounding adds nothing. */
    for (s32 y = y0; y <= y1; y++) {
        s32 dy = y - cy, dy2 = dy * dy, rem = r2 - dy2 - 1;
        if (rem < 0) continue;
        s32 hw = isqrt32(rem);
        s32 x0 = (cx - hw) & ~3, x1 = ((cx + hw) | 3) + 1;     /* [x0, x1) */
        if (x0 < 0) x0 = 0;
        if (x1 > (fb->w & ~3)) x1 = fb->w & ~3;
        if (x0 >= x1) continue;
        u32 *row = fb->pixels + (ptrdiff_t)y * fb->pitch;
        for (s32 x = x0; x < x1; x += 4) {
            s32 dx = x + 2 - cx; u32 idx = (u32)(dx * dx + dy2) >> 8;
            if (idx >= NEB_TBL) continue;
            u32 v = tb[idx]; if (!v) continue;
            u64 vv = dup2(v), *p = (u64 *)(row + x);
            p[0] = add_sat64(p[0], vv); p[1] = add_sat64(p[1], vv);
        }
    }
}

/* soft additive sprite: radius 1 -> 3x3, radius 2 -> 5x5 (clipped) */
static void add_sprite(fb_t *fb, s32 cx, s32 cy, s32 rad, u32 rgb, s32 gain_q8) {
    s32 rr = (rad + 1) * (rad + 1);
    for (s32 dy = -rad; dy <= rad; dy++) {
        s32 y = cy + dy; if (y < 0 || y >= fb->h) continue;
        u32 *row = fb->pixels + (ptrdiff_t)y * fb->pitch;
        for (s32 dx = -rad; dx <= rad; dx++) {
            s32 x = cx + dx; if (x < 0 || x >= fb->w) continue;
            s32 w = 256 - ((dx * dx + dy * dy) * 256) / rr; if (w <= 0) continue;
            row[x] = add_sat(row[x], scale_rgb(rgb, (u32)((w * gain_q8) >> 8)));
        }
    }
}
static void draw_stars(fb_t *fb) {
    u32 t = S.t_ms;
    for (int i = 0; i < N_STARS; i++) {
        const star_t *st = &g_star[i];
        s32 sv = sin_q14(st->phase0 + t * st->v);                    /* twinkle */
        s32 g = (st->peak_q8 * (90 + (((sv + 16384) * 166) >> 15))) >> 8;   /* 35..100 % of peak */
        g = (g * S.inten_cur) >> 8;
        add_sprite(fb, st->x, st->y, 1, st->rgb, g);
    }
}
static void draw_particles(fb_t *fb) {
    u32 t = S.t_ms; const s32 range = fb->h + 40;
    for (int i = 0; i < N_PART; i++) {
        const particle_t *p = &g_part[i];
        s32 off = (s32)(((u64)t * (u64)p->speed_px_s / 1000ull) % (u64)range);
        s32 y = p->y0 - off; if (y < -20) y += range;                /* rises, wraps: continuous loop */
        s32 x = p->x0 + ((p->wobble * sin_q14(p->phase0 + t * p->vw)) >> 14);
        /* fade near top/bottom so the wrap is invisible */
        s32 edge = y < 120 ? (y + 20) * 256 / 140 : y > fb->h - 120 ? (fb->h + 20 - y) * 256 / 140 : 256;
        if (edge <= 0) continue;
        if (edge > 256) edge = 256;
        s32 g = (p->peak_q8 * edge) >> 8; g = (g * S.inten_cur) >> 8;
        add_sprite(fb, x, y, p->size, p->rgb, g);
    }
}

void anim_draw(fb_t *fb, int tier) {
    if (!fb || !fb->pixels || !S.init) return;
    int nrib = tier >= ANIM_TIER_RIBBONS ? N_RIB : 2;
    for (int i = 0; i < nrib; i++) draw_ribbon(fb, &g_rib[i]);
    if (tier >= ANIM_TIER_FULL) for (int i = 0; i < N_NEB; i++) draw_nebula(fb, &g_neb[i]);
    draw_stars(fb);
    if (tier >= ANIM_TIER_RIBBONS) draw_particles(fb);
}

u32 anim_pixels_est(int tier) {
    u32 px = 0; int nrib = tier >= ANIM_TIER_RIBBONS ? N_RIB : 2;
    for (int i = 0; i < nrib; i++) px += (u32)(2 * g_rib[i].Heff + 1 + 4) * 1920u;   /* +4 rows: in-strip slope */
    if (tier >= ANIM_TIER_FULL) for (int i = 0; i < N_NEB; i++) px += (u32)(g_neb[i].r * g_neb[i].r * 355 / 113);
    px += N_STARS * 9u; if (tier >= ANIM_TIER_RIBBONS) px += N_PART * 25u;
    return px;
}
int anim_ribbons(void)   { return N_RIB; }
int anim_nebulae(void)   { return N_NEB; }
int anim_stars(void)     { return N_STARS; }
int anim_particles(void) { return N_PART; }
