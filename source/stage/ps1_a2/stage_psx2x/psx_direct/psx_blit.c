/* LUAp0rt PS1 consumer (EXPERIMENTAL, ZOOM1 = HW1c + the 5x zoom) -- the PS1 VRAM -> 1920x1080 framebuffer blit.
 *
 * Derived from LuaPSX src/ui.c (its VRAM stride, colour conversion and blank handling are kept). HW1b replaces the
 * scaling policy and adds buffer cleaning, after the HW1 hardware session (Tony Hawk's 512x240 gameplay shown 1536x720;
 * earlier pictures, the blue launch splash and flicker around the image):
 *
 *   ONE viewport policy. A PS1 game draws for a 4:3 TV whatever its horizontal resolution (256, 320, 368, 512, 640:
 *   pixels are not square), so every mode fills the same 4:3 frame:
 *     frame lines  = 240 (NTSC) or 288 (PAL) for progressive modes, 480 / 576 for interlaced ones (from the mode height);
 *     lines scale  = 1080 / frame lines, an INTEGER (4 for 240 and 480i -> 2; 3 for 288): every source line becomes the same
 *                    number of screen lines, like LUAp0rt's GBA/SNES presentation;
 *     frame        = frame lines x lines scale tall (960 NTSC, 864 PAL) and 4/3 of that wide (1280 NTSC, 1152 PAL);
 *     the picture  = every source pixel, the full frame width, its own lines x lines scale tall, centred. Modes with fewer
 *                    lines (224, 208) are letterboxed inside the same frame, as on a TV; widths 256/320/640 land on exact
 *                    integer column multiples (5, 4, 2), 368/512 on the nearest source column (a column table, computed
 *                    once per mode). 576-line PAL interlace (1 x 576 would be tiny) is scaled to the full 1080 lines.
 *   Both buffers clean. main.c alternates two buffers (the first game frame goes to buffer 1; buffer 0 holds the launch
 *   splash). Whenever the picture's geometry changes -- and at the start -- the next TWO drawn frames clear their whole
 *   buffer to black first, so neither buffer keeps the splash, the frontend's last frame or an earlier mode's larger
 *   picture, and alternating buffers never show different borders (the flicker). Black is drawn only then, never per frame.
 *   WRITE-ONLY (HW1c). The PS5 framebuffer is write-combined memory: stores are cheap, every READ is an uncached
 *   transaction (~235 ns, measured at GUI REV3.7). HW1b drew each source line once and memcpy'd that screen row to the
 *   rows below it -- a read-back of 3.7 M bytes per frame at 4 lines per line, ~0.87 s, the ~1 fps of the HW1b hardware
 *   session. Every screen line is now written from the cached converted line (v_line) through the column table; nothing
 *   in this file reads fb, and the HW1c build checks the linked machine code and a trapped-memory run for it.
 *   ZOOM1. psx_blit_set_zoom(1) (main.c: L3+R3+OPTIONS) switches to 5 screen lines per field line -- every source line
 *   the same whole number of rows, as in the normal picture -- inside a 4:3 frame of 1600x1200 (NTSC; PAL 4 rows,
 *   1536x1152). The frame is taller than 1080, so its middle 1080 rows are shown and the rest is cropped equally above
 *   and below (240 lines: 12 at each edge). Interlaced 480/576-line modes get 5/2 (PAL 2) rows per line: each pair of
 *   lines -- one line of each field -- is exactly 5 rows, the same size as a progressive line. Columns: a whole number
 *   of screen pixels per source pixel when that lands within 4.5 % of the 4:3 width (256 -> 6 = 1536, 320 -> 5 = 1600,
 *   512 -> 3 = 1536, 384 -> 4), otherwise the 4:3 width through the column table as in the normal picture (368, 364 ->
 *   1600, 640 -> 1600 = 2.5). Rows outside 0..1079 are never written and their source lines are not even converted.
 *   psx_blit_set_zoom(0) is the HW1c picture, row for row. A change re-plans and clears both buffers, as a mode change.
 * GPL-2.0-or-later (LuaPSX). */
#include "ui.h"
#include "tables.h"
#include <stdio.h>
#define PSX_VRAM_STRIDE_BYTES 2048
#define BLACK 0xFF000000u

/* 5 bits to 8 by replicating the top 3, so 31 maps to 255 rather than 248;
   a plain <<3 leaves whites visibly grey. */
static inline u32 x5to8(u32 v) { return (v << 3) | (v >> 2); }

/* PSX 16bpp is 0bMBBBBBGGGGGRRRRR: bit15 is the semi-transparency mask (not
   alpha, and not ours to interpret), then blue, green, red. Output is the
   ARGB8888 the PS5 framebuffer expects, opaque. */
static inline u32 psx16_to_argb(u16 p) {
    u32 r = x5to8((u32)(p      ) & 0x1F);
    u32 g = x5to8((u32)(p >>  5) & 0x1F);
    u32 b = x5to8((u32)(p >> 10) & 0x1F);
    return BLACK | (r << 16) | (g << 8) | b;
}

static int v_w, v_h, v_bpp;                  /* the source geometry the viewport was computed for (0 = none yet)       */
static int v_x0, v_y0, v_dw, v_dh, v_rs;     /* destination rectangle (y0 < 0: cropped); lines per line (0: not whole) */
static int v_num, v_den;                     /* source line gy starts at screen row v_y0 + gy * v_num / v_den        */
static int v_zoom;                           /* ZOOM1: 0 = the HW1c picture, 1 = 5 rows per field line, cropped       */
static int v_clear = 2;                      /* drawn frames that still clear their whole buffer first               */
static u16 v_xmap[SCR_W];                    /* destination column -> source column                                   */
/* PSX2X CONSOLE (2026-11-27): the widest picture this blit accepts. gpulib's genuine 2x buffers are up to 1024 pixels
   wide (pitch 1024 = PSX_VRAM_STRIDE_BYTES), so the bound is 1024 here, not LuaPSX's PSX_FB_W (640): with 640 a 2x
   picture lost its right 384 columns. Pictures up to 640 wide take exactly the HW1c/ZOOM1/USB1 path as before. */
#define PSX_BLIT_MAX_W 1024
static u32 v_line[PSX_BLIT_MAX_W];           /* one source line, converted                                            */

static void view_setup(int w, int h, int bpp)
{
    int fl = h <= 240 ? 240 : h <= 288 ? 288 : h <= 480 ? 480 : 576;
    int rs, fh, fw;
    if (!v_zoom) {                                             /* the HW1c picture, unchanged */
        rs = SCR_H / fl;
        fh = fl * rs;
        if (rs < 2 && fl == 576) { rs = 0; fh = SCR_H; }        /* PAL interlace: scaled lines rather than a 576-line picture */
        fw = (fh * 4 / 3) & ~1;
        if (fw > SCR_W) fw = SCR_W;
        v_dw = fw;
        v_dh = rs ? h * rs : h * fh / fl;
        if (v_dh > SCR_H) v_dh = SCR_H;
        v_num = rs ? rs : v_dh; v_den = rs ? 1 : h;
    } else {                                                   /* ZOOM1: 5 (PAL 4) rows per field line, cropped to 1080 */
        int z = (fl == 288 || fl == 576) ? 4 : 5, il = fl >= 480;
        v_num = z; v_den = il ? 2 : 1;
        rs = il ? 0 : z;
        fh = (il ? fl / 2 : fl) * z;                           /* 1200 NTSC, 1152 PAL */
        fw = fh * 4 / 3;                                       /* 1600 NTSC, 1536 PAL */
        int k = (fw + w / 2) / w, e = k * w - fw;
        v_dw = (k >= 1 && (e < 0 ? -e : e) * 1000 <= fw * 45) ? k * w : fw;   /* whole columns within 4.5 % of 4:3 */
        if (v_dw > SCR_W) v_dw = SCR_W;
        v_dh = h * z / v_den;
    }
    v_rs = rs;
    v_x0 = (SCR_W - v_dw) / 2;
    v_y0 = (SCR_H - v_dh) / 2;
    for (int dx = 0; dx < v_dw; dx++) v_xmap[dx] = (u16)(dx * w / v_dw);
    v_w = w; v_h = h; v_bpp = bpp; v_clear = 2;
    printf("PS1 VIEW: %dx%d %dbpp -> %dx%d at %d,%d (4:3 frame %dx%d, %d%s screen lines per line)%s, both buffers cleared\n",
           w, h, bpp, v_dw, v_dh, v_x0, v_y0, fw, fh, v_zoom ? v_num : rs, v_den == 2 ? "/2" : "", v_zoom ? " ZOOM" : "");
}

/* ZOOM1: the next frame re-plans (and clears both buffers) when the setting changes */
void psx_blit_set_zoom(int on)
{
    if (on != v_zoom) { v_zoom = on; v_w = 0; }
}

static void fill_black(u32 *p, int n) { for (int i = 0; i < n; i++) p[i] = BLACK; }

void psx_blit_vram(u32 *fb, const void *vram, int byte_off, int bgr24,
                   int w, int h) {
    if (!fb || w <= 0 || h <= 0) return;
    if (w > PSX_BLIT_MAX_W) w = PSX_BLIT_MAX_W;
    if (h > PSX_FB_H) h = PSX_FB_H;
    if (w != v_w || h != v_h || (bgr24 ? 24 : 16) != v_bpp) view_setup(w, h, bgr24 ? 24 : 16);
    if (v_clear > 0) { fill_black(fb, SCR_W * SCR_H); v_clear--; }

    /* vout_blank passes NULL to say "nothing to show" -- during mode changes
       and while the display is disabled. Painting black is right; leaving the
       previous frame would freeze the last image instead of going dark. */
    if (!vram) {
        int y1 = v_y0 + v_dh > SCR_H ? SCR_H : v_y0 + v_dh;
        for (int y = v_y0 < 0 ? 0 : v_y0; y < y1; y++) fill_black(&fb[y * SCR_W + v_x0], v_dw);
        return;
    }

    const u8 *base = (const u8 *)vram + byte_off;
    for (int gy = 0; gy < h; gy++) {
        int dy0 = v_y0 + gy * v_num / v_den, dy1 = v_y0 + (gy + 1) * v_num / v_den;
        if (dy1 <= 0 || dy0 >= SCR_H) continue;                /* ZOOM1: a cropped line is not even converted */
        if (dy0 < 0) dy0 = 0;
        if (dy1 > SCR_H) dy1 = SCR_H;
        const u8 *srow = base + (u64)gy * PSX_VRAM_STRIDE_BYTES;
        if (bgr24) {
            for (int gx = 0; gx < w; gx++) { const u8 *p = srow + gx * 3; v_line[gx] = BLACK | ((u32)p[0] << 16) | ((u32)p[1] << 8) | p[2]; }
        } else {
            for (int gx = 0; gx < w; gx++) { const u8 *p = srow + gx * 2; v_line[gx] = psx16_to_argb((u16)(p[0] | ((u16)p[1] << 8))); }
        }
        for (int y = dy0; y < dy1; y++) {                      /* every screen line WRITTEN from v_line; fb is never read */
            u32 *row = &fb[y * SCR_W + v_x0];
            for (int dx = 0; dx < v_dw; dx++) row[dx] = v_line[v_xmap[dx]];
        }
    }
}

/* host tests: the current viewport (x0, y0, w, h, lines per line) and the clears still pending */
void psx_blit_view(int *x0, int *y0, int *dw, int *dh, int *rs, int *pending)
{
    if (x0) *x0 = v_x0;
    if (y0) *y0 = v_y0;
    if (dw) *dw = v_dw;
    if (dh) *dh = v_dh;
    if (rs) *rs = v_rs;
    if (pending) *pending = v_clear;
}
