/* Real multi-root enumeration via sceKernelGetdents.
 * Mirrors the two-name resolution + loop pattern proven by the frozen GBA
 * adapter's m13store.c:42-71 and gba_library.c:103, adapted for a standalone
 * app that doesn't want the whole m13store struct. REV3.8 adds the ordered
 * root list and the optional second extension. FRONTEND_ACTIVE UI-06 replaces
 * the fixed 512-entry array with a pool-backed, sorted, compact index (see
 * library.h). */

#include "library.h"
#include "space_r2.h"
#include "ui_logic.h"

/* FreeBSD dirent layout -- the same one upload.lua's getdents walker uses:
 *   +0 u32 fileno  +4 u16 reclen  +6 u8 type (DT_REG 8, DT_DIR 4)  +7 u8 namlen  +8 name */
#define DT_REG   8
#define DT_DIR   4

static int streq_i(const char *a, const char *b, int n)
{
    for (int i = 0; i < n; i++) {
        char ca = a[i], cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca != cb) return 0;
    }
    return 1;
}

static int ends_with_i(const char *name, int nlen, const char *ext_dot)
{
    if (!ext_dot) return 0;
    int elen = 0;
    while (ext_dot[elen]) elen++;
    if (nlen < elen + 1) return 0;   /* must be strictly longer than ".gba" */
    return streq_i(name + nlen - elen, ext_dot, elen);
}
/* N64FE BACKEND BEGIN third extension: the scan's */
#if GUIREV2_N64_FRONTEND
static const char *lib_ext3;      /* the source being scanned (one scan at a time: the loader job / the hosted build) */
#endif
/* N64FE BACKEND END */

u32 library_accent_for(const char *name)
{
    /* FNV-1a 32 -- short, deterministic, no libc. */
    u32 h = 0x811C9DC5u;
    for (const u8 *p = (const u8 *)name; *p; p++)
        h = (h ^ *p) * 0x01000193u;
    static const u32 PAL[8] = {
        0xFF6A8BFFu, 0xFFA070FFu, 0xFF4AD3A0u, 0xFFF2B45Au,
        0xFF59C5FFu, 0xFFE86BB8u, 0xFF7A7CFFu, 0xFF8C3CFFu,
    };
    return PAL[h & 7u];
}

/* ------------------------------------------------------------------ pool -- */
#define LIB_FALLBACK_POOL (256u * 1024u)     /* only when no direct memory was handed over */
static u8  g_fallback_pool[LIB_FALLBACK_POOL] __attribute__((aligned(64)));
static struct { u8 *base; u64 size, used; } P;

void library_pool_init(void *mem, u64 bytes) { P.base = (u8 *)mem; P.size = mem ? bytes : 0; P.used = 0; }
static void pool_ready(void) { if (!P.base) { P.base = g_fallback_pool; P.size = LIB_FALLBACK_POOL; P.used = 0; } }
u64 library_pool_used(void) { return P.used; }
u64 library_pool_size(void) { pool_ready(); return P.size; }

static lib_title_fn g_title_fn; static void *g_title_ctx;
void library_set_title_resolver(lib_title_fn fn, void *ctx) { g_title_fn = fn; g_title_ctx = ctx; }

/* ---------------------------------------------------------- scan build -- */
typedef struct {
    library_t *lib;
    u8 *lo, *hi;          /* free region */
    u8 *str_lo;           /* strings grow down from hi */
    int n;                /* items written */
} build_t;

static void upper_name(const char *fn, int len, char *out) {
    int n = len > GAME_NAME_MAX ? GAME_NAME_MAX : len;
    for (int i = 0; i < n; i++) { char c = fn[i]; if (c >= 'a' && c <= 'z') c -= 32; out[i] = c; }
    out[n] = 0;
}
static u64 local_key(const char *name) {           /* only when no resolver is installed (hosted tests) */
    u64 h = 0xcbf29ce484222325ull;
    for (const u8 *p = (const u8 *)name; *p; p++) { h ^= *p; h *= 0x100000001b3ull; }
    return h;
}
static void build_begin(build_t *b, library_t *lib) {
    pool_ready();
    u64 off = (P.used + 63) & ~63ull;
    if (off > P.size) off = P.size;
    b->lib = lib; b->lo = P.base + off; b->hi = P.base + P.size; b->str_lo = b->hi; b->n = 0;
}
/* returns 1 indexed, 0 counted only (pool full) */
static int build_add(build_t *b, const char *fn, int fnlen, int root, u64 size) {
    library_t *lib = b->lib;
    lib->n_found++;
    if (fnlen > 255) fnlen = 255;
    u8 *item_end = b->lo + (u64)(b->n + 1) * sizeof(lib_item_t);
    if (lib->truncated || item_end + (u64)fnlen + 1 > b->str_lo) { lib->truncated = 1; return 0; }
    b->str_lo -= fnlen + 1;
    for (int i = 0; i < fnlen; i++) b->str_lo[i] = (u8)fn[i];
    b->str_lo[fnlen] = 0;
    lib_item_t *it = (lib_item_t *)b->lo + b->n;
    char nm[GAME_NAME_MAX + 1]; upper_name(fn, fnlen, nm);
    it->art_key = 0; it->cat = 0; it->title = 0; it->size = size; it->flags = size ? LIB_ITEM_SIZE_DONE : 0;
    it->fn_off = (u32)(b->hi - b->str_lo);           /* distance from the region end; rebased in build_end */
    it->fn_len = (u16)fnlen; it->root = (u8)root; it->accent = library_accent_for(nm);
    it->pad[0] = it->pad[1] = it->pad[2] = 0;
    const char *title = g_title_fn ? g_title_fn(g_title_ctx, it, nm) : 0;
    if (!g_title_fn) it->art_key = local_key(nm);
    it->title = (title && title[0]) ? title : 0;
    if (it->title) it->bucket = (u8)ui_alpha_bucket(it->title);
    else {
        char t[GAME_NAME_MAX + 1]; int k = 0, dot = -1;
        for (; nm[k]; k++) { t[k] = nm[k]; if (nm[k] == '.') dot = k; }
        t[k] = 0; if (dot > 0) t[dot] = 0;
        it->bucket = (u8)ui_alpha_bucket(t);
    }
    b->n++;
    return 1;
}

/* sort key text for item i (in the uncompacted or compacted state via strs) */
static void item_title_txt(const lib_item_t *it, const char *strs, char *out, int cap) {
    const char *s = it->title;
    int n = 0;
    if (s) { while (s[n] && n < cap - 1) { out[n] = s[n]; n++; } out[n] = 0; return; }
    const char *fn = strs + it->fn_off; int dot = -1;
    while (fn[n] && n < cap - 1 && n < GAME_NAME_MAX) { char c = fn[n]; if (c >= 'a' && c <= 'z') c -= 32; out[n] = c; if (c == '.') dot = n; n++; }
    out[n] = 0; if (dot > 0) out[dot] = 0;
}
static int item_cmp(const lib_item_t *a, const lib_item_t *b, const char *strs) {
    char ta[128], tb[128];
    item_title_txt(a, strs, ta, sizeof ta); item_title_txt(b, strs, tb, sizeof tb);
    int c = ui_title_cmp(ta, tb);
    if (c) return c;
    const u8 *p = (const u8 *)strs + a->fn_off, *q = (const u8 *)strs + b->fn_off;   /* deterministic tie-breaks */
    while (*p && *p == *q) { p++; q++; }
    if (*p != *q) return (int)*p - (int)*q;
    return (int)a->root - (int)b->root;
}
static void sift(lib_item_t *v, int start, int end, const char *strs) {
    int root = start;
    for (;;) {
        int child = 2 * root + 1;
        if (child > end) return;
        int sw = root;
        if (item_cmp(&v[sw], &v[child], strs) < 0) sw = child;
        if (child + 1 <= end && item_cmp(&v[sw], &v[child + 1], strs) < 0) sw = child + 1;
        if (sw == root) return;
        lib_item_t t = v[root]; v[root] = v[sw]; v[sw] = t;
        root = sw;
    }
}
static void heap_sort(lib_item_t *v, int n, const char *strs) {
    if (n < 2) return;
    for (int s = (n - 2) / 2; s >= 0; s--) sift(v, s, n - 1, strs);
    for (int e = n - 1; e > 0; e--) { lib_item_t t = v[0]; v[0] = v[e]; v[e] = t; sift(v, 0, e - 1, strs); }
}
static int bucket_of_cb(void *ctx, int i) { return ((const lib_item_t *)ctx)[i].bucket; }
static u32 g_gen_counter;
static void build_end(build_t *b) {
    library_t *lib = b->lib;
    lib_item_t *items = (lib_item_t *)b->lo;
    u64 sbytes = (u64)(b->hi - b->str_lo);
    u8 *dst = b->lo + (u64)b->n * sizeof(lib_item_t);
    for (u64 i = 0; i < sbytes; i++) dst[i] = b->str_lo[i];             /* compact: strings follow the items (dst <= src) */
    for (int i = 0; i < b->n; i++) items[i].fn_off = (u32)(sbytes - items[i].fn_off);
    lib->items = items; lib->strs = (const char *)dst; lib->n_games = b->n;
    heap_sort(items, b->n, lib->strs);
    ui_alpha_index(b->n, bucket_of_cb, items, lib->bucket_first, lib->bucket_count);
    u64 used = (u64)(dst + sbytes - P.base);
    lib->pool_bytes = used - (u64)(b->lo - P.base);
    P.used = used;
    lib->gen = ++g_gen_counter;
}
static void lib_reset(library_t *lib, const lib_source_t *src) {
    lib->items = 0; lib->strs = ""; lib->n_games = 0; lib->n_found = 0; lib->truncated = 0;
    lib->resolved = 0; lib->n_roots = 0; lib->pool_bytes = 0;
    for (int i = 0; i < LIB_MAX_ROOTS; i++) { lib->root_games[i] = 0; lib->root_rc[i] = 0; lib->roots[i] = src ? src->roots[i] : 0; }
    for (int b = 0; b < LIB_BUCKETS; b++) { lib->bucket_first[b] = -1; lib->bucket_count[b] = 0; }
    lib->dir = src ? src->label : 0;
    lib->gen = ++g_gen_counter;
}

/* ------------------------------------------------------------ syscalls -- */
static const int O_RDONLY    = 0;
static const int O_DIRECTORY = 0x20000;

static void *g_fn_lseek;                 /* REV3.12f: optional, for ROM sizes (0 when unresolved) */
static int resolve_fs(void *G, void *D, void **o, void **c, void **gd, const char **gdname)
{
    g_fn_lseek = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelLseek");
    *o  = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelOpen");
    *c  = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelClose");
    *gd = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelGetdents");
    *gdname = "sceKernelGetdents";
    if (!*gd) { *gd = resolve_sym(G, D, LIBKERNEL_HANDLE, "getdents"); *gdname = "getdents"; }
    if (!*gd) *gdname = "(unresolved)";
    return (*o && *c && *gd) ? 1 : 0;
}

s32 library_open_probe(void *G, void *D, const char *path)
{
    void *o, *c, *gd; const char *n;
    if (!resolve_fs(G, D, &o, &c, &gd, &n)) return -1;
    s32 fd = (s32)NC(G, o, (u64)path, (u64)(O_RDONLY | O_DIRECTORY), 0, 0, 0, 0);
    if (fd >= 0) NC(G, c, (u64)fd, 0, 0, 0, 0, 0);
    return fd;
}

int library_list_dir(void *G, void *D, const char *dir,
                     void *dirbuf, u32 dirbuf_cap, int max,
                     lib_dirent_cb cb, void *ctx)
{
    void *o, *c, *gd; const char *n;
    if (!resolve_fs(G, D, &o, &c, &gd, &n)) return -1;
    s32 fd = (s32)NC(G, o, (u64)dir, (u64)(O_RDONLY | O_DIRECTORY), 0, 0, 0, 0);
    if (fd < 0) return fd;
    int listed = 0;
    for (int outer = 0; outer < 16 && listed < max; outer++) {
        s32 nread = (s32)NC(G, gd, (u64)fd, (u64)dirbuf, (u64)dirbuf_cap, 0, 0, 0);
        /* F2R1 (library.h): 0 is the END of the listing. Below 0 the read FAILED, and that is the answer --
         * not the entries listed so far, and not 0 when it was the first read. */
        if (nread <= 0) { if (nread < 0) listed = (int)(nread | LIB_LIST_READ_ERR); break; }
        u8 *p = (u8 *)dirbuf, *end = p + nread;
        while (p < end && listed < max) {
            u16 reclen = *(u16 *)(p + 4);
            /* F2R1: an entry that does not parse (the same three tests as before) ends the listing with an
             * error. It used to be skipped together with the rest of this read. */
            if (reclen < 8 || reclen > (u32)(end - p) || p[7] > reclen - 8) { listed = (int)(LIB_LIST_UNREAD | LIB_LIST_READ_ERR); goto out; }
            u8 type = p[6], namlen = p[7];
            char name[64];
            int l = namlen > 63 ? 63 : namlen;
            for (int i = 0; i < l; i++) name[i] = (char)p[8 + i];
            name[l] = 0;
            if (cb) cb(name, type == DT_DIR, ctx);
            listed++;
            p += reclen;
        }
    }
out:
    NC(G, c, (u64)fd, 0, 0, 0, 0, 0);
    return listed;
}

/* Scan ONE root into the build. Returns matches seen, or the NEGATIVE raw
 * sceKernelOpen rc if the root could not be opened (not an error for the
 * union; the caller records it). UI-06: the getdents loop has no item
 * ceiling; it ends when the directory is exhausted. A runaway guard of
 * 1<<20 getdents calls protects against a filesystem that never returns 0. */
static int scan_root(build_t *b, void *G, void *fn_open, void *fn_close, void *fn_gd,
                     int root, const char *dir, const char *ext1, const char *ext2,
                     void *dirbuf, u32 dirbuf_cap)
{
    s32 fd = (s32)NC(G, fn_open, (u64)dir, (u64)(O_RDONLY | O_DIRECTORY), 0, 0, 0, 0);
    if (fd < 0) return (int)fd;
    int seen = 0;
    for (u32 outer = 0; outer < (1u << 20); outer++) {
        s32 nread = (s32)NC(G, fn_gd, (u64)fd, (u64)dirbuf, (u64)dirbuf_cap, 0, 0, 0);
        if (nread <= 0) break;
        u8 *p = (u8 *)dirbuf, *end = p + nread;
        while (p < end) {
            u16 reclen = *(u16 *)(p + 4);
            if (reclen < 8 || reclen > (u32)(end - p)) break;
            u8 type = p[6], namlen = p[7];
            if (namlen > reclen - 8) break;
            const char *name = (const char *)(p + 8);
            if (type == DT_REG && namlen > 0
/* N64FE BACKEND BEGIN third extension: scan */
#if GUIREV2_N64_FRONTEND
                && (ends_with_i(name, namlen, ext1) || ends_with_i(name, namlen, ext2) || ends_with_i(name, namlen, lib_ext3))) {
#else
/* N64FE BACKEND END */
                && (ends_with_i(name, namlen, ext1) || ends_with_i(name, namlen, ext2))) {
/* N64FE BACKEND BEGIN third extension: scan (end) */
#endif
/* N64FE BACKEND END */
                int bad = 0;                                   /* malformed names are skipped, never indexed */
                for (int i = 0; i < namlen; i++) { char ch = name[i]; if (ch == 0 || ch == '/' || ch == '\\') { bad = 1; break; } }
                if (!bad) { build_add(b, name, namlen, root, 0); seen++; }
            }
            p += reclen;
        }
    }
    NC(G, fn_close, (u64)fd, 0, 0, 0, 0, 0);
    return seen;
}

int library_scan_sources(library_t *lib, void *G, void *D,
                         const lib_source_t *src,
                         void *dirbuf, u32 dirbuf_cap)
{
    if (!lib) return -1;
    lib_reset(lib, src);
    if (!src || !src->roots[0]) { lib->getdents_name = "(unresolved)"; return 0; }

    void *fn_open, *fn_close, *fn_gd;
    if (!resolve_fs(G, D, &fn_open, &fn_close, &fn_gd, &lib->getdents_name)) return -1;
    lib->resolved = 1;

/* N64FE BACKEND BEGIN third extension: set */
#if GUIREV2_N64_FRONTEND
    lib_ext3 = src->ext3;
#endif
/* N64FE BACKEND END */
    build_t b; build_begin(&b, lib);
    for (int r = 0; r < LIB_MAX_ROOTS && src->roots[r]; r++) {
        lib->n_roots = r + 1;
        int rc = scan_root(&b, G, fn_open, fn_close, fn_gd, r, src->roots[r], src->ext1, src->ext2, dirbuf, dirbuf_cap);
        if (rc < 0) { lib->root_games[r] = -1; lib->root_rc[r] = (s32)rc; }
        else        { lib->root_games[r] = rc; lib->root_rc[r] = 0; }
    }
    build_end(&b);
    return lib->n_games;
}

LP_R2_STRIP
int library_build_from_names(library_t *lib, const lib_source_t *src, const char *const *names, const u64 *sizes, int count)
{
    lib_reset(lib, src);
    lib->resolved = 1; lib->getdents_name = "(hosted)"; lib->n_roots = 1;
    build_t b; build_begin(&b, lib);
    for (int i = 0; i < count; i++) {
        const char *nm = names[i]; int len = 0; while (nm[len]) len++;
/* N64FE BACKEND BEGIN third extension: hosted list */
#if GUIREV2_N64_FRONTEND
        if (len <= 0 || !(ends_with_i(nm, len, src ? src->ext1 : 0) || ends_with_i(nm, len, src ? src->ext2 : 0) || ends_with_i(nm, len, src ? src->ext3 : 0))) continue;
#else
/* N64FE BACKEND END */
        if (len <= 0 || !(ends_with_i(nm, len, src ? src->ext1 : 0) || ends_with_i(nm, len, src ? src->ext2 : 0))) continue;
/* N64FE BACKEND BEGIN third extension: hosted list (end) */
#endif
/* N64FE BACKEND END */
        int bad = 0; for (int k = 0; k < len; k++) if (nm[k] == '/' || nm[k] == '\\') bad = 1;
        if (bad) continue;
        if (build_add(&b, nm, len, 0, sizes ? sizes[i] : 0)) lib->root_games[0]++;
    }
    build_end(&b);
    return lib->n_games;
}

/* -------------------------------------------------------- entry access -- */
#define ENTRY_CACHE 64
static struct { const lib_item_t *it; u32 gen; game_entry_t e; } g_ec[ENTRY_CACHE];

LP_R2_STRIP
void library_item_name(const library_t *lib, int i, char *out) {
    const lib_item_t *it = &lib->items[i];
    upper_name(lib->strs + it->fn_off, it->fn_len, out);
}
LP_R2_STRIP
void library_item_title(const library_t *lib, int i, char *out, int cap) { item_title_txt(&lib->items[i], lib->strs, out, cap); }

const game_entry_t *library_entry(const library_t *lib, int i)
{
    static game_entry_t empty;
    if (!lib || i < 0 || i >= lib->n_games || !lib->items) { empty.name[0] = 0; empty.filename[0] = 0; empty.dir = 0; empty.size = 0; empty.accent = 0xFF6A8BFFu; return &empty; }
    const lib_item_t *it = &lib->items[i];
    int slot = i & (ENTRY_CACHE - 1);
    if (g_ec[slot].it == it && g_ec[slot].gen == lib->gen && g_ec[slot].e.size == it->size) return &g_ec[slot].e;
    game_entry_t *e = &g_ec[slot].e;
    const char *fn = lib->strs + it->fn_off; int n = it->fn_len > 255 ? 255 : it->fn_len;
    for (int k = 0; k < n; k++) e->filename[k] = fn[k];
    e->filename[n] = 0;
    upper_name(fn, n, e->name);
    e->size = it->size; e->accent = it->accent;
    e->dir = it->root < LIB_MAX_ROOTS ? lib->roots[it->root] : 0;
    g_ec[slot].it = it; g_ec[slot].gen = lib->gen;
    return e;
}

int library_find_key(const library_t *lib, u64 key) {
    if (!lib || !lib->items) return -1;
    for (int i = 0; i < lib->n_games; i++) if (lib->items[i].art_key == key) return i;
    return -1;
}

int library_ensure_size(library_t *lib, int i, void *G, void *D)
{
    if (!lib || i < 0 || i >= lib->n_games) return 0;
    lib_item_t *it = &lib->items[i];
    if (it->flags & LIB_ITEM_SIZE_DONE) return it->size != 0;
    it->flags |= LIB_ITEM_SIZE_DONE;                   /* one attempt per scan, success or not */
    void *o, *c, *gd; const char *n;
    if (!resolve_fs(G, D, &o, &c, &gd, &n) || !g_fn_lseek) return 0;
    char path[320];
    if (!library_game_path(library_entry(lib, i), path, sizeof path)) return 0;
    s32 fd = (s32)NC(G, o, (u64)path, (u64)O_RDONLY, 0, 0, 0, 0);
    if (fd < 0) return 0;
    s64 end = (s64)NC(G, g_fn_lseek, (u64)fd, 0, 2 /* SEEK_END */, 0, 0, 0);
    NC(G, c, (u64)fd, 0, 0, 0, 0, 0);
    if (end > 0) it->size = (u64)end;
    return it->size != 0;
}

/* ROM path handoff: use the unmodified filename, NOT the uppercase name used
 * for drawing. Never allow the ROM label to supply a path component. */
int library_game_path(const game_entry_t *g, char *out, u32 cap)
{
    if (!g || !g->dir || !out || !cap || !g->filename[0]) return 0;
    u32 n = 0;
    const char *p = g->dir;
    while (*p && n + 1 < cap) out[n++] = *p++;
    if (*p || n == 0) return 0;
    if (out[n - 1] != '/') { if (n + 1 >= cap) return 0; out[n++] = '/'; }
    p = g->filename;
    while (*p) {
        if (*p == '/' || *p == '\\' || *p == ':' || (p[0] == '.' && p[1] == '.')) return 0;
        if (n + 1 >= cap) return 0;
        out[n++] = *p++;
    }
    out[n] = 0;
    return 1;
}
