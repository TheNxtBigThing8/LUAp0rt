/* N64 R4 (Claude 2026-11-27) -- per-launch graphics settings, carried in the launch request's req_flags.
 *
 * luaport_launch.h: req_flags is "written by the frontend with the request". Bits 0..7 are the request's own flags
 * (0x1 LPL_RQ_SPLASH_HELD; 0x2 the N64 DIRECT launcher's "no frontend follows"). Bits 8..15 carry graphics settings and
 * are meaningful only when LPL_RQ_GFX_VALID is set; with it clear the consumer uses its defaults (Native, integer
 * scaling on = the hardware-validated picture). The bits are generic: any consumer may read them, accepts only the
 * modes it supports and falls back to Native for the rest (and logs that). reserved0[] (0x2C4..0x2CF) is fully used
 * (zoom PS1/SNES, the PS1 save id), so the settings live here.
 *
 *   bit  8      LPL_RQ_GFX_VALID      the frontend (or a launcher) chose the settings below
 *   bits 9..11  internal resolution   0 Native, 1 Enhanced 2x, 2 Enhanced 4x (reserved: not offered, falls back)
 *   bit 12      LPL_RQ_GFX_INTSCALE   1 = integer scaling on (whole screen pixels per picture pixel, both axes);
 *                                     0 = off (the picture fills the 4:3 frame at full screen height)
 *   bits 13..15 reserved, written 0
 *
 * The frontend's default per game is VALID | RES_NATIVE | INTSCALE. GPL-2.0-or-later. */
#ifndef N64_SETTINGS_H
#define N64_SETTINGS_H

#define LPL_RQ_GFX_VALID      0x00000100u
#define LPL_RQ_GFX_RES_SHIFT  9
#define LPL_RQ_GFX_RES_MASK   0x00000E00u
#define LPL_RQ_GFX_INTSCALE   0x00001000u
#define LPL_RQ_GFX_RESERVED   0x0000E000u

#define LPL_GFX_RES_NATIVE    0u
#define LPL_GFX_RES_2X        1u
#define LPL_GFX_RES_4X        2u

/* what the N64 consumer runs with, decoded from req_flags */
struct n64_gfx {
    unsigned requested_res;    /* the code in the request (0 when not VALID) */
    unsigned scale;            /* the renderer's internal factor: 1 or 2 */
    int      intscale;         /* 1 = integer scaling on */
    int      valid;            /* the request carried settings */
    int      refused;          /* a requested mode is not supported: Native used */
};

static inline struct n64_gfx n64_gfx_decode(unsigned req_flags)
{
    struct n64_gfx g = { 0u, 1u, 1, 0, 0 };
    if (!(req_flags & LPL_RQ_GFX_VALID)) return g;
    g.valid = 1;
    g.requested_res = (req_flags & LPL_RQ_GFX_RES_MASK) >> LPL_RQ_GFX_RES_SHIFT;
    g.intscale = (req_flags & LPL_RQ_GFX_INTSCALE) ? 1 : 0;
    if (g.requested_res == LPL_GFX_RES_2X) g.scale = 2u;
    else if (g.requested_res != LPL_GFX_RES_NATIVE) g.refused = 1;   /* 4x and unknown codes: Native */
    return g;
}

#endif
