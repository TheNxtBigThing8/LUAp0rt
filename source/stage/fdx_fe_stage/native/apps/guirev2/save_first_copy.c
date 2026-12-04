/* LUAp0rt V1_C4 fix S4 (Claude Opus 5.5, 2026-11-30) -- first-copy USB backup of an existing GBA / SNES save.
 * See save_first_copy.h. Reads /savedata0 and the operator policy only; every USB write goes through lpmc_commit.
 * Modelled on n64_save_mirror_adapter.c (N64 R4) and psx_save_mirror_adapter.c (USB1). GPL-2.0-or-later. */
#include "save_first_copy.h"
#include "lpl_handoff.h"          /* LPL_OFF_CONS_SAVE_ID: the consumer's save id slot (N64 R4 contract) */
#include <stdio.h>

static void lpfc_zero(void *p, u32 n) { unsigned char *b = (unsigned char *)p; while (n--) *b++ = 0; }

/* 1 iff the slot holds the consumer's exact id form; copies it (NUL-terminated) and, for GBA, the ROM FNV it carries */
static int lpfc_id(u32 sys, const unsigned char *g, char id[16], u32 *rom)
{
    u32 n = 0, h = 0;
    if (!g) return 0;
    while (n < 16u && g[n]) n++;
    if (n != (sys == LPSNA_SYSTEM_ID ? 8u : 13u)) return 0;
    for (u32 i = 0; i < n; i++) {
        unsigned char c = g[i];
        if (sys == LPSNA_SYSTEM_ID) {                         /* snes_save.c put_hex8: lower-case hex */
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return 0;
        } else if (i < 4u) {                                  /* gba_save.c gs_code_byte: [A-Za-z0-9], else '_' */
            if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_')) return 0;
        } else if (i == 4u) {
            if (c != '_') return 0;
        } else {                                              /* gs_hexdigit: upper-case hex of the ROM FNV */
            if (c >= '0' && c <= '9') h = (h << 4) | (u32)(c - '0');
            else if (c >= 'A' && c <= 'F') h = (h << 4) | (u32)(c - 'A' + 10);
            else return 0;
        }
        id[i] = (char)c;
    }
    id[n] = 0;
    *rom = h;
    return 1;
}

static int lpfc_blank(const unsigned char *s, u32 n)
{
    for (u32 i = 1; i < n; i++) if (s[i] != s[0]) return 0;
    return 1;
}

/* the objective checks of save_first_copy.h; LPFC_OK or the first reason that fails */
static int lpfc_gba_check(const unsigned char *sav, u32 sn, const unsigned char *hdr, u32 hn, u32 rom)
{
    unsigned int cls = 0, region = 0, hrom = 0, pay = 0;
    if (luaport_gba_lgs1_parse(hdr, hn, &cls, &region, &hrom, &pay) != 0) return LPFC_E_HEADER;
    if (hrom != rom) return LPFC_E_ROM;
    if (sn != region) return LPFC_E_SIZE;
    if (pay != lpmc_fnv32(sav, sn)) return LPFC_E_PAYLOAD;
    return lpfc_blank(sav, sn) ? LPFC_E_BLANK : LPFC_OK;
}

static int lpfc_snes_check(const unsigned char *srm, u32 n)
{
    if (n < 1024u || n > LPSNA_SRM_MAX || (n & (n - 1u))) return LPFC_E_SIZE;
    return lpfc_blank(srm, n) ? LPFC_E_BLANK : LPFC_OK;
}

/* the request the U1 (GBA) / S1 (SNES) adapter builds for this save: same system label, id, uid rule, members */
static void lpfc_request(u32 sys, const char *id, char uid[17], const unsigned char *sav, u32 sn,
                         const unsigned char *hdr, u32 hn, lpmc_request_t *q)
{
    lpfc_zero(q, sizeof(*q));
    if (sys == LPSNA_SYSTEM_ID) {
        for (u32 i = 0; i < 8u; i++) { uid[i] = '0'; uid[8u + i] = id[i]; }
        uid[16] = 0;
        q->system = LPSNA_SYSTEM; q->member_count = 1; q->members[0].name = LPSNA_MEMBER;
    } else {
        (void)luaport_save_make_game_id((const unsigned char *)id, 13u, uid);
        q->system = LPGMA_SYSTEM; q->member_count = 2; q->members[0].name = LPGMA_SAV_NAME;
        q->members[1].name = LPGMA_HDR_NAME; q->members[1].data = hdr; q->members[1].size = hn;
    }
    q->system_id = sys; q->universal_id = uid; q->native_id = id;
    q->members[0].data = sav; q->members[0].size = sn;
}

void luaport_first_copy_run(void *G, void *D, const struct lpl_block *lpl, lpmp_policy_t *pol, u64 nonce,
                            unsigned char *sav, u32 sav_cap, unsigned char *hdr, u32 hdr_cap,
                            unsigned char *scratch, u32 scap, lpmc_result_t *res)
{
    /* 8 bytes per reason, NUL-padded: no pointer table, so no load-time relocations (and the runtime printf ignores a
       precision, so every name must be NUL-terminated) */
    static const char why_name[9][8] = { "PASS", "NO_ID", "ABSENT", "READ", "HEADER", "ROM", "SIZE", "PAYLOAD", "BLANK" };
    const u32 sys = lpl->ctx[0];
    const int snes = (sys == LPSNA_SYSTEM_ID);
    /* the clean-return test of the U1 / S1 / PS1 / N64 blocks (main.c), verbatim */
    const int clean = ((lpl->shell_flags & LPL_SF_RETURNED) && !(lpl->shell_flags & LPL_SF_BLOCKED) &&
                       !(lpl->res_flags & LPL_RF_SILENT) && (lpl->res_ext_status == 0) &&
                       (((lpl->res_flags & LPL_RF_WROTE) ? lpl->res_session : 0) == 0)) ? 1 : 0;
    char id[16], uid[17];
    u32 rom = 0, sn = 0, hn = 0;
    int on = 0, why = LPFC_E_ID, rc = 0, st = 0;
    if (lpl->ctx[2] != 1u || (sys != LPGMA_SYSTEM_ID && !snes)) return;   /* not a GBA / SNES return */
    id[0] = 0; uid[0] = 0;
    lpfc_zero(res, sizeof(*res));
    /* gate: a clean return, then the operator policy (read only then; absent / invalid / system bit clear = OFF) */
    if (clean) { lpmp_read(G, D, pol); on = pol->status == LPMP_OK && (pol->systems & (1u << sys)); }
    if (on && lpfc_id(sys, (const unsigned char *)lpl + LPL_OFF_CONS_SAVE_ID, id, &rom)) {
        rc = luaport_source_savedata0_read(G, D, snes ? LPSNA_SYSTEM : LPGMA_SYSTEM, id, snes ? ".srm" : ".sav",
                                           sav, sav_cap, &sn);
        why = rc == LPS_ERR_NOT_FOUND ? LPFC_E_ABSENT : rc != LPS_OK ? LPFC_E_READ : LPFC_OK;
        if (why == LPFC_OK && !snes) {
            rc = luaport_source_savedata0_read(G, D, LPGMA_SYSTEM, id, ".hdr", hdr, hdr_cap, &hn);
            why = rc == LPS_ERR_NOT_FOUND ? LPFC_E_HEADER : rc != LPS_OK ? LPFC_E_READ : LPFC_OK;
        }
        if (why == LPFC_OK) why = snes ? lpfc_snes_check(sav, sn) : lpfc_gba_check(sav, sn, hdr, hn, rom);
        if (why == LPFC_OK) {
            lpmc_request_t q;
            lpfc_request(sys, id, uid, sav, sn, hdr, hn, &q);
            st = lpmc_commit(G, D, &q, pol, nonce, scratch, scap, res);
        }
    }
    /* before/after: the core's classification of the two USB slots before and after this call (zero = not run) */
    printf("S4 FIRST COPY: %s clean=%d policy=%s on=%d id='%s' uid='%s' rc=%d check=%s bytes=%u -> %s op=%d slot=%d"
           " before=%s/%d after=%s/%d seq=%llu m=%d/%d/%d\n", snes ? LPSNA_SYSTEM : LPGMA_SYSTEM, clean,
           clean ? lpmp_status_name(pol->status) : "NOT_READ", on, id, uid, rc, on ? why_name[why] : "-", sn,
           !on ? "OFF" : why ? "NOT_BACKED_UP" : lpmc_status_name(st), res->op, res->target,
           lpmc_state_name(res->before.state), res->before.newest, lpmc_state_name(res->after.state), res->after.newest,
           (unsigned long long)res->sequence, res->member_status[0], res->member_status[1], res->manifest_status);
}
