/* LUAp0rt Phase 3C0 universal read-only USB mirror eligibility gate.
 * See save_mirror_eligibility.h for the full policy contract.
 *
 * SYSTEM-NEUTRAL. The regression gate
 *   tools/save_mirror_eligibility_regress.py
 * grep-asserts that this translation unit contains no gba/snes/psx/
 * ps1/dreamcast/sega/genesis/nes/n64 literals (outside the header's
 * own prelude comment about being system-neutral).
 *
 * PURE RAM. No syscalls, no file I/O, no allocations. The caller
 * supplies every fact needed to evaluate the policy.
 */

#include "save_mirror_eligibility.h"

/* We use integer-valued LPSSP_* constants without pulling in their
 * header to keep this module system-neutral. The adapter passes them
 * through unmodified. */
#define LPSSP_OBS_OK                 0
#define LPSSP_OBS_UNAVAILABLE       -2
#define LPSSP_OBS_NOT_FOUND         -3
#define LPSSP_OBS_FORMAT_INVALID    -4
#define LPSSP_OBS_HEADER_CORRUPT    -5
#define LPSSP_OBS_BODY_CORRUPT      -6
#define LPSSP_OBS_STALE             -7

#define LPSSP_V_OBSERVED_UNCHANGED    4
#define LPSSP_V_OBSERVED_IDENTIFIED   5
#define LPSSP_V_OBSERVED_INCONCLUSIVE 6
#define LPSSP_V_PERSIST_STALE         3
#define LPSSP_V_PERSIST_INVALID       2
#define LPSSP_V_UNAVAILABLE           1

#define LPSSP_C_UNCHANGED             1
#define LPSSP_C_CHANGED_SAV_ONLY      2
#define LPSSP_C_CHANGED_HDR_ONLY      3
#define LPSSP_C_CHANGED_BOTH          4
#define LPSSP_C_NEW                   5
#define LPSSP_C_REMOVED               6

/* ---- small helpers (pure RAM) --------------------------------------- */
static void lpsme_mem_zero(void *p, unsigned int n)
{
    unsigned char *b = (unsigned char *)p;
    for (unsigned int i = 0; i < n; i++) b[i] = 0;
}
static int lpsme_id_eq16(const char *a, const char *b)
{
    for (unsigned int i = 0; i < 16u; i++) if (a[i] != b[i]) return 0;
    return 1;
}
static void lpsme_id_copy16(char *dst, const char *src)
{
    for (unsigned int i = 0; i < 16u; i++) dst[i] = src[i];
}

static int lpsme_fill_refusal(luaport_save_mirror_eligibility_t *out, int reason)
{
    out->verdict = LPSME_V_REFUSED;
    out->reason  = reason;
    out->mirror_write_enabled = 0;
    return (out->status = LPSME_S_OK);
}
static int lpsme_fill_unavailable(luaport_save_mirror_eligibility_t *out, int reason)
{
    out->verdict = LPSME_V_UNAVAILABLE;
    out->reason  = reason;
    out->mirror_write_enabled = 0;
    return (out->status = LPSME_S_OK);
}

/* =====================================================================
 *                           POLICY EVALUATOR
 * ===================================================================== */
int luaport_save_mirror_eligibility_evaluate(
    const luaport_save_mirror_eligibility_input_t *in,
    luaport_save_mirror_eligibility_t *out)
{
    if (!out) return LPSME_S_INPUT;
    lpsme_mem_zero(out, sizeof(*out));
    out->verdict = LPSME_V_UNKNOWN;
    out->reason  = LPSME_R_INPUT;
    out->mirror_write_enabled = 0;
    if (!in) return (out->status = LPSME_S_INPUT);

    /* Mirror a few fields eagerly so a REFUSE banner always carries
     * enough context to diagnose which precondition failed. */
    out->system_id          = in->system_id;
    out->session_match      = in->persist_session_match;
    out->snapshot_valid     = in->persist_snapshot_valid;
    out->source_pair_valid  = 0;
    out->changed_rows       = in->persist_changed_count;
    out->ambiguous_rows     = in->persist_ambiguous;
    lpsme_id_copy16(out->selected_native_id,    in->persist_identified_native_id);
    lpsme_id_copy16(out->selected_universal_id, in->persist_identified_universal_id);
    out->sav_bytes       = in->after_primary_bytes;
    out->sav_fnv32       = in->after_primary_fnv32;
    out->hdr_present     = in->after_companion_present;
    out->hdr_bytes       = in->revalidate_companion_bytes;      /* companion bytes aren't in Phase-1; expose revalidation's value */
    out->hdr_fnv32       = in->after_companion_fnv32;
    out->mirror_sav_exists = in->mirror_primary_exists;
    out->mirror_hdr_exists = in->mirror_companion_exists;
    out->revalidate_ok_primary   = in->revalidate_primary_ok;
    out->revalidate_ok_companion = in->revalidate_companion_ok;
    /* FIX1: mirror deep-verify fields so a REFUSE banner always carries
     * the measured + embedded values that caused the refusal. */
    out->header_parse_valid       = in->hdr_parse_valid;
    out->payload_length_match     = in->hdr_payload_length_match;
    out->payload_checksum_match   = in->hdr_payload_checksum_match;
    out->hdr_measured_sav_fnv32   = in->hdr_measured_sav_fnv32;
    out->hdr_embedded_pay_fnv32   = in->hdr_embedded_pay_fnv32;
    out->hdr_embedded_region      = in->hdr_embedded_region;
    out->hdr_class                = in->hdr_class;
    /* FIX1: the companion byte count the adapter actually measured
     * replaces the old unreliable revalidate_companion_bytes value. */
    out->hdr_bytes                = in->hdr_bytes;
    /* Phase 3C1: mirror ROM identity fields so the banner carries them. */
    out->rom_identity_match       = in->rom_identity_match;
    out->expected_rom_fnv32       = in->expected_rom_fnv32;
    out->observed_rom_fnv32       = in->observed_rom_fnv32;

    /* --------- gate 1: Phase 3B1 persist layer available --------- */
    if (in->persist_status == LPSSP_OBS_UNAVAILABLE ||
        in->persist_status == LPSSP_OBS_NOT_FOUND) {
        return lpsme_fill_unavailable(out, LPSME_R_PERSIST_UNAVAILABLE);
    }
    if (in->persist_status == LPSSP_OBS_FORMAT_INVALID ||
        in->persist_status == LPSSP_OBS_HEADER_CORRUPT ||
        in->persist_status == LPSSP_OBS_BODY_CORRUPT) {
        return lpsme_fill_refusal(out, LPSME_R_PERSIST_INVALID);
    }
    if (in->persist_status == LPSSP_OBS_STALE) {
        return lpsme_fill_refusal(out, LPSME_R_PERSIST_STALE);
    }
    if (in->persist_status != LPSSP_OBS_OK) {
        return lpsme_fill_refusal(out, LPSME_R_PERSIST_INVALID);
    }
    if (!in->persist_session_match) {
        return lpsme_fill_refusal(out, LPSME_R_SESSION_MISMATCH);
    }
    if (!in->persist_snapshot_valid) {
        return lpsme_fill_refusal(out, LPSME_R_SNAPSHOT_INVALID);
    }

    /* --------- gate 2: Phase 3B0 LIVE observer --------- */
    if (!in->live_observation_complete) {
        return lpsme_fill_refusal(out, LPSME_R_LIVE_INCOMPLETE);
    }
    if (!in->live_digest_changed) {
        /* Unchanged sessions are NOT eligible for a mirror -- there is
         * nothing to mirror. This is a REFUSED, not an UNAVAILABLE,
         * because the observer worked. */
        return lpsme_fill_refusal(out, LPSME_R_LIVE_UNCHANGED);
    }
    if (in->live_silent) {
        return lpsme_fill_refusal(out, LPSME_R_SILENT_RETURN);
    }
    if (!in->live_played) {
        return lpsme_fill_refusal(out, LPSME_R_NOT_PLAYED);
    }

    /* --------- gate 3: Phase 3B1 persist verdict --------- */
    if (in->persist_verdict == LPSSP_V_OBSERVED_INCONCLUSIVE) {
        if (in->persist_ambiguous > 0) {
            return lpsme_fill_refusal(out, LPSME_R_AMBIGUOUS);
        }
        return lpsme_fill_refusal(out, LPSME_R_MULTI_CHANGE);
    }
    if (in->persist_verdict == LPSSP_V_OBSERVED_UNCHANGED) {
        return lpsme_fill_refusal(out, LPSME_R_CLASS_UNCHANGED);
    }
    if (in->persist_verdict != LPSSP_V_OBSERVED_IDENTIFIED) {
        return lpsme_fill_refusal(out, LPSME_R_NOT_IDENTIFIED);
    }
    if (in->persist_changed_count + in->persist_new_count + in->persist_removed_count != 1u) {
        /* Shouldn't happen when verdict is IDENTIFIED, but double-check. */
        return lpsme_fill_refusal(out, LPSME_R_MULTI_CHANGE);
    }

    /* --------- gate 4: classification is `changed_both` --------- */
    switch (in->persist_identified_class) {
    case LPSSP_C_CHANGED_BOTH:
        /* the proven, Phase 3C0-eligible shape; fall through */
        break;
    case LPSSP_C_CHANGED_SAV_ONLY:
        return lpsme_fill_refusal(out, LPSME_R_CLASS_SAV_ONLY);
    case LPSSP_C_CHANGED_HDR_ONLY:
        return lpsme_fill_refusal(out, LPSME_R_CLASS_HDR_ONLY);
    case LPSSP_C_NEW:
/* PRC1 G1 BEGIN E1 a game's first save goes on to the remaining gates (pair, FNVs, inventory, re-read, deep .hdr, ROM identity) */
#if defined(GUIREV2_G1_GBA_FIRST_SAVE) && GUIREV2_G1_GBA_FIRST_SAVE
        break;
#endif
/* PRC1 G1 END */
        return lpsme_fill_refusal(out, LPSME_R_CLASS_NEW);
    case LPSSP_C_REMOVED:
        return lpsme_fill_refusal(out, LPSME_R_CLASS_REMOVED);
    case LPSSP_C_UNCHANGED:
        return lpsme_fill_refusal(out, LPSME_R_CLASS_UNCHANGED);
    default:
        return lpsme_fill_refusal(out, LPSME_R_CLASS_UNKNOWN);
    }

    /* --------- gate 5: launched identity matches identified ---------
     * The observer names whichever row's fingerprint moved. The
     * directive bars silent attribution to the selected cartridge;
     * we therefore refuse when the row the observer names is NOT the
     * row the operator launched. The operator's banner will still show
     * both identities for forensic reconciliation. */
    if (!lpsme_id_eq16(in->expected_native_id,
                       in->persist_identified_native_id) ||
        !lpsme_id_eq16(in->expected_universal_id,
                       in->persist_identified_universal_id)) {
        return lpsme_fill_refusal(out, LPSME_R_IDENTITY_MISMATCH);
    }

    /* --------- gate 6: pair completeness + non-zero FNVs --------- */
    if (!in->after_companion_present || in->after_primary_bytes == 0u) {
        return lpsme_fill_refusal(out, LPSME_R_PAIR_INCOMPLETE);
    }
    if (in->after_primary_fnv32 == 0u || in->after_companion_fnv32 == 0u) {
        return lpsme_fill_refusal(out, LPSME_R_ZERO_FNV);
    }

    /* --------- gate 7: Phase 1 inventory health --------- */
    if (!in->inventory_available) {
        return lpsme_fill_refusal(out, LPSME_R_INVENTORY_UNAVAILABLE);
    }
    if (in->inventory_truncated) {
        return lpsme_fill_refusal(out, LPSME_R_INVENTORY_TRUNCATED);
    }
    if (in->inventory_sav_read_failures != 0u ||
        in->inventory_hdr_read_failures != 0u) {
        return lpsme_fill_refusal(out, LPSME_R_INVENTORY_READ_FAIL);
    }

    /* --------- gate 8: revalidation (adapter must have attempted) ---------
     * Phase 3C0 requires the adapter to re-read the identified row's
     * primary + companion files AFTER the observer completed, so the
     * gate can prove source bytes are stable at the moment of the
     * eligibility decision. If the adapter did not attempt
     * revalidation, we refuse rather than assume. */
    if (!in->revalidate_attempted) {
        return lpsme_fill_refusal(out, LPSME_R_REVALIDATE_READ_FAIL);
    }
    if (!in->revalidate_primary_ok || !in->revalidate_companion_ok) {
        return lpsme_fill_refusal(out, LPSME_R_REVALIDATE_READ_FAIL);
    }
    if (in->revalidate_primary_bytes != in->after_primary_bytes ||
        in->revalidate_primary_fnv32 != in->after_primary_fnv32 ||
        in->revalidate_companion_fnv32 != in->after_companion_fnv32) {
        return lpsme_fill_refusal(out, LPSME_R_SOURCE_UNSTABLE);
    }
    /* Both halves re-read cleanly and both FNVs still match Phase-1's
     * recorded AFTER values. Source is stable. */
    out->source_pair_valid = 1;

    /* --------- gate 8.5: FIX1 deep companion-marker verification ---------
     * The adapter is REQUIRED to parse the companion file (system-specific
     * format), extract its declared primary length + embedded payload FNV,
     * and set the four hdr_* booleans. Failure to attempt the deep parse
     * at all refuses with HDR_DEEP_UNAVAILABLE; a structural parse failure
     * refuses with HDR_PARSE_INVALID; a mismatched declared length refuses
     * with HDR_LENGTH_MISMATCH; a mismatched embedded payload hash refuses
     * with HDR_PAYLOAD_MISMATCH. Each check bars the gate independently so
     * the banner always names the EARLIEST failing invariant. */
    if (!in->hdr_deep_attempted) {
        return lpsme_fill_refusal(out, LPSME_R_HDR_DEEP_UNAVAILABLE);
    }
    if (!in->hdr_parse_valid) {
        return lpsme_fill_refusal(out, LPSME_R_HDR_PARSE_INVALID);
    }
    if (!in->hdr_payload_length_match) {
        return lpsme_fill_refusal(out, LPSME_R_HDR_LENGTH_MISMATCH);
    }
    if (!in->hdr_payload_checksum_match) {
        return lpsme_fill_refusal(out, LPSME_R_HDR_PAYLOAD_MISMATCH);
    }

    /* --------- gate 8.75: Phase 3C1 ROM identity binding ---------
     * Strong ROM identity: the expected FNV derived from the launched
     * cartridge's native_id (system-specific; for GBA, the 8-hex suffix
     * of the 13-char GBA-ID per the pinned writer's own construction at
     * `gba_save.c:370-377`) must equal the ROM FNV the companion
     * embedded at write time (for GBA: `hdr.rom_fnv` at LGS1 offset 16).
     *
     * When the adapter couldn't derive the expected FNV (unknown system,
     * malformed native_id), refuse ROM_IDENTITY_UNAVAILABLE rather than
     * treat the missing data as a match. A derivation that produced a
     * different value refuses ROM_IDENTITY_MISMATCH. The banner prints
     * both expected and observed so a mismatch is diagnosable without
     * cross-referencing. */
    if (!in->rom_identity_attempted) {
        return lpsme_fill_refusal(out, LPSME_R_ROM_IDENTITY_UNAVAILABLE);
    }
    if (!in->rom_identity_match) {
        return lpsme_fill_refusal(out, LPSME_R_ROM_IDENTITY_MISMATCH);
    }

    /* --------- gate 9: USB mirror conflict probe --------- */
    if (!in->mirror_probe_attempted) {
        return lpsme_fill_refusal(out, LPSME_R_USB_MIRROR_PROBE_FAIL);
    }
    if (!in->mirror_probe_ok) {
        return lpsme_fill_refusal(out, LPSME_R_USB_MIRROR_PROBE_FAIL);
    }
    /* Non-existent is fine (the "no prior mirror" state). An existing
     * mirror whose FNV disagrees with the proposed payload is a
     * conflict -- refuse. An existing mirror whose FNVs already match
     * the proposed payload is also refused at Phase 3C0 because
     * writing is not authorized here; the operator-visible verdict is
     * still REFUSED with the explicit mirror-conflict reason. Phase 3C
     * will refine this split. */
/* U1 MIRROR_CORE BEGIN */
#if defined(GUIREV2_MIRROR_CORE) && GUIREV2_MIRROR_CORE
    /* MIRROR_CORE builds: an existing USB mirror is not a refusal here -- the universal two-slot core
     * (save_mirror_core.c) classifies and validates it and never writes the newest valid generation. */
    if (0)
#endif
/* U1 MIRROR_CORE END */
    if (in->mirror_primary_exists || in->mirror_companion_exists) {
        if (in->mirror_primary_exists &&
            in->mirror_primary_fnv32 != in->after_primary_fnv32) {
            return lpsme_fill_refusal(out, LPSME_R_USB_MIRROR_CONFLICT);
        }
        if (in->mirror_companion_exists &&
            in->mirror_companion_fnv32 != in->after_companion_fnv32) {
            return lpsme_fill_refusal(out, LPSME_R_USB_MIRROR_CONFLICT);
        }
        /* The mirror exists AND matches. Still refused at this phase:
         * writing any mirror is not authorized; nothing to do. */
        return lpsme_fill_refusal(out, LPSME_R_WRITE_DISABLED);
    }

    /* --------- gate 10: deep marker verification policy ---------
     * Phase 3C0 reaches eligibility on `changed_both` + pair-complete +
     * non-zero FNVs + revalidation stable + no mirror conflict. Deep
     * marker-payload verification (parsing the companion file's
     * internal payload-hash and cross-checking against the primary's
     * content FNV) is NOT required here: a torn write where only the
     * primary flushed classifies as CHANGED_SAV_ONLY (gate 4 refuses),
     * so Phase 3C0's narrow allow-set is already safe. Phase 3C will
     * require the deep check and set LPSME_R_HDR_UNPARSED when it
     * cannot be performed. */

    /* --------- ELIGIBLE --------- *
     * We reach here only when every invariant above held. Phase 3C0 is
     * READ-ONLY so mirror_write_enabled stays 0: the banner reports
     * ELIGIBLE but the dry-run boundary is explicit. */
    out->verdict = LPSME_V_ELIGIBLE;
    out->reason  = LPSME_R_NONE;
    out->mirror_write_enabled = 0;
    return (out->status = LPSME_S_OK);
}

/* =====================================================================
 *                                SELFTEST
 * ===================================================================== */
#define LPSME_ST_ASSERT(cond) do { out->assertions_total++; if (cond) out->assertions_pass++; else ok = 0; } while (0)

static void lpsme_fill_ok_fixture(luaport_save_mirror_eligibility_input_t *in)
{
    lpsme_mem_zero(in, sizeof(*in));
    in->system_id = 0;
    for (unsigned i = 0; i < 16; i++) in->expected_native_id[i]    = (char)("ROM1_12345678\0\0\0"[i]);
    for (unsigned i = 0; i < 16; i++) in->expected_universal_id[i] = (char)("ea12cafebabe0001"[i]);
    in->live_observation_complete = 1;
    in->live_digest_changed = 1;
    in->live_wrote = 1;
    in->live_played = 1;
    in->live_silent = 0;
    in->persist_status = LPSSP_OBS_OK;
    in->persist_verdict = LPSSP_V_OBSERVED_IDENTIFIED;
    in->persist_snapshot_valid = 1;
    in->persist_session_match = 1;
    in->persist_before_count = 28;
    in->persist_after_count = 28;
    in->persist_changed_count = 1;
    in->persist_unchanged_count = 27;
    in->persist_ambiguous = 0;
    in->persist_identified_class = LPSSP_C_CHANGED_BOTH;
    for (unsigned i = 0; i < 16; i++) in->persist_identified_native_id[i]    = in->expected_native_id[i];
    for (unsigned i = 0; i < 16; i++) in->persist_identified_universal_id[i] = in->expected_universal_id[i];
    in->after_primary_bytes = 32768;
    in->after_primary_fnv32 = 0xC8B7FA68u;
    in->after_companion_present = 1;
    in->after_companion_fnv32   = 0x13782160u;
    in->inventory_available = 1;
    in->inventory_truncated = 0;
    in->inventory_entry_count = 28;
    in->inventory_sav_read_failures = 0;
    in->inventory_hdr_read_failures = 0;
    in->revalidate_attempted = 1;
    in->revalidate_primary_ok = 1;
    in->revalidate_primary_bytes = 32768;
    in->revalidate_primary_fnv32 = 0xC8B7FA68u;
    in->revalidate_companion_ok = 1;
    in->revalidate_companion_bytes = 1;
    in->revalidate_companion_fnv32 = 0x13782160u;
    in->mirror_probe_attempted = 1;
    in->mirror_probe_ok = 1;
    in->mirror_primary_exists = 0;
    in->mirror_companion_exists = 0;
    /* FIX1: deep companion verification baseline -- all four checks pass */
    in->hdr_deep_attempted            = 1;
    in->hdr_parse_valid               = 1;
    in->hdr_payload_length_match      = 1;
    in->hdr_payload_checksum_match    = 1;
    in->hdr_bytes                     = 32;
    in->hdr_parse_rc                  = 0;
    in->hdr_measured_sav_fnv32        = 0xC8B7FA68u;
    in->hdr_embedded_pay_fnv32        = 0xC8B7FA68u;
    in->hdr_embedded_region           = 32768;
    in->hdr_class                     = 1;    /* SRAM */
    /* Phase 3C1: ROM identity baseline (matching) */
    in->rom_identity_attempted        = 1;
    in->rom_identity_match            = 1;
    in->expected_rom_fnv32            = 0x2C2D51F2u;    /* Metroid Fusion fixture */
    in->observed_rom_fnv32            = 0x2C2D51F2u;
}

int luaport_save_mirror_eligibility_selftest(
    unsigned long long nonce,
    luaport_save_mirror_eligibility_selftest_t *out)
{
    (void)nonce;
    if (!out) return LPSME_S_INPUT;
    lpsme_mem_zero(out, sizeof(*out));
    int ok = 1;

    luaport_save_mirror_eligibility_input_t in;
    luaport_save_mirror_eligibility_t       r;

    /* ---- C1: baseline ELIGIBLE on changed_both */
    lpsme_fill_ok_fixture(&in);
    (void)luaport_save_mirror_eligibility_evaluate(&in, &r);
    LPSME_ST_ASSERT(r.status == LPSME_S_OK);
    LPSME_ST_ASSERT(r.verdict == LPSME_V_ELIGIBLE);
    LPSME_ST_ASSERT(r.reason  == LPSME_R_NONE);
    LPSME_ST_ASSERT(r.source_pair_valid == 1);
    LPSME_ST_ASSERT(r.mirror_write_enabled == 0);
    if (ok) out->c_eligible_changed_both = 1;

    /* ---- C2: changed_sav_only -> REFUSE */
    lpsme_fill_ok_fixture(&in);
    in.persist_identified_class = LPSSP_C_CHANGED_SAV_ONLY;
    (void)luaport_save_mirror_eligibility_evaluate(&in, &r);
    LPSME_ST_ASSERT(r.verdict == LPSME_V_REFUSED && r.reason == LPSME_R_CLASS_SAV_ONLY);
    if (ok) out->c_refuse_sav_only = 1;

    /* ---- C3: changed_hdr_only -> REFUSE */
    lpsme_fill_ok_fixture(&in);
    in.persist_identified_class = LPSSP_C_CHANGED_HDR_ONLY;
    (void)luaport_save_mirror_eligibility_evaluate(&in, &r);
    LPSME_ST_ASSERT(r.verdict == LPSME_V_REFUSED && r.reason == LPSME_R_CLASS_HDR_ONLY);
    if (ok) out->c_refuse_hdr_only = 1;

    /* ---- C4: companion missing -> REFUSE PAIR_INCOMPLETE */
    lpsme_fill_ok_fixture(&in);
    in.after_companion_present = 0;
    (void)luaport_save_mirror_eligibility_evaluate(&in, &r);
    LPSME_ST_ASSERT(r.verdict == LPSME_V_REFUSED && r.reason == LPSME_R_PAIR_INCOMPLETE);
    if (ok) out->c_refuse_hdr_missing = 1;

    /* ---- C5: zero primary FNV -> REFUSE ZERO_FNV */
    lpsme_fill_ok_fixture(&in);
    in.after_primary_fnv32 = 0;
    (void)luaport_save_mirror_eligibility_evaluate(&in, &r);
    LPSME_ST_ASSERT(r.verdict == LPSME_V_REFUSED && r.reason == LPSME_R_ZERO_FNV);
    if (ok) out->c_refuse_zero_fnv = 1;

    /* ---- C6: multi-change -> INCONCLUSIVE -> REFUSE */
    lpsme_fill_ok_fixture(&in);
    in.persist_verdict = LPSSP_V_OBSERVED_INCONCLUSIVE;
    in.persist_ambiguous = 2;
    in.persist_changed_count = 2;
    (void)luaport_save_mirror_eligibility_evaluate(&in, &r);
    LPSME_ST_ASSERT(r.verdict == LPSME_V_REFUSED && r.reason == LPSME_R_AMBIGUOUS);
    if (ok) out->c_refuse_multi_change = 1;

    /* ---- C7: wrong identity (launched != identified) -> REFUSE */
    lpsme_fill_ok_fixture(&in);
    in.expected_native_id[0] = 'Z';     /* mutate launched id so it no longer matches */
    (void)luaport_save_mirror_eligibility_evaluate(&in, &r);
    LPSME_ST_ASSERT(r.verdict == LPSME_V_REFUSED && r.reason == LPSME_R_IDENTITY_MISMATCH);
    if (ok) out->c_refuse_wrong_identity = 1;

    /* ---- C8: persist STALE -> REFUSE */
    lpsme_fill_ok_fixture(&in);
    in.persist_status  = LPSSP_OBS_STALE;
    in.persist_verdict = LPSSP_V_PERSIST_STALE;
    (void)luaport_save_mirror_eligibility_evaluate(&in, &r);
    LPSME_ST_ASSERT(r.verdict == LPSME_V_REFUSED && r.reason == LPSME_R_PERSIST_STALE);
    if (ok) out->c_refuse_persist_stale = 1;

    /* ---- C9: persist INVALID -> REFUSE */
    lpsme_fill_ok_fixture(&in);
    in.persist_status  = LPSSP_OBS_BODY_CORRUPT;
    in.persist_verdict = LPSSP_V_PERSIST_INVALID;
    (void)luaport_save_mirror_eligibility_evaluate(&in, &r);
    LPSME_ST_ASSERT(r.verdict == LPSME_V_REFUSED && r.reason == LPSME_R_PERSIST_INVALID);
    if (ok) out->c_refuse_persist_invalid = 1;

    /* ---- C10: silent return -> REFUSE */
    lpsme_fill_ok_fixture(&in);
    in.live_silent = 1;
    (void)luaport_save_mirror_eligibility_evaluate(&in, &r);
    LPSME_ST_ASSERT(r.verdict == LPSME_V_REFUSED && r.reason == LPSME_R_SILENT_RETURN);
    if (ok) out->c_refuse_silent_return = 1;

    /* ---- C11: inventory truncated -> REFUSE */
    lpsme_fill_ok_fixture(&in);
    in.inventory_truncated = 1;
    (void)luaport_save_mirror_eligibility_evaluate(&in, &r);
    LPSME_ST_ASSERT(r.verdict == LPSME_V_REFUSED && r.reason == LPSME_R_INVENTORY_TRUNCATED);
    if (ok) out->c_refuse_truncated_inventory = 1;

    /* ---- C12: existing USB mirror conflict (fnv differs) -> REFUSE */
    lpsme_fill_ok_fixture(&in);
    in.mirror_primary_exists = 1;
    in.mirror_primary_bytes  = 32768;
    in.mirror_primary_fnv32  = 0xDEADBEEFu;    /* != after_primary_fnv32 */
    (void)luaport_save_mirror_eligibility_evaluate(&in, &r);
/* U1 MIRROR_CORE BEGIN */
#if defined(GUIREV2_MIRROR_CORE) && GUIREV2_MIRROR_CORE
    LPSME_ST_ASSERT(r.verdict == LPSME_V_ELIGIBLE && r.mirror_sav_exists == 1);   /* the core decides */
#else
/* U1 MIRROR_CORE END */
    LPSME_ST_ASSERT(r.verdict == LPSME_V_REFUSED && r.reason == LPSME_R_USB_MIRROR_CONFLICT);
/* U1 MIRROR_CORE BEGIN */
#endif
/* U1 MIRROR_CORE END */
    if (ok) out->c_refuse_mirror_conflict = 1;

    /* ---- C13: revalidation disagrees with observer -> SOURCE_UNSTABLE */
    lpsme_fill_ok_fixture(&in);
    in.revalidate_primary_fnv32 = 0xA1A1A1A1u;   /* != after_primary_fnv32 */
    (void)luaport_save_mirror_eligibility_evaluate(&in, &r);
    LPSME_ST_ASSERT(r.verdict == LPSME_V_REFUSED && r.reason == LPSME_R_SOURCE_UNSTABLE);
    if (ok) out->c_refuse_source_unstable = 1;

    /* ---- C14: unchanged session -> REFUSE (not a mirror candidate) */
    lpsme_fill_ok_fixture(&in);
    in.live_digest_changed = 0;
    in.persist_verdict = LPSSP_V_OBSERVED_UNCHANGED;
    in.persist_changed_count = 0;
    in.persist_unchanged_count = 28;
    (void)luaport_save_mirror_eligibility_evaluate(&in, &r);
    LPSME_ST_ASSERT(r.verdict == LPSME_V_REFUSED && r.reason == LPSME_R_LIVE_UNCHANGED);
    if (ok) out->c_refuse_class_unchanged = 1;

    /* ---- C15: class=new -> REFUSE */
    lpsme_fill_ok_fixture(&in);
    in.persist_identified_class = LPSSP_C_NEW;
    in.persist_changed_count = 0;
    in.persist_new_count = 1;
    in.persist_unchanged_count = 28;
    in.persist_after_count = 29;
    (void)luaport_save_mirror_eligibility_evaluate(&in, &r);
/* PRC1 G1 BEGIN E2 self-test C15: in a G1 build a first save passes gate 4 and, with the otherwise-eligible fixture, is ELIGIBLE */
#if defined(GUIREV2_G1_GBA_FIRST_SAVE) && GUIREV2_G1_GBA_FIRST_SAVE
    LPSME_ST_ASSERT(r.verdict == LPSME_V_ELIGIBLE && r.reason == LPSME_R_NONE);
#else
/* PRC1 G1 END */
    LPSME_ST_ASSERT(r.verdict == LPSME_V_REFUSED && r.reason == LPSME_R_CLASS_NEW);
/* PRC1 G1 BEGIN E2 (end) */
#endif
/* PRC1 G1 END */
    if (ok) out->c_refuse_class_new = 1;

    /* ---- C16: class=removed -> REFUSE */
    lpsme_fill_ok_fixture(&in);
    in.persist_identified_class = LPSSP_C_REMOVED;
    in.persist_changed_count = 0;
    in.persist_removed_count = 1;
    in.persist_unchanged_count = 27;
    in.persist_after_count = 27;
    (void)luaport_save_mirror_eligibility_evaluate(&in, &r);
    LPSME_ST_ASSERT(r.verdict == LPSME_V_REFUSED && r.reason == LPSME_R_CLASS_REMOVED);
    if (ok) out->c_refuse_class_removed = 1;

    /* ---- C17: revalidation not attempted -> REFUSE REVALIDATE_READ_FAIL */
    lpsme_fill_ok_fixture(&in);
    in.revalidate_attempted = 0;
    (void)luaport_save_mirror_eligibility_evaluate(&in, &r);
    LPSME_ST_ASSERT(r.verdict == LPSME_V_REFUSED && r.reason == LPSME_R_REVALIDATE_READ_FAIL);
    if (ok) out->c_refuse_revalidate_fail = 1;

    /* ---- C18 (FIX1): deep parse not attempted -> REFUSE HDR_DEEP_UNAVAILABLE */
    lpsme_fill_ok_fixture(&in);
    in.hdr_deep_attempted = 0;
    (void)luaport_save_mirror_eligibility_evaluate(&in, &r);
    LPSME_ST_ASSERT(r.verdict == LPSME_V_REFUSED && r.reason == LPSME_R_HDR_DEEP_UNAVAILABLE);
    if (ok) out->c_refuse_hdr_deep_unavailable = 1;

    /* ---- C19 (FIX1): structural parse failed -> REFUSE HDR_PARSE_INVALID */
    lpsme_fill_ok_fixture(&in);
    in.hdr_parse_valid = 0;
    in.hdr_parse_rc    = -2;    /* EMAGIC in the GBA parser's vocabulary */
    (void)luaport_save_mirror_eligibility_evaluate(&in, &r);
    LPSME_ST_ASSERT(r.verdict == LPSME_V_REFUSED && r.reason == LPSME_R_HDR_PARSE_INVALID);
    if (ok) out->c_refuse_hdr_parse_invalid = 1;

    /* ---- C20 (FIX1): length mismatch -> REFUSE HDR_LENGTH_MISMATCH */
    lpsme_fill_ok_fixture(&in);
    in.hdr_payload_length_match = 0;
    in.hdr_embedded_region      = 65536;    /* != measured 32768 */
    (void)luaport_save_mirror_eligibility_evaluate(&in, &r);
    LPSME_ST_ASSERT(r.verdict == LPSME_V_REFUSED && r.reason == LPSME_R_HDR_LENGTH_MISMATCH);
    if (ok) out->c_refuse_hdr_length_mismatch = 1;

    /* ---- C21 (FIX1): payload FNV mismatch -> REFUSE HDR_PAYLOAD_MISMATCH */
    lpsme_fill_ok_fixture(&in);
    in.hdr_payload_checksum_match = 0;
    in.hdr_embedded_pay_fnv32     = 0xDEADBEEFu;    /* != measured 0xC8B7FA68 */
    (void)luaport_save_mirror_eligibility_evaluate(&in, &r);
    LPSME_ST_ASSERT(r.verdict == LPSME_V_REFUSED && r.reason == LPSME_R_HDR_PAYLOAD_MISMATCH);
    if (ok) out->c_refuse_hdr_payload_mismatch = 1;

    /* ---- C22 (Phase 3C1): ROM identity not attempted -> REFUSE ROM_IDENTITY_UNAVAILABLE */
    lpsme_fill_ok_fixture(&in);
    in.rom_identity_attempted = 0;
    (void)luaport_save_mirror_eligibility_evaluate(&in, &r);
    LPSME_ST_ASSERT(r.verdict == LPSME_V_REFUSED && r.reason == LPSME_R_ROM_IDENTITY_UNAVAILABLE);
    if (ok) out->c_refuse_rom_identity_unavailable = 1;

    /* ---- C23 (Phase 3C1): embedded vs expected ROM FNV disagree -> REFUSE ROM_IDENTITY_MISMATCH */
    lpsme_fill_ok_fixture(&in);
    in.rom_identity_match = 0;
    in.observed_rom_fnv32 = 0xDEADBEEFu;        /* != expected 0x2C2D51F2 */
    (void)luaport_save_mirror_eligibility_evaluate(&in, &r);
    LPSME_ST_ASSERT(r.verdict == LPSME_V_REFUSED && r.reason == LPSME_R_ROM_IDENTITY_MISMATCH);
    if (ok) out->c_refuse_rom_identity_mismatch = 1;

    /* ---- C24 (Phase 3C1): ROM identity baseline confirms ELIGIBLE path */
    lpsme_fill_ok_fixture(&in);
    (void)luaport_save_mirror_eligibility_evaluate(&in, &r);
    LPSME_ST_ASSERT(r.verdict == LPSME_V_ELIGIBLE &&
                    r.rom_identity_match == 1 &&
                    r.expected_rom_fnv32 == r.observed_rom_fnv32);
    if (ok) out->c_eligible_rom_identity_match = 1;

    /* Defensive: NULL input -> INPUT */
    {
        int rc = luaport_save_mirror_eligibility_evaluate(
            (const luaport_save_mirror_eligibility_input_t *)0, &r);
        LPSME_ST_ASSERT(rc == LPSME_S_INPUT);
    }

    out->overall_status = ok ? 0 : -1;
    return out->overall_status;
}
