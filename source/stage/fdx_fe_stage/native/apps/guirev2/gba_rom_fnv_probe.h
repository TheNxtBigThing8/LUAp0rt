#ifndef LUAPORT_GBA_ROM_FNV_PROBE_H
#define LUAPORT_GBA_ROM_FNV_PROBE_H

/* LUAp0rt GBA ROM-FINGERPRINT ADAPTER — Phase 3D0.5.
 *
 * Thin wrapper over the universal luaport_rom_fnv_probe service that fills
 * the exact byte-range + FNV contract the PINNED GBA consumer uses to
 * compute gs_rom_hash. All GBA-specific knowledge lives here; the
 * underlying universal service is system-neutral.
 *
 * ***** REPRODUCTION CONTRACT (audited from the pinned consumer):
 *   Pinned source  : native/consumers/gba_m16c/adapters/gba/gba_save.c
 *   Call site      : gba_save.c:368   gs_rom_hash = gs_fnv(rom, n);
 *   where          : gba_save.c:363-365
 *                      n = gamepak_size;
 *                      if (n > gamepak_buffer_blocksize) n = gamepak_buffer_blocksize;
 *   gamepak_size   : gba_memory.c:2701   raw_size = (raw_size + 0x7FFF) & ~0x7FFF
 *                    gba_memory.c:2704   gamepak_size = mirror_1m ? 0x00400000 : raw_size
 *                                        (BUT the hash cap min(_, 1 MiB) makes the
 *                                        mirror_1m lie invisible to this fingerprint)
 *   gamepak_buffer_blocksize : gba_memory.c:378   const unsigned = 1024*1024 (1 MiB)
 *   FNV-1a 32      : gba_save.c:103-118
 *                      GS_FNV_OFFSET = 2166136261u
 *                      GS_FNV_PRIME  = 16777619u
 *                      h = GS_FNV_OFFSET
 *                      h ^= p[i]; h *= GS_FNV_PRIME
 *
 * ***** ROM-SIZE BEHAVIOUR (reproducible by a frontend that owns the ROM file):
 *   file_size < 32 KiB   -> rounded up to 32 KiB; hash = file bytes + 0xFF padding
 *   file_size <= 1 MiB   -> rounded up to the next 32 KiB; hash all
 *   file_size == 1 MiB   -> hash first 1 MiB (= whole file)
 *   file_size >  1 MiB   -> hash first 1 MiB (TRUNCATED; the bytes above
 *                          1 MiB never enter the fingerprint)
 *   file_size > 512 MiB  -> REFUSED (matches gba_memory.c:2692 reject)
 *
 * ***** SAFETY CONTRACT (inherited from the universal service):
 *   - READ-ONLY. Every open is O_RDONLY. Never writes, renames, unlinks.
 *   - NO MOUNTS. Operates on whatever path the caller supplies.
 *   - BOUNDED. Caller-supplied scratch buffer, no allocation.
 *   - FAIL-CLOSED. Every refusal is a specific LPROM_FNV_* status; on any
 *     non-OK outcome fnv32 == 0 and bytes_hashed == 0.
 *
 * This translation unit is SYSTEM-SPECIFIC. Adapters for SNES, GameCube
 * etc. will each fill their own contract; the universal service never
 * changes.
 */

#include "rom_fnv_probe.h"

/* GBA hashing-contract constants. Exported for regression tests. */
#define LPGBA_ROM_FNV_ROUND_BOUNDARY      0x00008000u   /* 32 KiB */
#define LPGBA_ROM_FNV_PAD_BYTE            0xFFu
#define LPGBA_ROM_FNV_CAP_BYTES           0x00100000u   /* 1 MiB */
#define LPGBA_ROM_FNV_MAX_FILE_BYTES      0x20000000u   /* 512 MiB; matches gba_memory.c:2692 */
#define LPGBA_ROM_FNV_SEED                2166136261u
#define LPGBA_ROM_FNV_PRIME               16777619u
#define LPGBA_ROM_FNV_READ_CHUNK          65536u        /* 64 KiB per sceKernelRead */

/* Fill a contract struct with the GBA constants. Pure, no side-effects.
 * Exported so hosted tests can audit the exact values the probe uses. */
void luaport_gba_rom_fnv_contract(luaport_rom_fnv_probe_contract_t *out);

/* READ-ONLY probe of a GBA ROM at `path`. Computes the independent
 * frontend-side fingerprint under the pinned consumer's contract and
 * writes `out`. Returns status (also mirrored in out->status).
 *
 * G / D : runtime handles.
 * path  : NUL-terminated absolute path; the caller is responsible for
 *         restricting it to a trusted ROM root. This function will not
 *         itself open a file outside the ROM allow-list when
 *         `enforce_rom_path_allow == 1`.
 * scratch[scratch_bytes] : chunked-read buffer; >= LUAPORT_ROM_FNV_PROBE_SCRATCH_MIN.
 */
int luaport_gba_rom_fnv_probe(void *G, void *D,
                              const char *path,
                              int enforce_rom_path_allow,
                              unsigned char *scratch, u32 scratch_bytes,
                              luaport_rom_fnv_probe_result_t *out);

#endif
