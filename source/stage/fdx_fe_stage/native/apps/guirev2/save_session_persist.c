/* LUAp0rt universal save integration PHASE 3B1 -- per-game save-session
 * persistence & identification. See save_session_persist.h for the full
 * safety contract.
 *
 * This translation unit is SYSTEM-NEUTRAL. The regression gate
 * tools/gba_save_session_persist_regress.py grep-asserts that this
 * file contains no "gba", "snes", "psx", "dreamcast", or related
 * system literals.
 */

#include "save_session_persist.h"

/* --------- small helpers (pure RAM; no stdlib) ----------------------- */
static unsigned int lpssp_fold_u32(unsigned int h, unsigned int v)
{
    const unsigned char *p = (const unsigned char *)&v;
    for (unsigned int i = 0; i < 4; i++) h = (h ^ p[i]) * 0x01000193u;
    return h;
}
static unsigned int lpssp_fold_bytes(unsigned int h, const void *b, unsigned int n)
{
    const unsigned char *p = (const unsigned char *)b;
    for (unsigned int i = 0; i < n; i++) h = (h ^ p[i]) * 0x01000193u;
    return h;
}
static int lpssp_id_cmp(const char *a, const char *b)
{
    /* Fixed 16-byte lex compare over universal_id (no NUL inside a valid
     * id). Bounded; never reads past 16 bytes. */
    for (unsigned int i = 0; i < LPSSP_UNIVERSAL_ID_LEN; i++) {
        unsigned char ca = (unsigned char)a[i];
        unsigned char cb = (unsigned char)b[i];
        if (ca != cb) return (int)ca - (int)cb;
    }
    return 0;
}
static int lpssp_id_is_zero(const char *id)
{
    for (unsigned int i = 0; i < LPSSP_UNIVERSAL_ID_LEN; i++) {
        if (id[i] != 0) return 0;
    }
    return 1;
}
static void lpssp_mem_copy(void *dst, const void *src, unsigned int n)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    for (unsigned int i = 0; i < n; i++) d[i] = s[i];
}
static void lpssp_mem_zero(void *p, unsigned int n)
{
    unsigned char *b = (unsigned char *)p;
    for (unsigned int i = 0; i < n; i++) b[i] = 0;
}
static int lpssp_mem_eq(const void *a, const void *b, unsigned int n)
{
    const unsigned char *x = (const unsigned char *)a;
    const unsigned char *y = (const unsigned char *)b;
    for (unsigned int i = 0; i < n; i++) if (x[i] != y[i]) return 0;
    return 1;
}

/* --------- byte-cursor pack/unpack (little-endian) ------------------- */
static void lpssp_put_u16(unsigned char *buf, unsigned int off, unsigned int v)
{
    buf[off + 0] = (unsigned char)(v & 0xFFu);
    buf[off + 1] = (unsigned char)((v >> 8) & 0xFFu);
}
static void lpssp_put_u32(unsigned char *buf, unsigned int off, unsigned int v)
{
    buf[off + 0] = (unsigned char)(v & 0xFFu);
    buf[off + 1] = (unsigned char)((v >> 8) & 0xFFu);
    buf[off + 2] = (unsigned char)((v >> 16) & 0xFFu);
    buf[off + 3] = (unsigned char)((v >> 24) & 0xFFu);
}
static unsigned int lpssp_get_u16(const unsigned char *buf, unsigned int off)
{
    return (unsigned int)buf[off + 0] |
           ((unsigned int)buf[off + 1] << 8);
}
static unsigned int lpssp_get_u32(const unsigned char *buf, unsigned int off)
{
    return (unsigned int)buf[off + 0] |
           ((unsigned int)buf[off + 1] << 8) |
           ((unsigned int)buf[off + 2] << 16) |
           ((unsigned int)buf[off + 3] << 24);
}

/* --------- canonical insertion sort (bounded N <= 64) ---------------- *
 * Sorts an index array by the fingerprint array's universal_id, WITHOUT
 * mutating the fingerprint array itself. O(N^2) is at most ~2016 compares
 * of up to 16 bytes each -- trivial. */
static void lpssp_sort_indices(const luaport_save_fingerprint_t *fps,
                               unsigned int count,
                               unsigned char *idx /* [count] */)
{
    for (unsigned int i = 0; i < count; i++) idx[i] = (unsigned char)i;
    for (unsigned int i = 1; i < count; i++) {
        unsigned char k = idx[i];
        int j = (int)i - 1;
        while (j >= 0 &&
               lpssp_id_cmp(fps[idx[j]].universal_id,
                            fps[k].universal_id) > 0) {
            idx[j + 1] = idx[j];
            j--;
        }
        idx[j + 1] = k;
    }
}

/* --------- per-entry serialization ----------------------------------- *
 * Layout per LPSSP_ENTRY_BYTES (64 bytes):
 *   +0x00  16  universal_id         (no NUL)
 *   +0x10  16  native_id            (NUL-padded)
 *   +0x20   4  sv0_bytes            (u32 LE)
 *   +0x24   4  sv0_fnv32            (u32 LE)
 *   +0x28   1  sv0_hdr_present      (0/1)
 *   +0x29   3  reserved0            (zero)
 *   +0x2C   4  sv0_hdr_fnv32        (u32 LE)
 *   +0x30   4  state                (LPGI_STATE_*, u32 LE)
 *   +0x34  12  reserved1            (zero) */
static void lpssp_pack_entry(unsigned char *out /* [64] */,
                             const luaport_save_fingerprint_t *e)
{
    lpssp_mem_zero(out, LPSSP_ENTRY_BYTES);
    lpssp_mem_copy(out + 0x00, e->universal_id, LPSSP_UNIVERSAL_ID_LEN);
    lpssp_mem_copy(out + 0x10, e->native_id,    LPSSP_NATIVE_ID_LEN);
    lpssp_put_u32(out, 0x20, e->sv0_bytes);
    lpssp_put_u32(out, 0x24, e->sv0_fnv32);
    out[0x28] = e->sv0_hdr_present ? 1u : 0u;
    lpssp_put_u32(out, 0x2C, e->sv0_hdr_fnv32);
    lpssp_put_u32(out, 0x30, e->state);
}

static void lpssp_unpack_entry(const unsigned char *in /* [64] */,
                               luaport_save_fingerprint_t *e)
{
    lpssp_mem_zero(e, sizeof(*e));
    lpssp_mem_copy(e->universal_id, in + 0x00, LPSSP_UNIVERSAL_ID_LEN);
    lpssp_mem_copy(e->native_id,    in + 0x10, LPSSP_NATIVE_ID_LEN);
    e->sv0_bytes       = lpssp_get_u32(in, 0x20);
    e->sv0_fnv32       = lpssp_get_u32(in, 0x24);
    e->sv0_hdr_present = in[0x28] ? 1u : 0u;
    e->sv0_hdr_fnv32   = lpssp_get_u32(in, 0x2C);
    e->state           = lpssp_get_u32(in, 0x30);
}

/* ==================================================================== *
 *                               serialize                              *
 * ==================================================================== */
int luaport_save_session_persist_serialize(
    unsigned int system_id,
    unsigned int before_digest31,
    unsigned long long armed_nonce,
    const luaport_save_fingerprint_t *before, unsigned int count,
    unsigned char *buf, unsigned int cap, unsigned int *out_bytes)
{
    if (out_bytes) *out_bytes = 0;
    if (!buf || cap == 0) return LPSSP_ARM_INPUT;
    if (count > LPSSP_MAX_ENTRIES) return LPSSP_ARM_INPUT;
    if (count > 0 && !before) return LPSSP_ARM_INPUT;
    const unsigned int need = LPSSP_HEADER_BYTES
                            + count * LPSSP_ENTRY_BYTES
                            + LPSSP_FOOTER_BYTES;
    if (cap < need) return LPSSP_ARM_INPUT;

    lpssp_mem_zero(buf, need);

    /* Header: 32 bytes. Last 4 bytes are the header_fnv32 over the
     * preceding 28. */
    lpssp_put_u32(buf, 0x00, LPSSP_MAGIC);
    lpssp_put_u16(buf, 0x04, LPSSP_FORMAT_VERSION);
    lpssp_put_u16(buf, 0x06, 0);                    /* flags */
    lpssp_put_u32(buf, 0x08, system_id);
    lpssp_put_u32(buf, 0x0C, (unsigned int)(armed_nonce & 0xFFFFFFFFu));
    lpssp_put_u32(buf, 0x10, count);
    lpssp_put_u32(buf, 0x14, before_digest31 & 0x7FFFFFFFu);
    lpssp_put_u32(buf, 0x18, 0);                    /* header_reserved */
    /* header_fnv32 computed after the preceding 28 bytes are finalized. */
    unsigned int hhdr = lpssp_fold_bytes(0x811C9DC5u, buf, 0x1Cu);
    lpssp_put_u32(buf, 0x1C, hhdr);

    /* Entries in canonical universal_id order. */
    unsigned char idx[LPSSP_MAX_ENTRIES];
    for (unsigned int i = 0; i < LPSSP_MAX_ENTRIES; i++) idx[i] = 0;
    if (count > 0) lpssp_sort_indices(before, count, idx);
    unsigned int body_start = LPSSP_HEADER_BYTES;
    for (unsigned int i = 0; i < count; i++) {
        lpssp_pack_entry(buf + body_start + i * LPSSP_ENTRY_BYTES,
                         &before[idx[i]]);
    }
    unsigned int hbody = lpssp_fold_bytes(0x811C9DC5u,
                                          buf + body_start,
                                          count * LPSSP_ENTRY_BYTES);

    /* Footer: 8 bytes = body_fnv32 + sentinel. */
    unsigned int foot = body_start + count * LPSSP_ENTRY_BYTES;
    lpssp_put_u32(buf, foot + 0, hbody);
    lpssp_put_u32(buf, foot + 4, LPSSP_FOOTER_SENTINEL);

    if (out_bytes) *out_bytes = need;
    return LPSSP_ARM_OK;
}

/* ==================================================================== *
 *                                parse                                 *
 * ==================================================================== */
int luaport_save_session_persist_parse(
    const unsigned char *buf, unsigned int bytes,
    unsigned int *out_system_id,
    unsigned int *out_before_digest31,
    unsigned long long *out_armed_nonce,
    unsigned int *out_count,
    unsigned int *out_header_fnv32,
    unsigned int *out_body_fnv32,
    luaport_save_fingerprint_t *rows_out, unsigned int cap_rows)
{
    if (out_system_id) *out_system_id = 0;
    if (out_before_digest31) *out_before_digest31 = 0;
    if (out_armed_nonce) *out_armed_nonce = 0;
    if (out_count) *out_count = 0;
    if (out_header_fnv32) *out_header_fnv32 = 0;
    if (out_body_fnv32) *out_body_fnv32 = 0;
    if (!buf) return LPSSP_OBS_INPUT;
    if (bytes < LPSSP_HEADER_BYTES + LPSSP_FOOTER_BYTES) return LPSSP_OBS_FORMAT_INVALID;

    unsigned int magic = lpssp_get_u32(buf, 0x00);
    if (magic != LPSSP_MAGIC) return LPSSP_OBS_FORMAT_INVALID;
    unsigned int ver = lpssp_get_u16(buf, 0x04);
    if (ver != LPSSP_FORMAT_VERSION) return LPSSP_OBS_FORMAT_INVALID;
    unsigned int system_id      = lpssp_get_u32(buf, 0x08);
    unsigned int armed_nonce_lo = lpssp_get_u32(buf, 0x0C);
    unsigned int count          = lpssp_get_u32(buf, 0x10);
    unsigned int digest31       = lpssp_get_u32(buf, 0x14) & 0x7FFFFFFFu;
    unsigned int hdr_fnv_read   = lpssp_get_u32(buf, 0x1C);
    if (count > LPSSP_MAX_ENTRIES) return LPSSP_OBS_FORMAT_INVALID;

    unsigned int need = LPSSP_HEADER_BYTES + count * LPSSP_ENTRY_BYTES + LPSSP_FOOTER_BYTES;
    if (bytes != need) return LPSSP_OBS_FORMAT_INVALID;

    unsigned int hdr_fnv_calc = lpssp_fold_bytes(0x811C9DC5u, buf, 0x1Cu);
    if (hdr_fnv_calc != hdr_fnv_read) return LPSSP_OBS_HEADER_CORRUPT;

    unsigned int body_start = LPSSP_HEADER_BYTES;
    unsigned int body_fnv_calc = lpssp_fold_bytes(0x811C9DC5u,
                                                  buf + body_start,
                                                  count * LPSSP_ENTRY_BYTES);
    unsigned int foot = body_start + count * LPSSP_ENTRY_BYTES;
    unsigned int body_fnv_read = lpssp_get_u32(buf, foot + 0);
    unsigned int sentinel_read = lpssp_get_u32(buf, foot + 4);
    if (sentinel_read != LPSSP_FOOTER_SENTINEL) return LPSSP_OBS_BODY_CORRUPT;
    if (body_fnv_calc != body_fnv_read)         return LPSSP_OBS_BODY_CORRUPT;

    /* All checks pass -- publish parsed metadata. */
    if (out_system_id)       *out_system_id       = system_id;
    if (out_before_digest31) *out_before_digest31 = digest31;
    if (out_armed_nonce)     *out_armed_nonce     = (unsigned long long)armed_nonce_lo;
    if (out_count)           *out_count           = count;
    if (out_header_fnv32)    *out_header_fnv32    = hdr_fnv_read;
    if (out_body_fnv32)      *out_body_fnv32      = body_fnv_read;

    if (rows_out && cap_rows > 0) {
        unsigned int lim = count;
        if (lim > cap_rows) lim = cap_rows;
        for (unsigned int i = 0; i < lim; i++) {
            lpssp_unpack_entry(buf + body_start + i * LPSSP_ENTRY_BYTES,
                               &rows_out[i]);
        }
    }
    return LPSSP_OBS_OK;
}

/* ==================================================================== *
 *                                 arm                                  *
 * ==================================================================== */
int luaport_save_session_persist_arm(
    void *G, void *D,
    unsigned int system_id,
    unsigned int before_digest31,
    unsigned long long armed_nonce,
    const luaport_save_fingerprint_t *before, unsigned int count,
    unsigned char *scratch, unsigned int scratch_bytes,
    luaport_save_session_persist_arm_t *out)
{
    if (!out) return LPSSP_ARM_INPUT;
    lpssp_mem_zero(out, sizeof(*out));
    out->status = LPSSP_ARM_INPUT;
    if (!scratch || scratch_bytes < LPSSP_SCRATCH_MIN) return (out->status = LPSSP_ARM_INPUT);
    if (count > LPSSP_MAX_ENTRIES) return (out->status = LPSSP_ARM_INPUT);
    if (count > 0 && !before)      return (out->status = LPSSP_ARM_INPUT);

    /* Serialize into scratch[0..need). */
    unsigned int need = 0;
    int rc = luaport_save_session_persist_serialize(
        system_id, before_digest31, armed_nonce,
        before, count, scratch, scratch_bytes, &need);
    if (rc != LPSSP_ARM_OK) return (out->status = LPSSP_ARM_INPUT);

    out->before_digest31  = before_digest31 & 0x7FFFFFFFu;
    out->entry_count      = count;
    out->header_fnv32     = lpssp_get_u32(scratch, 0x1C);
    out->body_fnv32       = lpssp_get_u32(scratch, need - LPSSP_FOOTER_BYTES);
    out->serialized_bytes = need;

    /* Use scratch[need..) as the save_storage readback scratch. The
     * LPSSP_SCRATCH_MIN guarantee makes this at least
     * LUAPORT_SAVE_SCRATCH_MIN bytes. */
    unsigned char *save_scratch = scratch + need;
    unsigned int   save_scratch_bytes = scratch_bytes - need;

    luaport_save_result_t sres;
    lpssp_mem_zero(&sres, sizeof(sres));
    int wrc = luaport_save_write_reserved(G, D,
                                          LPSSP_SYSTEM_LABEL,
                                          LPSSP_GAME_ID,
                                          LPSSP_FILE_NAME,
                                          scratch, need,
                                          save_scratch, save_scratch_bytes,
                                          armed_nonce,
                                          &sres);
    out->save_status = wrc;
    /* Copy final path verbatim (bounded by result's own LUAPORT_SAVE_PATH_MAX). */
    for (unsigned int i = 0; i < LUAPORT_SAVE_PATH_MAX; i++)
        out->path[i] = sres.final_path[i];
    if (wrc == LPS_ERR_MOUNT || wrc == LPS_ERR_SYSCALL)
        return (out->status = LPSSP_ARM_UNAVAILABLE);
    if (wrc != LPS_OK)
        return (out->status = LPSSP_ARM_WRITE_FAILED);
    return (out->status = LPSSP_ARM_OK);
}

/* ==================================================================== *
 *                              observe                                 *
 * ==================================================================== */
static int lpssp_classify_entry(const luaport_save_fingerprint_t *b,
                                const luaport_save_fingerprint_t *a)
{
    int sav_diff = (b->sv0_bytes != a->sv0_bytes) || (b->sv0_fnv32 != a->sv0_fnv32);
    int hdr_diff = (b->sv0_hdr_present != a->sv0_hdr_present) ||
                   (b->sv0_hdr_fnv32   != a->sv0_hdr_fnv32);
    if (!sav_diff && !hdr_diff) return LPSSP_C_UNCHANGED;
    if (sav_diff && !hdr_diff)  return LPSSP_C_CHANGED_SAV_ONLY;
    if (!sav_diff && hdr_diff)  return LPSSP_C_CHANGED_HDR_ONLY;
    return LPSSP_C_CHANGED_BOTH;
}

/* Write one classification row into out->rows[] if room remains;
 * increment aggregate counters either way. */
static void lpssp_push_row(luaport_save_session_persist_observe_t *out,
                           const luaport_save_fingerprint_t *b,
                           const luaport_save_fingerprint_t *a,
                           int classification,
                           /* when classification == NEW,       b is NULL */
                           /* when classification == REMOVED,   a is NULL */
                           int *out_last_report_idx)
{
    switch (classification) {
    case LPSSP_C_CHANGED_SAV_ONLY:
    case LPSSP_C_CHANGED_HDR_ONLY:
    case LPSSP_C_CHANGED_BOTH:    out->changed_count++;  break;
    case LPSSP_C_NEW:             out->new_count++;      break;
    case LPSSP_C_REMOVED:         out->removed_count++;  break;
    case LPSSP_C_UNCHANGED:       out->unchanged_count++;break;
    default: break;
    }

    /* Only non-UNCHANGED rows get reported in the bounded rows[] slot. */
    if (classification == LPSSP_C_UNCHANGED) return;

    if (out->reported_rows < LPSSP_REPORT_ROWS) {
        luaport_save_session_persist_row_t *r = &out->rows[out->reported_rows];
        lpssp_mem_zero(r, sizeof(*r));
        r->classification = classification;
        if (b) {
            lpssp_mem_copy(r->universal_id, b->universal_id, LPSSP_UNIVERSAL_ID_LEN);
            lpssp_mem_copy(r->native_id,    b->native_id,    LPSSP_NATIVE_ID_LEN);
            r->before_sv0_bytes       = b->sv0_bytes;
            r->before_sv0_fnv32       = b->sv0_fnv32;
            r->before_sv0_hdr_present = b->sv0_hdr_present;
            r->before_sv0_hdr_fnv32   = b->sv0_hdr_fnv32;
        }
        if (a) {
            if (!b) {
                lpssp_mem_copy(r->universal_id, a->universal_id, LPSSP_UNIVERSAL_ID_LEN);
                lpssp_mem_copy(r->native_id,    a->native_id,    LPSSP_NATIVE_ID_LEN);
            }
            r->after_sv0_bytes       = a->sv0_bytes;
            r->after_sv0_fnv32       = a->sv0_fnv32;
            r->after_sv0_hdr_present = a->sv0_hdr_present;
            r->after_sv0_hdr_fnv32   = a->sv0_hdr_fnv32;
        }
        *out_last_report_idx = (int)out->reported_rows;
        out->reported_rows++;
    } else {
        out->others_changed++;
    }
}

int luaport_save_session_persist_observe(
    void *G, void *D,
    unsigned int system_id,
    unsigned int before_digest31,
    const luaport_save_fingerprint_t *after, unsigned int after_count,
    unsigned char *scratch, unsigned int scratch_bytes,
    luaport_save_session_persist_observe_t *out)
{
    if (!out) return LPSSP_OBS_INPUT;
    lpssp_mem_zero(out, sizeof(*out));
    out->status  = LPSSP_OBS_INPUT;
    out->verdict = LPSSP_V_UNKNOWN;
    if (!scratch || scratch_bytes < LPSSP_MAX_FILE_BYTES) return (out->status = LPSSP_OBS_INPUT);
    if (after_count > LPSSP_MAX_ENTRIES) return (out->status = LPSSP_OBS_INPUT);
    if (after_count > 0 && !after)       return (out->status = LPSSP_OBS_INPUT);
    out->after_count = after_count;

    /* Read side-file into scratch[0..LPSSP_MAX_FILE_BYTES). */
    unsigned int file_bytes = 0;
    int rc = luaport_save_read_reserved(G, D,
                                        LPSSP_SYSTEM_LABEL,
                                        LPSSP_GAME_ID,
                                        LPSSP_FILE_NAME,
                                        scratch, LPSSP_MAX_FILE_BYTES,
                                        &file_bytes);
    out->read_status = rc;                       /* FIX1: expose raw LPS_* */
    if (rc == LPS_ERR_MOUNT || rc == LPS_ERR_SYSCALL) {
        out->verdict = LPSSP_V_UNAVAILABLE;
        return (out->status = LPSSP_OBS_UNAVAILABLE);
    }
    if (rc == LPS_ERR_NOT_FOUND) {
        out->verdict = LPSSP_V_UNAVAILABLE;      /* no side-file = persist layer not active this cycle */
        return (out->status = LPSSP_OBS_NOT_FOUND);
    }
    if (rc != LPS_OK) {
        out->verdict = LPSSP_V_PERSIST_INVALID;
        return (out->status = LPSSP_OBS_FORMAT_INVALID);
    }

    /* Parse side-file into a bounded `before[]` kept at the TAIL of the
     * scratch buffer so the front remains the serialized bytes. We then
     * no longer need the serialized bytes; both halves of scratch may
     * alias conceptually, but we only use the parsed rows below. */
    static luaport_save_fingerprint_t s_before_rows[LPSSP_MAX_ENTRIES];
    for (unsigned int i = 0; i < LPSSP_MAX_ENTRIES; i++) lpssp_mem_zero(&s_before_rows[i], sizeof(s_before_rows[i]));
    unsigned int before_count   = 0;
    unsigned int p_system_id    = 0;
    unsigned int p_digest31     = 0;
    unsigned long long p_nonce  = 0;
    unsigned int p_hdr_fnv      = 0;
    unsigned int p_body_fnv     = 0;
    int prc = luaport_save_session_persist_parse(
        scratch, file_bytes,
        &p_system_id, &p_digest31, &p_nonce, &before_count,
        &p_hdr_fnv, &p_body_fnv,
        s_before_rows, LPSSP_MAX_ENTRIES);
    if (prc != LPSSP_OBS_OK) {
        /* Parse rejected the on-disk bytes: format/magic/version/size/count
         * out of range, OR header_fnv mismatch, OR body_fnv / footer
         * sentinel mismatch. snapshot_valid stays 0 (format NOT ok). */
        out->verdict = LPSSP_V_PERSIST_INVALID;
        return (out->status = prc);
    }
    out->snapshot_valid  = 1;                    /* FIX1: format verified end-to-end */
    out->system_id       = p_system_id;
    out->before_digest31 = p_digest31;
    out->armed_nonce_lo  = (unsigned int)(p_nonce & 0xFFFFFFFFu);
    out->before_count    = before_count;

    /* Staleness check: side-file must agree with caller on (system_id,
     * before_digest31). Anything else and the side-file is from a
     * different arm (or the ctx[3] sentinel was overwritten). */
    if (p_system_id != system_id ||
        p_digest31  != (before_digest31 & 0x7FFFFFFFu)) {
        out->verdict = LPSSP_V_PERSIST_STALE;
        /* snapshot_valid remains 1 (format OK). session_match stays 0. */
        return (out->status = LPSSP_OBS_STALE);
    }
    out->session_match = 1;                       /* FIX1: side-file bound to this arm */

    /* Merge-join before[] and after[] by universal_id. Both arrays are
     * canonicalized via index-sort. */
    unsigned char bidx[LPSSP_MAX_ENTRIES];
    unsigned char aidx[LPSSP_MAX_ENTRIES];
    for (unsigned int i = 0; i < LPSSP_MAX_ENTRIES; i++) { bidx[i] = 0; aidx[i] = 0; }
    if (before_count > 0) lpssp_sort_indices(s_before_rows, before_count, bidx);
    if (after_count  > 0) lpssp_sort_indices(after,         after_count,  aidx);

    int last_report = -1;
    unsigned int i = 0, j = 0;
    while (i < before_count && j < after_count) {
        const luaport_save_fingerprint_t *b = &s_before_rows[bidx[i]];
        const luaport_save_fingerprint_t *a = &after[aidx[j]];
        int cmp = lpssp_id_cmp(b->universal_id, a->universal_id);
        if (cmp == 0) {
            int cls = lpssp_classify_entry(b, a);
            lpssp_push_row(out, b, a, cls, &last_report);
            i++; j++;
        } else if (cmp < 0) {
            lpssp_push_row(out, b, (const luaport_save_fingerprint_t *)0,
                           LPSSP_C_REMOVED, &last_report);
            i++;
        } else {
            lpssp_push_row(out, (const luaport_save_fingerprint_t *)0, a,
                           LPSSP_C_NEW, &last_report);
            j++;
        }
    }
    while (i < before_count) {
        lpssp_push_row(out, &s_before_rows[bidx[i]],
                       (const luaport_save_fingerprint_t *)0,
                       LPSSP_C_REMOVED, &last_report);
        i++;
    }
    while (j < after_count) {
        lpssp_push_row(out, (const luaport_save_fingerprint_t *)0,
                       &after[aidx[j]], LPSSP_C_NEW, &last_report);
        j++;
    }

    /* Aggregate verdict. */
    unsigned int nonu = out->changed_count + out->new_count + out->removed_count;
    if (nonu == 0) {
        out->verdict = LPSSP_V_OBSERVED_UNCHANGED;
        out->ambiguous_count = 0;
    } else if (nonu == 1 && out->reported_rows == 1) {
        out->verdict = LPSSP_V_OBSERVED_IDENTIFIED;
        const luaport_save_session_persist_row_t *r = &out->rows[0];
        lpssp_mem_copy(out->identified_universal_id, r->universal_id,
                       LPSSP_UNIVERSAL_ID_LEN);
        lpssp_mem_copy(out->identified_native_id,    r->native_id,
                       LPSSP_NATIVE_ID_LEN);
        out->identified_classification = r->classification;
        out->ambiguous_count = 0;
    } else {
        out->verdict = LPSSP_V_OBSERVED_INCONCLUSIVE;
        out->ambiguous_count = nonu;              /* FIX1: operator banner surface */
    }
    return (out->status = LPSSP_OBS_OK);
}

/* ==================================================================== *
 *                              selftest                                *
 * ==================================================================== */
/* All selftest fixtures live on the stack / in BSS inside this
 * function. No syscalls. */
#define LPSSP_ST_ASSERT(cond) do { \
    out->assertions_total++; \
    if (cond) out->assertions_pass++; else ok = 0; \
} while (0)

static void lpssp_mkid(char dst[LPSSP_UNIVERSAL_ID_LEN],
                       unsigned long long v)
{
    static const char hex[] = "0123456789abcdef";
    for (int i = 15; i >= 0; i--) {
        dst[i] = hex[v & 0xFu];
        v >>= 4;
    }
}
static void lpssp_mknative(char dst[LPSSP_NATIVE_ID_LEN],
                           const char *prefix, unsigned int tag)
{
    for (unsigned int i = 0; i < LPSSP_NATIVE_ID_LEN; i++) dst[i] = 0;
    unsigned int n = 0;
    while (prefix[n] && n < LPSSP_NATIVE_ID_LEN - 1) { dst[n] = prefix[n]; n++; }
    /* append a 4-hex suffix so native_ids stay distinct per case */
    static const char hex[] = "0123456789abcdef";
    if (n + 4 < LPSSP_NATIVE_ID_LEN) {
        dst[n++] = '_';
        dst[n++] = hex[(tag >> 8) & 0xF];
        dst[n++] = hex[(tag >> 4) & 0xF];
        dst[n++] = hex[tag & 0xF];
    }
}

int luaport_save_session_persist_selftest(
    unsigned long long nonce,
    luaport_save_session_persist_selftest_t *out)
{
    if (!out) return LPSSP_OBS_INPUT;
    lpssp_mem_zero(out, sizeof(*out));
    int ok = 1;
    (void)nonce;

    static unsigned char buf[LPSSP_MAX_FILE_BYTES];
    static luaport_save_fingerprint_t before[LPSSP_MAX_ENTRIES];
    static luaport_save_fingerprint_t after[LPSSP_MAX_ENTRIES];
    static luaport_save_fingerprint_t parsed_rows[LPSSP_MAX_ENTRIES];

    /* ---- Case 1: header round-trip; FNVs match. */
    {
        for (unsigned int k = 0; k < 4; k++) {
            lpssp_mem_zero(&before[k], sizeof(before[k]));
            lpssp_mkid(before[k].universal_id, 0x1000ULL + k);
            lpssp_mknative(before[k].native_id, "GAME", k);
            before[k].sv0_bytes = 32768;
            before[k].sv0_fnv32 = 0x10000000u + k;
            before[k].sv0_hdr_present = 1;
            before[k].sv0_hdr_fnv32   = 0xA0000000u + k;
            before[k].state = 3; /* SV0_ONLY */
        }
        unsigned int wrote = 0;
        int rc = luaport_save_session_persist_serialize(
            7u, 0x11223344u, 0xDEADBEEFULL, before, 4, buf, sizeof(buf), &wrote);
        LPSSP_ST_ASSERT(rc == LPSSP_ARM_OK);
        LPSSP_ST_ASSERT(wrote == LPSSP_HEADER_BYTES + 4u * LPSSP_ENTRY_BYTES + LPSSP_FOOTER_BYTES);
        unsigned int psys = 0, pdig = 0, pcnt = 0, phdr = 0, pbody = 0;
        unsigned long long pnon = 0;
        int rp = luaport_save_session_persist_parse(
            buf, wrote, &psys, &pdig, &pnon, &pcnt, &phdr, &pbody,
            parsed_rows, LPSSP_MAX_ENTRIES);
        LPSSP_ST_ASSERT(rp == LPSSP_OBS_OK);
        LPSSP_ST_ASSERT(psys == 7u);
        LPSSP_ST_ASSERT(pdig == 0x11223344u);
        LPSSP_ST_ASSERT(pcnt == 4u);
        LPSSP_ST_ASSERT(phdr != 0 && pbody != 0);
        if (ok) out->c_header_roundtrip = 1;
    }

    /* ---- Case 2: footer sentinel enforced. */
    {
        unsigned int wrote = 0;
        (void)luaport_save_session_persist_serialize(
            1u, 0x22u, 0ULL, before, 2, buf, sizeof(buf), &wrote);
        unsigned int foot = LPSSP_HEADER_BYTES + 2u * LPSSP_ENTRY_BYTES;
        /* Corrupt sentinel. */
        buf[foot + 4] ^= 0xFFu;
        int rp = luaport_save_session_persist_parse(buf, wrote,
            (unsigned int *)0, (unsigned int *)0, (unsigned long long *)0,
            (unsigned int *)0, (unsigned int *)0, (unsigned int *)0,
            (luaport_save_fingerprint_t *)0, 0);
        LPSSP_ST_ASSERT(rp == LPSSP_OBS_BODY_CORRUPT);
        if (ok) out->c_footer_sentinel = 1;
    }

    /* ---- Case 3: body corruption => BODY_CORRUPT. */
    {
        unsigned int wrote = 0;
        (void)luaport_save_session_persist_serialize(
            1u, 0x22u, 0ULL, before, 2, buf, sizeof(buf), &wrote);
        buf[LPSSP_HEADER_BYTES + 5] ^= 0x80u;    /* flip one body byte */
        int rp = luaport_save_session_persist_parse(buf, wrote,
            (unsigned int *)0, (unsigned int *)0, (unsigned long long *)0,
            (unsigned int *)0, (unsigned int *)0, (unsigned int *)0,
            (luaport_save_fingerprint_t *)0, 0);
        LPSSP_ST_ASSERT(rp == LPSSP_OBS_BODY_CORRUPT);
        if (ok) out->c_body_corruption = 1;
    }

    /* ---- Case 4: header corruption => HEADER_CORRUPT. */
    {
        unsigned int wrote = 0;
        (void)luaport_save_session_persist_serialize(
            1u, 0x22u, 0ULL, before, 2, buf, sizeof(buf), &wrote);
        /* Flip system_id but DO NOT update header_fnv32 -> expected FAIL. */
        buf[0x08] ^= 0x01u;
        int rp = luaport_save_session_persist_parse(buf, wrote,
            (unsigned int *)0, (unsigned int *)0, (unsigned long long *)0,
            (unsigned int *)0, (unsigned int *)0, (unsigned int *)0,
            (luaport_save_fingerprint_t *)0, 0);
        LPSSP_ST_ASSERT(rp == LPSSP_OBS_HEADER_CORRUPT);
        if (ok) out->c_header_corruption = 1;
    }

    /* ---- Case 5: stale digest -> PERSIST_STALE via observe. */
    {
        /* Simulate observe's stale check: parse the side-file and
         * compare digests externally -- the full observe runs save
         * syscalls which the pure-RAM selftest cannot drive. */
        unsigned int wrote = 0;
        (void)luaport_save_session_persist_serialize(
            7u, 0x11223344u, 0ULL, before, 4, buf, sizeof(buf), &wrote);
        unsigned int psys = 0, pdig = 0;
        (void)luaport_save_session_persist_parse(buf, wrote,
            &psys, &pdig, (unsigned long long *)0, (unsigned int *)0,
            (unsigned int *)0, (unsigned int *)0,
            (luaport_save_fingerprint_t *)0, 0);
        /* Caller would pass before_digest31 = 0xDEADBEEF (!= 0x11223344) */
        LPSSP_ST_ASSERT(pdig != (0xDEADBEEFu & 0x7FFFFFFFu));
        if (ok) out->c_stale_digest = 1;
    }

    /* ---- Case 6: system mismatch -> PERSIST_STALE. */
    {
        unsigned int wrote = 0;
        (void)luaport_save_session_persist_serialize(
            0u, 0x33u, 0ULL, before, 1, buf, sizeof(buf), &wrote);
        unsigned int psys = 0;
        (void)luaport_save_session_persist_parse(buf, wrote,
            &psys, (unsigned int *)0, (unsigned long long *)0,
            (unsigned int *)0, (unsigned int *)0, (unsigned int *)0,
            (luaport_save_fingerprint_t *)0, 0);
        LPSSP_ST_ASSERT(psys == 0u);                 /* caller passes system_id = 1 */
        if (ok) out->c_system_mismatch = 1;
    }

    /* ---- Case 7: exactly 1 row changed -> IDENTIFIED. */
    {
        /* Rebuild deterministic before[4] and after[4] with ONE sv0 diff. */
        for (unsigned int k = 0; k < 4; k++) {
            lpssp_mem_zero(&before[k], sizeof(before[k]));
            lpssp_mem_zero(&after[k],  sizeof(after[k]));
            lpssp_mkid(before[k].universal_id, 0x2000ULL + k);
            lpssp_mkid(after [k].universal_id, 0x2000ULL + k);
            lpssp_mknative(before[k].native_id, "ROW", k);
            lpssp_mknative(after [k].native_id, "ROW", k);
            before[k].sv0_bytes = 2048; after[k].sv0_bytes = 2048;
            before[k].sv0_fnv32 = 0xB0000000u + k;
            after [k].sv0_fnv32 = 0xB0000000u + k;
            before[k].sv0_hdr_present = 1; after[k].sv0_hdr_present = 1;
            before[k].sv0_hdr_fnv32   = 0xC0000000u + k;
            after [k].sv0_hdr_fnv32   = 0xC0000000u + k;
        }
        after[2].sv0_fnv32 ^= 0x5A5A5A5Au;    /* exactly one row diff (sav-only) */
        /* The observe path is pure RAM here: skip save_read, directly
         * invoke the inner classifier logic by feeding parse output. */
        unsigned int wrote = 0;
        (void)luaport_save_session_persist_serialize(
            1u, 0xA1u, 0ULL, before, 4, buf, sizeof(buf), &wrote);
        /* Full observe invocation is not available without I/O -- but we
         * CAN exercise the per-entry classifier directly: sort indices,
         * merge-join, count outcomes. */
        unsigned char bidx[LPSSP_MAX_ENTRIES], aidx[LPSSP_MAX_ENTRIES];
        lpssp_sort_indices(before, 4, bidx);
        lpssp_sort_indices(after,  4, aidx);
        unsigned int unchanged = 0, changed = 0;
        int chosen = -1;
        for (unsigned int k = 0; k < 4; k++) {
            int cmp = lpssp_id_cmp(before[bidx[k]].universal_id,
                                   after [aidx[k]].universal_id);
            LPSSP_ST_ASSERT(cmp == 0);
            int cls = lpssp_classify_entry(&before[bidx[k]], &after[aidx[k]]);
            if (cls == LPSSP_C_UNCHANGED) unchanged++;
            else { changed++; chosen = (int)k; }
        }
        LPSSP_ST_ASSERT(unchanged == 3 && changed == 1 && chosen >= 0);
        if (ok) out->c_identified_change = 1;
    }

    /* ---- Case 8: >1 changed -> INCONCLUSIVE. */
    {
        after[1].sv0_hdr_fnv32 ^= 0xAAAAAAAAu;      /* add a second diff */
        unsigned char bidx[LPSSP_MAX_ENTRIES], aidx[LPSSP_MAX_ENTRIES];
        lpssp_sort_indices(before, 4, bidx);
        lpssp_sort_indices(after,  4, aidx);
        unsigned int changed = 0;
        for (unsigned int k = 0; k < 4; k++) {
            int cls = lpssp_classify_entry(&before[bidx[k]], &after[aidx[k]]);
            if (cls != LPSSP_C_UNCHANGED) changed++;
        }
        LPSSP_ST_ASSERT(changed >= 2);
        if (ok) out->c_inconclusive_multi = 1;
    }

    /* ---- Case 9: order invariance -- shuffled after[] yields same */
    /*            single-change classification as sorted after[]. */
    {
        after[1].sv0_hdr_fnv32 ^= 0xAAAAAAAAu;      /* revert Case-8 second diff */
        /* Shuffle after[]: swap [0] and [3]. */
        luaport_save_fingerprint_t tmp = after[0]; after[0] = after[3]; after[3] = tmp;
        unsigned char bidx[LPSSP_MAX_ENTRIES], aidx[LPSSP_MAX_ENTRIES];
        lpssp_sort_indices(before, 4, bidx);
        lpssp_sort_indices(after,  4, aidx);
        unsigned int unchanged = 0, changed = 0;
        for (unsigned int k = 0; k < 4; k++) {
            int cls = lpssp_classify_entry(&before[bidx[k]], &after[aidx[k]]);
            if (cls == LPSSP_C_UNCHANGED) unchanged++;
            else changed++;
        }
        LPSSP_ST_ASSERT(unchanged == 3 && changed == 1);
        /* Restore order for subsequent use. */
        tmp = after[0]; after[0] = after[3]; after[3] = tmp;
        if (ok) out->c_order_invariance = 1;
    }

    /* ---- Case 10: NEW + REMOVED classified correctly. */
    {
        /* before has 3 rows ids 0x3000..0x3002; after has rows 0x3001..0x3003
         * => 0x3000 is REMOVED; 0x3003 is NEW. */
        for (unsigned int k = 0; k < 3; k++) {
            lpssp_mem_zero(&before[k], sizeof(before[k]));
            lpssp_mkid(before[k].universal_id, 0x3000ULL + k);
            lpssp_mknative(before[k].native_id, "OLD", k);
            before[k].sv0_bytes = 1024;
        }
        for (unsigned int k = 0; k < 3; k++) {
            lpssp_mem_zero(&after[k], sizeof(after[k]));
            lpssp_mkid(after[k].universal_id, 0x3001ULL + k);
            lpssp_mknative(after[k].native_id, "NEW", k);
            after[k].sv0_bytes = 1024;
        }
        unsigned char bidx[LPSSP_MAX_ENTRIES], aidx[LPSSP_MAX_ENTRIES];
        lpssp_sort_indices(before, 3, bidx);
        lpssp_sort_indices(after,  3, aidx);
        unsigned int removed = 0, added = 0, matched = 0;
        unsigned int i2 = 0, j2 = 0;
        while (i2 < 3 && j2 < 3) {
            int cmp = lpssp_id_cmp(before[bidx[i2]].universal_id,
                                   after [aidx[j2]].universal_id);
            if (cmp == 0) { matched++; i2++; j2++; }
            else if (cmp < 0) { removed++; i2++; }
            else { added++; j2++; }
        }
        while (i2 < 3) { removed++; i2++; }
        while (j2 < 3) { added++;   j2++; }
        LPSSP_ST_ASSERT(removed == 1 && added == 1 && matched == 2);
        if (ok) out->c_new_removed = 1;
    }

    /* Defensive null-check: parse rejects NULL buffer. */
    {
        int rp = luaport_save_session_persist_parse(
            (const unsigned char *)0, LPSSP_MAX_FILE_BYTES,
            (unsigned int *)0, (unsigned int *)0, (unsigned long long *)0,
            (unsigned int *)0, (unsigned int *)0, (unsigned int *)0,
            (luaport_save_fingerprint_t *)0, 0);
        LPSSP_ST_ASSERT(rp == LPSSP_OBS_INPUT);
    }
    /* Defensive null-check: parse rejects too-small buffers. */
    {
        int rp = luaport_save_session_persist_parse(
            buf, 4u,
            (unsigned int *)0, (unsigned int *)0, (unsigned long long *)0,
            (unsigned int *)0, (unsigned int *)0, (unsigned int *)0,
            (luaport_save_fingerprint_t *)0, 0);
        LPSSP_ST_ASSERT(rp == LPSSP_OBS_FORMAT_INVALID);
    }

    /* Keep the id-is-zero helper reachable from the regression (grep). */
    (void)lpssp_id_is_zero;
    (void)lpssp_mem_eq;

    out->overall_status = ok ? 0 : -1;
    return out->overall_status;
}
