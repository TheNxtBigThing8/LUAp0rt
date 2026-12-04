/* N64 CONSOLE (EXPERIMENTAL, Claude 2026-11-27) -- per-game cartridge saves on LUAp0rt's savedata service.
 * The core keeps every save medium in ONE block (retro_get_memory_data(RETRO_MEMORY_SAVE_RAM): EEPROM 2 KB, four
 * controller paks 4 x 32 KB, SRAM 32 KB, FlashRAM 128 KB = 296,960 B; libretro/libretro_memory.h). Rules, as the
 * hardware-tested PS1 cards (experimental/zoom1/psx_direct/psx_saves.c):
 *   master   /savedata0/n64/<id>.srm       written only inside a plat_savedata write window
 *   recovery /savedata0/n64/<id>.srm.bak   the previous master, written before a master is replaced
 *   - at start an existing master of the right size is copied over the block: the master is the authority;
 *   - settled = differs from what was last restored/persisted AND unchanged since the previous check (main.c checks
 *     every N64_SETTLE_FRAMES), so a save being written is never copied half-done;
 *   - a master is CREATED only when the block differs from the session's own starting state (the core formats the
 *     paks with random serials every boot, so an untouched block never becomes a master); an existing master is
 *     always updated when the block changes;
 *   - persist = old master -> .bak, new master, read back and compared. At exit: once more if changed.
 * <id> = the cartridge's 4-character game code + "_" + header CRC1 (e.g. NSME_635A2BFF), from the header normalised to
 * big-endian (.z64/.v64/.n64), so two games never share a save. GPL-2.0-or-later. */
#include "core.h"
#include "shim.h"
#include "savedata.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "n64_saves.h"

#ifndef N64_SAVE_DIR
#define N64_SAVE_DIR "/savedata0/n64"
#endif

static unsigned char *blk, *last, *chk;
static size_t blk_n;
static char id_[24], master_[96], bak_[100];
static int has_master;
int n64s_persist_count, n64s_persist_fail;

static unsigned char hdr_byte(const unsigned char *rom, unsigned i)
{
    unsigned w = 0x80371240u, fmt = ((unsigned)rom[0] << 24) | ((unsigned)rom[1] << 16) | ((unsigned)rom[2] << 8) | rom[3];
    if (fmt == 0x37804012u) return rom[i ^ 1u];        /* .v64: byte-swapped halfwords */
    if (fmt == 0x40123780u) return rom[i ^ 3u];        /* .n64: little-endian words */
    (void)w; return rom[i];                            /* .z64: native big-endian */
}

void n64s_make_id(const unsigned char *rom, size_t n, char *out, size_t cap)
{
    char code[5]; unsigned crc = 0; int ok = n >= 0x40;
    for (unsigned i = 0; i < 4; i++) {
        unsigned char c = ok ? hdr_byte(rom, 0x3Bu + i) : 0;
        code[i] = ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) ? (char)c : '_';
    }
    code[4] = 0;
    for (unsigned i = 0; ok && i < 4; i++) crc = (crc << 8) | hdr_byte(rom, 0x10u + i);
    snprintf(out, cap, "%s_%08X", code, crc);
}

static long read_all(const char *p, unsigned char *dst, size_t cap)
{
    FILE *f = fopen(p, "rb"); long n;
    if (!f) return -1;
    n = (long)fread(dst, 1, cap, f); fclose(f); return n;
}
static int write_all(const char *p, const unsigned char *src, size_t n)
{
    FILE *f = fopen(p, "wb"); size_t w;
    if (!f) return -1;
    w = fwrite(src, 1, n, f); fclose(f);
    return w == n ? 0 : -1;
}

int n64s_prepare(const char *id, unsigned char *block, size_t n)
{
    long r;
    blk = block; blk_n = n;
    snprintf(id_, sizeof id_, "%s", id);
    snprintf(master_, sizeof master_, "%s/%s.srm", N64_SAVE_DIR, id_);
    snprintf(bak_, sizeof bak_, "%s/%s.srm.bak", N64_SAVE_DIR, id_);
    last = (unsigned char *)malloc(n); chk = (unsigned char *)malloc(n);
    if (!blk || !n || !last || !chk) return -1;
    r = read_all(master_, chk, n);
    if (r == (long)n) { memcpy(blk, chk, n); has_master = 1; printf("n64-save: %s restored (%ld B)\n", master_, r); }
    else { has_master = 0; printf("n64-save: no master %s (%ld) -- the core's formatted block stands\n", master_, r); }
    memcpy(last, blk, n); memcpy(chk, blk, n);
    return 0;
}

int n64s_settled(void)
{
    int changed, stable;
    if (!blk) return 0;
    changed = memcmp(blk, last, blk_n) != 0;
    stable = memcmp(blk, chk, blk_n) == 0;
    memcpy(chk, blk, blk_n);
    return changed && stable;
}

int n64s_persist(const char *why)
{
    long r;
    if (!blk || !memcmp(blk, last, blk_n)) return 0;        /* nothing changed since the last restore/persist */
    if (plat_savedata_begin_write() != PLAT_SD_OK) { n64s_persist_fail++; printf("n64-save: %s: write window refused\n", why); return -1; }
    (void)plat_savedata_mkdir(N64_SAVE_DIR);
    if (has_master && read_all(master_, chk, blk_n) == (long)blk_n) (void)write_all(bak_, chk, blk_n);
    if (write_all(master_, blk, blk_n) != 0) { (void)plat_savedata_end_write(); n64s_persist_fail++; printf("n64-save: %s: write %s FAILED\n", why, master_); return -1; }
    (void)plat_savedata_end_write();
    r = read_all(master_, chk, blk_n);
    if (r != (long)blk_n || memcmp(chk, blk, blk_n)) { n64s_persist_fail++; printf("n64-save: %s: read-back of %s DIFFERS (%ld)\n", why, master_, r); return -1; }
    memcpy(last, blk, blk_n); memcpy(chk, blk, blk_n); has_master = 1; n64s_persist_count++;
    printf("n64-save: %s: %s written and read back (%lu B)\n", why, master_, (unsigned long)blk_n);
    return 1;
}
