#ifndef LUAPORT_GBA_SAVE_INVENTORY_H
#define LUAPORT_GBA_SAVE_INVENTORY_H

/* LUAp0rt Phase 1 of universal save integration -- READ-ONLY GBA save
 * inventory + compatibility diagnostic.
 *
 * SCOPE:
 *   Enumerate the existing /savedata0/gba/*.sav (and *.hdr) files, fold
 *   FNV-1a 32 across each, then cross-check each ID against the universal
 *   USB save namespace (/luaport_usb/saves/gba/<frontend-id>/battery.sav
 *   + battery.hdr) via the public read-only save_storage.h API. Emit a
 *   single UDP banner naming counts, aggregate size, and per-row source-
 *   selection state (match / diff / sv0only / usbonly).
 *
 * SAFETY CONTRACT (mapped per directive):
 *   1. No write syscalls. Every file operation is O_RDONLY. Directory
 *      traversal is O_RDONLY|O_DIRECTORY + getdents.
 *   2. No plat_savedata_begin_write(). /savedata0 is already RO-mounted
 *      by the ps2emu sandbox at boot (runtime/savedata.h:14-16); we
 *      never initiate a RW mount and never call plat_savedata_init().
 *   3. No writes to /luaport_usb -- the USB mirror is probed via
 *      luaport_save_exists() + a RO reopen through the inventory module's
 *      own resolved sceKernelOpen primitive.
 *   4. Missing /savedata0/gba (ENOENT), unresolved getdents, or an
 *      unmounted container all surface as LPGI_UNAVAILABLE on the sv0
 *      side -- NEVER as corruption. The probe exits cleanly and the
 *      banner reports UNAVAILABLE with the specific syscall rc that
 *      refused.
 *   5. Missing USB mirrors (/luaport_usb/saves/gba/<id>/battery.sav
 *      absent) are the EXPECTED state in Phase 1 and are reported as
 *      LPGI_STATE_SV0_ONLY. NOT a failure.
 *   6. Bounded by LPGI_MAX_ENTRIES. Overflow sets `truncated=1` so the
 *      banner can distinguish "N entries, full scan" from "N entries,
 *      scan was cut off".
 *   7. Preserves the existing consumer save lifecycle: the inventory
 *      never calls plat_savedata_* nor the consumer-side gba_savefile_*
 *      API. The pinned adapter + save stack are untouched.
 */

#include "save_storage.h"

#ifndef LPGI_MAX_ENTRIES
/* Bounded capacity. Each entry is ~64 bytes of BSS: enough slack for the
 * operator's working directory, cheap enough to store on-stack per probe. */
#  define LPGI_MAX_ENTRIES 64u
#endif

/* --- outcome codes for the probe ------------------------------------- */
#define LPGI_OK                 0
#define LPGI_UNAVAILABLE       -1   /* /savedata0/gba not reachable (expected on fresh boots) */
#define LPGI_ENOSYSCALL        -2   /* core RO syscalls could not be resolved */
#define LPGI_ENOMOUNT          -3   /* USB mount not up (shouldn't happen under the MOUNT_FIX #error guard) */
#define LPGI_ESCRATCH          -4   /* caller-supplied scratch buffer too small */

/* --- per-entry state -------------------------------------------------- */
#define LPGI_STATE_UNKNOWN      0
#define LPGI_STATE_MATCH        1   /* sv0 + usb present AND same FNV + same size */
#define LPGI_STATE_DIFF         2   /* sv0 + usb present AND FNV OR size disagree */
#define LPGI_STATE_SV0_ONLY     3   /* sv0 present, no USB mirror (Phase 1 default state) */
#define LPGI_STATE_USB_ONLY     4   /* USB mirror present, sv0 absent (user hand-staged) */
#define LPGI_STATE_SV0_HDR_ONLY 5   /* .hdr present but .sav absent on sv0 (incomplete) */

/* --- a single row of the inventory ----------------------------------- */
typedef struct {
    char gba_id[16];           /* GBA-ID, NUL-padded; 13 chars max per gba_save.h */
    char universal_id[17];     /* 16-hex FRONTEND-ID derived from GBA-ID; NUL-term */
    u32  sv0_bytes;            /* size of /savedata0/gba/<gba_id>.sav; 0 if absent */
    u32  sv0_fnv32;            /* FNV-1a 32 across sv0 .sav bytes; 0 if absent */
    u32  usb_bytes;            /* size of /luaport_usb/saves/gba/<universal_id>/battery.sav; 0 if absent */
    u32  usb_fnv32;            /* FNV-1a 32 across USB .sav bytes; 0 if absent */
    int  sv0_hdr_present;      /* 1 if /savedata0/gba/<gba_id>.hdr exists */
    u32  sv0_hdr_fnv32;        /* FNV-1a 32 across sv0 .hdr bytes; 0 if absent */
    int  state;                /* LPGI_STATE_* */
    /* FIX1 diagnostic fields: discovery vs read success per side. */
    int  sv0_sav_discovered;   /* 1 if dirent walk saw the .sav entry (independent of read success) */
    int  sv0_hdr_discovered;   /* 1 if dirent walk saw the .hdr entry */
    int  sv0_sav_read_ok;      /* 1 if the .sav opened RO and FNV-ed OK */
    int  sv0_hdr_read_ok;      /* 1 if the .hdr opened RO and FNV-ed OK */
} luaport_gba_save_entry_t;

/* --- the whole probe result ------------------------------------------ */
typedef struct {
    int  status;               /* LPGI_* */
    int  sv0_available;        /* 1 if /savedata0/gba was openable */
    s32  sv0_open_rc;          /* raw rc from sceKernelOpen on /savedata0/gba */
    int  getdents_available;   /* 1 if a getdents entry resolved */
    u32  entry_count;          /* valid entries in entries[] */
    int  truncated;            /* 1 if entries beyond LPGI_MAX_ENTRIES were skipped */
    /* per-column counts */
    u32  sv0_sav_count;        /* .sav dirent entries observed in Pass 1 */
    u32  sv0_hdr_count;        /* .hdr dirent entries observed in Pass 1 */
    u32  usb_sav_count;        /* total USB-mirror .sav files cross-checked */
    u32  match_count;          /* LPGI_STATE_MATCH */
    u32  diff_count;           /* LPGI_STATE_DIFF */
    u32  sv0only_count;        /* LPGI_STATE_SV0_ONLY */
    u32  usbonly_count;        /* LPGI_STATE_USB_ONLY */
    u32  sv0_bytes_total;      /* summed sv0 .sav sizes (successful FNV reads) */
    u32  usb_bytes_total;      /* summed USB .sav sizes */
    /* FIX1 diagnostic telemetry -- helps distinguish discovery failure
     * from read failure, and getdents-chunk behaviour from walk defects.
     * Any discrepancy between sv0_sav_count (Pass 1 discovery) and
     * sv0_sav_read_ok (Pass 2 read success) names the exact seam that
     * refused. */
    u32  getdents_calls;       /* number of sceKernelGetdents invocations */
    u32  getdents_bytes_total; /* total bytes returned across all getdents calls */
    u32  sv0_sav_read_ok;      /* .sav entries that opened + FNV-ed cleanly */
    u32  sv0_sav_read_fail;    /* .sav entries that refused to open or read */
    u32  sv0_hdr_read_ok;      /* .hdr entries that opened + FNV-ed cleanly */
    u32  sv0_hdr_read_fail;    /* .hdr entries that refused to open or read */
    luaport_gba_save_entry_t entries[LPGI_MAX_ENTRIES];
} luaport_gba_save_inventory_t;

/* Run the probe. `scratch[scratch_bytes]` is used for chunked RO reads
 * and dirent parsing; at least LUAPORT_SAVE_SCRATCH_MIN bytes required.
 * Returns the status code (0 on success; <0 on refusal) AND populates
 * *out. `out` is zero-initialised by the function before any work; the
 * caller need not pre-zero it. */
int luaport_gba_save_inventory(void *G, void *D,
                               unsigned char *scratch, u32 scratch_bytes,
                               luaport_gba_save_inventory_t *out);

/* FIX1 (Phase 3C0 FIX1): bounded RO slurp of a single /savedata0/gba
 * companion file for deep verification by the GBA save-mirror
 * eligibility adapter. Opens /savedata0/gba/<native_id>.hdr with
 * O_RDONLY, reads up to `cap` bytes into `out`, closes, and sets
 * `*out_bytes` to the actual byte count. Returns 0 on success, a
 * negative error code on refusal (-2 = syscalls unresolvable,
 * -3 = open refused, -4 = read refused). No side effects beyond the
 * open/read/close triple; strictly RO.
 *
 * `native_id` is the 13-char GBA-ID the Phase-1 inventory records
 * (NUL-terminated or NUL-padded, up to 16 bytes). `cap` should be
 * exactly 32 for an LGS1 header; the caller rejects anything that is
 * not read-fully.
 *
 * Does NOT depend on USB mounting. Does NOT touch /luaport_usb. Does
 * NOT write. */
int luaport_gba_savedata_hdr_slurp(void *G, void *D,
                                   const char *native_id,
                                   unsigned char *out, u32 cap,
                                   u32 *out_bytes);

#endif /* LUAPORT_GBA_SAVE_INVENTORY_H */
