/* LUAp0rt U1 (2026-11-23) -- universal two-slot USB save-mirror core. Contract: save_mirror_core.h.
 * Writes ONLY through luaport_save_write (staging, read-back, verified .bak, exclusive final, .ok sentinel) into the
 * TARGET slot; never opens the newest valid slot for writing; never unlinks, renames or repairs anything itself. */
#include "save_mirror_core.h"
#include "save_storage.h"
#include "save_pair_publish.h"

#define LPMC_LPCT 0x5443504Cu   /* save_storage commit sentinel magic, "LPCT" */

u32 lpmc_fnv32(const unsigned char *p, u32 n)
{
    u32 h = 0x811C9DC5u;
    while (n--) { h ^= *p++; h *= 0x01000193u; }
    return h;
}

static u32 g32(const unsigned char *p) { return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24); }
static u64 g64(const unsigned char *p) { return (u64)g32(p) | ((u64)g32(p + 4) << 32); }
static void p32(unsigned char *p, u32 v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24); }
static void p64(unsigned char *p, u64 v) { p32(p, (u32)v); p32(p + 4, (u32)(v >> 32)); }
static void zero(void *p, u32 n) { unsigned char *c = (unsigned char *)p; while (n--) *c++ = 0; }

/* fixed-width (NUL-padded) copy of a C string; returns its length, or LPMC_ID_LEN + 1 if it does not fit */
static u32 pad16(unsigned char dst[16], const char *s)
{
    u32 i = 0;
    zero(dst, 16);
    while (s[i]) { if (i >= 15) return LPMC_ID_LEN + 1; dst[i] = (unsigned char)s[i]; i++; }
    return i;
}

static int eq16(const unsigned char *a, const unsigned char *b)
{
    for (u32 i = 0; i < 16; i++) if (a[i] != b[i]) return 0;
    return 1;
}

/* slot-A label is req->system; slot B appends '2' */
static int slot_label(const lpmc_request_t *req, int slot, char lab[9])
{
    u32 n = 0;
    while (req->system[n]) { if (n >= 7) return 0; lab[n] = req->system[n]; n++; }
    if (slot) lab[n++] = '2';
    lab[n] = 0;
    return luaport_save_validate_system(lab);
}

static int req_ok(const lpmc_request_t *req, int need_data)
{
    char lab[9];
    unsigned char t[16];
    if (!req || !req->system || !req->universal_id || !req->native_id) return 0;
    if (!slot_label(req, 0, lab) || !slot_label(req, 1, lab)) return 0;
    if (!luaport_save_validate_game_id(req->universal_id)) return 0;
    u32 nl = pad16(t, req->native_id);
    if (nl == 0 || nl > 15) return 0;
    if (req->member_count < 1 || req->member_count > LPMC_MAX_MEMBERS) return 0;
    for (u32 i = 0; i < req->member_count; i++) {
        const char *nm = req->members[i].name;
        if (!nm || pad16(t, nm) > 15 || !luaport_save_validate_name(nm)) return 0;
        if (need_data && (!req->members[i].data || !req->members[i].size || req->members[i].size > LUAPORT_SAVE_SIZE_MAX)) return 0;
    }
    return 1;
}

/* reads <name>.ok; returns 1 and the LPCT record fields iff it is exactly 16 bytes with the LPCT magic */
static int read_ok(void *G, void *D, const char *lab, const char *uid, const char *name, u32 *size, u32 *fnv)
{
    char okn[LUAPORT_SAVE_NAME_MAX + 1];
    unsigned char r[16];
    u32 n = 0, i = 0;
    while (name[i] && i < LUAPORT_SAVE_NAME_MAX - 3) { okn[i] = name[i]; i++; }
    okn[i] = '.'; okn[i + 1] = 'o'; okn[i + 2] = 'k'; okn[i + 3] = 0;
    if (luaport_save_read(G, D, lab, uid, okn, r, sizeof(r), &n) != LPS_OK || n != 16 || g32(r) != LPMC_LPCT) return 0;
    *size = g32(r + 4); *fnv = g32(r + 8);
    return 1;
}

typedef struct {
    u32 version, system_id, slot, member_count;
    u64 sequence, generation;
    unsigned char nid[16], uid[16], name[2][16];
    u32 bytes[2], fnv[2];
} lpmc_parsed_t;

static int parse_v2(const unsigned char *b, lpmc_parsed_t *m)
{
    if (g32(b) != LPSPP_MAGIC || g32(b + 4) != 2u || g32(b + 156) != LPSPP_FOOTER_SENTINEL) return 0;
    if (g32(b + 152) != lpmc_fnv32(b, 152) || g32(b + 68)) return 0;
    for (u32 i = 140; i < 152; i++) if (b[i]) return 0;
    m->version = 2; m->system_id = g32(b + 8); m->slot = g32(b + 12);
    m->sequence = g64(b + 16); m->generation = g64(b + 24); m->member_count = g32(b + 64);
    if (m->slot > 1u || !m->sequence || !m->generation || m->member_count < 1u || m->member_count > 2u) return 0;
    for (u32 i = 0; i < 16; i++) { m->nid[i] = b[32 + i]; m->uid[i] = b[48 + i]; }
    for (u32 k = 0; k < 2; k++) {
        const unsigned char *r = b + 72 + 32 * k;
        for (u32 i = 24; i < 32; i++) if (r[i]) return 0;
        if (k >= m->member_count) { for (u32 i = 0; i < 24; i++) if (r[i]) return 0; continue; }
        if (r[15]) return 0;
        for (u32 i = 0; i < 16; i++) m->name[k][i] = r[i];
        m->bytes[k] = g32(r + 16); m->fnv[k] = g32(r + 20);
    }
    return 1;
}

int lpmc_manifest_v2_write(unsigned char b[LPMC_V2_BYTES], const lpmc_request_t *req, u32 slot, u64 sequence,
                           u64 generation, u32 policy_epoch, const u32 *bytes, const u32 *fnv)
{
    zero(b, LPMC_V2_BYTES);
    if (!req_ok(req, 0) || slot > 1u || !sequence || !generation) return 0;
    p32(b, LPSPP_MAGIC); p32(b + 4, 2u); p32(b + 8, req->system_id); p32(b + 12, slot);
    p64(b + 16, sequence); p64(b + 24, generation);
    pad16(b + 32, req->native_id);
    for (u32 i = 0; i < 16; i++) b[48 + i] = (unsigned char)req->universal_id[i];
    p32(b + 64, req->member_count);
    for (u32 k = 0; k < req->member_count; k++) {
        unsigned char *r = b + 72 + 32 * k;
        pad16(r, req->members[k].name);
        p32(r + 16, bytes[k]); p32(r + 20, fnv[k]);
    }
    p32(b + 136, policy_epoch);
    p32(b + 152, lpmc_fnv32(b, 152));
    p32(b + 156, LPSPP_FOOTER_SENTINEL);
    return 1;
}

static void slot_check(void *G, void *D, const lpmc_request_t *req, int slot,
                       unsigned char *scratch, u32 cap, lpmc_slot_t *s)
{
    char lab[9];
    unsigned char mb[LPMC_V2_BYTES + 32], want[16];
    lpmc_parsed_t m;
    u32 n = 0, sz = 0, osz = 0, ofnv = 0;
    zero(s, sizeof(*s));
    zero(&m, sizeof(m));
    slot_label(req, slot, lab);
    const char *uid = req->universal_id;
    s->committed = read_ok(G, D, lab, uid, LPMC_MANIFEST_NAME, &osz, &ofnv);
    if (!luaport_save_exists(G, D, lab, uid, LPMC_MANIFEST_NAME, &sz)) {
        s->reason = LPMC_R_ABSENT;
        for (u32 i = 0; i < req->member_count; i++)
            if (luaport_save_exists(G, D, lab, uid, req->members[i].name, &sz)) s->reason = LPMC_R_NO_MANIFEST;
        return;
    }
    int rc = luaport_save_read(G, D, lab, uid, LPMC_MANIFEST_NAME, mb, sizeof(mb), &n);
    if (rc != LPS_OK) { s->reason = (rc == LPS_ERR_OVERFLOW) ? LPMC_R_MANIFEST_FORMAT : LPMC_R_MANIFEST_READ; return; }
    if (n == LPMC_V2_BYTES) {
        if (!parse_v2(mb, &m)) { s->reason = LPMC_R_MANIFEST_FORMAT; return; }
    } else if (n == LPMC_V1_BYTES && slot == 0) {
        luaport_save_pair_descriptor_t d;
        if (luaport_save_pair_manifest_parse(mb, n, &d) != LPSPP_OK) { s->reason = LPMC_R_MANIFEST_FORMAT; return; }
        m.version = 1; m.system_id = d.system_id; m.slot = 0; m.sequence = 0; m.generation = d.generation_id;
        m.member_count = d.member_count;
        for (u32 i = 0; i < 16; i++) { m.nid[i] = (unsigned char)d.native_id[i]; m.uid[i] = (unsigned char)d.universal_id[i]; }
        for (u32 k = 0; k < d.member_count && k < 2; k++) {
            for (u32 i = 0; i < 16; i++) m.name[k][i] = (unsigned char)d.members[k].name[i];
            m.bytes[k] = d.members[k].bytes; m.fnv[k] = d.members[k].fnv32;
        }
    } else { s->reason = LPMC_R_MANIFEST_FORMAT; return; }
    s->version = m.version; s->sequence = m.sequence; s->generation = m.generation;
    pad16(want, req->native_id);
    if (m.system_id != req->system_id || !eq16(m.uid, (const unsigned char *)uid) || !eq16(m.nid, want)) {
        s->reason = LPMC_R_IDENTITY; return;
    }
    if (m.slot != (u32)slot) { s->reason = LPMC_R_SLOT_FIELD; return; }
    if (m.member_count != req->member_count) { s->reason = LPMC_R_MEMBER_SET; return; }
    for (u32 k = 0; k < m.member_count; k++) {
        pad16(want, req->members[k].name);
        if (!eq16(m.name[k], want)) { s->reason = LPMC_R_MEMBER_SET; return; }
    }
    if (!s->committed || osz != n || ofnv != lpmc_fnv32(mb, n)) { s->reason = LPMC_R_MANIFEST_OK; return; }
    for (u32 k = 0; k < m.member_count; k++) {
        u32 got = 0;
        if (luaport_save_read(G, D, lab, uid, req->members[k].name, scratch, cap, &got) != LPS_OK) { s->reason = LPMC_R_MEMBER_READ; return; }
        u32 f = lpmc_fnv32(scratch, got);
        if (got != m.bytes[k] || f != m.fnv[k]) { s->reason = LPMC_R_MEMBER_DATA; return; }
        if (!read_ok(G, D, lab, uid, req->members[k].name, &osz, &ofnv) || osz != got || ofnv != f) { s->reason = LPMC_R_MEMBER_OK; return; }
        s->bytes[k] = got; s->fnv[k] = f;
    }
    s->reason = LPMC_R_VALID;
}

int lpmc_classify(void *G, void *D, const lpmc_request_t *req, unsigned char *scratch, u32 cap, lpmc_state_t *out)
{
    zero(out, sizeof(*out));
    out->newest = -1;
    if (!req_ok(req, 0) || !scratch || cap < LUAPORT_SAVE_SCRATCH_MIN) return out->state = LPMC_S_INPUT;
    slot_check(G, D, req, 0, scratch, cap, &out->slot[0]);
    slot_check(G, D, req, 1, scratch, cap, &out->slot[1]);
    const lpmc_slot_t *a = &out->slot[0], *b = &out->slot[1];
    if (a->reason == LPMC_R_IDENTITY || b->reason == LPMC_R_IDENTITY) return out->state = LPMC_S_FOREIGN;
    int va = (a->reason == LPMC_R_VALID), vb = (b->reason == LPMC_R_VALID);
    if (va && vb && a->sequence == b->sequence) return out->state = LPMC_S_AMBIGUOUS;
    if (va || vb) {
        out->newest = (va && (!vb || a->sequence > b->sequence)) ? 0 : 1;
        out->newest_sequence = out->slot[out->newest].sequence;
        return out->state = LPMC_S_VALID;
    }
    return out->state = (a->committed || b->committed) ? LPMC_S_DAMAGED : LPMC_S_NONE;
}

int lpmc_commit(void *G, void *D, const lpmc_request_t *req, const lpmp_policy_t *policy, u64 nonce,
                unsigned char *scratch, u32 cap, lpmc_result_t *out)
{
    luaport_save_result_t r;
    unsigned char mb[LPMC_V2_BYTES];
    char lab[9];
    zero(out, sizeof(*out));
    out->target = -1;
    out->before.newest = out->after.newest = -1;
    if (!req_ok(req, 1) || !scratch || cap < LUAPORT_SAVE_SCRATCH_MIN) return out->status = LPMC_REFUSE_INPUT;
    if (!policy || policy->status != LPMP_OK) return out->status = LPMC_REFUSE_POLICY;   /* OFF: no USB access at all */
    for (u32 i = 0; i < req->member_count; i++) {
        out->bytes[i] = req->members[i].size;
        out->fnv[i] = lpmc_fnv32(req->members[i].data, req->members[i].size);
    }
    lpmc_classify(G, D, req, scratch, cap, &out->before);
    if (out->before.state != LPMC_S_NONE && out->before.state != LPMC_S_VALID) return out->status = LPMC_REFUSE_STATE;
    out->op = (out->before.state == LPMC_S_NONE) ? LPMC_OP_NEW : LPMC_OP_UPDATE;
    if (!lpmp_allows(policy, req->system_id, req->universal_id, out->op == LPMC_OP_NEW ? LPMP_MODE_NEW : LPMP_MODE_UPDATE))
        return out->status = LPMC_REFUSE_POLICY;
    u64 seq = 1;
    out->target = 0;
    if (out->op == LPMC_OP_UPDATE) {
        const lpmc_slot_t *nw = &out->before.slot[out->before.newest];
        int same = 1;
        for (u32 i = 0; i < req->member_count; i++)
            if (nw->bytes[i] != out->bytes[i] || nw->fnv[i] != out->fnv[i]) same = 0;
        if (same) { out->target = -1; return out->status = LPMC_SKIP_UNCHANGED; }
        out->target = 1 - out->before.newest;
        seq = out->before.newest_sequence + 1;
        if (!seq) return out->status = LPMC_REFUSE_SEQUENCE;
    }
    out->sequence = seq;
    out->generation = (nonce ^ 0x9E3779B97F4A7C15ULL) | 1u;
    slot_label(req, out->target, lab);
    for (u32 i = 0; i < req->member_count; i++) {
        zero(&r, sizeof(r));
        int rc = luaport_save_write(G, D, lab, req->universal_id, req->members[i].name, req->members[i].data,
                                    req->members[i].size, scratch, cap, nonce + 1 + i, &r);
        out->member_status[i] = (rc != LPS_OK) ? rc : r.status;
        if (rc != LPS_OK || r.status != LPS_OK || r.committed_bytes != out->bytes[i] || r.verified_fnv32 != out->fnv[i])
            return out->status = LPMC_REFUSE_WRITE;
    }
    if (!lpmc_manifest_v2_write(mb, req, (u32)out->target, seq, out->generation, policy->epoch, out->bytes, out->fnv))
        return out->status = LPMC_REFUSE_MANIFEST;
    zero(&r, sizeof(r));
    int mrc = luaport_save_write(G, D, lab, req->universal_id, LPMC_MANIFEST_NAME, mb, LPMC_V2_BYTES,
                                 scratch, cap, nonce ^ 0x5A5A5A5A5A5A5A5AULL, &r);
    out->manifest_status = (mrc != LPS_OK) ? mrc : r.status;
    if (mrc != LPS_OK || r.status != LPS_OK) return out->status = LPMC_REFUSE_MANIFEST;
    lpmc_classify(G, D, req, scratch, cap, &out->after);
    const lpmc_slot_t *t = &out->after.slot[out->target];
    if (out->after.state != LPMC_S_VALID || out->after.newest != out->target || out->after.newest_sequence != seq)
        return out->status = LPMC_REFUSE_VERIFY;
    for (u32 i = 0; i < req->member_count; i++)
        if (t->bytes[i] != out->bytes[i] || t->fnv[i] != out->fnv[i]) return out->status = LPMC_REFUSE_VERIFY;
    return out->status = LPMC_OK;
}

const char *lpmc_state_name(int s)
{
    static const char *const n[] = { "NONE", "VALID", "AMBIGUOUS", "DAMAGED", "FOREIGN", "INPUT" };
    return (s >= 0 && s <= LPMC_S_INPUT) ? n[s] : "UNKNOWN";
}

const char *lpmc_status_name(int s)
{
    static const char *const n[] = { "REFUSE_VERIFY", "REFUSE_MANIFEST", "REFUSE_WRITE", "REFUSE_SEQUENCE", "REFUSE_STATE",
                                     "REFUSE_POLICY", "REFUSE_INPUT", "OK", "SKIP_UNCHANGED" };
    return (s >= -7 && s <= 1) ? n[s + 7] : "UNKNOWN";
}
