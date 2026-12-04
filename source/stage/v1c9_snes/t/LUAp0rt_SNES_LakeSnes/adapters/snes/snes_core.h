/* LUAp0rt SNES -- adapters/snes/snes_core.h
 *
 * The thin, type-clean wrapper between the LUAp0rt application and the LakeSnes
 * core. apps/snes/main.c includes THIS header and never a core header, so the
 * application sees an opaque core handle and scalars only. Everything that
 * touches the core's structs lives in the adapters/snes C files.
 *
 * The core (vendor/lakesnes, MIT, angelo_wf and contributors) knows nothing
 * about PS5, LUAp0rt, DualSense, paths or files; this layer keeps it that way. */
#ifndef LUAPORT_SNES_CORE_H
#define LUAPORT_SNES_CORE_H

typedef struct Snes Snes;          /* opaque here; defined by the core */

/* Output surface the core renders into: 512 x 480, 4 bytes per pixel, byte
 * order B,G,R,X (the core's XBGR output format). Rows are 2048 bytes. */
#define SNES_FB_W        512u
#define SNES_FB_H        480u
#define SNES_FB_STRIDE   2048u
#define SNES_FB_BYTES    (SNES_FB_STRIDE * SNES_FB_H)   /* 983,040 */

/* Cartridge limits the core enforces (snes_other.c): a ROM smaller than 32 KB
 * is refused and the in-place power-of-two expansion may not exceed 8 MB. */
#define SNES_ROM_MIN     0x8000u
#define SNES_ROM_MAX     (8u * 1024u * 1024u)

/* Battery RAM ceiling inside the core's Cart (cart.h ramStorage[0x20000]). */
#define SNES_BATTERY_MAX 0x20000u

/* snes_init() + a hard reset. NULL if any sub-allocation failed. Allocates
 * through malloc(), i.e. the LUAp0rt arena. */
Snes    *snes_core_init(void);
void     snes_core_free(Snes *s);
void     snes_core_reset(Snes *s, int hard);

/* Load a cartridge image the caller owns. The buffer MUST be writable and at
 * least the next power of two above len (the core expands in place). Returns
 * 1 on success. On success the core has been hard-reset. */
int      snes_core_load(Snes *s, unsigned char *buf, unsigned len);

/* One emulated frame. snes_runFrame() runs from the top of a frame to the START
 * of vertical blank and returns there, with the visible lines rendered; the
 * core's frame counter increments only when the raster wraps to line 0, which
 * happens at the beginning of the NEXT call. So after N calls the counter reads
 * N-1: a presentable frame is proven by "in vblank" (or, if a DMA skipped the
 * vblank, by the counter having moved), never by counter == 1. */
void     snes_core_run_frame(Snes *s);
unsigned snes_core_frames(Snes *s);          /* completed frames since reset */
int      snes_core_in_vblank(Snes *s);       /* 1 = visible lines rendered  */

/* Copy the finished frame into a SNES_FB_BYTES buffer (see layout above). */
void     snes_core_get_pixels(Snes *s, unsigned char *dst);

/* Region timing as detected from the header; the adapter may force NTSC. */
int      snes_core_is_pal(Snes *s);
void     snes_core_force_ntsc(Snes *s);

/* Display geometry of the frame just run: a read-only view of the flags the
 * core's PPU decides at vertical blank (ppu.h: frameOverscan, frameInterlace,
 * pseudoHires, mode). Read it right after snes_core_run_frame().
 *   width      256, or 512 when the frame is pseudo-hires or BG mode 5/6
 *   height     224, or 239 when the frame is an overscan frame
 *   interlaced 1 when the two buffer rows of each line hold the two fields
 *   hires      1 when width is 512
 * Buffer layout (ppu.c ppu_putPixels/ppu_handlePixel): rows are 2048 bytes;
 * line L of a 224-line frame occupies buffer rows 16+2L and 17+2L, of a
 * 239-line frame rows 2+2L and 3+2L (duplicates, or the two fields when
 * interlaced); each SNES pixel x occupies buffer pixels 2x (sub-screen) and
 * 2x+1 (main screen), identical unless hires. */
struct snes_core_geom { unsigned width, height, interlaced, hires; };
void snes_core_geometry(Snes *s, struct snes_core_geom *g);

/* Cartridge facts from the image the core already loaded and de-headered:
 * no file is re-read and no header is re-scored. type follows the core's
 * numbering (1 LoROM, 2 HiROM, 3 ExHiROM). The title is the 21-byte header
 * name, trailing spaces trimmed, non-printables replaced by '?'. */
unsigned    snes_core_cart_type(Snes *s);
const char *snes_core_cart_type_name(Snes *s);
void        snes_core_cart_title(Snes *s, char *dst, unsigned cap);

/* Cartridge facts for the save layer and the report. */
unsigned snes_core_rom_size(Snes *s);
unsigned snes_core_ram_size(Snes *s);        /* 0 = no battery RAM */
int      snes_core_battery_dirty(Snes *s);
void     snes_core_battery_clear_dirty(Snes *s);
const unsigned char *snes_core_rom_data(Snes *s);
int      snes_core_battery_save(Snes *s, unsigned char *dst);          /* bytes */
int      snes_core_battery_load(Snes *s, unsigned char *src, unsigned n); /* 1 ok */

/* SNES-C1-A4 (candidate): the SA-1 fail-closed latch, read after every
 * snes_core_run_frame(). Returns 1 when the running SA-1 cartridge made a
 * known-unsupported OPERATIONAL access since the last reset -- the core
 * latched the first one and kept the access itself harmless (open bus / no
 * effect); the consumer must end the session (status -724) WITHOUT the
 * boundary commit. Returns 0 otherwise, always for an ordinary cartridge.
 * group is the feature ("TIMER", "CC1-WIN", "XSIDE-R", ...), side "S-CPU" or
 * "SA-1", adr the register or the 24-bit bus address, frame the core frame
 * counter at the access, count every trigger since the reset (>= 1). */
struct snes_core_failclosed {
    unsigned    adr, frame, count;
    const char *group, *side;
};
int      snes_core_failclosed(Snes *s, struct snes_core_failclosed *fc);

#endif
