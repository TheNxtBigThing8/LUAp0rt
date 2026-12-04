#ifndef GUIREV2_LIBRARY_H
#define GUIREV2_LIBRARY_H

/* Real game-library enumeration for GUI REV3.x.
 *
 * REV3.8: a consumer's library is the union of an ORDERED LIST OF ROOTS
 * (USB mount candidates first, then the hardware-proven /temp0), each scanned
 * via sceKernelGetdents (with the "getdents" fallback -- the two-name pattern
 * from adapters/gba/m13store.c:42-48) and filtered by up to two
 * case-insensitive extensions (SNES accepts .sfc and .smc).
 *
 * FRONTEND_ACTIVE UI-06: NO FIXED GAME COUNT. REV3.21 stored 512 fixed
 * 337-byte game_entry_t records per library (x9 copies in .bss). Entries are
 * now COMPACT items (lib_item_t, 40 B) plus their original filename in a
 * string area, all inside one bounded memory POOL owned by the caller
 * (direct memory, allocated once at start-up). Each scan takes the pool's
 * free space, fills items upward and filenames downward, sorts the items by
 * normalized title (deterministic total order), compacts, and commits what
 * it used. The only limit is the pool's byte budget; when it is reached the
 * scan keeps COUNTING matches (n_found) so the UI can say so honestly.
 * library_t itself is a small header: copying it copies a view, not data.
 *
 * game_entry_t is still the drawing/launch interface: library_entry()
 * materializes one from an item into a small direct-mapped cache, valid
 * until the same cache line is reused (callers use it within one frame).
 *
 * HONESTY NOTES (unchanged): no fabricated entries; a root that cannot be
 * opened contributes 0 games and is reported as -1 in root_games[].
 */

#ifdef LUAPORT_UI_HOSTED
#include "tools/ui_harness_shim.h"   /* hosted regression build (tools/ui_harness.c) */
#else
#include "../../../../LUAp0rtRuntimePOC/LUAport_Reusable_Runtime_layer/runtime/core.h"
#endif

/* NAME: 60-char UPPERCASE truncated (that is all the UI column holds). */
#define GAME_NAME_MAX   60
#define LIB_MAX_ROOTS   6
#define LIB_BUCKETS     6          /* alphabetical sections, ui_logic.h UI_ALPHA_N */

typedef struct {
    char        name[GAME_NAME_MAX + 1];
    char        filename[256];    /* original case and full disk filename, not display label */
    u64         size;
    u32         accent;           /* color-wash for the placeholder cover */
    const char *dir;              /* root this entry was found under */
} game_entry_t;

#define LIB_ITEM_FAV        0x01u  /* frontend-only flag: this game is a favorite */
#define LIB_ITEM_SIZE_DONE  0x02u  /* size lookup attempted (lazy, see library_ensure_size) */
typedef struct {
    u64         art_key;          /* assets_art_key(name) -- identical to REV3.21 */
    u64         size;             /* 0 = unavailable */
    const void *cat;              /* catalog record (artc_meta) or 0; set by the caller's resolver */
    const char *title;            /* persistent display title from the resolver, or 0 (file name) */
    u32         fn_off;           /* filename offset in the library's string area */
    u32         accent;
    u16         fn_len;
    u8          root;             /* index into the source's roots[] */
    u8          flags;            /* LIB_ITEM_* */
    u8          bucket;           /* alphabetical section 0..5 */
    u8          pad[3];
} lib_item_t;

typedef struct {
    lib_item_t *items;            /* sorted by normalized title */
    const char *strs;             /* filename area (NUL-terminated strings) */
    int          n_games;         /* items indexed (what the UI shows) */
    int          n_found;         /* matching files seen (>= n_games; > when the pool was full) */
    int          truncated;       /* 1 when the pool budget stopped indexing */
    int          resolved;        /* 1 when getdents was found */
    const char  *dir;             /* caption for the panel (the source label) */
    const char  *getdents_name;   /* "sceKernelGetdents" | "getdents" | "(unresolved)" */
    int          n_roots;         /* roots attempted on the last scan */
    int          root_games[LIB_MAX_ROOTS];   /* per root: >=0 found, -1 not openable */
    s32          root_rc[LIB_MAX_ROOTS];      /* REV3.9: raw sceKernelOpen rc when -1 */
    const char  *roots[LIB_MAX_ROOTS];        /* the source's root strings (for game_entry_t.dir) */
    int          bucket_first[LIB_BUCKETS];   /* first sorted index of each section (-1 empty) */
    int          bucket_count[LIB_BUCKETS];
    u32          gen;             /* changes on every scan (entry cache identity) */
    u64          pool_bytes;      /* bytes of the pool this scan committed */
} library_t;

/* The pool: one bounded region, bump-committed per scan. */
void library_pool_init(void *mem, u64 bytes);
u64  library_pool_used(void);
u64  library_pool_size(void);

/* REV3.9 mount discovery (diagnostic only; no UI effect). */
typedef void (*lib_dirent_cb)(const char *name, int is_dir, void *ctx);
s32 library_open_probe(void *G, void *D, const char *path);
/* library_list_dir lists up to max entries of dir ("." and ".." included),
 * calling cb, when one is given, for each. It returns
 *   >= 0  the number of entries listed. USB_SELECT_F2R1: only when every
 *         read succeeded and every entry parsed, and the listing was read
 *         to its END (a read answering 0) or max entries were listed.
 *         (With max > 16 it can also mean that 16 reads were made; the
 *         function makes no more. A caller that needs a strict count passes
 *         max <= 16 -- every good read adds at least one entry -- and a
 *         dirbuf at least 8 bytes larger than dirbuf_cap, so that the
 *         length field of a cut-off entry is still inside the buffer.)
 *   < 0   never a count. One of:
 *         the OPEN's own result, when dir could not be opened (0x80020002
 *         = no such file);
 *         a READ's result with LIB_LIST_READ_ERR added (the kernel's
 *         0x8002xxxx becomes 0xC002xxxx), when dir opened but a read
 *         failed -- the first one, or a later one after entries had been
 *         listed;
 *         LIB_LIST_UNREAD | LIB_LIST_READ_ERR (0xC0000000), when an entry
 *         did not parse; the listing stops there;
 *         -1, when the file calls could not be resolved.
 * Before F2R1 a failed read or an unparsable entry ended or shortened the
 * listing silently and the entries listed so far were returned, so a
 * directory that opened but could not be read looked like an empty one.
 * The kernel's results never carry LIB_LIST_READ_ERR, so a failed READ
 * cannot be taken for the OPEN's "no such file", or for a count. */
#define LIB_LIST_UNREAD   ((s32)0x80000000)
#define LIB_LIST_READ_ERR 0x40000000
int library_list_dir(void *G, void *D, const char *dir,
                     void *dirbuf, u32 dirbuf_cap, int max,
                     lib_dirent_cb cb, void *ctx);

typedef struct {
    const char *roots[LIB_MAX_ROOTS];
    const char *ext1;
    const char *ext2;
    const char *label;
/* N64FE BACKEND BEGIN third extension */
#if GUIREV2_N64_FRONTEND
    const char *ext3;             /* N64: .v64 (NULL for every other system) */
#endif
/* N64FE BACKEND END */
} lib_source_t;

/* Optional title resolver used for the sort key and the section: returns a
 * display title for an item (e.g. the catalog name) or 0 to use the file
 * name. Also lets the caller fill item->cat. Called on the scanning thread. */
typedef const char *(*lib_title_fn)(void *ctx, lib_item_t *it, const char *upper_name);
void library_set_title_resolver(lib_title_fn fn, void *ctx);

/* Resolve syscalls once, reset `lib`, scan every root in `src` in order,
 * sort, and commit to the pool. Returns n_games, or -1 if syscalls could
 * not be resolved. Caller owns `dirbuf` (>= 0x2000 bytes recommended). */
int library_scan_sources(library_t *lib, void *G, void *D,
                         const lib_source_t *src,
                         void *dirbuf, u32 dirbuf_cap);

/* Materialize entry i (0 <= i < n_games) -- pointer valid for this frame. */
const game_entry_t *library_entry(const library_t *lib, int i);
/* Upper-cased display name of item i into out (GAME_NAME_MAX + 1). */
void library_item_name(const library_t *lib, int i, char *out);
/* Title used for sorting/sections (resolver title or upper-cased filename sans extension). */
void library_item_title(const library_t *lib, int i, char *out, int cap);
/* Index of the item with this art key, or -1 (linear; call on change, not per frame). */
int  library_find_key(const library_t *lib, u64 key);
/* UI-06: ROM sizes are no longer measured for every file at scan time
 * (open + lseek + close per ROM made large scans slow). The size of the game
 * the details panel shows is measured once, on demand. 1 if a size is known. */
int  library_ensure_size(library_t *lib, int i, void *G, void *D);

/* Read-only path for handing a selected ROM to its emulator adapter.
 * Rejects malformed names and truncation. 1 on success, 0 on failure. */
int library_game_path(const game_entry_t *game, char *out, u32 out_cap);

/* Deterministic accent color from a game name (hash-based). */
u32 library_accent_for(const char *name);

/* Hosted-test hook: scan from an in-memory list of filenames instead of
 * getdents (tools/ui_harness.c). names[] NUL-terminated strings. */
int library_build_from_names(library_t *lib, const lib_source_t *src, const char *const *names, const u64 *sizes, int count);

#endif
