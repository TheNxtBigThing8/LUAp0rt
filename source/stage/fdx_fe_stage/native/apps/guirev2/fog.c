/* REV3.11 reactive floor fog. See fog.h. SPDX: original work.
 *
 * Density is a 2-D low-resolution field: a 64 x 16 cell grid (32 x 16 px
 * cells) plus two sine octaves, sampled per 4-px run and per 4-row slice
 * with bilinear interpolation, advected horizontally with a per-slice
 * parallax (lower wisps move a little faster than higher ones). The slice
 * levels are expanded into 16 premultiplied colour tables shaped by the
 * vertical profile (bright on the floor line, fading up and down). */
#include "fog.h"

#define FOG_MAX_H   256
#define FOG_LEVELS  16
#define FOG_RUNS    (1920 / 4)
#define FOG_SLICES  (FOG_MAX_H / 8)
#define CX          64
#define CY          16
#define CELL_W      32
#define CELL_H      16
#define PERIOD_PX   (CX * CELL_W)              /* 2048: field period */
#define DIP_W       190                        /* parting half-width (px) */

static s16 g_sin[1024];
static inline s32 sin_q14(u32 phase) { return g_sin[phase >> 22]; }
static void build_sin(void) {
    const s32 M = 512;
    for (s32 i = 0; i < M; i++) {
        s64 u = (s64)i * (M - i), num = 16 * u * 16384, den = 5 * (s64)M * M - 4 * u;
        s32 v = (s32)(num / den); g_sin[i] = (s16)v; g_sin[i + M] = (s16)(-v);
    }
}
static inline u64 add_sat64(u64 a, u64 b) {
    u64 s = (a & 0x7F7F7F7F7F7F7F7Full) + (b & 0x7F7F7F7F7F7F7F7Full);
    u64 t = (a ^ b) & 0x8080808080808080ull, r = s ^ t;
    u64 ov = ((a & b) | ((a | b) & ~r)) & 0x8080808080808080ull;
    return r | ((ov >> 7) * 0xFFull);
}
static inline u64 dup2(u32 v) { return (u64)v | ((u64)v << 32); }
static inline u32 lcg(u32 *s) { *s = *s * 1664525u + 1013904223u; return *s >> 8; }
static inline u32 turns_per_ms(u32 p) { return 0xFFFFFFFFu / p; }
static inline u32 scale_rgb(u32 rgb, u32 q8) {
    u32 r = (((rgb >> 16) & 0xFF) * q8) >> 8, g = (((rgb >> 8) & 0xFF) * q8) >> 8, b = ((rgb & 0xFF) * q8) >> 8;
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return (r << 16) | (g << 8) | b;
}
static inline u32 lerp_rgb(u32 a, u32 b, s32 t) {
    s32 ar = (a >> 16) & 0xFF, ag = (a >> 8) & 0xFF, ab = a & 0xFF, br = (b >> 16) & 0xFF, bg = (b >> 8) & 0xFF, bb = b & 0xFF;
    return ((u32)(ar + (((br - ar) * t) >> 8)) << 16) | ((u32)(ag + (((bg - ag) * t) >> 8)) << 8) | (u32)(ab + (((bb - ab) * t) >> 8));
}

static struct {
    int init;
    s32 floor_y, top, bot;                    /* scene (immediate)          */
    u32 col_cur, col_tgt; s32 inten_cur, inten_tgt;
    u32 built_col; s32 built_inten, built_top, built_bot, built_floor;
    s32 vel_q8;                               /* px/s, Q8                   */
    s32 offset_q8;                            /* field offset px, Q8        */
    s32 focus_x, dip_x_q8, part_q8, part_tgt_q8;
    u32 t_ms, last_ms, v_breath, v_swirl, v_s1, v_s2, v_rise;
    u8  cell[CY][CX];
    u32 tbl[FOG_LEVELS][FOG_MAX_H];
    u8  lvl[FOG_SLICES][FOG_RUNS];
} F;

#define FOG_PEAK_Q8   0x6C
#define FOG_BASE_RGB  0x3858B0u                /* cool mist                  */
#define DRIFT_PX_S    14

static void build_tables(void) {
    s32 h = F.bot - F.top; if (h > FOG_MAX_H) h = FOG_MAX_H;
    u32 rgb = lerp_rgb(FOG_BASE_RGB, F.col_cur, 118);          /* ~46 % accent */
    for (int L = 0; L < FOG_LEVELS; L++) {
        s32 f = ((40 + (216 * L) / (FOG_LEVELS - 1)) * F.inten_cur) >> 8;       /* 16..100 % */
        for (s32 i = 0; i < FOG_MAX_H; i++) {
            u32 col = 0;
            if (i < h) {
                s32 y = F.top + i, v;
                if (y < F.floor_y) { s32 t = ((y - F.top) * 256) / (F.floor_y - F.top + 1); v = (t * t) >> 8; }
                else               { s32 t = ((F.bot - y) * 256) / (F.bot - F.floor_y + 1); v = ((t * t) >> 8) * 230 >> 8; }
                s32 k = (v * FOG_PEAK_Q8) >> 8; k = (k * f) >> 8;
                col = scale_rgb(rgb, (u32)k);
            }
            F.tbl[L][i] = col;
        }
    }
    F.built_col = F.col_cur; F.built_inten = F.inten_cur; F.built_top = F.top; F.built_bot = F.bot; F.built_floor = F.floor_y;
}

void fog_init(u32 seed) {
    build_sin();
    u32 s = seed ? seed : 0xF06u;
    /* smooth-ish random cells: average of two draws keeps the field soft */
    for (int j = 0; j < CY; j++) for (int i = 0; i < CX; i++) F.cell[j][i] = (u8)(30 + ((lcg(&s) % 200u) + (lcg(&s) % 200u)) / 2);
    F.floor_y = 800; F.top = 700; F.bot = 956;
    F.col_cur = F.col_tgt = 0x4A8CFFu; F.inten_cur = F.inten_tgt = 256;
    F.vel_q8 = 0; F.offset_q8 = 0; F.focus_x = 640; F.dip_x_q8 = 640 << 8; F.part_q8 = 0; F.part_tgt_q8 = 0;
    F.t_ms = F.last_ms = 0;
    F.v_breath = turns_per_ms(9000); F.v_swirl = turns_per_ms(3200); F.v_s1 = turns_per_ms(26000); F.v_s2 = turns_per_ms(15000);
    F.v_rise = turns_per_ms(21000);
    F.built_col = ~0u; build_tables(); F.init = 1;
}

void fog_set_scene(int floor_y, int top, int bot, u32 accent_rgb, int intensity_q8) {
    if (bot - top > FOG_MAX_H) bot = top + FOG_MAX_H;
    if (top < 0) top = 0;
    if (floor_y <= top) floor_y = top + 1;
    if (floor_y >= bot) floor_y = bot - 1;
    F.floor_y = floor_y; F.top = top; F.bot = bot;
    F.col_tgt = accent_rgb & 0x00FFFFFFu;
    F.inten_tgt = intensity_q8 < 0 ? 0 : intensity_q8 > 256 ? 256 : intensity_q8;
}
void fog_impulse(int dir, int strength_q8) {
    if (strength_q8 < 64) strength_q8 = 64;
    if (strength_q8 > 640) strength_q8 = 640;
    /* nominal 150 px/s per step; faster navigation stacks (bounded at +-520 px/s) */
    F.vel_q8 += (dir < 0 ? -1 : 1) * ((150 * strength_q8) >> 8) * 256;
    if (F.vel_q8 >  520 * 256) F.vel_q8 =  520 * 256;
    if (F.vel_q8 < -520 * 256) F.vel_q8 = -520 * 256;
}
void fog_set_focus(int x, int settled) { F.focus_x = x; F.part_tgt_q8 = settled ? 256 : 90; }
int  fog_velocity_px_s(void) { return F.vel_q8 >> 8; }

/* bilinear sample of the cell grid at world (xs, ys) in px; returns 0..255 */
static inline s32 cell_sample(s32 xs, s32 ys) {
    s32 ci = (xs / CELL_W) & (CX - 1), fx = xs & (CELL_W - 1);
    s32 cj = (ys / CELL_H) & (CY - 1), fy = ys & (CELL_H - 1);
    s32 c00 = F.cell[cj][ci], c01 = F.cell[cj][(ci + 1) & (CX - 1)];
    s32 c10 = F.cell[(cj + 1) & (CY - 1)][ci], c11 = F.cell[(cj + 1) & (CY - 1)][(ci + 1) & (CX - 1)];
    s32 top = c00 + (((c01 - c00) * fx) / CELL_W), bot = c10 + (((c11 - c10) * fx) / CELL_W);
    return top + (((bot - top) * fy) / CELL_H);
}

void fog_update(u32 t_ms) {
    u32 dt = t_ms - F.last_ms; if (dt > 100) dt = 100;
    F.last_ms = t_ms; F.t_ms = t_ms;
    /* drag: v -= v * dt / 600 ms; drift adds a constant slow motion */
    F.vel_q8 -= (s32)(((s64)F.vel_q8 * (s32)dt) / 600);
    F.offset_q8 += (s32)(((s64)(F.vel_q8 + DRIFT_PX_S * 256) * (s32)dt) / 1000);
    s32 period_q8 = PERIOD_PX << 8;
    while (F.offset_q8 >= period_q8) F.offset_q8 -= period_q8;
    while (F.offset_q8 < 0) F.offset_q8 += period_q8;
    /* dip follows the focused base (tau 120 ms); parting strength (tau 250 ms) */
    { s32 a = (s32)(dt * 256u / 120u); if (a > 256) a = 256; F.dip_x_q8 += (((F.focus_x << 8) - F.dip_x_q8) * a) >> 8; }
    { s32 a = (s32)(dt * 256u / 250u); if (a > 256) a = 256; F.part_q8 += ((F.part_tgt_q8 - F.part_q8) * a) >> 8; }
    /* colour / intensity ease (tau 320 ms) */
    if (F.col_cur != F.col_tgt || F.inten_cur != F.inten_tgt) {
        s32 a = (s32)(dt * 256u / 320u); if (a > 256) a = 256; if (a < 8) a = 8;
        F.col_cur = lerp_rgb(F.col_cur, F.col_tgt, a);
        F.inten_cur += ((F.inten_tgt - F.inten_cur) * a) >> 8;
        s32 dr = (s32)((F.col_cur >> 16) & 0xFF) - (s32)((F.col_tgt >> 16) & 0xFF), dg = (s32)((F.col_cur >> 8) & 0xFF) - (s32)((F.col_tgt >> 8) & 0xFF), db = (s32)(F.col_cur & 0xFF) - (s32)(F.col_tgt & 0xFF);
        if (dr < 0) dr = -dr;
        if (dg < 0) dg = -dg;
        if (db < 0) db = -db;
        if (dr <= 2 && dg <= 2 && db <= 2) F.col_cur = F.col_tgt;
        if (F.inten_tgt - F.inten_cur < 3 && F.inten_cur - F.inten_tgt < 3) F.inten_cur = F.inten_tgt;
    }
    if (F.col_cur != F.built_col || F.inten_cur != F.built_inten || F.top != F.built_top || F.bot != F.built_bot || F.floor_y != F.built_floor)
        build_tables();

    /* density per (8-row slice, 4-px run) */
    s32 h = F.bot - F.top; if (h > FOG_MAX_H) h = FOG_MAX_H;
    s32 nslices = (h + 7) / 8;
    s32 breath = 232 + ((sin_q14(t_ms * F.v_breath) * 24) >> 14);               /* 208..256 */
    s32 off = F.offset_q8 >> 8, dipx = F.dip_x_q8 >> 8;
    s32 rise = (s32)((t_ms / 90u) % (u32)(CY * CELL_H));                        /* slow upward creep */
    u32 swirl_ph = t_ms * F.v_swirl;
    for (s32 j = 0; j < nslices; j++) {
        s32 ys = j * 8 + rise;
        /* parallax: slices nearer the floor line ride the flow a little faster */
        s32 par = 192 + (64 * j) / (nslices > 1 ? nslices - 1 : 1);                /* 0.75..1.0 */
        s32 offj = (off * par) >> 8;
        u8 *row = F.lvl[j];
        for (s32 r = 0; r < FOG_RUNS; r++) {
            s32 x = r * 4 + 2, xs = x + offj;
            s32 cellv = cell_sample(xs, ys);                                        /* 30..230 */
            s32 s1 = (sin_q14((u32)xs * (0xFFFFFFFFu / 1100u) + t_ms * F.v_s1 + (u32)j * 0x04000000u) + 16384) >> 7;
            s32 s2 = (sin_q14((u32)xs * (0xFFFFFFFFu / 430u) - t_ms * F.v_s2 + (u32)j * 0x0A000000u) + 16384) >> 7;
            s32 noise = (cellv * 150 + s1 * 70 + s2 * 36) >> 8;                     /* ~0..255 */
            s32 dens = 64 + (noise * 192 >> 8);                                     /* 64..256 */
            s32 dx = x - dipx; if (dx < 0) dx = -dx;
            if (dx < DIP_W) {                                                       /* parting */
                s32 t = 256 - (dx * 256) / DIP_W; s32 k = (t * t) >> 8;
                dens -= (dens * ((k * F.part_q8) >> 8) * 210) >> 16;
            } else if (dx < DIP_W + 70) {                                           /* rim swirl */
                s32 sw = sin_q14(swirl_ph + (u32)x * (0xFFFFFFFFu / 140u) + (u32)j * 0x08000000u);
                dens += ((sw * 20) >> 14) * F.part_q8 >> 8;
            }
            dens = (dens * breath) >> 8;
            s32 L = (dens * FOG_LEVELS) >> 8; if (L < 0) L = 0; if (L > FOG_LEVELS - 1) L = FOG_LEVELS - 1;
            row[r] = (u8)L;
        }
    }
}

void fog_draw(fb_t *fb, int tier) {
    if (!fb || !fb->pixels || !F.init || tier <= 0) return;
    s32 h = F.bot - F.top; if (h > FOG_MAX_H) h = FOG_MAX_H;
    s32 y0 = F.top, y1 = F.top + h;                       /* [y0, y1) */
    if (tier == 1) { y0 = F.floor_y - h / 4; y1 = F.floor_y + h / 4; }   /* half band around the floor */
    if (y0 < 0) y0 = 0;
    if (y1 > fb->h) y1 = fb->h;
    if (y0 < F.top) y0 = F.top;
    if (y1 > F.top + h) y1 = F.top + h;
    s32 wruns = (fb->w / 4); if (wruns > FOG_RUNS) wruns = FOG_RUNS;
    for (s32 y = y0; y < y1; y++) {
        u64 *row = (u64 *)(fb->pixels + (ptrdiff_t)y * fb->pitch);
        s32 i = y - F.top; const u8 *lv = F.lvl[i >> 3];
        for (s32 r = 0; r < wruns; r++) {
            u32 v = F.tbl[lv[r]][i]; if (!v) continue;
            u64 vv = dup2(v);
            row[2 * r] = add_sat64(row[2 * r], vv); row[2 * r + 1] = add_sat64(row[2 * r + 1], vv);
        }
    }
}
u32 fog_pixels_est(int tier) {
    s32 h = F.bot - F.top; if (h > FOG_MAX_H) h = FOG_MAX_H;
    if (tier <= 0) return 0;
    return (u32)(tier == 1 ? h / 2 : h) * 1920u;
}
