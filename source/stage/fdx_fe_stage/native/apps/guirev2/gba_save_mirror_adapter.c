/* LUAp0rt U1 (2026-11-23) -- GBA adapter of the universal save-mirror core. See gba_save_mirror_adapter.h. No I/O. */
#include "gba_save_mirror_adapter.h"

/* copies a 16-byte (possibly unterminated) id field into a terminated string; 1 iff 1..max chars, all printable */
static int lpgma_id(char out[17], const char *in16, u32 max)
{
    u32 n = 0;
    while (n < 16 && in16[n]) { if ((unsigned char)in16[n] <= ' ' || (unsigned char)in16[n] > '~') return 0; out[n] = in16[n]; n++; }
    for (u32 i = n; i < 17; i++) out[i] = 0;
    for (u32 i = n; i < 16; i++) if (in16[i]) return 0;          /* garbage after the terminator */
    return n >= 1 && n <= max;
}

int luaport_gba_mirror_request(const luaport_save_mirror_eligibility_t *er,
                               const char *ouid, const char *onid,
                               const unsigned char *sav, u32 sav_n,
                               const unsigned char *hdr, u32 hdr_n,
                               lpgma_ids_t *ids, lpmc_request_t *req)
{
    char suid[17], snid[17];
    unsigned char *z = (unsigned char *)req;
    for (u32 i = 0; i < sizeof(*req); i++) z[i] = 0;
    if (!er || er->verdict != LPSME_V_ELIGIBLE) return LPGMA_NOT_ELIGIBLE;
    if (!ouid || !onid || !lpgma_id(ids->universal_id, ouid, 16) || !lpgma_id(ids->native_id, onid, 15) ||
        !lpgma_id(suid, er->selected_universal_id, 16) || !lpgma_id(snid, er->selected_native_id, 15))
        return LPGMA_IDENTITY;
    for (u32 i = 0; i < 17; i++)
        if (suid[i] != ids->universal_id[i] || snid[i] != ids->native_id[i]) return LPGMA_IDENTITY;
    if (!er->expected_rom_fnv32 || er->expected_rom_fnv32 != er->observed_rom_fnv32) return LPGMA_ROM_IDENTITY;
    if (!er->header_parse_valid || !er->payload_length_match || !er->payload_checksum_match || !er->source_pair_valid)
        return LPGMA_LGS1;
    if (!sav || !hdr || !sav_n || sav_n > LPGMA_SAV_MAX || !hdr_n || hdr_n > LPGMA_HDR_MAX) return LPGMA_SOURCE;
    if (!er->hdr_embedded_pay_fnv32 || er->hdr_embedded_pay_fnv32 != lpmc_fnv32(sav, sav_n)) return LPGMA_SOURCE;
    req->system = LPGMA_SYSTEM;
    req->system_id = LPGMA_SYSTEM_ID;
    req->universal_id = ids->universal_id;
    req->native_id = ids->native_id;
    req->member_count = 2;
    req->members[0].name = LPGMA_SAV_NAME; req->members[0].data = sav; req->members[0].size = sav_n;
    req->members[1].name = LPGMA_HDR_NAME; req->members[1].data = hdr; req->members[1].size = hdr_n;
    return LPGMA_OK;
}

const char *luaport_gba_mirror_status_name(int s)
{
    static const char *const n[] = { "OK", "NOT_ELIGIBLE", "IDENTITY", "ROM_IDENTITY", "LGS1", "SOURCE" };
    return (s >= 0 && s <= LPGMA_SOURCE) ? n[s] : "UNKNOWN";
}
