/* LUAp0rt frontend -- per-game graphics settings (N64 R4, Claude 2026-11-27; backend-owned, see
 * N64_FABLE_FRONTEND_HANDOFF.md). Pure C, no PS5 calls: the frontend's loader/writer jobs move the serialized bytes to
 * and from storage (the same pattern as favorites: luaport_save_*_reserved under the label "_fegfx").
 *
 * What it owns:
 *   - which graphics options each consumer supports (fe_gfx_caps), and which are hardware-validated;
 *   - the per-game choice (Internal Resolution, Integer Scaling), keyed like favorites by (consumer index, art_key);
 *   - the request bits the frontend writes into lpl->req_flags at Play (fe_gfx_req_flags), the format the consumer
 *     decodes (n64_direct/n64_settings.h; to be promoted to native/include/luaport_launch.h).
 * The UI (Fable) only calls fe_gfx_caps / fe_gfx_get / fe_gfx_set / the name helpers; it never builds req_flags bits.
 *
 * Rules:
 *   - a game with no stored record uses the consumer's defaults (N64: Native, Integer Scaling on);
 *   - storing the defaults removes the record (the table holds only real choices);
 *   - a consumer with no capabilities gets req_flags 0 (bits 8..15 clear) -- the frontend must write the result on
 *     EVERY launch (clear it for other systems), never OR it into a previous value: the launch block is zeroed only
 *     once per session.
 * GPL-2.0-or-later. */
#ifndef FE_GFX_SETTINGS_H
#define FE_GFX_SETTINGS_H
#include <stddef.h>
#include <stdint.h>

/* the consumer indices that have options (== LPL system ids == g_consumers[] indices) */
/* PRC1 G2 BEGIN SNES Integer Scaling: the SNES consumer index */
#define FE_GFX_SYS_SNES         1u
/* PRC1 G2 END */
#define FE_GFX_SYS_PS1          2u
#define FE_GFX_SYS_N64          3u

/* capabilities (fe_gfx_caps) */
#define FE_GFX_CAP_RES_2X        0x01u   /* Internal Resolution: Enhanced 2x can be chosen */
#define FE_GFX_CAP_INTSCALE      0x02u   /* Integer Scaling: On / Off can be chosen */
#define FE_GFX_CAP_RES_2X_HW     0x10u   /* Enhanced 2x is hardware-validated (otherwise label it "Experimental") */
#define FE_GFX_CAP_INTSCALE_HW   0x20u   /* Integer Scaling Off is hardware-validated */

/* the values */
#define FE_GFX_RES_NATIVE        0u
#define FE_GFX_RES_2X            1u

/* request bits, as n64_direct/n64_settings.h decodes them */
#define FE_RQ_GFX_VALID          0x00000100u
#define FE_RQ_GFX_RES_SHIFT      9
#define FE_RQ_GFX_RES_MASK       0x00000E00u
#define FE_RQ_GFX_INTSCALE       0x00001000u
#define FE_RQ_GFX_ALL            0x0000FF00u   /* every bit this module owns in req_flags */

#define FE_GFX_MAX_RECORDS       512u
#define FE_GFX_LABEL             "_fegfx"      /* reserved save label (luaport_save_write_reserved) */
#define FE_GFX_FILE_MAX          (16u + FE_GFX_MAX_RECORDS * 12u + 4u)

struct fe_gfx { uint8_t res; uint8_t intscale; };

unsigned      fe_gfx_caps(unsigned sys);
struct fe_gfx fe_gfx_default(unsigned sys);
struct fe_gfx fe_gfx_get(unsigned sys, uint64_t art_key);
int           fe_gfx_set(unsigned sys, uint64_t art_key, struct fe_gfx g);   /* 0 ok (dirty set), -1 unsupported, -2 full */
unsigned      fe_gfx_req_flags(unsigned sys, uint64_t art_key);              /* the bits 8..15 for lpl->req_flags */
const char   *fe_gfx_res_name(uint8_t res);                                  /* "Native" / "Enhanced 2x" */
const char   *fe_gfx_intscale_name(uint8_t on);                              /* "On" / "Off" */

/* persistence (the frontend's loader / writer jobs) */
int           fe_gfx_dirty(void);                                            /* 1 = changed since the last serialize */
size_t        fe_gfx_serialize(uint8_t *out, size_t cap);                    /* bytes written, 0 if cap too small */
int           fe_gfx_parse(const uint8_t *in, size_t n);                     /* 0 ok, <0 refused (table left empty) */
void          fe_gfx_reset(void);                                            /* empty table (no records) */
unsigned      fe_gfx_count(void);

#endif
