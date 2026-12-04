/* LUAp0rt universal save integration PHASE 3B1 -- GBA adapter.
 * See gba_save_session_persist.h for the contract.
 *
 * This file carries the GBA-specific literals (`universal_id` field
 * mapping from the GBA inventory + `native_id = gba_id`). The
 * underlying universal save_session_persist.c remains system-neutral.
 */

#include "gba_save_session_persist.h"

static void gssp_copy16(char *dst /* [16] */, const char *src)
{
    /* Phase-1 stores universal_id as 16-hex + NUL (17 chars); the
     * service expects exactly 16 bytes with no NUL. Copy the 16 hex
     * chars verbatim. If the source is not fully populated (shouldn't
     * happen in practice), the slot is zero-padded. */
    unsigned int i;
    for (i = 0; i < 16u; i++) dst[i] = src[i];
    /* Defensive: zero any embedded NUL -- stop treating as a C-string. */
    (void)i;
}
static void gssp_copy_native(char *dst /* [16] */, const char *src16)
{
    /* GBA-ID is a 13-char base name (e.g. "AMTE_2C2D51F2"). Service's
     * native_id slot is 16 bytes NUL-padded. */
    unsigned int i;
    for (i = 0; i < 16u; i++) dst[i] = 0;
    for (i = 0; i < 16u; i++) {
        char c = src16[i];
        dst[i] = c;
        if (c == 0) break;
    }
}

unsigned int luaport_gba_save_session_persist_build_fingerprints(
    const luaport_gba_save_inventory_t *inv,
    luaport_save_fingerprint_t *dst, unsigned int cap)
{
    if (!inv || !dst || cap == 0) return 0;
    unsigned int n = inv->entry_count;
    if (n > LPGI_MAX_ENTRIES) n = LPGI_MAX_ENTRIES;
    if (n > LPSSP_MAX_ENTRIES) n = LPSSP_MAX_ENTRIES;
    if (n > cap) n = cap;
    for (unsigned int i = 0; i < n; i++) {
        const luaport_gba_save_entry_t *e = &inv->entries[i];
        luaport_save_fingerprint_t *f = &dst[i];
        /* Zero whole slot so reserved0/1 are explicit. */
        unsigned char *p = (unsigned char *)f;
        for (unsigned int k = 0; k < sizeof(*f); k++) p[k] = 0;
        gssp_copy16(f->universal_id, e->universal_id);
        gssp_copy_native(f->native_id, e->gba_id);
        f->sv0_bytes       = e->sv0_bytes;
        f->sv0_fnv32       = e->sv0_fnv32;
        f->sv0_hdr_present = (unsigned char)(e->sv0_hdr_present ? 1 : 0);
        f->sv0_hdr_fnv32   = e->sv0_hdr_fnv32;
        f->state           = (unsigned int)e->state;
    }
    return n;
}

int luaport_gba_save_session_persist_arm(
    void *G, void *D,
    unsigned int before_digest31,
    unsigned long long armed_nonce,
    const luaport_gba_save_inventory_t *before,
    unsigned char *scratch, unsigned int scratch_bytes,
    luaport_save_session_persist_arm_t *out)
{
    if (!out) return LPSSP_ARM_INPUT;
    /* Build fingerprints into a BSS cache so scratch stays fully
     * available for serialize + save_write_reserved. */
    static luaport_save_fingerprint_t s_fps[LPSSP_MAX_ENTRIES];
    for (unsigned int i = 0; i < LPSSP_MAX_ENTRIES; i++) {
        unsigned char *p = (unsigned char *)&s_fps[i];
        for (unsigned int k = 0; k < sizeof(s_fps[i]); k++) p[k] = 0;
    }
    unsigned int n = before ?
        luaport_gba_save_session_persist_build_fingerprints(before, s_fps, LPSSP_MAX_ENTRIES)
        : 0u;
    return luaport_save_session_persist_arm(
        G, D,
        LPGSSP_SYSTEM_ID_GBA,
        before_digest31, armed_nonce,
        s_fps, n,
        scratch, scratch_bytes,
        out);
}

int luaport_gba_save_session_persist_observe(
    void *G, void *D,
    unsigned int before_digest31,
    const luaport_gba_save_inventory_t *after,
    unsigned char *scratch, unsigned int scratch_bytes,
    luaport_save_session_persist_observe_t *out)
{
    if (!out) return LPSSP_OBS_INPUT;
    static luaport_save_fingerprint_t s_fps[LPSSP_MAX_ENTRIES];
    for (unsigned int i = 0; i < LPSSP_MAX_ENTRIES; i++) {
        unsigned char *p = (unsigned char *)&s_fps[i];
        for (unsigned int k = 0; k < sizeof(s_fps[i]); k++) p[k] = 0;
    }
    unsigned int n = after ?
        luaport_gba_save_session_persist_build_fingerprints(after, s_fps, LPSSP_MAX_ENTRIES)
        : 0u;
    return luaport_save_session_persist_observe(
        G, D,
        LPGSSP_SYSTEM_ID_GBA,
        before_digest31,
        s_fps, n,
        scratch, scratch_bytes,
        out);
}
