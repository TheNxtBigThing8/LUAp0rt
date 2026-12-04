/* LUAp0rt universal save integration PHASE 3B0 -- real-session
 * observer. See gba_save_session_live.h for the full safety contract.
 *
 * This translation unit is PURE RAM: no sceKernel* calls, no plat_
 * savedata_* calls, no luaport_save_* file-pipeline calls, no open/
 * read/write. All persistence crosses the launch/return boundary via
 * the launch block's frontend-owned ctx[3] word, which the pinned
 * consumer never touches.
 */

#include "gba_save_session_live.h"
#include "../../include/luaport_launch.h"

/* ---- small FNV-1a helpers (local, no dependency on launch.h's inline) ---- */
static unsigned int gssl_fold_u32(unsigned int h, unsigned int v)
{
    const unsigned char *p = (const unsigned char *)&v;
    for (unsigned int i = 0; i < 4; i++) h = (h ^ p[i]) * 0x01000193u;
    return h;
}

static unsigned int gssl_fold_bytes(unsigned int h, const void *b, unsigned int n)
{
    const unsigned char *p = (const unsigned char *)b;
    for (unsigned int i = 0; i < n; i++) h = (h ^ p[i]) * 0x01000193u;
    return h;
}

/* Bounded 16-byte lexicographic compare that treats NUL as terminator.
 * Returns <0 / 0 / >0 as strcmp would, but never touches memory past
 * the 16-byte id field. */
static int gssl_id_cmp(const char *a, const char *b)
{
    for (unsigned int i = 0; i < 16; i++) {
        unsigned char ca = (unsigned char)a[i];
        unsigned char cb = (unsigned char)b[i];
        if (ca != cb) return (int)ca - (int)cb;
        if (ca == 0) return 0;
    }
    return 0;
}

unsigned int luaport_gba_save_session_live_digest(
    const luaport_gba_save_inventory_t *inv)
{
    unsigned int h = 0x811C9DC5u;
    if (!inv) return 0u;
    u32 n = inv->entry_count;
    if (n > LPGSS_MAX_ROWS) return 0u;      /* defensive: refuse out-of-bounds */
    h = gssl_fold_u32(h, n);

    /* Order-canonicalise before folding so the digest is deterministic
     * regardless of the dirent-walk order Phase-1 happened to record
     * entries in. Bounded insertion sort on an index array (N <= 64,
     * so O(N^2) is at most ~2016 compares of up to 16 bytes each --
     * trivial). The inventory itself is NOT mutated; we only reorder
     * the local index array. */
    unsigned char idx[LPGSS_MAX_ROWS];
    for (u32 i = 0; i < n; i++) idx[i] = (unsigned char)i;
    for (u32 i = 1; i < n; i++) {
        unsigned char k = idx[i];
        int j = (int)i - 1;
        while (j >= 0 &&
               gssl_id_cmp(inv->entries[idx[j]].gba_id,
                           inv->entries[k].gba_id) > 0) {
            idx[j + 1] = idx[j];
            j--;
        }
        idx[j + 1] = k;
    }

    for (u32 i = 0; i < n; i++) {
        const luaport_gba_save_entry_t *e = &inv->entries[idx[i]];
        h = gssl_fold_bytes(h, e->gba_id, 16);
        h = gssl_fold_u32(h, e->sv0_bytes);
        h = gssl_fold_u32(h, e->sv0_fnv32);
        h = gssl_fold_u32(h, (unsigned int)e->sv0_hdr_present);
        h = gssl_fold_u32(h, e->sv0_hdr_fnv32);
    }
    return h;
}

int luaport_gba_save_session_live_arm(struct lpl_block *lpl,
                                       const luaport_gba_save_inventory_t *before)
{
    if (!lpl) return 0;
    if (!before) { lpl->ctx[3] = 0u; return 0; }
    unsigned int d = luaport_gba_save_session_live_digest(before);
    /* Pack: bit 31 = sentinel; bits 0..30 = digest. */
    lpl->ctx[3] = (d & 0x7FFFFFFFu) | LPGSL_DIGEST_PRESENT;
    return 1;
}

static void gssl_zero_out(luaport_gba_save_session_live_t *out)
{
    unsigned char *p = (unsigned char *)out;
    for (unsigned int i = 0; i < sizeof(*out); i++) p[i] = 0;
}

int luaport_gba_save_session_live_observe(
    const struct lpl_block *lpl,
    const luaport_gba_save_inventory_t *after,
    luaport_gba_save_session_live_t *out)
{
    if (!out) return LPGSL_STATUS_UNAVAILABLE;
    gssl_zero_out(out);
    out->status  = LPGSL_STATUS_UNAVAILABLE;
    out->verdict = LPGSL_V_UNAVAILABLE;
    if (!lpl) return LPGSL_STATUS_UNAVAILABLE;

    /* Passthrough: launch block fields (verbatim, no interpretation). */
    out->system      = lpl->system;
    out->res_flags   = lpl->res_flags;
    out->res_session = lpl->res_session;
    out->res_frames  = lpl->res_frames;
    out->wrote_set   = (lpl->res_flags & LPL_RF_WROTE)  ? 1 : 0;
    out->played_set  = (lpl->res_flags & LPL_RF_PLAYED) ? 1 : 0;
    out->silent_set  = (lpl->res_flags & LPL_RF_SILENT) ? 1 : 0;

    /* Before-side: require sentinel bit. */
    unsigned int c3 = lpl->ctx[3];
    if ((c3 & LPGSL_DIGEST_PRESENT) == 0u) {
        out->status  = LPGSL_STATUS_NOT_ARMED;
        out->verdict = LPGSL_V_NOT_ARMED;
        return LPGSL_STATUS_NOT_ARMED;
    }
    out->before_present = 1;
    out->before_digest  = c3 & 0x7FFFFFFFu;

    /* After-side: require a valid inventory. Fail-closed on anything
     * less (no partial guessing). */
    if (!after || after->status != LPGI_OK) {
        out->status  = LPGSL_STATUS_INCONCLUSIVE;
        out->verdict = LPGSL_V_INCONCLUSIVE;
        return LPGSL_STATUS_INCONCLUSIVE;
    }
    out->after_present = 1;
    unsigned int ad = luaport_gba_save_session_live_digest(after);
    out->after_digest  = ad & 0x7FFFFFFFu;
    out->before_count  = 0u;              /* digest-only persistence this REV */
    out->after_count   = after->entry_count;
    out->digest_changed = (out->before_digest != out->after_digest) ? 1 : 0;

    /* Verdict. Conservative: four arms, all non-committal. */
    if (out->digest_changed == 0) {
        out->verdict = LPGSL_V_OBSERVED_UNCHANGED;
    } else if (out->wrote_set) {
        out->verdict = LPGSL_V_OBSERVED_CHANGED;
    } else {
        /* Digest changed, WROTE not set. Do NOT equate this with
         * CRASHED (operator directive: "do not equate an absent WROTE
         * flag with a confirmed crash until its lifecycle and
         * reliability are verified"). */
        out->verdict = LPGSL_V_OBSERVED_CHANGED_NO_WROTE;
    }

    /* Classifier passthrough: feed the shared Phase 3A classify with an
     * empty before + the real after. Every real-after row classifies as
     * NEW; the point is pipeline continuity, not per-row verdict. */
    luaport_gba_save_inventory_t empty_before;
    unsigned char *q = (unsigned char *)&empty_before;
    for (unsigned int i = 0; i < sizeof(empty_before); i++) q[i] = 0;
    empty_before.sv0_available = 1;
    empty_before.status = LPGI_OK;
    (void)luaport_gba_save_session_classify(&empty_before, after,
                                            lpl->res_flags,
                                            &out->delta_passthrough);

    out->observation_complete = 1;
    out->status  = LPGSL_STATUS_OBSERVED;
    return LPGSL_STATUS_OBSERVED;
}

/* ================= selftest ==================================
 *
 * Builds a synthetic lpl_block + before/after inventory pair for every
 * verdict arm and asserts the observer. 100% RAM; no syscalls; no I/O.
 *
 * Arms covered:
 *   1. UNCHANGED digest + WROTE set           -> OBSERVED_UNCHANGED
 *   2. CHANGED digest + WROTE set              -> OBSERVED_CHANGED
 *   3. CHANGED digest + WROTE clear            -> OBSERVED_CHANGED_NO_WROTE
 *   4. No sentinel in ctx[3]                   -> NOT_ARMED
 *   5. Armed but no after inventory            -> INCONCLUSIVE
 *   6. NULL lpl                                -> UNAVAILABLE
 *   7. sav changed / hdr unchanged + WROTE set -> OBSERVED_CHANGED
 *      (verifies the observer does NOT jump to PARTIAL_SAV_ONLY at
 *       the live layer -- adjudication is deferred to a later phase)
 */

#define LIVEASSERT(c) do { out->assertions_total++; if (c) out->assertions_pass++; } while (0)

static void gssl_zero_inv(luaport_gba_save_inventory_t *inv)
{
    unsigned char *p = (unsigned char *)inv;
    for (unsigned int i = 0; i < sizeof(*inv); i++) p[i] = 0;
    inv->sv0_available = 1;
    inv->status = LPGI_OK;
}

static void gssl_zero_lpl(struct lpl_block *lpl)
{
    unsigned char *p = (unsigned char *)lpl;
    for (unsigned int i = 0; i < sizeof(*lpl); i++) p[i] = 0;
    lpl->magic   = LPL_MAGIC;
    lpl->version = LPL_VERSION;
    lpl->size    = LPL_SIZE;
    lpl->tail    = LPL_TAIL;
}

static void gssl_set_entry(luaport_gba_save_inventory_t *inv, unsigned int idx,
                            const char *id,
                            unsigned int sav_bytes, unsigned int sav_fnv,
                            int hdr_present, unsigned int hdr_fnv)
{
    luaport_gba_save_entry_t *e = &inv->entries[idx];
    for (unsigned int i = 0; i < 16; i++) {
        e->gba_id[i] = id[i];
        if (id[i] == 0) {
            for (unsigned int j = i + 1; j < 16; j++) e->gba_id[j] = 0;
            break;
        }
    }
    for (unsigned int i = 0; i < 17; i++) e->universal_id[i] = 0;
    e->sv0_bytes          = sav_bytes;
    e->sv0_fnv32          = sav_fnv;
    e->sv0_hdr_present    = hdr_present;
    e->sv0_hdr_fnv32      = hdr_fnv;
    e->sv0_sav_discovered = (sav_bytes > 0);
    e->sv0_hdr_discovered = hdr_present;
    e->sv0_sav_read_ok    = (sav_bytes > 0);
    e->sv0_hdr_read_ok    = hdr_present;
}

int luaport_gba_save_session_live_selftest(
    unsigned long long nonce,
    luaport_gba_save_session_live_selftest_t *out)
{
    if (!out) return LPGSL_STATUS_UNAVAILABLE;
    unsigned char *p = (unsigned char *)out;
    for (unsigned int i = 0; i < sizeof(*out); i++) p[i] = 0;
    out->overall_status = LPGSL_STATUS_UNAVAILABLE;

    unsigned int h  = (unsigned int)(nonce ^ (nonce >> 32));
    unsigned int h2 = h  * 0x01000193u + 0x811C9DC5u;

    struct lpl_block lpl;
    luaport_gba_save_inventory_t before, after;

    /* ---- Case 1: UNCHANGED digest + WROTE set -> OBSERVED_UNCHANGED ---- */
    gssl_zero_lpl(&lpl);
    gssl_zero_inv(&before);
    gssl_zero_inv(&after);
    gssl_set_entry(&before, 0, "AAAA_00000001", 8192u, h, 1, h2);
    gssl_set_entry(&after,  0, "AAAA_00000001", 8192u, h, 1, h2);
    before.entry_count = 1; after.entry_count = 1;
    (void)luaport_gba_save_session_live_arm(&lpl, &before);
    lpl.res_flags = LPL_RF_WROTE | LPL_RF_PLAYED;
    {
        luaport_gba_save_session_live_t r = {0};
        int s = luaport_gba_save_session_live_observe(&lpl, &after, &r);
        LIVEASSERT(s == LPGSL_STATUS_OBSERVED);
        LIVEASSERT(r.verdict == LPGSL_V_OBSERVED_UNCHANGED);
        LIVEASSERT(r.observation_complete == 1);
        LIVEASSERT(r.digest_changed == 0);
        LIVEASSERT(r.before_digest == r.after_digest);
        LIVEASSERT(r.wrote_set == 1);
        out->v_unchanged++;
    }

    /* ---- Case 2: CHANGED digest + WROTE set -> OBSERVED_CHANGED ---- */
    gssl_zero_lpl(&lpl);
    gssl_zero_inv(&before);
    gssl_zero_inv(&after);
    gssl_set_entry(&before, 0, "BBBB_00000002", 32768u, h, 1, h2);
    gssl_set_entry(&after,  0, "BBBB_00000002", 32768u, h2, 1, h);
    before.entry_count = 1; after.entry_count = 1;
    (void)luaport_gba_save_session_live_arm(&lpl, &before);
    lpl.res_flags = LPL_RF_WROTE | LPL_RF_PLAYED;
    {
        luaport_gba_save_session_live_t r = {0};
        int s = luaport_gba_save_session_live_observe(&lpl, &after, &r);
        LIVEASSERT(s == LPGSL_STATUS_OBSERVED);
        LIVEASSERT(r.verdict == LPGSL_V_OBSERVED_CHANGED);
        LIVEASSERT(r.observation_complete == 1);
        LIVEASSERT(r.digest_changed == 1);
        LIVEASSERT(r.before_digest != r.after_digest);
        out->v_changed++;
    }

    /* ---- Case 3: CHANGED digest + WROTE clear -> OBSERVED_CHANGED_NO_WROTE ---- */
    gssl_zero_lpl(&lpl);
    gssl_zero_inv(&before);
    gssl_zero_inv(&after);
    gssl_set_entry(&before, 0, "CCCC_00000003", 128u, h, 1, h2);
    gssl_set_entry(&after,  0, "CCCC_00000003", 128u, h2, 1, h);
    before.entry_count = 1; after.entry_count = 1;
    (void)luaport_gba_save_session_live_arm(&lpl, &before);
    lpl.res_flags = 0u;           /* no WROTE */
    {
        luaport_gba_save_session_live_t r = {0};
        int s = luaport_gba_save_session_live_observe(&lpl, &after, &r);
        LIVEASSERT(s == LPGSL_STATUS_OBSERVED);
        LIVEASSERT(r.verdict == LPGSL_V_OBSERVED_CHANGED_NO_WROTE);
        LIVEASSERT(r.wrote_set == 0);
        LIVEASSERT(r.digest_changed == 1);
        out->v_changed_no_wrote++;
    }

    /* ---- Case 4: no sentinel -> NOT_ARMED ---- */
    gssl_zero_lpl(&lpl);               /* ctx[3] stays 0 */
    gssl_zero_inv(&after);
    after.entry_count = 0;
    lpl.res_flags = LPL_RF_WROTE;
    {
        luaport_gba_save_session_live_t r = {0};
        int s = luaport_gba_save_session_live_observe(&lpl, &after, &r);
        LIVEASSERT(s == LPGSL_STATUS_NOT_ARMED);
        LIVEASSERT(r.verdict == LPGSL_V_NOT_ARMED);
        LIVEASSERT(r.observation_complete == 0);
        LIVEASSERT(r.before_present == 0);
        out->v_not_armed++;
    }

    /* ---- Case 5: armed but no after -> INCONCLUSIVE ---- */
    gssl_zero_lpl(&lpl);
    gssl_zero_inv(&before);
    before.entry_count = 0;
    (void)luaport_gba_save_session_live_arm(&lpl, &before);
    lpl.res_flags = LPL_RF_WROTE;
    {
        luaport_gba_save_session_live_t r = {0};
        int s = luaport_gba_save_session_live_observe(&lpl,
                                                      (const luaport_gba_save_inventory_t *)0,
                                                      &r);
        LIVEASSERT(s == LPGSL_STATUS_INCONCLUSIVE);
        LIVEASSERT(r.verdict == LPGSL_V_INCONCLUSIVE);
        LIVEASSERT(r.observation_complete == 0);
        LIVEASSERT(r.after_present == 0);
        out->v_inconclusive++;
    }

    /* ---- Case 6: NULL lpl -> UNAVAILABLE ---- */
    {
        luaport_gba_save_session_live_t r = {0};
        int s = luaport_gba_save_session_live_observe(
                     (const struct lpl_block *)0, &after, &r);
        LIVEASSERT(s == LPGSL_STATUS_UNAVAILABLE);
        LIVEASSERT(r.verdict == LPGSL_V_UNAVAILABLE);
        out->v_unavailable++;
    }

    /* ---- Case 7: sav changed / hdr unchanged + WROTE set -> OBSERVED_CHANGED
     *
     * Directive invariant: the LIVE observer does NOT jump to a
     * PARTIAL_SAV_ONLY verdict. The directive is explicit: "A changed
     * .sav with an unchanged .hdr must not automatically be treated as
     * a failed transaction." At this layer we report CHANGED and defer. */
    gssl_zero_lpl(&lpl);
    gssl_zero_inv(&before);
    gssl_zero_inv(&after);
    gssl_set_entry(&before, 0, "DDDD_00000004", 1024u, h, 1, h2);
    gssl_set_entry(&after,  0, "DDDD_00000004", 1024u, h2, 1, h2); /* sav changed, hdr same */
    before.entry_count = 1; after.entry_count = 1;
    (void)luaport_gba_save_session_live_arm(&lpl, &before);
    lpl.res_flags = LPL_RF_WROTE;
    {
        luaport_gba_save_session_live_t r = {0};
        int s = luaport_gba_save_session_live_observe(&lpl, &after, &r);
        LIVEASSERT(s == LPGSL_STATUS_OBSERVED);
        LIVEASSERT(r.verdict == LPGSL_V_OBSERVED_CHANGED);
        LIVEASSERT(r.digest_changed == 1);
        /* The verdict is NOT "partial_sav_only" at the live layer. The
         * synthetic classifier would have called it PARTIAL_SAV_ONLY,
         * but at this layer we report CHANGED and defer. */
        out->v_partial_hint++;
    }

    /* ---- Case 8: digest is deterministic regardless of entry order
     *
     * Operator directive 2026-11-15 Phase 3B0 audit: "Confirm it is
     * deterministic for an unchanged inventory, regardless of directory
     * enumeration order." Build two inventories with the SAME four rows
     * but inserted in different orders, assert the digest is identical. */
    {
        luaport_gba_save_inventory_t a, b;
        gssl_zero_inv(&a);
        gssl_zero_inv(&b);
        /* Same four rows, inserted in two different orders. */
        gssl_set_entry(&a, 0, "AAAA_00000001", 8192u, h, 1, h2);
        gssl_set_entry(&a, 1, "BBBB_00000002", 4096u, h2, 1, h);
        gssl_set_entry(&a, 2, "CCCC_00000003", 16384u, h, 0, 0);
        gssl_set_entry(&a, 3, "DDDD_00000004", 32768u, h2, 1, h2);
        gssl_set_entry(&b, 0, "DDDD_00000004", 32768u, h2, 1, h2);
        gssl_set_entry(&b, 1, "AAAA_00000001", 8192u, h, 1, h2);
        gssl_set_entry(&b, 2, "CCCC_00000003", 16384u, h, 0, 0);
        gssl_set_entry(&b, 3, "BBBB_00000002", 4096u, h2, 1, h);
        a.entry_count = 4; b.entry_count = 4;
        unsigned int da = luaport_gba_save_session_live_digest(&a);
        unsigned int db = luaport_gba_save_session_live_digest(&b);
        LIVEASSERT(da == db);
        /* And it must differ when an actual field changes (anti-null). */
        b.entries[0].sv0_fnv32 ^= 1u;
        unsigned int db2 = luaport_gba_save_session_live_digest(&b);
        LIVEASSERT(db2 != da);
    }

    out->overall_status = (out->assertions_pass == out->assertions_total)
                            ? 0
                            : LPGSL_STATUS_INCONCLUSIVE;
    return out->overall_status;
}
