#ifndef LUAPORT_GBA_SAVE_MIRROR_ADAPTER_H
#define LUAPORT_GBA_SAVE_MIRROR_ADAPTER_H

/* LUAp0rt U1 (2026-11-23) -- the GBA adapter of the universal save-mirror core (save_mirror_core.h).
 * Everything GBA-specific lives here: the two members battery.sav + battery.hdr, the LGS1 header checks (parsed and
 * cross-checked by the eligibility adapter), the ROM-identity three-way result, the observer-vs-eligibility identity
 * match, and a final revalidation that the header's embedded payload FNV equals the FNV of the exact .sav bytes about
 * to be copied (the R3 writer's steps 4-6). It turns an ELIGIBLE GBA return into an lpmc_request_t; it performs no I/O. */

#include "save_mirror_core.h"
#include "save_mirror_eligibility.h"

#define LPGMA_SYSTEM          "gba"
#define LPGMA_SYSTEM_ID        0u
#define LPGMA_SAV_NAME        "battery.sav"
#define LPGMA_HDR_NAME        "battery.hdr"
#define LPGMA_SAV_MAX          131072u   /* GBA cartridge save maximum (128 KiB) */
#define LPGMA_HDR_MAX          64u

#define LPGMA_OK               0
#define LPGMA_NOT_ELIGIBLE     1   /* eligibility verdict is not ELIGIBLE */
#define LPGMA_IDENTITY         2   /* observer ids differ from the eligibility selection, or are malformed */
#define LPGMA_ROM_IDENTITY     3   /* ROM FNV expected/observed missing or different */
#define LPGMA_LGS1             4   /* header parse / length / checksum / source pair not confirmed */
#define LPGMA_SOURCE           5   /* source sizes out of range, or the embedded payload FNV != FNV(.sav bytes) */

typedef struct {
    char universal_id[17];
    char native_id[17];
} lpgma_ids_t;

int luaport_gba_mirror_request(const luaport_save_mirror_eligibility_t *er,
                               const char *observed_universal_id16, const char *observed_native_id16,
                               const unsigned char *sav, u32 sav_bytes,
                               const unsigned char *hdr, u32 hdr_bytes,
                               lpgma_ids_t *ids, lpmc_request_t *req);
const char *luaport_gba_mirror_status_name(int s);

#endif
