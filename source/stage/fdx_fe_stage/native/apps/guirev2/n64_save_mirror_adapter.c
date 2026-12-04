/* LUAp0rt N64 frontend (Claude 2026-11-28) -- N64 adapter of the universal save service. See n64_save_mirror_adapter.h.
 * Reads /savedata0/n64 and the operator policy only; every USB write goes through lpmc_commit (save_mirror_core.c).
 * Modelled on psx_save_mirror_adapter.c (USB1, hardware-passed). */
#include "n64_save_mirror_adapter.h"
#include <stdio.h>

static void lpn6a_zero(void *p, u32 n) { unsigned char *b = (unsigned char *)p; while (n--) *b++ = 0; }

int luaport_n64_id_ok(const unsigned char *g)
{
    u32 n = 0;
    if (!g) return 0;
    while (n <= LPN6A_ID_MAX && g[n]) {
        unsigned char c = g[n];
        if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_')) return 0;
        n++;
    }
    return n >= 1 && n <= LPN6A_ID_MAX;     /* a NUL within the 16 bytes */
}

int luaport_n64_save_check(const unsigned char *s, u32 n)
{
    if (!s || n != LPN6A_SAVE_BYTES) return LPN6A_SAVE_SIZE;
    for (u32 i = 1; i < n; i++) if (s[i] != s[0]) return LPN6A_SAVE_OK;
    return LPN6A_SAVE_BLANK;
}

void luaport_n64_mirror_run(void *G, void *D, int clean, const unsigned char *gid, lpmp_policy_t *pol, u64 nonce,
                            unsigned char *buf, u32 cap, unsigned char *scratch, u32 scap, lpmc_result_t *res,
                            lpn6a_report_t *rep)
{
    lpn6a_zero(rep, sizeof(*rep));

    /* 0. gate: a clean N64 return, then the operator policy (read only then; absent / invalid / no systems bit 3 = OFF) */
    int on = 0;
    if (clean) { lpmp_read(G, D, pol); on = pol->status == LPMP_OK && (pol->systems & (1u << LPN6A_SYSTEM_ID)); }
    printf("N64 MIRROR POLICY: clean_return=%d status=%s mode=%u systems=0x%x epoch=%u -> %s\n", clean,
           clean ? lpmp_status_name(pol->status) : "NOT_READ", pol->mode, pol->systems, pol->epoch, on ? "ON" : "OFF");
    if (!on) return;

    /* 1. the game just played: the save id the N64 consumer handed over (lpl + 0x340) */
    rep->id_ok = luaport_n64_id_ok(gid);
    for (u32 i = 0; rep->id_ok && i <= LPN6A_ID_MAX && gid[i]; i++) rep->id[i] = (char)gid[i];

    /* 2. its save: read (read-only), check, ONE core call (create, update, or skip when the newest USB generation is
     *    identical). An absent or refused save is never handed to the core. */
    if (rep->id_ok) {
        char uid[17];
        u32 got = 0, h = 0, idn = 0;
        while (rep->id[idn]) idn++;
        h = lpmc_fnv32((const unsigned char *)rep->id, idn);
        for (u32 i = 0; i < 8; i++) { uid[i] = '0'; uid[8 + i] = "0123456789abcdef"[(h >> (28 - 4 * i)) & 15u]; }
        uid[16] = 0;
        int rc = luaport_source_savedata0_read(G, D, LPN6A_SYSTEM, rep->id, ".srm", buf, cap, &got);
        int cv = (rc == LPS_OK) ? luaport_n64_save_check(buf, got) : -1;
        int st = 0;
        lpn6a_zero(res, sizeof(*res));
        if (rc == LPS_ERR_NOT_FOUND) rep->absent++;
        else if (cv) rep->refused++;
        else {
            lpmc_request_t q;
            lpn6a_zero(&q, sizeof(q));
            q.system = LPN6A_SYSTEM; q.system_id = LPN6A_SYSTEM_ID; q.universal_id = uid; q.native_id = rep->id;
            q.member_count = 1; q.members[0].name = LPN6A_MEMBER; q.members[0].data = buf; q.members[0].size = got;
            st = lpmc_commit(G, D, &q, pol, nonce, scratch, scap, res);
            if (st == LPMC_OK) rep->written++; else if (st == LPMC_SKIP_UNCHANGED) rep->unchanged++; else rep->failed++;
        }
        printf("N64 MIRROR SAVE: %s uid=%s %s rc=%d save=%d bytes=%u fnv=0x%08x -> %s/%d seq=%llu m=%d/%d\n", rep->id, uid,
               rc == LPS_ERR_NOT_FOUND ? "ABSENT" : cv ? (cv == LPN6A_SAVE_BLANK ? "REFUSE_BLANK" : "REFUSE_SOURCE") : lpmc_status_name(st),
               rc, cv, got, res->fnv[0], lpmc_state_name(res->after.state), res->after.newest,
               (unsigned long long)res->after.newest_sequence, res->member_status[0], res->manifest_status);
    }
    printf("N64 MIRROR RESULT: id='%s' id_ok=%d absent=%u written=%u unchanged=%u refused=%u failed=%u\n",
           rep->id_ok ? rep->id : "", rep->id_ok, rep->absent, rep->written, rep->unchanged, rep->refused, rep->failed);
}
