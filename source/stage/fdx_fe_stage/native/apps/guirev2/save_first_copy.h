/* LUAp0rt V1_C4 fix S4 (Claude Opus 5.5, 2026-11-30) -- FIRST-COPY USB backup of an EXISTING GBA or SNES save.
 *
 * The gap: the U1 (GBA) and S1 (SNES) backups run only when the session observer identifies the ONE save the game
 * changed, so a save the game never changes -- or one changed while the observer had no valid before-state -- never
 * reaches the USB drive. S4 closes it the way USB1 (PS1) and N64 R4 do:
 *   1  the consumer hands its save id over at launch-block offset 0x340 (lpl_handoff.h), and ONLY when the save on
 *      disk is one it restored and validated itself, or wrote itself in this session (V1_C4 S4 in the GBA and SNES
 *      consumers); a rejected or never-written save gets no id
 *   2  after a CLEAN return of that system, and only when the operator policy enables it (the same file, read only
 *      then; absent / invalid / system bit clear = OFF, nothing else is read), the save is read READ-ONLY and checked
 *      objectively (below); a save that fails any check is never handed to the core
 *   3  ONE call of the SAME two-slot core (save_mirror_core.c) with the SAME request the U1/S1 adapters build (system
 *      label, system id, universal id, member names), so the USB layout is the one they write: the core creates the
 *      mirror (the first copy), updates it, or skips it when the newest USB generation is identical, and it never
 *      writes the newest valid generation. Runs after the U1/S1 blocks, so a save they just backed up is skipped.
 * Checks:
 *   GBA   id "CCCC_HHHHHHHH" (the consumer's gs_id: game code, '_', the ROM FNV-1a 32 in upper-case hex)
 *         .hdr = a valid LGS1 header by the S1-fixed parser (gba_save_mirror_eligibility.c: one parser, one region
 *         table); its ROM FNV (@16) = the id's; .sav length = its region; its payload FNV (@20) = FNV-1a 32 of the .sav
 *         uid = FNV-1a 64 of the id (16 lower hex: the inventory's lpgi_derive_universal_id)
 *   SNES  id = 8 lower-case hex (snes_save.c: FNV-1a 32 of the ROM file); .srm length a power of two, 1 KiB..128 KiB
 *         uid = "00000000" + id (the S1 adapter's rule)
 *   both  not blank (every byte equal = an erased save, refused as the PS1 / N64 adapters refuse it)
 * GPL-2.0-or-later. */
#ifndef SAVE_FIRST_COPY_H
#define SAVE_FIRST_COPY_H
#include "luaport_launch.h"         /* struct lpl_block, LPL_SYS_*, LPL_SF_*, LPL_RF_* */
#include "save_storage.h"
#include "save_mirror_policy.h"
#include "save_mirror_core.h"
#include "gba_save_mirror_adapter.h"     /* LPGMA_*: the GBA request of the U1 adapter */
#include "snes_save_mirror_adapter.h"    /* LPSNA_*: the SNES request of the S1 adapter */

#define LPFC_OK          0
#define LPFC_E_ID        1   /* no save id handed over, or not the consumer's exact form */
#define LPFC_E_ABSENT    2   /* the save file does not exist (the game has not saved yet) */
#define LPFC_E_READ      3   /* a source read failed or did not fit its buffer */
#define LPFC_E_HEADER    4   /* GBA: the .hdr is missing or not a valid LGS1 header */
#define LPFC_E_ROM       5   /* GBA: the header's ROM FNV is not the one in the save id */
#define LPFC_E_SIZE      6   /* GBA: .sav length != the header's region; SNES: not a power of two 1 KiB..128 KiB */
#define LPFC_E_PAYLOAD   7   /* GBA: the header's payload FNV != the FNV of the .sav */
#define LPFC_E_BLANK     8   /* every byte equal: an erased save is never backed up */

/* gba_save_mirror_eligibility.c (V1_C4 S4): the S1-fixed LGS1 parser, exported. 0 = valid. */
int luaport_gba_lgs1_parse(const unsigned char *raw, unsigned int n, unsigned int *cls, unsigned int *region,
                           unsigned int *rom_fnv, unsigned int *pay_fnv);

/* Called on every return to the frontend; acts only on a return from a GBA or SNES game launched by this frontend
 * (ctx[2] == 1, ctx[0] = LPL_SYS_GBA == LPGMA_SYSTEM_ID or LPL_SYS_SNES == LPSNA_SYSTEM_ID), with main.c's clean-return
 * test. The save id is read from lpl + 0x340. sav / hdr receive the sources (hdr: GBA only); scratch / res are the
 * core's. Prints one "S4 FIRST COPY" line. */
void luaport_first_copy_run(void *G, void *D, const struct lpl_block *lpl, lpmp_policy_t *pol, u64 nonce,
                            unsigned char *sav, u32 sav_cap, unsigned char *hdr, u32 hdr_cap,
                            unsigned char *scratch, u32 scap, lpmc_result_t *res);

#endif
