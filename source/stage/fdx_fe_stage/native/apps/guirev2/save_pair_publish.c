/* LUAp0rt Phase 3C2 — universal save-pair publication + 13-scenario
 * disposable selftest. See save_pair_publish.h for the contract.
 *
 * SYSTEM-NEUTRAL manifest format; no GBA-specific literal in CODE
 * (grep-asserted by the Phase 3C2 Python regression). The adapter
 * supplies member names + synthetic payloads; this module orchestrates.
 *
 * Every write goes through `luaport_save_write_reserved` under the
 * already-HW-qualified `_mirror_selftest` reserved subtree. No parallel
 * storage pipeline. No sceKernel write anywhere -- only reads + unlinks
 * via a locally-resolved RO/cleanup syscall table.
 */

#include "save_pair_publish.h"
#include "space_r2.h"

/* ----- locally-resolved cleanup + readback syscalls ------------------ *
 * sceKernelUnlink + sceKernelRmdir are not exposed by save_storage.h as
 * public helpers, and we do NOT want to widen that API for a disposable
 * selftest. Resolve them here, used only for cleanup within the fixture
 * subtree. sceKernelOpen/Read/Close are used only for READ-BACK (RO)
 * during validate and read of the manifest. */
typedef struct {
    void *open;
    void *read;
    void *close;
    void *unlink;
    void *rmdir;
    void *lseek;
    int   ok;
} lpspp_api_t;
static lpspp_api_t LPsp;

#define LPSPP_O_RDONLY  0x0000
#define LPSPP_SEEK_END  2
#define LPSPP_SEEK_SET  0

static int lpspp_resolve_api(void *G, void *D)
{
    if (LPsp.ok) return 1;
    LPsp.open   = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelOpen");
    LPsp.read   = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelRead");
    LPsp.close  = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelClose");
    LPsp.unlink = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelUnlink");
    LPsp.rmdir  = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelRmdir");
    LPsp.lseek  = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelLseek");
    if (!LPsp.open || !LPsp.read || !LPsp.close) return 0;
    LPsp.ok = 1;
    return 1;
}

/* ----- small helpers (pure RAM) -------------------------------------- */
static void lpspp_mem_zero(void *p, unsigned int n)
{
    unsigned char *b = (unsigned char *)p;
    for (unsigned int i = 0; i < n; i++) b[i] = 0;
}
static void lpspp_mem_copy(void *dst, const void *src, unsigned int n)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    for (unsigned int i = 0; i < n; i++) d[i] = s[i];
}
static int lpspp_mem_eq(const void *a, const void *b, unsigned int n)
{
    const unsigned char *x = (const unsigned char *)a;
    const unsigned char *y = (const unsigned char *)b;
    for (unsigned int i = 0; i < n; i++) if (x[i] != y[i]) return 0;
    return 1;
}
static int lpspp_id_is_zero(const char *p, unsigned int n)
{
    for (unsigned int i = 0; i < n; i++) if (p[i] != 0) return 0;
    return 1;
}

static void lpspp_put_u16(unsigned char *b, unsigned int o, unsigned int v)
{
    b[o] = (unsigned char)(v & 0xFFu); b[o+1] = (unsigned char)((v >> 8) & 0xFFu);
}
static void lpspp_put_u32(unsigned char *b, unsigned int o, unsigned int v)
{
    b[o]   = (unsigned char)(v & 0xFFu);
    b[o+1] = (unsigned char)((v >>  8) & 0xFFu);
    b[o+2] = (unsigned char)((v >> 16) & 0xFFu);
    b[o+3] = (unsigned char)((v >> 24) & 0xFFu);
}
static void lpspp_put_u64(unsigned char *b, unsigned int o, unsigned long long v)
{
    for (unsigned int i = 0; i < 8u; i++) b[o + i] = (unsigned char)((v >> (i * 8)) & 0xFFu);
}
static unsigned int lpspp_get_u16(const unsigned char *b, unsigned int o)
{
    return (unsigned int)b[o] | ((unsigned int)b[o+1] << 8);
}
static unsigned int lpspp_get_u32(const unsigned char *b, unsigned int o)
{
    return (unsigned int)b[o]
         | ((unsigned int)b[o+1] <<  8)
         | ((unsigned int)b[o+2] << 16)
         | ((unsigned int)b[o+3] << 24);
}
static unsigned long long lpspp_get_u64(const unsigned char *b, unsigned int o)
{
    unsigned long long v = 0;
    for (unsigned int i = 0; i < 8u; i++) v |= ((unsigned long long)b[o + i]) << (i * 8);
    return v;
}

/* FNV-1a 32 with the project-wide constants (same as Phase-1 inventory
 * and gba_savehdr). */
static unsigned int lpspp_fnv1a32(const unsigned char *p, unsigned int n, unsigned int seed)
{
    unsigned int h = seed;
    for (unsigned int i = 0; i < n; i++) h = (h ^ p[i]) * 0x01000193u;
    return h;
}

/* --------- manifest serialize ---------------------------------------- */
int luaport_save_pair_manifest_serialize(
    const luaport_save_pair_descriptor_t *desc,
    unsigned char *buf, unsigned int cap, unsigned int *out_bytes)
{
    if (out_bytes) *out_bytes = 0;
    if (!desc || !buf || cap < LPSPP_MANIFEST_BYTES) return LPSPP_E_INPUT;
    if (desc->member_count == 0 || desc->member_count > LPSPP_MAX_MEMBERS) return LPSPP_E_INPUT;

    lpspp_mem_zero(buf, LPSPP_MANIFEST_BYTES);
    lpspp_put_u32(buf, 0x00, LPSPP_MAGIC);
    lpspp_put_u16(buf, 0x04, LPSPP_FORMAT_VERSION);
    lpspp_put_u16(buf, 0x06, 0);
    lpspp_put_u32(buf, 0x08, desc->system_id);
    lpspp_mem_copy(buf + 0x0C, desc->native_id,    LPSPP_NATIVE_ID_LEN);
    lpspp_mem_copy(buf + 0x1C, desc->universal_id, LPSPP_UNIVERSAL_ID_LEN);
    lpspp_put_u64(buf, 0x2C, desc->generation_id);
    lpspp_put_u32(buf, 0x34, desc->member_count);
    unsigned int off = 56u;      /* 0x38 */
    for (unsigned int i = 0; i < desc->member_count; i++) {
        lpspp_mem_copy(buf + off, desc->members[i].name, LPSPP_MEMBER_NAME_LEN);
        lpspp_put_u32(buf, off + 16u, desc->members[i].bytes);
        lpspp_put_u32(buf, off + 20u, desc->members[i].fnv32);
        /* reserved[8] at off+24 stays zero */
        off += LPSPP_MEMBER_RECORD_BYTES;
    }
    /* body_fnv32 over bytes 0..120 */
    unsigned int body_fnv = lpspp_fnv1a32(buf, 120u, 0x811C9DC5u);
    lpspp_put_u32(buf, 120u, body_fnv);
    lpspp_put_u32(buf, 124u, LPSPP_FOOTER_SENTINEL);
    if (out_bytes) *out_bytes = LPSPP_MANIFEST_BYTES;
    return LPSPP_OK;
}

/* --------- manifest parse (enforce every invariant) ------------------ */
int luaport_save_pair_manifest_parse(
    const unsigned char *buf, unsigned int bytes,
    luaport_save_pair_descriptor_t *out)
{
    if (out) lpspp_mem_zero(out, sizeof(*out));
    if (!buf || !out) return LPSPP_E_INPUT;
    if (bytes != LPSPP_MANIFEST_BYTES) return LPSPP_E_MANIFEST_SIZE;
    unsigned int magic = lpspp_get_u32(buf, 0x00);
    if (magic != LPSPP_MAGIC) return LPSPP_E_MANIFEST_MAGIC;
    unsigned int ver = lpspp_get_u16(buf, 0x04);
    if (ver != LPSPP_FORMAT_VERSION) return LPSPP_E_MANIFEST_VERSION;
    unsigned int flags = lpspp_get_u16(buf, 0x06);
    if (flags != 0u) return LPSPP_E_MANIFEST_RESERVED;
    unsigned int body_fnv_disk = lpspp_get_u32(buf, 120u);
    unsigned int body_fnv_calc = lpspp_fnv1a32(buf, 120u, 0x811C9DC5u);
    if (body_fnv_calc != body_fnv_disk) return LPSPP_E_MANIFEST_FNV;
    if (lpspp_get_u32(buf, 124u) != LPSPP_FOOTER_SENTINEL) return LPSPP_E_MANIFEST_SENTINEL;
    unsigned int count = lpspp_get_u32(buf, 0x34);
    if (count == 0u || count > LPSPP_MAX_MEMBERS) return LPSPP_E_MEMBER_COUNT;

    out->system_id = lpspp_get_u32(buf, 0x08);
    lpspp_mem_copy(out->native_id,    buf + 0x0C, LPSPP_NATIVE_ID_LEN);
    lpspp_mem_copy(out->universal_id, buf + 0x1C, LPSPP_UNIVERSAL_ID_LEN);
    out->generation_id = lpspp_get_u64(buf, 0x2C);
    out->member_count = count;
    unsigned int off = 56u;
    for (unsigned int i = 0; i < count; i++) {
        lpspp_mem_copy(out->members[i].name, buf + off, LPSPP_MEMBER_NAME_LEN);
        out->members[i].bytes = lpspp_get_u32(buf, off + 16u);
        out->members[i].fnv32 = lpspp_get_u32(buf, off + 20u);
        /* reserved[8] must be zero */
        for (unsigned int k = 24u; k < 32u; k++) {
            if (buf[off + k] != 0) return LPSPP_E_MANIFEST_RESERVED;
        }
        off += LPSPP_MEMBER_RECORD_BYTES;
    }
    /* unused member slot in a count=1 manifest must be zero-filled */
    for (unsigned int i = count; i < LPSPP_MAX_MEMBERS; i++) {
        for (unsigned int k = 0; k < LPSPP_MEMBER_RECORD_BYTES; k++) {
            if (buf[56u + i * LPSPP_MEMBER_RECORD_BYTES + k] != 0) {
                return LPSPP_E_MANIFEST_RESERVED;
            }
        }
    }
    return LPSPP_OK;
}

/* --------- write one member via the universal reserved-label pipeline */
LP_R2_STRIP
int luaport_save_pair_write_member(
    void *G, void *D,
    const char *fixture_game_id,
    const luaport_save_pair_member_t *member,
    const unsigned char *data, unsigned int bytes,
    unsigned char *scratch, unsigned int scratch_bytes,
    unsigned long long nonce)
{
    if (!fixture_game_id || !member || !data || bytes == 0) return LPSPP_E_INPUT;
    if (!scratch || scratch_bytes < LUAPORT_SAVE_SCRATCH_MIN) return LPSPP_E_INPUT;
    luaport_save_result_t res;
    lpspp_mem_zero(&res, sizeof(res));
    int rc = luaport_save_write_reserved(G, D,
                                         LPSPP_SYSTEM_LABEL,
                                         fixture_game_id,
                                         member->name,
                                         data, bytes,
                                         scratch, scratch_bytes,
                                         nonce,
                                         &res);
    if (rc != LPS_OK) return LPSPP_E_WRITE_MEMBER0;
    return LPSPP_OK;
}

LP_R2_STRIP
int luaport_save_pair_write_manifest(
    void *G, void *D,
    const char *fixture_game_id,
    const luaport_save_pair_descriptor_t *desc,
    unsigned char *scratch, unsigned int scratch_bytes,
    unsigned long long nonce)
{
    if (!fixture_game_id || !desc) return LPSPP_E_INPUT;
    if (!scratch || scratch_bytes < LUAPORT_SAVE_SCRATCH_MIN + LPSPP_MANIFEST_BYTES) return LPSPP_E_INPUT;

    /* Serialize manifest into the tail of scratch; use the front as the
     * save_write_reserved readback scratch. */
    unsigned char *mbuf = scratch;
    unsigned int wrote = 0;
    int src = luaport_save_pair_manifest_serialize(desc, mbuf, LPSPP_MANIFEST_BYTES, &wrote);
    if (src != LPSPP_OK || wrote != LPSPP_MANIFEST_BYTES) return LPSPP_E_INPUT;
    unsigned char *wscratch = scratch + LPSPP_MANIFEST_BYTES;
    unsigned int wscratch_bytes = scratch_bytes - LPSPP_MANIFEST_BYTES;
    if (wscratch_bytes < LUAPORT_SAVE_SCRATCH_MIN) return LPSPP_E_INPUT;
    luaport_save_result_t res;
    lpspp_mem_zero(&res, sizeof(res));
    int rc = luaport_save_write_reserved(G, D,
                                         LPSPP_SYSTEM_LABEL,
                                         fixture_game_id,
                                         LPSPP_MANIFEST_NAME,
                                         mbuf, LPSPP_MANIFEST_BYTES,
                                         wscratch, wscratch_bytes,
                                         nonce ^ 0xA7A700000000A7A7ULL,
                                         &res);
    if (rc != LPS_OK) return LPSPP_E_WRITE_MANIFEST;
    return LPSPP_OK;
}

/* --------- validate ---------------------------------------------------
 * Reads the manifest + both members via luaport_save_read_reserved (RO),
 * cross-checks sizes + FNVs + identity + generation. Reports the EARLIEST
 * failing invariant as a specific LPSPP_E_*. */
LP_R2_STRIP
int luaport_save_pair_validate(
    void *G, void *D,
    const char *fixture_game_id,
    const char *expected_native_id,
    const char *expected_universal_id,
    unsigned long long expected_generation_id,
    unsigned int required_member_count,
    unsigned char *scratch, unsigned int scratch_bytes,
    luaport_save_pair_validate_t *out)
{
    if (!out) return LPSPP_E_INPUT;
    lpspp_mem_zero(out, sizeof(*out));
    out->status = LPSPP_E_INPUT;
    if (!fixture_game_id) return LPSPP_E_INPUT;
    /* We need buffers for the manifest (128 B) + each member (up to
     * LPSPP_SELFTEST_SAV_BYTES). The caller's scratch must hold them. */
    const unsigned int need = LPSPP_MANIFEST_BYTES + LPSPP_SELFTEST_SAV_BYTES;
    if (!scratch || scratch_bytes < need) return LPSPP_E_INPUT;

    unsigned char *mbuf = scratch;                                    /* manifest */
    unsigned char *membuf = scratch + LPSPP_MANIFEST_BYTES;           /* member body */
    unsigned int mem_cap = scratch_bytes - LPSPP_MANIFEST_BYTES;

    /* 1. Read manifest */
    unsigned int got = 0;
    int rr = luaport_save_read_reserved(G, D, LPSPP_SYSTEM_LABEL, fixture_game_id,
                                        LPSPP_MANIFEST_NAME,
                                        mbuf, LPSPP_MANIFEST_BYTES, &got);
    if (rr == LPS_ERR_NOT_FOUND) { out->manifest_present = 0; return (out->status = LPSPP_E_READ_MANIFEST); }
    if (rr != LPS_OK)            { out->manifest_present = 0; return (out->status = LPSPP_E_READ_MANIFEST); }
    out->manifest_present = 1;

    /* 2. Parse manifest */
    int prc = luaport_save_pair_manifest_parse(mbuf, got, &out->parsed_manifest);
    if (prc != LPSPP_OK) { out->manifest_parse_valid = 0; return (out->status = prc); }
    out->manifest_parse_valid = 1;

    /* FIX1: strict member-count enforcement. For GBA the caller MUST
     * pass 2; a 1-member manifest can never represent a complete .sav+
     * .hdr pair. A caller passing 0 accepts any legal count. */
    if (required_member_count != 0u &&
        out->parsed_manifest.member_count != required_member_count) {
        return (out->status = LPSPP_E_MEMBER_COUNT);
    }

    /* 3. Identity gates (zero-id disables the gate) */
    if (expected_native_id &&
        !lpspp_id_is_zero(expected_native_id, LPSPP_NATIVE_ID_LEN)) {
        if (!lpspp_mem_eq(expected_native_id,
                          out->parsed_manifest.native_id,
                          LPSPP_NATIVE_ID_LEN)) {
            return (out->status = LPSPP_E_IDENTITY_NATIVE);
        }
    }
    if (expected_universal_id &&
        !lpspp_id_is_zero(expected_universal_id, LPSPP_UNIVERSAL_ID_LEN)) {
        if (!lpspp_mem_eq(expected_universal_id,
                          out->parsed_manifest.universal_id,
                          LPSPP_UNIVERSAL_ID_LEN)) {
            return (out->status = LPSPP_E_IDENTITY_UNIVERSAL);
        }
    }
    out->identity_match = 1;

    /* 4. Generation gate */
    if (expected_generation_id != 0u &&
        out->parsed_manifest.generation_id != expected_generation_id) {
        return (out->status = LPSPP_E_GENERATION);
    }
    out->generation_match = 1;

    /* 5. Cross-check each member's on-disk bytes against manifest */
    unsigned int verified = 0;
    for (unsigned int i = 0; i < out->parsed_manifest.member_count; i++) {
        const luaport_save_pair_member_t *m = &out->parsed_manifest.members[i];
        if (m->bytes == 0u || m->bytes > mem_cap) {
            return (out->status = LPSPP_E_MEMBER_SIZE);
        }
        unsigned int mbytes = 0;
        int mrc = luaport_save_read_reserved(G, D, LPSPP_SYSTEM_LABEL,
                                             fixture_game_id, m->name,
                                             membuf, mem_cap, &mbytes);
        if (mrc != LPS_OK)         return (out->status = LPSPP_E_READ_MEMBER);
        if (mbytes != m->bytes)    return (out->status = LPSPP_E_MEMBER_SIZE);
        unsigned int mfnv = lpspp_fnv1a32(membuf, mbytes, 2166136261u);
        if (mfnv != m->fnv32)      return (out->status = LPSPP_E_MEMBER_FNV);
        verified++;
    }
    out->members_verified = (int)verified;
    out->pair_valid = (verified == out->parsed_manifest.member_count) ? 1 : 0;
    return (out->status = LPSPP_OK);
}

/* --------- cleanup -- unlink member + manifest files + rmdir dir ----- */
LP_R2_STRIP
static int lpspp_build_path(char *out, unsigned int cap,
                            const char *game_id, const char *suffix_name)
{
    /* Build <LUAPORT_SAVE_ROOT_DIR>/_mirror_selftest/<game_id>/<suffix_name>.
     * The ROOT_DIR macro is overridden in the hosted harness so paths
     * match the save_storage pipeline's actual mount under the test
     * tmpdir. We never hardcode an absolute path. */
    const char root[]      = LUAPORT_SAVE_ROOT_DIR "/";
    const char subtree[]   = LPSPP_SYSTEM_LABEL;    /* "_mirror_selftest" */
    unsigned int pi = 0;
    for (unsigned int i = 0; root[i]    && pi + 1 < cap; i++) out[pi++] = root[i];
    for (unsigned int i = 0; subtree[i] && pi + 1 < cap; i++) out[pi++] = subtree[i];
    if (pi + 1 < cap) out[pi++] = '/';
    for (unsigned int i = 0; i < 16u && game_id[i] && pi + 1 < cap; i++) out[pi++] = game_id[i];
    if (pi + 1 < cap) out[pi++] = '/';
    if (suffix_name) {
        for (unsigned int i = 0; suffix_name[i] && pi + 1 < cap; i++) out[pi++] = suffix_name[i];
    }
    if (pi >= cap) return 0;
    out[pi] = 0;
    return 1;
}

static void lpspp_unlink_name_with_suffixes(void *G, const char *game_id,
                                            const char *name)
{
    char path[LUAPORT_SAVE_PATH_MAX];
    /* final */
    if (lpspp_build_path(path, sizeof(path), game_id, name))
        NC(G, LPsp.unlink, (u64)path, 0, 0, 0, 0, 0);
    /* .bak */
    char buf[LUAPORT_SAVE_PATH_MAX];
    unsigned int pi = 0;
    for (unsigned int i = 0; name[i] && pi + 5 < sizeof(buf); i++) buf[pi++] = name[i];
    const char bak[] = ".bak";
    for (unsigned int i = 0; bak[i] && pi + 1 < sizeof(buf); i++) buf[pi++] = bak[i];
    buf[pi] = 0;
    if (lpspp_build_path(path, sizeof(path), game_id, buf))
        NC(G, LPsp.unlink, (u64)path, 0, 0, 0, 0, 0);
    /* .ok */
    pi = 0;
    for (unsigned int i = 0; name[i] && pi + 4 < sizeof(buf); i++) buf[pi++] = name[i];
    const char okk[] = ".ok";
    for (unsigned int i = 0; okk[i] && pi + 1 < sizeof(buf); i++) buf[pi++] = okk[i];
    buf[pi] = 0;
    if (lpspp_build_path(path, sizeof(path), game_id, buf))
        NC(G, LPsp.unlink, (u64)path, 0, 0, 0, 0, 0);
}

LP_R2_STRIP
int luaport_save_pair_cleanup(void *G, void *D,
                              const char *fixture_game_id,
                              unsigned char *scratch, unsigned int scratch_bytes)
{
    (void)scratch; (void)scratch_bytes;
    if (!fixture_game_id) return LPSPP_E_INPUT;
    if (!lpspp_resolve_api(G, D)) return LPSPP_E_UNAVAILABLE;
    /* Each known member name + manifest. Best-effort: ENOENT ignored. */
    const char *names[3] = { "battery.sav", "battery.hdr", LPSPP_MANIFEST_NAME };
    for (unsigned int i = 0; i < 3u; i++) {
        lpspp_unlink_name_with_suffixes(G, fixture_game_id, names[i]);
    }
    /* rmdir the fixture directory via the universal helper (strict
     * prefix check inside save_storage). Non-empty directory refuses. */
    char dir[LUAPORT_SAVE_PATH_MAX];
    if (lpspp_build_path(dir, sizeof(dir), fixture_game_id, "")) {
        /* trim trailing '/' for rmdir */
        unsigned int l = 0;
        while (dir[l]) l++;
        if (l > 0 && dir[l - 1] == '/') dir[l - 1] = 0;
        (void)luaport_save_rmdir_empty(G, D, dir);
    }
    return LPSPP_OK;
}

/* --------- selftest orchestration ------------------------------------ *
 * 13 scenarios across disposable fixtures. All data synthetic. */

/* Fill `n` bytes with a deterministic pattern seeded by `seed`. Produces
 * non-zero bytes so FNV != 0. */
LP_R2_STRIP
static void lpspp_fill_synth(unsigned char *p, unsigned int n, unsigned long long seed)
{
    unsigned long long s = seed | 0x1ULL;
    for (unsigned int i = 0; i < n; i++) {
        s = s * 6364136223846793005ULL + 1442695040888963407ULL;
        p[i] = (unsigned char)(s >> 56);
        if (p[i] == 0) p[i] = (unsigned char)((s >> 32) | 1u);
    }
}

/* Build a 16-hex NUL-terminated game_id from a 64-bit nonce. */
LP_R2_STRIP
static void lpspp_hex16(char out[17], unsigned long long v)
{
    static const char hex[] = "0123456789abcdef";
    for (int i = 15; i >= 0; i--) { out[i] = hex[v & 0xFu]; v >>= 4; }
    out[16] = 0;
}

LP_R2_STRIP
static void lpspp_mk_descriptor(luaport_save_pair_descriptor_t *d,
                                unsigned long long nonce,
                                unsigned int sav_fnv, unsigned int hdr_fnv)
{
    lpspp_mem_zero(d, sizeof(*d));
    d->system_id = 0u;
    const char nat[] = "SELF_12345678";
    const char uni[] = "0000deadbeefcafe";
    for (unsigned int i = 0; i < LPSPP_NATIVE_ID_LEN    && nat[i]; i++) d->native_id[i]    = nat[i];
    for (unsigned int i = 0; i < LPSPP_UNIVERSAL_ID_LEN && uni[i]; i++) d->universal_id[i] = uni[i];
    d->generation_id = nonce;
    d->member_count = 2;
    const char m0[] = "battery.sav";
    const char m1[] = "battery.hdr";
    for (unsigned int i = 0; i < LPSPP_MEMBER_NAME_LEN && m0[i]; i++) d->members[0].name[i] = m0[i];
    for (unsigned int i = 0; i < LPSPP_MEMBER_NAME_LEN && m1[i]; i++) d->members[1].name[i] = m1[i];
    d->members[0].bytes = LPSPP_SELFTEST_SAV_BYTES;
    d->members[0].fnv32 = sav_fnv;
    d->members[1].bytes = LPSPP_SELFTEST_HDR_BYTES;
    d->members[1].fnv32 = hdr_fnv;
}

/* Overwrite a published file with DIFFERENT bytes to simulate
 * corruption. Reuses luaport_save_write_reserved so we never bypass the
 * universal pipeline. */
static int lpspp_overwrite_file(void *G, void *D,
                                const char *fixture_gid,
                                const char *name,
                                const unsigned char *new_data, unsigned int bytes,
                                unsigned char *scratch, unsigned int scratch_bytes,
                                unsigned long long nonce)
{
    luaport_save_result_t res;
    lpspp_mem_zero(&res, sizeof(res));
    return luaport_save_write_reserved(G, D, LPSPP_SYSTEM_LABEL,
                                       fixture_gid, name,
                                       new_data, bytes,
                                       scratch, scratch_bytes,
                                       nonce,
                                       &res);
}

/* SPACE_R1: in a production build (STRIP_INACTIVE_SELFTESTS=1) with GBA_SAVE_PAIR_SELFTEST off this self-test, whose only
   call site in main.c is compiled out by that flag, goes to a section the Makefile drops before the link. */
#if GUIREV2_STRIP_INACTIVE_SELFTESTS && !GUIREV2_GBA_SAVE_PAIR_SELFTEST
__attribute__((section(".luaport_r1_strip")))
#endif
int luaport_save_pair_publish_selftest(
    void *G, void *D,
    unsigned long long nonce,
    unsigned char *scratch, unsigned int scratch_bytes,
    luaport_save_pair_selftest_t *out)
{
    if (!out) return LPSPP_E_INPUT;
    lpspp_mem_zero(out, sizeof(*out));
    out->overall_status = LPSPP_E_INPUT;
    if (!scratch || scratch_bytes < LPSPP_SCRATCH_MIN) return LPSPP_E_INPUT;

    /* Per-scenario fixture game_id; derive 13 distinct nonces from the
     * caller's seed so each scenario is isolated. */
    static unsigned char sav_data[LPSPP_SELFTEST_SAV_BYTES];
    static unsigned char hdr_data[LPSPP_SELFTEST_HDR_BYTES];
    lpspp_fill_synth(sav_data, LPSPP_SELFTEST_SAV_BYTES, nonce);
    lpspp_fill_synth(hdr_data, LPSPP_SELFTEST_HDR_BYTES, nonce ^ 0xA5A5A5A5A5A5A5A5ULL);
    unsigned int sav_fnv = lpspp_fnv1a32(sav_data, LPSPP_SELFTEST_SAV_BYTES, 2166136261u);
    unsigned int hdr_fnv = lpspp_fnv1a32(hdr_data, LPSPP_SELFTEST_HDR_BYTES, 2166136261u);

    luaport_save_pair_descriptor_t desc;
    char gid[17];
    char fixprefix[LUAPORT_SAVE_PATH_MAX];
    luaport_save_pair_validate_t vr;

    /* Mark overall fixture prefix path to the first scenario's fixture. */
    lpspp_hex16(gid, nonce);
    (void)lpspp_build_path(fixprefix, sizeof(fixprefix), gid, "");
    for (unsigned int i = 0; i < sizeof(out->fixture_prefix) && i < sizeof(fixprefix) && fixprefix[i]; i++)
        out->fixture_prefix[i] = fixprefix[i];

    /* Helper macros: each scenario (a) picks its own nonce, (b) runs,
     * (c) sets its flag, (d) ALWAYS cleans up. */
#define LPSPP_SCN(idx, name_field, nonce_tag, expect_ok, body) do { \
        unsigned long long _n = nonce ^ (0x1111ULL * (nonce_tag + 1ULL)); \
        char _gid[17]; lpspp_hex16(_gid, _n); \
        out->scenarios_run++; \
        int _rc = (body); \
        int _pass = (expect_ok ? (_rc == LPSPP_OK) : (_rc != LPSPP_OK)); \
        out->scenario_status[idx] = _pass ? 0 : _rc; \
        out->name_field = _pass ? 1u : 0u; \
        if (_pass) out->scenarios_pass++; \
        (void)luaport_save_pair_cleanup(G, D, _gid, scratch, scratch_bytes); \
    } while (0)

    /* ---- S1: valid publish + validate ---- */
    LPSPP_SCN(0, s1_valid_publish, 1, 1, ({
        lpspp_mk_descriptor(&desc, _n, sav_fnv, hdr_fnv);
        int rc = luaport_save_pair_write_member(G, D, _gid, &desc.members[0], sav_data, LPSPP_SELFTEST_SAV_BYTES, scratch, scratch_bytes, _n);
        if (rc == LPSPP_OK)
            rc = luaport_save_pair_write_member(G, D, _gid, &desc.members[1], hdr_data, LPSPP_SELFTEST_HDR_BYTES, scratch, scratch_bytes, _n);
        if (rc == LPSPP_OK)
            rc = luaport_save_pair_write_manifest(G, D, _gid, &desc, scratch, scratch_bytes, _n);
        if (rc != LPSPP_OK) rc;
        else {
            int vrc = luaport_save_pair_validate(G, D, _gid,
                desc.native_id, desc.universal_id, desc.generation_id,
                2u, scratch, scratch_bytes, &vr);
            rc = (vrc == LPSPP_OK && vr.pair_valid == 1) ? LPSPP_OK : (vrc != LPSPP_OK ? vrc : LPSPP_E_MEMBER_FNV);
        }
        rc;
    }));

    /* ---- S2: interrupt BEFORE member0 -> no files, validate must refuse. */
    LPSPP_SCN(1, s2_interrupt_before_member0, 2, 0, ({
        int vrc = luaport_save_pair_validate(G, D, _gid, 0, 0, 0,
            2u, scratch, scratch_bytes, &vr);
        vrc;
    }));

    /* ---- S3: interrupt AFTER member0 -> member0 only; manifest refuses. */
    LPSPP_SCN(2, s3_interrupt_after_member0, 3, 0, ({
        lpspp_mk_descriptor(&desc, _n, sav_fnv, hdr_fnv);
        (void)luaport_save_pair_write_member(G, D, _gid, &desc.members[0],
            sav_data, LPSPP_SELFTEST_SAV_BYTES, scratch, scratch_bytes, _n);
        int vrc = luaport_save_pair_validate(G, D, _gid, 0, 0, 0,
            2u, scratch, scratch_bytes, &vr);
        vrc;
    }));

    /* ---- S4: "during member1" simulated as member1 with WRONG bytes
     * after a correct manifest references it. Validate detects FNV
     * mismatch. */
    LPSPP_SCN(3, s4_interrupt_during_member1, 4, 0, ({
        lpspp_mk_descriptor(&desc, _n, sav_fnv, hdr_fnv);
        (void)luaport_save_pair_write_member(G, D, _gid, &desc.members[0],
            sav_data, LPSPP_SELFTEST_SAV_BYTES, scratch, scratch_bytes, _n);
        /* "partial member1" simulated as different bytes */
        static unsigned char bad_hdr[LPSPP_SELFTEST_HDR_BYTES];
        lpspp_fill_synth(bad_hdr, LPSPP_SELFTEST_HDR_BYTES, _n ^ 0xDEADBEEFULL);
        (void)luaport_save_pair_write_member(G, D, _gid, &desc.members[1],
            bad_hdr, LPSPP_SELFTEST_HDR_BYTES, scratch, scratch_bytes, _n);
        (void)luaport_save_pair_write_manifest(G, D, _gid, &desc, scratch, scratch_bytes, _n);
        int vrc = luaport_save_pair_validate(G, D, _gid, 0, 0, 0,
            2u, scratch, scratch_bytes, &vr);
        vrc;
    }));

    /* ---- S5: both members ok, manifest MISSING. */
    LPSPP_SCN(4, s5_interrupt_after_members_before_manifest, 5, 0, ({
        lpspp_mk_descriptor(&desc, _n, sav_fnv, hdr_fnv);
        (void)luaport_save_pair_write_member(G, D, _gid, &desc.members[0],
            sav_data, LPSPP_SELFTEST_SAV_BYTES, scratch, scratch_bytes, _n);
        (void)luaport_save_pair_write_member(G, D, _gid, &desc.members[1],
            hdr_data, LPSPP_SELFTEST_HDR_BYTES, scratch, scratch_bytes, _n);
        int vrc = luaport_save_pair_validate(G, D, _gid, 0, 0, 0,
            2u, scratch, scratch_bytes, &vr);
        vrc;
    }));

    /* ---- S6: "during manifest write" simulated by writing manifest
     * bytes that are TRUNCATED (less than LPSPP_MANIFEST_BYTES). Our
     * writer doesn't ship truncated; we approximate by writing a short
     * synthetic buffer directly via write_reserved. */
    LPSPP_SCN(5, s6_interrupt_during_manifest, 6, 0, ({
        lpspp_mk_descriptor(&desc, _n, sav_fnv, hdr_fnv);
        (void)luaport_save_pair_write_member(G, D, _gid, &desc.members[0],
            sav_data, LPSPP_SELFTEST_SAV_BYTES, scratch, scratch_bytes, _n);
        (void)luaport_save_pair_write_member(G, D, _gid, &desc.members[1],
            hdr_data, LPSPP_SELFTEST_HDR_BYTES, scratch, scratch_bytes, _n);
        /* Write a short "half manifest". */
        static unsigned char halfmbuf[64];
        for (unsigned i = 0; i < 64u; i++) halfmbuf[i] = (unsigned char)(i + 1u);
        luaport_save_result_t _r; lpspp_mem_zero(&_r, sizeof(_r));
        (void)luaport_save_write_reserved(G, D, LPSPP_SYSTEM_LABEL,
            _gid, LPSPP_MANIFEST_NAME, halfmbuf, 64u,
            scratch, scratch_bytes, _n, &_r);
        int vrc = luaport_save_pair_validate(G, D, _gid, 0, 0, 0,
            2u, scratch, scratch_bytes, &vr);
        vrc;
    }));

    /* ---- S7: valid publish, then rewrite manifest with CORRUPTED
     * bytes (flip one body byte -- body_fnv will disagree). */
    LPSPP_SCN(6, s7_corrupted_manifest, 7, 0, ({
        lpspp_mk_descriptor(&desc, _n, sav_fnv, hdr_fnv);
        int rc = luaport_save_pair_write_member(G, D, _gid, &desc.members[0], sav_data, LPSPP_SELFTEST_SAV_BYTES, scratch, scratch_bytes, _n);
        if (rc == LPSPP_OK) rc = luaport_save_pair_write_member(G, D, _gid, &desc.members[1], hdr_data, LPSPP_SELFTEST_HDR_BYTES, scratch, scratch_bytes, _n);
        if (rc == LPSPP_OK) rc = luaport_save_pair_write_manifest(G, D, _gid, &desc, scratch, scratch_bytes, _n);
        if (rc == LPSPP_OK) {
            static unsigned char tmp[LPSPP_MANIFEST_BYTES];
            (void)luaport_save_pair_manifest_serialize(&desc, tmp, LPSPP_MANIFEST_BYTES, 0);
            tmp[10] ^= 0x80u;    /* flip one native_id byte; body_fnv now disagrees */
            luaport_save_result_t _r; lpspp_mem_zero(&_r, sizeof(_r));
            (void)luaport_save_write_reserved(G, D, LPSPP_SYSTEM_LABEL,
                _gid, LPSPP_MANIFEST_NAME, tmp, LPSPP_MANIFEST_BYTES,
                scratch, scratch_bytes, _n ^ 0xCCCCCCCCULL, &_r);
        }
        int vrc = luaport_save_pair_validate(G, D, _gid, 0, 0, 0,
            2u, scratch, scratch_bytes, &vr);
        vrc;
    }));

    /* ---- S8: valid publish, then validate with WRONG expected generation. */
    LPSPP_SCN(7, s8_generation_mismatch, 8, 0, ({
        lpspp_mk_descriptor(&desc, _n, sav_fnv, hdr_fnv);
        (void)luaport_save_pair_write_member(G, D, _gid, &desc.members[0], sav_data, LPSPP_SELFTEST_SAV_BYTES, scratch, scratch_bytes, _n);
        (void)luaport_save_pair_write_member(G, D, _gid, &desc.members[1], hdr_data, LPSPP_SELFTEST_HDR_BYTES, scratch, scratch_bytes, _n);
        (void)luaport_save_pair_write_manifest(G, D, _gid, &desc, scratch, scratch_bytes, _n);
        int vrc = luaport_save_pair_validate(G, D, _gid, 0, 0,
            desc.generation_id ^ 0xFFFFFFFFULL,
            2u, scratch, scratch_bytes, &vr);
        vrc;
    }));

    /* ---- S9: valid publish, then overwrite member0 with DIFFERENT bytes. */
    LPSPP_SCN(8, s9_corrupt_member0, 9, 0, ({
        lpspp_mk_descriptor(&desc, _n, sav_fnv, hdr_fnv);
        (void)luaport_save_pair_write_member(G, D, _gid, &desc.members[0], sav_data, LPSPP_SELFTEST_SAV_BYTES, scratch, scratch_bytes, _n);
        (void)luaport_save_pair_write_member(G, D, _gid, &desc.members[1], hdr_data, LPSPP_SELFTEST_HDR_BYTES, scratch, scratch_bytes, _n);
        (void)luaport_save_pair_write_manifest(G, D, _gid, &desc, scratch, scratch_bytes, _n);
        static unsigned char bad_sav[LPSPP_SELFTEST_SAV_BYTES];
        lpspp_fill_synth(bad_sav, LPSPP_SELFTEST_SAV_BYTES, _n ^ 0x1234567890ABCDEFULL);
        (void)lpspp_overwrite_file(G, D, _gid, "battery.sav", bad_sav,
            LPSPP_SELFTEST_SAV_BYTES, scratch, scratch_bytes,
            _n ^ 0xBBBBULL);
        int vrc = luaport_save_pair_validate(G, D, _gid, 0, 0, 0,
            2u, scratch, scratch_bytes, &vr);
        vrc;
    }));

    /* ---- S10: valid publish, then overwrite member1 with DIFFERENT bytes. */
    LPSPP_SCN(9, s10_corrupt_member1, 10, 0, ({
        lpspp_mk_descriptor(&desc, _n, sav_fnv, hdr_fnv);
        (void)luaport_save_pair_write_member(G, D, _gid, &desc.members[0], sav_data, LPSPP_SELFTEST_SAV_BYTES, scratch, scratch_bytes, _n);
        (void)luaport_save_pair_write_member(G, D, _gid, &desc.members[1], hdr_data, LPSPP_SELFTEST_HDR_BYTES, scratch, scratch_bytes, _n);
        (void)luaport_save_pair_write_manifest(G, D, _gid, &desc, scratch, scratch_bytes, _n);
        static unsigned char bad_hdr2[LPSPP_SELFTEST_HDR_BYTES];
        lpspp_fill_synth(bad_hdr2, LPSPP_SELFTEST_HDR_BYTES, _n ^ 0x9876543210ULL);
        (void)lpspp_overwrite_file(G, D, _gid, "battery.hdr", bad_hdr2,
            LPSPP_SELFTEST_HDR_BYTES, scratch, scratch_bytes,
            _n ^ 0xAAAAULL);
        int vrc = luaport_save_pair_validate(G, D, _gid, 0, 0, 0,
            2u, scratch, scratch_bytes, &vr);
        vrc;
    }));

    /* ---- S11: valid publish, validate with WRONG native_id. */
    LPSPP_SCN(10, s11_identity_mismatch, 11, 0, ({
        lpspp_mk_descriptor(&desc, _n, sav_fnv, hdr_fnv);
        (void)luaport_save_pair_write_member(G, D, _gid, &desc.members[0], sav_data, LPSPP_SELFTEST_SAV_BYTES, scratch, scratch_bytes, _n);
        (void)luaport_save_pair_write_member(G, D, _gid, &desc.members[1], hdr_data, LPSPP_SELFTEST_HDR_BYTES, scratch, scratch_bytes, _n);
        (void)luaport_save_pair_write_manifest(G, D, _gid, &desc, scratch, scratch_bytes, _n);
        char wrong_native[LPSPP_NATIVE_ID_LEN];
        for (unsigned i = 0; i < LPSPP_NATIVE_ID_LEN; i++) wrong_native[i] = (char)("WRONG_ID_0000000"[i]);
        int vrc = luaport_save_pair_validate(G, D, _gid,
            wrong_native, desc.universal_id, desc.generation_id,
            2u, scratch, scratch_bytes, &vr);
        vrc;
    }));

    /* ---- S12: valid publish, validate twice (idempotency). */
    LPSPP_SCN(11, s12_idempotent_validate, 12, 1, ({
        lpspp_mk_descriptor(&desc, _n, sav_fnv, hdr_fnv);
        int rc = luaport_save_pair_write_member(G, D, _gid, &desc.members[0], sav_data, LPSPP_SELFTEST_SAV_BYTES, scratch, scratch_bytes, _n);
        if (rc == LPSPP_OK) rc = luaport_save_pair_write_member(G, D, _gid, &desc.members[1], hdr_data, LPSPP_SELFTEST_HDR_BYTES, scratch, scratch_bytes, _n);
        if (rc == LPSPP_OK) rc = luaport_save_pair_write_manifest(G, D, _gid, &desc, scratch, scratch_bytes, _n);
        if (rc == LPSPP_OK) {
            int v1 = luaport_save_pair_validate(G, D, _gid,
                desc.native_id, desc.universal_id, desc.generation_id,
                2u, scratch, scratch_bytes, &vr);
            int v2 = luaport_save_pair_validate(G, D, _gid,
                desc.native_id, desc.universal_id, desc.generation_id,
                2u, scratch, scratch_bytes, &vr);
            rc = (v1 == LPSPP_OK && v2 == LPSPP_OK && vr.pair_valid == 1) ? LPSPP_OK : LPSPP_E_MEMBER_FNV;
        }
        rc;
    }));

    /* ---- S13: cleanup: publish, cleanup, verify fixture validate
     * NOW fails with manifest missing. */
    LPSPP_SCN(12, s13_cleanup, 13, 0, ({
        lpspp_mk_descriptor(&desc, _n, sav_fnv, hdr_fnv);
        (void)luaport_save_pair_write_member(G, D, _gid, &desc.members[0], sav_data, LPSPP_SELFTEST_SAV_BYTES, scratch, scratch_bytes, _n);
        (void)luaport_save_pair_write_member(G, D, _gid, &desc.members[1], hdr_data, LPSPP_SELFTEST_HDR_BYTES, scratch, scratch_bytes, _n);
        (void)luaport_save_pair_write_manifest(G, D, _gid, &desc, scratch, scratch_bytes, _n);
        (void)luaport_save_pair_cleanup(G, D, _gid, scratch, scratch_bytes);
        int vrc = luaport_save_pair_validate(G, D, _gid, 0, 0, 0,
            2u, scratch, scratch_bytes, &vr);
        vrc;
    }));

#undef LPSPP_SCN

    out->overall_status = (out->scenarios_pass == out->scenarios_run) ? LPSPP_OK : -1;
    return out->overall_status;
}
