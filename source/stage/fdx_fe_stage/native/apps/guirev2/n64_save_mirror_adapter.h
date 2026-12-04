#ifndef LUAPORT_N64_SAVE_MIRROR_ADAPTER_H
#define LUAPORT_N64_SAVE_MIRROR_ADAPTER_H

/* LUAp0rt N64 frontend (Claude 2026-11-28, Milestone B) -- N64 adapter of the universal save service. NOT a separate N64
 * mirroring system: it feeds the N64 save of the game just played into the SAME two-slot core (save_mirror_core.c) that
 * GBA, SNES and PS1 use, exactly as psx_save_mirror_adapter.c does for PS1.
 *
 *   which game    the N64 consumer (R4) writes its save id -- e.g. NSME_635A2BFF (cartridge code + ROM checksum, the same
 *                 for every ROM byte order) -- into the launch block's 16 spare bytes at 0x340 (lpl_handoff.h,
 *                 NUL-terminated) once its save is prepared, and clears the first byte at every entry. The frontend also
 *                 clears it at Play. An id that is not 1..15 chars of [A-Za-z0-9_] + NUL = no backup (reported).
 *   source        /savedata0/n64/<id>.srm -- the save written (and read back) by the N64 consumer (n64_saves.c). Never
 *                 the .bak, never /temp0. Read-only here. A missing save = ABSENT, no write.
 *   identity      native id = <id>; universal id = "00000000" + FNV-1a 32 of the native id (16 hex)
 *   save check    exactly 296,960 B (the core's combined save: EEPROM 2 KiB + 4 controller paks 128 KiB + SRAM 32 KiB +
 *                 FlashRAM 128 KiB). A save whose bytes are all equal (never written by the game) is BLANK and REFUSED:
 *                 it never replaces a backup.
 *   mirror        saves/n64/<uid>/ and saves/n642/<uid>/, ONE member "save.srm", the same v2 manifest, .ok markers,
 *                 policy (systems bit 3), read-back verification and "never write the newest valid slot" rule. A save
 *                 equal to the newest USB generation is skipped by the core (SKIP_UNCHANGED, no write).
 *   when          only after a CLEAN N64 return and only when the operator policy enables system 3.
 * Recovery (USB -> console) is NOT done here: as for every system it is an explicit, separately authorized step. */

#include "save_storage.h"
#include "save_mirror_core.h"

#define LPN6A_SYSTEM        "n64"
#define LPN6A_SYSTEM_ID     3u            /* == the N64's launch system / frontend consumer index; core system_id; policy bit */
#define LPN6A_MEMBER        "save.srm"
#define LPN6A_SAVE_BYTES    296960u
#define LPN6A_ID_MAX        15u           /* lpl_handoff.h: 16 bytes incl. NUL */

/* save verdicts (luaport_n64_save_check) */
#define LPN6A_SAVE_OK       0
#define LPN6A_SAVE_SIZE     1             /* not exactly 296,960 B */
#define LPN6A_SAVE_BLANK    3             /* every byte equal: never written */

typedef struct {
    int id_ok;                            /* the handed-over id is 1..15 chars of [A-Za-z0-9_] + NUL */
    u32 absent, written, unchanged, refused, failed;
    char id[LPN6A_ID_MAX + 1];
} lpn6a_report_t;

int  luaport_n64_id_ok(const unsigned char *gid);          /* gid = 16 bytes at lpl + 0x340 */
int  luaport_n64_save_check(const unsigned char *s, u32 n);
/* At an N64 return: `clean` = the caller's clean-return test; `gid` = lpl + 0x340 (16 bytes). Only when clean, the operator
 * policy is read into *pol; only when it is valid and enables system 3 and the id is well-formed, the save is read
 * (read-only), checked and handed to lpmc_commit. Records: "N64 MIRROR POLICY" always; when ON, "N64 MIRROR SAVE" and
 * "N64 MIRROR RESULT". `buf` >= LPN6A_SAVE_BYTES. */
void luaport_n64_mirror_run(void *G, void *D, int clean, const unsigned char *gid, lpmp_policy_t *pol, u64 nonce,
                            unsigned char *buf, u32 cap, unsigned char *scratch, u32 scap, lpmc_result_t *res,
                            lpn6a_report_t *rep);

#endif
