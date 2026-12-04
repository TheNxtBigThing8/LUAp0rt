/* LUAp0rt SNES -- adapters/snes/snes_core.c
 *
 * The only translation unit besides the other adapters that includes the core's
 * headers. Every call below is a public LakeSnes API (snes.h, cart.h); nothing
 * reaches into implementation files. */
#include <stdint.h>
#include <stdbool.h>

#include "snes.h"          /* core public API: snes_init/reset/runFrame/loadRom, ... */
#include "cart.h"          /* Cart fields for battery facts                            */
#include "ppu.h"           /* Ppu frame flags for the display geometry (read-only)     */
#include "snes_core.h"
#ifdef LUAPORT_SNES_SA1_ACTIVE
#include "sa1.h"           /* SNES-C1-A4 candidate: the SA-1 fail-closed latch (read-only) */
#endif

Snes *snes_core_init(void)
{
    Snes *s = snes_init();
    if (!s) return 0;
    snes_reset(s, true);
    /* B,G,R,X byte order: u32 little-endian reads back as 0x00RRGGBB, which is
       the PS5 framebuffer's colour layout with alpha to be OR'd in by the
       presenter. */
    snes_setPixelFormat(s, pixelFormatXRGB);
    return s;
}

void snes_core_free(Snes *s)
{
    if (s) snes_free(s);
}

void snes_core_reset(Snes *s, int hard)
{
    if (s) snes_reset(s, hard ? true : false);
}

int snes_core_load(Snes *s, unsigned char *buf, unsigned len)
{
    if (!s || !buf) return 0;
    return snes_loadRom(s, buf, (int)len) ? 1 : 0;
}

void snes_core_run_frame(Snes *s)
{
    snes_runFrame(s);
}

unsigned snes_core_frames(Snes *s)
{
    return s ? s->frames : 0u;
}

int snes_core_in_vblank(Snes *s)
{
    return (s && s->inVblank) ? 1 : 0;
}

void snes_core_get_pixels(Snes *s, unsigned char *dst)
{
    if (s && dst) snes_setPixels(s, dst);
}

int snes_core_is_pal(Snes *s)
{
    return (s && s->palTiming) ? 1 : 0;
}

void snes_core_force_ntsc(Snes *s)
{
    if (s) s->palTiming = false;
}

void snes_core_geometry(Snes *s, struct snes_core_geom *g)
{
    if (!g) return;
    g->width = 256u; g->height = 224u; g->interlaced = 0u; g->hires = 0u;
    if (!s || !s->ppu) return;
    if (s->ppu->pseudoHires || s->ppu->mode == 5 || s->ppu->mode == 6) { g->hires = 1u; g->width = 512u; }
    if (s->ppu->frameOverscan)  g->height = 239u;
    if (s->ppu->frameInterlace) g->interlaced = 1u;
}

unsigned snes_core_cart_type(Snes *s)
{
    return (s && s->cart) ? (unsigned)s->cart->type : 0u;
}

const char *snes_core_cart_type_name(Snes *s)
{
    switch (snes_core_cart_type(s)) {
    case 1u: return "LOROM";
    case 2u: return "HIROM";
    case 3u: return "EXHIROM";
    case 4u: return "SA1LOROM";   /* SNES-C1-A2 candidate (CART_TYPE_SA1LOROM) */
    case 5u: return "SUPERFX";    /* V1_C4 (CART_TYPE_GSU) */
    case 6u: return "CHIPLOROM";  /* V1_C4 (CART_TYPE_CHIP_LO: DSP / Cx4 / OBC1 / ST01x boards) */
    case 7u: return "CHIPHIROM";  /* V1_C4 (CART_TYPE_CHIP_HI) */
    default: break;
    }
    return "UNKNOWN";
}

void snes_core_cart_title(Snes *s, char *dst, unsigned cap)
{
    unsigned off, i, n = 0u;
    const unsigned char *rom;
    if (!dst || cap == 0u) return;
    dst[0] = '\0';
    if (!s || !s->cart || !s->cart->rom) return;
    switch (s->cart->type) {
    case 1: off = 0x7FC0u;   break;
    case 2: off = 0xFFC0u;   break;
    case 3: off = 0x40FFC0u; break;
    case 4: off = 0x7FC0u;   break;   /* SNES-C1-A2: SA-1 carts use the LoROM header */
    case 5: off = 0x7FC0u;   break;   /* V1_C4: Super FX boards use the LoROM header */
    case 6: off = 0x7FC0u;   break;   /* V1_C4: LoROM chip boards */
    case 7: off = 0xFFC0u;   break;   /* V1_C4: HiROM chip boards */
    default: return;
    }
    if (s->cart->romSize < off + 21u) return;
    rom = s->cart->rom + off;
    for (i = 0; i < 21u && n + 1u < cap; i++) {
        unsigned char c = rom[i];
        dst[n++] = (c >= 32u && c < 127u) ? (char)c : '?';
    }
    while (n > 0u && dst[n - 1u] == ' ') n--;
    dst[n] = '\0';
}

unsigned snes_core_rom_size(Snes *s)
{
    return (s && s->cart) ? s->cart->romSize : 0u;
}

unsigned snes_core_ram_size(Snes *s)
{
    return (s && s->cart) ? s->cart->ramSize : 0u;
}

int snes_core_battery_dirty(Snes *s)
{
    return (s && s->cart && s->cart->batteryDirty) ? 1 : 0;
}

void snes_core_battery_clear_dirty(Snes *s)
{
    if (s && s->cart) s->cart->batteryDirty = false;
}

const unsigned char *snes_core_rom_data(Snes *s)
{
    return (s && s->cart) ? s->cart->rom : 0;
}

int snes_core_battery_save(Snes *s, unsigned char *dst)
{
    if (!s || !dst) return 0;
    return snes_saveBattery(s, dst);
}

int snes_core_battery_load(Snes *s, unsigned char *src, unsigned n)
{
    if (!s || !src) return 0;
    return snes_loadBattery(s, src, (int)n) ? 1 : 0;
}

/* SNES-C1-A4 CANDIDATE ONLY: a read-only view of the SA-1 fail-closed latch
 * (sa1.c). Without the candidate activation define no SA-1 cartridge ever
 * executes (C0 policy refuses it), so there is nothing to report. */
int snes_core_failclosed(Snes *s, struct snes_core_failclosed *fc)
{
    if (fc) { fc->adr = 0u; fc->frame = 0u; fc->count = 0u; fc->group = "NONE"; fc->side = "-"; }
#ifdef LUAPORT_SNES_SA1_ACTIVE
    if (s && s->cart && s->cart->sa1 && s->cart->sa1->fcGroup != SA1_FC_NONE) {
        const Sa1 *x = s->cart->sa1;
        if (fc) {
            fc->adr   = x->fcAdr;
            fc->frame = x->fcFrame;
            fc->count = x->fcCount;
            fc->group = sa1_fcGroupName(x->fcGroup);
            fc->side  = (x->fcSide == SA1_SIDE_SCPU) ? "S-CPU" : "SA-1";
        }
        return 1;
    }
#endif
    (void)s;
    return 0;
}
