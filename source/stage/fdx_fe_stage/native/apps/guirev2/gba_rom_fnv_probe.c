/* LUAp0rt GBA ROM-FINGERPRINT ADAPTER — Phase 3D0.5.
 *
 * See gba_rom_fnv_probe.h for the pinned-consumer reproduction audit.
 *
 * This translation unit is a THIN WRAPPER. Its only responsibility is to
 * populate the universal rom_fnv_probe contract with the exact GBA
 * constants (32 KiB rounding, 0xFF padding, 1 MiB cap, FNV-1a 32) and
 * optionally gate the path against the ROM allow-list that already lives
 * in rom_storage.c. All read + hash + fail-closed logic is in the
 * universal service.
 */

#include "gba_rom_fnv_probe.h"

#ifndef LUAPORT_SAVE_HOSTED
#  include "rom_storage.h"   /* luaport_rom_path_allowed */
#endif

void luaport_gba_rom_fnv_contract(luaport_rom_fnv_probe_contract_t *out)
{
    u32 i;
    if (!out) return;
    for (i = 0; i < sizeof(*out); i++) ((unsigned char *)out)[i] = 0;
    out->round_boundary_bytes = LPGBA_ROM_FNV_ROUND_BOUNDARY;
    out->pad_byte             = LPGBA_ROM_FNV_PAD_BYTE;
    out->cap_bytes            = LPGBA_ROM_FNV_CAP_BYTES;
    out->max_file_bytes       = LPGBA_ROM_FNV_MAX_FILE_BYTES;
    out->fnv_seed             = LPGBA_ROM_FNV_SEED;
    out->fnv_prime            = LPGBA_ROM_FNV_PRIME;
    out->read_chunk_size      = LPGBA_ROM_FNV_READ_CHUNK;
}

int luaport_gba_rom_fnv_probe(void *G, void *D,
                              const char *path,
                              int enforce_rom_path_allow,
                              unsigned char *scratch, u32 scratch_bytes,
                              luaport_rom_fnv_probe_result_t *out)
{
    luaport_rom_fnv_probe_contract_t c;
    u32 i;

    if (!out) return LPROM_FNV_UNAVAILABLE_PATH;
    for (i = 0; i < sizeof(*out); i++) ((unsigned char *)out)[i] = 0;

    if (!path || !*path) { out->status = LPROM_FNV_UNAVAILABLE_PATH; return out->status; }

#ifndef LUAPORT_SAVE_HOSTED
    if (enforce_rom_path_allow && !luaport_rom_path_allowed(path)) {
        out->status = LPROM_FNV_UNAVAILABLE_PATH; return out->status;
    }
#else
    (void)enforce_rom_path_allow;
#endif

    luaport_gba_rom_fnv_contract(&c);
    return luaport_rom_fnv_probe(G, D, path, &c, scratch, scratch_bytes, out);
}
