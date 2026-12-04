/* LUAp0rt SNES -- adapters/snes/snes_present.c  (see snes_present.h)
 * ZOOM1 (EXPERIMENTAL copy of the pinned adapter): + SNES_PRESENT_WIDE. The adopted INTEGER FILL already shows a
 * 256 x 224 frame at 5 x 5 (1280 x 1080, 4 lines cropped at the top and the bottom) -- the literal 5x zoom. Its
 * pixels are square, so the picture is 12.5 % narrower than the SNES's 8:7 pixels on a 4:3 TV. WIDE keeps every
 * row, crop and fallback of FILL and draws each column 6 screen pixels wide: 1536 x 1080, whole numbers on both
 * axes (no uneven columns or rows, nothing to shimmer), pixel aspect 6:5 = 1.20 (8:7 = 1.143; 4:3 TV stretch
 * 1.167). Everything else in this file is the pinned code. */
#include "snes_present.h"

/* One scaled destination row in ordinary cached memory: up to SCR_W u32. */
static u32 present_row[SCR_W];

/* ------------------------------------------------------------- planning -- */
static void plan_perfect(const struct snes_core_geom *g, struct snes_present_plan *p)
{
    unsigned s, sx, sy;

    /* Largest whole-number scale of the 256-unit x line-unit picture that fits.
       Integer division only. 1920/256 = 7, 1080/224 = 4, 1080/239 = 4. */
    s = (unsigned)SCR_W / 256u;
    if ((unsigned)SCR_H / g->height < s) s = (unsigned)SCR_H / g->height;
    if (s == 0u) s = 1u;
    /* A hires column or an interlaced field row gets half the factor, so the
       factor must be even for those frames; 4 is. */
    if ((g->hires || g->interlaced) && (s & 1u)) s--;
    if (s == 0u) s = 1u;

    sx = g->hires ? s / 2u : s;
    sy = g->interlaced ? s / 2u : s;
    if (sx == 0u) sx = 1u;
    if (sy == 0u) sy = 1u;

    p->mode_used = SNES_PRESENT_PERFECT;
    p->crop_top  = 0u;
    p->row0      = (g->height == 239u) ? 2u : 16u;
    p->row_step  = g->interlaced ? 1u : 2u;
    p->rows      = g->interlaced ? g->height * 2u : g->height;
    p->cols      = g->hires ? 512u : 256u;
    p->col_step  = g->hires ? 1u : 2u;
    p->sx = sx; p->sy = sy;
    p->dst_w = p->cols * sx;
    p->dst_h = p->rows * sy;
    p->dst_x = ((unsigned)SCR_W - p->dst_w) / 2u;
    p->dst_y = ((unsigned)SCR_H - p->dst_h) / 2u;
}

static void plan_fill(const struct snes_core_geom *g, struct snes_present_plan *p, unsigned wide)
{
    unsigned lines, s;

    if (g->height != 224u)  { p->fallback = 1u; p->reason = "239 LINES"; plan_perfect(g, p); return; }
    if (g->hires)           { p->fallback = 1u; p->reason = "HIRES";     plan_perfect(g, p); return; }
    if (g->interlaced)      { p->fallback = 1u; p->reason = "INTERLACE"; plan_perfect(g, p); return; }
    if (g->width != 256u)   { p->fallback = 1u; p->reason = "GEOMETRY";  plan_perfect(g, p); return; }

    lines = 224u - 2u * SNES_PRESENT_FILL_CROP;           /* 216 */
    s = (unsigned)SCR_W / 256u;                           /* 7   */
    if ((unsigned)SCR_H / lines < s) s = (unsigned)SCR_H / lines;   /* 5 */
    if (s == 0u) s = 1u;

    p->mode_used = wide ? SNES_PRESENT_WIDE : SNES_PRESENT_FILL;
    p->crop_top  = SNES_PRESENT_FILL_CROP;
    p->row0      = 16u + 2u * SNES_PRESENT_FILL_CROP;     /* 24 */
    p->row_step  = 2u;
    p->rows      = lines;
    p->cols      = 256u;
    p->col_step  = 2u;
    p->sx = wide ? s + 1u : s; p->sy = s;                 /* ZOOM1 WIDE: 6 x 5 */
    p->dst_w = 256u * p->sx;                              /* 1280 (WIDE 1536) */
    p->dst_h = lines * s;                                 /* 1080 */
    p->dst_x = ((unsigned)SCR_W - p->dst_w) / 2u;         /* 320  */
    p->dst_y = ((unsigned)SCR_H - p->dst_h) / 2u;         /* 0    */
}

void snes_present_plan(unsigned mode, const struct snes_core_geom *g,
                       struct snes_present_plan *p)
{
    struct snes_core_geom gg;
    if (!p) return;
    gg.width = 256u; gg.height = 224u; gg.interlaced = 0u; gg.hires = 0u;
    if (g) gg = *g;
    if (gg.height != 239u) gg.height = 224u;
    if (gg.width != 512u)  gg.width = 256u;
    if (gg.hires) gg.width = 512u;

    p->mode_req = mode; p->mode_used = mode; p->fallback = 0u; p->reason = "";
    p->width = gg.width; p->height = gg.height; p->interlaced = gg.interlaced; p->hires = gg.hires;

    if (mode == SNES_PRESENT_DIAG) {
        p->crop_top = 0u; p->row0 = 0u; p->row_step = 1u; p->rows = SNES_PRESENT_SRC_H;
        p->cols = SNES_PRESENT_SRC_W; p->col_step = 1u;
        p->sx = SNES_PRESENT_SCALE; p->sy = SNES_PRESENT_SCALE;
        p->dst_w = SNES_PRESENT_DST_W; p->dst_h = SNES_PRESENT_DST_H;
        p->dst_x = SNES_PRESENT_OFF_X; p->dst_y = SNES_PRESENT_OFF_Y;
        return;
    }
    if (mode == SNES_PRESENT_FILL || mode == SNES_PRESENT_WIDE) { plan_fill(&gg, p, mode == SNES_PRESENT_WIDE); return; }
    plan_perfect(&gg, p);
}

int snes_present_plan_differs(const struct snes_present_plan *a,
                              const struct snes_present_plan *b)
{
    if (!a || !b) return 1;
    return (a->mode_used != b->mode_used || a->dst_w != b->dst_w || a->dst_h != b->dst_h ||
            a->dst_x != b->dst_x || a->dst_y != b->dst_y || a->row0 != b->row0 ||
            a->rows != b->rows || a->row_step != b->row_step || a->cols != b->cols ||
            a->col_step != b->col_step || a->sx != b->sx || a->sy != b->sy) ? 1 : 0;
}

/* -------------------------------------------------------------- drawing -- */
void snes_present_draw(u32 *dst, const unsigned char *src, const struct snes_present_plan *p)
{
    unsigned r, x, k;
    if (!dst || !src || !p) return;
    if (p->mode_used == SNES_PRESENT_DIAG) { snes_present_blit(dst, src); return; }
    if (p->dst_x + p->dst_w > (unsigned)SCR_W || p->dst_y + p->dst_h > (unsigned)SCR_H) return;
    if (p->row0 + (p->rows - 1u) * p->row_step >= SNES_PRESENT_SRC_H) return;

    for (r = 0; r < p->rows; r++) {
        const unsigned char *srow = src + (p->row0 + r * p->row_step) * 2048u;
        u32 *drow = dst + (p->dst_y + r * p->sy) * (unsigned)SCR_W + p->dst_x;
        unsigned o = 0u;

        /* One logical source pixel per logical column: the main-screen pixel
           (buffer pixel 2x+1) of a normal frame, every buffer pixel of a hires
           frame. Converted once into the staging row. */
        for (x = 0; x < p->cols; x++) {
            const unsigned char *px = srow + (x * p->col_step + (p->col_step - 1u)) * 4u;
            u32 c = 0xFF000000u | ((u32)px[2] << 16) | ((u32)px[1] << 8) | (u32)px[0];
            for (k = 0; k < p->sx; k++) present_row[o++] = c;
        }
        /* Replicate the finished row vertically by the integer factor. */
        for (k = 0; k < p->sy; k++) {
            u32 *d = drow + k * (unsigned)SCR_W;
            for (x = 0; x < p->dst_w; x++) d[x] = present_row[x];
        }
    }
}

/* The diagnostics presentation. UNCHANGED from the hardware-proven original. */
void snes_present_blit(u32 *dst, const unsigned char *src)
{
    unsigned y, x;
    if (!dst || !src) return;

    for (y = 0; y < SNES_PRESENT_SRC_H; y++) {
        const unsigned char *srow = src + y * 2048u;
        u32 *drow = dst + (SNES_PRESENT_OFF_Y + y * SNES_PRESENT_SCALE) * (unsigned)SCR_W
                        + SNES_PRESENT_OFF_X;
        u32 *d1;

        for (x = 0; x < SNES_PRESENT_SRC_W; x++) {
            const unsigned char *px = srow + x * 4u;
            u32 c = 0xFF000000u | ((u32)px[2] << 16) | ((u32)px[1] << 8) | (u32)px[0];
            present_row[x * 2u]      = c;
            present_row[x * 2u + 1u] = c;
        }
        for (x = 0; x < SNES_PRESENT_DST_W; x++) drow[x] = present_row[x];
        d1 = drow + SCR_W;
        for (x = 0; x < SNES_PRESENT_DST_W; x++) d1[x] = present_row[x];
    }
}

void snes_present_clear(u32 *dst)
{
    unsigned i;
    if (!dst) return;
    for (i = 0; i < (unsigned)SCR_W * (unsigned)SCR_H; i++) dst[i] = 0xFF000000u;
}
