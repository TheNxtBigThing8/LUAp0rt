#ifndef LUAPORT_PSX_SAVE_MIRROR_ADAPTER_H
#define LUAPORT_PSX_SAVE_MIRROR_ADAPTER_H

/* LUAp0rt USB1 (2026-11-27, EXPERIMENTAL) -- PS1 adapter of the universal save service. NOT a separate PS1 mirroring
 * system: it feeds the PS1 master cards of the game just played into the SAME two-slot core (save_mirror_core.c) that
 * GBA and SNES use.
 *
 *   which game    the PS1 consumer (USB1 build) writes its 9-char save id -- the disc serial, e.g. SLUS00067, or "D" +
 *                 8 hex for a disc without one -- into the launch block's spare bytes reserved0[2..11] (0x2C6..0x2CF,
 *                 NUL-terminated) once its cards are prepared, and clears reserved0[2] at every PS1 entry. Nothing
 *                 else writes those bytes. An id that is not exactly 9 alnum chars + NUL = no backup (reported).
 *   source        /savedata0/psx/<id>_1.mcd and <id>_2.mcd -- the MASTER cards written (and read back) by the PS1
 *                 consumer's psx_saves.c. Never /temp0 (working copies), never .bak / .orphan. Read-only here.
 *                 A missing master (card 2 normally has none: blank cards never become masters) = ABSENT, no write.
 *   identity      native id = "<id>_<n>" (11 chars); universal id = "00000000" + FNV-1a 32 of the native id (16 hex)
 *   card check    exactly 128 KiB; frame 0 starts "MC"; frame 0 and the 15 directory frames pass their XOR checksum
 *                 (byte 127 = XOR of bytes 0..126); at least one directory frame in state 0x51 (a save's first block).
 *                 A blank, truncated or malformed card is REFUSED: it never replaces a backup.
 *   mirror        saves/psx/<uid>/ and saves/psx2/<uid>/, ONE member "card.mcd", the same v2 manifest, .ok markers,
 *                 policy (systems bit 2), read-back verification and "never write the newest valid slot" rule. A card
 *                 equal to the newest USB generation is skipped by the core (SKIP_UNCHANGED, no write).
 *   when          only after a CLEAN PS1 return and only when the operator policy enables system 2. */

#include "save_storage.h"
#include "save_mirror_core.h"

#define LPPXA_SYSTEM        "psx"
#define LPPXA_SYSTEM_ID     2u            /* == the PS1's launch system / frontend consumer index; core system_id; policy bit */
#define LPPXA_MEMBER        "card.mcd"
#define LPPXA_CARD_BYTES    0x20000u      /* 128 KiB */
#define LPPXA_NID_LEN       11u           /* "<9-char id>_<1|2>" */

/* card verdicts (luaport_psx_card_check) */
#define LPPXA_CARD_OK       0
#define LPPXA_CARD_SIZE     1             /* not exactly 128 KiB */
#define LPPXA_CARD_FORMAT   2             /* frame 0 not "MC", or a header / directory frame fails its checksum */
#define LPPXA_CARD_BLANK    3             /* no save in the directory */

typedef struct {
    int id_ok;                                  /* the handed-over game id is 9 alnum chars + NUL */
    u32 absent, written, unchanged, refused, failed;   /* per card: no master, LPMC_OK, SKIP_UNCHANGED, read/check refused, core refused */
} lppxa_report_t;

int  luaport_psx_card_check(const unsigned char *card, u32 n);
/* At a PS1 return: `clean` = the caller's clean-return test; `gid` = &lpl->reserved0[2] (10 bytes). Only when clean, the
 * operator policy is read into *pol; only when it is valid and enables system 2 and the id is well-formed, the two master
 * cards are read (read-only), checked and handed to lpmc_commit. Records: "PS1 MIRROR POLICY" always; when ON, one
 * "PS1 MIRROR CARD" per card (with a valid id) and "PS1 MIRROR RESULT". `card` >= LPPXA_CARD_BYTES. */
void luaport_psx_mirror_run(void *G, void *D, int clean, const unsigned char *gid, lpmp_policy_t *pol, u64 nonce,
                            unsigned char *card, u32 cap, unsigned char *scratch, u32 scap, lpmc_result_t *res,
                            lppxa_report_t *rep);

#endif
