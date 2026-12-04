/* N64 CONSOLE (EXPERIMENTAL, Claude 2026-11-27) -- features LUAp0rt does not carry, cut at link time.
 * The parallel-n64 objects are linked from an archive (libpn64.a), so defining these symbols here keeps the archive
 * members that would provide them out of the image. Each body returns exactly what the real function returns for a
 * plain cartridge ROM, so cartridge behaviour is unchanged:
 *   Aleck64 arcade sets in zip/7z (libretro/aleck64_mame.c, which pulls the 7z/zip readers):
 *     archive_kind -> A64_ARCHIVE_NONE, load_archive -> 0 ("not an archive"), identify_rom -> 0 ("not an Aleck64 rom")
 *   64DD IPL font (mupen64plus-core/src/device/dd/dd_ipl_hle_font*.c, 126 KB of glyph data): 64DD is not supported;
 *     the Latin fill reports "no table yet" (0), as before the drive library is present. */
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include "device/aleck64/aleck64.h"
#include "device/dd/dd_ipl_hle_font.h"

int aleck64_archive_kind(const uint8_t *head, size_t len) { (void)head; (void)len; return A64_ARCHIVE_NONE; }
int aleck64_load_archive(const uint8_t *data, size_t size, const char *prefer, uint8_t **out, size_t *out_size)
{ (void)data; (void)size; (void)prefer; (void)out; (void)out_size; return 0; }
int aleck64_load_archive_file(struct RFILE *fp, uint64_t size, int kind, const char *prefer, uint8_t **out, size_t *out_size)
{ (void)fp; (void)size; (void)kind; (void)prefer; (void)out; (void)out_size; return -1; }
void aleck64_apply_dips(void) { }
int aleck64_identify_rom(const uint8_t *rom, size_t size) { (void)rom; (void)size; return 0; }

void dd_ipl_hle_font_build(uint32_t *font, size_t words) { (void)font; (void)words; }
int dd_ipl_hle_font_latin(uint32_t *font, size_t words, const uint32_t *dram, size_t dram_size)
{ (void)font; (void)words; (void)dram; (void)dram_size; return 0; }

/* The pure interpreter (pure_interp.c, 39 KB) is not carried: the glue selects the cached interpreter, whose only link
 * to pure_interp.o is r4300_core.c's emulation-mode switch. g_mi_window_active is written only by pure_interp.c (set
 * and cleared around its MI window); under the cached interpreter it stays 0, as here. If the pure interpreter is ever
 * selected, the CPU is stopped with a log line instead of running wrongly. */
#include "device/r4300/r4300_core.h"
int g_mi_window_active;
void run_pure_interpreter(struct r4300_core *r4300)
{
    printf("N64 CUT: the pure interpreter is not carried -- select the cached interpreter; CPU stopped\n");
    r4300->stop = 1;
}
