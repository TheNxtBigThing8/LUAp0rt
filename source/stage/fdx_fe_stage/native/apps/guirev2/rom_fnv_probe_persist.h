#ifndef LUAPORT_ROM_FNV_PROBE_PERSIST_H
#define LUAPORT_ROM_FNV_PROBE_PERSIST_H

/* LUAp0rt ROM-FNV PROBE PERSISTENCE — Phase 3D0.5 FIX1.
 *
 * ***** WHY THIS EXISTS:
 *
 * Phase 3D0.5 Check A proved the LAUNCH-TIME probe runs correctly on real
 * hardware (status=OK, frontend_rom_fnv=0x836eb898 for Aggressive Inline)
 * but the RETURN-TIME three-way comparator reported
 * `status=UNAVAILABLE_PROBE bound=0 arm_nonce_lo=0x00000000 path=''`.
 *
 * Root cause: the frontend image is RELOADED from the bundle at every
 * consumer return. All .bss is zeroed. The Phase 3D0.5 initial
 * implementation stored its probe result in frontend-local .bss
 * (`g_rom_fnv_probe_bound` et al.) — exactly the pattern that
 * Phase 3B0 solved with `ctx[3]` and that Phase 3B1 solved with a
 * reserved-label side-file. The in-memory latch CANNOT survive.
 *
 * FIX1 adds a BOUNDED, FIXED-SIZE, FIXED-PATH side-file written through
 * the universal save_storage reserved-label pipeline (identical to
 * Phase 3B1's `_sessobs` mechanism) so the launch-time measurement
 * survives the frontend reload.
 *
 * ***** PATH (reserved namespace):
 *   /luaport_usb/saves/_romfnv/0000000000000000/current.bin
 *
 * ***** FAIL-CLOSED CONTRACT:
 *   1. The side-file is ONE 320-byte fixed-layout record. No growth,
 *      no versioning drift: a format bump is explicit + regression-
 *      asserted.
 *   2. Every decision is binary. Either (magic OK + version==1 +
 *      body_fnv32 OK + bind_digest31 matches ctx[3]'s payload at
 *      return time) OR the observer reports a specific REFUSAL and
 *      the caller's three-way comparator reports the exact reason.
 *   3. The writer uses `luaport_save_write_reserved` under label
 *      `_romfnv` -- same staging + fsync + readback + .ok commit +
 *      backup rotation pipeline Phase 3B1 uses today. NO new writer.
 *   4. The reader uses `luaport_save_read_reserved`. Never trusts
 *      an on-disk field until the FNV self-checksum validates.
 *   5. The side-file embeds `bind_digest31 = ctx[3] & 0x7FFFFFFF`
 *      at arm time. The return reader reads ctx[3] FROM THE LAUNCH
 *      BLOCK (frontend-owned, survives the reload) and refuses the
 *      side-file if the two digests disagree. A session from a
 *      previous arm, or a side-file left over from a crashed boot,
 *      is identified AS STALE and treated as if no probe ran.
 *   6. Bounded. The record is EXACTLY 320 bytes. No allocation; the
 *      caller supplies a scratch buffer of at least
 *      LPROM_FNV_PERSIST_SCRATCH_MIN bytes used both for serialization
 *      and for the save_storage readback.
 *   7. NEVER writes outside /luaport_usb/saves/_romfnv/. NEVER touches
 *      /savedata0/gba/*, /luaport_usb/saves/gba/*, /luaport_usb/saves/
 *      _sessobs/, or any pinned-consumer save file.
 *   8. If USB mount is down, arm returns UNAVAILABLE and observe
 *      returns UNAVAILABLE. The three-way comparator falls through
 *      to a specific `UNAVAILABLE_PROBE_SIDEFILE_*` status.
 */

#include "save_storage.h"
#include "rom_fnv_probe.h"

/* Record layout (fixed, 320 bytes). All u32 fields little-endian.
 *
 *   0x00  magic              u32  LPROM_FNV_PERSIST_MAGIC
 *   0x04  format_version     u32  1
 *   0x08  bind_digest31      u32  ctx[3] & 0x7FFFFFFF at arm
 *   0x0C  bind_nonce_lo      u32  low 32 bits of plat_time_us() at arm
 *   0x10  probe_status       s32  mirror of luaport_rom_fnv_probe_result_t.status
 *   0x14  file_size          u32
 *   0x18  bytes_hashed       u32
 *   0x1C  bytes_from_file    u32
 *   0x20  bytes_from_padding u32
 *   0x24  fnv32              u32  the independent frontend ROM FNV32
 *   0x28  elapsed_us         u32
 *   0x2C  read_cycles        u32
 *   0x30..0x12F  path[256]        NUL-terminated ROM path
 *   0x130..0x13B reserved[12]     zeroed
 *   0x13C body_fnv32         u32  FNV-1a 32 over bytes 0x00..0x13B
 *
 * Total = 0x140 = 320 bytes.
 */
#define LPROM_FNV_PERSIST_MAGIC         0x4652504Cu   /* "LPRF" little-endian */
#define LPROM_FNV_PERSIST_VERSION       1u
#define LPROM_FNV_PERSIST_PATH_MAX      256u          /* room for /luaport_usb/roms/<sys>/<name> */
#define LPROM_FNV_PERSIST_BYTES         320u

/* Scratch requirement = record size + save_storage's own chunked-IO min. */
#define LPROM_FNV_PERSIST_SCRATCH_MIN  (LPROM_FNV_PERSIST_BYTES + LUAPORT_SAVE_SCRATCH_MIN)

/* Reserved namespace. game_id follows the Phase 3B1 convention
 * (`0000000000000000`): a 16-hex sentinel the public FNV-1a 64
 * builder cannot emit from a non-trivial seed. */
#define LPROM_FNV_PERSIST_SYSTEM_LABEL  "_romfnv"
#define LPROM_FNV_PERSIST_GAME_ID       "0000000000000000"
#define LPROM_FNV_PERSIST_FILE_NAME     "current.bin"
/* PHASE 3D0.5 FIX2: a separate 32-byte freshness-lock file written
 * AFTER the main record with the SAME fresh_nonce. The observer reads
 * both and refuses any state where the main record exists without a
 * matching lock. This closes the Phase 3D1 audit's finding: a stale
 * main record whose bind_digest31 matches the current session (same
 * game relaunched with unchanged inventory) would otherwise pass. */
#define LPROM_FNV_PERSIST_GUARD_FILE_NAME  "guard.bin"
#define LPROM_FNV_PERSIST_GUARD_BYTES      32u
#define LPROM_FNV_PERSIST_GUARD_MAGIC      0x4C46504Cu   /* "LPFL" (LUAport Fresh Lock) */
#define LPROM_FNV_PERSIST_GUARD_VERSION    1u

/* Arm outcome. */
#define LPROM_FNV_PERSIST_ARM_OK              0
#define LPROM_FNV_PERSIST_ARM_INPUT          -1
#define LPROM_FNV_PERSIST_ARM_UNAVAILABLE    -2   /* USB mount not up / resolve failed */
#define LPROM_FNV_PERSIST_ARM_WRITE_FAILED   -3   /* save_write_reserved refused the main record */
/* PHASE 3D0.5 FIX2: pre-arm invalidation failed. The previous session's
 * current.bin / .ok / .bak could not be fully unlinked. ARM refuses
 * rather than write on top of potentially-recoverable stale data. */
#define LPROM_FNV_PERSIST_ARM_UNLINK_FAILED  -4
/* PHASE 3D0.5 FIX2: the main record was written but the fresh-lock
 * guard write refused. The observer will see the main record with no
 * matching lock and report GUARD_MISSING -> STALE. */
#define LPROM_FNV_PERSIST_ARM_GUARD_FAILED   -5

typedef struct {
    int           status;                /* LPROM_FNV_PERSIST_ARM_* */
    int           save_status;           /* LPS_* from save_storage main-record write */
    int           guard_save_status;     /* LPS_* from save_storage guard write (FIX2) */
    int           unlink_main_status;    /* LPS_* from unlink of main record generations (FIX2) */
    int           unlink_guard_status;   /* LPS_* from unlink of guard generations (FIX2) */
    unsigned int  serialized_bytes;      /* LPROM_FNV_PERSIST_BYTES on OK */
    unsigned int  body_fnv32;            /* FNV over bytes 0..0x13B */
    unsigned int  guard_fnv32;           /* FNV over the 28-byte guard body (FIX2) */
    unsigned int  bind_digest31;         /* stamped into the record */
    unsigned int  fresh_nonce_lo;        /* low 32 bits of plat_time_us() at arm (FIX2) */
    unsigned int  fresh_nonce_hi;        /* high 32 bits (FIX2) */
    char          path[LUAPORT_SAVE_PATH_MAX];  /* /luaport_usb/saves/_romfnv/.../current.bin */
    char          guard_path[LUAPORT_SAVE_PATH_MAX];
} luaport_rom_fnv_probe_persist_arm_t;

/* Observe (read + validate + restore). */
#define LPROM_FNV_PERSIST_OBS_OK              0
#define LPROM_FNV_PERSIST_OBS_INPUT          -1
#define LPROM_FNV_PERSIST_OBS_UNAVAILABLE    -2   /* USB mount not up */
#define LPROM_FNV_PERSIST_OBS_NOT_FOUND      -3   /* main record absent (never armed) */
#define LPROM_FNV_PERSIST_OBS_FORMAT_INVALID -4   /* magic / version / size wrong */
#define LPROM_FNV_PERSIST_OBS_BODY_CORRUPT   -5   /* body_fnv32 mismatch */
#define LPROM_FNV_PERSIST_OBS_STALE          -6   /* bind_digest31 mismatch */
/* PHASE 3D0.5 FIX2 observe statuses: */
#define LPROM_FNV_PERSIST_OBS_GUARD_MISSING  -7   /* main record present, guard file absent */
#define LPROM_FNV_PERSIST_OBS_GUARD_CORRUPT  -8   /* guard file present, magic/FNV mismatch */
#define LPROM_FNV_PERSIST_OBS_GUARD_MISMATCH -9   /* guard fresh_nonce != main record fresh_nonce */
/* PHASE 3D0.5 FIX2B: session-anchor cross-check against g_lpl->launches. The
 * ARM stamps `expected_launches = g_lpl->launches + 1` into the main record at
 * offset O_LAUNCHES (0x138). The shell increments `launches` AFTER the consumer
 * runs and BEFORE the next frontend entry; the observer reads the current
 * g_lpl->launches at return time and compares. Mismatch -> the side-file was
 * written by an earlier ARM (previous launch, or a crashed/resurrected
 * prior-session file) and MUST NOT be applied. This closes the dual pre-arm
 * invalidation failure residual where bind_digest31 + fresh_nonce would
 * otherwise match on a same-game-same-inventory relaunch. */
#define LPROM_FNV_PERSIST_OBS_LAUNCH_MISMATCH -10  /* stored expected_launches != caller's current launches */

typedef struct {
    int           status;                       /* LPROM_FNV_PERSIST_OBS_* */
    int           read_status;                  /* LPS_* from save_storage main-record read */
    int           guard_read_status;            /* LPS_* from save_storage guard read (FIX2) */
    unsigned int  serialized_bytes;             /* bytes read; LPROM_FNV_PERSIST_BYTES on OK */
    unsigned int  guard_bytes;                  /* bytes read; LPROM_FNV_PERSIST_GUARD_BYTES on OK */
    unsigned int  observed_bind_digest31;       /* field from the main record */
    unsigned int  caller_bind_digest31;         /* field passed in by the caller */
    unsigned int  computed_body_fnv32;          /* fresh FNV over the main record */
    unsigned int  recorded_body_fnv32;          /* value stored in the main record */
    unsigned int  computed_guard_fnv32;         /* fresh FNV over the guard body (FIX2) */
    unsigned int  recorded_guard_fnv32;         /* value stored in the guard (FIX2) */
    unsigned int  record_fresh_nonce_lo;        /* FIX2: main record's fresh_nonce_lo */
    unsigned int  record_fresh_nonce_hi;        /* FIX2 */
    unsigned int  guard_fresh_nonce_lo;         /* FIX2: guard's fresh_nonce_lo */
    unsigned int  guard_fresh_nonce_hi;         /* FIX2 */
    unsigned int  guard_bind_digest31;          /* FIX2: guard's redundant bind_digest31 */
    /* FIX2B: launch-anchor cross-check fields. */
    unsigned int  record_expected_launches;     /* field stored by the ARM */
    unsigned int  caller_current_launches;      /* g_lpl->launches passed in by caller */
    luaport_rom_fnv_probe_result_t restored;    /* only populated on OK */
    char          restored_path[LPROM_FNV_PERSIST_PATH_MAX];
} luaport_rom_fnv_probe_persist_observe_t;

/* ---- entry points ---- */

/* Arm: serialize `probe` + `path` + `bind_digest31` + `bind_nonce_lo`
 * into a 320-byte record and commit it via `luaport_save_write_reserved`
 * under /luaport_usb/saves/_romfnv/0000000000000000/current.bin.
 *
 * G / D : runtime handles.
 * probe : the successful (status == LPROM_FNV_OK) probe result. The
 *         caller MAY pass a non-OK result; the record then contains
 *         the refusal code and no future observe returns OK.
 * path  : the ROM path the probe was armed against; truncated to
 *         LPROM_FNV_PERSIST_PATH_MAX-1 bytes + NUL.
 * bind_digest31 : ctx[3] & 0x7FFFFFFFu at arm time.
 * bind_nonce_lo : low 32 bits of plat_time_us() (used for cross-check
 *                 with the operator-visible banner nonce).
 * scratch[scratch_bytes] : >= LPROM_FNV_PERSIST_SCRATCH_MIN.
 * save_nonce : nonce for the save_storage staging file. Separate from
 *              bind_nonce; the caller typically passes plat_time_us().
 */
int luaport_rom_fnv_probe_persist_arm(void *G, void *D,
    const luaport_rom_fnv_probe_result_t *probe,
    const char *path,
    unsigned int bind_digest31,
    unsigned int bind_nonce_lo,
    /* PHASE 3D0.5 FIX2: a per-arm freshness nonce the ARM stamps into
     * BOTH the main record and the separate guard file. The observer
     * refuses any state where the two nonces disagree, which closes
     * the Phase 3D1 audit's finding on same-game-same-inventory
     * stale-side-file reads. The caller typically passes
     * `plat_time_us()` directly; two bind_digest31 arms in the same
     * session MUST pass different fresh_nonce values. */
    unsigned long long fresh_nonce,
    /* PHASE 3D0.5 FIX2B: session-anchor. The caller passes the VALUE
     * `g_lpl->launches` will have at RETURN time (i.e. the current
     * `g_lpl->launches + 1`, because the Lua shell increments `launches`
     * AFTER the consumer runs and BEFORE the next frontend entry). The
     * observer reads the current `g_lpl->launches` and refuses the
     * side-file if the two do not match. This closes the dual pre-arm
     * invalidation failure residual by introducing a session-anchor the
     * ARM cannot forge from .bss alone: the Lua shell's monotonic
     * counter survives the frontend reload. */
    unsigned int expected_launches,
    unsigned char *scratch, unsigned int scratch_bytes,
    unsigned long long save_nonce,
    luaport_rom_fnv_probe_persist_arm_t *out);

/* Observe: read + validate + restore. On OK, out->restored / out->
 * restored_path hold the launch-time measurement reconstructed from
 * the side-file; the caller MAY apply it to its three-way comparator.
 *
 * caller_bind_digest31 : the FRONTEND's current reading of
 *   ctx[3] & 0x7FFFFFFFu at return time. A mismatch returns STALE and
 *   out->restored is cleared. */
int luaport_rom_fnv_probe_persist_observe(void *G, void *D,
    unsigned int caller_bind_digest31,
    /* PHASE 3D0.5 FIX2B: the caller passes the current `g_lpl->launches`
     * so the observer can cross-check against the stored expected value. */
    unsigned int caller_current_launches,
    unsigned char *scratch, unsigned int scratch_bytes,
    luaport_rom_fnv_probe_persist_observe_t *out);

/* Pure helpers (hosted-testable) ----------------------------------- */

/* Serialize a probe result + path into `out[LPROM_FNV_PERSIST_BYTES]`.
 * Returns 1 on success + writes LPROM_FNV_PERSIST_BYTES; 0 on refusal
 * (NULL inputs / scratch too small). */
int luaport_rom_fnv_probe_persist_serialize(
    const luaport_rom_fnv_probe_result_t *probe,
    const char *path,
    unsigned int bind_digest31,
    unsigned int bind_nonce_lo,
    unsigned int fresh_nonce_lo,
    unsigned int fresh_nonce_hi,
    /* FIX2B: session-anchor stamped into the formerly-reserved u32 at
     * record offset 0x138. */
    unsigned int expected_launches,
    unsigned char *out, unsigned int out_cap);

/* FIX2: serialize the 32-byte guard record:
 *   0x00 magic = LPROM_FNV_PERSIST_GUARD_MAGIC
 *   0x04 version = LPROM_FNV_PERSIST_GUARD_VERSION
 *   0x08 fresh_nonce_lo
 *   0x0C fresh_nonce_hi
 *   0x10 bind_digest31
 *   0x14..0x1B reserved zeros
 *   0x1C body_fnv32  (FNV over bytes 0..0x1B)
 */
int luaport_rom_fnv_probe_persist_serialize_guard(
    unsigned int bind_digest31,
    unsigned int fresh_nonce_lo,
    unsigned int fresh_nonce_hi,
    unsigned char *out, unsigned int out_cap);

/* FIX2: deserialize + validate the guard. Returns an OBS status. On OK,
 * fresh_nonce_lo/hi + bind_digest31 are populated. */
int luaport_rom_fnv_probe_persist_deserialize_guard(
    const unsigned char *in, unsigned int in_bytes,
    unsigned int *out_fresh_nonce_lo,
    unsigned int *out_fresh_nonce_hi,
    unsigned int *out_bind_digest31,
    unsigned int *out_computed_fnv32,
    unsigned int *out_recorded_fnv32);

/* Deserialize + validate. Returns LPROM_FNV_PERSIST_OBS_* code. On OK,
 * `restored_probe` + `restored_path` + `observed_bind_digest31` + the
 * FNV fields are populated in `out`. caller_bind_digest31 is used for
 * the stale check. */
int luaport_rom_fnv_probe_persist_deserialize(
    const unsigned char *in, unsigned int in_bytes,
    unsigned int caller_bind_digest31,
    luaport_rom_fnv_probe_persist_observe_t *out);

/* FNV-1a 32 over `n` bytes. Exposed for hosted tests. Seed 2166136261,
 * prime 16777619 (same project-wide constants as the ROM probe + save
 * storage). */
unsigned int luaport_rom_fnv_probe_persist_body_fnv(
    const unsigned char *p, unsigned int n);

#endif
