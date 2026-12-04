#ifndef LUAPORT_GBA_SAVE_SESSION_LIVE_H
#define LUAPORT_GBA_SAVE_SESSION_LIVE_H

/* LUAp0rt universal save integration PHASE 3B0 -- real-session observer.
 *
 * SCOPE:
 *   Phase 3A proved the synthetic classifier against six RAM-only rows.
 *   Phase 3B0 wires the SAME classification infrastructure to an ACTUAL
 *   consumer launch/return cycle so an operator-driven hardware test can
 *   compare pre-session and post-session save state through the shared
 *   session_classify path. Still READ-ONLY: this milestone records state
 *   only -- no real GBA save is written, migrated, or deleted; the
 *   /savedata0/gba authority is untouched; USB save redirection stays
 *   OFF.
 *
 * MECHANISM:
 *   The frontend image does NOT survive across a launch/return cycle (the
 *   shell unloads it, runs the consumer, then loads a fresh frontend
 *   image). Any before-state must therefore be persisted in a place both
 *   images can see. We use the launch block's own ctx[3] word, which the
 *   luaport_launch.h contract explicitly marks as frontend-owned
 *   ("opaque to everyone else") and which the pinned consumer never
 *   reads or writes. A 31-bit FNV-1a digest of the before inventory is
 *   stored there with a sentinel high bit so an unarmed cycle can be
 *   distinguished from a digest of 0.
 *
 * FAIL-CLOSED CONTRACT (operator directive, Phase 3B0):
 *   - If the sentinel bit is clear, the previous image did not arm: the
 *     observer reports NOT_ARMED. No verdict, no classification.
 *   - If the after inventory is unavailable (e.g. /savedata0/gba did not
 *     mount this boot, or Phase 1 did not run), the observer reports
 *     INCONCLUSIVE.
 *   - If lpl is NULL, the observer reports UNAVAILABLE.
 *   - If res_flags.WROTE is clear BUT the digest shows a change, the
 *     observer reports OBSERVED_CHANGED_NO_WROTE -- NOT CRASHED. The
 *     operator's directive is explicit: "do not equate an absent WROTE
 *     flag with a confirmed crash until its lifecycle and reliability
 *     are verified." Adjudication of this verdict is deferred.
 *   - A single-byte change to any entry's .sav OR .hdr flips the digest.
 *     At the LIVE layer we report CHANGED, not PARTIAL_SAV_ONLY or
 *     PARTIAL_HDR_ONLY, because the directive also warns: "A changed
 *     .sav with an unchanged .hdr must not automatically be treated as a
 *     failed transaction without proving the consumer's actual commit-
 *     marker semantics." Pair-integrity adjudication is deferred.
 *
 * REUSABLE FOR SNES / FUTURE CONSUMERS:
 *   The observer takes a generic luaport_gba_save_inventory_t (the
 *   universal inventory type: its name is a Phase-1 artifact, not a
 *   system binding). ctx[3] + the sentinel bit + the verdict table are
 *   system-agnostic; the module's code contains no "gba" / "snes"
 *   literals (regression-asserted).
 */

#include "gba_save_inventory.h"
#include "gba_save_session.h"

struct lpl_block;

/* ------- status codes ------- */
#define LPGSL_STATUS_OBSERVED       0
#define LPGSL_STATUS_UNAVAILABLE   -1
#define LPGSL_STATUS_NOT_ARMED     -2
#define LPGSL_STATUS_INCONCLUSIVE  -3

/* ------- verdict codes (conservative, deferred-adjudication) ------- */
#define LPGSL_V_UNKNOWN                   0
#define LPGSL_V_OBSERVED_UNCHANGED        1
#define LPGSL_V_OBSERVED_CHANGED          2
#define LPGSL_V_OBSERVED_CHANGED_NO_WROTE 3
#define LPGSL_V_UNAVAILABLE               4
#define LPGSL_V_NOT_ARMED                 5
#define LPGSL_V_INCONCLUSIVE              6

/* Sentinel bit stamped into ctx[3] by the arm site; cleared by the
 * observer before interpreting the 31-bit digest payload. "No arm" is
 * distinguishable from "arm with digest 0". */
#define LPGSL_DIGEST_PRESENT 0x80000000u

/* ------- live observation record ------- */
typedef struct {
    int    status;                  /* LPGSL_STATUS_* */
    int    observation_complete;    /* 1 iff before-sentinel + after-inv + lpl all OK */
    int    before_present;
    int    after_present;
    unsigned int system;            /* mirror of lpl->system */
    unsigned int res_flags;         /* verbatim lpl->res_flags */
    int    res_session;
    unsigned int res_frames;
    unsigned int before_digest;     /* 31-bit payload recovered from ctx[3] */
    unsigned int after_digest;      /* 31-bit FNV over the after inventory */
    unsigned int before_count;      /* always 0 at Phase 3B0 (digest-only persistence) */
    unsigned int after_count;       /* after->entry_count */
    int    digest_changed;          /* 1 iff before_digest != after_digest */
    int    wrote_set;
    int    played_set;
    int    silent_set;
    int    verdict;                 /* LPGSL_V_* */
    /* Classifier passthrough: Phase 3B0 feeds the shared classifier with
     * (empty before, real after). Every row therefore classifies as NEW.
     * The passthrough proves the pipeline reaches the classifier; full
     * per-row enumeration requires richer before-persistence (deferred
     * to Phase 3B1 with a bounded side-file). */
    luaport_gba_save_session_delta_t delta_passthrough;
} luaport_gba_save_session_live_t;

/* ------- entry points (pure RAM, no syscalls, no I/O) ------- */

/* Compute a 32-bit stable digest over a Phase-1 inventory. Deterministic;
 * FNV-1a over every entry's gba_id + sv0_bytes + sv0_fnv32 + sv0_hdr_present
 * + sv0_hdr_fnv32. */
unsigned int luaport_gba_save_session_live_digest(
    const luaport_gba_save_inventory_t *inv);

/* Arm the launch block just before LPL_ACT_LAUNCH. Writes
 * (digest31 | LPGSL_DIGEST_PRESENT) into lpl->ctx[3]. Returns 1 on arm,
 * 0 if lpl or before is NULL (ctx[3] is then zeroed). */
int luaport_gba_save_session_live_arm(struct lpl_block *lpl,
                                       const luaport_gba_save_inventory_t *before);

/* Observe on return. Reads lpl->ctx[3] sentinel + digest, lpl->res_flags,
 * computes the after digest, derives a conservative verdict with
 * fail-closed semantics, and feeds the shared classifier for pipeline
 * continuity. Returns the status code; *out is zero-initialised by the
 * function. */
int luaport_gba_save_session_live_observe(
    const struct lpl_block *lpl,
    const luaport_gba_save_inventory_t *after,
    luaport_gba_save_session_live_t *out);

/* ------- selftest ------- */
typedef struct {
    int    overall_status;
    unsigned int assertions_total;
    unsigned int assertions_pass;
    /* Per-verdict observed counts. */
    unsigned int v_unchanged;
    unsigned int v_changed;
    unsigned int v_changed_no_wrote;
    unsigned int v_not_armed;
    unsigned int v_inconclusive;
    unsigned int v_unavailable;
    unsigned int v_partial_hint;    /* changed .sav / unchanged .hdr case */
} luaport_gba_save_session_live_selftest_t;

int luaport_gba_save_session_live_selftest(
    unsigned long long nonce,
    luaport_gba_save_session_live_selftest_t *out);

#endif /* LUAPORT_GBA_SAVE_SESSION_LIVE_H */
