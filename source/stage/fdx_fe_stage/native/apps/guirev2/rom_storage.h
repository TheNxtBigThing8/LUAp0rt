#ifndef LUAPORT_ROM_STORAGE_H
#define LUAPORT_ROM_STORAGE_H

/* LUAp0rt's consumer-neutral, read-only ROM storage interface.
 * Adapters depend on THIS header, not on GhostLdr or USB service internals.
 * Storage mapping is initialized once by the frontend at boot.
 * All ROM reads use ordinary kernel file operations; no write API exists.
 *
 * Existing FW 7.61 evidence validates the old /ghostldr_usb mount and
 * GBA/SNES enumeration. The new /luaport_usb path is untested until v5
 * receives its own hardware validation. Never imply launch support here.
 */
#include "../../../../LUAp0rtRuntimePOC/LUAport_Reusable_Runtime_layer/runtime/core.h"

#define LUAPORT_USB_MOUNT_POINT "/luaport_usb"
#define LUAPORT_USB_ROM_ROOT(system) LUAPORT_USB_MOUNT_POINT "/roms/" system
#define LUAPORT_LOCAL_ROM_ROOT(system) "/temp0/roms/" system

/* USB_DIR_V1 -- where LUAp0rt's files live on the drive.
 *
 * LUAPORT_USB_MOUNT_POINT is LUAp0rt's root, whatever the drive looks like:
 *
 *   standard layout   <drive>/LUAp0rt/roms/<system>/        the folder LUAPORT_USB_PARENT_DIR of the drive
 *                     <drive>/LUAp0rt/bios/<system>/        is what stands at the mount point; the rest of
 *                     <drive>/LUAp0rt/assets/               the drive is not visible to LUAp0rt at all
 *                     <drive>/LUAp0rt/artwork/
 *                     <drive>/LUAp0rt/saves/
 *   legacy layout     <drive>/roms, bios, assets, artwork, saves      the drive's root stands at the mount point
 *
 * Every path in this header, and every path any consumer is handed, starts at the mount point and is the same in
 * both layouts and for every system: /luaport_usb/roms/<system>, /luaport_usb/bios/<system>/<file>,
 * /luaport_usb/artwork/luaport_art_<system>.pak, /luaport_usb/assets/luaport_assets.pak, /luaport_usb/saves/...
 * A new consumer needs no layout code: it gets its folders under the same root. Only usbmount.c knows which folder
 * of the drive is mapped, and it accepts a drive in either layout only by the interface pack it finds there. */
#define LUAPORT_USB_PARENT_DIR  "LUAp0rt"

/* REV3.20 Stage 1 USB-first layout (read-only this stage; writes gated).
 * These paths are string-only helpers; the mount itself still comes from
 * luaport_storage_mount_once(). No path here opens a file.
 *
 * On-USB layout (documented):
 *   /luaport_usb/roms/<sys>/ <ext>         (already hardware-proven)
 *   /luaport_usb/artwork/luaport_art_<sys>.pak   (NEW; same LPAK v1 format)
 *   /luaport_usb/artwork/custom/<sys>/ .png      (NEW; optional user art, Stage 2+)
 *   /luaport_usb/bios/, saves/, assets/, cores/, cache/, config/   (Stage 2+)
 *
 * `luaport_artwork_usb_path(code, buf, cap)`    builds "/luaport_usb/artwork/luaport_art_<code>.pak"
 * `luaport_artwork_temp0_path(code, buf, cap)`  builds "/temp0/luaport_art_<code>.pak"
 * Both lowercase `code` (e.g. "gba", "snes"). Return 1 on success, 0 when
 * `out` is too small or inputs are malformed; never partial-write `out`. */
#define LUAPORT_USB_ARTWORK_DIR  LUAPORT_USB_MOUNT_POINT "/artwork"
int luaport_artwork_usb_path(const char *sys_code, char *out, u32 cap);
int luaport_artwork_temp0_path(const char *sys_code, char *out, u32 cap);

/* USB_STAGE2a: read-only frontend assets pack location. Mirrors the artwork
 * builders above -- pure-C string functions, no syscalls. Writes a terminating
 * NUL on success, leaves `out[0] = 0` and returns 0 on any refusal (bad cap).
 *   luaport_assets_usb_path(buf, cap)    -> "/luaport_usb/assets/luaport_assets.pak"
 *   luaport_assets_temp0_path(buf, cap)  -> "/temp0/luaport_assets.pak"            */
#define LUAPORT_USB_ASSETS_DIR   LUAPORT_USB_MOUNT_POINT "/assets"
int luaport_assets_usb_path(char *out, u32 cap);
int luaport_assets_temp0_path(char *out, u32 cap);

/* ==================================================================
 * USB_STAGE2b: Universal BIOS/firmware service (frontend-side).
 * ==================================================================
 *
 * UNIVERSAL ARCHITECTURE PRINCIPLE (operator directive 2026-11-14):
 *   The shared runtime owns storage, path resolution, read primitives,
 *   and generic firmware LOOKUP. The adapter owns identity (filenames,
 *   sizes, magic bytes, region variants). This service is the shared
 *   half -- a read-only, allocation-free lookup that an adapter can
 *   connect to without duplicating USB mount or storage I/O.
 *
 * SAFETY BOUNDARY (same directive):
 *   Current GBA BIOS loading lives entirely inside the PINNED consumer
 *   adapter `native/consumers/gba_m16c/adapters/gba/gba_bios.c`
 *   (sha256 64ab571a...). That file's `bios_candidate()` lists
 *   `/temp0/gba_bios.bin` and `/savedata0/bios/gba_bios.bin` and nothing
 *   else. This REV does NOT modify that pinned file. It adds the
 *   shared service and calls it from the frontend for DIAGNOSTIC
 *   staging only; the consumer continues to read BIOS the same way it
 *   does on REV3.21.
 *
 * The adapter declares a spec; the generic finder opens each candidate,
 * measures it, probes the required identity, and reports the winner (or
 * every rejection reason). No writes, no allocations, no mmap, no
 * retained file descriptors. */
#define LUAPORT_USB_BIOS_DIR     LUAPORT_USB_MOUNT_POINT "/bios"

/* Build a USB path for a firmware file. Example:
 *   luaport_firmware_usb_path("gba", "gba_bios.bin", buf, 128)
 *     -> "/luaport_usb/bios/gba/gba_bios.bin"
 * sysname + filename are lower-case alphanumerics + '_' + '.' only.
 * Returns 1 on success, 0 on refusal (bad chars / cap too small). */
int luaport_firmware_usb_path(const char *sysname, const char *filename,
                              char *out, u32 cap);

/* Low-level probe: open `path`, measure its size, read the first byte,
 * close. No reads beyond the first byte (identity byte 0 is the only
 * cross-system identity check we commit to this REV; stronger checks
 * -- hashes, extended signatures -- are a later REV).
 *
 * `path` MUST have one of these prefixes (write-path never reachable):
 *   /luaport_usb/bios/  |  /temp0/  |  /savedata0/
 * Returns 1 and fills *out_size, *out_b0 on success.
 * Returns 0 on any failure (open fail, lseek fail, read fail, bad path). */
int luaport_firmware_probe(void *G, void *D, const char *path,
                           u32 *out_size, u8 *out_b0);

/* Adapter-declared firmware spec. Up to 4 candidate filenames. */
typedef struct {
    const char *sysname;            /* e.g. "gba" */
    const char *filenames[4];       /* NULL-terminated; first hit that passes wins */
    u32         expected_size;      /* 0 = any size accepted */
    u8          identity_b0;        /* byte 0 value when identity_check != 0 */
    int         identity_check;     /* 1 = require b0 == identity_b0 */
} luaport_firmware_spec_t;

/* Finder result. `path` is a pointer into `path_buf` passed by the caller,
 * so the caller owns the storage. */
typedef struct {
    int         found;              /* 1 if a USB candidate passed all checks */
    int         filename_idx;       /* index into spec->filenames, -1 if none */
    u32         size;               /* measured size of winner (0 if none) */
    u8          b0;                 /* byte 0 of winner (0 if none) */
    int         reject_code;        /* 0 ok, 1 size mismatch, 2 identity fail, 3 open/read fail */
    int         candidates_tried;   /* count of filenames that were opened */
} luaport_firmware_result_t;

/* Try each candidate in `spec->filenames` under /luaport_usb/bios/<sysname>/
 * in order. First that passes all declared checks wins. The caller's
 * `path_buf` is written with the winning path on success (or with the last
 * attempted path on failure) -- cap must be >= 96 bytes.
 *
 * Returns 1 if a candidate passed (and `out->found == 1`), 0 otherwise.
 * On a 0 return, `out->reject_code` names the reason of the LAST attempt. */
int luaport_firmware_find_usb(void *G, void *D,
                              const luaport_firmware_spec_t *spec,
                              char *path_buf, u32 path_cap,
                              luaport_firmware_result_t *out);

/* The frontend uses this once to mount USB; consumers never call it. */
int luaport_storage_mount_once(void *G, void *D);
const char *luaport_storage_usb_root(void); /* NULL if not mounted */

/* ==================================================================
 * USB_STAGE3_WRITEPROBE: one-shot, diagnostic-only USB write-capability probe.
 * ==================================================================
 *
 * UNIVERSAL PRINCIPLE (same as USB_STAGE2b):
 *   The shared runtime owns storage operations. The probe is emulator-
 *   independent -- no system-specific knowledge, no adapter wiring. It
 *   answers one question: can the frontend create, write, fsync, re-read
 *   and unlink one file under /luaport_usb/ ?
 *
 * SAFETY CONTRACT:
 *   - Opens with O_WRONLY|O_CREAT|O_EXCL: a pre-existing file is REFUSED
 *     and the probe fails with FAIL_EEXIST; no file on the drive is ever
 *     overwritten or truncated.
 *   - Writes exactly LUAPORT_USB_WRITE_PROBE_BYTES (32) and only that many;
 *     a short write fails the probe.
 *   - fsyncs before close so the readback hits storage, not a cache.
 *   - Reopens read-only, reads LUAPORT_USB_WRITE_PROBE_BYTES, byte-compares.
 *   - Unlinks ONLY the probe file this call created. If unlink fails the
 *     probe reports FAIL_UNLINK and does NOT set WRITABLE: reversibility
 *     is not proven.
 *   - Runs AT MOST ONCE per frontend startup. Consumers never call this.
 *   - No save migration, no change to saves/BIOS/ROMs/artwork/config paths.
 *
 * `nonce` is a caller-supplied 64-bit value (typically from gettimeofday)
 * used to build a unique probe filename:
 *   /luaport_usb/.luaport_write_probe_<nonce_hex16>
 * It never leaks into the on-device launch block path record.
 *
 * Returns a bitmap of LPL_FS_F_* flags, suitable to publish verbatim into
 * the launch block's fs_flags field. The LPL_FS_F_USB_PROBED bit is always
 * set on return; WRITABLE is set only on a full round-trip success.         */
#define LUAPORT_USB_WRITE_PROBE_BYTES 32u
#define LUAPORT_USB_WRITE_PROBE_MAGIC "LPWP"
unsigned int luaport_usb_write_probe(void *G, void *D, u64 nonce);

/* Flat read-only file access. Caller owns and closes each opened file.
 * Returns 0 for success and a negative error on failure. No allocations.
 * Paths must be inside USB ROM root or the existing /temp0 ROM staging.
 * Do not retain open descriptors after a consumer exits. */
typedef struct { s32 fd; } luaport_rom_file_t;
int luaport_rom_open(void *G, void *D, const char *path, luaport_rom_file_t *file);
s64 luaport_rom_read(void *G, void *D, luaport_rom_file_t *file, void *out, u32 bytes);
s64 luaport_rom_seek(void *G, void *D, luaport_rom_file_t *file, s64 offset, int origin);
void luaport_rom_close(void *G, void *D, luaport_rom_file_t *file);
int luaport_rom_path_allowed(const char *path);

/* One-shot hardware smoke-test only: read, rewind, read again and seek END
 * on a discovered USB ROM. Does not load or execute a ROM. */
int luaport_rom_probe(void *G, void *D, const char *path);
const char *luaport_rom_probe_status(void);
s32 luaport_rom_probe_rc(void);
u32 luaport_rom_probe_read_bytes(void);

#endif
