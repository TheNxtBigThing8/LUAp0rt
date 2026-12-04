/* LUAp0rt V1_C5 -- the software-renderer slot's pixel type for libretro.c (replaces the include of the old renderer's
 * vdac.h). libretro.c declares `extern struct rgba prescale[...]`, the slot's fallback XRGB8888 frame; the frame itself
 * is defined by the slot's renderer glue (v1_c5/n64/softrdp_glue/n64_softrdp.c). GPL-2.0-or-later (LUAp0rt). */
#ifndef LUAPORT_SW_SLOT_H
#define LUAPORT_SW_SLOT_H
#include <stdint.h>
#include <stdbool.h>
struct rgba { uint8_t b, g, r, a; };   /* XRGB8888, little-endian */
#endif
