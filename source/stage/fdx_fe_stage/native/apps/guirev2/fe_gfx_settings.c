/* LUAp0rt frontend -- per-game graphics settings (N64 R4, Claude 2026-11-27). See fe_gfx_settings.h.
 * File format (little-endian), written whole by the writer job:
 *   0  "LGFX"   4  u16 version 1   6  u16 record count   8  u32 reserved 0   12 u32 reserved 0
 *   16 records of 12 B: u8 sys, u8 res, u8 intscale, u8 0, u64 art_key
 *   then u32 FNV-1a 32 over every byte before it.
 * A file that fails any check is refused whole (the table stays empty = every game on its defaults); a record for a
 * consumer or value this build does not support is dropped. GPL-2.0-or-later. */
#include "fe_gfx_settings.h"
#include <string.h>

struct rec { uint8_t sys, res, intscale, pad; uint64_t key; };
static struct rec T[FE_GFX_MAX_RECORDS];
static unsigned n_rec;
static int dirty;

/* What each consumer offers.
 *   N64 (R4): Native / Enhanced 2x (angrylion upscaling) and Integer Scaling On / Off (fit). Neither 2x nor Off has run on
 *        a PS5 yet: no _HW bit.
 *   PS1 (N64 frontend, 2026-11-28): Enhanced 2x = the PSX2X image (psx_gpu genuine 2x; hardware-passed standalone on
 *        2026-11-27, not yet inside the integrated bundle: no _HW bit); the launch shell picks that image when the request
 *        asks for 2x. Integer Scaling Off = the ZOOM1 picture (the PS1 consumer's own larger mode, hardware-passed): the
 *        frontend sets the PS1 zoom byte (launch block reserved0[0]) from the choice at every PS1 launch. */
unsigned fe_gfx_caps(unsigned sys)
{
    if (sys == FE_GFX_SYS_N64) return FE_GFX_CAP_RES_2X | FE_GFX_CAP_INTSCALE;
    if (sys == FE_GFX_SYS_PS1) return FE_GFX_CAP_RES_2X | FE_GFX_CAP_INTSCALE | FE_GFX_CAP_INTSCALE_HW;
/* PRC1 G2 BEGIN SNES: Integer Scaling only. On = FILL 5x (the default), Off = the ZOOM1 WIDE 6x5 picture (hardware-passed): */
/* both are whole-pixel; the frontend sets the SNES zoom byte (launch block reserved0[1]) at every SNES launch. */
#if defined(GUIREV2_G2_SNES_GFX) && GUIREV2_G2_SNES_GFX
    if (sys == FE_GFX_SYS_SNES) return FE_GFX_CAP_INTSCALE | FE_GFX_CAP_INTSCALE_HW;
#endif
/* PRC1 G2 END */
    return 0u;
}

struct fe_gfx fe_gfx_default(unsigned sys)
{
    struct fe_gfx g = { FE_GFX_RES_NATIVE, 1u };
    (void)sys;
    return g;
}

static int valid(unsigned sys, struct fe_gfx g)
{
    unsigned c = fe_gfx_caps(sys);
    if (!c) return 0;
    if (g.res != FE_GFX_RES_NATIVE && !(g.res == FE_GFX_RES_2X && (c & FE_GFX_CAP_RES_2X))) return 0;
    if (g.intscale > 1u || (!g.intscale && !(c & FE_GFX_CAP_INTSCALE))) return 0;
    return 1;
}

static int find(unsigned sys, uint64_t key)
{
    for (unsigned i = 0; i < n_rec; i++) if (T[i].sys == sys && T[i].key == key) return (int)i;
    return -1;
}

struct fe_gfx fe_gfx_get(unsigned sys, uint64_t art_key)
{
    int i = find(sys, art_key);
    if (i >= 0) { struct fe_gfx g = { T[i].res, T[i].intscale }; if (valid(sys, g)) return g; }
    return fe_gfx_default(sys);
}

int fe_gfx_set(unsigned sys, uint64_t art_key, struct fe_gfx g)
{
    struct fe_gfx d = fe_gfx_default(sys);
    int i;
    if (!valid(sys, g)) return -1;
    i = find(sys, art_key);
    if (g.res == d.res && g.intscale == d.intscale) {           /* the defaults: no record */
        if (i >= 0) { T[i] = T[n_rec - 1]; n_rec--; dirty = 1; }
        return 0;
    }
    if (i < 0) {
        if (n_rec >= FE_GFX_MAX_RECORDS) return -2;
        i = (int)n_rec++;
        T[i].sys = (uint8_t)sys; T[i].key = art_key; T[i].pad = 0;
    } else if (T[i].res == g.res && T[i].intscale == g.intscale) return 0;
    T[i].res = g.res; T[i].intscale = g.intscale;
    dirty = 1;
    return 0;
}

unsigned fe_gfx_req_flags(unsigned sys, uint64_t art_key)
{
    struct fe_gfx g;
    if (!fe_gfx_caps(sys)) return 0u;
    g = fe_gfx_get(sys, art_key);
    return FE_RQ_GFX_VALID | ((unsigned)g.res << FE_RQ_GFX_RES_SHIFT) | (g.intscale ? FE_RQ_GFX_INTSCALE : 0u);
}

const char *fe_gfx_res_name(uint8_t res) { return res == FE_GFX_RES_2X ? "Enhanced 2x" : "Native"; }
const char *fe_gfx_intscale_name(uint8_t on) { return on ? "On" : "Off"; }

static uint32_t fnv(const uint8_t *p, size_t n)
{
    uint32_t h = 0x811C9DC5u;
    for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 0x01000193u; }
    return h;
}
static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static void put64(uint8_t *p, uint64_t v) { for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static unsigned get16(const uint8_t *p) { return (unsigned)p[0] | ((unsigned)p[1] << 8); }
static uint32_t get32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint64_t get64(const uint8_t *p) { uint64_t v = 0; for (int i = 7; i >= 0; i--) v = (v << 8) | p[i]; return v; }

int fe_gfx_dirty(void) { return dirty; }
unsigned fe_gfx_count(void) { return n_rec; }
void fe_gfx_reset(void) { n_rec = 0; dirty = 0; }

size_t fe_gfx_serialize(uint8_t *out, size_t cap)
{
    size_t need = 16u + (size_t)n_rec * 12u + 4u;
    if (!out || cap < need) return 0;
    memcpy(out, "LGFX", 4); put16(out + 4, 1u); put16(out + 6, n_rec); put32(out + 8, 0u); put32(out + 12, 0u);
    for (unsigned i = 0; i < n_rec; i++) {
        uint8_t *r = out + 16 + (size_t)i * 12u;
        r[0] = T[i].sys; r[1] = T[i].res; r[2] = T[i].intscale; r[3] = 0; put64(r + 4, T[i].key);
    }
    put32(out + need - 4, fnv(out, need - 4));
    dirty = 0;
    return need;
}

int fe_gfx_parse(const uint8_t *in, size_t n)
{
    unsigned cnt;
    n_rec = 0; dirty = 0;
    if (!in || n < 20u || memcmp(in, "LGFX", 4) != 0) return -1;
    if (get16(in + 4) != 1u) return -2;
    cnt = get16(in + 6);
    if (cnt > FE_GFX_MAX_RECORDS || n != 16u + (size_t)cnt * 12u + 4u) return -3;
    if (fnv(in, n - 4) != get32(in + n - 4)) return -4;
    for (unsigned i = 0; i < cnt; i++) {
        const uint8_t *r = in + 16 + (size_t)i * 12u;
        struct fe_gfx g = { r[1], r[2] };
        uint64_t key = get64(r + 4);
        if (!valid(r[0], g) || find(r[0], key) >= 0) continue;     /* unsupported or duplicate: dropped */
        T[n_rec].sys = r[0]; T[n_rec].res = g.res; T[n_rec].intscale = g.intscale; T[n_rec].pad = 0; T[n_rec].key = key;
        n_rec++;
    }
    return 0;
}
