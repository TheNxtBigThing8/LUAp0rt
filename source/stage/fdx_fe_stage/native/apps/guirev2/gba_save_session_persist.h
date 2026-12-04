#ifndef LUAPORT_GBA_SAVE_SESSION_PERSIST_H
#define LUAPORT_GBA_SAVE_SESSION_PERSIST_H

/* LUAp0rt universal save integration PHASE 3B1 -- GBA adapter.
 *
 * This translation unit is the THIN GBA ADAPTER for the universal
 * save_session_persist service. It converts the Phase-1
 * luaport_gba_save_inventory_t into the system-neutral
 * luaport_save_fingerprint_t[] expected by the service, exposes an
 * identity-banner helper for main.c, and (indirectly) proves the
 * service is reusable: the shared code in save_session_persist.c
 * contains zero GBA/SNES/system literals.
 *
 * NO modification to the pinned GBA save stack. NO change to the
 * consumer. NO /savedata0 writes. NO /luaport_usb/saves/gba/* writes.
 * The adapter only READS the Phase-1 inventory the frontend already
 * builds; it only WRITES to the universal persist service's reserved
 * `_sessobs` subtree. */

#include "gba_save_inventory.h"
#include "save_session_persist.h"

/* GBA = system_id 0 in the Phase 3B1 side-file namespace. Future
 * adapters pick the next free u32. */
#define LPGSSP_SYSTEM_ID_GBA 0u

/* Build a system-neutral fingerprint array from the GBA inventory.
 * `dst[cap]` receives up to min(cap, inv->entry_count, LPSSP_MAX_ENTRIES)
 * rows. Returns the number of rows written; never exceeds cap. The
 * input inventory is NOT modified. */
unsigned int luaport_gba_save_session_persist_build_fingerprints(
    const luaport_gba_save_inventory_t *inv,
    luaport_save_fingerprint_t *dst, unsigned int cap);

/* Thin wrapper around the universal arm, binding system_id = GBA. */
int luaport_gba_save_session_persist_arm(
    void *G, void *D,
    unsigned int before_digest31,
    unsigned long long armed_nonce,
    const luaport_gba_save_inventory_t *before,
    unsigned char *scratch, unsigned int scratch_bytes,
    luaport_save_session_persist_arm_t *out);

/* Thin wrapper around the universal observe, binding system_id = GBA. */
int luaport_gba_save_session_persist_observe(
    void *G, void *D,
    unsigned int before_digest31,
    const luaport_gba_save_inventory_t *after,
    unsigned char *scratch, unsigned int scratch_bytes,
    luaport_save_session_persist_observe_t *out);

#endif /* LUAPORT_GBA_SAVE_SESSION_PERSIST_H */
