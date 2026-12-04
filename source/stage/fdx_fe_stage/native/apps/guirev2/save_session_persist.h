#ifndef LUAPORT_SAVE_SESSION_PERSIST_H
#define LUAPORT_SAVE_SESSION_PERSIST_H

/* LUAp0rt universal save integration PHASE 3B1 -- per-game save-session
 * persistence & identification.
 *
 * SCOPE:
 *   Phase 3B0 proved whole-inventory change detection end-to-end on PS5
 *   hardware (Check A: observed_unchanged; Check B: observed_changed) but
 *   stores only a 31-bit digest of the entire inventory in the launch
 *   block's frontend-owned ctx[3] word. Phase 3B1 ADDS a bounded side-file
 *   under /luaport_usb/saves/_sessobs/0000000000000000/current.bin (via the
 *   universal save_storage pipeline -- NOT a parallel writer) that carries
 *   per-row fingerprints across the launch/return boundary. On return the
 *   observer matches BEFORE vs AFTER entries by stable universal_id (NOT
 *   by directory enumeration order) and reports the specific universal_id
 *   that changed when identity is unambiguous.
 *
 * UNIVERSAL ARCHITECTURE:
 *   This translation unit is SYSTEM-NEUTRAL. The GBA adapter (and any
 *   future SNES / PS1 adapter) builds a luaport_save_fingerprint_t[] from
 *   its own Phase-1 inventory and calls arm/observe here. The side-file
 *   format, serialization, integrity checks, per-entry classification, and
 *   aggregate-verdict derivation live entirely here. No system literals;
 *   this is regression-asserted by tools/gba_save_session_persist_regress.py.
 *
 * FAIL-CLOSED CONTRACT (operator directive, Phase 3B1):
 *   1. Every decision is binary: either the side-file is intact AND bound
 *      to this arm (by `before_digest31` matching ctx[3]'s payload AND
 *      system_id matching the launched system) OR the observer reports
 *      PERSIST_INVALID / PERSIST_STALE and the caller falls back to the
 *      Phase 3B0 whole-inventory verdict.
 *   2. The arm layer NEVER writes outside /luaport_usb/saves/_sessobs/.
 *      The only syscalls reached are save_storage's reserved-label write
 *      pipeline (staging + readback + .ok commit + backup rotation). No
 *      direct open/write; no /savedata0 touch; no real-save mirroring.
 *   3. If the USB mount is down, arm returns PERSIST_UNAVAILABLE and
 *      observe returns PERSIST_UNAVAILABLE. Phase 3B0 observation is
 *      still available; the caller falls back silently.
 *   4. Multi-change observations (digest flipped AND >1 entry changed OR
 *      new OR removed) are reported INCONCLUSIVE. Only an unambiguous
 *      single-entry change produces IDENTIFIED, with the specific
 *      universal_id named.
 *   5. .sav / .hdr pair asymmetry is RECORDED (per_entry.class names
 *      CHANGED_SAV_ONLY, CHANGED_HDR_ONLY, CHANGED_BOTH) but NEVER
 *      auto-classified as failure. The Phase 3B0 directive is explicit:
 *      ".sav changed with .hdr unchanged must not automatically be
 *      treated as a failed transaction." Adjudication deferred to
 *      Phase 3C.
 *   6. Bounded. LPSSP_MAX_ENTRIES caps the serialized side-file at
 *      32 (header) + 64 * 64 (entries) + 8 (footer) = 4136 bytes. No
 *      allocation; the caller supplies a scratch buffer of at least
 *      LPSSP_SCRATCH_MIN bytes used for both serialization and the
 *      save_storage readback.
 *
 * NO REAL-SAVE MIRRORING:
 *   This REV does NOT activate real USB save mirroring. Phase 3B1 is
 *   observation + identification only. The side-file exists for the
 *   observer's own use; nothing else reads it. Real USB save mirroring
 *   (Phase 3C) is a separately-authorized milestone and requires this
 *   phase hardware-qualified first.
 */

#include "save_storage.h"

#ifndef LPSSP_MAX_ENTRIES
#  define LPSSP_MAX_ENTRIES 64u
#endif

#define LPSSP_UNIVERSAL_ID_LEN 16u      /* 16-char hex, NO terminator */
#define LPSSP_NATIVE_ID_LEN    16u      /* NUL-padded, native adapter label */

#define LPSSP_HEADER_BYTES 32u
#define LPSSP_ENTRY_BYTES  64u
#define LPSSP_FOOTER_BYTES  8u
#define LPSSP_MAX_FILE_BYTES \
    (LPSSP_HEADER_BYTES + LPSSP_MAX_ENTRIES * LPSSP_ENTRY_BYTES + LPSSP_FOOTER_BYTES)
                                        /* 32 + 4096 + 8 = 4136 */

#define LPSSP_SCRATCH_MIN  8232u        /* 4136 side-file + 4096 save_storage scratch; caller rounds up */

/* On-disk magic / format version / footer sentinel. Hard-coded so a
 * future bump is explicit and the regression gate catches a drift. */
#define LPSSP_MAGIC             0x4F53504Cu     /* "LPSO" little-endian */
#define LPSSP_FOOTER_SENTINEL   0x4F535045u     /* "EPSO" little-endian */
#define LPSSP_FORMAT_VERSION    1u

/* Reserved system label + fixed game_id + filename. Path:
 *   /luaport_usb/saves/_sessobs/0000000000000000/current.bin
 * The game_id is a 16-hex sentinel NEVER emitted by luaport_save_make_game_id
 * from a non-trivial seed (an all-zero FNV would require seed_bytes == 0). */
#define LPSSP_SYSTEM_LABEL   "_sessobs"
#define LPSSP_GAME_ID        "0000000000000000"
#define LPSSP_FILE_NAME      "current.bin"

/* Universal fingerprint row. Built by the per-system adapter from its
 * Phase-1 inventory. The service compares entries across arm + observe
 * BY universal_id (lex-sorted); native_id is passed through for banner
 * output only. */
typedef struct {
    char universal_id[LPSSP_UNIVERSAL_ID_LEN]; /* 16 lower-hex ASCII, no NUL (service pads for printing) */
    char native_id   [LPSSP_NATIVE_ID_LEN];    /* NUL-padded, service-opaque (e.g. "AMTE_2C2D51F2") */
    unsigned int  sv0_bytes;                   /* authoritative-save .sav byte count; 0 if absent */
    unsigned int  sv0_fnv32;                   /* FNV-1a 32 of .sav bytes;             0 if absent */
    unsigned char sv0_hdr_present;             /* 1 if the companion header file exists */
    unsigned char reserved0[3];
    unsigned int  sv0_hdr_fnv32;               /* FNV-1a 32 of the .hdr bytes;         0 if absent */
    unsigned int  state;                       /* LPGI_STATE_* from the adapter (cosmetic for banner) */
} luaport_save_fingerprint_t;

/* ---- arm outcome ---- */
#define LPSSP_ARM_OK                 0
#define LPSSP_ARM_INPUT             -1
#define LPSSP_ARM_UNAVAILABLE       -2   /* USB mount not up / service not resolvable */
#define LPSSP_ARM_WRITE_FAILED      -3   /* save_write_reserved refused (status in save_status) */

typedef struct {
    int    status;                       /* LPSSP_ARM_* */
    int    save_status;                  /* LPS_* from the underlying save_storage write */
    unsigned int serialized_bytes;       /* bytes written to the side-file */
    unsigned int header_fnv32;           /* FNV over bytes 0..LPSSP_HEADER_BYTES-1 */
    unsigned int body_fnv32;             /* FNV over entry payload only */
    unsigned int before_digest31;        /* embedded in the side-file header */
    unsigned int entry_count;            /* copied into the header */
    char   path[LUAPORT_SAVE_PATH_MAX];  /* /luaport_usb/saves/_sessobs/.../current.bin on success */
} luaport_save_session_persist_arm_t;

/* ---- observe outcome ---- */
#define LPSSP_OBS_OK                 0
#define LPSSP_OBS_INPUT             -1
#define LPSSP_OBS_UNAVAILABLE       -2   /* USB mount not up */
#define LPSSP_OBS_NOT_FOUND         -3   /* side-file absent (never armed, or arm's write refused) */
#define LPSSP_OBS_FORMAT_INVALID    -4   /* magic / version / size / count out of range */
#define LPSSP_OBS_HEADER_CORRUPT    -5   /* header FNV mismatch */
#define LPSSP_OBS_BODY_CORRUPT      -6   /* body FNV mismatch or footer sentinel mismatch */
#define LPSSP_OBS_STALE             -7   /* side-file's before_digest31 or system_id disagree with caller */

/* ---- aggregate verdict (public banner label) ---- */
#define LPSSP_V_UNKNOWN              0
#define LPSSP_V_UNAVAILABLE          1   /* persist layer not usable; caller falls back to 3B0 */
#define LPSSP_V_PERSIST_INVALID      2   /* side-file present but corrupt; caller falls back to 3B0 */
#define LPSSP_V_PERSIST_STALE        3   /* side-file from a different arm; caller falls back */
#define LPSSP_V_OBSERVED_UNCHANGED   4   /* 0 changed / 0 new / 0 removed */
#define LPSSP_V_OBSERVED_IDENTIFIED  5   /* exactly 1 non-UNCHANGED row; `identified_*` names it */
#define LPSSP_V_OBSERVED_INCONCLUSIVE 6  /* >1 changed/new/removed OR classifier found nothing but digest flipped */

/* ---- per-entry classification (computed on observe) ---- */
#define LPSSP_C_UNKNOWN              0
#define LPSSP_C_UNCHANGED            1
#define LPSSP_C_CHANGED_SAV_ONLY     2
#define LPSSP_C_CHANGED_HDR_ONLY     3
#define LPSSP_C_CHANGED_BOTH         4
#define LPSSP_C_NEW                  5   /* absent in before, present in after */
#define LPSSP_C_REMOVED              6   /* present in before, absent in after */

/* How many per-entry rows the banner may print verbatim. Everything
 * beyond this count is aggregated in `others_changed`. */
#define LPSSP_REPORT_ROWS 8u

typedef struct {
    char   universal_id[LPSSP_UNIVERSAL_ID_LEN];
    char   native_id   [LPSSP_NATIVE_ID_LEN];
    int    classification;                /* LPSSP_C_* */
    unsigned int before_sv0_bytes;
    unsigned int before_sv0_fnv32;
    unsigned char before_sv0_hdr_present;
    unsigned int before_sv0_hdr_fnv32;
    unsigned int after_sv0_bytes;
    unsigned int after_sv0_fnv32;
    unsigned char after_sv0_hdr_present;
    unsigned int after_sv0_hdr_fnv32;
} luaport_save_session_persist_row_t;

typedef struct {
    int    status;                        /* LPSSP_OBS_* */
    int    verdict;                       /* LPSSP_V_* */
    /* FIX1: raw LPS_* result from the underlying save_storage read. Carries
     * mount / syscall / not-found granularity the operator banner surfaces
     * so that a PERSIST OBSERVE row stands on its own without having to
     * cross-reference the arm banner. 0 when the read was never attempted. */
    int    read_status;
    /* FIX1: snapshot_valid == 1 iff the on-disk side-file is well-formed
     * (magic + version + size + header_fnv + body_fnv + footer_sentinel
     * all passed). STALE sets snapshot_valid=1 (format OK, just bound to
     * a different arm); everything else below OBS_STALE sets it to 0. */
    int    snapshot_valid;
    /* FIX1: session_match == 1 iff the side-file passed BOTH stale checks
     * (system_id + before_digest31) and the observer reached its per-row
     * classifier. Equivalent to status == LPSSP_OBS_OK. 0 on any earlier
     * refusal. */
    int    session_match;
    unsigned int system_id;               /* echo of the side-file's system_id (0 on invalid/stale) */
    unsigned int before_digest31;         /* echo of the side-file's recorded before digest */
    unsigned int armed_nonce_lo;          /* echo of the side-file's armed_at_nonce */
    unsigned int before_count;            /* rows parsed from the side-file */
    unsigned int after_count;             /* passed-in row count */
    unsigned int changed_count;           /* rows whose sv0 or hdr fingerprint differ */
    unsigned int new_count;               /* rows in after but not in before */
    unsigned int removed_count;           /* rows in before but not in after */
    unsigned int unchanged_count;         /* matched rows unchanged */
    /* FIX1: ambiguous_count == total non-UNCHANGED rows (changed + new +
     * removed) when the aggregate verdict is OBSERVED_INCONCLUSIVE; 0
     * otherwise. Matches the directive's "ambiguous identity" surface:
     * an unambiguous single-row delta reports 0 here (the single row is
     * named in `identified_*`), a multi-row delta reports the aggregate. */
    unsigned int ambiguous_count;
    unsigned int reported_rows;           /* 0..LPSSP_REPORT_ROWS */
    unsigned int others_changed;          /* rows not reported but classified non-UNCHANGED */
    luaport_save_session_persist_row_t rows[LPSSP_REPORT_ROWS];
    /* IDENTIFIED-only fields: populated iff verdict == LPSSP_V_OBSERVED_IDENTIFIED. */
    char   identified_universal_id[LPSSP_UNIVERSAL_ID_LEN];
    char   identified_native_id   [LPSSP_NATIVE_ID_LEN];
    int    identified_classification; /* LPSSP_C_* of the one non-UNCHANGED row */
} luaport_save_session_persist_observe_t;

/* ---- pure-RAM selftest ---- */
#define LPSSP_SELFTEST_CASES 10u

typedef struct {
    int overall_status;
    unsigned int assertions_total;
    unsigned int assertions_pass;
    /* Per-case flags for grep-diagnostic clarity in UDP banners. */
    unsigned int c_header_roundtrip;      /* serialize + parse round-trips; FNVs match */
    unsigned int c_footer_sentinel;       /* footer sentinel enforced */
    unsigned int c_body_corruption;       /* flipped body byte => BODY_CORRUPT */
    unsigned int c_header_corruption;     /* flipped header byte => HEADER_CORRUPT */
    unsigned int c_stale_digest;          /* side-file digest != caller digest => STALE */
    unsigned int c_system_mismatch;       /* system_id disagreement => STALE */
    unsigned int c_identified_change;     /* exactly 1 changed row => IDENTIFIED */
    unsigned int c_inconclusive_multi;    /* >1 changed rows => INCONCLUSIVE */
    unsigned int c_order_invariance;      /* shuffled rows => same verdicts */
    unsigned int c_new_removed;           /* NEW and REMOVED classified */
} luaport_save_session_persist_selftest_t;

/* ---- entry points ---- */

/* Pure serialization: used both by arm (write-out) and by the selftest
 * (round-trip). Writes exactly LPSSP_HEADER_BYTES + count*LPSSP_ENTRY_BYTES
 * + LPSSP_FOOTER_BYTES bytes into `buf[cap]` and sets *out_bytes.
 * `before[]` is lex-sorted into a canonical order internally; the input
 * array is NOT mutated. Fails LPSSP_ARM_INPUT on bad inputs. */
int luaport_save_session_persist_serialize(
    unsigned int system_id,
    unsigned int before_digest31,
    unsigned long long armed_nonce,
    const luaport_save_fingerprint_t *before, unsigned int count,
    unsigned char *buf, unsigned int cap, unsigned int *out_bytes);

/* Pure parse: reads a buffer written by _serialize into `rows_out[cap_rows]`
 * (service-canonical order) and fills caller-visible metadata. Does ALL
 * integrity checks (magic, version, size, entry_count, header_fnv32,
 * body_fnv32, footer_sentinel). On any failure returns the matching
 * LPSSP_OBS_* code and populates `*out_status`. */
int luaport_save_session_persist_parse(
    const unsigned char *buf, unsigned int bytes,
    /* out: parsed header */
    unsigned int *out_system_id,
    unsigned int *out_before_digest31,
    unsigned long long *out_armed_nonce,
    unsigned int *out_count,
    unsigned int *out_header_fnv32,
    unsigned int *out_body_fnv32,
    /* out: parsed entries */
    luaport_save_fingerprint_t *rows_out, unsigned int cap_rows);

/* Arm site -- call just AFTER Phase 3B0 arm has stamped ctx[3] with
 * (digest31 | SENTINEL). Writes the side-file via the universal
 * save_storage reserved-label pipeline. `before_digest31` MUST be the
 * same 31-bit digest Phase 3B0 wrote into ctx[3] (the service binds the
 * side-file to this value so observe can detect staleness). On failure
 * the caller continues; Phase 3B0 observation still works unaffected. */
int luaport_save_session_persist_arm(
    void *G, void *D,
    unsigned int system_id,
    unsigned int before_digest31,
    unsigned long long armed_nonce,
    const luaport_save_fingerprint_t *before, unsigned int count,
    unsigned char *scratch, unsigned int scratch_bytes,
    luaport_save_session_persist_arm_t *out);

/* Observe site -- call AFTER Phase 3B0 observe has read ctx[3]. The
 * caller passes the same 31-bit digest it recovered from ctx[3] as
 * `before_digest31`; if the side-file disagrees, observe returns
 * verdict PERSIST_STALE. The caller's `after[]` is the current
 * post-session inventory (lex order irrelevant; the service sorts). */
int luaport_save_session_persist_observe(
    void *G, void *D,
    unsigned int system_id,
    unsigned int before_digest31,
    const luaport_save_fingerprint_t *after, unsigned int after_count,
    unsigned char *scratch, unsigned int scratch_bytes,
    luaport_save_session_persist_observe_t *out);

/* Pure-RAM selftest -- no syscalls, no I/O. Exercises 10 cases
 * including header/body corruption, stale-digest rejection, order
 * invariance, and IDENTIFIED vs INCONCLUSIVE classification. */
int luaport_save_session_persist_selftest(
    unsigned long long nonce,
    luaport_save_session_persist_selftest_t *out);

#endif /* LUAPORT_SAVE_SESSION_PERSIST_H */
