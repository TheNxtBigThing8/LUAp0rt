/* LUAp0rt universal USB save-storage service (USB_SAVES_STAGE1).
 *
 * All file I/O lives below the write-surface boundary of this file --
 * see rom_storage.c for the companion READ-ONLY surface. These two
 * files together define the shared /luaport_usb contract for every
 * emulator adapter. No pinned source is touched by STAGE1; adapters
 * continue to use their current save stacks against /savedata0 until a
 * later milestone explicitly opts them into the universal path.
 *
 * See save_storage.h for the full safety contract. */

#include "save_storage.h"
#include "space_r2.h"
#ifndef LUAPORT_SAVE_HOSTED
#  include "rom_storage.h"
#  include "usbmount.h"
#endif

/* --------- BSD open flags (same as rom_storage write-probe region) ---- */
#define LP_S_O_RDONLY 0x0000
#define LP_S_O_WRONLY 0x0001
#define LP_S_O_CREAT  0x0200
#define LP_S_O_EXCL   0x0800
#define LP_S_SEEK_SET 0
#define LP_S_SEEK_END 2
#define LP_S_FILE_MODE 0644
#define LP_S_DIR_MODE  0755
#define LP_S_EEXIST   (-17)   /* BSD errno EEXIST */

/* --------- syscall table (local, cached, independent of rom_storage) -- */
typedef struct {
    void *open, *read, *write, *fsync, *close, *unlink, *mkdir, *rmdir, *seek;
    int   ok;
} save_api_t;
static save_api_t SAv;

static int save_resolve_api(void *G, void *D)
{
    if (SAv.ok) return 1;
    SAv.open   = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelOpen");
    SAv.read   = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelRead");
    SAv.write  = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelWrite");
    SAv.fsync  = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelFsync");
    SAv.close  = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelClose");
    SAv.unlink = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelUnlink");
    SAv.mkdir  = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelMkdir");
    SAv.rmdir  = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelRmdir");
    SAv.seek   = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelLseek");
    /* rmdir is OPTIONAL in STAGE2 FIX3: the save pipeline works without
     * it (empty dirs just accumulate). Everything else is required. */
    if (!SAv.open || !SAv.read || !SAv.write || !SAv.fsync ||
        !SAv.close || !SAv.unlink || !SAv.mkdir || !SAv.seek) return 0;
    SAv.ok = 1; return 1;
}

/* --------- character predicates --------------------------------------- */
static int ch_lower_alnum(char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}
static int ch_hex_lower(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
}
static int ch_name(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
}

int luaport_save_validate_system(const char *s)
{
    if (!s) return 0;
    u32 n = 0;
    for (const char *p = s; *p; p++) {
        if (!ch_lower_alnum(*p)) return 0;
        if (++n > LUAPORT_SAVE_SYSTEM_MAX) return 0;
    }
    return n >= 2;   /* at least "gb", "dc" etc. */
}

int luaport_save_validate_game_id(const char *s)
{
    if (!s) return 0;
    u32 n = 0;
    for (const char *p = s; *p; p++) {
        if (!ch_hex_lower(*p)) return 0;
        if (++n > LUAPORT_SAVE_GAMEID_LEN) return 0;
    }
    return n == LUAPORT_SAVE_GAMEID_LEN;
}

int luaport_save_validate_name(const char *s)
{
    if (!s || !*s) return 0;
    if (*s == '.') return 0;                          /* no leading dot */
    u32 n = 0;
    int saw_non_dot = 0;
    for (const char *p = s; *p; p++) {
        if (!ch_name(*p)) return 0;
        if (*p != '.') saw_non_dot = 1;
        if (++n > LUAPORT_SAVE_NAME_MAX) return 0;
    }
    /* "..", "." alone, and any other all-dot name is refused via the
     * leading-dot check above + the saw_non_dot guard. */
    return saw_non_dot;
}

/* --------- string append helpers (bounded, no stdlib) ----------------- */
static int sa_app(char *out, u32 *n, u32 cap, const char *src)
{
    for (const char *p = src; *p; p++) {
        if (*n + 1 >= cap) return 0;
        out[(*n)++] = *p;
    }
    return 1;
}
static int sa_hex16(char *out, u32 *n, u32 cap, u64 v)
{
    static const char hex[] = "0123456789abcdef";
    for (int i = 15; i >= 0; i--) {
        if (*n + 1 >= cap) return 0;
        out[(*n)++] = hex[(v >> (i * 4)) & 0xF];
    }
    return 1;
}

/* --------- path builders --------------------------------------------- */
int luaport_save_build_dir(const char *system, const char *game_id,
                           char *out, u32 cap)
{
    if (!out || cap == 0) return 0;
    out[0] = 0;
    if (!luaport_save_validate_system(system)) return 0;
    if (!luaport_save_validate_game_id(game_id)) return 0;
    u32 n = 0;
    if (!sa_app(out, &n, cap, LUAPORT_SAVE_ROOT_DIR "/")) { out[0]=0; return 0; }
    if (!sa_app(out, &n, cap, system))                     { out[0]=0; return 0; }
    if (!sa_app(out, &n, cap, "/"))                        { out[0]=0; return 0; }
    if (!sa_app(out, &n, cap, game_id))                    { out[0]=0; return 0; }
    out[n] = 0; return 1;
}

int luaport_save_build_final(const char *system, const char *game_id,
                             const char *name, char *out, u32 cap)
{
    if (!out || cap == 0) return 0;
    out[0] = 0;
    if (!luaport_save_validate_name(name)) return 0;
    char dir[LUAPORT_SAVE_PATH_MAX];
    if (!luaport_save_build_dir(system, game_id, dir, sizeof(dir))) return 0;
    u32 n = 0;
    if (!sa_app(out, &n, cap, dir)) { out[0]=0; return 0; }
    if (!sa_app(out, &n, cap, "/")) { out[0]=0; return 0; }
    if (!sa_app(out, &n, cap, name)){ out[0]=0; return 0; }
    out[n] = 0; return 1;
}

int luaport_save_build_staging(const char *system, const char *game_id,
                               const char *name, u64 nonce,
                               char *out, u32 cap)
{
    if (!out || cap == 0) return 0;
    out[0] = 0;
    char final_[LUAPORT_SAVE_PATH_MAX];
    if (!luaport_save_build_final(system, game_id, name, final_, sizeof(final_))) return 0;
    u32 n = 0;
    if (!sa_app(out, &n, cap, final_))                       { out[0]=0; return 0; }
    if (!sa_app(out, &n, cap, LUAPORT_SAVE_STAGING_SUFFIX))  { out[0]=0; return 0; }
    if (!sa_hex16(out, &n, cap, nonce))                      { out[0]=0; return 0; }
    out[n] = 0; return 1;
}

int luaport_save_build_backup(const char *system, const char *game_id,
                              const char *name, char *out, u32 cap)
{
    if (!out || cap == 0) return 0;
    out[0] = 0;
    char final_[LUAPORT_SAVE_PATH_MAX];
    if (!luaport_save_build_final(system, game_id, name, final_, sizeof(final_))) return 0;
    u32 n = 0;
    if (!sa_app(out, &n, cap, final_))                      { out[0]=0; return 0; }
    if (!sa_app(out, &n, cap, LUAPORT_SAVE_BACKUP_SUFFIX))  { out[0]=0; return 0; }
    out[n] = 0; return 1;
}

int luaport_save_build_commit(const char *system, const char *game_id,
                              const char *name, char *out, u32 cap)
{
    if (!out || cap == 0) return 0;
    out[0] = 0;
    char final_[LUAPORT_SAVE_PATH_MAX];
    if (!luaport_save_build_final(system, game_id, name, final_, sizeof(final_))) return 0;
    u32 n = 0;
    if (!sa_app(out, &n, cap, final_))                      { out[0]=0; return 0; }
    if (!sa_app(out, &n, cap, LUAPORT_SAVE_COMMIT_SUFFIX))  { out[0]=0; return 0; }
    out[n] = 0; return 1;
}

/* --------- FNV-1a 64 over caller seed -> 16-hex game id -------------- */
int luaport_save_make_game_id(const unsigned char *seed, u32 seed_bytes,
                              char out[17])
{
    if (!seed || !out) return 0;
    u64 h = 0xCBF29CE484222325ULL;
    for (u32 i = 0; i < seed_bytes; i++) {
        h ^= (u64)seed[i];
        h *= 0x100000001B3ULL;
    }
    static const char hex[] = "0123456789abcdef";
    for (int i = 15; i >= 0; i--) out[15 - i] = hex[(h >> (i * 4)) & 0xF];
    out[16] = 0;
    return 1;
}

/* --------- forward-declared primitive used by mkdir fallback --------- */
static int save_path_exists(void *G, const char *path);

/* --------- STAGE2 FIX2: mkdir diagnostic state -----------------------
 * Records the last mkdir attempt the save pipeline made (per module;
 * save ops are single-threaded in the frontend). A caller can read
 * this through luaport_save_last_mkdir_diag() when save_mkdirs_for
 * returns 0 to find out which path component failed and with what
 * raw sceKernelMkdir return code. Also populated on success so a
 * passing boot still reports the kernel's rc for each stage. */
typedef struct {
    char path[LUAPORT_SAVE_PATH_MAX];
    s32  rc;                      /* raw sceKernelMkdir return value */
    int  stage;                   /* 0=root saves, 1=system dir, 2=game_id dir, -1=none */
    int  outcome;                 /* 1=created, 2=already-existed-by-fallback, 0=refused */
} save_mkdir_diag_t;
static save_mkdir_diag_t SMd = {{0}, 0, -1, 0};

static void save_mkdir_diag_set(const char *path, s32 rc, int stage, int outcome)
{
    u32 n = 0;
    SMd.path[0] = 0;
    for (const char *p = path; p && *p && n + 1 < sizeof(SMd.path); p++)
        SMd.path[n++] = *p;
    SMd.path[n] = 0;
    SMd.rc = rc;
    SMd.stage = stage;
    SMd.outcome = outcome;
}

/* --------- STAGE2 FIX2: mkdir -p one segment at a time (robust) -------
 * The STAGE1/STAGE2 version only accepted BSD -17 (EEXIST) from
 * sceKernelMkdir as "already exists -- OK". Hardware Check A on
 * 2026-11-14 showed PS5 FW 7.61 exFAT via AutoMounter returns a
 * DIFFERENT error code for an existing directory, so every boot after
 * the first refused with LPS_ERR_MKDIR (-4) even though the directory
 * was already there and perfectly usable. FIX2 fallback: on ANY
 * mkdir failure, open the path and treat it as "already-exists" iff
 * the open succeeds (same primitive the read API uses). Captures the
 * raw rc in the module-level diag for UDP reporting regardless. */
static int save_mkdir_one(void *G, const char *path, int stage)
{
    s32 r = (s32)NC(G, SAv.mkdir, (u64)path, (u64)LP_S_DIR_MODE, 0, 0, 0, 0);
    if (r == 0) { save_mkdir_diag_set(path, r, stage, 1); return 1; }
    if (r == LP_S_EEXIST) { save_mkdir_diag_set(path, r, stage, 2); return 1; }
    /* FIX2: ANY other negative rc -- check if the directory is already
     * there anyway. PS5 kernels have been observed to return codes
     * other than -17 for an existing directory on nullfs-mounted
     * exFAT via AutoMounter. If the path opens read-only, treat as
     * existing. */
    if (save_path_exists(G, path)) {
        save_mkdir_diag_set(path, r, stage, 2);
        return 1;
    }
    save_mkdir_diag_set(path, r, stage, 0);
    return 0;
}

static int save_mkdirs_for(void *G, const char *system, const char *game_id)
{
    if (!save_mkdir_one(G, LUAPORT_SAVE_ROOT_DIR, 0)) return 0;
    char p[LUAPORT_SAVE_PATH_MAX];
    u32 n = 0;
    if (!sa_app(p, &n, sizeof(p), LUAPORT_SAVE_ROOT_DIR "/")) return 0;
    if (!sa_app(p, &n, sizeof(p), system)) return 0;
    p[n] = 0;
    if (!save_mkdir_one(G, p, 1)) return 0;
    if (!sa_app(p, &n, sizeof(p), "/")) return 0;
    if (!sa_app(p, &n, sizeof(p), game_id)) return 0;
    p[n] = 0;
    if (!save_mkdir_one(G, p, 2)) return 0;
    return 1;
}

/* --------- public accessor: last mkdir attempt --------- */
LP_R2_STRIP
void luaport_save_last_mkdir_diag(const char **out_path, s32 *out_rc,
                                  int *out_stage, int *out_outcome)
{
    if (out_path)    *out_path    = SMd.path;
    if (out_rc)      *out_rc      = SMd.rc;
    if (out_stage)   *out_stage   = SMd.stage;
    if (out_outcome) *out_outcome = SMd.outcome;
}

/* --------- primitive file ops ---------------------------------------- */
static s64 save_file_size(void *G, const char *path)
{
    s32 fd = (s32)NC(G, SAv.open, (u64)path, (u64)LP_S_O_RDONLY, 0, 0, 0, 0);
    if (fd < 0) return -1;
    s64 sz = (s64)NC(G, SAv.seek, (u64)fd, 0, (u64)LP_S_SEEK_END, 0, 0, 0);
    NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0);
    return sz;
}

static int save_path_exists(void *G, const char *path)
{
    s32 fd = (s32)NC(G, SAv.open, (u64)path, (u64)LP_S_O_RDONLY, 0, 0, 0, 0);
    if (fd < 0) return 0;
    NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0);
    return 1;
}

/* Create `path` with O_CREAT|O_EXCL|O_WRONLY, write `data[bytes]` in
 * chunks, fsync, close. Returns 0 on success, LPS_ERR_* on any failure.
 * Does NOT unlink on failure -- caller decides. */
static int save_create_and_write(void *G, const char *path,
                                 const unsigned char *data, u32 bytes)
{
    s32 fd = (s32)NC(G, SAv.open, (u64)path,
                     (u64)(LP_S_O_WRONLY | LP_S_O_CREAT | LP_S_O_EXCL),
                     (u64)LP_S_FILE_MODE, 0, 0, 0);
    if (fd < 0) {
        if (fd == LP_S_EEXIST) return LPS_ERR_STAGE_EXISTS;
        return LPS_ERR_STAGE_OPEN;
    }
    u32 off = 0;
    while (off < bytes) {
        u32 want = bytes - off;
        if (want > (1u << 20)) want = (1u << 20);
        s64 nw = (s64)NC(G, SAv.write, (u64)fd, (u64)(data + off), (u64)want, 0, 0, 0);
        if (nw != (s64)want) {
            NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0);
            return LPS_ERR_STAGE_WRITE;
        }
        off += (u32)nw;
    }
    s32 fs = (s32)NC(G, SAv.fsync, (u64)fd, 0, 0, 0, 0, 0);
    s32 cl = (s32)NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0);
    (void)cl;
    if (fs < 0) return LPS_ERR_STAGE_FSYNC;
    return 0;
}

/* Reopen `path` read-only, read-back `bytes` in chunks of `scratch_bytes`,
 * compare each chunk against `data[off..off+chunk]`, and optionally
 * compute FNV-1a 32 over the read bytes. Returns 0 on exact match,
 * LPS_ERR_STAGE_VERIFY on any mismatch / short read. */
static int save_verify_against(void *G, const char *path,
                               const unsigned char *data, u32 bytes,
                               unsigned char *scratch, u32 scratch_bytes,
                               u32 *out_fnv32)
{
    s32 fd = (s32)NC(G, SAv.open, (u64)path, (u64)LP_S_O_RDONLY, 0, 0, 0, 0);
    if (fd < 0) return LPS_ERR_STAGE_VERIFY;
    s64 total = (s64)NC(G, SAv.seek, (u64)fd, 0, (u64)LP_S_SEEK_END, 0, 0, 0);
    if (total < 0 || (u64)total != (u64)bytes) {
        NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0);
        return LPS_ERR_STAGE_VERIFY;
    }
    if (NC(G, SAv.seek, (u64)fd, 0, (u64)LP_S_SEEK_SET, 0, 0, 0) != 0) {
        NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0);
        return LPS_ERR_STAGE_VERIFY;
    }
    u32 fnv = 0x811C9DC5u;
    u32 off = 0;
    while (off < bytes) {
        u32 want = bytes - off;
        if (want > scratch_bytes) want = scratch_bytes;
        s64 nr = (s64)NC(G, SAv.read, (u64)fd, (u64)scratch, (u64)want, 0, 0, 0);
        if (nr != (s64)want) {
            NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0);
            return LPS_ERR_STAGE_VERIFY;
        }
        for (u32 i = 0; i < want; i++) {
            if (scratch[i] != data[off + i]) {
                NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0);
                return LPS_ERR_STAGE_VERIFY;
            }
            fnv = (fnv ^ (u32)scratch[i]) * 0x01000193u;
        }
        off += want;
    }
    NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0);
    if (out_fnv32) *out_fnv32 = fnv;
    return 0;
}

/* Read `src_path` and write its content into `dst_path` (exclusive-create),
 * fsync, verify readback against src. Returns 0 on success, negative on
 * failure. Used ONLY by the backup step (copy existing final into .bak). */
static int save_copy_verified(void *G, const char *src_path, const char *dst_path,
                              unsigned char *scratch, u32 scratch_bytes,
                              u32 *out_bytes, u32 *out_fnv32)
{
    s64 sz = save_file_size(G, src_path);
    if (sz < 0) return LPS_ERR_BACKUP_VERIFY;
    if ((u64)sz > (u64)LUAPORT_SAVE_SIZE_MAX) return LPS_ERR_OVERFLOW;
    s32 sfd = (s32)NC(G, SAv.open, (u64)src_path, (u64)LP_S_O_RDONLY, 0, 0, 0, 0);
    if (sfd < 0) return LPS_ERR_BACKUP_VERIFY;
    s32 dfd = (s32)NC(G, SAv.open, (u64)dst_path,
                      (u64)(LP_S_O_WRONLY | LP_S_O_CREAT | LP_S_O_EXCL),
                      (u64)LP_S_FILE_MODE, 0, 0, 0);
    if (dfd < 0) {
        NC(G, SAv.close, (u64)sfd, 0, 0, 0, 0, 0);
        return (dfd == LP_S_EEXIST) ? LPS_ERR_BACKUP_EXISTS : LPS_ERR_BACKUP_OPEN;
    }
    /* Stream src -> dst while computing FNV; also keep track of total. */
    u32 fnv = 0x811C9DC5u;
    u32 total = 0;
    for (;;) {
        s64 nr = (s64)NC(G, SAv.read, (u64)sfd, (u64)scratch, (u64)scratch_bytes, 0, 0, 0);
        if (nr <= 0) break;
        s64 nw = (s64)NC(G, SAv.write, (u64)dfd, (u64)scratch, (u64)nr, 0, 0, 0);
        if (nw != nr) {
            NC(G, SAv.close, (u64)dfd, 0, 0, 0, 0, 0);
            NC(G, SAv.close, (u64)sfd, 0, 0, 0, 0, 0);
            return LPS_ERR_BACKUP_WRITE;
        }
        for (s64 i = 0; i < nr; i++) fnv = (fnv ^ (u32)scratch[i]) * 0x01000193u;
        total += (u32)nr;
        if ((u64)total > (u64)LUAPORT_SAVE_SIZE_MAX) {
            NC(G, SAv.close, (u64)dfd, 0, 0, 0, 0, 0);
            NC(G, SAv.close, (u64)sfd, 0, 0, 0, 0, 0);
            return LPS_ERR_OVERFLOW;
        }
    }
    NC(G, SAv.close, (u64)sfd, 0, 0, 0, 0, 0);
    s32 fs = (s32)NC(G, SAv.fsync, (u64)dfd, 0, 0, 0, 0, 0);
    NC(G, SAv.close, (u64)dfd, 0, 0, 0, 0, 0);
    if (fs < 0) return LPS_ERR_BACKUP_WRITE;
    /* Verify by re-reading both files and comparing byte-for-byte. */
    s32 vsrc = (s32)NC(G, SAv.open, (u64)src_path, (u64)LP_S_O_RDONLY, 0, 0, 0, 0);
    s32 vdst = (s32)NC(G, SAv.open, (u64)dst_path, (u64)LP_S_O_RDONLY, 0, 0, 0, 0);
    if (vsrc < 0 || vdst < 0) {
        if (vsrc >= 0) NC(G, SAv.close, (u64)vsrc, 0, 0, 0, 0, 0);
        if (vdst >= 0) NC(G, SAv.close, (u64)vdst, 0, 0, 0, 0, 0);
        return LPS_ERR_BACKUP_VERIFY;
    }
    u32 verified = 0;
    u32 half = scratch_bytes / 2;
    if (half == 0) {
        NC(G, SAv.close, (u64)vsrc, 0, 0, 0, 0, 0);
        NC(G, SAv.close, (u64)vdst, 0, 0, 0, 0, 0);
        return LPS_ERR_OVERFLOW;
    }
    unsigned char *a = scratch;
    unsigned char *b = scratch + half;
    while (verified < total) {
        u32 want = total - verified;
        if (want > half) want = half;
        s64 ra = (s64)NC(G, SAv.read, (u64)vsrc, (u64)a, (u64)want, 0, 0, 0);
        s64 rb = (s64)NC(G, SAv.read, (u64)vdst, (u64)b, (u64)want, 0, 0, 0);
        if (ra != (s64)want || rb != (s64)want) {
            NC(G, SAv.close, (u64)vsrc, 0, 0, 0, 0, 0);
            NC(G, SAv.close, (u64)vdst, 0, 0, 0, 0, 0);
            return LPS_ERR_BACKUP_VERIFY;
        }
        for (u32 i = 0; i < want; i++) {
            if (a[i] != b[i]) {
                NC(G, SAv.close, (u64)vsrc, 0, 0, 0, 0, 0);
                NC(G, SAv.close, (u64)vdst, 0, 0, 0, 0, 0);
                return LPS_ERR_BACKUP_VERIFY;
            }
        }
        verified += want;
    }
    NC(G, SAv.close, (u64)vsrc, 0, 0, 0, 0, 0);
    NC(G, SAv.close, (u64)vdst, 0, 0, 0, 0, 0);
    if (out_bytes) *out_bytes = total;
    if (out_fnv32) *out_fnv32 = fnv;
    return 0;
}

/* --------- STAGE2 FIX3: commit-verify diagnostic state --------------- *
 * Captures the LAST deep-verify attempt of a .ok commit sentinel. The
 * preflight populates this on every call: outcome names the specific
 * success/failure mode; the measured/reported pairs let a UDP log
 * distinguish a size-only corruption from an FNV mismatch, etc. */
typedef struct {
    int outcome;         /* LPS_COMMIT_VERIFY_* */
    u32 reported_size;   /* from .ok */
    u32 reported_fnv;    /* from .ok */
    u32 measured_size;   /* from sceKernelLseek(final, END) */
    u32 measured_fnv;    /* FNV-1a 32 over final bytes */
} save_commit_verify_t;
static save_commit_verify_t SCv = { LPS_COMMIT_VERIFY_NONE, 0, 0, 0, 0 };

static void save_commit_verify_reset(void)
{
    SCv.outcome = LPS_COMMIT_VERIFY_NONE;
    SCv.reported_size = 0; SCv.reported_fnv = 0;
    SCv.measured_size = 0; SCv.measured_fnv = 0;
}

/* --------- STAGE2 FIX1: commit sentinel writer ----------------------- *
 * Create `commit_path` with O_WRONLY|O_CREAT|O_EXCL, write a 16-byte
 * typed record naming `size` + `fnv32`, fsync, close. Must be called
 * AFTER the adjacent `final` has been readback-verified: the sentinel
 * marks that fact on disk. Returns 0 on success, -1 on any refusal
 * (the sentinel is absent). */
static int save_write_commit_sentinel(void *G, const char *commit_path,
                                      u32 size, u32 fnv32)
{
    lps_commit_record_t rec;
    rec.magic    = LUAPORT_SAVE_COMMIT_MAGIC;
    rec.size     = size;
    rec.fnv32    = fnv32;
    rec.reserved = 0;
    s32 fd = (s32)NC(G, SAv.open, (u64)commit_path,
                     (u64)(LP_S_O_WRONLY | LP_S_O_CREAT | LP_S_O_EXCL),
                     (u64)LP_S_FILE_MODE, 0, 0, 0);
    if (fd < 0) return -1;
    s64 nw = (s64)NC(G, SAv.write, (u64)fd, (u64)&rec,
                     (u64)sizeof(rec), 0, 0, 0);
    if (nw != (s64)sizeof(rec)) {
        NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0);
        NC(G, SAv.unlink, (u64)commit_path, 0, 0, 0, 0, 0);
        return -1;
    }
    s32 fsr = (s32)NC(G, SAv.fsync, (u64)fd, 0, 0, 0, 0, 0);
    NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0);
    if (fsr < 0) {
        NC(G, SAv.unlink, (u64)commit_path, 0, 0, 0, 0, 0);
        return -1;
    }
    return 0;
}

/* --------- STAGE2 FIX3: deep-verify commit sentinel ------------------ *
 *
 * Reads the 16-byte .ok sentinel body and checks:
 *   1. magic == LUAPORT_SAVE_COMMIT_MAGIC
 *   2. .ok.size matches sceKernelLseek(final, END)
 *   3. FNV-1a 32 over every byte of final matches .ok.fnv32
 * If ALL three hold, returns LPS_COMMIT_VERIFY_OK. Any mismatch (or a
 * missing `final`, or an unreadable `.ok`) returns a specific failure
 * code, populates the diagnostic record, and is treated by the
 * preflight as "no .ok" -- i.e. the retire arm is skipped and the
 * promote-from-backup arm runs instead. The strong-safety invariant
 * (never retire an unverified backup) now covers sentinel tampering
 * and disk-level final corruption in addition to the FIX1 missing-.ok
 * window.
 *
 * `scratch` is the caller's chunked IO buffer (>= LUAPORT_SAVE_SCRATCH_MIN).
 * The verify never allocates, never retains fds beyond the function. */
static int save_verify_commit(void *G, const char *final_path,
                              const char *commit_path,
                              unsigned char *scratch, u32 scratch_bytes)
{
    save_commit_verify_reset();

    /* 1. Read sentinel body. */
    s32 cfd = (s32)NC(G, SAv.open, (u64)commit_path, (u64)LP_S_O_RDONLY, 0, 0, 0, 0);
    if (cfd < 0) {
        SCv.outcome = LPS_COMMIT_VERIFY_FAIL_READ;
        return LPS_COMMIT_VERIFY_FAIL_READ;
    }
    lps_commit_record_t rec = {0, 0, 0, 0};
    s64 nr = (s64)NC(G, SAv.read, (u64)cfd, (u64)&rec, (u64)sizeof(rec), 0, 0, 0);
    NC(G, SAv.close, (u64)cfd, 0, 0, 0, 0, 0);
    if (nr != (s64)sizeof(rec)) {
        SCv.outcome = LPS_COMMIT_VERIFY_FAIL_READ;
        return LPS_COMMIT_VERIFY_FAIL_READ;
    }
    SCv.reported_size = rec.size;
    SCv.reported_fnv  = rec.fnv32;

    /* 2. Magic check. */
    if (rec.magic != LUAPORT_SAVE_COMMIT_MAGIC) {
        SCv.outcome = LPS_COMMIT_VERIFY_FAIL_MAGIC;
        return LPS_COMMIT_VERIFY_FAIL_MAGIC;
    }

    /* 3. Measure final. */
    s32 ffd = (s32)NC(G, SAv.open, (u64)final_path, (u64)LP_S_O_RDONLY, 0, 0, 0, 0);
    if (ffd < 0) {
        SCv.outcome = LPS_COMMIT_VERIFY_FAIL_NOFINAL;
        return LPS_COMMIT_VERIFY_FAIL_NOFINAL;
    }
    s64 sz = (s64)NC(G, SAv.seek, (u64)ffd, 0, (u64)LP_S_SEEK_END, 0, 0, 0);
    if (sz < 0 || (u64)sz > (u64)LUAPORT_SAVE_SIZE_MAX ||
        NC(G, SAv.seek, (u64)ffd, 0, (u64)LP_S_SEEK_SET, 0, 0, 0) != 0) {
        NC(G, SAv.close, (u64)ffd, 0, 0, 0, 0, 0);
        SCv.outcome = LPS_COMMIT_VERIFY_FAIL_SIZE;
        return LPS_COMMIT_VERIFY_FAIL_SIZE;
    }
    SCv.measured_size = (u32)sz;
    if ((u32)sz != rec.size) {
        NC(G, SAv.close, (u64)ffd, 0, 0, 0, 0, 0);
        SCv.outcome = LPS_COMMIT_VERIFY_FAIL_SIZE;
        return LPS_COMMIT_VERIFY_FAIL_SIZE;
    }

    /* 4. Chunked FNV-1a 32 over final bytes. */
    u32 fnv = 0x811C9DC5u;
    u32 off = 0;
    while (off < (u32)sz) {
        u32 want = (u32)sz - off;
        if (want > scratch_bytes) want = scratch_bytes;
        s64 rd = (s64)NC(G, SAv.read, (u64)ffd, (u64)scratch, (u64)want, 0, 0, 0);
        if (rd != (s64)want) {
            NC(G, SAv.close, (u64)ffd, 0, 0, 0, 0, 0);
            SCv.outcome = LPS_COMMIT_VERIFY_FAIL_READ;
            return LPS_COMMIT_VERIFY_FAIL_READ;
        }
        for (u32 i = 0; i < want; i++)
            fnv = (fnv ^ (u32)scratch[i]) * 0x01000193u;
        off += want;
    }
    NC(G, SAv.close, (u64)ffd, 0, 0, 0, 0, 0);
    SCv.measured_fnv = fnv;
    if (fnv != rec.fnv32) {
        SCv.outcome = LPS_COMMIT_VERIFY_FAIL_FNV;
        return LPS_COMMIT_VERIFY_FAIL_FNV;
    }

    SCv.outcome = LPS_COMMIT_VERIFY_OK;
    return LPS_COMMIT_VERIFY_OK;
}

/* --------- STAGE2 FIX3: public accessors ----------------------------- */
LP_R2_STRIP
void luaport_save_last_commit_verify(int *out_outcome,
                                     u32 *out_reported_size, u32 *out_reported_fnv,
                                     u32 *out_measured_size, u32 *out_measured_fnv)
{
    if (out_outcome)       *out_outcome       = SCv.outcome;
    if (out_reported_size) *out_reported_size = SCv.reported_size;
    if (out_reported_fnv)  *out_reported_fnv  = SCv.reported_fnv;
    if (out_measured_size) *out_measured_size = SCv.measured_size;
    if (out_measured_fnv)  *out_measured_fnv  = SCv.measured_fnv;
}

/* --------- STAGE2 FIX3: safe empty-directory removal ---------------- *
 * Removes a SINGLE empty directory under /luaport_usb/saves/. Never
 * recurses; never touches files; never crosses out of the save root.
 * Returns 1 on success (or when rmdir isn't resolved -- treated as a
 * benign skip so builds on older kernels still function). */
LP_R2_STRIP
int luaport_save_rmdir_empty(void *G, void *D, const char *path)
{
    (void)D;
    if (!path || !*path) return 0;
    /* Path must start with LUAPORT_SAVE_ROOT_DIR "/" and must not
     * contain ".." anywhere. */
    static const char root[] = LUAPORT_SAVE_ROOT_DIR "/";
    u32 i = 0;
    for (; root[i]; i++) if (path[i] != root[i]) return 0;
    for (const char *p = path; *p; p++) {
        if (*p == '.' && *(p + 1) == '.' && (*(p + 2) == '/' || *(p + 2) == 0)) return 0;
    }
    if (!SAv.ok) return 0;
    if (!SAv.rmdir) return 1;    /* kernel does not expose rmdir -- benign skip */
    s32 r = (s32)NC(G, SAv.rmdir, (u64)path, 0, 0, 0, 0, 0);
    return (r == 0) ? 1 : 0;
}

/* --------- STAGE2 FIX1: pre-flight recovery helper -------------------- *
 *
 * Observed on-disk state, per (sys,gid,name) triple, uses THREE path
 * markers: `final`, `.bak`, `.ok` (commit sentinel). The sentinel's
 * EXISTENCE proves `final` is a verified committed save. Without it,
 * `final` could be a partial or corrupt leftover from a crashed write.
 *
 * STAGE2 (pre-FIX1) deleted `.bak` whenever `final` existed -- data
 * loss risk when `final` was partial. FIX1 refuses to retire `.bak`
 * unless the sentinel confirms `final` is verified.
 *
 * State table (8 cells, enumerated; all converge to one of two clean
 * end states: (b) final+.ok / (a) nothing):
 *
 *   final  .bak   .ok    label  Action
 *   -----  -----  -----  -----  ---------------------------------------
 *   P      A      P      (b)    no-op  (clean post-commit)
 *   P      P      P      (c)    retire stale .bak
 *   P      P      A      (d)    INTERRUPTED: unlink unverified final;
 *                                promote .bak -> final; write .ok;
 *                                unlink .bak
 *   P      A      A      (h)    UNVERIFIED-NO-HISTORY: leave alone
 *                                (next write will backup it + overwrite)
 *   A      P      P      (g)    stale .ok + .bak: unlink .ok; same as (e)
 *   A      P      A      (e)    INTERRUPTED: promote .bak -> final;
 *                                write .ok; unlink .bak
 *   A      A      P      (f)    stale .ok alone: unlink .ok
 *   A      A      A      (a)    first-time, no-op
 *
 * IDEMPOTENT: an interruption inside any recovery arm leaves state (d)
 * or (e), both of which re-enter the same promote arm on the next call.
 * The promote arm itself is: unlink-stray-final (if any) -> copy-
 * verified .bak->final -> write .ok -> unlink .bak. Each step is
 * repeat-safe: re-unlinking a missing file returns a failure that
 * does not abort recovery, re-creating final with O_EXCL fails if
 * final already exists (we unlinked first), re-writing .ok likewise.
 *
 * Returns 0 on success (including no-op cases). Returns -1 on any
 * refusal. The caller promotes -1 to LPS_ERR_RECOVERY_FAILED; the
 * disk state the caller inspects post-refusal may be partial, but
 * the LAST VERIFIED SAVE is always either in `final` (when .ok is
 * present) or in `.bak` (when .ok is absent). */
static int save_preflight_recover(void *G,
                                  const char *final_path,
                                  const char *backup_path,
                                  const char *commit_path,
                                  unsigned char *scratch, u32 scratch_bytes,
                                  int *out_recovered, int *out_retired)
{
    if (out_recovered) *out_recovered = 0;
    if (out_retired)   *out_retired   = 0;

    int final_exists  = save_path_exists(G, final_path);
    int backup_exists = save_path_exists(G, backup_path);
    int commit_exists = save_path_exists(G, commit_path);

    /* --- STAGE2 FIX3: deep-verify the .ok sentinel ------------------ *
     * `commit_exists` was true iff the .ok file could be opened. FIX3
     * downgrades it to 0 UNLESS all of:
     *    * .ok magic == LPCT
     *    * .ok.size matches sceKernelLseek(final, END)
     *    * FNV-1a 32 over final bytes matches .ok.fnv32
     * (and final is openable at all). On any mismatch the .ok is
     * unlinked here so it cannot poison the retire/stale arms below.
     * A refusal to unlink surfaces as LPS_ERR_RECOVERY_FAILED. */
    if (commit_exists) {
        int v;
        if (final_exists) {
            v = save_verify_commit(G, final_path, commit_path, scratch, scratch_bytes);
        } else {
            save_commit_verify_reset();
            SCv.outcome = LPS_COMMIT_VERIFY_FAIL_NOFINAL;
            v = LPS_COMMIT_VERIFY_FAIL_NOFINAL;
        }
        if (v != LPS_COMMIT_VERIFY_OK) {
            s32 urc = (s32)NC(G, SAv.unlink, (u64)commit_path, 0, 0, 0, 0, 0);
            if (urc < 0) return -1;
            commit_exists = 0;
        }
    } else {
        save_commit_verify_reset();   /* no .ok seen this call */
    }

    /* --- Arm 1: retire-only ------------------------------------------ *
     * (c) final + .bak + .ok (VERIFIED) => retire the stale previous-
     *                                       generation .bak. */
    if (final_exists && backup_exists && commit_exists) {
        s32 urc = (s32)NC(G, SAv.unlink, (u64)backup_path, 0, 0, 0, 0, 0);
        if (urc < 0) return -1;
        if (out_retired) *out_retired = 1;
        return 0;
    }

    /* --- No-op clean states ----------------------------------------- *
     * (b) final + .ok  => clean post-commit.
     * (a) nothing       => first-time write. */
    if (final_exists && !backup_exists && commit_exists) return 0;
    if (!final_exists && !backup_exists && !commit_exists) return 0;

    /* --- Stale-sentinel-only cases ---------------------------------- *
     * (f) only .ok => sentinel points at a missing file; unlink. */
    if (!final_exists && !backup_exists && commit_exists) {
        s32 urc = (s32)NC(G, SAv.unlink, (u64)commit_path, 0, 0, 0, 0, 0);
        if (urc < 0) return -1;
        return 0;
    }

    /* --- Conservative no-op: unverified final, no history ------------ *
     * (h) final but no .ok and no .bak => we cannot prove final is a
     * valid save and have no backup to promote. Leave alone so the
     * upcoming write will back this up to .bak and overwrite. If the
     * caller wants to force-discard, they can unlink final manually. */
    if (final_exists && !backup_exists && !commit_exists) return 0;

    /* --- Arm 2: promote-from-backup --------------------------------- *
     * (d) final + .bak but NO .ok  => crashed mid-write; final may be
     *     partial / corrupt. Discard it, promote .bak -> final, mark.
     * (e) .bak but no final and no .ok => crashed after unlink(final);
     *     promote.
     * (g) .bak + .ok but no final => stale .ok; delete it and promote. */
    if (final_exists && backup_exists && !commit_exists) {
        /* (d): the final is unverified -- unlink it; the only data
         * worth keeping is in .bak. */
        s32 urc = (s32)NC(G, SAv.unlink, (u64)final_path, 0, 0, 0, 0, 0);
        if (urc < 0) return -1;
        final_exists = 0;
    }
    if (!final_exists && backup_exists && commit_exists) {
        /* (g): kill the stale .ok. */
        s32 urc = (s32)NC(G, SAv.unlink, (u64)commit_path, 0, 0, 0, 0, 0);
        if (urc < 0) return -1;
        commit_exists = 0;
    }
    if (!final_exists && backup_exists && !commit_exists) {
        /* (e) or converged from (d)/(g): promote .bak -> final. */
        u32 size = 0, fnv = 0;
        int crc = save_copy_verified(G, backup_path, final_path,
                                     scratch, scratch_bytes, &size, &fnv);
        if (crc != 0) return -1;
        /* Mark the promoted final as verified via the sentinel. */
        if (save_write_commit_sentinel(G, commit_path, size, fnv) != 0) return -1;
        s32 urc = (s32)NC(G, SAv.unlink, (u64)backup_path, 0, 0, 0, 0, 0);
        if (urc < 0) return -1;
        if (out_recovered) *out_recovered = 1;
        return 0;
    }

    /* Unreachable: every combination above is handled. */
    return 0;
}

/* --------- the write entry ------------------------------------------- */
int luaport_save_write(void *G, void *D,
                       const char *system, const char *game_id, const char *name,
                       const unsigned char *data, u32 bytes,
                       unsigned char *scratch, u32 scratch_bytes,
                       u64 nonce,
                       luaport_save_result_t *out)
{
    if (!out) return LPS_ERR_INPUT;
    /* zero the result struct up-front */
    out->status = LPS_ERR_INPUT;
    out->committed_bytes = 0;
    out->verified_fnv32  = 0;
    out->backup_created  = 0;
    out->previous_final_existed = 0;
    out->recovered_from_backup  = 0;
    out->prior_bak_retired      = 0;
    out->cycles_written         = 0;
    out->cleanup_status  = 0;
    out->final_path[0] = 0; out->backup_path[0] = 0; out->staging_path[0] = 0;

    if (!data && bytes != 0) return (out->status = LPS_ERR_INPUT);
    if (bytes == 0 || bytes > LUAPORT_SAVE_SIZE_MAX) return (out->status = LPS_ERR_INPUT);
    if (!scratch || scratch_bytes < LUAPORT_SAVE_SCRATCH_MIN) return (out->status = LPS_ERR_INPUT);
    if (!luaport_save_validate_system(system))  return (out->status = LPS_ERR_INPUT);
    if (!luaport_save_validate_game_id(game_id))return (out->status = LPS_ERR_INPUT);
    if (!luaport_save_validate_name(name))      return (out->status = LPS_ERR_INPUT);

    if (!luaport_storage_usb_root())   return (out->status = LPS_ERR_MOUNT);
    if (!save_resolve_api(G, D))        return (out->status = LPS_ERR_SYSCALL);

    if (!luaport_save_build_final  (system, game_id, name,        out->final_path,  sizeof(out->final_path)))  return (out->status = LPS_ERR_INPUT);
    if (!luaport_save_build_staging(system, game_id, name, nonce, out->staging_path,sizeof(out->staging_path)))return (out->status = LPS_ERR_INPUT);
    if (!luaport_save_build_backup (system, game_id, name,        out->backup_path, sizeof(out->backup_path))) return (out->status = LPS_ERR_INPUT);
    /* STAGE2 FIX1: commit sentinel path (not carried in the result struct). */
    char commit_path[LUAPORT_SAVE_PATH_MAX];
    if (!luaport_save_build_commit(system, game_id, name, commit_path, sizeof(commit_path)))
        return (out->status = LPS_ERR_INPUT);

    if (!save_mkdirs_for(G, system, game_id))   return (out->status = LPS_ERR_MKDIR);

    /* STAGE2 FIX1 pre-flight: resolve ANY on-disk state (8 cases) to one
     * of two clean end states ((a) nothing or (b) final+.ok) before the
     * main pipeline runs. Crucially, .bak is retired ONLY when the .ok
     * commit sentinel proves the adjacent final is verified; otherwise
     * .bak is promoted into final. A refusal here means we never created
     * staging, so there's nothing to clean up. */
    int pre_recovered = 0, pre_retired = 0;
    if (save_preflight_recover(G, out->final_path, out->backup_path, commit_path,
                               scratch, scratch_bytes,
                               &pre_recovered, &pre_retired) != 0) {
        return (out->status = LPS_ERR_RECOVERY_FAILED);
    }
    out->recovered_from_backup = pre_recovered;
    out->prior_bak_retired     = pre_retired;

    /* 1. create+write staging */
    int rc = save_create_and_write(G, out->staging_path, data, bytes);
    if (rc != 0) {
        NC(G, SAv.unlink, (u64)out->staging_path, 0, 0, 0, 0, 0);
        out->staging_path[0] = 0;
        return (out->status = rc);
    }

    /* 2. readback-verify staging against caller's data */
    u32 fnv = 0;
    rc = save_verify_against(G, out->staging_path, data, bytes, scratch, scratch_bytes, &fnv);
    if (rc != 0) {
        NC(G, SAv.unlink, (u64)out->staging_path, 0, 0, 0, 0, 0);
        out->staging_path[0] = 0;
        return (out->status = rc);
    }

    /* 3. if a previous final exists, back it up with exclusive-create.
     * STAGE2 FIX1 order: unlink the .ok sentinel FIRST so a crash
     * anywhere below leaves "final without .ok" state, which the next
     * boot's preflight self-heals by promoting .bak -> final. .bak itself
     * was ensured absent by the preflight when final is present. */
    out->previous_final_existed = save_path_exists(G, out->final_path);
    if (out->previous_final_existed) {
        /* 3a. invalidate the commit marker BEFORE touching final; ignore
         * rc (the sentinel may legitimately be missing if the previous
         * commit crashed between unlink-.ok and copy-final-to-.bak). */
        NC(G, SAv.unlink, (u64)commit_path, 0, 0, 0, 0, 0);

        /* 3b. copy final -> .bak (exclusive-create + fsync + verify).
         * .bak is now the sole verified copy of the previous save. */
        int brc = save_copy_verified(G, out->final_path, out->backup_path,
                                     scratch, scratch_bytes, 0, 0);
        if (brc != 0) {
            NC(G, SAv.unlink, (u64)out->staging_path, 0, 0, 0, 0, 0);
            out->staging_path[0] = 0;
            if (brc != LPS_ERR_BACKUP_EXISTS) out->backup_path[0] = 0;
            return (out->status = brc);
        }
        out->backup_created = 1;
    } else {
        out->backup_path[0] = 0;
    }

    /* 4. commit: unlink old final, create+write new final (exclusive) */
    if (out->previous_final_existed) {
        s32 urc = (s32)NC(G, SAv.unlink, (u64)out->final_path, 0, 0, 0, 0, 0);
        if (urc < 0) {
            /* stage + backup are safe on disk; caller can resume */
            return (out->status = LPS_ERR_FINAL_EXISTS);
        }
    }
    /* Reopen staging RO to stream its bytes into the final write */
    s32 sfd = (s32)NC(G, SAv.open, (u64)out->staging_path, (u64)LP_S_O_RDONLY, 0, 0, 0, 0);
    if (sfd < 0) return (out->status = LPS_ERR_FINAL_OPEN);
    s32 ffd = (s32)NC(G, SAv.open, (u64)out->final_path,
                      (u64)(LP_S_O_WRONLY | LP_S_O_CREAT | LP_S_O_EXCL),
                      (u64)LP_S_FILE_MODE, 0, 0, 0);
    if (ffd < 0) {
        NC(G, SAv.close, (u64)sfd, 0, 0, 0, 0, 0);
        return (out->status = LPS_ERR_FINAL_OPEN);
    }
    u32 total = 0;
    int frc = 0;
    for (;;) {
        u32 want_chunk = scratch_bytes;
        if ((u64)total + (u64)want_chunk > (u64)bytes) want_chunk = bytes - total;
        if (want_chunk == 0) break;
        s64 nr = (s64)NC(G, SAv.read, (u64)sfd, (u64)scratch, (u64)want_chunk, 0, 0, 0);
        if (nr != (s64)want_chunk) { frc = LPS_ERR_FINAL_WRITE; break; }
        s64 nw = (s64)NC(G, SAv.write, (u64)ffd, (u64)scratch, (u64)nr, 0, 0, 0);
        if (nw != nr) { frc = LPS_ERR_FINAL_WRITE; break; }
        total += (u32)nr;
    }
    if (frc == 0) {
        s32 fs = (s32)NC(G, SAv.fsync, (u64)ffd, 0, 0, 0, 0, 0);
        if (fs < 0) frc = LPS_ERR_FINAL_WRITE;
    }
    NC(G, SAv.close, (u64)ffd, 0, 0, 0, 0, 0);
    NC(G, SAv.close, (u64)sfd, 0, 0, 0, 0, 0);
    if (frc != 0) {
        /* commit refused; leave backup on disk so the caller can recover */
        NC(G, SAv.unlink, (u64)out->staging_path, 0, 0, 0, 0, 0);
        out->staging_path[0] = 0;
        return (out->status = frc);
    }

    /* 5. readback-verify the FINAL against caller's data */
    u32 fin_fnv = 0;
    rc = save_verify_against(G, out->final_path, data, bytes, scratch, scratch_bytes, &fin_fnv);
    if (rc != 0) {
        /* CRITICAL: final appears committed but doesn't verify. Do NOT
         * unlink it -- let the caller inspect. Staging gets cleaned.
         * No .ok sentinel is written, so next boot's preflight will see
         * state (d) or (h) and self-heal from .bak (if we had one). */
        NC(G, SAv.unlink, (u64)out->staging_path, 0, 0, 0, 0, 0);
        out->staging_path[0] = 0;
        return (out->status = LPS_ERR_FINAL_VERIFY);
    }

    /* 6. STAGE2 FIX1: write the commit sentinel. Final is verified; the
     * sentinel's existence tells future preflights that final is safe
     * and .bak is the retirable previous generation. */
    if (save_write_commit_sentinel(G, commit_path, bytes, fin_fnv) != 0) {
        /* Sentinel write refused. The final is verified; a next boot's
         * preflight will see final+.bak+no-.ok (state d) and recover
         * from .bak. That reverts THIS commit (the operator sees the
         * previous save) -- safer than silently leaving an unmarked
         * final in place. Report so the operator can also act now. */
        NC(G, SAv.unlink, (u64)out->staging_path, 0, 0, 0, 0, 0);
        out->staging_path[0] = 0;
        return (out->status = LPS_ERR_FINAL_VERIFY);
    }

    /* 7. cleanup staging */
    s32 crc = (s32)NC(G, SAv.unlink, (u64)out->staging_path, 0, 0, 0, 0, 0);
    if (crc < 0) {
        out->committed_bytes = bytes;
        out->verified_fnv32  = fin_fnv;
        return (out->status = LPS_ERR_CLEANUP_STAGING);
    }
    out->staging_path[0] = 0;
    out->committed_bytes = bytes;
    out->verified_fnv32  = fin_fnv;
    return (out->status = LPS_OK);
}

/* --------- read entry ------------------------------------------------- */
int luaport_save_read(void *G, void *D,
                      const char *system, const char *game_id, const char *name,
                      unsigned char *out, u32 cap, u32 *out_bytes)
{
    if (out_bytes) *out_bytes = 0;
    if (!out || cap == 0) return LPS_ERR_INPUT;
    if (!luaport_save_validate_system(system))  return LPS_ERR_INPUT;
    if (!luaport_save_validate_game_id(game_id))return LPS_ERR_INPUT;
    if (!luaport_save_validate_name(name))      return LPS_ERR_INPUT;
    if (!luaport_storage_usb_root())            return LPS_ERR_MOUNT;
    if (!save_resolve_api(G, D))                 return LPS_ERR_SYSCALL;
    char path[LUAPORT_SAVE_PATH_MAX];
    if (!luaport_save_build_final(system, game_id, name, path, sizeof(path)))
        return LPS_ERR_INPUT;
    s64 sz = save_file_size(G, path);
    if (sz < 0) return LPS_ERR_NOT_FOUND;
    if ((u64)sz > (u64)cap) return LPS_ERR_OVERFLOW;
    s32 fd = (s32)NC(G, SAv.open, (u64)path, (u64)LP_S_O_RDONLY, 0, 0, 0, 0);
    if (fd < 0) return LPS_ERR_NOT_FOUND;
    u32 off = 0;
    while (off < (u32)sz) {
        s64 nr = (s64)NC(G, SAv.read, (u64)fd, (u64)(out + off), (u64)((u32)sz - off), 0, 0, 0);
        if (nr <= 0) { NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0); return LPS_ERR_READ_SHORT; }
        off += (u32)nr;
    }
    NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0);
    if (out_bytes) *out_bytes = off;
    return LPS_OK;
}

/* --------- STAGE2 explicit recovery entry point ---------------------- */
LP_R2_STRIP
int luaport_save_recover(void *G, void *D,
                         const char *system, const char *game_id, const char *name,
                         unsigned char *scratch, u32 scratch_bytes,
                         luaport_save_result_t *out)
{
    if (!out) return LPS_ERR_INPUT;
    out->status = LPS_ERR_INPUT;
    out->committed_bytes = 0; out->verified_fnv32 = 0;
    out->backup_created = 0; out->previous_final_existed = 0;
    out->recovered_from_backup = 0; out->prior_bak_retired = 0;
    out->cycles_written = 0; out->cleanup_status = 0;
    out->final_path[0] = 0; out->backup_path[0] = 0; out->staging_path[0] = 0;

    if (!scratch || scratch_bytes < LUAPORT_SAVE_SCRATCH_MIN) return (out->status = LPS_ERR_INPUT);
    if (!luaport_save_validate_system(system))  return (out->status = LPS_ERR_INPUT);
    if (!luaport_save_validate_game_id(game_id))return (out->status = LPS_ERR_INPUT);
    if (!luaport_save_validate_name(name))      return (out->status = LPS_ERR_INPUT);
    if (!luaport_storage_usb_root())            return (out->status = LPS_ERR_MOUNT);
    if (!save_resolve_api(G, D))                 return (out->status = LPS_ERR_SYSCALL);

    if (!luaport_save_build_final(system, game_id, name, out->final_path, sizeof(out->final_path)))
        return (out->status = LPS_ERR_INPUT);
    if (!luaport_save_build_backup(system, game_id, name, out->backup_path, sizeof(out->backup_path)))
        return (out->status = LPS_ERR_INPUT);
    char commit_path[LUAPORT_SAVE_PATH_MAX];
    if (!luaport_save_build_commit(system, game_id, name, commit_path, sizeof(commit_path)))
        return (out->status = LPS_ERR_INPUT);

    int pr_rec = 0, pr_ret = 0;
    if (save_preflight_recover(G, out->final_path, out->backup_path, commit_path,
                               scratch, scratch_bytes, &pr_rec, &pr_ret) != 0) {
        return (out->status = LPS_ERR_RECOVERY_FAILED);
    }
    out->recovered_from_backup = pr_rec;
    out->prior_bak_retired     = pr_ret;
    out->previous_final_existed = save_path_exists(G, out->final_path);
    return (out->status = LPS_OK);
}

int luaport_save_exists(void *G, void *D,
                        const char *system, const char *game_id, const char *name,
                        u32 *out_size)
{
    if (out_size) *out_size = 0;
    if (!luaport_save_validate_system(system))  return 0;
    if (!luaport_save_validate_game_id(game_id))return 0;
    if (!luaport_save_validate_name(name))      return 0;
    if (!luaport_storage_usb_root())            return 0;
    if (!save_resolve_api(G, D))                 return 0;
    char path[LUAPORT_SAVE_PATH_MAX];
    if (!luaport_save_build_final(system, game_id, name, path, sizeof(path)))
        return 0;
    s64 sz = save_file_size(G, path);
    if (sz < 0) return 0;
    if (out_size) *out_size = (u32)((sz > (s64)0xFFFFFFFFu) ? 0xFFFFFFFFu : sz);
    return 1;
}

/* --------- self-test: disposable save under _selftest subtree ------- */
/* The selftest uses the reserved system label `_selftest` (leading
 * underscore refuses the public system validator, which keeps real
 * adapters from ever colliding with the test subtree). We call an
 * internal entry that bypasses the system validator but still runs
 * the full write pipeline. */
static int save_write_raw(void *G, void *D,
                          const char *forced_system,
                          const char *game_id, const char *name,
                          const unsigned char *data, u32 bytes,
                          unsigned char *scratch, u32 scratch_bytes,
                          u64 nonce,
                          luaport_save_result_t *out)
{
    /* Mirror luaport_save_write but skip the strict system validator
     * (name and game_id still strict). */
    if (!out) return LPS_ERR_INPUT;
    out->status = LPS_ERR_INPUT;
    out->committed_bytes = 0; out->verified_fnv32 = 0;
    out->backup_created = 0;  out->previous_final_existed = 0;
    out->recovered_from_backup = 0; out->prior_bak_retired = 0;
    out->cycles_written = 0;
    out->cleanup_status  = 0;
    out->final_path[0] = 0; out->backup_path[0] = 0; out->staging_path[0] = 0;
    if (!data || bytes == 0 || bytes > LUAPORT_SAVE_SIZE_MAX) return (out->status = LPS_ERR_INPUT);
    if (!scratch || scratch_bytes < LUAPORT_SAVE_SCRATCH_MIN) return (out->status = LPS_ERR_INPUT);
    if (!forced_system || !*forced_system)                    return (out->status = LPS_ERR_INPUT);
    if (!luaport_save_validate_game_id(game_id))              return (out->status = LPS_ERR_INPUT);
    if (!luaport_save_validate_name(name))                    return (out->status = LPS_ERR_INPUT);
    if (!luaport_storage_usb_root())                          return (out->status = LPS_ERR_MOUNT);
    if (!save_resolve_api(G, D))                               return (out->status = LPS_ERR_SYSCALL);

    /* Build paths manually so we can use the reserved `_selftest` label. */
    u32 n = 0;
    if (!sa_app(out->final_path, &n, sizeof(out->final_path), LUAPORT_SAVE_ROOT_DIR "/")) return (out->status = LPS_ERR_INPUT);
    if (!sa_app(out->final_path, &n, sizeof(out->final_path), forced_system))             return (out->status = LPS_ERR_INPUT);
    if (!sa_app(out->final_path, &n, sizeof(out->final_path), "/"))                        return (out->status = LPS_ERR_INPUT);
    if (!sa_app(out->final_path, &n, sizeof(out->final_path), game_id))                    return (out->status = LPS_ERR_INPUT);
    if (!sa_app(out->final_path, &n, sizeof(out->final_path), "/"))                        return (out->status = LPS_ERR_INPUT);
    if (!sa_app(out->final_path, &n, sizeof(out->final_path), name))                       return (out->status = LPS_ERR_INPUT);
    out->final_path[n] = 0;

    u32 m = 0;
    if (!sa_app(out->staging_path, &m, sizeof(out->staging_path), out->final_path))        return (out->status = LPS_ERR_INPUT);
    if (!sa_app(out->staging_path, &m, sizeof(out->staging_path), LUAPORT_SAVE_STAGING_SUFFIX))return(out->status = LPS_ERR_INPUT);
    if (!sa_hex16(out->staging_path, &m, sizeof(out->staging_path), nonce))                return (out->status = LPS_ERR_INPUT);
    out->staging_path[m] = 0;

    u32 k = 0;
    if (!sa_app(out->backup_path, &k, sizeof(out->backup_path), out->final_path))          return (out->status = LPS_ERR_INPUT);
    if (!sa_app(out->backup_path, &k, sizeof(out->backup_path), LUAPORT_SAVE_BACKUP_SUFFIX))return(out->status = LPS_ERR_INPUT);
    out->backup_path[k] = 0;

    /* STAGE2 FIX1: commit sentinel path (local; not stored in result). */
    char commit_path[LUAPORT_SAVE_PATH_MAX];
    u32 cn = 0;
    if (!sa_app(commit_path, &cn, sizeof(commit_path), out->final_path))         return (out->status = LPS_ERR_INPUT);
    if (!sa_app(commit_path, &cn, sizeof(commit_path), LUAPORT_SAVE_COMMIT_SUFFIX)) return (out->status = LPS_ERR_INPUT);
    commit_path[cn] = 0;

    /* mkdir each parent (robust via FIX2 open-fallback) */
    if (!save_mkdir_one(G, LUAPORT_SAVE_ROOT_DIR, 0)) return (out->status = LPS_ERR_MKDIR);
    char dir[LUAPORT_SAVE_PATH_MAX]; u32 dn = 0;
    if (!sa_app(dir, &dn, sizeof(dir), LUAPORT_SAVE_ROOT_DIR "/")) return (out->status = LPS_ERR_INPUT);
    if (!sa_app(dir, &dn, sizeof(dir), forced_system))             return (out->status = LPS_ERR_INPUT);
    dir[dn] = 0;
    if (!save_mkdir_one(G, dir, 1)) return (out->status = LPS_ERR_MKDIR);
    if (!sa_app(dir, &dn, sizeof(dir), "/"))     return (out->status = LPS_ERR_INPUT);
    if (!sa_app(dir, &dn, sizeof(dir), game_id)) return (out->status = LPS_ERR_INPUT);
    dir[dn] = 0;
    if (!save_mkdir_one(G, dir, 2)) return (out->status = LPS_ERR_MKDIR);

    /* STAGE2 FIX1 pre-flight (same semantics as luaport_save_write;
     * 8-state machine using the .ok commit sentinel). */
    {
        int pr_rec = 0, pr_ret = 0;
        if (save_preflight_recover(G, out->final_path, out->backup_path, commit_path,
                                   scratch, scratch_bytes,
                                   &pr_rec, &pr_ret) != 0) {
            return (out->status = LPS_ERR_RECOVERY_FAILED);
        }
        out->recovered_from_backup = pr_rec;
        out->prior_bak_retired     = pr_ret;
    }

    /* Then run the same pipeline the public write uses. */
    int rc = save_create_and_write(G, out->staging_path, data, bytes);
    if (rc != 0) { NC(G, SAv.unlink, (u64)out->staging_path, 0, 0, 0, 0, 0); out->staging_path[0]=0; return (out->status = rc); }
    u32 fnv = 0;
    rc = save_verify_against(G, out->staging_path, data, bytes, scratch, scratch_bytes, &fnv);
    if (rc != 0) { NC(G, SAv.unlink, (u64)out->staging_path, 0, 0, 0, 0, 0); out->staging_path[0]=0; return (out->status = rc); }
    out->previous_final_existed = save_path_exists(G, out->final_path);
    if (out->previous_final_existed) {
        /* STAGE2 FIX1 order: invalidate the commit marker BEFORE touching
         * final so a crash below leaves "final without .ok" state which
         * the next boot's preflight self-heals from .bak. */
        NC(G, SAv.unlink, (u64)commit_path, 0, 0, 0, 0, 0);
        int brc = save_copy_verified(G, out->final_path, out->backup_path, scratch, scratch_bytes, 0, 0);
        if (brc != 0) { NC(G, SAv.unlink, (u64)out->staging_path, 0, 0, 0, 0, 0); out->staging_path[0]=0; if (brc != LPS_ERR_BACKUP_EXISTS) out->backup_path[0]=0; return (out->status = brc); }
        out->backup_created = 1;
        s32 urc = (s32)NC(G, SAv.unlink, (u64)out->final_path, 0, 0, 0, 0, 0);
        if (urc < 0) return (out->status = LPS_ERR_FINAL_EXISTS);
    } else {
        out->backup_path[0] = 0;
    }
    s32 sfd = (s32)NC(G, SAv.open, (u64)out->staging_path, (u64)LP_S_O_RDONLY, 0, 0, 0, 0);
    if (sfd < 0) return (out->status = LPS_ERR_FINAL_OPEN);
    s32 ffd = (s32)NC(G, SAv.open, (u64)out->final_path, (u64)(LP_S_O_WRONLY|LP_S_O_CREAT|LP_S_O_EXCL), (u64)LP_S_FILE_MODE, 0, 0, 0);
    if (ffd < 0) { NC(G, SAv.close, (u64)sfd, 0, 0, 0, 0, 0); return (out->status = LPS_ERR_FINAL_OPEN); }
    u32 total = 0; int frc = 0;
    for (;;) {
        u32 want = scratch_bytes;
        if ((u64)total + want > bytes) want = bytes - total;
        if (want == 0) break;
        s64 nr = (s64)NC(G, SAv.read, (u64)sfd, (u64)scratch, (u64)want, 0, 0, 0);
        if (nr != (s64)want) { frc = LPS_ERR_FINAL_WRITE; break; }
        s64 nw = (s64)NC(G, SAv.write, (u64)ffd, (u64)scratch, (u64)nr, 0, 0, 0);
        if (nw != nr) { frc = LPS_ERR_FINAL_WRITE; break; }
        total += (u32)nr;
    }
    if (frc == 0) { s32 fs = (s32)NC(G, SAv.fsync, (u64)ffd, 0, 0, 0, 0, 0); if (fs < 0) frc = LPS_ERR_FINAL_WRITE; }
    NC(G, SAv.close, (u64)ffd, 0, 0, 0, 0, 0);
    NC(G, SAv.close, (u64)sfd, 0, 0, 0, 0, 0);
    if (frc != 0) { NC(G, SAv.unlink, (u64)out->staging_path, 0, 0, 0, 0, 0); out->staging_path[0]=0; return (out->status = frc); }
    u32 fin_fnv = 0;
    rc = save_verify_against(G, out->final_path, data, bytes, scratch, scratch_bytes, &fin_fnv);
    if (rc != 0) { NC(G, SAv.unlink, (u64)out->staging_path, 0, 0, 0, 0, 0); out->staging_path[0]=0; return (out->status = LPS_ERR_FINAL_VERIFY); }
    /* STAGE2 FIX1: write commit sentinel; verified-final state is now
     * durable across boots. */
    if (save_write_commit_sentinel(G, commit_path, bytes, fin_fnv) != 0) {
        NC(G, SAv.unlink, (u64)out->staging_path, 0, 0, 0, 0, 0);
        out->staging_path[0]=0;
        return (out->status = LPS_ERR_FINAL_VERIFY);
    }
    s32 crc = (s32)NC(G, SAv.unlink, (u64)out->staging_path, 0, 0, 0, 0, 0);
    if (crc < 0) { out->committed_bytes = bytes; out->verified_fnv32 = fin_fnv; return (out->status = LPS_ERR_CLEANUP_STAGING); }
    out->staging_path[0] = 0;
    out->committed_bytes = bytes; out->verified_fnv32 = fin_fnv;
    return (out->status = LPS_OK);
}

/* --------- STAGE3_RECOVERY: forced-system recover ------------------- *
 * Mirror luaport_save_recover but bypass the strict public system
 * validator so we can target the reserved `_selftest` label. Same
 * preflight logic, same guarantees -- this is a thin label-widening
 * shim, not a new code path. */
LP_R2_STRIP
static int save_recover_raw(void *G, void *D,
                            const char *forced_system,
                            const char *game_id, const char *name,
                            unsigned char *scratch, u32 scratch_bytes,
                            luaport_save_result_t *out)
{
    if (!out) return LPS_ERR_INPUT;
    out->status = LPS_ERR_INPUT;
    out->committed_bytes = 0; out->verified_fnv32 = 0;
    out->backup_created = 0; out->previous_final_existed = 0;
    out->recovered_from_backup = 0; out->prior_bak_retired = 0;
    out->cycles_written = 0; out->cleanup_status = 0;
    out->final_path[0] = 0; out->backup_path[0] = 0; out->staging_path[0] = 0;

    if (!scratch || scratch_bytes < LUAPORT_SAVE_SCRATCH_MIN) return (out->status = LPS_ERR_INPUT);
    if (!forced_system || !*forced_system)      return (out->status = LPS_ERR_INPUT);
    if (!luaport_save_validate_game_id(game_id))return (out->status = LPS_ERR_INPUT);
    if (!luaport_save_validate_name(name))      return (out->status = LPS_ERR_INPUT);
    if (!luaport_storage_usb_root())            return (out->status = LPS_ERR_MOUNT);
    if (!save_resolve_api(G, D))                 return (out->status = LPS_ERR_SYSCALL);

    /* Build paths manually so we can use the reserved `_selftest` label. */
    u32 n = 0;
    if (!sa_app(out->final_path, &n, sizeof(out->final_path), LUAPORT_SAVE_ROOT_DIR "/")) return (out->status = LPS_ERR_INPUT);
    if (!sa_app(out->final_path, &n, sizeof(out->final_path), forced_system))             return (out->status = LPS_ERR_INPUT);
    if (!sa_app(out->final_path, &n, sizeof(out->final_path), "/"))                        return (out->status = LPS_ERR_INPUT);
    if (!sa_app(out->final_path, &n, sizeof(out->final_path), game_id))                    return (out->status = LPS_ERR_INPUT);
    if (!sa_app(out->final_path, &n, sizeof(out->final_path), "/"))                        return (out->status = LPS_ERR_INPUT);
    if (!sa_app(out->final_path, &n, sizeof(out->final_path), name))                       return (out->status = LPS_ERR_INPUT);
    out->final_path[n] = 0;
    u32 k = 0;
    if (!sa_app(out->backup_path, &k, sizeof(out->backup_path), out->final_path))          return (out->status = LPS_ERR_INPUT);
    if (!sa_app(out->backup_path, &k, sizeof(out->backup_path), LUAPORT_SAVE_BACKUP_SUFFIX))return (out->status = LPS_ERR_INPUT);
    out->backup_path[k] = 0;
    char commit_path[LUAPORT_SAVE_PATH_MAX];
    u32 cn = 0;
    if (!sa_app(commit_path, &cn, sizeof(commit_path), out->final_path))                   return (out->status = LPS_ERR_INPUT);
    if (!sa_app(commit_path, &cn, sizeof(commit_path), LUAPORT_SAVE_COMMIT_SUFFIX))        return (out->status = LPS_ERR_INPUT);
    commit_path[cn] = 0;

    int pr_rec = 0, pr_ret = 0;
    if (save_preflight_recover(G, out->final_path, out->backup_path, commit_path,
                               scratch, scratch_bytes, &pr_rec, &pr_ret) != 0) {
        return (out->status = LPS_ERR_RECOVERY_FAILED);
    }
    out->recovered_from_backup = pr_rec;
    out->prior_bak_retired     = pr_ret;
    out->previous_final_existed = save_path_exists(G, out->final_path);
    return (out->status = LPS_OK);
}

/* --------- STAGE3_RECOVERY: read a disposable final + measure --------- */
static int srecv_measure_final(void *G, const char *final_path,
                               unsigned char *scratch, u32 scratch_bytes,
                               u32 expected_bytes,
                               u32 *out_size, u32 *out_fnv)
{
    *out_size = 0; *out_fnv = 0;
    s32 fd = (s32)NC(G, SAv.open, (u64)final_path, (u64)LP_S_O_RDONLY, 0, 0, 0, 0);
    if (fd < 0) return -1;
    s64 sz = (s64)NC(G, SAv.seek, (u64)fd, 0, (u64)LP_S_SEEK_END, 0, 0, 0);
    if (sz < 0 || (u64)sz != (u64)expected_bytes) {
        NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0);
        return -1;
    }
    if (NC(G, SAv.seek, (u64)fd, 0, (u64)LP_S_SEEK_SET, 0, 0, 0) != 0) {
        NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0);
        return -1;
    }
    u32 fnv = 0x811C9DC5u;
    u32 off = 0;
    while (off < expected_bytes) {
        u32 want = expected_bytes - off;
        if (want > scratch_bytes) want = scratch_bytes;
        s64 nr = (s64)NC(G, SAv.read, (u64)fd, (u64)scratch, (u64)want, 0, 0, 0);
        if (nr != (s64)want) {
            NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0);
            return -1;
        }
        for (u32 i = 0; i < want; i++) fnv = (fnv ^ (u32)scratch[i]) * 0x01000193u;
        off += want;
    }
    NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0);
    *out_size = (u32)sz; *out_fnv = fnv;
    return 0;
}

/* --------- STAGE3_RECOVERY: mutation helpers -------------------------- */
static void srecv_force_write_bad_commit(void *G, const char *commit_path, u32 reported_size)
{
    NC(G, SAv.unlink, (u64)commit_path, 0, 0, 0, 0, 0);
    lps_commit_record_t bad;
    bad.magic    = 0xBAD0C0DEu;    /* deliberately NOT LUAPORT_SAVE_COMMIT_MAGIC */
    bad.size     = reported_size;
    bad.fnv32    = 0;
    bad.reserved = 0;
    s32 fd = (s32)NC(G, SAv.open, (u64)commit_path,
                     (u64)(LP_S_O_WRONLY | LP_S_O_CREAT | LP_S_O_EXCL),
                     (u64)LP_S_FILE_MODE, 0, 0, 0);
    if (fd < 0) return;
    (void)NC(G, SAv.write, (u64)fd, (u64)&bad, (u64)sizeof(bad), 0, 0, 0);
    (void)NC(G, SAv.fsync, (u64)fd, 0, 0, 0, 0, 0);
    NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0);
}

static void srecv_flip_byte_in_final(void *G, const char *final_path, u32 offset)
{
    s32 fd = (s32)NC(G, SAv.open, (u64)final_path, (u64)LP_S_O_WRONLY, 0, 0, 0, 0);
    if (fd < 0) return;
    if (NC(G, SAv.seek, (u64)fd, (u64)offset, (u64)LP_S_SEEK_SET, 0, 0, 0) == (u64)offset) {
        unsigned char one;
        /* Read-modify-write: flip one byte so size stays identical. */
        s32 rfd = (s32)NC(G, SAv.open, (u64)final_path, (u64)LP_S_O_RDONLY, 0, 0, 0, 0);
        if (rfd >= 0) {
            NC(G, SAv.seek, (u64)rfd, (u64)offset, (u64)LP_S_SEEK_SET, 0, 0, 0);
            NC(G, SAv.read, (u64)rfd, (u64)&one, 1, 0, 0, 0);
            NC(G, SAv.close, (u64)rfd, 0, 0, 0, 0, 0);
            one ^= 0xFFu;
            NC(G, SAv.write, (u64)fd, (u64)&one, 1, 0, 0, 0);
            NC(G, SAv.fsync, (u64)fd, 0, 0, 0, 0, 0);
        }
    }
    NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0);
}

/* SPACE_R1: in a production build (STRIP_INACTIVE_SELFTESTS=1) with USB_SAVES_RECOVERY_SELFTEST off this self-test, whose only
   call site in main.c is compiled out by that flag, goes to a section the Makefile drops before the link. */
#if GUIREV2_STRIP_INACTIVE_SELFTESTS && !GUIREV2_USB_SAVES_RECOVERY_SELFTEST
__attribute__((section(".luaport_r1_strip")))
#endif
int luaport_save_selftest_recovery(void *G, void *D, u64 nonce,
                                   unsigned char *scratch, u32 scratch_bytes,
                                   luaport_save_recovery_selftest_t *out)
{
    if (!out) return LPS_ERR_INPUT;
    out->overall_status = LPS_ERR_INPUT;
    out->scenarios_run = 0; out->scenarios_pass = 0;
    for (u32 i = 0; i < LUAPORT_SAVE_RECOVERY_SCENARIOS; i++) {
        out->scenario_status[i]         = LPS_ERR_INPUT;
        out->scenario_restored_size[i]  = 0;
        out->scenario_restored_fnv [i]  = 0;
        out->scenario_expected_fnv[i]   = 0;
        out->scenario_verify_outcome[i] = LPS_COMMIT_VERIFY_NONE;
        out->scenario_idempotent[i]     = 0;
    }
    out->cleanup_status = 0;
    out->final_path[0]  = 0;

    if (!scratch || scratch_bytes < LUAPORT_SAVE_SCRATCH_MIN) return (out->overall_status = LPS_ERR_INPUT);
    if (!luaport_storage_usb_root()) return (out->overall_status = LPS_ERR_MOUNT);
    if (!save_resolve_api(G, D))      return (out->overall_status = LPS_ERR_SYSCALL);

    /* Disposable game_id derived from nonce. */
    char game_id[17];
    unsigned char seed[8];
    for (int i = 0; i < 8; i++) seed[i] = (unsigned char)(nonce >> (i * 8));
    if (!luaport_save_make_game_id(seed, 8, game_id)) return (out->overall_status = LPS_ERR_INPUT);

    const char *forced_system = "_selftest";
    const char *name          = "recovery.bin";
    const u32 BLOB            = 512u;

    char final_path [LUAPORT_SAVE_PATH_MAX];
    char backup_path[LUAPORT_SAVE_PATH_MAX];
    char commit_path[LUAPORT_SAVE_PATH_MAX];
    /* Build paths manually to accept the reserved `_selftest` label. */
    {
        u32 n = 0;
        if (!sa_app(final_path, &n, sizeof(final_path), LUAPORT_SAVE_ROOT_DIR "/") ||
            !sa_app(final_path, &n, sizeof(final_path), forced_system) ||
            !sa_app(final_path, &n, sizeof(final_path), "/") ||
            !sa_app(final_path, &n, sizeof(final_path), game_id) ||
            !sa_app(final_path, &n, sizeof(final_path), "/") ||
            !sa_app(final_path, &n, sizeof(final_path), name)) return (out->overall_status = LPS_ERR_INPUT);
        final_path[n] = 0;
        u32 k = 0;
        if (!sa_app(backup_path, &k, sizeof(backup_path), final_path) ||
            !sa_app(backup_path, &k, sizeof(backup_path), LUAPORT_SAVE_BACKUP_SUFFIX))
            return (out->overall_status = LPS_ERR_INPUT);
        backup_path[k] = 0;
        u32 c = 0;
        if (!sa_app(commit_path, &c, sizeof(commit_path), final_path) ||
            !sa_app(commit_path, &c, sizeof(commit_path), LUAPORT_SAVE_COMMIT_SUFFIX))
            return (out->overall_status = LPS_ERR_INPUT);
        commit_path[c] = 0;
    }
    /* Record final path early so a failure before any scenario still
     * reports where the pipeline would have operated. */
    for (u32 i = 0; i < LUAPORT_SAVE_PATH_MAX && final_path[i]; i++) out->final_path[i] = final_path[i];
    out->final_path[LUAPORT_SAVE_PATH_MAX - 1] = 0;

    /* Pre-create the disposable dirs via a dummy save_mkdirs_for(_selftest). */
    if (!save_mkdirs_for(G, forced_system, game_id)) return (out->overall_status = LPS_ERR_MKDIR);

    /* Shared stack buffers for the two generations. 1 KiB total. */
    unsigned char vA[512];
    unsigned char vB[512];
    luaport_save_result_t rw;

    for (u32 s = 0; s < LUAPORT_SAVE_RECOVERY_SCENARIOS; s++) {
        /* Deterministic per-scenario patterns. */
        u64 sa = nonce ^ (0xAAAAULL + ((u64)s << 12));
        u64 sb = nonce ^ (0xBBBBULL + ((u64)s << 12));
        for (u32 i = 0; i < BLOB; i++) {
            sa = sa * 6364136223846793005ULL + 1442695040888963407ULL;
            sb = sb * 6364136223846793005ULL + 1442695040888963407ULL;
            vA[i] = (unsigned char)(sa >> 56);
            vB[i] = (unsigned char)(sb >> 56);
        }
        u32 exp = 0x811C9DC5u;
        for (u32 i = 0; i < BLOB; i++) exp = (exp ^ (u32)vA[i]) * 0x01000193u;
        out->scenario_expected_fnv[s] = exp;

        /* Clean any leftover disposable state. */
        NC(G, SAv.unlink, (u64)commit_path, 0, 0, 0, 0, 0);
        NC(G, SAv.unlink, (u64)backup_path, 0, 0, 0, 0, 0);
        NC(G, SAv.unlink, (u64)final_path,  0, 0, 0, 0, 0);

        /* Build gen A (vA) then gen B (vB). After both writes: final=vB,
         * .bak=vA (the LAST VERIFIED generation we need to restore to). */
        int wa = save_write_raw(G, D, forced_system, game_id, name,
                                 vA, BLOB, scratch, scratch_bytes,
                                 nonce ^ 0xA00ULL ^ ((u64)s << 8), &rw);
        if (wa != LPS_OK) { out->scenario_status[s] = wa; continue; }
        int wb = save_write_raw(G, D, forced_system, game_id, name,
                                 vB, BLOB, scratch, scratch_bytes,
                                 nonce ^ 0xB00ULL ^ ((u64)s << 8), &rw);
        if (wb != LPS_OK) { out->scenario_status[s] = wb; continue; }

        /* Simulate the per-scenario interrupted-commit state. */
        switch (s) {
        case 0u: /* R1: missing .ok */
            NC(G, SAv.unlink, (u64)commit_path, 0, 0, 0, 0, 0);
            break;
        case 1u: /* R2: corrupt .ok magic */
            srecv_force_write_bad_commit(G, commit_path, BLOB);
            break;
        case 2u: /* R3: corrupt final body (byte flip at offset 7, size preserved) */
            srecv_flip_byte_in_final(G, final_path, 7u);
            break;
        case 3u: /* R4: missing final (unlink old final, new final never committed) */
            NC(G, SAv.unlink, (u64)final_path, 0, 0, 0, 0, 0);
            break;
        }

        /* Invoke the UNIVERSAL recovery entry. */
        luaport_save_result_t rr;
        int rc = save_recover_raw(G, D, forced_system, game_id, name,
                                   scratch, scratch_bytes, &rr);
        out->scenario_status[s] = rc;
        if (rc != LPS_OK) continue;

        /* Measure the restored final. */
        u32 got_size = 0, got_fnv = 0;
        if (srecv_measure_final(G, final_path, scratch, scratch_bytes, BLOB,
                                 &got_size, &got_fnv) != 0) {
            out->scenario_status[s] = LPS_ERR_READ_SHORT;
            continue;
        }
        out->scenario_restored_size[s] = got_size;
        out->scenario_restored_fnv [s] = got_fnv;
        if (got_size != BLOB || got_fnv != exp) {
            out->scenario_status[s] = LPS_ERR_FINAL_VERIFY;
            continue;
        }

        /* Deep-verify the new .ok sentinel. */
        int v = save_verify_commit(G, final_path, commit_path, scratch, scratch_bytes);
        out->scenario_verify_outcome[s] = v;
        if (v != LPS_COMMIT_VERIFY_OK) {
            out->scenario_status[s] = LPS_ERR_FINAL_VERIFY;
            continue;
        }

        /* Idempotency: a second recover() MUST be a no-op. */
        luaport_save_result_t rr2;
        int rc2 = save_recover_raw(G, D, forced_system, game_id, name,
                                    scratch, scratch_bytes, &rr2);
        if (rc2 == LPS_OK &&
            rr2.recovered_from_backup == 0 &&
            rr2.prior_bak_retired     == 0) {
            out->scenario_idempotent[s] = 1;
        } else {
            out->scenario_status[s] = (rc2 == LPS_OK) ? LPS_ERR_RECOVERY_FAILED : rc2;
            continue;
        }

        out->scenarios_pass++;
    }
    out->scenarios_run = LUAPORT_SAVE_RECOVERY_SCENARIOS;

    /* Cleanup: unlink anything the scenarios left; final MUST be present
     * (recovery produced it). .bak and .ok may or may not be present
     * depending on which arm fired and whether the last scenario left
     * them. Any missing file is fine; only a non-missing unlink refusal
     * is a cleanup failure. We only treat the final file's unlink as
     * authoritative (everything else is best-effort hygiene). */
    s32 u_fin = (s32)NC(G, SAv.unlink, (u64)final_path,  0, 0, 0, 0, 0);
    (void)NC(G, SAv.unlink, (u64)backup_path, 0, 0, 0, 0, 0);
    (void)NC(G, SAv.unlink, (u64)commit_path, 0, 0, 0, 0, 0);
    out->cleanup_status = (u_fin < 0) ? LPS_ERR_CLEANUP_STAGING : 0;

    /* rmdir disposable dirs (benign no-op when rmdir unresolved). */
    if (out->cleanup_status == 0) {
        char game_dir[LUAPORT_SAVE_PATH_MAX];
        u32 fp_len = 0;
        for (const char *p = final_path; *p && fp_len + 1 < sizeof(game_dir); p++)
            { game_dir[fp_len++] = *p; }
        game_dir[fp_len] = 0;
        s32 cut = -1;
        for (s32 i = (s32)fp_len - 1; i >= 0; i--) {
            if (game_dir[i] == '/') { cut = i; break; }
        }
        if (cut > 0) {
            game_dir[cut] = 0;
            if (luaport_save_rmdir_empty(G, D, game_dir)) {
                for (s32 i = cut - 1; i >= 0; i--) {
                    if (game_dir[i] == '/') {
                        game_dir[i] = 0;
                        if (i > 0) luaport_save_rmdir_empty(G, D, game_dir);
                        break;
                    }
                }
            }
        }
    }

    /* Overall status: LPS_OK iff every scenario passed. */
    if (out->scenarios_pass == LUAPORT_SAVE_RECOVERY_SCENARIOS && out->cleanup_status == 0) {
        out->overall_status = LPS_OK;
    } else {
        /* First non-OK scenario_status becomes overall; otherwise cleanup. */
        int st = LPS_OK;
        for (u32 i = 0; i < LUAPORT_SAVE_RECOVERY_SCENARIOS; i++) {
            if (out->scenario_status[i] != LPS_OK) { st = out->scenario_status[i]; break; }
        }
        if (st == LPS_OK) st = out->cleanup_status;
        out->overall_status = (st == LPS_OK) ? LPS_OK : st;
    }
    return out->overall_status;
}

/* --------- PHASE 2: disposable pair-aware mirror selftest ----------- *
 *
 * See save_storage.h for the full seven-scenario contract. Everything
 * here runs under /luaport_usb/saves/_mirror_selftest/<gid>/battery.{sav,hdr}
 * and NEVER touches /savedata0 or /luaport_usb/saves/gba/*. */

/* Open path RO, lseek END to size, read + fold FNV, close. Returns the
 * byte count (>= 0) on success, -1 on refusal. */
LP_R2_STRIP
static s64 smir_measure_fnv(void *G, const char *path,
                            unsigned char *scratch, u32 scratch_bytes,
                            u32 *out_fnv)
{
    *out_fnv = 0;
    s32 fd = (s32)NC(G, SAv.open, (u64)path, (u64)LP_S_O_RDONLY, 0, 0, 0, 0);
    if (fd < 0) return -1;
    s64 sz = (s64)NC(G, SAv.seek, (u64)fd, 0, (u64)LP_S_SEEK_END, 0, 0, 0);
    if (sz < 0) { NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0); return -1; }
    if (NC(G, SAv.seek, (u64)fd, 0, (u64)LP_S_SEEK_SET, 0, 0, 0) != 0) {
        NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0);
        return -1;
    }
    u32 fnv = 0x811C9DC5u;
    s64 off = 0;
    while (off < sz) {
        u64 want = (u64)(sz - off);
        if (want > (u64)scratch_bytes) want = scratch_bytes;
        s64 nr = (s64)NC(G, SAv.read, (u64)fd, (u64)scratch, want, 0, 0, 0);
        if (nr != (s64)want) { NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0); return -1; }
        for (u32 i = 0; i < (u32)nr; i++) fnv = (fnv ^ (u32)scratch[i]) * 0x01000193u;
        off += nr;
    }
    NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0);
    *out_fnv = fnv;
    return sz;
}

/* SPACE_R1: in a production build (STRIP_INACTIVE_SELFTESTS=1) with GBA_SAVE_MIRROR_SELFTEST off this self-test, whose only
   call site in main.c is compiled out by that flag, goes to a section the Makefile drops before the link. */
#if GUIREV2_STRIP_INACTIVE_SELFTESTS && !GUIREV2_GBA_SAVE_MIRROR_SELFTEST
__attribute__((section(".luaport_r1_strip")))
#endif
int luaport_save_selftest_mirror(void *G, void *D, u64 nonce,
                                 unsigned char *scratch, u32 scratch_bytes,
                                 luaport_save_mirror_selftest_t *out)
{
    if (!out) return LPS_ERR_INPUT;
    /* Zero result. */
    out->overall_status = LPS_ERR_INPUT;
    out->scenarios_run  = 0;
    out->scenarios_pass = 0;
    for (u32 i = 0; i < LUAPORT_SAVE_MIRROR_SCENARIOS; i++) out->scenario_status[i] = LPS_ERR_INPUT;
    out->vA_sav_bytes = 0; out->vA_sav_fnv32 = 0;
    out->vA_hdr_bytes = 0; out->vA_hdr_fnv32 = 0;
    out->vB_sav_bytes = 0; out->vB_sav_fnv32 = 0;
    out->vB_hdr_bytes = 0; out->vB_hdr_fnv32 = 0;
    out->read_sav_bytes = 0; out->read_sav_fnv32 = 0;
    out->read_hdr_bytes = 0; out->read_hdr_fnv32 = 0;
    out->pair_valid_s3  = 0;
    out->restored_sav_bytes = 0; out->restored_sav_fnv32 = 0;
    out->verify_sav_outcome = LPS_COMMIT_VERIFY_NONE;
    out->restored_hdr_bytes = 0; out->restored_hdr_fnv32 = 0;
    out->verify_hdr_outcome = LPS_COMMIT_VERIFY_NONE;
    out->idempotent_sav = 0; out->idempotent_hdr = 0;
    out->cleanup_status = 0;
    out->sav_path[0] = 0; out->hdr_path[0] = 0;

    if (!scratch || scratch_bytes < LUAPORT_SAVE_SCRATCH_MIN) return (out->overall_status = LPS_ERR_INPUT);
    if (!luaport_storage_usb_root()) return (out->overall_status = LPS_ERR_MOUNT);
    if (!save_resolve_api(G, D))      return (out->overall_status = LPS_ERR_SYSCALL);

    /* Disposable game_id derived from nonce. */
    char game_id[17];
    unsigned char seed[8];
    for (int i = 0; i < 8; i++) seed[i] = (unsigned char)(nonce >> (i * 8));
    if (!luaport_save_make_game_id(seed, 8, game_id)) return (out->overall_status = LPS_ERR_INPUT);

    const char *SYS = "_mirror_selftest";

    /* Build the two full paths for the diagnostic result + cleanup rmdir. */
    {
        u32 n = 0;
        if (!sa_app(out->sav_path, &n, sizeof(out->sav_path), LUAPORT_SAVE_ROOT_DIR "/") ||
            !sa_app(out->sav_path, &n, sizeof(out->sav_path), SYS) ||
            !sa_app(out->sav_path, &n, sizeof(out->sav_path), "/") ||
            !sa_app(out->sav_path, &n, sizeof(out->sav_path), game_id) ||
            !sa_app(out->sav_path, &n, sizeof(out->sav_path), "/") ||
            !sa_app(out->sav_path, &n, sizeof(out->sav_path), "battery.sav"))
            return (out->overall_status = LPS_ERR_INPUT);
        out->sav_path[n] = 0;
        u32 m = 0;
        if (!sa_app(out->hdr_path, &m, sizeof(out->hdr_path), LUAPORT_SAVE_ROOT_DIR "/") ||
            !sa_app(out->hdr_path, &m, sizeof(out->hdr_path), SYS) ||
            !sa_app(out->hdr_path, &m, sizeof(out->hdr_path), "/") ||
            !sa_app(out->hdr_path, &m, sizeof(out->hdr_path), game_id) ||
            !sa_app(out->hdr_path, &m, sizeof(out->hdr_path), "/") ||
            !sa_app(out->hdr_path, &m, sizeof(out->hdr_path), "battery.hdr"))
            return (out->overall_status = LPS_ERR_INPUT);
        out->hdr_path[m] = 0;
    }

    /* Deterministic disposable payloads. */
    const u32 SAV_LEN = 512u;
    const u32 HDR_LEN = 32u;
    unsigned char vA_sav[512], vA_hdr[32];
    unsigned char vB_sav[512], vB_hdr[32];
    {
        u64 a = nonce ^ 0xA000A000A000A000ULL;
        u64 b = nonce ^ 0xB111B111B111B111ULL;
        for (u32 i = 0; i < SAV_LEN; i++) {
            a = a * 6364136223846793005ULL + 1442695040888963407ULL;
            b = b * 6364136223846793005ULL + 1442695040888963407ULL;
            vA_sav[i] = (unsigned char)(a >> 56);
            vB_sav[i] = (unsigned char)(b >> 56);
        }
        /* hdr payload mimics the pinned 32-byte header shape: a magic
         * plus some bytes derived from the corresponding .sav. We only
         * need deterministic, verifiable bytes here. */
        vA_hdr[0] = 'L'; vA_hdr[1] = 'P'; vA_hdr[2] = 'M'; vA_hdr[3] = 'A';
        vB_hdr[0] = 'L'; vB_hdr[1] = 'P'; vB_hdr[2] = 'M'; vB_hdr[3] = 'B';
        for (u32 i = 4; i < HDR_LEN; i++) {
            a = a * 6364136223846793005ULL + 1442695040888963407ULL;
            b = b * 6364136223846793005ULL + 1442695040888963407ULL;
            vA_hdr[i] = (unsigned char)(a >> 56);
            vB_hdr[i] = (unsigned char)(b >> 56);
        }
    }
    /* Reference FNVs. */
    out->vA_sav_bytes = SAV_LEN;
    out->vA_sav_fnv32 = 0x811C9DC5u;
    for (u32 i = 0; i < SAV_LEN; i++) out->vA_sav_fnv32 = (out->vA_sav_fnv32 ^ (u32)vA_sav[i]) * 0x01000193u;
    out->vA_hdr_bytes = HDR_LEN;
    out->vA_hdr_fnv32 = 0x811C9DC5u;
    for (u32 i = 0; i < HDR_LEN; i++) out->vA_hdr_fnv32 = (out->vA_hdr_fnv32 ^ (u32)vA_hdr[i]) * 0x01000193u;
    out->vB_sav_bytes = SAV_LEN;
    out->vB_sav_fnv32 = 0x811C9DC5u;
    for (u32 i = 0; i < SAV_LEN; i++) out->vB_sav_fnv32 = (out->vB_sav_fnv32 ^ (u32)vB_sav[i]) * 0x01000193u;
    out->vB_hdr_bytes = HDR_LEN;
    out->vB_hdr_fnv32 = 0x811C9DC5u;
    for (u32 i = 0; i < HDR_LEN; i++) out->vB_hdr_fnv32 = (out->vB_hdr_fnv32 ^ (u32)vB_hdr[i]) * 0x01000193u;

    /* Pre-clean any leftover disposable state from a previous selftest
     * run (also any pair-write .staging / .bak / .ok sentinel residue). */
    {
        char p[LUAPORT_SAVE_PATH_MAX];
        /* Unlink final + .bak + .ok for both halves. */
        NC(G, SAv.unlink, (u64)out->sav_path, 0, 0, 0, 0, 0);
        NC(G, SAv.unlink, (u64)out->hdr_path, 0, 0, 0, 0, 0);
        u32 n;
        n = 0; sa_app(p, &n, sizeof(p), out->sav_path); sa_app(p, &n, sizeof(p), LUAPORT_SAVE_BACKUP_SUFFIX); p[n] = 0;
        NC(G, SAv.unlink, (u64)p, 0, 0, 0, 0, 0);
        n = 0; sa_app(p, &n, sizeof(p), out->sav_path); sa_app(p, &n, sizeof(p), LUAPORT_SAVE_COMMIT_SUFFIX); p[n] = 0;
        NC(G, SAv.unlink, (u64)p, 0, 0, 0, 0, 0);
        n = 0; sa_app(p, &n, sizeof(p), out->hdr_path); sa_app(p, &n, sizeof(p), LUAPORT_SAVE_BACKUP_SUFFIX); p[n] = 0;
        NC(G, SAv.unlink, (u64)p, 0, 0, 0, 0, 0);
        n = 0; sa_app(p, &n, sizeof(p), out->hdr_path); sa_app(p, &n, sizeof(p), LUAPORT_SAVE_COMMIT_SUFFIX); p[n] = 0;
        NC(G, SAv.unlink, (u64)p, 0, 0, 0, 0, 0);
    }

    luaport_save_result_t rw;

    /* ----- S1: write vA pair ----- */
    {
        int rc_sav = save_write_raw(G, D, SYS, game_id, "battery.sav",
                                     vA_sav, SAV_LEN, scratch, scratch_bytes,
                                     nonce ^ 0xA110ULL, &rw);
        int rc_hdr = save_write_raw(G, D, SYS, game_id, "battery.hdr",
                                     vA_hdr, HDR_LEN, scratch, scratch_bytes,
                                     nonce ^ 0xA220ULL, &rw);
        out->scenario_status[0] = (rc_sav == LPS_OK && rc_hdr == LPS_OK) ? LPS_OK
                                : (rc_sav != LPS_OK ? rc_sav : rc_hdr);
        if (out->scenario_status[0] == LPS_OK) out->scenarios_pass++;
    }

    /* ----- S2: write vB pair (rotation) ----- */
    if (out->scenario_status[0] == LPS_OK) {
        int rc_sav = save_write_raw(G, D, SYS, game_id, "battery.sav",
                                     vB_sav, SAV_LEN, scratch, scratch_bytes,
                                     nonce ^ 0xB110ULL, &rw);
        int rc_hdr = save_write_raw(G, D, SYS, game_id, "battery.hdr",
                                     vB_hdr, HDR_LEN, scratch, scratch_bytes,
                                     nonce ^ 0xB220ULL, &rw);
        out->scenario_status[1] = (rc_sav == LPS_OK && rc_hdr == LPS_OK) ? LPS_OK
                                : (rc_sav != LPS_OK ? rc_sav : rc_hdr);
        if (out->scenario_status[1] == LPS_OK) out->scenarios_pass++;
    }

    /* ----- S3: read back pair (final == vB) ----- */
    if (out->scenario_status[1] == LPS_OK) {
        s64 sz_sav = smir_measure_fnv(G, out->sav_path, scratch, scratch_bytes, &out->read_sav_fnv32);
        s64 sz_hdr = smir_measure_fnv(G, out->hdr_path, scratch, scratch_bytes, &out->read_hdr_fnv32);
        if (sz_sav == (s64)SAV_LEN) out->read_sav_bytes = (u32)sz_sav;
        if (sz_hdr == (s64)HDR_LEN) out->read_hdr_bytes = (u32)sz_hdr;
        int sav_eq = (out->read_sav_bytes == SAV_LEN && out->read_sav_fnv32 == out->vB_sav_fnv32);
        int hdr_eq = (out->read_hdr_bytes == HDR_LEN && out->read_hdr_fnv32 == out->vB_hdr_fnv32);
        out->pair_valid_s3    = (sav_eq && hdr_eq) ? 1 : 0;
        out->scenario_status[2] = out->pair_valid_s3 ? LPS_OK : LPS_ERR_FINAL_VERIFY;
        if (out->scenario_status[2] == LPS_OK) out->scenarios_pass++;
    }

    /* ----- S4: unlink sav's .ok, recover -> promote .bak.sav (vA) ----- */
    if (out->scenario_status[2] == LPS_OK) {
        char cp[LUAPORT_SAVE_PATH_MAX];
        u32 n = 0;
        if (sa_app(cp, &n, sizeof(cp), out->sav_path) &&
            sa_app(cp, &n, sizeof(cp), LUAPORT_SAVE_COMMIT_SUFFIX)) {
            cp[n] = 0;
            NC(G, SAv.unlink, (u64)cp, 0, 0, 0, 0, 0);
            luaport_save_result_t rr;
            int rc = save_recover_raw(G, D, SYS, game_id, "battery.sav",
                                       scratch, scratch_bytes, &rr);
            if (rc == LPS_OK && rr.recovered_from_backup == 1) {
                s64 sz = smir_measure_fnv(G, out->sav_path, scratch, scratch_bytes, &out->restored_sav_fnv32);
                if (sz == (s64)SAV_LEN) out->restored_sav_bytes = (u32)sz;
                int v = save_verify_commit(G, out->sav_path, cp, scratch, scratch_bytes);
                out->verify_sav_outcome = v;
                int eq = (out->restored_sav_bytes == SAV_LEN &&
                          out->restored_sav_fnv32 == out->vA_sav_fnv32 &&
                          v == LPS_COMMIT_VERIFY_OK);
                out->scenario_status[3] = eq ? LPS_OK : LPS_ERR_FINAL_VERIFY;
            } else {
                out->scenario_status[3] = (rc == LPS_OK) ? LPS_ERR_RECOVERY_FAILED : rc;
            }
        }
        if (out->scenario_status[3] == LPS_OK) out->scenarios_pass++;
    }

    /* ----- S5: unlink hdr's .ok, recover -> promote .bak.hdr (vA) ----- */
    if (out->scenario_status[3] == LPS_OK) {
        char cp[LUAPORT_SAVE_PATH_MAX];
        u32 n = 0;
        if (sa_app(cp, &n, sizeof(cp), out->hdr_path) &&
            sa_app(cp, &n, sizeof(cp), LUAPORT_SAVE_COMMIT_SUFFIX)) {
            cp[n] = 0;
            NC(G, SAv.unlink, (u64)cp, 0, 0, 0, 0, 0);
            luaport_save_result_t rr;
            int rc = save_recover_raw(G, D, SYS, game_id, "battery.hdr",
                                       scratch, scratch_bytes, &rr);
            if (rc == LPS_OK && rr.recovered_from_backup == 1) {
                s64 sz = smir_measure_fnv(G, out->hdr_path, scratch, scratch_bytes, &out->restored_hdr_fnv32);
                if (sz == (s64)HDR_LEN) out->restored_hdr_bytes = (u32)sz;
                int v = save_verify_commit(G, out->hdr_path, cp, scratch, scratch_bytes);
                out->verify_hdr_outcome = v;
                int eq = (out->restored_hdr_bytes == HDR_LEN &&
                          out->restored_hdr_fnv32 == out->vA_hdr_fnv32 &&
                          v == LPS_COMMIT_VERIFY_OK);
                out->scenario_status[4] = eq ? LPS_OK : LPS_ERR_FINAL_VERIFY;
            } else {
                out->scenario_status[4] = (rc == LPS_OK) ? LPS_ERR_RECOVERY_FAILED : rc;
            }
        }
        if (out->scenario_status[4] == LPS_OK) out->scenarios_pass++;
    }

    /* ----- S6: idempotency (second recover() on each half) ----- */
    if (out->scenario_status[4] == LPS_OK) {
        luaport_save_result_t rr1, rr2;
        int rc1 = save_recover_raw(G, D, SYS, game_id, "battery.sav",
                                    scratch, scratch_bytes, &rr1);
        int rc2 = save_recover_raw(G, D, SYS, game_id, "battery.hdr",
                                    scratch, scratch_bytes, &rr2);
        out->idempotent_sav = (rc1 == LPS_OK &&
                               rr1.recovered_from_backup == 0 &&
                               rr1.prior_bak_retired     == 0) ? 1 : 0;
        out->idempotent_hdr = (rc2 == LPS_OK &&
                               rr2.recovered_from_backup == 0 &&
                               rr2.prior_bak_retired     == 0) ? 1 : 0;
        out->scenario_status[5] = (out->idempotent_sav && out->idempotent_hdr) ? LPS_OK : LPS_ERR_RECOVERY_FAILED;
        if (out->scenario_status[5] == LPS_OK) out->scenarios_pass++;
    }

    /* ----- S7: cleanup (unlink both finals + .bak + .ok, rmdir disposable dirs) ----- */
    {
        char p[LUAPORT_SAVE_PATH_MAX];
        /* final.sav */
        s32 u1 = (s32)NC(G, SAv.unlink, (u64)out->sav_path, 0, 0, 0, 0, 0);
        /* final.hdr */
        s32 u2 = (s32)NC(G, SAv.unlink, (u64)out->hdr_path, 0, 0, 0, 0, 0);
        /* sav.bak + sav.ok + hdr.bak + hdr.ok (best-effort; absence is fine) */
        u32 n;
        n = 0; sa_app(p, &n, sizeof(p), out->sav_path); sa_app(p, &n, sizeof(p), LUAPORT_SAVE_BACKUP_SUFFIX); p[n] = 0;
        NC(G, SAv.unlink, (u64)p, 0, 0, 0, 0, 0);
        n = 0; sa_app(p, &n, sizeof(p), out->sav_path); sa_app(p, &n, sizeof(p), LUAPORT_SAVE_COMMIT_SUFFIX); p[n] = 0;
        NC(G, SAv.unlink, (u64)p, 0, 0, 0, 0, 0);
        n = 0; sa_app(p, &n, sizeof(p), out->hdr_path); sa_app(p, &n, sizeof(p), LUAPORT_SAVE_BACKUP_SUFFIX); p[n] = 0;
        NC(G, SAv.unlink, (u64)p, 0, 0, 0, 0, 0);
        n = 0; sa_app(p, &n, sizeof(p), out->hdr_path); sa_app(p, &n, sizeof(p), LUAPORT_SAVE_COMMIT_SUFFIX); p[n] = 0;
        NC(G, SAv.unlink, (u64)p, 0, 0, 0, 0, 0);
        /* Final-path unlinks are authoritative: either should have
         * succeeded (both final files existed post-recovery). */
        if (u1 < 0 || u2 < 0) out->cleanup_status = LPS_ERR_CLEANUP_STAGING;

        /* rmdir disposable dirs. Build the game_id dir from the sav_path
         * (trim trailing "/battery.sav"), then the _mirror_selftest
         * parent dir. Both prefix-checked via luaport_save_rmdir_empty. */
        if (out->cleanup_status == 0) {
            char dir[LUAPORT_SAVE_PATH_MAX];
            u32 dn = 0;
            for (const char *q = out->sav_path; *q && dn + 1 < sizeof(dir); q++) dir[dn++] = *q;
            dir[dn] = 0;
            s32 cut = -1;
            for (s32 i = (s32)dn - 1; i >= 0; i--) if (dir[i] == '/') { cut = i; break; }
            if (cut > 0) {
                dir[cut] = 0;
                if (luaport_save_rmdir_empty(G, D, dir)) {
                    for (s32 i = cut - 1; i >= 0; i--) {
                        if (dir[i] == '/') {
                            dir[i] = 0;
                            if (i > 0) luaport_save_rmdir_empty(G, D, dir);
                            break;
                        }
                    }
                }
            }
        }
        out->scenario_status[6] = (out->cleanup_status == 0) ? LPS_OK : out->cleanup_status;
        if (out->scenario_status[6] == LPS_OK) out->scenarios_pass++;
    }
    out->scenarios_run = LUAPORT_SAVE_MIRROR_SCENARIOS;

    /* Overall rollup. */
    if (out->scenarios_pass == LUAPORT_SAVE_MIRROR_SCENARIOS) {
        out->overall_status = LPS_OK;
    } else {
        int st = LPS_OK;
        for (u32 i = 0; i < LUAPORT_SAVE_MIRROR_SCENARIOS; i++) {
            if (out->scenario_status[i] != LPS_OK) { st = out->scenario_status[i]; break; }
        }
        out->overall_status = (st == LPS_OK) ? LPS_OK : st;
    }
    return out->overall_status;
}

/* SPACE_R1: in a production build (STRIP_INACTIVE_SELFTESTS=1) with USB_SAVES_SELFTEST off this self-test, whose only
   call site in main.c is compiled out by that flag, goes to a section the Makefile drops before the link. */
#if GUIREV2_STRIP_INACTIVE_SELFTESTS && !GUIREV2_USB_SAVES_SELFTEST
__attribute__((section(".luaport_r1_strip")))
#endif
int luaport_save_selftest(void *G, void *D, u64 nonce,
                          unsigned char *scratch, u32 scratch_bytes,
                          luaport_save_result_t *out)
{
    if (!out) return LPS_ERR_INPUT;
    out->status = LPS_ERR_INPUT;
    out->committed_bytes = 0; out->verified_fnv32 = 0;
    out->backup_created = 0; out->previous_final_existed = 0;
    out->recovered_from_backup = 0; out->prior_bak_retired = 0;
    out->cycles_written = 0;
    out->cleanup_status  = 0;
    out->final_path[0] = 0; out->backup_path[0] = 0; out->staging_path[0] = 0;
    if (!scratch || scratch_bytes < LUAPORT_SAVE_SCRATCH_MIN) return (out->status = LPS_ERR_INPUT);

    /* Disposable identity derived from the nonce -- NEVER a real game. */
    char game_id[17];
    unsigned char seed[8];
    for (int i = 0; i < 8; i++) seed[i] = (unsigned char)(nonce >> (i * 8));
    if (!luaport_save_make_game_id(seed, 8, game_id)) return (out->status = LPS_ERR_INPUT);

    /* 4 KiB base pattern. Deterministic per nonce. */
    unsigned char pat[LUAPORT_SAVE_SCRATCH_MIN];
    pat[0] = 'L'; pat[1] = 'P'; pat[2] = 'S'; pat[3] = 'T';
    for (u32 i = 4; i < sizeof(pat); i++) {
        u64 x = ((u64)nonce + (u64)i) * 6364136223846793005ULL + 1442695040888963407ULL;
        pat[i] = (unsigned char)(x >> 56);
    }

    /* STAGE2: run N cycles at the SAME disposable path so the repeated-
     * save pipeline is actually exercised. Cycle 1 writes fresh; cycle
     * 2 exercises `previous_final_existed && .bak missing` -> create
     * .bak from cycle 1's final; cycle 3 exercises the pre-flight
     * `prior_bak_retired` branch: final (cycle 2) + stale .bak (cycle 1
     * via cycle 2's rotation) -> retire stale .bak, create new .bak from
     * cycle 2's final. Cycle N must NEVER refuse with the STAGE1-era
     * LPS_ERR_BACKUP_EXISTS code -- that is the behavioral fix this REV
     * delivers. */
    unsigned char cycle_pat[LUAPORT_SAVE_SCRATCH_MIN];
    for (u32 cycle = 0; cycle < 3u; cycle++) {
        for (u32 i = 0; i < sizeof(pat); i++)
            cycle_pat[i] = (unsigned char)(pat[i] ^ ((unsigned char)(cycle + 1) * 0x5Au));
        int wrc = save_write_raw(G, D, "_selftest", game_id, "disposable.bin",
                                  cycle_pat, sizeof(cycle_pat),
                                  scratch, scratch_bytes,
                                  nonce ^ ((u64)(cycle + 1) << 32),
                                  out);
        if (wrc != LPS_OK) return wrc;
        out->cycles_written = cycle + 1;
    }

    /* Readback the committed final after the last cycle and byte-
     * compare against that cycle's pattern (cycle_pat currently holds
     * cycle 3's bytes). */
    s32 fd = (s32)NC(G, SAv.open, (u64)out->final_path, (u64)LP_S_O_RDONLY, 0, 0, 0, 0);
    if (fd < 0) return (out->status = LPS_ERR_NOT_FOUND);
    u32 off = 0; int rb_bad = 0;
    while (off < sizeof(cycle_pat)) {
        u32 want = sizeof(cycle_pat) - off;
        if (want > scratch_bytes) want = scratch_bytes;
        s64 nr = (s64)NC(G, SAv.read, (u64)fd, (u64)scratch, (u64)want, 0, 0, 0);
        if (nr != (s64)want) { rb_bad = 1; break; }
        for (u32 i = 0; i < want; i++) if (scratch[i] != cycle_pat[off + i]) { rb_bad = 1; break; }
        if (rb_bad) break;
        off += want;
    }
    NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0);
    if (rb_bad) return (out->status = LPS_ERR_READ_SHORT);

    /* Clean up: unlink the disposable file, any backup, AND the STAGE2
     * FIX1 commit sentinel. Directories remain; a future cleanup pass
     * or a filesystem rmdir call can remove them.
     *
     * cleanup_status mirrors each unlink: any failure is reported as
     * LPS_ERR_CLEANUP_STAGING. The verified write round-trip (final
     * already byte-compared equal to the pattern inside save_write_raw)
     * is NOT invalidated by cleanup failure -- status stays LPS_OK and
     * the paths in result point at the on-disk disposable files the
     * operator can inspect / remove manually. */
    char commit_path[LUAPORT_SAVE_PATH_MAX];
    {
        u32 cn = 0;
        if (!sa_app(commit_path, &cn, sizeof(commit_path), out->final_path) ||
            !sa_app(commit_path, &cn, sizeof(commit_path), LUAPORT_SAVE_COMMIT_SUFFIX)) {
            commit_path[0] = 0;
        } else {
            commit_path[cn] = 0;
        }
    }
    s32 urc_final  = (s32)NC(G, SAv.unlink, (u64)out->final_path, 0, 0, 0, 0, 0);
    s32 urc_commit = commit_path[0]
                        ? (s32)NC(G, SAv.unlink, (u64)commit_path, 0, 0, 0, 0, 0)
                        : 0;
    s32 urc_backup = 0;
    if (out->backup_created)
        urc_backup = (s32)NC(G, SAv.unlink, (u64)out->backup_path, 0, 0, 0, 0, 0);
    out->cleanup_status = (urc_final < 0 || urc_commit < 0 || urc_backup < 0)
                            ? LPS_ERR_CLEANUP_STAGING
                            : 0;

    /* STAGE2 FIX3: safe rmdir of the two selftest directories we just
     * emptied. The game_id dir is strictly disposable (per-boot nonce,
     * never shared with real system subtrees). The `_selftest` parent
     * dir is shared across runs but ONLY by other selftest runs: if
     * it's empty, nothing real depends on it. These calls use the
     * strict prefix-checked luaport_save_rmdir_empty; if rmdir is
     * unavailable in the resolved API they are benign no-ops. Any
     * refusal is NOT promoted to a cleanup failure -- the write
     * round-trip has already been reported committed, and leftover
     * empty dirs are a minor hygiene issue, not a correctness one. */
    if (out->cleanup_status == 0) {
        /* Build the selftest game_id dir path from the final_path by
         * trimming the trailing "/disposable.bin" basename. */
        char game_dir[LUAPORT_SAVE_PATH_MAX];
        u32 fp_len = 0;
        for (const char *p = out->final_path; *p && fp_len + 1 < sizeof(game_dir); p++)
            { game_dir[fp_len++] = *p; }
        game_dir[fp_len] = 0;
        /* strip last '/' segment */
        s32 cut = -1;
        for (s32 i = (s32)fp_len - 1; i >= 0; i--) {
            if (game_dir[i] == '/') { cut = i; break; }
        }
        if (cut > 0) {
            game_dir[cut] = 0;
            /* Try to rmdir the game_id dir. If it succeeds, try the
             * _selftest parent dir too. Both are refused if non-empty,
             * which keeps shared / concurrent runs safe. */
            if (luaport_save_rmdir_empty(G, D, game_dir)) {
                /* Trim one more segment for the _selftest parent. */
                for (s32 i = cut - 1; i >= 0; i--) {
                    if (game_dir[i] == '/') {
                        game_dir[i] = 0;
                        if (i > 0) {
                            /* Must still be under /luaport_usb/saves/<something>. */
                            luaport_save_rmdir_empty(G, D, game_dir);
                        }
                        break;
                    }
                }
            }
        }
    }
    return (out->status = LPS_OK);
}

/* --------- PHASE 3B1: reserved-label I/O ---------------------------- *
 *
 * See save_storage.h "PHASE 3B1: reserved-label I/O" for the contract.
 * These two functions widen save_write_raw's reserved-label pipeline
 * into the public API surface so the universal save_session_persist
 * service can write + read a bounded diagnostic side-file under the
 * reserved `_sessobs` label (never under real `gba`/`snes` systems).
 * No new filesystem code paths -- write is a thin wrapper around the
 * existing save_write_raw, read is a bounded RO open+seek+read that
 * mirrors luaport_save_read without the system validator.
 */
int luaport_save_write_reserved(void *G, void *D,
                                const char *forced_system,
                                const char *game_id, const char *name,
                                const unsigned char *data, u32 bytes,
                                unsigned char *scratch, u32 scratch_bytes,
                                u64 nonce,
                                luaport_save_result_t *out)
{
    return save_write_raw(G, D, forced_system, game_id, name,
                          data, bytes, scratch, scratch_bytes, nonce, out);
}

/* PHASE 3D0.5 FIX2: unlink all three generations of a reserved-label
 * record so a subsequent arm starts clean. Strict prefix check: the
 * forced_system MUST start with `_` (reserved-label convention). The
 * same strict game_id + name validators save_{write,read}_reserved use
 * are applied here. Paths that fail validation are REFUSED; the
 * function never emits an unlink outside
 * /luaport_usb/saves/_<label>/<game_id>/. */
int luaport_save_unlink_reserved(void *G, void *D,
                                 const char *forced_system,
                                 const char *game_id, const char *name)
{
    if (!forced_system || forced_system[0] != '_')  return LPS_ERR_INPUT;
    /* Validate the forced label's tail as a legal system identifier. */
    {
        const char *p = forced_system + 1;
        u32 n = 1;
        if (!*p) return LPS_ERR_INPUT;
        while (*p) {
            char c = *p++;
            if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))) return LPS_ERR_INPUT;
            n++;
        }
        if (n > LUAPORT_SAVE_SYSTEM_MAX) return LPS_ERR_INPUT;
    }
    if (!luaport_save_validate_game_id(game_id))    return LPS_ERR_INPUT;
    if (!luaport_save_validate_name(name))          return LPS_ERR_INPUT;
    if (!luaport_storage_usb_root())                return LPS_ERR_MOUNT;
    if (!save_resolve_api(G, D))                    return LPS_ERR_SYSCALL;

    char final_path [LUAPORT_SAVE_PATH_MAX];
    char commit_path[LUAPORT_SAVE_PATH_MAX];
    char backup_path[LUAPORT_SAVE_PATH_MAX];

    /* Build each path by hand -- the public builders call
     * luaport_save_validate_system which rejects a leading `_`. */
    u32 i;
    for (i = 0; i < sizeof(final_path); i++)  final_path[i]  = 0;
    for (i = 0; i < sizeof(commit_path); i++) commit_path[i] = 0;
    for (i = 0; i < sizeof(backup_path); i++) backup_path[i] = 0;

    u32 pos;
    /* final: /luaport_usb/saves/<forced_system>/<game_id>/<name> */
    pos = 0;
    if (!sa_app(final_path, &pos, sizeof(final_path), LUAPORT_SAVE_ROOT_DIR "/")) return LPS_ERR_INPUT;
    if (!sa_app(final_path, &pos, sizeof(final_path), forced_system))             return LPS_ERR_INPUT;
    if (!sa_app(final_path, &pos, sizeof(final_path), "/"))                        return LPS_ERR_INPUT;
    if (!sa_app(final_path, &pos, sizeof(final_path), game_id))                    return LPS_ERR_INPUT;
    if (!sa_app(final_path, &pos, sizeof(final_path), "/"))                        return LPS_ERR_INPUT;
    if (!sa_app(final_path, &pos, sizeof(final_path), name))                       return LPS_ERR_INPUT;

    /* commit: final + ".ok" */
    for (i = 0; i < pos; i++) commit_path[i] = final_path[i];
    { u32 p2 = pos;
      if (!sa_app(commit_path, &p2, sizeof(commit_path), LUAPORT_SAVE_COMMIT_SUFFIX)) return LPS_ERR_INPUT;
    }

    /* backup: final + ".bak" */
    for (i = 0; i < pos; i++) backup_path[i] = final_path[i];
    { u32 p2 = pos;
      if (!sa_app(backup_path, &p2, sizeof(backup_path), LUAPORT_SAVE_BACKUP_SUFFIX)) return LPS_ERR_INPUT;
    }

    /* Unlink each. ENOENT (POSIX -2, BSD errno 2) is reported by the
     * kernel wrapper as a negative rc, so we treat ANY "the file is
     * not there" outcome as success for that generation. The
     * save_path_exists probe below distinguishes "unlinked away" from
     * "unlink refused for a real reason" after the fact. */
    (void)NC(G, SAv.unlink, (u64)commit_path, 0, 0, 0, 0, 0);
    (void)NC(G, SAv.unlink, (u64)final_path,  0, 0, 0, 0, 0);
    (void)NC(G, SAv.unlink, (u64)backup_path, 0, 0, 0, 0, 0);

    /* Post-unlink probe: if any of the three paths still exists, the
     * unlink refused for a non-ENOENT reason. Return INPUT so the
     * caller can refuse to arm. */
    if (save_path_exists(G, final_path)  ||
        save_path_exists(G, commit_path) ||
        save_path_exists(G, backup_path)) {
        return LPS_ERR_INPUT;
    }
    return LPS_OK;
}

int luaport_save_read_reserved(void *G, void *D,
                               const char *forced_system,
                               const char *game_id, const char *name,
                               unsigned char *out, u32 cap, u32 *out_bytes)
{
    if (!out || !out_bytes || cap == 0) return LPS_ERR_INPUT;
    *out_bytes = 0;
    if (!forced_system || !*forced_system)          return LPS_ERR_INPUT;
    if (!luaport_save_validate_game_id(game_id))    return LPS_ERR_INPUT;
    if (!luaport_save_validate_name(name))          return LPS_ERR_INPUT;
    if (!luaport_storage_usb_root())                return LPS_ERR_MOUNT;
    if (!save_resolve_api(G, D))                     return LPS_ERR_SYSCALL;

    /* Build /luaport_usb/saves/<forced_system>/<game_id>/<name> manually
     * so the strict system validator is bypassed -- same construction
     * save_write_raw uses. */
    char final_path[LUAPORT_SAVE_PATH_MAX];
    u32 n = 0;
    if (!sa_app(final_path, &n, sizeof(final_path), LUAPORT_SAVE_ROOT_DIR "/")) return LPS_ERR_INPUT;
    if (!sa_app(final_path, &n, sizeof(final_path), forced_system))             return LPS_ERR_INPUT;
    if (!sa_app(final_path, &n, sizeof(final_path), "/"))                        return LPS_ERR_INPUT;
    if (!sa_app(final_path, &n, sizeof(final_path), game_id))                    return LPS_ERR_INPUT;
    if (!sa_app(final_path, &n, sizeof(final_path), "/"))                        return LPS_ERR_INPUT;
    if (!sa_app(final_path, &n, sizeof(final_path), name))                       return LPS_ERR_INPUT;
    final_path[n] = 0;

    s32 fd = (s32)NC(G, SAv.open, (u64)final_path, (u64)LP_S_O_RDONLY, 0, 0, 0, 0);
    if (fd < 0) return LPS_ERR_NOT_FOUND;
    s64 sz = (s64)NC(G, SAv.seek, (u64)fd, 0, (u64)LP_S_SEEK_END, 0, 0, 0);
    if (sz < 0) { NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0); return LPS_ERR_NOT_FOUND; }
    if ((u64)sz > (u64)cap) { NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0); return LPS_ERR_OVERFLOW; }
    if (NC(G, SAv.seek, (u64)fd, 0, (u64)LP_S_SEEK_SET, 0, 0, 0) != 0) {
        NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0);
        return LPS_ERR_NOT_FOUND;
    }
    u32 off = 0;
    while (off < (u32)sz) {
        u32 want = (u32)sz - off;
        s64 nr = (s64)NC(G, SAv.read, (u64)fd, (u64)(out + off), (u64)want, 0, 0, 0);
        if (nr <= 0) { NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0); return LPS_ERR_READ_SHORT; }
        off += (u32)nr;
    }
    NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0);
    *out_bytes = (u32)sz;
    return LPS_OK;
}

/* =====================================================================
 * PHASE 3D1 PREREQUISITE: bounded canonical-dir listing + exclusive mkdir
 * ===================================================================== */

/* FreeBSD dirent layout (same one library.c/getdents walker uses). */
typedef struct {
    u32 d_fileno;
    u16 d_reclen;
    u8  d_type;
    u8  d_namlen;
    char d_name[256];
} lp_dirent_t;

#define LP_S_O_DIRECTORY 0x20000

/* Lazy resolver for sceKernelGetdents (with "getdents" fallback) alongside
 * the save_storage syscall table. Independent cache so this path stays
 * optional -- a build without the readdir primitive does not fail at
 * load. Returns 1 if a getdents symbol resolved. */
static void *SAv_getdents = 0;
static int   SAv_getdents_tried = 0;

static int save_resolve_getdents(void *G, void *D)
{
    if (SAv_getdents) return 1;
    if (SAv_getdents_tried) return SAv_getdents ? 1 : 0;
    SAv_getdents_tried = 1;
    SAv_getdents = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelGetdents");
    if (!SAv_getdents)
        SAv_getdents = resolve_sym(G, D, LIBKERNEL_HANDLE, "getdents");
    return SAv_getdents ? 1 : 0;
}

static int lp_name_matches(const char *name, const char *want)
{
    const char *a = name, *b = want;
    while (*a && *b) {
        if (*a != *b) return 0;
        a++; b++;
    }
    return (*a == 0 && *b == 0);
}

static int lp_name_matches_bak(const char *name, const char *want)
{
    /* Match: name == want + ".bak" (byte-exact). */
    const char *a = name, *b = want;
    while (*b) {
        if (*a != *b) return 0;
        if (!*a) return 0;
        a++; b++;
    }
    return (a[0] == '.' && a[1] == 'b' && a[2] == 'a' && a[3] == 'k' && a[4] == 0);
}

int luaport_save_dir_list_canonical(void *G, void *D,
                                    const char *system, const char *game_id,
                                    const char *sav_name,
                                    const char *hdr_name,
                                    const char *manifest_name,
                                    unsigned char *scratch, u32 scratch_bytes,
                                    luaport_save_dir_list_t *out)
{
    if (!out) return LPS_ERR_INPUT;
    /* zero-out the result struct. */
    {
        unsigned char *p = (unsigned char *)out;
        for (u32 i = 0; i < sizeof(*out); i++) p[i] = 0;
    }
    out->rc = LPS_ERR_INPUT;

    if (!system || !*system)                    return (out->rc = LPS_ERR_INPUT);
    if (!luaport_save_validate_game_id(game_id))return (out->rc = LPS_ERR_INPUT);
    if (!sav_name || !hdr_name || !manifest_name) return (out->rc = LPS_ERR_INPUT);
    if (!scratch || scratch_bytes < LUAPORT_SAVE_SCRATCH_MIN) return (out->rc = LPS_ERR_INPUT);
    if (!luaport_storage_usb_root())            return (out->rc = LPS_ERR_MOUNT);
    if (!save_resolve_api(G, D))                 return (out->rc = LPS_ERR_SYSCALL);

    /* Build dest dir manually so a reserved label (leading underscore)
     * is allowed. The strict game_id validator already ran above. */
    u32 n = 0;
    if (!sa_app(out->dir_path, &n, sizeof(out->dir_path), LUAPORT_SAVE_ROOT_DIR "/")) return (out->rc = LPS_ERR_INPUT);
    if (!sa_app(out->dir_path, &n, sizeof(out->dir_path), system))                   return (out->rc = LPS_ERR_INPUT);
    if (!sa_app(out->dir_path, &n, sizeof(out->dir_path), "/"))                       return (out->rc = LPS_ERR_INPUT);
    if (!sa_app(out->dir_path, &n, sizeof(out->dir_path), game_id))                   return (out->rc = LPS_ERR_INPUT);
    out->dir_path[n] = 0;

    /* Open O_RDONLY|O_DIRECTORY. On ENOENT -> DIR_ABSENT (not an error).
     * On ENOTDIR -> NON_DIRECTORY. On other failures -> DIR_IO_ERROR. */
    s32 fd = (s32)NC(G, SAv.open, (u64)out->dir_path,
                     (u64)(LP_S_O_RDONLY | LP_S_O_DIRECTORY), 0, 0, 0, 0);
    if (fd < 0) {
        /* Probe non-directory presence via O_RDONLY (no O_DIRECTORY). */
        s32 fd2 = (s32)NC(G, SAv.open, (u64)out->dir_path, (u64)LP_S_O_RDONLY, 0, 0, 0, 0);
        if (fd2 >= 0) {
            NC(G, SAv.close, (u64)fd2, 0, 0, 0, 0, 0);
            out->flags |= LPDL_FLAG_NON_DIRECTORY;
            out->rc = LPS_OK;
            return out->rc;
        }
        out->flags |= LPDL_FLAG_DIR_ABSENT;
        out->rc = LPS_OK;
        return out->rc;
    }

    if (!save_resolve_getdents(G, D)) {
        NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0);
        out->flags |= LPDL_FLAG_READDIR_UNAVAIL;
        out->rc = LPS_OK;
        return out->rc;
    }

    int saw_any = 0;
    for (;;) {
        s64 nread = (s64)NC(G, SAv_getdents, (u64)fd, (u64)scratch, (u64)scratch_bytes, 0, 0, 0);
        out->getdents_calls++;
        out->last_getdents_rc = (s32)nread;
        if (nread == 0) break;     /* end of directory */
        if (nread < 0) {
            NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0);
            out->flags |= LPDL_FLAG_DIR_IO_ERROR;
            out->rc = LPS_OK;
            return out->rc;
        }
        u32 off = 0;
        while (off + sizeof(u32) + sizeof(u16) <= (u32)nread) {
            lp_dirent_t *de = (lp_dirent_t *)(scratch + off);
            if (de->d_reclen == 0 || de->d_reclen > (u32)nread - off) break;
            const char *nm = de->d_name;
            u8 nl = de->d_namlen;
            /* skip "." / ".." */
            if (!(nl == 1 && nm[0] == '.') &&
                !(nl == 2 && nm[0] == '.' && nm[1] == '.')) {
                saw_any = 1;
                out->entry_count++;
                if (lp_name_matches(nm, sav_name)) {
                    out->flags |= LPDL_FLAG_HAS_SAV;
                    out->canonical_count++;
                } else if (lp_name_matches(nm, hdr_name)) {
                    out->flags |= LPDL_FLAG_HAS_HDR;
                    out->canonical_count++;
                } else if (lp_name_matches(nm, manifest_name)) {
                    out->flags |= LPDL_FLAG_HAS_MANIFEST;
                    out->canonical_count++;
                } else if (lp_name_matches_bak(nm, sav_name)) {
                    out->flags |= LPDL_FLAG_HAS_SAV_BAK;
                    out->backup_count++;
                } else if (lp_name_matches_bak(nm, hdr_name)) {
                    out->flags |= LPDL_FLAG_HAS_HDR_BAK;
                    out->backup_count++;
                } else if (lp_name_matches_bak(nm, manifest_name)) {
                    out->flags |= LPDL_FLAG_HAS_MANIFEST_BAK;
                    out->backup_count++;
                } else {
                    out->flags |= LPDL_FLAG_HAS_STRAY;
                    out->stray_count++;
                }
            }
            off += de->d_reclen;
        }
    }
    NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0);
    if (!saw_any) out->flags |= LPDL_FLAG_DIR_EMPTY;
    out->rc = LPS_OK;
    return out->rc;
}

int luaport_save_mkdir_exclusive_dir(void *G, void *D,
                                     const char *system, const char *game_id)
{
    if (!system || !*system)                    return LPS_ERR_INPUT;
    if (!luaport_save_validate_game_id(game_id))return LPS_ERR_INPUT;
    if (!luaport_storage_usb_root())            return LPS_ERR_MOUNT;
    if (!save_resolve_api(G, D))                 return LPS_ERR_SYSCALL;

    /* Verify both ancestors exist first (we deliberately do NOT create
     * them here; writer requires an already-initialised save subtree). */
    char root[LUAPORT_SAVE_PATH_MAX];
    u32 nr = 0;
    if (!sa_app(root, &nr, sizeof(root), LUAPORT_SAVE_ROOT_DIR)) return LPS_ERR_INPUT;
    root[nr] = 0;
    if (!save_path_exists(G, root)) return LPS_ERR_MKDIR;

    char sysp[LUAPORT_SAVE_PATH_MAX];
    u32 ns = 0;
    if (!sa_app(sysp, &ns, sizeof(sysp), LUAPORT_SAVE_ROOT_DIR "/")) return LPS_ERR_INPUT;
    if (!sa_app(sysp, &ns, sizeof(sysp), system))                    return LPS_ERR_INPUT;
    sysp[ns] = 0;
    if (!save_path_exists(G, sysp)) return LPS_ERR_MKDIR;

    /* Build game_id dir. */
    char gidp[LUAPORT_SAVE_PATH_MAX];
    u32 ng = 0;
    if (!sa_app(gidp, &ng, sizeof(gidp), sysp))  return LPS_ERR_INPUT;
    if (!sa_app(gidp, &ng, sizeof(gidp), "/"))   return LPS_ERR_INPUT;
    if (!sa_app(gidp, &ng, sizeof(gidp), game_id)) return LPS_ERR_INPUT;
    gidp[ng] = 0;

    /* Pre-probe: if the directory already exists, refuse EXCLUSIVELY. */
    if (save_path_exists(G, gidp)) return LPS_ERR_STAGE_EXISTS;

    s32 r = (s32)NC(G, SAv.mkdir, (u64)gidp, (u64)LP_S_DIR_MODE, 0, 0, 0, 0);
    if (r == 0) {
        save_mkdir_diag_set(gidp, r, 2, 1);
        return LPS_OK;
    }
    if (r == LP_S_EEXIST) {
        save_mkdir_diag_set(gidp, r, 2, 2);
        return LPS_ERR_STAGE_EXISTS;
    }
    /* A post-mkdir exists-probe would be a FIX2-style open-fallback; we
     * deliberately do NOT accept it here because the Phase 3D1 writer
     * must prove exclusive directory creation. */
    if (save_path_exists(G, gidp)) {
        save_mkdir_diag_set(gidp, r, 2, 2);
        return LPS_ERR_STAGE_EXISTS;
    }
    save_mkdir_diag_set(gidp, r, 2, 0);
    return LPS_ERR_MKDIR;
}

#if defined(GUIREV2_REAL_MIRROR_WRITER_AUTHORITY) && GUIREV2_REAL_MIRROR_WRITER_AUTHORITY != 0
/* R3W MF1 (2026-11-22), writer-ENABLED builds only: READ-ONLY probe of the two ancestors that
 * luaport_save_mkdir_exclusive_dir requires (saves/ and saves/<system>/). Never creates, writes,
 * renames or unlinks anything.
 * MF1R1 (2026-11-23, defect D2): MF1 tested each with a plain open-O_RDONLY, which also succeeds on a
 * regular FILE -- the gate then passed and the writer burned the single-use ack at its mkdir. Each
 * ancestor must now open O_RDONLY|O_DIRECTORY (the test luaport_save_dir_list_canonical already uses);
 * only when that fails is a plain O_RDONLY open tried, solely to tell "missing" from "not a directory".
 * Returns 1 = both are directories; 0 = one is missing or cannot be opened; -1 = one exists but is not
 * a directory. Every result other than 1 refuses. */
static int save_dir_kind(void *G, const char *path)
{
    s32 fd = (s32)NC(G, SAv.open, (u64)path, (u64)(LP_S_O_RDONLY | LP_S_O_DIRECTORY), 0, 0, 0, 0);
    if (fd >= 0) {
        NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0);
        return 1;
    }
    return save_path_exists(G, path) ? -1 : 0;
}

int luaport_save_system_dir_present(void *G, void *D, const char *system)
{
    char p[LUAPORT_SAVE_PATH_MAX];
    u32 n = 0;
    int k;
    if (!luaport_save_validate_system(system)) return 0;
    if (!luaport_storage_usb_root())           return 0;
    if (!save_resolve_api(G, D))                return 0;
    if (!sa_app(p, &n, sizeof(p), LUAPORT_SAVE_ROOT_DIR)) return 0;
    p[n] = 0;
    if ((k = save_dir_kind(G, p)) != 1) return k;
    if (!sa_app(p, &n, sizeof(p), "/"))    return 0;
    if (!sa_app(p, &n, sizeof(p), system)) return 0;
    p[n] = 0;
    return save_dir_kind(G, p);
}
#endif

/* =====================================================================
 * PHASE 3D1 PREREQUISITE: bounded /savedata0 source reader
 * ===================================================================== */

/* Native-id validator: 1..40 chars, each [A-Za-z0-9_-]. No '/', no '.',
 * no traversal. Caller-derived (GBA uses "CODE_FNV8HEX"). */
static int lp_native_id_valid(const char *s)
{
    if (!s || !*s) return 0;
    u32 n = 0;
    for (const char *p = s; *p; p++) {
        char c = *p;
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return 0;
        if (++n > 40u) return 0;
    }
    return 1;
}

/* Extension validator: starts with '.', 1..7 alphanumeric chars after. */
static int lp_extension_valid(const char *s)
{
    if (!s || s[0] != '.' || !s[1]) return 0;
    u32 n = 0;
    for (const char *p = s + 1; *p; p++) {
        char c = *p;
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))) return 0;
        if (++n > 7u) return 0;
    }
    return n > 0u;
}

int luaport_source_savedata0_read(void *G, void *D,
                                  const char *system,
                                  const char *native_id,
                                  const char *extension,
                                  unsigned char *out, u32 cap,
                                  u32 *out_bytes)
{
    if (out_bytes) *out_bytes = 0;
    if (!out || cap == 0)                        return LPS_ERR_INPUT;
    if (!luaport_save_validate_system(system))   return LPS_ERR_INPUT;
    if (!lp_native_id_valid(native_id))          return LPS_ERR_INPUT;
    if (!lp_extension_valid(extension))          return LPS_ERR_INPUT;
    if (!save_resolve_api(G, D))                  return LPS_ERR_SYSCALL;

    /* Build "/savedata0/<system>/<native_id><extension>". The /savedata0
     * root is pinned (same literal every gba_save_inventory.c uses). */
    char path[LUAPORT_SAVE_PATH_MAX];
    u32 n = 0;
    if (!sa_app(path, &n, sizeof(path), "/savedata0/"))  return LPS_ERR_INPUT;
    if (!sa_app(path, &n, sizeof(path), system))          return LPS_ERR_INPUT;
    if (!sa_app(path, &n, sizeof(path), "/"))             return LPS_ERR_INPUT;
    if (!sa_app(path, &n, sizeof(path), native_id))       return LPS_ERR_INPUT;
    if (!sa_app(path, &n, sizeof(path), extension))       return LPS_ERR_INPUT;
    path[n] = 0;

    s32 fd = (s32)NC(G, SAv.open, (u64)path, (u64)LP_S_O_RDONLY, 0, 0, 0, 0);
    if (fd < 0) return LPS_ERR_NOT_FOUND;
    s64 sz = (s64)NC(G, SAv.seek, (u64)fd, 0, (u64)LP_S_SEEK_END, 0, 0, 0);
    if (sz < 0) { NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0); return LPS_ERR_NOT_FOUND; }
    if ((u64)sz > (u64)cap) { NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0); return LPS_ERR_OVERFLOW; }
    if (NC(G, SAv.seek, (u64)fd, 0, (u64)LP_S_SEEK_SET, 0, 0, 0) != 0) {
        NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0);
        return LPS_ERR_NOT_FOUND;
    }
    u32 off = 0;
    while (off < (u32)sz) {
        u32 want = (u32)sz - off;
        s64 nr = (s64)NC(G, SAv.read, (u64)fd, (u64)(out + off), (u64)want, 0, 0, 0);
        if (nr <= 0) { NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0); return LPS_ERR_READ_SHORT; }
        off += (u32)nr;
    }
    NC(G, SAv.close, (u64)fd, 0, 0, 0, 0, 0);
    if (out_bytes) *out_bytes = (u32)sz;
    return LPS_OK;
}
