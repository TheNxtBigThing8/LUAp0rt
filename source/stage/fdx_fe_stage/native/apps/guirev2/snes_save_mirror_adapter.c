/* LUAp0rt S1 (2026-11-25) -- SNES adapter of the universal save service. See snes_save_mirror_adapter.h. Read-only. */
#include "snes_save_mirror_adapter.h"

#define LPSNA_O_RDONLY     0x0000
#define LPSNA_O_DIRECTORY  0x00020000   /* FreeBSD/PS5 BSD flag (as gba_save_inventory.c) */
#define LPSNA_DIR          "/savedata0/snes"

static void lpsna_zero(void *p, u32 n) { unsigned char *b = (unsigned char *)p; for (u32 i = 0; i < n; i++) b[i] = 0; }
static int  lpsna_hex(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }
/* S1T1 ARM TIMING BEGIN */
#if LPSNA_TIMING
lpsna_timing_t lpsna_timing;
u64 (*lpsna_timing_now)(void);
/* microseconds since *t, then *t = now */
static u32 lpsna_dt(u64 *t) { if (!lpsna_timing_now) return 0; u64 n = lpsna_timing_now(); u32 d = (u32)(n - *t); *t = n; return d; }
#endif
/* S1T1 ARM TIMING END */

/* 1 iff name[0..len) is exactly <8 lower-case hex>.srm; copies the 8 digits + NUL into id9 */
static int lpsna_name(const char *name, u32 len, char id9[9])
{
    if (len != 12 || name[8] != '.' || name[9] != 's' || name[10] != 'r' || name[11] != 'm') return 0;
    for (u32 i = 0; i < 8; i++) { if (!lpsna_hex(name[i])) return 0; id9[i] = name[i]; }
    id9[8] = 0;
    return 1;
}

int luaport_snes_save_fingerprints(void *G, void *D, unsigned char *buf, u32 cap, unsigned char *dscratch, u32 dcap,
                                   luaport_save_fingerprint_t *rows, u32 max_rows, lpsna_inventory_t *inv)
{
    if (!inv) return LPSNA_INV_INPUT;
    lpsna_zero(inv, sizeof(*inv));
/* S1T1 ARM TIMING BEGIN */
#if LPSNA_TIMING
    lpsna_zero(&lpsna_timing, sizeof(lpsna_timing));
    u64 lt = lpsna_timing_now ? lpsna_timing_now() : 0, lt0 = lt;
#endif
/* S1T1 ARM TIMING END */
    if (!buf || cap < LPSNA_SRM_MAX || !dscratch || dcap < LPSNA_DIRENT_MIN || !rows || !max_rows)
        return inv->status = LPSNA_INV_INPUT;
    void *op = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelOpen");
    void *cl = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelClose");
    void *gd = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelGetdents");
    if (!gd) gd = resolve_sym(G, D, LIBKERNEL_HANDLE, "getdents");
    if (!op || !cl || !gd) return inv->status = LPSNA_INV_SYSCALL;
/* S1T1 ARM TIMING BEGIN */
#if LPSNA_TIMING
    lpsna_timing.resolve_us = lpsna_dt(&lt);
#endif
/* S1T1 ARM TIMING END */

    /* pass 1: directory walk only -- collect the canonical names (the ids live in the rows' native_id fields) */
    s32 dfd = (s32)NC(G, op, (u64)LPSNA_DIR, (u64)(LPSNA_O_RDONLY | LPSNA_O_DIRECTORY), 0, 0, 0, 0);
    inv->dir_rc = dfd;
/* S1T1 ARM TIMING BEGIN */
#if LPSNA_TIMING
    lpsna_timing.dir_open_us = lpsna_dt(&lt);
#endif
/* S1T1 ARM TIMING END */
    /* no /savedata0/snes yet (no SNES game has ever saved) is a VALID empty inventory, so a first save shows as NEW;
     * ENOENT as the BSD errno or as the SCE kernel code. Any other refusal is fail-closed. */
    if (dfd == -2 || (u32)dfd == 0x80020002u) return inv->status = LPSNA_INV_OK;
    if (dfd < 0) return inv->status = LPSNA_INV_NODIR;
    u32 n = 0; int trunc = 0;
    for (;;) {
        s64 got = (s64)NC(G, gd, (u64)dfd, (u64)dscratch, (u64)dcap, 0, 0, 0);
/* S1T1 ARM TIMING BEGIN */
#if LPSNA_TIMING
        lpsna_timing.getdents_calls++;
#endif
/* S1T1 ARM TIMING END */
        if (got <= 0) break;
        u32 off = 0;
        while (off + 8u <= (u32)got) {
            u32 reclen = (u32)dscratch[off + 4] | ((u32)dscratch[off + 5] << 8);
            u32 namlen = dscratch[off + 7];
            if (reclen < 8u || reclen > (u32)got - off || namlen > reclen - 8u) break;
            const char *name = (const char *)(dscratch + off + 8);
            char id9[9];
            if (lpsna_name(name, namlen, id9)) {
                if (n < max_rows) {
                    luaport_save_fingerprint_t *r = &rows[n++];
                    lpsna_zero(r, sizeof(*r));
                    for (u32 i = 0; i < 8; i++) { r->universal_id[i] = '0'; r->universal_id[8 + i] = id9[i]; r->native_id[i] = id9[i]; }
                } else trunc = 1;
            } else if (!(namlen == 1 && name[0] == '.') && !(namlen == 2 && name[0] == '.' && name[1] == '.')) {
                inv->ignored++;
            }
            off += reclen;
        }
    }
/* S1T1 ARM TIMING BEGIN */
#if LPSNA_TIMING
    lpsna_timing.walk_us = lpsna_dt(&lt);
#endif
/* S1T1 ARM TIMING END */
    NC(G, cl, (u64)dfd, 0, 0, 0, 0, 0);
/* S1T1 ARM TIMING BEGIN */
#if LPSNA_TIMING
    lpsna_timing.dir_close_us = lpsna_dt(&lt);
#endif
/* S1T1 ARM TIMING END */

    /* pass 2: read each save in full through the system-neutral /savedata0 reader and fingerprint it */
    u32 w = 0;
    for (u32 k = 0; k < n; k++) {
        char id9[9];
        for (u32 i = 0; i < 8; i++) id9[i] = rows[k].native_id[i];
        id9[8] = 0;
        u32 got = 0;
/* S1T1 ARM TIMING BEGIN */
#if LPSNA_TIMING
        (void)lpsna_dt(&lt);
#endif
/* S1T1 ARM TIMING END */
        int rc = luaport_source_savedata0_read(G, D, LPSNA_SYSTEM, id9, ".srm", buf, cap, &got);
/* S1T1 ARM TIMING BEGIN */
#if LPSNA_TIMING
        u32 lrd = lpsna_dt(&lt);
        lpsna_timing.reads_us += lrd;
#endif
/* S1T1 ARM TIMING END */
        if (rc != LPS_OK || got == 0 || got > LPSNA_SRM_MAX) { inv->read_fail++; continue; }
        luaport_save_fingerprint_t r = rows[k];
        r.sv0_bytes = got; r.sv0_fnv32 = lpmc_fnv32(buf, got);
/* S1T1 ARM TIMING BEGIN */
#if LPSNA_TIMING
        {
            u32 lfn = lpsna_dt(&lt);
            lpsna_timing.fnv_us += lfn;
            if (w < LPSNA_TM_FILES) {
                for (u32 i = 0; i < 9; i++) lpsna_timing.id[w][i] = id9[i];
                lpsna_timing.bytes[w] = got; lpsna_timing.read_us[w] = lrd; lpsna_timing.fnv_file_us[w] = lfn;
            }
            if (lrd >= lpsna_timing.max_read_us) {
                lpsna_timing.max_read_us = lrd;
                for (u32 i = 0; i < 9; i++) lpsna_timing.max_read_id[i] = id9[i];
            }
        }
#endif
/* S1T1 ARM TIMING END */
        r.sv0_hdr_present = 0; r.sv0_hdr_fnv32 = 0; r.state = 0;
        rows[w++] = r;
    }
/* S1T1 ARM TIMING BEGIN */
#if LPSNA_TIMING
    lpsna_timing.files = w;
    lpsna_timing.total_us = lpsna_timing_now ? (u32)(lpsna_timing_now() - lt0) : 0;
#endif
/* S1T1 ARM TIMING END */
    inv->count = w;
    if (inv->read_fail) return inv->status = LPSNA_INV_READ_FAIL;
    if (trunc) return inv->status = LPSNA_INV_TRUNCATED;
    return inv->status = LPSNA_INV_OK;
}

int luaport_snes_mirror_request(const luaport_save_session_persist_observe_t *po,
                                const unsigned char *srm, u32 srm_bytes,
                                lpsna_ids_t *ids, lpmc_request_t *req)
{
    if (req) lpsna_zero(req, sizeof(*req));
    if (!po || !ids || !req) return LPSNA_NOT_IDENTIFIED;
    lpsna_zero(ids, sizeof(*ids));
    if (po->verdict != LPSSP_V_OBSERVED_IDENTIFIED || po->ambiguous_count || po->others_changed) return LPSNA_NOT_IDENTIFIED;
    if (po->identified_classification != LPSSP_C_CHANGED_SAV_ONLY && po->identified_classification != LPSSP_C_NEW) return LPSNA_CLASS;
    for (u32 i = 0; i < 8; i++) {
        char c = po->identified_native_id[i];
        if (!lpsna_hex(c) || po->identified_universal_id[i] != '0' || po->identified_universal_id[8 + i] != c) return LPSNA_IDENTITY;
        ids->native_id[i] = c;
    }
    for (u32 i = 8; i < LPSSP_NATIVE_ID_LEN; i++) if (po->identified_native_id[i]) return LPSNA_IDENTITY;
    for (u32 i = 0; i < 16; i++) ids->universal_id[i] = po->identified_universal_id[i];
    /* the bytes read now must be exactly what the observer fingerprinted at the return */
    const luaport_save_session_persist_row_t *row = 0;
    for (u32 k = 0; k < po->reported_rows && k < LPSSP_REPORT_ROWS; k++) {
        u32 i = 0;
        while (i < 16 && po->rows[k].universal_id[i] == ids->universal_id[i]) i++;
        if (i == 16) { row = &po->rows[k]; break; }
    }
    if (!row || !srm || !srm_bytes || srm_bytes > LPSNA_SRM_MAX || row->after_sv0_bytes != srm_bytes ||
        row->after_sv0_fnv32 != lpmc_fnv32(srm, srm_bytes) || row->after_sv0_hdr_present)
        return LPSNA_SOURCE;
    req->system = LPSNA_SYSTEM;
    req->system_id = LPSNA_SYSTEM_ID;
    req->universal_id = ids->universal_id;
    req->native_id = ids->native_id;
    req->member_count = 1;
    req->members[0].name = LPSNA_MEMBER; req->members[0].data = srm; req->members[0].size = srm_bytes;
    return LPSNA_OK;
}

const char *luaport_snes_mirror_status_name(int s)
{
    static const char *const n[] = { "OK", "NOT_IDENTIFIED", "CLASS", "IDENTITY", "SOURCE" };
    return (s >= 0 && s <= LPSNA_SOURCE) ? n[s] : "UNKNOWN";
}
