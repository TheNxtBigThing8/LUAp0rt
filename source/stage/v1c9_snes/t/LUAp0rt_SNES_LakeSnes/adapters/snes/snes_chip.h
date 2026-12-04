/* LUAp0rt SNES -- adapters/snes/snes_chip.h  (SNES-C0, LUAp0rt-new adapter)
 *
 * Enhancement-chip POLICY for the SNES consumer. Identification FACTS live in
 * the forked core (chip_detect.c); this layer decides what the consumer does
 * with them. apps/snes/main.c includes THIS header only -- like snes_core.h it
 * exposes no core type, so chip knowledge never reaches generic LUAp0rt.
 *
 * C0 baseline policy: no enhancement chip executes. Every recognized chip and
 * every unrecognized coprocessor configuration is REFUSED deterministically
 * BEFORE snes_core_load(); plain LoROM/HiROM/ExHiROM carts continue on the
 * existing, unchanged path. */
#ifndef LUAPORT_SNES_CHIP_H
#define LUAPORT_SNES_CHIP_H

/* Persistence classes (C0 CLASSIFICATION ONLY -- nothing is implemented).
 * SA-1 deliberately carries its own class: family-wide BW-RAM sizing is
 * TO BE VERIFIED IN C1 and is NOT assumed to fit any existing cap. */
#define SNES_CHIP_SAVE_ORDINARY        0u  /* header-declared SRAM, existing .srm path */
#define SNES_CHIP_SAVE_NONE            1u  /* no battery expected                      */
#define SNES_CHIP_SAVE_BWRAM_C1_VERIFY 2u  /* SA-1 BW-RAM class -- C1 must verify      */
#define SNES_CHIP_SAVE_SRAM_PLUS_RTC   3u  /* SRAM plus persistent RTC state           */
#define SNES_CHIP_SAVE_TBD             4u  /* unknown hardware -- not classified       */

struct snes_chip_view {
    unsigned    ident;      /* ($FFD6 << 8) | $FFD5 at the winning header     */
    unsigned    id;         /* core chip ordinal (log/debug value only)       */
    unsigned    unknown;    /* 1 = unrecognized coprocessor configuration     */
    unsigned    refuse;     /* 1 = do not hand this image to the core (C0)    */
    unsigned    headered;   /* 1 = 512-byte copier header detected            */
    unsigned    cart_type;  /* 1 LoROM / 2 HiROM / 3 ExHiROM (location-based) */
    unsigned    save_class; /* SNES_CHIP_SAVE_*                               */
    const char *name;       /* static display name ("SA-1", "UNKNOWN", ...)   */
};

/* Inspect a raw cartridge image (the snes_rom_read buffer, pre-load, never
 * modified). Returns 1 and fills *v; returns 0 only for a buffer the core
 * itself would refuse as too small (v is then zeroed with name "NONE"). */
int snes_chip_inspect(const unsigned char *buf, unsigned len, struct snes_chip_view *v);

/* Display name for a persistence class (report/evidence text). */
const char *snes_chip_save_name(unsigned save_class);

#endif
