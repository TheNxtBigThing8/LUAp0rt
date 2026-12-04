/* LUAp0rt Phase 1 of universal save integration -- READ-ONLY GBA save
 * inventory + compatibility diagnostic. See gba_save_inventory.h for the
 * full safety contract.
 *
 * Every file operation in this translation unit is O_RDONLY. There is
 * no write path, no mkdir path, no plat_savedata_begin_write() call.
 * /savedata0 is RO-mounted at boot by the ps2emu sandbox
 * (runtime/savedata.h:14-16); we read through it with a direct
 * sceKernelOpen + getdents, never upgrading to RW.
 *
 * The USB side of the comparison uses the existing public save_storage.h
 * API: luaport_save_exists() + luaport_save_read() (both read-only).
 *
 * ----------------------------------------------------------------------
 * FIX1 (discrepancy audit, 2026-11-14):
 *   The original single-pass walk opened EACH .sav / .hdr for FNV while
 *   still parsing the current sceKernelGetdents chunk out of the SAME
 *   scratch buffer. The first per-file O_RDONLY+read overwrote the
 *   dirent chunk in scratch, and the outer dirent parser kept advancing
 *   through the now-garbage bytes. Symptoms on hardware: only one .sav
 *   visible (the one the random clobber happened to leave consistent),
 *   the rest silently absent -- exactly what Metroid Fusion
 *   (AMTE_2C2D51F2.sav) vs Advance Guardian Heroes (ATHE_EA49DE28.sav)
 *   showed on 2026-11-14.
 *
 *   FIX1 splits the probe into three bounded passes:
 *     Pass 1: walk every sceKernelGetdents chunk, record only
 *             (gba_id, sv0_sav_discovered, sv0_hdr_discovered) per
 *             base ID. Scratch is used ONLY for dirent output; no
 *             file is opened until Pass 1 completes.
 *     Pass 2: for each recorded entry, open .sav and .hdr RO and
 *             fold FNV-1a 32 using scratch for chunked reads. The
 *             dirent buffer is no longer needed, so the clobber is
 *             safe.
 *     Pass 3: unchanged -- cross-check USB mirror via the public
 *             save_storage API.
 *
 * Telemetry additions (getdents_calls, getdents_bytes_total,
 * sv0_sav_read_ok/fail) let the operator see at-a-glance whether a
 * mismatch between "what the consumer sees" and "what the frontend
 * discovered" is a Pass 1 (enumeration) or Pass 2 (read) problem.
 * ---------------------------------------------------------------------- */

#include "gba_save_inventory.h"
#include "save_storage.h"

/* Minimal BSD open-flag constants, mirroring save_storage.c. */
#define LPGI_O_RDONLY     0x0000
#define LPGI_O_DIRECTORY  0x00020000   /* FreeBSD/PS5 BSD flag */

/* FreeBSD dirent layout (matches native/consumers/gba_m16c/adapters/gba/m13store.c):
 *   +0  u32 d_fileno
 *   +4  u16 d_reclen
 *   +6  u8  d_type
 *   +7  u8  d_namlen
 *   +8  char d_name[]
 */

/* ------------------- resolved RO syscall table ----------------------- */
typedef struct {
    void *open;
    void *read;
    void *close;
    void *getdents;
    void *lseek;
    int   ok;
} lpgi_api_t;
static lpgi_api_t LPg;

static int lpgi_resolve_api(void *G, void *D)
{
    if (LPg.ok) return 1;
    LPg.open     = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelOpen");
    LPg.read     = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelRead");
    LPg.close    = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelClose");
    LPg.lseek    = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelLseek");
    /* Two spellings in order (see m13store.c:42-48). "sceKernelGetdents"
     * resolves on the newer PS5 FW; "getdents" is the BSD fallback. */
    LPg.getdents = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelGetdents");
    if (!LPg.getdents)
        LPg.getdents = resolve_sym(G, D, LIBKERNEL_HANDLE, "getdents");
    if (!LPg.open || !LPg.read || !LPg.close) return 0;
    LPg.ok = 1;
    return 1;
}

/* ------------------- helpers ---------------------------------------- */
static u32 lpgi_fnv1a32(const unsigned char *p, u32 n, u32 seed)
{
    u32 h = seed;
    for (u32 i = 0; i < n; i++) h = (h ^ (u32)p[i]) * 0x01000193u;
    return h;
}

/* Fold FNV-1a 32 across a RO-opened file. Returns bytes read, or -1 on
 * refusal. *out_fnv is the computed hash on success; 0 otherwise.
 * Called ONLY after the Pass 1 dirent walk completes, so clobbering
 * scratch is safe. */
static s64 lpgi_read_fnv(void *G, const char *path,
                         unsigned char *scratch, u32 scratch_bytes,
                         u32 *out_fnv)
{
    if (out_fnv) *out_fnv = 0;
    s32 fd = (s32)NC(G, LPg.open, (u64)path, (u64)LPGI_O_RDONLY, 0, 0, 0, 0);
    if (fd < 0) return -1;
    u32 fnv = 0x811C9DC5u;
    s64 total = 0;
    for (;;) {
        s64 nr = (s64)NC(G, LPg.read, (u64)fd, (u64)scratch,
                         (u64)scratch_bytes, 0, 0, 0);
        if (nr <= 0) break;
        fnv = lpgi_fnv1a32(scratch, (u32)nr, fnv);
        total += nr;
        if (total > (s64)LUAPORT_SAVE_SIZE_MAX) break;  /* bounded */
    }
    NC(G, LPg.close, (u64)fd, 0, 0, 0, 0, 0);
    if (out_fnv) *out_fnv = fnv;
    return total;
}

/* Strip ".sav" / ".hdr" suffix and copy the base into out (up to cap-1).
 * Returns 1 if the name ends in the expected suffix and the base fit. */
static int lpgi_basename_strip(const char *name, unsigned namlen,
                               const char *suffix, u32 suffix_len,
                               char *out, u32 cap)
{
    if (namlen <= suffix_len || cap == 0) return 0;
    u32 base_len = (u32)namlen - suffix_len;
    if (base_len + 1 > cap) return 0;
    for (u32 i = 0; i < suffix_len; i++) {
        if (name[base_len + i] != suffix[i]) return 0;
    }
    for (u32 i = 0; i < base_len; i++) out[i] = name[i];
    out[base_len] = 0;
    return 1;
}

/* Find or create an entry slot for `gba_id`. Returns index into
 * out->entries, or -1 if full (and sets out->truncated). */
static s32 lpgi_slot_for_id(luaport_gba_save_inventory_t *out, const char *gba_id)
{
    for (u32 i = 0; i < out->entry_count; i++) {
        /* bounded compare on gba_id[16] */
        int eq = 1;
        for (u32 c = 0; c < sizeof(out->entries[i].gba_id); c++) {
            if (out->entries[i].gba_id[c] != gba_id[c]) { eq = 0; break; }
            if (gba_id[c] == 0) break;
        }
        if (eq) return (s32)i;
    }
    if (out->entry_count >= LPGI_MAX_ENTRIES) {
        out->truncated = 1;
        return -1;
    }
    u32 idx = out->entry_count;
    for (u32 c = 0; c < sizeof(out->entries[idx].gba_id); c++) {
        out->entries[idx].gba_id[c] = gba_id[c];
        if (gba_id[c] == 0) {
            /* zero-pad the rest */
            for (u32 d = c + 1; d < sizeof(out->entries[idx].gba_id); d++)
                out->entries[idx].gba_id[d] = 0;
            break;
        }
    }
    out->entries[idx].universal_id[0] = 0;
    out->entries[idx].sv0_bytes = 0;
    out->entries[idx].sv0_fnv32 = 0;
    out->entries[idx].usb_bytes = 0;
    out->entries[idx].usb_fnv32 = 0;
    out->entries[idx].sv0_hdr_present = 0;
    out->entries[idx].sv0_hdr_fnv32   = 0;
    out->entries[idx].state           = LPGI_STATE_UNKNOWN;
    out->entries[idx].sv0_sav_discovered = 0;
    out->entries[idx].sv0_hdr_discovered = 0;
    out->entries[idx].sv0_sav_read_ok    = 0;
    out->entries[idx].sv0_hdr_read_ok    = 0;
    out->entry_count = idx + 1;
    return (s32)idx;
}

/* Derive the FRONTEND-ID (16 lowercase hex from FNV-1a 64) from a
 * GBA-ID via the universal luaport_save_make_game_id. Stable per
 * gba_id string. Returns 1 on success. */
static int lpgi_derive_universal_id(const char *gba_id, char out[17])
{
    unsigned char seed[16];
    u32 n = 0;
    for (; n < sizeof(seed) && gba_id[n]; n++) seed[n] = (unsigned char)gba_id[n];
    if (n == 0) { out[0] = 0; return 0; }
    return luaport_save_make_game_id(seed, n, out);
}

/* Append a string into a fixed buffer; mirrors save_storage.c's sa_app.
 * Returns 1 on fit, 0 on overflow. */
static int lpgi_sa_app(char *dst, u32 *n, u32 cap, const char *src)
{
    u32 c = *n;
    for (const char *p = src; *p; p++) {
        if (c + 1 >= cap) return 0;
        dst[c++] = *p;
    }
    *n = c;
    return 1;
}

/* ------------------- the probe -------------------------------------- */
int luaport_gba_save_inventory(void *G, void *D,
                               unsigned char *scratch, u32 scratch_bytes,
                               luaport_gba_save_inventory_t *out)
{
    if (!out) return LPGI_UNAVAILABLE;
    /* Zero the result before any syscalls so a failing probe never
     * reports stale counts. */
    out->status              = LPGI_UNAVAILABLE;
    out->sv0_available       = 0;
    out->sv0_open_rc         = 0;
    out->getdents_available  = 0;
    out->entry_count         = 0;
    out->truncated           = 0;
    out->sv0_sav_count       = 0;
    out->sv0_hdr_count       = 0;
    out->usb_sav_count       = 0;
    out->match_count         = 0;
    out->diff_count          = 0;
    out->sv0only_count       = 0;
    out->usbonly_count       = 0;
    out->sv0_bytes_total     = 0;
    out->usb_bytes_total     = 0;
    out->getdents_calls      = 0;
    out->getdents_bytes_total= 0;
    out->sv0_sav_read_ok     = 0;
    out->sv0_sav_read_fail   = 0;
    out->sv0_hdr_read_ok     = 0;
    out->sv0_hdr_read_fail   = 0;
    for (u32 i = 0; i < LPGI_MAX_ENTRIES; i++) {
        out->entries[i].gba_id[0]       = 0;
        out->entries[i].universal_id[0] = 0;
        out->entries[i].sv0_bytes       = 0;
        out->entries[i].sv0_fnv32       = 0;
        out->entries[i].usb_bytes       = 0;
        out->entries[i].usb_fnv32       = 0;
        out->entries[i].sv0_hdr_present = 0;
        out->entries[i].sv0_hdr_fnv32   = 0;
        out->entries[i].state           = LPGI_STATE_UNKNOWN;
        out->entries[i].sv0_sav_discovered = 0;
        out->entries[i].sv0_hdr_discovered = 0;
        out->entries[i].sv0_sav_read_ok    = 0;
        out->entries[i].sv0_hdr_read_ok    = 0;
    }
    if (!scratch || scratch_bytes < LUAPORT_SAVE_SCRATCH_MIN)
        return (out->status = LPGI_ESCRATCH);
    if (!lpgi_resolve_api(G, D))
        return (out->status = LPGI_ENOSYSCALL);

    const char *SV0_DIR = "/savedata0/gba";

    /* ========= PASS 1: dirent walk only ==========================
     *
     * Scratch is used EXCLUSIVELY for sceKernelGetdents output. No
     * file is opened in this pass. We record (gba_id,
     * sv0_sav_discovered, sv0_hdr_discovered) per base ID. */
    s32 dfd = (s32)NC(G, LPg.open, (u64)SV0_DIR,
                      (u64)(LPGI_O_RDONLY | LPGI_O_DIRECTORY), 0, 0, 0, 0);
    out->sv0_open_rc = dfd;
    if (dfd < 0) {
        out->sv0_available = 0;
    } else {
        out->sv0_available = 1;
        out->getdents_available = (LPg.getdents != 0);

        if (LPg.getdents) {
            for (;;) {
                s64 nread = (s64)NC(G, LPg.getdents, (u64)dfd, (u64)scratch,
                                    (u64)scratch_bytes, 0, 0, 0);
                if (nread <= 0) break;
                out->getdents_calls++;
                out->getdents_bytes_total += (u32)nread;
                unsigned off = 0;
                while (off < (unsigned)nread) {
                    if ((unsigned)nread - off < 8u) break;
                    unsigned reclen = (unsigned)scratch[off + 4] |
                                      ((unsigned)scratch[off + 5] << 8);
                    if (reclen == 0u) break;
                    if (reclen < 8u || reclen > (unsigned)nread - off) break;
                    unsigned namlen = scratch[off + 7];
                    if (namlen > reclen - 8u) break;
                    const char *name = (const char *)(scratch + off + 8);

                    char base[16];
                    if (lpgi_basename_strip(name, namlen, ".sav", 4u, base, sizeof(base))) {
                        out->sv0_sav_count++;
                        s32 slot = lpgi_slot_for_id(out, base);
                        if (slot >= 0) out->entries[slot].sv0_sav_discovered = 1;
                    } else if (lpgi_basename_strip(name, namlen, ".hdr", 4u, base, sizeof(base))) {
                        out->sv0_hdr_count++;
                        s32 slot = lpgi_slot_for_id(out, base);
                        if (slot >= 0) out->entries[slot].sv0_hdr_discovered = 1;
                    }
                    off += reclen;
                }
            }
        }
        NC(G, LPg.close, (u64)dfd, 0, 0, 0, 0, 0);
    }

    /* ========= PASS 2: per-entry RO reads ==========================
     *
     * Scratch is now free for chunked FNV reads. For each discovered
     * entry we build the path once and open .sav / .hdr RO separately. */
    for (u32 i = 0; i < out->entry_count; i++) {
        /* .sav */
        if (out->entries[i].sv0_sav_discovered) {
            char path[64];
            u32 pn = 0;
            if (lpgi_sa_app(path, &pn, sizeof(path), SV0_DIR) &&
                lpgi_sa_app(path, &pn, sizeof(path), "/") &&
                lpgi_sa_app(path, &pn, sizeof(path), out->entries[i].gba_id) &&
                lpgi_sa_app(path, &pn, sizeof(path), ".sav")) {
                path[pn] = 0;
                u32 fnv = 0;
                s64 sz = lpgi_read_fnv(G, path, scratch, scratch_bytes, &fnv);
                if (sz >= 0) {
                    out->entries[i].sv0_bytes = (u32)sz;
                    out->entries[i].sv0_fnv32 = fnv;
                    out->entries[i].sv0_sav_read_ok = 1;
                    out->sv0_sav_read_ok++;
                    out->sv0_bytes_total += (u32)sz;
                } else {
                    out->sv0_sav_read_fail++;
                }
            } else {
                out->sv0_sav_read_fail++;
            }
        }
        /* .hdr */
        if (out->entries[i].sv0_hdr_discovered) {
            char path[64];
            u32 pn = 0;
            if (lpgi_sa_app(path, &pn, sizeof(path), SV0_DIR) &&
                lpgi_sa_app(path, &pn, sizeof(path), "/") &&
                lpgi_sa_app(path, &pn, sizeof(path), out->entries[i].gba_id) &&
                lpgi_sa_app(path, &pn, sizeof(path), ".hdr")) {
                path[pn] = 0;
                u32 fnv = 0;
                s64 sz = lpgi_read_fnv(G, path, scratch, scratch_bytes, &fnv);
                if (sz >= 0) {
                    out->entries[i].sv0_hdr_present = 1;
                    out->entries[i].sv0_hdr_fnv32   = fnv;
                    out->entries[i].sv0_hdr_read_ok = 1;
                    out->sv0_hdr_read_ok++;
                } else {
                    out->sv0_hdr_read_fail++;
                }
            } else {
                out->sv0_hdr_read_fail++;
            }
        }
    }

    /* ========= PASS 3: USB-mirror cross-check ======================
     *
     * The USB side is addressed via the universal save_storage API,
     * which the STAGE3_RECOVERY MOUNT_ON HW PASS has qualified for
     * reads. Missing mirrors are the expected initial state and set
     * LPGI_STATE_SV0_ONLY. USB-only entries are not discoverable
     * without a directory listing through save_storage (no API exposed
     * today) -- Phase 1 intentionally only probes USB for IDs we saw
     * on sv0, since that is the only authoritative discovery path
     * right now. */
    for (u32 i = 0; i < out->entry_count; i++) {
        char uid[17];
        if (!lpgi_derive_universal_id(out->entries[i].gba_id, uid)) {
            out->entries[i].universal_id[0] = 0;
            continue;
        }
        for (u32 c = 0; c < 17; c++) out->entries[i].universal_id[c] = uid[c];

        u32 usb_size = 0;
        int present = luaport_save_exists(G, D, "gba", uid, "battery.sav", &usb_size);
        if (present) {
            u32 got = 0;
            int rc = luaport_save_read(G, D, "gba", uid, "battery.sav",
                                       scratch, scratch_bytes, &got);
            if (rc == LPS_OK) {
                u32 fnv = lpgi_fnv1a32(scratch, got, 0x811C9DC5u);
                out->entries[i].usb_bytes = got;
                out->entries[i].usb_fnv32 = fnv;
                out->usb_sav_count++;
                out->usb_bytes_total += got;
            }
            else if (usb_size > 0) {
                out->entries[i].usb_bytes = usb_size;
                out->entries[i].usb_fnv32 = 0;
                out->usb_sav_count++;
                out->usb_bytes_total += usb_size;
            }
        }
    }

    /* Classify each entry. */
    for (u32 i = 0; i < out->entry_count; i++) {
        int has_sv0_sav = (out->entries[i].sv0_bytes > 0);
        int has_sv0_hdr = out->entries[i].sv0_hdr_present;
        int has_usb_sav = (out->entries[i].usb_bytes > 0);
        if (has_sv0_sav && has_usb_sav) {
            if (out->entries[i].sv0_bytes == out->entries[i].usb_bytes &&
                out->entries[i].sv0_fnv32 == out->entries[i].usb_fnv32) {
                out->entries[i].state = LPGI_STATE_MATCH;
                out->match_count++;
            } else {
                out->entries[i].state = LPGI_STATE_DIFF;
                out->diff_count++;
            }
        } else if (has_sv0_sav) {
            out->entries[i].state = LPGI_STATE_SV0_ONLY;
            out->sv0only_count++;
        } else if (has_usb_sav) {
            out->entries[i].state = LPGI_STATE_USB_ONLY;
            out->usbonly_count++;
        } else if (has_sv0_hdr) {
            out->entries[i].state = LPGI_STATE_SV0_HDR_ONLY;
        }
    }

    /* Status rollup. UNAVAILABLE (sv0 unreachable) is reported even if
     * usb_sav_count > 0 -- the operator needs to see that the sv0 side
     * is not being inspected. Otherwise LPGI_OK. */
    if (!out->sv0_available)
        out->status = LPGI_UNAVAILABLE;
    else
        out->status = LPGI_OK;
    return out->status;
}

/* ---- FIX1 (Phase 3C0 FIX1): bounded companion-file slurp --------- *
 *
 * Open /savedata0/gba/<native_id>.hdr RO, read up to `cap` bytes, close.
 * Strict RO: no mkdir, no write, no plat_savedata_begin_write(). Reuses
 * the same resolved syscall pointers the main inventory probe uses. */
int luaport_gba_savedata_hdr_slurp(void *G, void *D,
                                   const char *native_id,
                                   unsigned char *out, u32 cap,
                                   u32 *out_bytes)
{
    if (out_bytes) *out_bytes = 0;
    if (!native_id || !out || cap == 0) return -1;      /* bad input */
    if (!lpgi_resolve_api(G, D))          return -2;    /* syscalls unresolvable */

    /* Build "/savedata0/gba/<native_id>.hdr" by hand -- bounded, no stdlib. */
    char path[64];
    const char prefix[] = "/savedata0/gba/";
    u32 pi = 0;
    for (u32 i = 0; prefix[i] && pi + 1 < sizeof(path); i++) path[pi++] = prefix[i];
    for (u32 i = 0; i < 16u && native_id[i] && pi + 1 < sizeof(path); i++) {
        char c = native_id[i];
        if (c == 0) break;
        path[pi++] = c;
    }
    const char suffix[] = ".hdr";
    for (u32 i = 0; suffix[i] && pi + 1 < sizeof(path); i++) path[pi++] = suffix[i];
    if (pi >= sizeof(path)) return -1;                   /* overflow */
    path[pi] = 0;

    s32 fd = (s32)NC(G, LPg.open, (u64)path, (u64)LPGI_O_RDONLY, 0, 0, 0, 0);
    if (fd < 0) return -3;                               /* open refused */
    s64 nr = (s64)NC(G, LPg.read, (u64)fd, (u64)out, (u64)cap, 0, 0, 0);
    NC(G, LPg.close, (u64)fd, 0, 0, 0, 0, 0);
    if (nr < 0) return -4;                               /* read refused */
    if (out_bytes) *out_bytes = (u32)nr;
    return 0;
}
