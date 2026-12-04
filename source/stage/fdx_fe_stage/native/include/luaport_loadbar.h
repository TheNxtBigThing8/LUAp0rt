#ifndef LUAPORT_LOADBAR_H
#define LUAPORT_LOADBAR_H

/* S1P1 change 2 (2026-11-25) -- THE shared LUAp0rt loading bar, for every launch whatever the system.
 * Header-only (static inline), pure functions on caller-owned ARGB32 buffers given as scalars (pixels, w, h, pitch in
 * pixels), exactly like luaport_tracer.h: no globals, no allocation, no platform calls. The frontend bakes the bar's
 * rest state into its launch splash; any emulator consumer (GBA, SNES, future Dreamcast / GameCube adapters) can
 * include this one header and redraw the same bar -- at rest or with its slow indeterminate sweep -- inside its own
 * splash-hold loop. A consumer that does nothing simply keeps showing the frontend's last frame (the bar at rest).
 *
 * The bar: one thin, perfectly straight horizontal line, centred near the bottom of the screen; a quiet lift of the
 * splash's navy as the track, the theme's blue as the accent. No number is drawn: there is no measured progress.
 *
 * Drawing is ABSOLUTE: every bar pixel is computed from the background 8 rows above it (plain splash background there,
 * and the same phase of a 4x4 ordered dither), so drawing the bar again -- at rest or mid-sweep -- over any copy of the
 * splash gives the same pixels and never accumulates. */

#define LB_COL_TRACK    0x2B3D78u        /* the track: a quiet lift of the splash's navy                     */
#define LB_COL_ACCENT   0x3FA8FFu        /* the accent: the theme's blue (the old tracer's bloom colour)     */
#define LB_SWEEP_US     1600000u         /* one indeterminate sweep, left to right                           */
#define LB_REST         (-1)             /* phase value for the rest state                                   */
#define LB_BG_ROWS_UP   8                /* where the background under the bar is sampled from               */
#define LB_HALF_H       2                /* rows y-2..y+2: a 3-row core and a 1-row soft edge on each side   */

/* the bar's track: x in [*x0, *x1), centre row *y (1920x1080: x 710..1209, y 988) */
static inline void lb_geom(int w, int h, int *x0, int *x1, int *y) {
    int bw = (w * 26) / 100;
    if (x0) *x0 = (w - bw) / 2;
    if (x1) *x1 = (w - bw) / 2 + bw;
    if (y)  *y  = (h * 915) / 1000;
}

static inline unsigned int lb__mix(unsigned int p, unsigned int c, int a /* 0..256 */) {
    if (a <= 0) return 0xFF000000u | (p & 0xFFFFFFu);
    if (a > 256) a = 256;
    unsigned int rb = (((p & 0xFF00FFu) * (unsigned int)(256 - a) + (c & 0xFF00FFu) * (unsigned int)a) >> 8) & 0xFF00FFu;
    unsigned int g  = (((p & 0x00FF00u) * (unsigned int)(256 - a) + (c & 0x00FF00u) * (unsigned int)a) >> 8) & 0x00FF00u;
    return 0xFF000000u | rb | g;
}

/* smooth bump: 256 at 0, 0 at |d| >= r (smoothstep falloff) */
static inline int lb__bump(int d, int r) {
    if (r <= 0) return 0;
    if (d < 0) d = -d;
    if (d >= r) return 0;
    int u = 256 - (d * 256) / r;                                   /* 0..256 */
    return (u * u * (768 - 2 * u)) >> 16;                          /* 3u^2 - 2u^3 */
}

/* Draw the bar into dst. phase_q16: LB_REST for the rest state (a soft accent centred on the track), else the sweep
 * position 0..65536 (the accent travels from fully left of the track to fully right of it). */
static inline void lb_draw(unsigned int *dst, int w, int h, int pitch, int phase_q16) {
    if (!dst || w < 64 || h < 64) return;
    int x0, x1, yc;
    lb_geom(w, h, &x0, &x1, &yc);
    if (yc - LB_HALF_H - LB_BG_ROWS_UP < 0 || yc + LB_HALF_H >= h) return;
    const int bw = x1 - x0;
    int acx, arad, apeak;                                           /* the accent: centre, radius, peak */
    if (phase_q16 < 0) { acx = x0 + bw / 2; arad = bw / 2; apeak = 120; }
    else {
        if (phase_q16 > 65536) phase_q16 = 65536;
        int s = (int)(((long long)phase_q16 * phase_q16) >> 16);   /* ease: 3t^2 - 2t^3 */
        s = (int)(((long long)s * (3 * 65536 - 2 * phase_q16)) >> 16);
        arad = (bw * 20) / 100;
        acx = x0 - arad + (int)(((long long)(bw + 2 * arad) * s) >> 16);
        apeak = 170;
    }
    for (int dy = -LB_HALF_H; dy <= LB_HALF_H; dy++) {
        int y = yc + dy;
        unsigned int *row = dst + (long long)y * pitch;
        const unsigned int *bg = dst + (long long)(y - LB_BG_ROWS_UP) * pitch;
        int edge = (dy == -LB_HALF_H || dy == LB_HALF_H);
        int t_a = edge ? 56 : 200;                                  /* track strength: core / soft edge */
        int a_k = edge ? 64 : 256;                                  /* accent scale:   core / soft edge */
        for (int x = x0; x < x1; x++) {
            int e = x - x0 < x1 - 1 - x ? x - x0 : x1 - 1 - x;      /* distance to the nearer end */
            int taper = e >= 8 ? 256 : (e * 256) / 8;               /* the ends taper over 8 px */
            unsigned int p = lb__mix(bg[x], LB_COL_TRACK, (t_a * taper) >> 8);
            int a = (((lb__bump(x - acx, arad) * apeak) >> 8) * a_k) >> 8;
            row[x] = lb__mix(p, LB_COL_ACCENT, (a * taper) >> 8);
        }
    }
}

/* sweep phase (Q16) at time now_us for a sweep started at start_us; restarts every LB_SWEEP_US */
static inline int lb_phase(unsigned long long now_us, unsigned long long start_us) {
    unsigned long long el = now_us > start_us ? now_us - start_us : 0;
    return (int)(((el % LB_SWEEP_US) * 65536ull) / LB_SWEEP_US);
}

#endif
