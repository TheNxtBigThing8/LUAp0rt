/* LUAp0rt SNES -- adapters/snes/snes_rom.c  (see snes_rom.h) */
#include <stdio.h>
#include <stdlib.h>

#include "snes_rom.h"

#define ROM_MIN   0x8000u
#define ROM_MAX   (8u * 1024u * 1024u)
#define CHUNK     65536u

static unsigned pow2_ceil(unsigned v)
{
    unsigned p = ROM_MIN;
    while (p < v) p <<= 1;
    return p;
}

int snes_rom_read(const char *path, struct snes_rom_image *out)
{
    FILE *f; long end; unsigned len, cap, done; unsigned char *buf;
    unsigned h = 2166136261u;

    if (!path || !out) return SNES_ROM_EOPEN;
    out->data = 0; out->len = 0; out->cap = 0; out->fnv = 0;

    f = fopen(path, "rb");
    if (!f) return SNES_ROM_EOPEN;

    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return SNES_ROM_ESIZE; }
    end = ftell(f);
    if (end < (long)ROM_MIN || end > (long)(ROM_MAX + 0x200u)) { fclose(f); return SNES_ROM_ESIZE; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return SNES_ROM_ESIZE; }

    len = (unsigned)end;
    /* A 512-byte copier header, if present, is stripped by the core in place,
       so the expansion target is at most pow2(len). */
    cap = pow2_ceil(len);
    if (cap > ROM_MAX) cap = ROM_MAX;
    if (cap < len) cap = pow2_ceil(len);          /* header case: pow2(len) may exceed 8 MB by <= 0x200 */

    buf = (unsigned char *)malloc(cap);
    if (!buf) { fclose(f); return SNES_ROM_EALLOC; }

    done = 0;
    while (done < len) {
        unsigned want = len - done; size_t got;
        if (want > CHUNK) want = CHUNK;
        got = fread(buf + done, 1, want, f);
        if (got == 0) break;
        done += (unsigned)got;
    }
    fclose(f);
    if (done != len) return SNES_ROM_EREAD;

    for (done = 0; done < len; done++) { h ^= buf[done]; h *= 16777619u; }

    out->data = buf; out->len = len; out->cap = cap; out->fnv = h;
    return SNES_ROM_OK;
}
