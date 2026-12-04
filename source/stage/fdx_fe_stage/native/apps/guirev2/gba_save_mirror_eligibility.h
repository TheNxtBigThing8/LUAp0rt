#ifndef LUAPORT_GBA_SAVE_MIRROR_ELIGIBILITY_H
#define LUAPORT_GBA_SAVE_MIRROR_ELIGIBILITY_H

/* LUAp0rt Phase 3C0 GBA adapter for the universal read-only USB mirror
 * eligibility gate.
 *
 * Role: build the system-neutral `luaport_save_mirror_eligibility_input_t`
 * from Phase 3B0 LIVE + Phase 3B1 PERSIST observations and from a
 * bounded re-read of the identified cartridge's /savedata0/gba/*.{sav,hdr}
 * pair, probe the USB mirror path for conflicts, call the universal
 * evaluator, and emit the `SAVE MIRROR ELIGIBILITY:` UDP banner.
 *
 * The thin adapter carries ALL system-specific knowledge:
 *   - GBA-ID (13 chars) -> universal_id derivation re-uses Phase-1.
 *   - /savedata0/gba/<gba_id>.{sav,hdr} revalidation path (re-runs the
 *     Phase-1 inventory into a bounded BSS buffer, then extracts the
 *     matching row for identity-stable re-read).
 *   - /luaport_usb/saves/gba/<universal_id>/battery.{sav,hdr} conflict
 *     probe path via `luaport_save_exists` (RO).
 *   - Banner labels ("sav_bytes", "sav_fnv", "hdr_bytes", "hdr_fnv") that
 *     match the pinned GBA save stack's filenames.
 *
 * Writes NO real GBA saves, touches NO `/savedata0/gba/*`, never calls
 * `plat_savedata_begin_write()`, never opens `/luaport_usb/saves/gba/*`
 * for write.
 */

#include "gba_save_inventory.h"
#include "gba_save_session_live.h"
#include "save_session_persist.h"
#include "save_mirror_eligibility.h"

#define LPGSME_SYSTEM_ID_GBA 0u

typedef struct {
    /* One place to accumulate the raw revalidation + mirror-probe
     * numbers the adapter captures. The universal evaluator result is
     * embedded as `eligibility`. */
    luaport_save_mirror_eligibility_t eligibility;

    /* Revalidation evidence (/savedata0/gba/<native_id>.{sav,hdr}) */
    int           revalidate_primary_ok;
    unsigned int  revalidate_primary_bytes;
    unsigned int  revalidate_primary_fnv32;
    int           revalidate_companion_ok;
    unsigned int  revalidate_companion_fnv32;

    /* USB mirror probe (/luaport_usb/saves/gba/<universal_id>/battery.{sav,hdr}) */
    int           mirror_probe_ok;
    int           mirror_primary_exists;
    unsigned int  mirror_primary_bytes;
    int           mirror_companion_exists;
    unsigned int  mirror_companion_bytes;

    /* FIX1: deep LGS1 companion verification */
    int           hdr_deep_attempted;
    int           hdr_slurp_ok;
    unsigned int  hdr_slurp_bytes;
    int           hdr_parse_rc;
    int           hdr_parse_valid;
    unsigned int  hdr_cls;
    unsigned int  hdr_region;
    unsigned int  hdr_declared;
    unsigned int  hdr_rom_fnv;
    unsigned int  hdr_pay_fnv;
    int           hdr_length_match;
    int           hdr_checksum_match;
} luaport_gba_save_mirror_eligibility_t;

/* Run the full read-only eligibility gate for a just-returned GBA
 * session. The caller supplies the Phase-1 after-inventory (reused as
 * the live Phase-1 snapshot), Phase 3B0 live record, Phase 3B1 persist
 * record, and the launched cartridge's identity. The adapter re-runs
 * Phase-1 once (into a BSS scratch inventory) to revalidate the
 * identified row, probes the USB mirror RO, invokes the universal
 * evaluator, and fills `out`. `scratch` is used by the inner Phase-1
 * re-read; at least `LUAPORT_SAVE_SCRATCH_MIN` bytes required. */
int luaport_gba_save_mirror_eligibility_run(
    void *G, void *D,
    /* launched cartridge */
    const char *expected_native_id,       /* 13-char GBA-ID, NUL-pad to 16 */
    const char *expected_universal_id,    /* 16-char lower-hex, no NUL */
    /* observations */
    const luaport_gba_save_session_live_t         *live,
    const luaport_save_session_persist_observe_t  *persist,
    const luaport_gba_save_inventory_t            *after_inv,
    /* revalidation scratch */
    unsigned char *scratch, unsigned int scratch_bytes,
    /* out */
    luaport_gba_save_mirror_eligibility_t *out);

#endif /* LUAPORT_GBA_SAVE_MIRROR_ELIGIBILITY_H */
