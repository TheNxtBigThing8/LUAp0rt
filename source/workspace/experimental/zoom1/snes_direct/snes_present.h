/* LUAp0rt SNES -- adapters/snes/snes_present.h
 *
 * The SNES -> PS5 presentation adapter. Source is the core's 512 x 480 B,G,R,X
 * byte surface (rows of 2048 bytes, layout documented in snes_core.h);
 * destination is the 1920 x 1080 ARGB8888 hardware framebuffer. No PS5 API is
 * called here; the framebuffer pointer comes from runtime/platform.h and the
 * flip is the application's business.
 *
 * Three presentations, all exact integer replication, no filtering, no
 * fractional scaling:
 *
 *   SNES_PRESENT_FILL     INTEGER FILL. For the ordinary 256 x 224,
 *                         non-interlaced, non-hires frame: 4 lines are cropped
 *                         at the top and 4 at the bottom (an intentional
 *                         CRT/overscan-style presentation choice), the remaining
 *                         256 x 216 is scaled exactly 5x to 1280 x 1080 at
 *                         (320, 0). Every other geometry falls back to PIXEL
 *                         PERFECT automatically (never a 23-line crop, never a
 *                         stretch); the plan says why.
 *   SNES_PRESENT_PERFECT  PIXEL PERFECT. No crop. The largest whole-number
 *                         scale that fits the complete active frame, centred:
 *                         256 x 224 -> 4x -> 1024 x 896 at (448, 92);
 *                         256 x 239 -> 4x -> 1024 x 956 at (448, 62);
 *                         hires 512-wide frames keep the picture shape: each
 *                         of the 512 buffer pixels -> 2 host pixels, each line
 *                         -> 4 rows (1024 wide); interlaced frames present both
 *                         fields, each buffer row -> 2 host rows.
 *   SNES_PRESENT_DIAG     the hardware-proven diagnostics layout: the whole
 *                         512 x 480 buffer at 2x, 1024 x 960 at (448, 60),
 *                         between the HUD pillars (snes_present_blit, unchanged).
 *
 * Write-only into the framebuffer (direct memory reads are ~350x slower than
 * writes on this hardware, as the GBA consumer measured): each logical source
 * row is converted once into a cached staging row and that row is stored to
 * every destination row it covers. Only the destination rectangle is written;
 * the letterbox is cleared by the caller at session start, on a mode or
 * geometry change and on a diagnostics toggle (snes_present_clear). */
#ifndef LUAPORT_SNES_PRESENT_H
#define LUAPORT_SNES_PRESENT_H

#include "core.h"
#include "snes_core.h"

/* Diagnostics layout (the original presentation). */
#define SNES_PRESENT_SRC_W   512u
#define SNES_PRESENT_SRC_H   480u
#define SNES_PRESENT_SCALE   2u
#define SNES_PRESENT_DST_W   (SNES_PRESENT_SRC_W * SNES_PRESENT_SCALE)   /* 1024 */
#define SNES_PRESENT_DST_H   (SNES_PRESENT_SRC_H * SNES_PRESENT_SCALE)   /*  960 */
#define SNES_PRESENT_OFF_X   ((SCR_W - SNES_PRESENT_DST_W) / 2u)         /*  448 */
#define SNES_PRESENT_OFF_Y   ((SCR_H - SNES_PRESENT_DST_H) / 2u)         /*   60 */

/* Integer Fill crop, in source lines, top and bottom. */
#define SNES_PRESENT_FILL_CROP  4u

enum { SNES_PRESENT_FILL = 0, SNES_PRESENT_PERFECT = 1, SNES_PRESENT_DIAG = 2,
       SNES_PRESENT_WIDE = 3 };   /* ZOOM1: FILL with 6 screen pixels per column -- 1536 x 1080, closer to the TV's 4:3 */

struct snes_present_plan {
    unsigned mode_req;      /* what was asked for                              */
    unsigned mode_used;     /* what will be drawn (FILL may become PERFECT)    */
    unsigned fallback;      /* 1 when mode_used != mode_req                    */
    const char *reason;     /* why, e.g. "239 LINES", "HIRES", "INTERLACE"     */
    /* source */
    unsigned width, height, interlaced, hires;   /* the geometry planned for  */
    unsigned row0;          /* first buffer row of the first presented line    */
    unsigned rows;          /* logical source rows presented                   */
    unsigned row_step;      /* buffer rows per logical row: 2, or 1 interlaced */
    unsigned cols;          /* logical source pixels per row: 256 or 512       */
    unsigned col_step;      /* buffer pixels per logical pixel: 2, or 1 hires  */
    unsigned crop_top;      /* source lines cropped at the top (FILL only)     */
    /* destination */
    unsigned sx, sy;        /* host pixels per logical source pixel / row      */
    unsigned dst_w, dst_h, dst_x, dst_y;
};

/* Computes the destination rectangle for `mode` and geometry `g`. Pure. */
void snes_present_plan(unsigned mode, const struct snes_core_geom *g,
                       struct snes_present_plan *p);

/* 1 when two plans draw a different rectangle or read different rows. */
int  snes_present_plan_differs(const struct snes_present_plan *a,
                               const struct snes_present_plan *b);

/* Draws the planned rectangle. dst: a SCR_W x SCR_H ARGB framebuffer (or NULL
 * = write nowhere); src: the 512 x 480 core surface. */
void snes_present_draw(u32 *dst, const unsigned char *src,
                       const struct snes_present_plan *p);

/* The diagnostics presentation: the whole 512 x 480 surface at 2x, centred.
 * src: SNES_PRESENT_SRC_H rows of 2048 bytes, B,G,R,X per pixel. */
void snes_present_blit(u32 *dst, const unsigned char *src);

/* Clears a whole framebuffer to opaque black (letterbox), once per event. */
void snes_present_clear(u32 *dst);

#endif
