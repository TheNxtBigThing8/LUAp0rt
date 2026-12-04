/* LUAp0rt U1 (2026-11-23) -- universal operator policy for USB save mirroring. See save_mirror_policy.h. Read-only. */
#include "save_mirror_policy.h"
#include "save_storage.h"

static u32 lpmp_u32(const unsigned char *p) { return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24); }

static u32 lpmp_fnv(const unsigned char *p, u32 n)
{
    u32 h = 0x811C9DC5u;
    while (n--) { h ^= *p++; h *= 0x01000193u; }
    return h;
}

static int lpmp_hex16(const unsigned char *p)
{
    for (u32 i = 0; i < 16; i++)
        if (!((p[i] >= '0' && p[i] <= '9') || (p[i] >= 'a' && p[i] <= 'f'))) return 0;
    return 1;
}

int lpmp_parse(const unsigned char *b, u32 n, lpmp_policy_t *out)
{
    unsigned char *z = (unsigned char *)out;
    for (u32 i = 0; i < sizeof(*out); i++) z[i] = 0;
    if (n != LPMP_BYTES)                                       return out->status = LPMP_BAD_SIZE;
    if (lpmp_u32(b) != 0x504D504Cu)                            return out->status = LPMP_BAD_MAGIC;    /* 'LPMP' */
    if ((lpmp_u32(b + 4) & 0xFFFFu) != 1u)                     return out->status = LPMP_BAD_VERSION;
    if (lpmp_u32(b + 124) != 0x514D504Cu)                      return out->status = LPMP_BAD_FOOTER;   /* 'LPMQ' */
    if (lpmp_u32(b + 120) != lpmp_fnv(b, 120))                 return out->status = LPMP_BAD_FNV;
    if (lpmp_u32(b + 4) >> 16)                                 return out->status = LPMP_BAD_RESERVED; /* flags */
    for (u32 i = 88; i < 120; i++) if (b[i])                   return out->status = LPMP_BAD_RESERVED;
    u32 mode = lpmp_u32(b + 8), epoch = lpmp_u32(b + 16), cnt = lpmp_u32(b + 20);
    if (!mode || (mode & ~(LPMP_MODE_NEW | LPMP_MODE_UPDATE)) || !epoch || cnt > LPMP_MAX_ALLOW)
        return out->status = LPMP_BAD_FIELD;
    for (u32 k = 0; k < LPMP_MAX_ALLOW; k++) {
        const unsigned char *e = b + 24 + 16 * k;
        if (k < cnt) {
            if (!lpmp_hex16(e)) return out->status = LPMP_BAD_FIELD;
            for (u32 i = 0; i < 16; i++) out->allow[k][i] = (char)e[i];
        } else {
            for (u32 i = 0; i < 16; i++) if (e[i]) return out->status = LPMP_BAD_RESERVED;
        }
    }
    out->mode = mode; out->systems = lpmp_u32(b + 12); out->epoch = epoch; out->allow_count = cnt;
    return out->status = LPMP_OK;
}

int lpmp_read(void *G, void *D, lpmp_policy_t *out)
{
    unsigned char buf[LPMP_BYTES];
    u32 n = 0;
    int rc = luaport_save_read_reserved(G, D, LPMP_LABEL, LPMP_GAME_ID, LPMP_NAME, buf, sizeof(buf), &n);
    if (rc != LPS_OK) {
        unsigned char *z = (unsigned char *)out;
        for (u32 i = 0; i < sizeof(*out); i++) z[i] = 0;
        return out->status = (rc == LPS_ERR_NOT_FOUND) ? LPMP_ABSENT : (rc == LPS_ERR_OVERFLOW) ? LPMP_BAD_SIZE : LPMP_READ_ERROR;
    }
    return lpmp_parse(buf, n, out);
}

int lpmp_allows(const lpmp_policy_t *p, u32 system_id, const char *uid, u32 op_bit)
{
    if (!p || p->status != LPMP_OK || !uid || system_id > 31u) return 0;
    if (!(p->mode & op_bit) || !(p->systems & (1u << system_id))) return 0;
    if (!p->allow_count) return 1;
    for (u32 k = 0; k < p->allow_count; k++) {
        u32 i = 0;
        while (i < 16 && uid[i] && p->allow[k][i] == uid[i]) i++;
        if (i == 16 && !uid[16]) return 1;
    }
    return 0;
}

const char *lpmp_status_name(int s)
{
    static const char *const n[] = { "OK", "ABSENT", "READ_ERROR", "BAD_SIZE", "BAD_MAGIC", "BAD_VERSION", "BAD_FNV",
                                     "BAD_FOOTER", "BAD_RESERVED", "BAD_FIELD" };
    return (s >= 0 && s <= LPMP_BAD_FIELD) ? n[s] : "UNKNOWN";
}
