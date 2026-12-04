/* LUAp0rt PS1 consumer (EXPERIMENTAL) -- per-game memory cards on LUAp0rt's savedata service.
 *
 *   master (authoritative): /savedata0/psx/<id>_1.mcd, <id>_2.mcd     (written only inside a plat_savedata write window)
 *   working copy          : /temp0/luaport_psx/<id>_1.mcd, <id>_2.mcd  (what the core reads and writes while the game runs;
 *                                                                        the core's SaveMcd writes every card change to it
 *                                                                        at once: fopen r+b, fseek, fwrite, fclose)
 *   recovery copy         : /savedata0/psx/<id>_N.mcd.bak     (the previous master, written before a master is replaced)
 *   orphan copy           : /savedata0/psx/<id>_N.mcd.orphan  (a working copy that differed from the master at start)
 *
 * <id> is the disc's serial from CheckCdrom (for example SLUS00594: 4 letters + 5 digits, upper case); a disc without a
 * unique serial (CheckCdrom's shared fallback SLUS99999, or a boot-file name such as PSXEXE) gets "D" + the FNV-1a of its
 * file name, so unrelated discs never share a card. Rules:
 *   - at start the master, when it exists, is copied over the working copy: the master is the authority. A working copy
 *     that differs from it (progress of a run that ended before its card settled) is NOT thrown away: it is kept as
 *     <id>_N.mcd.orphan inside a write window first, so nothing is lost silently;
 *   - with no master, an existing working copy is kept (progress that never reached the master) and persisted once
 *     settled; but a master is only ever CREATED for a card that holds a save (a directory frame in state 0x51..0x53),
 *     so the blank cards the core formats for every game never become masters. An existing master is always updated
 *     (deleting saves in a game's card manager is a real change; .bak keeps the previous master);
 *   - settled = differs from what was last restored/persisted AND unchanged since the previous check (one check every
 *     PSX_SETTLE_FRAMES in main.c), so a save still being written is never copied half-done;
 *   - persist = old master -> .bak first, then the new master, then read back and compared. At exit, every changed card.
 * UNVERIFIED ON HARDWARE. Offline: tools/psx_saves_hosttest.c runs this file unchanged against stubs. */
#include "core.h"
#include "shim.h"
#include "savedata.h"
#include <stdio.h>
#include <string.h>
#include "psx_saves.h"

#define CARD_BYTES (128u * 1024u)
#ifndef WORK_DIR                /* the host test points both at a scratch directory; the console build uses these */
#define WORK_DIR   "/temp0/luaport_psx"
#endif
#ifndef SAVE_DIR
#define SAVE_DIR   "/savedata0/psx"
#endif

static char id_[24];
static char work_[2][96], master_[2][96];
static u32  sum_[2];          /* FNV of the bytes last restored or persisted, per card (0 = nothing persisted yet) */
static u32  seen_[2];         /* FNV of the working copy at the previous settle check (0 = no file)               */
static int  has_master_[2];
static int  ready_;
static unsigned char buf_[CARD_BYTES];
int psxs_persist_count, psxs_persist_fail;

static u32 fnv(const unsigned char *p, u32 n) { u32 h = 0x811C9DC5u; while (n--) { h ^= *p++; h *= 0x01000193u; } return h; }

static long read_all(const char *path, unsigned char *dst, u32 cap)
{
    FILE *f = fopen(path, "rb"); long n;
    if (!f) return -1;
    n = (long)fread(dst, 1, cap, f); fclose(f); return n;
}

static int write_all(const char *path, const unsigned char *src, u32 n)
{
    FILE *f = fopen(path, "wb"); size_t w;
    if (!f) return -1;
    w = fwrite(src, 1, n, f); fclose(f);
    return w == n ? 0 : -1;
}

/* 1 = the card's directory (frames 1..15 of block 0) has a block in use: 0x51 first, 0x52 middle, 0x53 last link */
static int card_has_save(const unsigned char *p)
{
    for (int i = 1; i < 16; i++) { unsigned s = p[i * 128]; if (s == 0x51u || s == 0x52u || s == 0x53u) return 1; }
    return 0;
}

/* FNV of a working card, 0 when it is missing or not exactly one card long; *saves = card_has_save */
static u32 card_state(int c, int *saves)
{
    *saves = 0;
    if (read_all(work_[c], buf_, CARD_BYTES) != (long)CARD_BYTES) return 0u;
    *saves = card_has_save(buf_);
    return fnv(buf_, CARD_BYTES);
}

/* A real disc serial has the shape 4 letters + 5 digits (SLUS00594, SCES00344, SLPS01234). CheckCdrom also produces
 * names that are NOT unique: SLUS99999 (its fallback for a disc it cannot name) and the boot file's letters when that is
 * not a serial (PSXEXE for every disc booting PSX.EXE). Using those would let unrelated discs share one memory card. */
static int real_serial(const char *s)
{
    for (int i = 0; i < 4; i++) if (!(s[i] >= 'A' && s[i] <= 'Z')) return 0;
    for (int i = 4; i < 9; i++) if (!(s[i] >= '0' && s[i] <= '9')) return 0;
    return s[9] == 0 && strcmp(s, "SLUS99999") != 0;
}

void psxs_make_id(const char *disc_id, const char *disc_path, char *out, unsigned cap)
{
    unsigned n = 0;
    for (const char *p = disc_id; p && *p && n + 1 < cap && n < 16; p++) {
        char ch = *p;
        if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
        if ((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')) out[n++] = ch;
    }
    out[n < cap ? n : 0] = 0;
    if (cap < 10 || !real_serial(out)) {          /* no unique serial: hash the file name (not the path: a moved disc keeps its card) */
        const char *b = disc_path, *q;
        for (q = disc_path; *q; q++) if (*q == '/') b = q + 1;
        snprintf(out, cap, "D%08x", (unsigned)fnv((const unsigned char *)b, (u32)strlen(b)));
        return;
    }
    out[n] = 0;
}

int psxs_prepare(const char *id)
{
    static unsigned char wk[CARD_BYTES];
    snprintf(id_, sizeof id_, "%s", id);
    (void)plat_savedata_mkdir(WORK_DIR);          /* may fail harmlessly when it exists; /temp0 is not savedata */
    for (int c = 0; c < 2; c++) {
        long n, w;
        snprintf(work_[c], sizeof work_[c], "%s/%s_%d.mcd", WORK_DIR, id_, c + 1);
        snprintf(master_[c], sizeof master_[c], "%s/%s_%d.mcd", SAVE_DIR, id_, c + 1);
        has_master_[c] = 0;
        n = read_all(master_[c], buf_, CARD_BYTES);
        w = read_all(work_[c], wk, CARD_BYTES);
        if (n == (long)CARD_BYTES) {              /* the master wins */
            u32 hm = fnv(buf_, CARD_BYTES);
            if (w == (long)CARD_BYTES && fnv(wk, CARD_BYTES) != hm) {
                char orphan[104];                 /* never lose a divergent working copy silently */
                snprintf(orphan, sizeof orphan, "%s.orphan", master_[c]);
                if (plat_savedata_begin_write() == PLAT_SD_OK) {
                    int ok = write_all(orphan, wk, CARD_BYTES) == 0;
                    (void)plat_savedata_end_write();
                    printf("psx-save: card %d: working copy differed from the master -- %s %s\n", c + 1,
                           ok ? "kept as" : "COULD NOT be kept as", orphan);
                } else printf("psx-save: card %d: working copy differed from the master; write window refused, orphan not kept\n", c + 1);
            }
            if (write_all(work_[c], buf_, CARD_BYTES) != 0) { printf("psx-save: card %d: working copy %s NOT writable\n", c + 1, work_[c]); return -1; }
            sum_[c] = seen_[c] = hm; has_master_[c] = 1;
            printf("psx-save: card %d restored from %s (fnv 0x%08x)\n", c + 1, master_[c], (unsigned)hm);
        } else {
            int kept = (w == (long)CARD_BYTES);
            sum_[c] = 0u;                         /* nothing persisted yet: a kept copy that holds a save persists when settled */
            seen_[c] = kept ? fnv(wk, CARD_BYTES) : 0u;
            printf("psx-save: card %d: no master%s\n", c + 1, !kept ? "; the core formats a new card" :
                   card_has_save(wk) ? "; keeping an unpersisted working copy that holds a save" : "; the working copy holds no save");
        }
    }
    ready_ = 1;
    return 0;
}

const char *psxs_card_path(int card) { return work_[card ? 1 : 0]; }

int psxs_settled(void)
{
    int differs = 0, moving = 0;
    if (!ready_) return 0;
    for (int c = 0; c < 2; c++) {
        int sv;
        u32 h = card_state(c, &sv);
        if (h && h != sum_[c] && (has_master_[c] || sv)) differs = 1;
        if (h != seen_[c]) moving = 1;
        seen_[c] = h;
    }
    return differs && !moving;
}

int psxs_persist(const char *why)
{
    int wrote = 0;
    if (!ready_) return 0;
    for (int c = 0; c < 2; c++) {
        long n = read_all(work_[c], buf_, CARD_BYTES);
        u32 h;
        if (n != (long)CARD_BYTES) continue;      /* card never created (game did not use this slot) */
        h = fnv(buf_, CARD_BYTES);
        if (h == sum_[c]) continue;               /* unchanged since restore / last persist */
        if (!has_master_[c] && !card_has_save(buf_)) continue;   /* never create a master for a card without a save */
        if (plat_savedata_begin_write() != PLAT_SD_OK) { psxs_persist_fail++; printf("psx-save: %s: write window refused\n", why); return -1; }
        (void)plat_savedata_mkdir(SAVE_DIR);
        {
            static unsigned char old[CARD_BYTES];
            char bak[104];
            if (read_all(master_[c], old, CARD_BYTES) == (long)CARD_BYTES) {
                snprintf(bak, sizeof bak, "%s.bak", master_[c]);
                (void)write_all(bak, old, CARD_BYTES);
            }
        }
        if (write_all(master_[c], buf_, CARD_BYTES) == 0 && read_all(master_[c], buf_ + 0, CARD_BYTES) == (long)CARD_BYTES && fnv(buf_, CARD_BYTES) == h) {
            sum_[c] = h; has_master_[c] = 1; wrote++; psxs_persist_count++;
            printf("psx-save: %s: card %d persisted to %s (fnv 0x%08x)\n", why, c + 1, master_[c], (unsigned)h);
        } else {
            psxs_persist_fail++;
            printf("psx-save: %s: card %d WRITE OR READ-BACK FAILED (%s); the previous master is in .bak\n", why, c + 1, master_[c]);
        }
        (void)plat_savedata_end_write();
    }
    return wrote;
}
