/* LUAp0rt universal save integration PHASE 3A -- real-save integration
 * BRIDGE: post-session trigger classifier.
 *
 * Pure in-memory diff between two Phase-1 inventories. No syscalls. No
 * allocations. No I/O. Safe to run on any build. See
 * gba_save_session.h for the full safety contract.
 *
 * The classifier implements this truth table per GBA-ID:
 *
 *   before   after   .sav FNV   .hdr FNV   res_flags.WROTE   class
 *   ──────   ─────   ────────   ────────   ───────────────   ─────────────
 *   absent   absent         —          —                  —  (not listed)
 *   absent   present        —          —                any  NEW
 *   present  absent         —          —                any  REMOVED
 *   present  present     same       same                any  UNCHANGED
 *   present  present   changed    changed                  1  COMMITTED
 *   present  present   changed  unchanged                  1  PARTIAL_SAV_ONLY
 *   present  present unchanged    changed                  1  PARTIAL_HDR_ONLY
 *   present  present      any        any                  0  CRASHED  (overrides)
 *
 * `res_flags = 0` globally reclassifies every CHANGED row as CRASHED
 * because the consumer never confirmed exit and the FS state observed
 * may be transient. UNCHANGED rows (no FNV difference) stay UNCHANGED
 * even on crash -- there is nothing to attribute to the session.
 */

#include "gba_save_session.h"
#include "space_r2.h"

/* --- id compare: bounded 16-byte, treats NUL as terminator ------------ */
static int ssd_id_eq(const char *a, const char *b)
{
    for (u32 i = 0; i < 16; i++) {
        if (a[i] != b[i]) return 0;
        if (a[i] == 0) return 1;
    }
    return 1;
}

/* Find the entry in a Phase-1 inventory matching `gba_id`. Returns a
 * pointer into the inventory's entries[] on hit, NULL on miss. */
static const luaport_gba_save_entry_t *ssd_find(const luaport_gba_save_inventory_t *inv,
                                                 const char *gba_id)
{
    if (!inv) return 0;
    for (u32 i = 0; i < inv->entry_count; i++) {
        if (ssd_id_eq(inv->entries[i].gba_id, gba_id)) return &inv->entries[i];
    }
    return 0;
}

/* Reserve or allocate an output row slot for `gba_id`. Returns a
 * pointer to a zeroed row, or NULL if the output cap is reached. */
static luaport_gba_save_session_row_t *ssd_slot(luaport_gba_save_session_delta_t *out,
                                                const char *gba_id)
{
    for (u32 i = 0; i < out->row_count; i++) {
        if (ssd_id_eq(out->rows[i].gba_id, gba_id)) return &out->rows[i];
    }
    if (out->row_count >= LPGSS_MAX_ROWS) return 0;
    luaport_gba_save_session_row_t *r = &out->rows[out->row_count++];
    for (u32 i = 0; i < sizeof(r->gba_id); i++) {
        r->gba_id[i] = gba_id[i];
        if (gba_id[i] == 0) {
            for (u32 j = i + 1; j < sizeof(r->gba_id); j++) r->gba_id[j] = 0;
            break;
        }
    }
    r->universal_id[0] = 0;
    r->class              = LPGSS_UNKNOWN;
    r->before_sav_bytes   = 0; r->before_sav_fnv32 = 0;
    r->before_hdr_bytes   = 0; r->before_hdr_fnv32 = 0;
    r->before_hdr_present = 0;
    r->after_sav_bytes    = 0; r->after_sav_fnv32  = 0;
    r->after_hdr_bytes    = 0; r->after_hdr_fnv32  = 0;
    r->after_hdr_present  = 0;
    return r;
}

static void ssd_bump(luaport_gba_save_session_delta_t *out, int class)
{
    switch (class) {
    case LPGSS_UNCHANGED:        out->unchanged++;    break;
    case LPGSS_COMMITTED:        out->committed++;    break;
    case LPGSS_PARTIAL_SAV_ONLY: out->partial_sav++;  break;
    case LPGSS_PARTIAL_HDR_ONLY: out->partial_hdr++;  break;
    case LPGSS_NEW:              out->new_rows++;     break;
    case LPGSS_REMOVED:          out->removed++;      break;
    case LPGSS_CRASHED:          out->crashed++;      break;
    default: break;
    }
}

int luaport_gba_save_session_classify(const luaport_gba_save_inventory_t *before,
                                      const luaport_gba_save_inventory_t *after,
                                      u32 res_flags,
                                      luaport_gba_save_session_delta_t *out)
{
    if (!out) return LPGS_EINPUT;
    out->status       = LPGS_EINPUT;
    out->res_flags    = res_flags;
    out->row_count    = 0;
    out->unchanged    = 0;
    out->committed    = 0;
    out->partial_sav  = 0;
    out->partial_hdr  = 0;
    out->new_rows     = 0;
    out->removed      = 0;
    out->crashed      = 0;
    for (u32 i = 0; i < LPGSS_MAX_ROWS; i++) {
        out->rows[i].gba_id[0]       = 0;
        out->rows[i].universal_id[0] = 0;
        out->rows[i].class              = LPGSS_UNKNOWN;
        out->rows[i].before_sav_bytes   = 0; out->rows[i].before_sav_fnv32 = 0;
        out->rows[i].before_hdr_bytes   = 0; out->rows[i].before_hdr_fnv32 = 0;
        out->rows[i].before_hdr_present = 0;
        out->rows[i].after_sav_bytes    = 0; out->rows[i].after_sav_fnv32  = 0;
        out->rows[i].after_hdr_bytes    = 0; out->rows[i].after_hdr_fnv32  = 0;
        out->rows[i].after_hdr_present  = 0;
    }
    if (!before || !after) return LPGS_EINPUT;

    const int session_confirmed = (res_flags & LPGSS_RF_WROTE) != 0;

    /* Walk `after` first -- every post-session entry gets a row. */
    for (u32 i = 0; i < after->entry_count; i++) {
        const luaport_gba_save_entry_t *a = &after->entries[i];
        if (a->gba_id[0] == 0) continue;
        const luaport_gba_save_entry_t *b = ssd_find(before, a->gba_id);
        luaport_gba_save_session_row_t *r = ssd_slot(out, a->gba_id);
        if (!r) continue;        /* truncation beyond LPGSS_MAX_ROWS */
        for (u32 c = 0; c < 17; c++) r->universal_id[c] = a->universal_id[c];
        r->after_sav_bytes   = a->sv0_bytes;
        r->after_sav_fnv32   = a->sv0_fnv32;
        r->after_hdr_bytes   = a->sv0_hdr_present ? 32u : 0u;
        r->after_hdr_fnv32   = a->sv0_hdr_fnv32;
        r->after_hdr_present = a->sv0_hdr_present;
        if (b) {
            r->before_sav_bytes   = b->sv0_bytes;
            r->before_sav_fnv32   = b->sv0_fnv32;
            r->before_hdr_bytes   = b->sv0_hdr_present ? 32u : 0u;
            r->before_hdr_fnv32   = b->sv0_hdr_fnv32;
            r->before_hdr_present = b->sv0_hdr_present;
        }
        /* Classify. */
        if (!b) {
            r->class = LPGSS_NEW;
        } else {
            int sav_eq = (r->before_sav_bytes == r->after_sav_bytes &&
                          r->before_sav_fnv32 == r->after_sav_fnv32);
            int hdr_eq = (r->before_hdr_present == r->after_hdr_present &&
                          r->before_hdr_bytes   == r->after_hdr_bytes   &&
                          r->before_hdr_fnv32   == r->after_hdr_fnv32);
            if (sav_eq && hdr_eq) {
                r->class = LPGSS_UNCHANGED;
            } else if (!session_confirmed) {
                /* State moved but the consumer never confirmed exit. */
                r->class = LPGSS_CRASHED;
            } else if (!sav_eq && !hdr_eq) {
                r->class = LPGSS_COMMITTED;
            } else if (!sav_eq && hdr_eq) {
                r->class = LPGSS_PARTIAL_SAV_ONLY;
            } else {
                r->class = LPGSS_PARTIAL_HDR_ONLY;
            }
        }
        ssd_bump(out, r->class);
    }

    /* Walk `before` for entries missing from `after` (REMOVED). */
    for (u32 i = 0; i < before->entry_count; i++) {
        const luaport_gba_save_entry_t *b = &before->entries[i];
        if (b->gba_id[0] == 0) continue;
        if (ssd_find(after, b->gba_id)) continue;
        luaport_gba_save_session_row_t *r = ssd_slot(out, b->gba_id);
        if (!r) continue;
        for (u32 c = 0; c < 17; c++) r->universal_id[c] = b->universal_id[c];
        r->before_sav_bytes   = b->sv0_bytes;
        r->before_sav_fnv32   = b->sv0_fnv32;
        r->before_hdr_bytes   = b->sv0_hdr_present ? 32u : 0u;
        r->before_hdr_fnv32   = b->sv0_hdr_fnv32;
        r->before_hdr_present = b->sv0_hdr_present;
        r->class = LPGSS_REMOVED;
        ssd_bump(out, r->class);
    }
    out->status = LPGS_OK;
    return LPGS_OK;
}

/* ================= selftest ==================================
 *
 * Builds two synthetic Phase-1 inventories entirely in RAM and runs
 * the classifier twice: once with res_flags = WROTE+PLAYED (success
 * run), once with res_flags = 0 (crash run). The six rows cover
 * UNCHANGED, COMMITTED, PARTIAL_SAV, PARTIAL_HDR, NEW, REMOVED in
 * the success run; all four CHANGED rows re-classify to CRASHED in
 * the crash run while UNCHANGED stays UNCHANGED.
 *
 * No I/O. No syscalls. No mount prerequisite. */

/* We do NOT include <string.h>: write a tiny bounded copier instead. */
static void ssd_memzero_inv(luaport_gba_save_inventory_t *inv)
{
    unsigned char *p = (unsigned char *)inv;
    for (u32 i = 0; i < sizeof(*inv); i++) p[i] = 0;
}

LP_R2_STRIP
static void ssd_set_row(luaport_gba_save_inventory_t *inv, u32 idx,
                        const char *id,
                        u32 sav_bytes, u32 sav_fnv,
                        int hdr_present, u32 hdr_fnv)
{
    luaport_gba_save_entry_t *e = &inv->entries[idx];
    for (u32 i = 0; i < sizeof(e->gba_id); i++) {
        e->gba_id[i] = id[i];
        if (id[i] == 0) { for (u32 j = i + 1; j < sizeof(e->gba_id); j++) e->gba_id[j] = 0; break; }
    }
    for (u32 i = 0; i < sizeof(e->universal_id); i++) e->universal_id[i] = 0;
    e->sv0_bytes       = sav_bytes;
    e->sv0_fnv32       = sav_fnv;
    e->sv0_hdr_present = hdr_present;
    e->sv0_hdr_fnv32   = hdr_fnv;
    e->sv0_sav_discovered = (sav_bytes > 0);
    e->sv0_hdr_discovered = hdr_present;
    e->sv0_sav_read_ok    = (sav_bytes > 0);
    e->sv0_hdr_read_ok    = hdr_present;
}

#define ASSERT_U(cond) do { out->assertions_total++; if (cond) out->assertions_pass++; } while (0)

/* SPACE_R1: in a production build (STRIP_INACTIVE_SELFTESTS=1) with GBA_SAVE_SESSION_SELFTEST off this self-test, whose only
   call site in main.c is compiled out by that flag, goes to a section the Makefile drops before the link. */
#if GUIREV2_STRIP_INACTIVE_SELFTESTS && !GUIREV2_GBA_SAVE_SESSION_SELFTEST
__attribute__((section(".luaport_r1_strip")))
#endif
int luaport_gba_save_session_selftest(u64 nonce,
                                      luaport_gba_save_session_selftest_t *out)
{
    if (!out) return LPGS_EINPUT;
    out->overall_status    = LPGS_EINPUT;
    out->assertions_total  = 0;
    out->assertions_pass   = 0;
    out->s_unchanged = out->s_committed = out->s_partial_sav = out->s_partial_hdr = 0;
    out->s_new       = out->s_removed   = out->s_crashed    = 0;
    out->c_unchanged = out->c_committed = out->c_partial_sav = out->c_partial_hdr = 0;
    out->c_new       = out->c_removed   = out->c_crashed    = 0;

    /* Allocate two inventories on the stack (bounded by LPGI_MAX_ENTRIES;
     * each is ~4 KiB on this cap). */
    luaport_gba_save_inventory_t before;
    luaport_gba_save_inventory_t after;
    ssd_memzero_inv(&before);
    ssd_memzero_inv(&after);
    before.sv0_available = 1;
    after.sv0_available  = 1;

    /* Use nonce to parametrise the FNVs so each boot's banner is unique. */
    u32 h = (u32)(nonce ^ (nonce >> 32));
    u32 h2 = h * 0x01000193u + 0x811C9DC5u;
    u32 h3 = h2 * 0x01000193u + 0x811C9DC5u;

    /* Row 0: UNCHANGED  -- same sav + hdr in both */
    ssd_set_row(&before, 0, "AAAA_00000001", 8192, h, 1, h2);
    ssd_set_row(&after,  0, "AAAA_00000001", 8192, h, 1, h2);
    /* Row 1: COMMITTED  -- both FNVs changed */
    ssd_set_row(&before, 1, "BBBB_00000002", 32768, h,  1, h2);
    ssd_set_row(&after,  1, "BBBB_00000002", 32768, h3, 1, h3);
    /* Row 2: PARTIAL_SAV_ONLY -- sav changed, hdr unchanged */
    ssd_set_row(&before, 2, "CCCC_00000003", 65536, h,  1, h2);
    ssd_set_row(&after,  2, "CCCC_00000003", 65536, h3, 1, h2);
    /* Row 3: PARTIAL_HDR_ONLY -- sav unchanged, hdr changed */
    ssd_set_row(&before, 3, "DDDD_00000004", 128,  h, 1, h2);
    ssd_set_row(&after,  3, "DDDD_00000004", 128,  h, 1, h3);
    /* Row 4: NEW -- only in after */
    ssd_set_row(&after,  4, "EEEE_00000005", 512, h, 1, h2);
    /* Row 5: REMOVED -- only in before */
    ssd_set_row(&before, 4, "FFFF_00000006", 256, h, 1, h2);
    before.entry_count = 5;
    after.entry_count  = 5;

    /* ---- success run ---- */
    luaport_gba_save_session_delta_t d1;
    int rc1 = luaport_gba_save_session_classify(&before, &after,
                                                LPGSS_RF_WROTE | LPGSS_RF_PLAYED,
                                                &d1);
    ASSERT_U(rc1 == LPGS_OK);
    out->s_unchanged   = d1.unchanged;
    out->s_committed   = d1.committed;
    out->s_partial_sav = d1.partial_sav;
    out->s_partial_hdr = d1.partial_hdr;
    out->s_new         = d1.new_rows;
    out->s_removed     = d1.removed;
    out->s_crashed     = d1.crashed;
    ASSERT_U(d1.unchanged   == 1);
    ASSERT_U(d1.committed   == 1);
    ASSERT_U(d1.partial_sav == 1);
    ASSERT_U(d1.partial_hdr == 1);
    ASSERT_U(d1.new_rows    == 1);
    ASSERT_U(d1.removed     == 1);
    ASSERT_U(d1.crashed     == 0);
    ASSERT_U(d1.row_count   == 6);

    /* ---- crash run: same inputs, res_flags = 0 ---- */
    luaport_gba_save_session_delta_t d2;
    int rc2 = luaport_gba_save_session_classify(&before, &after, 0u, &d2);
    ASSERT_U(rc2 == LPGS_OK);
    out->c_unchanged   = d2.unchanged;
    out->c_committed   = d2.committed;
    out->c_partial_sav = d2.partial_sav;
    out->c_partial_hdr = d2.partial_hdr;
    out->c_new         = d2.new_rows;
    out->c_removed     = d2.removed;
    out->c_crashed     = d2.crashed;
    /* UNCHANGED + NEW + REMOVED stay as they are even on crash
     * (nothing moved on sav/hdr axes for UNCHANGED; NEW and REMOVED
     * are set-membership differences independent of session state). */
    ASSERT_U(d2.unchanged == 1);
    ASSERT_U(d2.new_rows  == 1);
    ASSERT_U(d2.removed   == 1);
    /* The three CHANGED rows (Rows 1/2/3) all reclassify to CRASHED. */
    ASSERT_U(d2.committed   == 0);
    ASSERT_U(d2.partial_sav == 0);
    ASSERT_U(d2.partial_hdr == 0);
    ASSERT_U(d2.crashed     == 3);

    out->overall_status = (out->assertions_pass == out->assertions_total) ? LPGS_OK : LPGS_EINPUT;
    return out->overall_status;
}
