#ifndef LUAPORT_GBA_SAVE_SESSION_H
#define LUAPORT_GBA_SAVE_SESSION_H

/* LUAp0rt universal save integration PHASE 3A -- real-save integration
 * BRIDGE.
 *
 * This translation unit holds the POST-SESSION TRIGGER CLASSIFIER: a
 * pure in-memory diff between two Phase-1 inventories (pre-session vs
 * post-session) combined with the launch-block res_flags signal. It
 * answers one question per GBA-ID: did this session COMMIT a changed
 * save, leave it UNCHANGED, FAIL mid-commit, or CRASH?
 *
 * SCOPE (what Phase 3A does):
 *   1. Define classification codes for every post-session outcome.
 *   2. Provide a pure-data diff function taking (before, after,
 *      res_flags) -> per-entry classification.
 *   3. Provide a disposable in-memory selftest that builds two
 *      synthetic inventories (6 rows exercising every classification
 *      arm) and verifies the diff. NO FILE SYSTEM I/O.
 *   4. Reusable for SNES / PS1 / DC / future consumers: the diff takes
 *      generic `luaport_gba_save_inventory_t` structs; the system-name
 *      tag is a caller-chosen label.
 *
 * SCOPE (what Phase 3A does NOT do):
 *   - No real-save mirror writes. /luaport_usb/saves/gba/* is NOT
 *     touched by this module. The actual mirror write path requires
 *     separate operator authorization and lives in a future Phase 3B.
 *   - No modification of the pinned consumer. The trigger reads
 *     `launch_block.res_flags` (already written by the consumer) and
 *     the /savedata0/gba filesystem (already read by Phase 1 FIX1); no
 *     new consumer hook is needed.
 *   - No RW mount of /savedata0. The classifier consumes two inventory
 *     snapshots already produced by Phase 1's strictly-RO probe.
 *
 * PAIR INTEGRITY (operator directive 7):
 *   The pinned gba_savefile writes .sav FIRST, then .hdr (the header is
 *   the commit marker). A crash between the two leaves .sav-changed,
 *   .hdr-unchanged, which the classifier reports as
 *   LPGSS_PARTIAL_SAV_ONLY. Phase 2's fixture proved per-half promote-
 *   from-backup; it did NOT prove atomic two-file transactions, so this
 *   module does NOT assume them.
 */

#include "gba_save_inventory.h"

/* Session-state classifications. */
#define LPGSS_UNKNOWN            0   /* diff not performed on this row yet */
#define LPGSS_UNCHANGED          1   /* both sav + hdr FNVs identical pre/post */
#define LPGSS_COMMITTED          2   /* both sav + hdr FNVs changed (atomic-looking) */
#define LPGSS_PARTIAL_SAV_ONLY   3   /* sav FNV changed, hdr unchanged (crash between sav write and hdr write) */
#define LPGSS_PARTIAL_HDR_ONLY   4   /* hdr FNV changed, sav unchanged (anomaly; shouldn't happen from pinned flow) */
#define LPGSS_NEW                5   /* present in after only (first save for this ROM) */
#define LPGSS_REMOVED            6   /* present in before only (unexpected) */
#define LPGSS_CRASHED            7   /* session did not report WROTE even though inventory changed */

/* Session outcome codes (overall). */
#define LPGS_OK                  0
#define LPGS_EINPUT             -1

/* Launch-block res_flags bits (mirror of native/include/luaport_launch.h). */
#define LPGSS_RF_WROTE          0x1u
#define LPGSS_RF_PLAYED         0x2u
#define LPGSS_RF_SILENT         0x4u

/* Maximum number of per-row classifications the diff can carry. Bounded
 * by the Phase-1 inventory cap. */
#define LPGSS_MAX_ROWS           LPGI_MAX_ENTRIES

typedef struct {
    char gba_id[16];           /* GBA-ID, NUL-padded */
    char universal_id[17];     /* 16-hex FRONTEND-ID derived from GBA-ID */
    int  class;                /* LPGSS_* */
    /* Pre-session observations (0 if absent). */
    u32  before_sav_bytes;
    u32  before_sav_fnv32;
    u32  before_hdr_bytes;
    u32  before_hdr_fnv32;
    int  before_hdr_present;
    /* Post-session observations (0 if absent). */
    u32  after_sav_bytes;
    u32  after_sav_fnv32;
    u32  after_hdr_bytes;
    u32  after_hdr_fnv32;
    int  after_hdr_present;
} luaport_gba_save_session_row_t;

typedef struct {
    int    status;             /* LPGS_* */
    u32    res_flags;          /* launch_block.res_flags observed post-session */
    u32    row_count;          /* valid rows in rows[] */
    /* Per-class counts */
    u32    unchanged;
    u32    committed;
    u32    partial_sav;
    u32    partial_hdr;
    u32    new_rows;
    u32    removed;
    u32    crashed;
    luaport_gba_save_session_row_t rows[LPGSS_MAX_ROWS];
} luaport_gba_save_session_delta_t;

/* Classify every GBA-ID across the two inventory snapshots.
 *
 * `before` and `after` are Phase-1 inventories from the strictly-RO
 * inventory probe. `res_flags` is the launch-block
 * res_flags observed after the consumer returned (0 for a crashed or
 * never-launched session). `out` is zero-initialised by the function
 * before any work. Returns LPGS_OK on success, LPGS_EINPUT if any
 * argument is NULL. */
int luaport_gba_save_session_classify(const luaport_gba_save_inventory_t *before,
                                      const luaport_gba_save_inventory_t *after,
                                      u32 res_flags,
                                      luaport_gba_save_session_delta_t *out);

/* Disposable in-memory selftest.
 *
 * Builds two synthetic inventories (6 rows exercising every class arm:
 * UNCHANGED, COMMITTED, PARTIAL_SAV_ONLY, PARTIAL_HDR_ONLY, NEW,
 * REMOVED, plus a CRASHED case run with res_flags=0), runs the diff,
 * asserts every per-class count. NO FILE I/O, NO USB, NO /savedata0 --
 * strictly RAM. Suitable for boot-time self-verification on any build.
 *
 * `nonce` seeds the synthetic FNVs so each boot is distinguishable in
 * the UDP banner. `out` carries the aggregated selftest result. */
#define LUAPORT_GBA_SAVE_SESSION_SELFTEST_ROWS  6u

typedef struct {
    int    overall_status;     /* LPGS_OK iff every assertion held */
    u32    assertions_total;
    u32    assertions_pass;
    /* Per-class observed counts in the SUCCESS run (res_flags=WROTE+PLAYED). */
    u32    s_unchanged;
    u32    s_committed;
    u32    s_partial_sav;
    u32    s_partial_hdr;
    u32    s_new;
    u32    s_removed;
    u32    s_crashed;
    /* Same counts in the CRASH run (res_flags=0). */
    u32    c_unchanged;
    u32    c_committed;
    u32    c_partial_sav;
    u32    c_partial_hdr;
    u32    c_new;
    u32    c_removed;
    u32    c_crashed;
} luaport_gba_save_session_selftest_t;

int luaport_gba_save_session_selftest(u64 nonce,
                                      luaport_gba_save_session_selftest_t *out);

#endif /* LUAPORT_GBA_SAVE_SESSION_H */
