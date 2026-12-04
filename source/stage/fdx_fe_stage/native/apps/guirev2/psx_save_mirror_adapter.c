/* LUAp0rt USB1 (2026-11-27, EXPERIMENTAL) -- PS1 adapter of the universal save service. See psx_save_mirror_adapter.h.
 * Reads /savedata0/psx and the operator policy only; every USB write goes through lpmc_commit (save_mirror_core.c). */
#include "psx_save_mirror_adapter.h"
#include <stdio.h>

static void lppxa_zero(void *p, u32 n) { unsigned char *b = (unsigned char *)p; while (n--) *b++ = 0; }
static int  lppxa_idc(unsigned char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }

int luaport_psx_card_check(const unsigned char *c, u32 n)
{
    if (!c || n != LPPXA_CARD_BYTES) return LPPXA_CARD_SIZE;
    if (c[0] != 'M' || c[1] != 'C') return LPPXA_CARD_FORMAT;
    u32 saves = 0;
    for (u32 f = 0; f < 16; f++) {                 /* frame 0 (header) and the 15 directory frames of block 0 */
        const unsigned char *p = c + f * 128u;
        unsigned char x = 0;
        for (u32 i = 0; i < 127; i++) x ^= p[i];
        if (x != p[127]) return LPPXA_CARD_FORMAT;
        if (f && p[0] == 0x51) saves++;
    }
    return saves ? LPPXA_CARD_OK : LPPXA_CARD_BLANK;
}

void luaport_psx_mirror_run(void *G, void *D, int clean, const unsigned char *gid, lpmp_policy_t *pol, u64 nonce,
                            unsigned char *card, u32 cap, unsigned char *scratch, u32 scap, lpmc_result_t *res,
                            lppxa_report_t *rep)
{
    lppxa_zero(rep, sizeof(*rep));

    /* 0. gate: a clean PS1 return, then the operator policy (read only then; absent / invalid / no systems bit 2 = OFF) */
    int on = 0;
    if (clean) { lpmp_read(G, D, pol); on = pol->status == LPMP_OK && (pol->systems & (1u << LPPXA_SYSTEM_ID)); }
    printf("PS1 MIRROR POLICY: clean_return=%d status=%s mode=%u systems=0x%x epoch=%u -> %s\n", clean,
           clean ? lpmp_status_name(pol->status) : "NOT_READ", pol->mode, pol->systems, pol->epoch, on ? "ON" : "OFF");
    if (!on) return;

    /* 1. the game just played: the 9-char save id the PS1 consumer handed over (reserved0[2..11]) */
    rep->id_ok = !gid[9];
    for (u32 i = 0; i < 9; i++) if (!lppxa_idc(gid[i])) rep->id_ok = 0;

    /* 2. its two master cards: read (read-only), check, ONE core call each (create, update, or skip when the newest USB
     *    generation is identical). An absent or refused card is never handed to the core. */
    for (u32 k = 0; rep->id_ok && k < 2; k++) {
        char nid[LPPXA_NID_LEN + 1], uid[17];
        for (u32 i = 0; i < 9; i++) nid[i] = (char)gid[i];
        nid[9] = '_'; nid[10] = (char)('1' + k); nid[11] = 0;
        u32 got = 0, h = lpmc_fnv32((const unsigned char *)nid, LPPXA_NID_LEN);
        for (u32 i = 0; i < 8; i++) { uid[i] = '0'; uid[8 + i] = "0123456789abcdef"[(h >> (28 - 4 * i)) & 15u]; }
        uid[16] = 0;
        int rc = luaport_source_savedata0_read(G, D, LPPXA_SYSTEM, nid, ".mcd", card, cap, &got);
        int cv = (rc == LPS_OK) ? luaport_psx_card_check(card, got) : -1;
        int st = 0;
        lppxa_zero(res, sizeof(*res));
        if (rc == LPS_ERR_NOT_FOUND) rep->absent++;
        else if (cv) rep->refused++;
        else {
            lpmc_request_t q;
            lppxa_zero(&q, sizeof(q));
            q.system = LPPXA_SYSTEM; q.system_id = LPPXA_SYSTEM_ID; q.universal_id = uid; q.native_id = nid;
            q.member_count = 1; q.members[0].name = LPPXA_MEMBER; q.members[0].data = card; q.members[0].size = got;
            st = lpmc_commit(G, D, &q, pol, nonce + 16u * k, scratch, scap, res);
            if (st == LPMC_OK) rep->written++; else if (st == LPMC_SKIP_UNCHANGED) rep->unchanged++; else rep->failed++;
        }
        printf("PS1 MIRROR CARD: %s uid=%s %s rc=%d card=%d fnv=0x%08x -> %s/%d seq=%llu m=%d/%d\n", nid, uid,
               rc == LPS_ERR_NOT_FOUND ? "ABSENT" : cv ? "REFUSE_SOURCE" : lpmc_status_name(st), rc, cv, res->fnv[0],
               lpmc_state_name(res->after.state), res->after.newest, (unsigned long long)res->after.newest_sequence,
               res->member_status[0], res->manifest_status);
    }
    printf("PS1 MIRROR RESULT: id='%.9s' id_ok=%d absent=%u written=%u unchanged=%u refused=%u failed=%u\n",
           (const char *)gid, rep->id_ok, rep->absent, rep->written, rep->unchanged, rep->refused, rep->failed);
}
