/* LUAp0rt read-only USB ROM source, isolated integration candidate.
 *
 * Protocol reference: GhostLdr v1.0.0 native/ext/src/approot.c, USB map.
 * This implementation is independent and intentionally narrower:
 *   - one mounted drive, at the LUAp0rt-owned /luaport_usb mount point;
 *   - USB_SELECT_FIX1: the drive is chosen by CONTENT, not by its place in the
 *     device list. Each listed drive is mapped in turn and kept only if it
 *     holds LUAp0rt's interface pack (usb_is_luaport, read-only). A drive that
 *     does not is released again with the service's own RequestUnmap -- only
 *     the mapping this call made, never an existing one -- and the next drive
 *     is tried only when that release is confirmed. No LUAp0rt drive, or a
 *     release that cannot be confirmed: not mounted, so nothing writes to it;
 *   - USB_DIR_V1: the pack is looked for in the drive's root (legacy layout)
 *     and, through the same root mapping, in the drive's LUAp0rt folder
 *     (standard layout, rom_storage.h). A drive of the second kind is released
 *     like any other drive that was not accepted, and then ITS LUAp0rt FOLDER
 *     is mapped at the mount point, so every LUAp0rt path stays what it is;
 *   - no unmounting another program's drive, no Term, no USB writes;
 *   - no HLE hooks, no replacement ELF or changes to the SWRR loader;
 *   - unexported map2 is NEVER called unless its exact function start and
 *     bounded extent are verified against the module unwind metadata.
 *
 * v4 proved mounting and directory discovery on PS5 FW 7.61.
 * v5 changes the mount point; that specific mapping is NOT yet hardware-tested.
 * Failure preserves the existing /temp0 ROM sources.
 */
#include "usbmount.h"
#include "library.h"
#include "rom_storage.h"
#include <stdio.h>

#define USB_STORAGE_NAME "libSceUsbStorage"
#define USB_MOUNT_PATH  LUAPORT_USB_MOUNT_POINT
#define USB_RC_NOT_INIT ((s32)0x80f40009)
#define USB_DEV_MAX 16
/* USB_SELECT_F2: before another drive is mapped, the rejected drive must be
 * SEEN to be off the mount point. FIX1_F1 asked for the mount point itself
 * to disappear, as the save-data service's does. On the second PS5 the USB
 * service left it in place after an unmap that returned 0 (F1-HW1), and
 * nothing in the reference asks for more: it maps the next drive at the
 * same path straight after the unmap. A directory that still exists says
 * nothing about the mapping, so F2 compares what the directory SHOWS: its
 * entries are counted while the rejected drive is mapped, and again after
 * the unmap. The mount point is clear (USB_CLEAR) when it is gone ("no such
 * file"), or when it is an empty directory -- at most "." and ".." -- and
 * that is not the count the drive itself gave. The same count as before, a
 * directory with entries, or any other error is NOT clear. The look is
 * repeated every 100 ms, at most 50 more times (5.0 s per rejected drive):
 * only to see the clear state arrive, never to go on without it.
 *
 * USB_SELECT_F2R1: a count is a count only when the listing was read to its
 * END (or to USB_LOOK_MAX entries). In F2 the listing helper ended a listing
 * the same way on a read error as at the end, so a directory that opened
 * but could not be read counted as empty, and one whose listing broke off
 * counted as short. The helper now answers such a listing with an ERROR
 * (library.h): a negative value that no count and no result of the open can
 * equal. And USB_CLEAR wants a count on BOTH sides of the comparison -- its
 * last term: the look made while the drive was mapped (seen) must not be an
 * error either; when it is one, the only thing that clears the mount point
 * is that it is gone (now < 0 can pass the first term only as "no such
 * file"). Where the map was refused nothing was mapped, so there is nothing
 * to compare with: seen is then USB_NOT_MAPPED, which is not an error and
 * which no count can equal. */
#define USB_RC_NO_ENT     ((s32)0x80020002)
#define USB_GONE_RECHECKS 50
#define USB_GONE_STEP_US  100000
#define USB_LOOK_MAX      16
#define USB_NOT_MAPPED    0x7fffffff
#define USB_CLEAR(now, seen) (((now) == USB_RC_NO_ENT || ((u32)(now) <= 2u && (now) != (seen))) && ((seen) >= 0 || (now) < 0))
_Static_assert(USB_LOOK_MAX <= 16, "library_list_dir counts strictly only up to 16 entries (library.h)");
/* USB_DIR_V1: the two looks agree on a count that an empty directory can have (see the selection loop). */
#define USB_TIE(now, seen) ((now) == (seen) && (u32)(now) <= 2u)

/* USB_DIR_V1. Where the interface pack is, by what stands at the mount point:
 *   USB_PACK_PATH     LUAp0rt's root does: the pack's own path, the one the loader opens. This is the legacy
 *                     drive's root, or the LUAp0rt folder of a standard drive once that folder is mapped.
 *   USB_PARENT_PACK   the ROOT of a standard-layout drive does: the same file, one folder down.
 * USB_PARENT_DIR is that folder as the storage service is asked for it ("/" is the drive's root). */
#define USB_PACK_PATH     LUAPORT_USB_ASSETS_DIR "/luaport_assets.pak"
#define USB_PARENT_DIR    "/" LUAPORT_USB_PARENT_DIR
#define USB_PARENT_PACK   USB_MOUNT_PATH USB_PARENT_DIR "/assets/luaport_assets.pak"
_Static_assert(__builtin_strcmp(USB_PARENT_PACK + sizeof(USB_MOUNT_PATH USB_PARENT_DIR) - 1, USB_PACK_PATH + sizeof(USB_MOUNT_PATH) - 1) == 0,
               "the pack has the same place under LUAp0rt's root in both layouts");

/* Layout from GhostLdr native/include/ghost.h; sizeof == 0x160. */
typedef struct {
    u64 size;
    char name[256];
    struct { u64 base; u32 size; u32 prot; } segs[4];
    u32 nsegs;
    u8 fingerprint[20];
} usb_module_info_t;

typedef struct {
    void *get_list, *get_info;
    void *init, *list, *map2, *unmap;
    void *open, *read, *close;
    u32 handle, device;
    int ready, session, mounted;
} usb_context_t;
static usb_context_t U;
/* Explicit status is visible on the PS5 diagnostics overlay: no UDP
 * listener or external logging process is required for USB fault isolation. */
static const char *g_usb_stage = "NOT ATTEMPTED";
static s32 g_usb_rc = 0;
static int g_usb_count = -1;
const char *usbmount_diagnostic(void) { return g_usb_stage; }
s32 usbmount_diagnostic_rc(void) { return g_usb_rc; }
int usbmount_diagnostic_drives(void) { return g_usb_count; }


static int str_eq(const char *a, const char *b)
{
    while (*a && *b && *a == *b) { a++; b++; }
    return !*a && !*b;
}
static int str_prefix(const char *s, const char *prefix)
{
    while (*prefix) if (*s++ != *prefix++) return 0;
    return 1;
}
static int name_is_usb(const char *name)
{
    return str_eq(name, USB_STORAGE_NAME) ||
           str_prefix(name, USB_STORAGE_NAME ".");
}

/* Only dereference frame metadata within readable segments of this module. */
static int readable(const usb_module_info_t *m, u64 p, u64 n)
{
    if (!n || p + n < p) return 0;
    for (u32 s = 0; s < m->nsegs && s < 4; ++s) {
        u64 b = m->segs[s].base, sz = m->segs[s].size;
        if ((m->segs[s].prot & 1) && p >= b && p - b <= sz && n <= sz - (p - b))
            return 1;
    }
    return 0;
}
static s32 rd_s32(const void *p) { s32 v; __builtin_memcpy(&v, p, 4); return v; }
static u32 rd_u32(const void *p) { u32 v; __builtin_memcpy(&v, p, 4); return v; }

/* True only if an unwind-table row names this precise candidate function
 * and the FDE's pc_begin/range agree. Never search code by byte pattern. */
static int valid_map2_start(const usb_module_info_t *mi, u64 candidate, u64 public_map)
{
    for (u32 s = 0; s < mi->nsegs && s < 4; ++s) {
        u64 base = mi->segs[s].base, size = mi->segs[s].size;
        if ((mi->segs[s].prot & 4) || !(mi->segs[s].prot & 1) || size < 20) continue;
        const u8 *h = (const u8 *)base;
        if (h[0] != 1 || h[1] != 0x1b || h[2] != 0x03 || h[3] != 0x3b) continue;
        u32 n = rd_u32(h + 8);
        /* Defend against malformed unwind data and avoid unbounded walks. */
        if (!n || n > 131072 || (u64)n > (size - 12) / 8) continue;
        for (u32 i = 0; i < n; ++i) {
            const u8 *entry = h + 12 + (u64)i * 8;
            u64 start = (u64)h + (s64)rd_s32(entry);
            if (start != candidate) continue;
            u64 fde = (u64)h + (s64)rd_s32(entry + 4);
            if (!readable(mi, fde, 16)) return 0;
            u64 pc = fde + 8 + (s64)rd_s32((const void *)(fde + 8));
            u32 len = rd_u32((const void *)(fde + 12));
            return pc == candidate && len >= 8 && candidate + len <= public_map;
        }
    }
    return 0;
}

/* USB_SELECT_F2, space only: compact shapes for calls this file makes many
 * times. usb_sym is the libkernel symbol lookup; usb_k (defined below) is
 * the native call with up to three arguments. Same calls, same arguments. */
static u64 usb_k(void *G, void *fn, u64 a, u64 b, u64 c);
static __attribute__((noinline)) void *usb_sym(void *G, void *D, const char *name)
{
    return resolve_sym(G, D, LIBKERNEL_HANDLE, name);
}

static int find_module_named(void *G, void *D, const char *requested, u32 *handle, usb_module_info_t *out)
{
    void *list = usb_sym(G, D, "sceKernelGetModuleList");
    void *info = usb_sym(G, D, "sceKernelGetModuleInfo");
    if (!list || !info) { g_usb_stage = "ENUM API UNAVAILABLE"; return -1; }   /* USB_DIR_V1: reported by "USB: off (...)" */
    u32 modules[256];
    u64 count = 0;
    s32 rc = (s32)usb_k(G, list, (u64)modules, 256, (u64)&count);
    if (rc || count > 256) {
        g_usb_stage = "MODULE ENUM FAILED"; g_usb_rc = rc;
        printf("USB: GetModuleList rc=0x%08x n=%lu\n", (unsigned)rc, (unsigned long)count);
        return -1;
    }
    for (u64 i = 0; i < count; ++i) {
        usb_module_info_t m = {0};
        m.size = sizeof(m);
        if ((s32)usb_k(G, info, (u64)modules[i], (u64)&m, 0) != 0) continue;
        m.name[255] = 0;
        if ((str_eq(requested, USB_STORAGE_NAME) ? name_is_usb(m.name) :
             (str_eq(m.name, requested) ||
              (str_prefix(m.name, requested) && m.name[__builtin_strlen(requested)] == '.'))) &&
            m.nsegs <= 4) {
            *handle = modules[i];
            *out = m;
            return 0;
        }
    }
    return 1; /* absent; caller decides whether a guarded load is permitted */
}

/* Normal system-module loading is an explicit opt-in, one-time attempt.
 * GhostLdr v1.0.0 uses the system path and sysmodule 0xd5 fallback;
 * neither call changes the boot chain, patches memory or touches files.
 * A failed load is reported rather than bypassing the missing service. */
static int ensure_storage_module(void *G, void *D, u32 *handle, usb_module_info_t *out)
{
    int found = find_module_named(G, D, USB_STORAGE_NAME, handle, out);
    if (found == 0) return 0;
    if (found < 0) return -1;

    g_usb_stage = "LOADING STORAGE MODULE";
    g_usb_rc = 0;
    void *load = usb_sym(G, D, "sceKernelLoadStartModule");
    if (load) {
        s32 start_result = 0;
        static const char module_path[] = "/system/common/lib/libSceUsbStorage.sprx";
        s32 rc = (s32)NC(G, load, (u64)module_path, 0, 0, 0, 0, (u64)&start_result);
        printf("USB: storage module system-path load rc=0x%08x start=0x%08x\n",
               (unsigned)rc, (unsigned)start_result);
        g_usb_rc = rc < 0 ? rc : start_result;
        found = find_module_named(G, D, USB_STORAGE_NAME, handle, out);
        if (found == 0) { g_usb_rc = 0; return 0; }
        if (found < 0) return -1;
    } else {
        printf("USB: sceKernelLoadStartModule unavailable\n");
    }

    /* Some FW/host combinations expose the storage service through the
     * public sysmodule loader instead of accepting the absolute path. */
    u32 sys_h = 0;
    usb_module_info_t sys_info = {0};
    int sys_found = find_module_named(G, D, "libSceSysmodule", &sys_h, &sys_info);
    if (sys_found == 0) {
        void *load_sys = resolve_sym(G, D, sys_h, "sceSysmoduleLoadModule");
        if (load_sys) {
            s32 rc = (s32)usb_k(G, load_sys, 0xd5, 0, 0);
            printf("USB: sceSysmoduleLoadModule(0xd5) rc=0x%08x\n", (unsigned)rc);
            g_usb_rc = rc;
            found = find_module_named(G, D, USB_STORAGE_NAME, handle, out);
            if (found == 0) { g_usb_rc = 0; return 0; }
            if (found < 0) return -1;
        } else {
            printf("USB: libSceSysmodule missing load export\n");
        }
    } else {
        printf("USB: libSceSysmodule not visible (status=%d)\n", sys_found);
    }
    g_usb_stage = !load && sys_found != 0 ? "MODULE LOADER UNAVAILABLE" :
                  "STORAGE MODULE LOAD FAILED";
    return -1;                                                     /* USB_DIR_V1: reported by "USB: off (...)" */
}

/* One shared call shape for the calls FIX1 adds or rewrites (up to three
 * arguments, the rest zero): the same native call, a smaller call site. */
static __attribute__((noinline)) u64 usb_k(void *G, void *fn, u64 a, u64 b, u64 c)
{
    return NC(G, fn, a, b, c, 0, 0, 0);
}

int usbmount_init(void *G, void *D)
{
    if (U.ready) return 0;
    g_usb_stage = "FINDING STORAGE MODULE";
    usb_module_info_t mi;
    u32 handle = 0;
    if (ensure_storage_module(G, D, &handle, &mi)) return -1;
    void *fn_init = resolve_sym(G, D, handle, "sceUsbStorageInit");
    void *fn_list = resolve_sym(G, D, handle, "sceUsbStorageGetDeviceList");
    void *fn_map  = resolve_sym(G, D, handle, "sceUsbStorageRequestMap");
    U.unmap       = resolve_sym(G, D, handle, "sceUsbStorageRequestUnmap");
    /* FIX1: the kernel's open/read/close are resolved and checked by
     * usbmount_mount before it calls this function (its content check needs
     * them first), so they are no longer resolved here. */
    if (!fn_init || !fn_list || !fn_map || !U.unmap) {
        g_usb_stage = "STORAGE API UNAVAILABLE";
        return -1;
    }
    u64 rm = (u64)fn_map, map2 = 0;
    static const u32 back[] = {0xa0, 0x90};
    for (unsigned i = 0; i < sizeof(back)/sizeof(back[0]); ++i) {
        if (rm > back[i] && valid_map2_start(&mi, rm - back[i], rm)) {
            map2 = rm - back[i];
            break;
        }
    }
    if (!map2) {
        g_usb_stage = "MAP2 NOT VERIFIED";
        return -1;
    }
    U.handle = handle;
    U.init = fn_init; U.list = fn_list; U.map2 = (void *)map2;
    U.ready = 1; g_usb_stage = "MAP2 VERIFIED";
    printf("USB: module=%u map2 validated (offset %lu); FW support still untested\n",
           handle, (unsigned long)(rm - map2));
    return 0;
}

/* Open path read-only, read up to n bytes from its start into buf, close it.
 * Returns the open's result (negative: not opened, *got untouched); *got is
 * what the read returned. The handle never outlives this function. */
static s32 usb_head(void *G, const char *path, void *buf, u32 n, s32 *got)
{
    s32 fd = (s32)usb_k(G, U.open, (u64)path, 0, 0);
    if (fd >= 0) {
        *got = (s32)usb_k(G, U.read, (u64)fd, (u64)buf, n);
        usb_k(G, U.close, (u64)fd, 0, 0);
    }
    return fd;
}

/* USB_SELECT_FIX1: is the directory now at the mount point LUAp0rt's drive?
 * Yes only if it holds the interface pack at its established place
 * (rom_storage.c luaport_assets_usb_path: the path the loader itself opens)
 * AND that file starts with the pack magic "LPAK" (assets.c). The size, the
 * music inside and the rest of the drive are not looked at, so the original,
 * the synthesized-music and any custom-music pack all pass. Read-only: one
 * open, one 4-byte read, one close. A bare roms/ or assets/ folder is NOT
 * enough, and a file of that name without the magic is not either (magic
 * starts as 0, so a missing file, a failed read or a short file all fail). */
static __attribute__((noinline)) int usb_is_luaport(void *G, const char *pack)
{
    u32 magic = 0;
    s32 got;
    usb_head(G, pack, &magic, 4, &got);
    return magic == 0x4B41504Cu; /* "LPAK" */
}

/* USB_SELECT_F2 / F2R1: one read-only look at the mount point. Answers
 *   >= 0   how many directory entries it shows, counted to the END of the
 *          listing ("." and ".." count; counting stops at USB_LOOK_MAX,
 *          which already says "not empty");
 *   < 0    the result of opening it, as the kernel gave it (0x80020002 =
 *          nothing there); or that it opened but its listing could not be
 *          read to the end: the failed read's result as 0xC002xxxx, or
 *          0xC0000000 for an entry that does not parse (library.h).
 * A failed read is never a count -- not 0 when the first read fails, not
 * the entries seen so far when a later one does. The read is given 8 bytes
 * less than the buffer, so the helper never looks outside it. The helper
 * opens, reads and closes; nothing is written. */
static __attribute__((noinline)) s32 usb_look(void *G, void *D)
{
    u8 buf[1024];
    return library_list_dir(G, D, USB_MOUNT_PATH, buf, sizeof(buf) - 8, USB_LOOK_MAX, 0, 0);
}

int usbmount_mount(void *G, void *D, const char *mount_point)
{
    if (!mount_point || !str_eq(mount_point, USB_MOUNT_PATH)) {
        g_usb_stage = "BAD MOUNT PATH";
        goto off;
    }
    /* Another stage of the host (or this frontend before a game) may have
     * already mapped this path. Never unmap it or claim ownership. FIX1: it
     * is reused only when it is the LUAp0rt drive; one that is not is left
     * exactly as found and USB stays off. */
    U.open = usb_sym(G, D, "sceKernelOpen");
    U.read = usb_sym(G, D, "sceKernelRead");
    U.close= usb_sym(G, D, "sceKernelClose");
    if (!U.open || !U.read || !U.close) { g_usb_stage = "STORAGE API UNAVAILABLE"; goto off; }
    if (library_open_probe(G, D, USB_MOUNT_PATH) >= 0) {
        if (!usb_is_luaport(G, USB_PACK_PATH)) { g_usb_stage = "FOREIGN MOUNT"; goto off; }
        U.mounted = 1; g_usb_stage = "EXISTING MOUNT VISIBLE";
        printf("USB: existing /luaport_usb mount is visible\n");
        return 0;
    }
    /* USB_DIR_V1 (code space): when the storage library cannot be used, the stage says why and the line at "off"
     * prints it. The four sentences that used to follow those stages, and said the same, are gone. */
    if (usbmount_init(G, D)) goto off;
    g_usb_stage = "LISTING USB DRIVES";
    u32 ids[USB_DEV_MAX] = {0};
    s32 count = 0;
    s32 rc = (s32)usb_k(G, U.list, (u64)ids, (u64)&count, 0);
    if (rc == USB_RC_NOT_INIT && !U.session) {
        s32 irc = (s32)usb_k(G, U.init, 0, 0, 0);
        g_usb_rc = irc;
        printf("USB: sceUsbStorageInit rc=0x%08x\n", (unsigned)irc);
        if (irc) { g_usb_stage = "USB INIT REFUSED"; return -1; }
        U.session = 1; /* Never call Term: that would drop our USB mount. */
        count = 0;
        rc = (s32)usb_k(G, U.list, (u64)ids, (u64)&count, 0);
    } else if (!rc) {
        U.session = 1; /* Existing session; do not initialize it twice. */
    }
    g_usb_rc = rc;
    g_usb_count = count;
    printf("USB: GetDeviceList rc=0x%08x count=%d\n", (unsigned)rc, count);
    if (rc) { g_usb_stage = "DEVICE LIST REFUSED"; return -1; }
    if (count <= 0 || count > USB_DEV_MAX) { g_usb_stage = "NO USABLE USB DRIVE"; return -1; }

    /* USB_SELECT_FIX1. RequestMap2 is still the only call that maps a drive,
     * and it is still guarded by the unwind verification above. The drives
     * are tried in list order; when the first one is LUAp0rt's the service
     * sees exactly the calls it saw before FIX1 (one RequestMap2, no unmap). */
    g_usb_stage = "NO LUAP0RT DRIVE";
    for (s32 i = 0; i < count; ++i) {
        /* USB_DIR_V1: dir is the folder of this drive that is asked for. Always the root first, so a legacy drive
         * is handled by exactly the calls it was handled by before. */
        const char *dir = "/";
        int parent;
again:
        rc = (s32)usb_k(G, U.map2, ids[i], (u64)dir, (u64)USB_MOUNT_PATH);
        printf("USB: RequestMap2 id=%u path=%s rc=0x%08x\n",
               ids[i], USB_MOUNT_PATH, (unsigned)rc);
        if (!rc && usb_is_luaport(G, USB_PACK_PATH)) {
            U.device = ids[i]; U.mounted = 1; g_usb_stage = "MOUNTED OK";
            printf("USB: mounted device %u, read-only ROM provider ready\n", U.device);
            return 0;
        }
        /* Not LUAp0rt's. Count what the mount point shows while this drive
         * is still mapped (seen), then release exactly the mapping this call
         * just made (same id, same folder). A refused map left nothing to count
         * or release: seen stays USB_NOT_MAPPED. USB_SELECT_F2: the next
         * drive is mapped only when the mount point is then clear of this
         * one (USB_CLEAR). That is looked for at once and then, with a
         * 100 ms sleep before each further look, at most USB_GONE_RECHECKS
         * more times (without a sleep call the looks simply follow one
         * another). The unmap is issued once and never repeated; any result
         * of it other than 0 is final at once -- no look, no wait. A refused
         * unmap, a mount point that still shows what the drive showed, one
         * that shows entries, one that cannot be opened or cannot be read
         * to its end, or (F2R1) a drive whose own listing could not be read
         * to its end while it was mapped -- unless the mount point is gone
         * afterwards -- stops the selection with USB off: no other drive is
         * mapped and nothing is written anywhere. The line below carries
         * the raw answers in hex: seen=7fffffff = nothing was mapped;
         * now=ffffffff = not looked; c....... = opened, listing not read
         * to its end; 8002.... = the open's own error. */
        /* USB_DIR_V1: not accepted as mapped. If what is mapped is the drive's ROOT, look one folder down, still
         * read-only: does the LUAp0rt folder hold the pack (same file, same magic)? A folder of that name is not
         * enough -- an empty one, one with only games in it, or a file called LUAp0rt changes nothing below. When
         * it does hold the pack, this root mapping is released and checked exactly like any other rejected drive's
         * (nothing below is new), and only then is the folder, which is now known to exist, asked for.
         *
         * One case more, for such a drive only (USB_TIE). Its root can list exactly as many entries as the empty
         * directory that stays behind -- two, on a file system that lists no "." and "..": the LUAp0rt folder and
         * one more, which is what a freshly formatted drive holds. Then seen == now, and the counts cannot say
         * whether the root is still there. The pack can: it was read through this mapping a moment ago, so if the
         * same path now answers "no such file", the root is gone. Only that answer counts -- an open that works,
         * "not a directory" (the file is still there: the probe asks for a directory) or any other error leaves
         * the mount point not clear, and the wait goes on to its bound. Nothing else in the rule changes: a
         * listing that failed on either side, or a count above 2, is never a tie. */
        parent = !rc && !dir[1] && usb_is_luaport(G, USB_PARENT_PACK);
        s32 seen = USB_NOT_MAPPED, un = 0, now = -1;
        int clear = 0, rechecks = USB_GONE_RECHECKS;
        if (!rc) {
            seen = usb_look(G, D);
            un = (s32)usb_k(G, U.unmap, ids[i], (u64)dir, 0);
        }
        while (!un) {
            now = usb_look(G, D);
            clear = USB_CLEAR(now, seen) || (parent && USB_TIE(now, seen) && library_open_probe(G, D, USB_PARENT_PACK) == USB_RC_NO_ENT);
            if (clear || rechecks-- <= 0) break;
            void *us = usb_sym(G, D, "sceKernelUsleep");
            if (us) usb_k(G, us, USB_GONE_STEP_US, 0, 0);
        }
        printf("USB: not accepted; unmap rc=0x%08x seen=%x now=%x\n",
               (unsigned)un, (unsigned)seen, (unsigned)now);
        if (!clear) { g_usb_rc = un; g_usb_stage = "UNMAP FAILED"; break; }
        /* USB_DIR_V1: the mount point is clear of this drive's root. Map its LUAp0rt folder there and judge it by
         * the same content check, through the new mapping. One attempt: a folder mapping that is not accepted is
         * released like every other, and the next drive follows (parent is 0 for it: dir is no longer the root). */
        if (parent) {
            printf("USB: " LUAPORT_USB_PARENT_DIR " folder on device %u\n", ids[i]);
            dir = USB_PARENT_DIR;
            goto again;
        }
    }
off:
    printf("USB: off (%s)\n", g_usb_stage);
    return -1;
}

const char *usbmount_point(void) { return U.mounted ? USB_MOUNT_PATH : 0; }

int usbmount_read_probe(void *G, void *D)
{
    /* Optional harmless proof that the kernel's ordinary file reads work.
     * Logs only byte count, never contents. Missing file is not an error. */
    static const char path[] = USB_MOUNT_PATH "/roms/usb_test.txt";
    /* Only in the image that made the mount (as before FIX1, when the file
     * calls were resolved by usbmount_init alone): not on a reused mount. */
    if (!usbmount_point() || !U.ready) return 0;
    u8 buf[32];
    s32 n = 0;
    s32 fd = usb_head(G, path, buf, sizeof(buf), &n);
    if (fd < 0) { printf("USB: optional read probe absent (rc=0x%08x)\n", (unsigned)fd); return 0; }
    printf("USB: test.txt read-only probe read=%d bytes\n", n);
    return n > 0 ? 1 : -1;
}
