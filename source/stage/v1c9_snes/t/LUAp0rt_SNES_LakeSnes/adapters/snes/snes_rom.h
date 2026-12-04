/* LUAp0rt SNES -- adapters/snes/snes_rom.h
 *
 * Reads a cartridge image from the console filesystem into consumer (arena)
 * memory, sized for the core's in-place power-of-two expansion. Uses only the
 * shim's FILE API (fopen/fseek/ftell/fread), i.e. the frozen generic runtime. */
#ifndef LUAPORT_SNES_ROM_H
#define LUAPORT_SNES_ROM_H

#define SNES_ROM_OK          0
#define SNES_ROM_EOPEN      -1   /* fopen failed                       */
#define SNES_ROM_ESIZE      -2   /* size unknown or outside limits     */
#define SNES_ROM_EALLOC     -3   /* arena refused the buffer           */
#define SNES_ROM_EREAD      -4   /* short read                         */

struct snes_rom_image {
    unsigned char *data;     /* arena buffer, writable, cap bytes      */
    unsigned       len;      /* bytes read from the file               */
    unsigned       cap;      /* power of two >= len, >= 32 KB, <= 8 MB */
    unsigned       fnv;      /* FNV-1a 32 of the file bytes            */
};

int snes_rom_read(const char *path, struct snes_rom_image *out);

#endif
