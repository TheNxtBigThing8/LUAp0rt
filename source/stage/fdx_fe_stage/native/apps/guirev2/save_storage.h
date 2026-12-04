#ifndef LUAPORT_SAVE_STORAGE_H
#define LUAPORT_SAVE_STORAGE_H

/* LUAp0rt universal USB save-storage API.
 *
 * SCOPE (USB_SAVES_STAGE1):
 *   One reusable, emulator-independent, source-of-truth API for writing
 *   and reading save-like files from /luaport_usb/saves/<system>/<game_id>/.
 *   Battery saves, EEPROM, SRAM, Dreamcast VMU blocks and future save
 *   states all use the same primitives. The shared runtime owns storage,
 *   path building, exclusive-create staging, readback verification, and
 *   backup/recovery; emulator adapters stay responsible for the save
 *   BLOB FORMAT (byte layout, headers, size, versioning).
 *
 * NON-GOALS at STAGE1:
 *   - No automatic redirect from the pinned save stack (the existing
 *     /savedata0/gba/ .sav writes and /savedata0/bios/ reads are
 *     unchanged; this API adds a parallel
 *     USB surface the adapters may opt into later).
 *   - No migration of existing /savedata0 saves.
 *   - No rename atomicity (sceKernelRename is deliberately NOT used because
 *     its atomicity vs. power loss on the operator's filesystem is not
 *     proven). Commit uses exclusive-create of the final file after the
 *     staging file is readback-verified and, when needed, after a backup
 *     has been created and verified.
 *   - No background compaction, no autosave timer, no crash recovery
 *     daemon. Each luaport_save_write() call is a single bounded commit.
 *
 * SAFETY CONTRACT (mapped per directive):
 *   1. Every file this API creates is opened with O_WRONLY | O_CREAT |
 *      O_EXCL. The API NEVER truncates or overwrites an existing file.
 *      If the staging / backup / final path already exists the call fails
 *      with the matching LPS_ERR_* code and leaves the drive untouched.
 *   2. Every write is followed by fsync, close, reopen-RO, chunked
 *      readback, byte-compare against the source, and an FNV-1a 32
 *      consistency hash.
 *   3. A save is not marked committed (LPS_OK) until the FINAL file has
 *      been readback-verified against the caller's data buffer.
 *   4. On any failure the API cleans up the files IT created in this
 *      call and reports the stage that refused. Files created by a
 *      previous call (including stray .staging. or .bak) are NEVER
 *      removed automatically -- the result struct names them so the
 *      caller or operator can recover.
 *   5. Bounded. Maximum data size is LUAPORT_SAVE_SIZE_MAX (1 MiB for
 *      STAGE1). The API never allocates; the caller passes a scratch
 *      buffer of at least LUAPORT_SAVE_SCRATCH_MIN bytes used for every
 *      readback and chunked copy.
 *   6. Path components are strictly validated: lower-case ASCII
 *      alphanumerics (plus `.`/`-`/`_` for file names); no `/`, no `..`,
 *      no leading `.`; strict hex-only for game_id.
 *   7. Emulator-independent. system is a 2-8 lowercase alnum label;
 *      game_id is a 16-char lowercase hex string the caller derives
 *      from a stable ROM identity (FNV-1a 64 over the ROM path+size, or
 *      over the ROM content, or any other deterministic function the
 *      adapter chooses). No system-specific code lives here.
 */

#ifdef LUAPORT_SAVE_HOSTED
/* Hosted harness: the harness .c file provides its own minimal core-shim
 * ahead of this include so the API is reachable without the PS5 runtime. */
#  include "tools/save_harness_shim.h"
#else
#  include "../../../../LUAp0rtRuntimePOC/LUAport_Reusable_Runtime_layer/runtime/core.h"
#endif

#ifndef LUAPORT_SAVE_MOUNT_POINT
#  define LUAPORT_SAVE_MOUNT_POINT    "/luaport_usb"
#endif
#ifndef LUAPORT_SAVE_ROOT_DIR
#  define LUAPORT_SAVE_ROOT_DIR       "/luaport_usb/saves"
#endif

/* Bounded limits. These are SOURCE-OF-TRUTH and used both to size buffers
 * in callers and to validate inputs. */
#define LUAPORT_SAVE_SYSTEM_MAX      8u      /* "savestate"->"savestt" fits, "dreamcast"->"dc" fits */
#define LUAPORT_SAVE_GAMEID_LEN     16u      /* exactly 16 lower-hex chars */
#define LUAPORT_SAVE_NAME_MAX       40u      /* "battery.sav", "eeprom.bin", "vmu0.bin", "state.0" */
#define LUAPORT_SAVE_PATH_MAX      160u      /* fits mount + saves + <sys> + <gid> + name + suffix */
#define LUAPORT_SAVE_SIZE_MAX     (1u << 20) /* 1 MiB STAGE1 cap (GBA SRAM max is 128 KiB; VMU 128 KiB) */
#define LUAPORT_SAVE_SCRATCH_MIN   4096u     /* chunked IO buffer */

/* Suffixes (kept as macros so they appear in the regression suite's
 * boundary scans). */
#define LUAPORT_SAVE_STAGING_SUFFIX ".staging."
#define LUAPORT_SAVE_BACKUP_SUFFIX  ".bak"
/* STAGE2 FIX1: commit sentinel. A tiny file created AFTER <name> has
 * been readback-verified; its EXISTENCE proves <name> is a verified
 * committed save. The preflight uses it to distinguish a verified
 * final (retire .bak safely) from an interrupted/corrupt final left
 * over from a crash during write (promote .bak -> final instead).
 * The sentinel is unlinked BEFORE any new write touches <name>, so a
 * crash anywhere in the write pipeline leaves "no .ok" state which
 * next boot's preflight self-heals from .bak.
 *
 * The sentinel body is a small typed record (not just an empty file)
 * so a future REV can optionally deep-verify final against the sentinel
 * before trusting it. STAGE2 FIX1 only checks existence; writing the
 * record now reserves the shape. */
#define LUAPORT_SAVE_COMMIT_SUFFIX  ".ok"
#define LUAPORT_SAVE_COMMIT_MAGIC   0x5443504Cu    /* "LPCT" little-endian */
#define LUAPORT_SAVE_COMMIT_BYTES   16u
typedef struct {
    u32 magic;                   /* LUAPORT_SAVE_COMMIT_MAGIC */
    u32 size;                    /* committed bytes */
    u32 fnv32;                   /* FNV-1a 32 over committed data */
    u32 reserved;                /* 0 */
} lps_commit_record_t;

/* Result codes. 0 = committed; negative = refused/aborted; the result
 * struct names the stage the refusal happened in. The value itself is
 * also the one line in the UDP report for failed calls. */
#define LPS_OK                     0
#define LPS_ERR_INPUT             -1   /* bad system/game_id/name/size/scratch */
#define LPS_ERR_MOUNT             -2   /* USB not mounted */
#define LPS_ERR_SYSCALL           -3   /* one or more required syscalls not resolvable */
#define LPS_ERR_MKDIR             -4   /* mkdir refused AND directory does not already exist */
#define LPS_ERR_STAGE_EXISTS      -5   /* .staging.<nonce> already exists (nonce collision; caller re-tries with new nonce) */
#define LPS_ERR_STAGE_OPEN        -6   /* open-for-write of staging refused */
#define LPS_ERR_STAGE_WRITE       -7   /* short / failed write to staging */
#define LPS_ERR_STAGE_FSYNC       -8   /* fsync refused on staging */
#define LPS_ERR_STAGE_VERIFY      -9   /* readback of staging mismatched source */
#define LPS_ERR_BACKUP_EXISTS    -10   /* .bak already present (previous unrecovered commit) -- do NOT overwrite */
#define LPS_ERR_BACKUP_OPEN      -11   /* exclusive-create of backup refused */
#define LPS_ERR_BACKUP_WRITE     -12   /* short / failed write to backup */
#define LPS_ERR_BACKUP_VERIFY    -13   /* backup readback mismatched the old final content */
#define LPS_ERR_FINAL_EXISTS     -14   /* final still present after we tried to unlink (backup was created OK; caller can recover from .bak) */
#define LPS_ERR_FINAL_OPEN       -15   /* exclusive-create of final refused */
#define LPS_ERR_FINAL_WRITE      -16   /* short / failed write to final */
#define LPS_ERR_FINAL_VERIFY     -17   /* readback of committed final mismatched source (CRITICAL: backup remains) */
#define LPS_ERR_CLEANUP_STAGING  -18   /* final committed OK but the staging file could not be unlinked (orphan temp left) */
#define LPS_ERR_OVERFLOW         -19   /* data too large / scratch too small */
#define LPS_ERR_NOT_FOUND        -20   /* read: file missing */
#define LPS_ERR_READ_SHORT       -21   /* read: short read (filesystem returned fewer bytes than its own measured size) */
/* STAGE2: the pre-flight recovery pass refused. Either .bak -> final
 * promotion failed (bad .bak, short read, etc.) or the stale-.bak
 * unlink failed. The caller's old data is still on disk; nothing was
 * written by THIS call. */
#define LPS_ERR_RECOVERY_FAILED  -22

typedef struct {
    int           status;                       /* LPS_* code */
    u32           committed_bytes;              /* bytes verified on commit (0 on refusal before final) */
    u32           verified_fnv32;               /* FNV-1a 32 over committed data (0 on refusal) */
    int           backup_created;               /* 1 if we created and verified <name>.bak this call */
    int           previous_final_existed;       /* 1 if a prior save at this path was present when we started */
    /* STAGE2 fields: */
    int           recovered_from_backup;        /* 1 if the pre-flight restored <name> from a stray <name>.bak
                                                   (previous commit was interrupted) before this call ran */
    int           prior_bak_retired;            /* 1 if the pre-flight retired a stale <name>.bak from a
                                                   previous successful commit (normal rotation) */
    u32           cycles_written;               /* for selftest: how many write cycles completed; 0 or 1 for save_write */
    /* cleanup_status:
     *   For luaport_save_write: 0 whenever status == LPS_OK.
     *   For luaport_save_selftest: 0 when every disposable file (final and
     *   .bak, when backup_created == 1) was unlinked cleanly after the
     *   verified round-trip(s); < 0 (LPS_ERR_CLEANUP_STAGING) when an
     *   unlink failed and the disposable file(s) remain on disk. The write
     *   round-trip status stays LPS_OK: cleanup failure does NOT retroactively
     *   invalidate a verified commit. */
    int           cleanup_status;
    char          final_path  [LUAPORT_SAVE_PATH_MAX];
    char          backup_path [LUAPORT_SAVE_PATH_MAX];      /* empty when backup_created == 0 */
    char          staging_path[LUAPORT_SAVE_PATH_MAX];      /* empty after a clean commit */
} luaport_save_result_t;

/* ---- validators -------------------------------------------------------- */
/* All return 1 on success, 0 on refusal. No side effects. */
int luaport_save_validate_system(const char *s);
int luaport_save_validate_game_id(const char *s);
int luaport_save_validate_name(const char *s);

/* ---- path builders ----------------------------------------------------- */
/* Each returns 1 on success + NUL-terminates `out`; on any refusal
 * returns 0 and writes out[0] = 0. Pure C: no syscalls. */
int luaport_save_build_dir(const char *system, const char *game_id,
                           char *out, u32 cap);
int luaport_save_build_final(const char *system, const char *game_id,
                             const char *name, char *out, u32 cap);
int luaport_save_build_staging(const char *system, const char *game_id,
                               const char *name, u64 nonce,
                               char *out, u32 cap);
int luaport_save_build_backup(const char *system, const char *game_id,
                              const char *name, char *out, u32 cap);
int luaport_save_build_commit(const char *system, const char *game_id,
                              const char *name, char *out, u32 cap);

/* ---- stable game identity --------------------------------------------- */
/* FNV-1a 64 over `seed[seed_bytes]`, formatted as 16 lowercase hex chars
 * into out[17] (16 hex + NUL). Deterministic; same seed -> same id.
 * The caller chooses the seed (typically ROM path + size, or ROM
 * content hash); the API never makes that choice for them. */
int luaport_save_make_game_id(const unsigned char *seed, u32 seed_bytes,
                              char out[17]);

/* ---- primary ops ------------------------------------------------------- */
/* Write `data[bytes]` to /luaport_usb/saves/<system>/<game_id>/<name>
 * with the full staging + readback + backup + commit contract above.
 *
 * - `scratch[scratch_bytes]` is a caller-owned temporary buffer used for
 *   every readback and chunked copy; the API performs NO allocation.
 *   scratch_bytes must be >= LUAPORT_SAVE_SCRATCH_MIN.
 * - `nonce` seeds the staging filename suffix; the caller typically
 *   derives it from gettimeofday + arena salt.
 * - `out` receives the structured result (status + paths + fnv). */
int luaport_save_write(void *G, void *D,
                       const char *system, const char *game_id, const char *name,
                       const unsigned char *data, u32 bytes,
                       unsigned char *scratch, u32 scratch_bytes,
                       u64 nonce,
                       luaport_save_result_t *out);

/* Read the committed file into `out[cap]`; on success writes the actual
 * byte count to `*out_bytes`. LPS_ERR_OVERFLOW if the file is larger
 * than `cap`. */
int luaport_save_read(void *G, void *D,
                      const char *system, const char *game_id, const char *name,
                      unsigned char *out, u32 cap, u32 *out_bytes);

/* 1 if the final file exists and `*out_size` is set to its measured
 * size, 0 otherwise. No read, no write. */
int luaport_save_exists(void *G, void *D,
                        const char *system, const char *game_id, const char *name,
                        u32 *out_size);

/* ---- STAGE2: explicit recovery entry point --------------------------- *
 * Inspect the on-disk state at /luaport_usb/saves/<sys>/<gid>/<name>{,.bak}
 * and bring it to a consistent "committed save, no pending backup" state:
 *
 *   state                               action                              out fields
 *   ---------------------------------   ---------------------------------   -----------------------------
 *   final exists, .bak missing          no-op (clean state)                 recovered=0 retired=0
 *   final exists, .bak present          retire stale .bak (previous         retired=1
 *                                       commit was successful; .bak is
 *                                       the retirable OLD generation)
 *   final missing, .bak present         promote .bak -> final; unlink .bak  recovered=1
 *                                       (previous commit was interrupted
 *                                       after old final was unlinked but
 *                                       before new final committed)
 *   final missing, .bak missing         no-op (first write never happened)  (both 0)
 *
 * Callable at any time; luaport_save_write runs this pre-flight itself,
 * so most callers never need to call recover directly. Returns LPS_OK on
 * success, LPS_ERR_RECOVERY_FAILED if the promotion copy or either unlink
 * refused (the caller's data is unchanged on disk; status fields name the
 * on-disk condition observed). */
int luaport_save_recover(void *G, void *D,
                         const char *system, const char *game_id, const char *name,
                         unsigned char *scratch, u32 scratch_bytes,
                         luaport_save_result_t *out);

/* STAGE2 FIX2: diagnostic accessor. Reports the LAST mkdir attempt the
 * save pipeline made in this process -- the path it tried, the raw
 * sceKernelMkdir return code, which stage (0=root `saves`, 1=system,
 * 2=game_id), and the outcome (1=newly created, 2=already-existed
 * (resolved by the open-fallback), 0=refused). The strings referenced
 * by *out_path point into module-static storage and remain valid until
 * the NEXT mkdir call. Safe to call even when no mkdir has happened
 * yet (stage == -1). */
void luaport_save_last_mkdir_diag(const char **out_path, s32 *out_rc,
                                  int *out_stage, int *out_outcome);

/* STAGE2 FIX3: commit-sentinel verify outcome codes. The preflight now
 * OPENS the .ok sentinel (when present) and verifies its body against
 * the adjacent final file before trusting it. Mismatches downgrade the
 * `commit_exists` signal to 0, which routes the preflight through the
 * promote-from-backup arm (same as "no .ok"). */
#define LPS_COMMIT_VERIFY_NONE          0   /* no .ok observed this call */
#define LPS_COMMIT_VERIFY_OK            1   /* .ok magic + size + FNV all match final */
#define LPS_COMMIT_VERIFY_FAIL_READ    -1   /* .ok cannot be opened / read in full */
#define LPS_COMMIT_VERIFY_FAIL_MAGIC   -2   /* magic != LPCT */
#define LPS_COMMIT_VERIFY_FAIL_SIZE    -3   /* .ok.size disagrees with sceKernelLseek(final, END) */
#define LPS_COMMIT_VERIFY_FAIL_FNV     -4   /* FNV-1a 32 over final bytes != .ok.fnv32 */
#define LPS_COMMIT_VERIFY_FAIL_NOFINAL -5   /* .ok present but final missing (stale) */

/* STAGE2 FIX3: diagnostic accessor for the LAST deep-verify attempt.
 *   out_outcome  -- LPS_COMMIT_VERIFY_* above
 *   out_reported_size  -- size the sentinel claimed (0 when unknown)
 *   out_reported_fnv   -- FNV the sentinel claimed (0 when unknown)
 *   out_measured_size  -- size actually seen on disk (0 when final missing)
 *   out_measured_fnv   -- FNV actually computed (0 when not computed)
 * Pointers remain valid until the next verify call. */
void luaport_save_last_commit_verify(int *out_outcome,
                                     u32 *out_reported_size, u32 *out_reported_fnv,
                                     u32 *out_measured_size, u32 *out_measured_fnv);

/* STAGE2 FIX3: safe rmdir of a specific empty directory.
 * `path` must be under /luaport_usb/saves/ (strict prefix check), must
 * not contain any ".." segment, and must actually be empty (the kernel
 * enforces this, we do not). On success returns 1; on any refusal
 * returns 0. Never recurses. Never touches files. The caller is
 * responsible for choosing WHICH directory to remove (the self-test
 * calls this on `/luaport_usb/saves/_selftest/<nonce>` only). */
int luaport_save_rmdir_empty(void *G, void *D, const char *path);

/* ---- disposable self-test --------------------------------------------- */
/* Runs the full write + read + cleanup cycle against a FIXED disposable
 * path:
 *   /luaport_usb/saves/_selftest/<16-hex-nonce>/disposable.bin
 * Writes a 4 KiB pattern derived from `nonce`, verifies, and removes
 * the file (and its .bak if one was created). The disposable game_id
 * subtree is created on demand under a reserved system label `_selftest`
 * that no real adapter ever uses.
 *
 * Never writes outside /luaport_usb/saves/_selftest/. Never touches any
 * real system subtree. Never touches /savedata0.
 *
 * `out` receives the result of the WRITE step; a subsequent read step
 * is validated internally. Overall status aggregates all steps. */
int luaport_save_selftest(void *G, void *D, u64 nonce,
                          unsigned char *scratch, u32 scratch_bytes,
                          luaport_save_result_t *out);

/* ---- STAGE3 RECOVERY: disposable interrupted-save selftest ---------- *
 *
 * Exercises the UNIVERSAL recovery path (save_preflight_recover /
 * luaport_save_recover) on real USB by constructing every documented
 * interrupted-commit on-disk state against a disposable subtree and
 * asserting byte-exact restoration of the LAST VERIFIED generation.
 *
 * Scenarios (all run under /luaport_usb/saves/_selftest/<gid>/recovery.bin):
 *   R1 (missing .ok)        — final=vB, .bak=vA, .ok removed. Preflight
 *                              routes through promote-from-backup; final is
 *                              replaced by vA, new .ok written over vA.
 *   R2 (corrupt .ok magic)  — final=vB, .bak=vA, .ok magic clobbered.
 *                              Deep-verify FAIL_MAGIC => unlink stale .ok,
 *                              promote .bak => final=vA.
 *   R3 (corrupt final body) — final=vB' (one byte flipped, size preserved),
 *                              .bak=vA, .ok intact. Deep-verify FAIL_FNV =>
 *                              unlink stale .ok, promote .bak => final=vA.
 *   R4 (missing final)      — final removed, .bak=vA, .ok stale. Deep-verify
 *                              FAIL_NOFINAL => unlink stale .ok, promote
 *                              .bak => final=vA.
 *
 * For every scenario:
 *   - the restored final MUST byte-compare equal to vA (FNV match).
 *   - a second luaport_save_recover() call MUST be a no-op
 *     (recovered_from_backup==0, prior_bak_retired==0).
 *   - the new .ok sentinel after recovery MUST be present AND its deep-
 *     verify MUST return LPS_COMMIT_VERIFY_OK.
 *   - all disposable files AND disposable dirs are removed at the end.
 *
 * NEVER writes outside /luaport_usb/saves/_selftest/. NEVER touches any
 * real system subtree. NEVER touches /savedata0. Universal API only --
 * identical path works for every emulator adapter. */
#define LUAPORT_SAVE_RECOVERY_SCENARIOS  4u

typedef struct {
    int    overall_status;                                 /* LPS_OK iff every scenario converged */
    u32    scenarios_run;                                  /* 0..LUAPORT_SAVE_RECOVERY_SCENARIOS */
    u32    scenarios_pass;                                 /* subset that produced byte-exact restoration */
    int    scenario_status[LUAPORT_SAVE_RECOVERY_SCENARIOS];
    u32    scenario_restored_size[LUAPORT_SAVE_RECOVERY_SCENARIOS];
    u32    scenario_restored_fnv [LUAPORT_SAVE_RECOVERY_SCENARIOS];
    u32    scenario_expected_fnv[LUAPORT_SAVE_RECOVERY_SCENARIOS];
    int    scenario_verify_outcome[LUAPORT_SAVE_RECOVERY_SCENARIOS];  /* LPS_COMMIT_VERIFY_* AFTER recovery */
    int    scenario_idempotent[LUAPORT_SAVE_RECOVERY_SCENARIOS];      /* 1 if 2nd recover() was a no-op */
    int    cleanup_status;                                 /* LPS_OK or LPS_ERR_CLEANUP_STAGING */
    char   final_path[LUAPORT_SAVE_PATH_MAX];              /* last scenario's path (for diagnostics) */
} luaport_save_recovery_selftest_t;

int luaport_save_selftest_recovery(void *G, void *D, u64 nonce,
                                   unsigned char *scratch, u32 scratch_bytes,
                                   luaport_save_recovery_selftest_t *out);

/* ---- PHASE 2: disposable pair-aware mirror selftest ----------------- *
 *
 * Exercises the UNIVERSAL save-storage write/read/recover pipeline as a
 * (battery.sav, battery.hdr) PAIR under a reserved _mirror_selftest
 * subtree. Mirrors the way the pinned GBA save stack writes .sav + .hdr
 * to /savedata0/gba/, but every byte stays inside
 *   /luaport_usb/saves/_mirror_selftest/<16-hex-nonce>/battery.{sav,hdr}
 *
 * The seven scenarios cover every operator-directive bullet for Phase 2:
 *   S1  write vA pair (sav + hdr) — both commit cleanly
 *   S2  write vB pair at same path — backup rotation (.bak=vA for both halves)
 *   S3  read back pair — both halves byte-compare equal to vB AND the
 *       hdr blob records the committed sav FNV (pair-validity check)
 *   S4  unlink sav's .ok, call recover — promotes .bak.sav; final.sav = vA
 *       (restored FNV == pre-computed FNV(vA.sav))
 *   S5  unlink hdr's .ok, call recover — promotes .bak.hdr; final.hdr = vA
 *       (restored FNV == pre-computed FNV(vA.hdr))
 *   S6  second recover() — no-op (idempotent)
 *   S7  cleanup — unlink every final + .bak + .ok (both halves) + rmdir
 *       the disposable game_id dir AND the _mirror_selftest parent dir
 *
 * NEVER writes outside /luaport_usb/saves/_mirror_selftest/.
 * NEVER touches /savedata0.
 * NEVER touches /luaport_usb/saves/gba/* or any real system subtree.
 * Universal API only. */
#define LUAPORT_SAVE_MIRROR_SCENARIOS  7u

typedef struct {
    int    overall_status;                              /* LPS_OK iff every scenario converged */
    u32    scenarios_run;                               /* 0..LUAPORT_SAVE_MIRROR_SCENARIOS */
    u32    scenarios_pass;                              /* subset that converged */
    int    scenario_status[LUAPORT_SAVE_MIRROR_SCENARIOS];
    /* Observations at key points: */
    u32    vA_sav_bytes;        /* reference generation sizes + FNVs */
    u32    vA_sav_fnv32;
    u32    vA_hdr_bytes;
    u32    vA_hdr_fnv32;
    u32    vB_sav_bytes;        /* second generation (final after S2) */
    u32    vB_sav_fnv32;
    u32    vB_hdr_bytes;
    u32    vB_hdr_fnv32;
    /* S3 readback: */
    u32    read_sav_bytes;
    u32    read_sav_fnv32;
    u32    read_hdr_bytes;
    u32    read_hdr_fnv32;
    int    pair_valid_s3;       /* 1 if sav matches vB.sav AND hdr matches vB.hdr */
    /* S4 recover sav: */
    u32    restored_sav_bytes;
    u32    restored_sav_fnv32;
    int    verify_sav_outcome;  /* LPS_COMMIT_VERIFY_* post-recovery */
    /* S5 recover hdr: */
    u32    restored_hdr_bytes;
    u32    restored_hdr_fnv32;
    int    verify_hdr_outcome;
    /* S6 idempotency: */
    int    idempotent_sav;      /* 1 if second recover() on sav is a no-op */
    int    idempotent_hdr;      /* 1 if second recover() on hdr is a no-op */
    /* S7 cleanup: */
    int    cleanup_status;
    char   sav_path[LUAPORT_SAVE_PATH_MAX];
    char   hdr_path[LUAPORT_SAVE_PATH_MAX];
} luaport_save_mirror_selftest_t;

int luaport_save_selftest_mirror(void *G, void *D, u64 nonce,
                                 unsigned char *scratch, u32 scratch_bytes,
                                 luaport_save_mirror_selftest_t *out);

/* ---- PHASE 3B1: reserved-label I/O --------------------------------- *
 *
 * The STAGE2 recovery selftest and the Phase-2 mirror selftest already
 * write under reserved system labels (`_selftest`, `_mirror_selftest`)
 * that the public system validator refuses. Phase 3B1 (universal per-
 * game save-session observer, system-neutral) needs to use the SAME
 * staged + readback + .ok commit-sentinel + backup pipeline for an
 * observational side-file under its own reserved label `_sessobs`.
 *
 * `luaport_save_write_reserved` is a THIN WRAPPER around the existing
 * save_write_raw internal that the selftests already drive -- same
 * code path, same safety guarantees. The forced_system string is
 * ONLY enforced by callers (the universal persist service passes a
 * fixed `_sessobs` constant). game_id and name are still validated
 * by the strict validators.
 *
 * `luaport_save_read_reserved` is the matching reader. It opens the
 * final file at /luaport_usb/saves/<forced_system>/<game_id>/<name>,
 * measures its size, refuses if the size exceeds `cap`, and reads the
 * full file into `out`. No modification; no commit-sentinel deep-
 * verify (the persist service does its own magic/version/FNV checks
 * on the body).
 *
 * Writes NO real GBA saves. Touches NO /savedata0 path. Touches NO
 * real USB save directory under /luaport_usb/saves/gba/. The reserved-
 * label namespace is operationally isolated from real cartridge saves.
 */
int luaport_save_write_reserved(void *G, void *D,
                                const char *forced_system,
                                const char *game_id, const char *name,
                                const unsigned char *data, u32 bytes,
                                unsigned char *scratch, u32 scratch_bytes,
                                u64 nonce,
                                luaport_save_result_t *out);

int luaport_save_read_reserved(void *G, void *D,
                               const char *forced_system,
                               const char *game_id, const char *name,
                               unsigned char *out, u32 cap, u32 *out_bytes);

/* ---- PHASE 3D0.5 FIX2 ---- *
 *
 * `luaport_save_unlink_reserved` wipes ALL THREE generations of a
 * reserved-label record (final + .ok sentinel + .bak backup) so a
 * subsequent arm starts from a known-empty state.
 *
 * Without this, a failed arm write leaves the previous session's
 * final/.ok/.bak in place, and `save_preflight_recover` (save_storage.c:699)
 * can PROMOTE the stale `.bak` back to `final` on the NEXT successful
 * write -- resurrecting a snapshot the caller believed they had
 * invalidated. A single unlink of `final` alone is therefore
 * insufficient; the caller must wipe all three paths atomically.
 *
 * Returns LPS_OK iff EVERY present file was unlinked successfully.
 *   - File not present (sceKernelUnlink reports ENOENT) is treated
 *     as success for that generation.
 *   - Any OTHER unlink failure returns LPS_ERR_INPUT (plus the
 *     partial-progress is undone-by-best-effort, see comments in
 *     save_storage.c).
 *   - Caller: verify LPS_OK before trusting the "clean state"
 *     invariant.
 *
 * STRICT PREFIX CHECK: `forced_system` MUST start with `_` (the
 * reserved-label convention Phase 3B1 and Phase 3D0.5 FIX1 use).
 * `game_id` and `name` go through the same strict validators
 * save_write_reserved/save_read_reserved use. The function refuses
 * to unlink anything outside /luaport_usb/saves/_<label>/<game_id>/.
 *
 * READ/WRITE SURFACE: only sceKernelUnlink. Never opens for write,
 * never mkdirs, never fsyncs. Already-resolved save_storage syscall
 * table is reused; no new resolve calls. */
int luaport_save_unlink_reserved(void *G, void *D,
                                 const char *forced_system,
                                 const char *game_id, const char *name);

/* ---- PHASE 3D1 PREREQUISITE: bounded canonical-dir listing ------------
 *
 * READ-ONLY. Enumerates the destination directory at
 *   <USB_ROOT>/<system>/<game_id>/
 * and classifies each entry as one of the three canonical pair-member
 * filenames, one of their .bak backups, or "stray". Distinguishes
 * "directory absent" (ENOENT on open) from "directory present but
 * empty" (open succeeds + first getdents returns 0). Required by the
 * Phase 3D1 writer to refuse AMBIGUOUS_DESTINATION before any O_EXCL
 * create.
 *
 * Reuses the already-resolved save_storage syscall table. Adds ONE new
 * resolved syscall (sceKernelGetdents, with the legacy "getdents"
 * fallback) that is loaded lazily on first call and cached. The caller
 * provides a scratch buffer used for getdents chunks; 4 KiB is the
 * minimum (LUAPORT_SAVE_SCRATCH_MIN), 8 KiB is comfortable for GBA
 * destinations that hold at most 6 entries.
 *
 * NEVER opens for write. NEVER mkdirs. NEVER unlinks. The strict system
 * validator is bypassed for callers that pass a reserved label
 * (leading underscore); see save_write_reserved for the same
 * convention. For public callers, use the public system validator
 * yourself before calling. */
#define LPDL_FLAG_DIR_ABSENT          (1u << 0)
#define LPDL_FLAG_DIR_EMPTY           (1u << 1)
#define LPDL_FLAG_DIR_IO_ERROR        (1u << 2)
#define LPDL_FLAG_READDIR_UNAVAIL     (1u << 3)
#define LPDL_FLAG_HAS_SAV             (1u << 4)
#define LPDL_FLAG_HAS_HDR             (1u << 5)
#define LPDL_FLAG_HAS_MANIFEST        (1u << 6)
#define LPDL_FLAG_HAS_SAV_BAK         (1u << 7)
#define LPDL_FLAG_HAS_HDR_BAK         (1u << 8)
#define LPDL_FLAG_HAS_MANIFEST_BAK    (1u << 9)
#define LPDL_FLAG_HAS_STRAY           (1u << 10)
#define LPDL_FLAG_NON_DIRECTORY       (1u << 11)   /* path exists but is a regular file */

typedef struct {
    int    rc;                       /* LPS_OK on success (even EMPTY/ABSENT); LPS_ERR_* otherwise */
    u32    flags;                    /* bitwise OR of the LPDL_FLAG_* above */
    u32    entry_count;              /* non-dot entries observed */
    u32    canonical_count;          /* subset: how many of the 3 canonical names present */
    u32    backup_count;             /* subset: how many of the 3 .bak variants present */
    u32    stray_count;              /* subset: other non-dot entries */
    s32    last_getdents_rc;         /* raw rc of the LAST sceKernelGetdents call */
    u32    getdents_calls;           /* number of getdents calls made */
    char   dir_path[LUAPORT_SAVE_PATH_MAX];
} luaport_save_dir_list_t;

int luaport_save_dir_list_canonical(void *G, void *D,
                                    const char *system, const char *game_id,
                                    const char *sav_name,
                                    const char *hdr_name,
                                    const char *manifest_name,
                                    unsigned char *scratch, u32 scratch_bytes,
                                    luaport_save_dir_list_t *out);

/* ---- PHASE 3D1 PREREQUISITE: exclusive directory creation -------------
 *
 * Attempts mkdir of the destination directory with strict EEXIST
 * refusal. Unlike `save_mkdirs_for` (which tolerates EEXIST because the
 * save pipeline's open-fallback handles the race), this entry point is
 * for the Phase 3D1 writer: it establishes exclusive ownership of the
 * destination directory. If any ancestor (saves, saves/<system>) does
 * not already exist, this function returns LPS_ERR_MKDIR rather than
 * creating it (the ancestors are created by prior save_storage usage;
 * a fresh USB layout must initialise them through the ordinary save
 * pipeline first).
 *
 *   LPS_OK            - the game_id subdirectory was created fresh in
 *                       this call. Writer may proceed.
 *   LPS_ERR_MKDIR     - creation refused for a non-EEXIST reason, OR
 *                       an ancestor does not exist.
 *   LPS_ERR_STAGE_EXISTS
 *                     - the game_id subdirectory already exists. The
 *                       writer MUST NOT treat this as success; the
 *                       preflight already catches EXISTING_MIRROR /
 *                       PARTIAL_DESTINATION / AMBIGUOUS_DESTINATION,
 *                       but this is the final safety barrier.
 *
 * READ-ONLY on failure. Never unlinks a pre-existing directory. */
int luaport_save_mkdir_exclusive_dir(void *G, void *D,
                                     const char *system, const char *game_id);

/* ---- PHASE 3D1 PREREQUISITE: bounded /savedata0 source reader --------
 *
 * READ-ONLY. Opens `/savedata0/<system>/<native_id><extension>` O_RDONLY,
 * reads up to `cap` bytes into `out`, and NUL-closes. Refuses on short
 * reads, over-cap files, or absent paths. NEVER writes, NEVER unlinks,
 * NEVER touches USB. The sole purpose is to supply the authoritative
 * byte-view the Phase 3D1 writer hands to the publication pipeline.
 *
 * Validators:
 *   - `system`: lowercase alnum (NOT reserved; 2..LUAPORT_SAVE_SYSTEM_MAX).
 *   - `native_id`: up to 40 chars, each in [A-Z a-z 0-9 '_' '-']. Caller-
 *     derived (GBA uses the "CODE_FNV8HEX" convention from the inventory).
 *   - `extension`: ".sav" / ".hdr" / ".srm" / ".gci" ... alphanumeric
 *     after one leading '.'.
 *
 * Returns LPS_OK on success + `*out_bytes` set; LPS_ERR_NOT_FOUND on
 * absent path; LPS_ERR_OVERFLOW if file size > cap; LPS_ERR_READ_SHORT
 * on partial read; LPS_ERR_INPUT / LPS_ERR_SYSCALL otherwise.
 *
 * System-neutral: SNES passes "snes" + "AAAA.srm", GCN passes "gcn" +
 * "foo.gci" through the same signature. */
int luaport_source_savedata0_read(void *G, void *D,
                                  const char *system,
                                  const char *native_id,
                                  const char *extension,
                                  unsigned char *out, u32 cap,
                                  u32 *out_bytes);

#endif
