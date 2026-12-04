#ifndef LUAPORT_SNES_SAVE_MIRROR_ADAPTER_H
#define LUAPORT_SNES_SAVE_MIRROR_ADAPTER_H

/* LUAp0rt S1 (2026-11-25) -- SNES adapter of the universal save service. NOT a separate SNES mirroring system: it only
 * translates the existing SNES battery save into the universal interfaces that GBA already uses.
 *
 *   save on the console  /savedata0/snes/<8hex>.srm, written by the pinned SNES consumer (snes_save.c); <8hex> = FNV-1a 32
 *                        of the cartridge file, lower-case (content-derived identity). This adapter never writes it.
 *   change tracking      the universal session observer (save_session_persist.c, system_id 1): rows built here at the
 *                        SNES launch (arm) and at the return (observe), one row per .srm (no companion file)
 *   identity             native id = the 8 hex digits; universal id = "00000000" + those digits (16 lower-case hex)
 *   mirror               the universal two-slot core (save_mirror_core.c): saves/snes/<uid>/ and saves/snes2/<uid>/,
 *                        ONE member "battery.srm", the same v2 manifest, .ok markers, policy (systems bit 1) and recovery
 *
 * Reads only: /savedata0 through luaport_source_savedata0_read and one RO directory walk. No I/O beyond that. */

#include "save_storage.h"
#include "save_session_persist.h"
#include "save_mirror_core.h"

#define LPSNA_SYSTEM          "snes"
#define LPSNA_SYSTEM_ID       1u                 /* == LPL_SYS_SNES; observer namespace, core system_id, policy bit */
#define LPSNA_MEMBER          "battery.srm"
#define LPSNA_SRM_MAX         0x20000u           /* SNES_BATTERY_MAX of the pinned consumer (snes_core.h) */
#define LPSNA_DIRENT_MIN      512u

/* inventory status */
#define LPSNA_INV_OK           0
#define LPSNA_INV_INPUT       -1
#define LPSNA_INV_SYSCALL     -2                 /* syscalls not resolvable */
#define LPSNA_INV_NODIR       -3                 /* /savedata0/snes absent or not listable */
#define LPSNA_INV_READ_FAIL   -4                 /* a listed .srm could not be read in full (size > LPSNA_SRM_MAX, short read) */
#define LPSNA_INV_TRUNCATED   -5                 /* more saves than rows */

typedef struct {
    int status;            /* LPSNA_INV_* */
    int dir_rc;            /* raw open rc of the directory */
    u32 count;             /* rows written */
    u32 ignored;           /* entries that are not <8 lower-case hex>.srm */
    u32 read_fail;         /* listed saves that could not be read in full */
} lpsna_inventory_t;

/* Fingerprint every /savedata0/snes/<8hex>.srm into rows[] (universal format). `buf` receives each file in turn
 * (>= LPSNA_SRM_MAX bytes); `dscratch` holds directory records (>= LPSNA_DIRENT_MIN). Rows are written only for files
 * read in full; any other failure is reported in `inv` (fail-closed: the caller does not mirror on a bad inventory). */
int luaport_snes_save_fingerprints(void *G, void *D, unsigned char *buf, u32 cap, unsigned char *dscratch, u32 dcap,
                                   luaport_save_fingerprint_t *rows, u32 max_rows, lpsna_inventory_t *inv);

/* S1T1 ARM TIMING BEGIN */
#if LPSNA_TIMING
/* S1T1 (2026-11-25), DIAGNOSTIC ONLY (build switch S1_ARM_TIMING=1): every luaport_snes_save_fingerprints call fills
 * lpsna_timing with per-phase wall times from lpsna_timing_now (the caller sets it to plat_time_us; NULL = all zero).
 * Nothing the function returns or writes changes. Not compiled at all when the switch is off. */
#define LPSNA_TM_FILES 8u
typedef struct {
    u32 resolve_us, dir_open_us, walk_us, getdents_calls, dir_close_us;   /* walk_us = every getdents call + record parsing */
    u32 reads_us, fnv_us, total_us, files, max_read_us;                     /* reads_us includes failed reads */
    char max_read_id[9];
    char id[LPSNA_TM_FILES][9];
    u32 bytes[LPSNA_TM_FILES], read_us[LPSNA_TM_FILES], fnv_file_us[LPSNA_TM_FILES];
} lpsna_timing_t;
extern lpsna_timing_t lpsna_timing;
extern u64 (*lpsna_timing_now)(void);
#endif
/* S1T1 ARM TIMING END */
/* adapter result */
#define LPSNA_OK              0
#define LPSNA_NOT_IDENTIFIED  1   /* the observer did not identify exactly one save */
#define LPSNA_CLASS           2   /* not changed / new (SNES rows have no companion, so only SAV_ONLY or NEW qualify) */
#define LPSNA_IDENTITY        3   /* malformed native id, or universal id != "00000000" + native id */
#define LPSNA_SOURCE          4   /* bytes read now differ from what the observer saw, or size out of range */

typedef struct { char universal_id[17]; char native_id[17]; } lpsna_ids_t;

/* Build the core request for the observer-identified SNES save from the bytes just read from /savedata0. */
int luaport_snes_mirror_request(const luaport_save_session_persist_observe_t *po,
                                const unsigned char *srm, u32 srm_bytes,
                                lpsna_ids_t *ids, lpmc_request_t *req);
const char *luaport_snes_mirror_status_name(int s);

#endif
