#ifndef LUAPORT_SAVE_MIRROR_ELIGIBILITY_H
#define LUAPORT_SAVE_MIRROR_ELIGIBILITY_H

/* LUAp0rt universal USB save-mirror integration PHASE 3C0 --
 * read-only eligibility gate.
 *
 * SCOPE:
 *   Phase 3B1 FIX1 proved end-to-end per-game change detection on
 *   hardware: a single `verdict=observed_identified changed=1` row
 *   reliably names which cartridge saved. Phase 3C0 is the next, STRICT,
 *   READ-ONLY step: given a fully-observed session, decide whether that
 *   session's single changed save pair is ELIGIBLE for a future
 *   protected USB mirror. The gate does NOT copy, mirror, migrate,
 *   replace, delete, or redirect any real save byte; it only reports its
 *   verdict on a UDP banner so an operator can see the eligibility
 *   decision stand on its own.
 *
 *   Phase 3C0 is bounded to the proven `changed_both` shape ONLY --
 *   where both the primary file (.sav) AND its commit marker (.hdr on
 *   GBA) flipped their FNV in this session. Every other classification
 *   shape (sav-only, hdr-only, new, removed, multi-change, ambiguous,
 *   unchanged, crashed/silent) must REFUSE with a specific reason. A
 *   false-positive ELIGIBLE is unacceptable; a false-negative REFUSED
 *   on a save that could have been mirrored is acceptable and can be
 *   narrowed later.
 *
 * UNIVERSAL ARCHITECTURE:
 *   The policy evaluator here is SYSTEM-NEUTRAL. All GBA-specific
 *   knowledge -- the 13-char GBA-ID shape, the `.sav`/`.hdr` filename
 *   pair, the `/savedata0/gba/` + `/luaport_usb/saves/gba/<uid>/battery.*`
 *   path layout, the physical file reads -- lives in the thin adapter
 *   `gba_save_mirror_eligibility.{h,c}`. A future SNES, Dreamcast, or
 *   GameCube adapter can populate the same universal input and reuse
 *   this gate unchanged. The regression gate grep-asserts this file
 *   contains no system literals (gba/snes/psx/ps1/dreamcast/sega).
 *
 * FAIL-CLOSED CONTRACT (operator directive, Phase 3C0):
 *   - Three separate states the gate distinguishes:
 *       1. OBSERVATION  -- a game saved (known from Phase 3B0/3B1).
 *       2. PAIR PROOF   -- the save pair is internally consistent
 *                          (classification, FNVs, revalidation,
 *                          identity match).
 *       3. AUTHORIZATION-- the gate concludes ELIGIBLE and the
 *                          operator (or a future authorized phase)
 *                          could mirror. Phase 3C0 does neither the
 *                          authorization NOR the mirror.
 *   - `mirror_write_enabled` is ALWAYS 0 in the output. The gate is
 *     observational only; wiring it to a real write requires a
 *     separately-authorized future phase.
 *   - Every invariant that cannot be proven from source evidence
 *     REFUSES with a specific `reason` code. The operator-visible banner
 *     always names exactly ONE reason.
 *
 * `.hdr` COMMIT-MARKER SEMANTICS (audit result, pinned consumer
 *  `gba_direct/main.c:5611-5613` and `:6361-6363`):
 *   - The pinned consumer writes the primary save file FIRST and the
 *     commit-marker file LAST in two independent writes under a held
 *     RW window. The commit-marker's on-disk payload includes a hash
 *     of the primary file's committed bytes, which the consumer uses
 *     on its own next-session restore path to detect a torn write
 *     (primary flushed, marker not).
 *   - The frontend's Phase-1 inventory computes a plain FNV-1a 32 over
 *     the raw marker-file BYTES. It does NOT parse the marker's internal
 *     payload-hash field (adapter-specific format, pinned out of the
 *     frontend). The frontend therefore CANNOT independently prove
 *     "marker.payload_hash == primary.content_hash" without a new
 *     adapter-specific parser (Phase 3C scope, not Phase 3C0).
 *   - What the frontend CAN prove today:
 *       (a) the marker exists AND its raw FNV is non-zero (meaningful
 *           content, not an all-zero stub),
 *       (b) the marker's raw FNV flipped this session (consumer rewrote
 *           both the primary AND the marker on this session),
 *       (c) a `.sav` revalidation + `.hdr` revalidation re-reads them
 *           after the observer and confirms their FNVs still match the
 *           AFTER values Phase-1 recorded (source bytes stable).
 *   - What the frontend CANNOT prove today without an adapter-specific
 *     marker parser: that `marker.payload_hash` currently points at
 *     `primary.content_hash`. A torn write where the primary flushed
 *     but the marker did NOT is observationally equivalent to
 *     `changed_sav_only` at the Phase-1 layer -- which Phase 3C0 refuses
 *     by the `changed_both`-only allow rule. This is a conservative
 *     stand-in for deep marker verification; Phase 3C will supply the
 *     parser.
 */

/* ----- verdicts ------------------------------------------------------ */
#define LPSME_V_UNKNOWN            0
#define LPSME_V_ELIGIBLE           1
#define LPSME_V_REFUSED            2
#define LPSME_V_UNAVAILABLE        3

/* ----- status codes -------------------------------------------------- */
#define LPSME_S_OK                 0
#define LPSME_S_INPUT             -1
#define LPSME_S_UNAVAILABLE       -2

/* ----- refusal reasons (ONE and only one per evaluation) ------------- *
 * Order matters: the first failing check wins. The policy applies them
 * in the sequence listed below so a specific refusal always surfaces
 * the earliest unmet precondition. */
#define LPSME_R_NONE                    0   /* only when verdict == ELIGIBLE */
#define LPSME_R_INPUT                   1
#define LPSME_R_PERSIST_UNAVAILABLE     2
#define LPSME_R_PERSIST_INVALID         3
#define LPSME_R_PERSIST_STALE           4
#define LPSME_R_SESSION_MISMATCH        5
#define LPSME_R_SNAPSHOT_INVALID        6
#define LPSME_R_LIVE_INCOMPLETE         7
#define LPSME_R_LIVE_UNCHANGED          8
#define LPSME_R_SILENT_RETURN           9
#define LPSME_R_NOT_PLAYED             10
#define LPSME_R_NOT_IDENTIFIED         11
#define LPSME_R_MULTI_CHANGE           12
#define LPSME_R_AMBIGUOUS              13
#define LPSME_R_CLASS_UNCHANGED        14
#define LPSME_R_CLASS_SAV_ONLY         15
#define LPSME_R_CLASS_HDR_ONLY         16
#define LPSME_R_CLASS_NEW              17
#define LPSME_R_CLASS_REMOVED          18
#define LPSME_R_CLASS_UNKNOWN          19
#define LPSME_R_IDENTITY_MISMATCH      20
#define LPSME_R_PAIR_INCOMPLETE        21   /* companion absent or primary size 0 */
#define LPSME_R_ZERO_FNV               22   /* primary or companion FNV is 0 */
#define LPSME_R_INVENTORY_UNAVAILABLE  23
#define LPSME_R_INVENTORY_TRUNCATED    24
#define LPSME_R_INVENTORY_READ_FAIL    25
#define LPSME_R_REVALIDATE_READ_FAIL   26   /* re-read of the identified row refused */
#define LPSME_R_SOURCE_UNSTABLE        27   /* re-read FNV disagrees with the observer's AFTER FNV */
#define LPSME_R_USB_MIRROR_PROBE_FAIL  28
#define LPSME_R_USB_MIRROR_CONFLICT    29   /* existing USB mirror disagrees with proposed payload */
#define LPSME_R_HDR_UNPARSED           30   /* deep marker verification needed and NOT supported yet */
#define LPSME_R_WRITE_DISABLED         31   /* policy-level: Phase 3C0 never authorizes a write */
/* FIX1: deep companion-marker verification refusal reasons. The adapter
 * parses the companion file's internal fields and cross-checks them
 * against the primary; failures fail-closed with a specific reason. */
#define LPSME_R_HDR_DEEP_UNAVAILABLE   32   /* adapter did not attempt a deep parse */
#define LPSME_R_HDR_PARSE_INVALID      33   /* magic / version / class / geometry refused */
#define LPSME_R_HDR_LENGTH_MISMATCH    34   /* hdr's declared primary size != actual primary size */
#define LPSME_R_HDR_PAYLOAD_MISMATCH   35   /* hdr's embedded payload FNV != measured primary FNV */
/* Phase 3C1: strong ROM identity binding. The adapter MUST derive the
 * cartridge's ROM FNV32 from the launched/identified native_id (system-
 * specific; for GBA, the 8-hex suffix of a 13-char GBA-ID) and compare
 * it against the embedded ROM-FNV field the companion carries (for
 * GBA, hdr.rom_fnv at LGS1 offset 16). A mismatch means the launched
 * cartridge's identity does NOT match the save's commit marker. */
#define LPSME_R_ROM_IDENTITY_UNAVAILABLE 36  /* adapter did not attempt a ROM-identity derivation */
#define LPSME_R_ROM_IDENTITY_MISMATCH    37  /* expected_rom_fnv != embedded_rom_fnv */

/* ----- bounded identity field sizes ---------------------------------- *
 * Shared with save_session_persist.h. We DO NOT depend on that header to
 * stay system-neutral: anyone populating this input struct can match. */
#define LPSME_UNIVERSAL_ID_LEN 16u
#define LPSME_NATIVE_ID_LEN    16u

/* ----- inputs to the evaluator --------------------------------------- *
 * The caller (a system-specific adapter) populates this struct from
 * Phase 3B0 LIVE observe, Phase 3B1 PERSIST observe, Phase 1 inventory,
 * a bounded re-read of the identified game's source files, and a
 * bounded USB-mirror conflict probe. The universal evaluator decides
 * yes/no on these facts alone -- no I/O, pure RAM. */
typedef struct {
    /* 0. launched system / cartridge identity (from frontend context) */
    unsigned int system_id;                              /* 0 = GBA, 1 = SNES, ... */
    char expected_native_id   [LPSME_NATIVE_ID_LEN];     /* GBA-ID of launched cartridge */
    char expected_universal_id[LPSME_UNIVERSAL_ID_LEN];  /* 16-hex universal_id of launched cartridge */

    /* 1. Phase 3B0 LIVE observation summary */
    int live_observation_complete;      /* 1 if the observer ran end-to-end */
    int live_digest_changed;            /* 1 if whole-inventory digest flipped */
    int live_wrote;                     /* res_flags & LPL_RF_WROTE -- the consumer reported a result */
    int live_played;                    /* res_flags & LPL_RF_PLAYED */
    int live_silent;                    /* res_flags & LPL_RF_SILENT */

    /* 2. Phase 3B1 PERSIST observation summary (status/verdict are the
     *    LPSSP_OBS_* / LPSSP_V_* codes from save_session_persist.h; we
     *    accept them as plain ints to keep this module header-neutral) */
    int persist_status;                 /* LPSSP_OBS_* */
    int persist_verdict;                /* LPSSP_V_* */
    int persist_snapshot_valid;
    int persist_session_match;
    unsigned int persist_before_count;
    unsigned int persist_after_count;
    unsigned int persist_changed_count;
    unsigned int persist_new_count;
    unsigned int persist_removed_count;
    unsigned int persist_unchanged_count;
    unsigned int persist_ambiguous;
    int persist_identified_class;       /* LPSSP_C_* */
    char persist_identified_universal_id[LPSME_UNIVERSAL_ID_LEN];
    char persist_identified_native_id   [LPSME_NATIVE_ID_LEN];

    /* 3. the identified game's AFTER-side fingerprint from Phase-1 */
    unsigned int after_primary_bytes;     /* .sav size on sv0 */
    unsigned int after_primary_fnv32;     /* .sav FNV */
    int          after_companion_present; /* .hdr present */
    unsigned int after_companion_fnv32;   /* .hdr FNV */

    /* 4. Phase 1 inventory shape (whole-inventory health) */
    int          inventory_available;
    int          inventory_truncated;
    unsigned int inventory_entry_count;
    unsigned int inventory_sav_read_failures;
    unsigned int inventory_hdr_read_failures;

    /* 5. revalidation probe -- adapter MUST re-read the identified
     *    game's source files after the observer and populate these. */
    int          revalidate_attempted;
    int          revalidate_primary_ok;
    unsigned int revalidate_primary_bytes;
    unsigned int revalidate_primary_fnv32;
    int          revalidate_companion_ok;
    unsigned int revalidate_companion_bytes;
    unsigned int revalidate_companion_fnv32;

    /* 6. USB-mirror conflict probe -- adapter MUST probe the proposed
     *    mirror path RO and populate these. Phase 3C0 always refuses a
     *    non-zero conflict; a non-existent mirror is NOT a conflict. */
    int          mirror_probe_attempted;
    int          mirror_probe_ok;         /* 0 if syscall refused */
    int          mirror_primary_exists;
    unsigned int mirror_primary_bytes;
    unsigned int mirror_primary_fnv32;
    int          mirror_companion_exists;
    unsigned int mirror_companion_bytes;
    unsigned int mirror_companion_fnv32;
    /* 7. FIX1: deep companion-marker parse. The adapter opens the
     *    companion file RO, parses its system-specific internal format
     *    (magic / version / class / geometry / embedded payload FNV /
     *    declared primary length) and cross-checks the embedded fields
     *    against the primary file's measured FNV + size. The universal
     *    evaluator treats these as pre-computed booleans: `deep_attempted`
     *    must be 1 or the gate refuses HDR_DEEP_UNAVAILABLE; each
     *    sub-flag failing refuses with its specific reason. Diagnostic
     *    fields let the banner print measured vs embedded values on a
     *    mismatch. */
    int          hdr_deep_attempted;
    int          hdr_parse_valid;         /* structural parse (magic/version/class/geom) OK */
    int          hdr_payload_length_match;/* hdr-declared primary bytes == measured primary bytes */
    int          hdr_payload_checksum_match; /* hdr-embedded payload FNV == measured primary FNV */
    unsigned int hdr_bytes;               /* actual companion byte count (32 for LGS1) */
    int          hdr_parse_rc;            /* system-adapter raw parse code (0 = OK) */
    unsigned int hdr_measured_sav_fnv32;  /* FNV the adapter measured over the primary */
    unsigned int hdr_embedded_pay_fnv32;  /* FNV the adapter extracted from the companion */
    unsigned int hdr_embedded_region;     /* bytes the companion declares the primary holds */
    unsigned int hdr_class;               /* raw class code the companion declares */
    /* 8. Phase 3C1: strong ROM identity binding. The adapter derives
     *    `expected_rom_fnv32` from the native_id (for GBA: parse the
     *    8-hex suffix of the 13-char GBA-ID per pinned `gba_save.c:370-377`
     *    where `gs_id[5..12] = gs_rom_hash` big-endian hex), and reads
     *    `observed_rom_fnv32` from the companion's own embedded field
     *    (for GBA: LGS1 offset 16 u32 LE `hdr.rom_fnv`). The adapter
     *    sets `rom_identity_attempted` iff it could do the derivation
     *    and `rom_identity_match` iff the two u32 are bit-exactly equal.
     *    When unattempted, the gate refuses ROM_IDENTITY_UNAVAILABLE;
     *    when mismatched, ROM_IDENTITY_MISMATCH. */
    int          rom_identity_attempted;
    int          rom_identity_match;
    unsigned int expected_rom_fnv32;      /* derived from native_id */
    unsigned int observed_rom_fnv32;      /* extracted from companion (hdr.rom_fnv for GBA) */
} luaport_save_mirror_eligibility_input_t;

/* ----- evaluator output ---------------------------------------------- *
 * One self-contained record; the adapter formats the banner from it. */
typedef struct {
    int    status;                      /* LPSME_S_* */
    int    verdict;                     /* LPSME_V_* */
    int    reason;                      /* LPSME_R_* */

    /* Mirror of a subset of the input fields so a single banner tells
     * the whole story without cross-referencing the input. */
    unsigned int system_id;
    int          session_match;
    int          snapshot_valid;
    int          source_pair_valid;     /* 1 iff revalidation confirmed .sav+.hdr post-observer */
    unsigned int changed_rows;
    unsigned int ambiguous_rows;

    char selected_native_id   [LPSME_NATIVE_ID_LEN];
    char selected_universal_id[LPSME_UNIVERSAL_ID_LEN];

    unsigned int sav_bytes;
    unsigned int sav_fnv32;
    int          hdr_present;
    unsigned int hdr_bytes;
    unsigned int hdr_fnv32;

    /* always 0 in Phase 3C0 (observational gate; no authorization,
     * no write). Kept explicit so the banner surface documents the
     * boundary. */
    int          mirror_write_enabled;

    /* operator-visible revalidation + mirror-conflict evidence */
    int          revalidate_ok_primary;
    int          revalidate_ok_companion;
    int          mirror_sav_exists;
    int          mirror_hdr_exists;
    /* FIX1: deep companion verification mirrored into the result so one
     * banner carries the whole picture. */
    int          header_parse_valid;
    int          payload_length_match;
    int          payload_checksum_match;
    unsigned int hdr_measured_sav_fnv32;
    unsigned int hdr_embedded_pay_fnv32;
    unsigned int hdr_embedded_region;
    unsigned int hdr_class;
    /* Phase 3C1: ROM identity binding mirrored into the result so the
     * banner carries it alongside the other safety flags. */
    int          rom_identity_match;
    unsigned int expected_rom_fnv32;
    unsigned int observed_rom_fnv32;
} luaport_save_mirror_eligibility_t;

/* ----- pure-RAM evaluator -------------------------------------------- *
 * No syscalls, no I/O. Applies the Phase 3C0 policy to its inputs and
 * populates out. Returns `out->status`. */
int luaport_save_mirror_eligibility_evaluate(
    const luaport_save_mirror_eligibility_input_t *in,
    luaport_save_mirror_eligibility_t *out);

/* ----- pure-RAM selftest --------------------------------------------- */
typedef struct {
    int overall_status;
    unsigned int assertions_total;
    unsigned int assertions_pass;
    /* case-level flags, each either 0 or 1; the Python regression + hosted
     * harness grep these to confirm every arm fires. */
    unsigned int c_eligible_changed_both;
    unsigned int c_refuse_sav_only;
    unsigned int c_refuse_hdr_only;
    unsigned int c_refuse_hdr_missing;
    unsigned int c_refuse_zero_fnv;
    unsigned int c_refuse_multi_change;
    unsigned int c_refuse_wrong_identity;
    unsigned int c_refuse_persist_stale;
    unsigned int c_refuse_persist_invalid;
    unsigned int c_refuse_silent_return;
    unsigned int c_refuse_truncated_inventory;
    unsigned int c_refuse_mirror_conflict;
    unsigned int c_refuse_source_unstable;
    unsigned int c_refuse_class_unchanged;
    unsigned int c_refuse_class_new;
    unsigned int c_refuse_class_removed;
    unsigned int c_refuse_revalidate_fail;
    /* FIX1 deep companion-marker verification arms: */
    unsigned int c_refuse_hdr_deep_unavailable;
    unsigned int c_refuse_hdr_parse_invalid;
    unsigned int c_refuse_hdr_length_mismatch;
    unsigned int c_refuse_hdr_payload_mismatch;
    /* Phase 3C1: */
    unsigned int c_refuse_rom_identity_unavailable;
    unsigned int c_refuse_rom_identity_mismatch;
    unsigned int c_eligible_rom_identity_match;
} luaport_save_mirror_eligibility_selftest_t;

int luaport_save_mirror_eligibility_selftest(
    unsigned long long nonce,
    luaport_save_mirror_eligibility_selftest_t *out);

#endif /* LUAPORT_SAVE_MIRROR_ELIGIBILITY_H */
