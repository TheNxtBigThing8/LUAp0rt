/* LUAp0rt ROM storage: one reusable read-only file API for every consumer.
 * Filesystem operations are ordinary PS5 kernel calls; USB mapping stays
 * private to usbmount.c. No UI, artwork or emulator code lives here.
 *
 * USB_STAGE3_WRITEPROBE adds ONE write-capability probe function at the
 * bottom of this file. It is the only write-surface in this translation
 * unit and is gated by a compile-time flag in the caller (main.c). Every
 * other code path in this file remains strictly read-only.
 */
#include "rom_storage.h"
#include "usbmount.h"
#include "../../include/luaport_launch.h"

#define ROM_SEEK_SET 0
#define ROM_SEEK_END 2
#define ROM_TEST_BYTES 32

typedef struct { void *open, *read, *seek, *close; int initialized; } rom_api_t;
static rom_api_t R;
/* Forward declaration: ensure_api is defined lower in this file but called
 * by luaport_firmware_probe above it. */
static int ensure_api(void *G, void *D);
static const char *g_probe = "NOT TESTED";
static s32 g_probe_rc;
static u32 g_probe_bytes;

const char *luaport_rom_probe_status(void) { return g_probe; }
s32 luaport_rom_probe_rc(void) { return g_probe_rc; }
u32 luaport_rom_probe_read_bytes(void) { return g_probe_bytes; }

int luaport_storage_mount_once(void *G, void *D)
{
    return usbmount_mount(G, D, LUAPORT_USB_MOUNT_POINT);
}
const char *luaport_storage_usb_root(void) { return usbmount_point(); }

/* REV3.20 Stage 1: artwork pack paths (string builders only; no syscalls).
 * Lowercase `sys_code`, written-through to `out[cap]` on success with a
 * terminating NUL. Returns 1 on success and 0 on any refusal (bad input,
 * truncation) with `out[0] = 0`. */
static int artwork_sys_code_ok(const char *s)
{
    if (!s || !*s) return 0;
    for (; *s; s++) {
        char c = *s;
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))) return 0;
    }
    return 1;
}
static int artwork_build(const char *prefix, const char *sys_code,
                         const char *suffix, char *out, u32 cap)
{
    if (!out || cap == 0) return 0;
    out[0] = 0;
    if (!artwork_sys_code_ok(sys_code)) return 0;
    u32 n = 0;
    for (const char *q = prefix; *q; q++)   { if (n + 1 >= cap) return (out[0]=0), 0; out[n++] = *q; }
    for (const char *q = sys_code; *q; q++) { if (n + 1 >= cap) return (out[0]=0), 0; out[n++] = *q; }
    for (const char *q = suffix; *q; q++)   { if (n + 1 >= cap) return (out[0]=0), 0; out[n++] = *q; }
    out[n] = 0;
    return 1;
}

int luaport_artwork_usb_path(const char *sys_code, char *out, u32 cap)
{
    return artwork_build(LUAPORT_USB_ARTWORK_DIR "/luaport_art_", sys_code, ".pak", out, cap);
}

int luaport_artwork_temp0_path(const char *sys_code, char *out, u32 cap)
{
    return artwork_build("/temp0/luaport_art_", sys_code, ".pak", out, cap);
}

/* USB_STAGE2a: single fixed-path builders for the frontend assets pack. */
static int assets_write(const char *s, char *out, u32 cap)
{
    if (!out || cap == 0) return 0;
    out[0] = 0;
    u32 n = 0;
    for (const char *q = s; *q; q++) {
        if (n + 1 >= cap) { out[0] = 0; return 0; }
        out[n++] = *q;
    }
    out[n] = 0;
    return 1;
}

int luaport_assets_usb_path(char *out, u32 cap)
{
    return assets_write(LUAPORT_USB_ASSETS_DIR "/luaport_assets.pak", out, cap);
}

int luaport_assets_temp0_path(char *out, u32 cap)
{
    return assets_write("/temp0/luaport_assets.pak", out, cap);
}

/* ==================================================================
 * USB_STAGE2b: shared BIOS/firmware service -- implementation.
 * Pure read-only. No allocations. No mmap. No retained fds. */

static int fw_tok_ok(const char *s)
{
    if (!s || !*s) return 0;
    for (; *s; s++) {
        char c = *s;
        int ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                 c == '_' || c == '.' || c == '-';
        if (!ok) return 0;
    }
    return 1;
}

int luaport_firmware_usb_path(const char *sysname, const char *filename,
                              char *out, u32 cap)
{
    if (!out || cap == 0) return 0;
    out[0] = 0;
    if (!fw_tok_ok(sysname) || !fw_tok_ok(filename)) return 0;
    u32 n = 0;
    const char *parts[] = { LUAPORT_USB_BIOS_DIR "/", sysname, "/", filename, 0 };
    for (int p = 0; parts[p]; p++) {
        for (const char *q = parts[p]; *q; q++) {
            if (n + 1 >= cap) { out[0] = 0; return 0; }
            out[n++] = *q;
        }
    }
    out[n] = 0;
    return 1;
}

static int fw_prefix(const char *s, const char *p)
{
    while (*p) if (*s++ != *p++) return 0;
    return 1;
}
static int fw_path_allowed(const char *p)
{
    if (!p || !*p) return 0;
    return fw_prefix(p, LUAPORT_USB_BIOS_DIR "/")
        || fw_prefix(p, "/temp0/")
        || fw_prefix(p, "/savedata0/");
}

int luaport_firmware_probe(void *G, void *D, const char *path,
                           u32 *out_size, u8 *out_b0)
{
    if (out_size) *out_size = 0;
    if (out_b0)   *out_b0   = 0;
    if (!fw_path_allowed(path) || !ensure_api(G, D)) return 0;
    s32 fd = (s32)NC(G, R.open, (u64)path, 0 /* O_RDONLY */, 0, 0, 0, 0);
    if (fd < 0) return 0;
    /* Measure via SEEK_END, then rewind. */
    s64 sz = (s64)NC(G, R.seek, (u64)fd, 0, 2 /* SEEK_END */, 0, 0, 0);
    if (sz < 0) { NC(G, R.close, (u64)fd, 0, 0, 0, 0, 0); return 0; }
    if (NC(G, R.seek, (u64)fd, 0, 0 /* SEEK_SET */, 0, 0, 0) != 0) {
        NC(G, R.close, (u64)fd, 0, 0, 0, 0, 0); return 0;
    }
    u8 b0 = 0;
    if (sz > 0) {
        s64 r = (s64)NC(G, R.read, (u64)fd, (u64)&b0, 1, 0, 0, 0);
        if (r != 1) { NC(G, R.close, (u64)fd, 0, 0, 0, 0, 0); return 0; }
    }
    NC(G, R.close, (u64)fd, 0, 0, 0, 0, 0);
    if (out_size) *out_size = (u32)((sz > (s64)0xFFFFFFFFu) ? 0xFFFFFFFFu : sz);
    if (out_b0)   *out_b0   = b0;
    return 1;
}

int luaport_firmware_find_usb(void *G, void *D,
                              const luaport_firmware_spec_t *spec,
                              char *path_buf, u32 path_cap,
                              luaport_firmware_result_t *out)
{
    if (out) {
        out->found = 0; out->filename_idx = -1;
        out->size = 0; out->b0 = 0;
        out->reject_code = 3; out->candidates_tried = 0;
    }
    if (!spec || !spec->sysname || !path_buf || path_cap < 96 || !out) return 0;
    for (int i = 0; i < 4 && spec->filenames[i]; i++) {
        if (!luaport_firmware_usb_path(spec->sysname, spec->filenames[i],
                                       path_buf, path_cap)) continue;
        u32 size = 0; u8 b0 = 0;
        int probe_ok = luaport_firmware_probe(G, D, path_buf, &size, &b0);
        if (!probe_ok) { out->reject_code = 3; continue; }
        out->candidates_tried++;
        if (spec->expected_size != 0 && size != spec->expected_size) {
            out->reject_code = 1; continue;
        }
        if (spec->identity_check && b0 != spec->identity_b0) {
            out->reject_code = 2; continue;
        }
        out->found = 1; out->filename_idx = i;
        out->size = size; out->b0 = b0; out->reject_code = 0;
        return 1;
    }
    return 0;
}

static int prefix(const char *s, const char *p)
{
    while (*p) if (*s++ != *p++) return 0;
    return 1;
}

/* Only expose ROM staging, never savedata or arbitrary mapped directories.
 * Check whole components instead of rejecting safe names containing "..". */
int luaport_rom_path_allowed(const char *path)
{
    if (!path || !(prefix(path, LUAPORT_USB_MOUNT_POINT "/roms/") ||
                   prefix(path, "/temp0/roms/") || prefix(path, "/temp0/"))) return 0;
    if (!*path) return 0;
    const char *seg = path;
    const char *p = path;
    while (*p) {
        unsigned char c = (unsigned char)*p;
        if (c < 32 || c == 127 || c == '\\' || c == ':') return 0;
        if (*p == '/') {
            if (p == seg && p != path) return 0; /* no empty components */
            if ((p-seg == 1 && seg[0] == '.') ||
                (p-seg == 2 && seg[0] == '.' && seg[1] == '.')) return 0;
            seg = p + 1;
        }
        p++;
    }
    if (p == seg || (p-seg == 1 && seg[0] == '.') ||
        (p-seg == 2 && seg[0] == '.' && seg[1] == '.')) return 0;
    return 1;
}

static int ensure_api(void *G, void *D)
{
    if (R.initialized) return 1;
    R.open = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelOpen");
    R.read = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelRead");
    R.seek = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelLseek");
    R.close = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelClose");
    if (!R.open || !R.read || !R.seek || !R.close) return 0;
    R.initialized = 1;
    return 1;
}

int luaport_rom_open(void *G, void *D, const char *path, luaport_rom_file_t *file)
{
    if (!file) return -1;
    file->fd = -1;
    if (!luaport_rom_path_allowed(path) || !ensure_api(G, D)) return -1;
    s32 fd = (s32)NC(G, R.open, (u64)path, 0 /* O_RDONLY */, 0, 0, 0, 0);
    if (fd < 0) return fd;
    file->fd = fd;
    return 0;
}

s64 luaport_rom_read(void *G, void *D, luaport_rom_file_t *file, void *out, u32 bytes)
{
    if (!file || file->fd < 0 || !out || !R.initialized) return -1;
    if (!bytes) return 0;
    return (s64)NC(G, R.read, (u64)file->fd, (u64)out, bytes, 0, 0, 0);
}

s64 luaport_rom_seek(void *G, void *D, luaport_rom_file_t *file, s64 offset, int origin)
{
    if (!file || file->fd < 0 || !R.initialized || (origin != 0 && origin != 1 && origin != 2)) return -1;
    return (s64)NC(G, R.seek, (u64)file->fd, (u64)offset, (u64)origin, 0, 0, 0);
}

void luaport_rom_close(void *G, void *D, luaport_rom_file_t *file)
{
    if (!file || file->fd < 0) return;
    if (R.initialized) NC(G, R.close, (u64)file->fd, 0, 0, 0, 0, 0);
    file->fd = -1;
}

/* ==== USB_STAGE3 WRITE-SURFACE BOUNDARY =============================
 * Nothing ABOVE this line in rom_storage.c is permitted to resolve or
 * call any write / fsync / unlink syscall, or to use any write-open
 * flag. Regression suites split the file on this marker and scan only
 * the region above it. Keep this marker byte-identical; renaming it
 * breaks the suites.
 * ==================================================================== */

/* ==================================================================
 * USB_STAGE3_WRITEPROBE: one-shot diagnostic write-capability probe.
 * ==================================================================
 *
 * Defined at the bottom of this translation unit to keep the read-only
 * surface above it unambiguous. Uses its own resolved-symbol table so
 * none of the existing ROM read paths pick up a write syscall.
 *
 * Flag ordering: LPL_FS_F_USB_PROBED is always OR'd into the return value
 * (even on skip) so a caller can tell "probe ran, no decision" from
 * "probe never ran". LPL_FS_F_USB_WRITABLE is set ONLY after a complete
 * round-trip including unlink. Any FAIL_* bit excludes WRITABLE.           */

#define LP_O_RDONLY 0x0000
#define LP_O_WRONLY 0x0001
#define LP_O_CREAT  0x0200
#define LP_O_EXCL   0x0800
/* BSD-style mode: 0644 = rw-r--r--; the drive's actual filesystem (likely
 * exFAT/FAT32 via AutoMounter's nullfs) ignores UNIX mode bits, but we
 * pass a sane value for correctness on filesystems that would honour it. */
#define LP_PROBE_MODE 0644

typedef struct {
    void *open, *read, *write, *fsync, *close, *unlink;
    int   ok;
} wp_api_t;
static wp_api_t Wp;

static int wp_resolve(void *G, void *D)
{
    if (Wp.ok) return 1;
    Wp.open   = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelOpen");
    Wp.read   = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelRead");
    Wp.write  = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelWrite");
    Wp.fsync  = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelFsync");
    Wp.close  = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelClose");
    Wp.unlink = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelUnlink");
    if (!Wp.open || !Wp.read || !Wp.write || !Wp.fsync || !Wp.close || !Wp.unlink) return 0;
    Wp.ok = 1; return 1;
}

static int wp_build_name(char *out, u32 cap, u64 nonce)
{
    /* "/luaport_usb/.luaport_write_probe_" + 16 hex digits + NUL = 51 bytes. */
    static const char px[] = "/luaport_usb/.luaport_write_probe_";
    static const char hex[] = "0123456789abcdef";
    u32 n = 0;
    for (const char *q = px; *q; q++) {
        if (n + 1 >= cap) { out[0] = 0; return 0; }
        out[n++] = *q;
    }
    for (int i = 15; i >= 0; i--) {
        if (n + 1 >= cap) { out[0] = 0; return 0; }
        out[n++] = hex[(nonce >> (i * 4)) & 0xF];
    }
    if (n + 1 >= cap) { out[0] = 0; return 0; }
    out[n] = 0;
    return 1;
}

static void wp_fill_pattern(unsigned char *buf, u64 nonce)
{
    /* 4-byte magic "LPWP" + 4 bytes nonce low + 24 bytes PRNG stream derived
     * from the nonce. Deterministic given the nonce, so readback can compare. */
    buf[0] = 'L'; buf[1] = 'P'; buf[2] = 'W'; buf[3] = 'P';
    buf[4] = (unsigned char)( nonce        & 0xFFu);
    buf[5] = (unsigned char)((nonce >> 8)  & 0xFFu);
    buf[6] = (unsigned char)((nonce >> 16) & 0xFFu);
    buf[7] = (unsigned char)((nonce >> 24) & 0xFFu);
    u64 x = nonce ^ 0x9E3779B97F4A7C15ULL;
    for (u32 i = 8; i < LUAPORT_USB_WRITE_PROBE_BYTES; i++) {
        x = x * 6364136223846793005ULL + 1442695040888963407ULL;
        buf[i] = (unsigned char)(x >> 56);
    }
}

unsigned int luaport_usb_write_probe(void *G, void *D, u64 nonce)
{
    unsigned int result = LPL_FS_F_USB_PROBED;

    if (!luaport_storage_usb_root()) return result | LPL_FS_F_USB_PROBE_SKIP;
    if (!wp_resolve(G, D))           return result | LPL_FS_F_USB_PROBE_SKIP;

    char path[96];
    if (!wp_build_name(path, sizeof(path), nonce)) return result | LPL_FS_F_USB_PROBE_SKIP;

    unsigned char pat[LUAPORT_USB_WRITE_PROBE_BYTES];
    wp_fill_pattern(pat, nonce);

    /* Create-exclusive. A pre-existing file (nonce collision, stale probe,
     * read-only filesystem returning the same error, etc.) fails here --
     * we never truncate. */
    s32 fd = (s32)NC(G, Wp.open, (u64)path,
                     (u64)(LP_O_WRONLY | LP_O_CREAT | LP_O_EXCL),
                     (u64)LP_PROBE_MODE, 0, 0, 0);
    if (fd < 0) {
        /* BSD errno -17 (EEXIST) is the only outcome we name separately:
         * it means the filename already existed, which is the case the
         * EXCL flag was designed to catch. Every other open failure
         * (EROFS, EACCES, ENOENT on the directory, ENOSPC, etc.) comes
         * back through FAIL_OPEN. The negative return is intentionally
         * NOT propagated beyond the flag bit -- the launch block carries
         * only the flag bitmap. */
        if (fd == -17) return result | LPL_FS_F_USB_PROBE_FAIL_EEXIST;
        return result | LPL_FS_F_USB_PROBE_FAIL_OPEN;
    }

    s64 nw = (s64)NC(G, Wp.write, (u64)fd, (u64)pat,
                     (u64)LUAPORT_USB_WRITE_PROBE_BYTES, 0, 0, 0);
    if (nw != (s64)LUAPORT_USB_WRITE_PROBE_BYTES) {
        NC(G, Wp.close,  (u64)fd,   0, 0, 0, 0, 0);
        NC(G, Wp.unlink, (u64)path, 0, 0, 0, 0, 0);
        return result | LPL_FS_F_USB_PROBE_FAIL_WRITE;
    }

    s32 fs = (s32)NC(G, Wp.fsync, (u64)fd, 0, 0, 0, 0, 0);
    if (fs < 0) {
        NC(G, Wp.close,  (u64)fd,   0, 0, 0, 0, 0);
        NC(G, Wp.unlink, (u64)path, 0, 0, 0, 0, 0);
        return result | LPL_FS_F_USB_PROBE_FAIL_FSYNC;
    }

    NC(G, Wp.close, (u64)fd, 0, 0, 0, 0, 0);

    s32 rfd = (s32)NC(G, Wp.open, (u64)path, (u64)LP_O_RDONLY, 0, 0, 0, 0);
    if (rfd < 0) {
        NC(G, Wp.unlink, (u64)path, 0, 0, 0, 0, 0);
        return result | LPL_FS_F_USB_PROBE_FAIL_READ;
    }

    unsigned char rb[LUAPORT_USB_WRITE_PROBE_BYTES];
    for (u32 i = 0; i < LUAPORT_USB_WRITE_PROBE_BYTES; i++) rb[i] = 0;
    s64 nr = (s64)NC(G, Wp.read, (u64)rfd, (u64)rb,
                     (u64)LUAPORT_USB_WRITE_PROBE_BYTES, 0, 0, 0);
    NC(G, Wp.close, (u64)rfd, 0, 0, 0, 0, 0);

    if (nr != (s64)LUAPORT_USB_WRITE_PROBE_BYTES) {
        NC(G, Wp.unlink, (u64)path, 0, 0, 0, 0, 0);
        return result | LPL_FS_F_USB_PROBE_FAIL_READ;
    }
    for (u32 i = 0; i < LUAPORT_USB_WRITE_PROBE_BYTES; i++) {
        if (rb[i] != pat[i]) {
            NC(G, Wp.unlink, (u64)path, 0, 0, 0, 0, 0);
            return result | LPL_FS_F_USB_PROBE_FAIL_CMP;
        }
    }

    s32 urc = (s32)NC(G, Wp.unlink, (u64)path, 0, 0, 0, 0, 0);
    if (urc < 0) {
        /* Write and readback worked, but we cannot prove reversibility.
         * Report FAIL_UNLINK and do NOT set WRITABLE: a future save-path
         * change needs confirmed delete too. */
        return result | LPL_FS_F_USB_PROBE_FAIL_UNLINK;
    }
    return result | LPL_FS_F_USB_WRITABLE;
}

int luaport_rom_probe(void *G, void *D, const char *path)
{
    if (!path || !prefix(path, LUAPORT_USB_MOUNT_POINT "/roms/")) {
        g_probe = "NO USB ROM TO TEST"; return 0;
    }
    g_probe_rc = 0;
    g_probe_bytes = 0;
    luaport_rom_file_t f = {-1};
    int rc = luaport_rom_open(G, D, path, &f);
    if (rc != 0) { g_probe = "OPEN FAILED"; g_probe_rc = rc; return -1; }
    u8 a[ROM_TEST_BYTES], b[ROM_TEST_BYTES];
    s64 n1 = luaport_rom_read(G, D, &f, a, sizeof(a));
    if (n1 <= 0 || n1 > ROM_TEST_BYTES) { g_probe = "READ FAILED"; g_probe_rc = (s32)n1; goto fail; }
    if (luaport_rom_seek(G, D, &f, 0, ROM_SEEK_SET) != 0) {
        g_probe = "REWIND FAILED"; g_probe_rc = -1; goto fail;
    }
    s64 n2 = luaport_rom_read(G, D, &f, b, (u32)n1);
    if (n2 != n1 || n2 > ROM_TEST_BYTES) { g_probe = "REREAD FAILED"; g_probe_rc = (s32)n2; goto fail; }
    for (s64 i=0; i<n1; i++) if (a[i] != b[i]) {
        g_probe = "READBACK MISMATCH"; g_probe_rc = -1; goto fail;
    }
    s64 end = luaport_rom_seek(G, D, &f, 0, ROM_SEEK_END);
    if (end < n1) { g_probe = "SEEK END FAILED"; g_probe_rc = (s32)end; goto fail; }
    g_probe_bytes = (u32)n1;
    g_probe = "READ/SEEK OK";
    luaport_rom_close(G, D, &f);
    return 1;
fail:
    luaport_rom_close(G, D, &f);
    return -1;
}
