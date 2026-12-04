/* REV3.11c bounded streaming artwork cache. See art_cache.h. SPDX: original. */
#include "art_cache.h"
#include "space_r2.h"
#include <stdio.h>

#define MAX_SLOTS 64
#define QUEUE_N   32

/* C4R1: packs keep their LPAK v1 format; what changed is the IN-MEMORY index.
 * REV3.11c kept each pack's raw 48-byte entry table in table memory and found
 * entries / catalog records by a linear scan, with a 4096-entry cap -- fine for
 * a few hundred games, not for thousands (every lookup walked the table, and
 * the 128 KB table budget held ~290 games). Now the table is read in chunks
 * and reduced to a 20-byte record per IMAGE entry (kind + 48-bit key parsed
 * from the "bx:<12 hex>" name, offset, size, w, h), sorted, and searched by
 * bisection; the catalog is sorted by key in place before any pointer to it is
 * handed out. Same validation as before: every entry must lie inside the
 * pack, an image is only requested when size >= w*h*4. Entries whose names do
 * not follow the image naming are counted and ignored, exactly as the old
 * lookup could never have found them. */
typedef struct { u32 key_lo, off, size; u16 key_hi, w, h; u8 kind, pad; } artc_ent_t;   /* 20 bytes */

/* C6: scalable USB artwork index ("gameidx1", LGIX v1). A pack written by the
 * C6 generator carries, as its FIRST entry (type 7), a per-game index sorted by
 * the 48-bit key: a 64-byte header, a fence (the first key of every block of
 * block_recs records) and n_games 320-byte records (the 256-byte catalog record
 * + the four image references). The console keeps only the fence in table
 * memory (8 bytes per block of up to 64 games); the catalogue stays on the
 * drive. Each game the library actually has is looked up ONCE (artc_resolve:
 * fence bisection in RAM, one pread of one block, bisection) on the boot /
 * scan / loader thread and pinned in a bounded resident table carved from the
 * same table memory; the render thread only ever reads that resident table.
 * Packs without "gameidx1" (C4R1..C5 generator, the shipped packs) keep the
 * C4R1 in-memory path below, unchanged. */
#define LGIX_MAGIC       0x5849474Cu                      /* "LGIX" */
#define LGIX_REC_BYTES   320u
#define LGIX_BLOCK_MAX   64u
#define LGIX_FENCE_MAX   4096u
#define LGIX_MAX_GAMES   (LGIX_BLOCK_MAX * LGIX_FENCE_MAX) /* 262,144 games per pack */
#define ARTC_DIM_MAX     4096u                            /* an image side beyond this is treated as corrupt */
#define K48              0xFFFFFFFFFFFFull
#define RES_NONE         0xFFFFFFFFu
typedef struct { u32 off, size; u16 w, h; } artc_ref_t;                                   /* 12 bytes */
typedef struct { artc_meta_t meta; artc_ref_t img[4]; u32 flags, rsv[3]; } lgix_rec_t;     /* 320 bytes on disk */
typedef struct { u32 magic, version, n_games, rec_bytes, block_recs, n_blocks, fence_off, recs_off, system, kinds, n_images, rsv[5]; } lgix_hdr_t;   /* 64 bytes */
typedef struct { artc_meta_t meta; artc_ref_t img[4]; } artc_res_t;                       /* 304 bytes resident */
typedef struct { u64 tag; u32 rec, pad; } artc_hslot_t;                                    /* 16 bytes */
_Static_assert(sizeof(artc_meta_t) == 256, "catalog record is 256 bytes");
_Static_assert(sizeof(lgix_rec_t) == LGIX_REC_BYTES, "LGIX record is 320 bytes");
_Static_assert(sizeof(lgix_hdr_t) == 64, "LGIX header is 64 bytes");
_Static_assert(sizeof(artc_res_t) == 304 && sizeof(artc_hslot_t) == 16, "resident layout");

typedef struct {
    s32 fd; u32 count; u32 n_meta; u32 ignored;
    const artc_ent_t  *ent;           /* in table_mem, sorted by (kind, key48) */
    const artc_meta_t *meta;          /* in table_mem, sorted by key48 */
    /* C6 LGIX (indexed) packs */
    int indexed; u32 total, n_games, block_recs, n_blocks, bad_blocks, bad_refs;
    u64 recs_at;                      /* absolute pack offset of record 0 */
    const u64 *fence;                 /* in table_mem: n_blocks first keys */
} artc_sys_t;

typedef struct {
    volatile int state;               /* 0 free, 1 loading, 2 ready */
    int pool; u32 cap;                /* 0 = covers, 1 = hero plates */
    int sys, kind; u64 key;
    u32 last_use, ready_frame;
    u32 off, size, w, h;
    u8 *mem;
    asset_img_t img;
    u32 dom;                          /* dominant colour, computed by the loader after the read */
} artc_slot_t;

static struct {
    artc_ops_t ops;
    artc_sys_t sys[ARTC_SYSTEMS];
    artc_slot_t slot[MAX_SLOTS]; u32 nslots, slot_bytes;
    u8 *tmem; u32 tcap, tused;
    volatile u32 q_head, q_tail; u32 q[QUEUE_N];   /* slot indices to load */
    volatile int stop, done, mode;
    u32 hits, misses, loads, evictions, frame;
    void (*job_fn)(void *); void *job_arg; volatile int job_state;   /* 0 none, 1 pending, 2 done */
    /* C6 resident game table (insert-only open addressing; one writer at a time, lock-free readers) */
    volatile int store_state;                         /* 0 not created, 1 ready, -1 no memory */
    artc_hslot_t *h; u32 h_n, keys_n, keys_cap;
    artc_res_t *res; u32 res_n, res_cap;
    lgix_rec_t *blk; int blk_sys; u32 blk_no; int blk_ok;   /* one-block read buffer (table memory) */
    volatile int rlock; u32 full_logged, rd_n; u64 rd_bytes;
} C;

static int name_eq(const char *a, const char *b) { for (int i = 0; i < 16; i++) { if (a[i] != b[i]) return 0; if (!a[i]) return 1; } return 1; }
/* inverse of the REV3.11c make_name(): "bx:" / "sn:" / "tt:" / "hr:" + 12 lower-case hex digits, NUL */
static int parse_name(const char *nm, int *kind, u64 *key48) {
    static const char kc[4][2] = { {'b','x'}, {'s','n'}, {'t','t'}, {'h','r'} };
    int k = -1;
    for (int i = 0; i < 4; i++) if (nm[0] == kc[i][0] && nm[1] == kc[i][1]) k = i;
    if (k < 0 || nm[2] != ':' || nm[15] != 0) return 0;
    u64 v = 0;
    for (int i = 3; i < 15; i++) {
        char c = nm[i]; int d = (c >= '0' && c <= '9') ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : -1;
        if (d < 0) return 0;
        v = (v << 4) | (u64)d;
    }
    *kind = k; *key48 = v;
    return 1;
}
static inline u64 ent_key(const artc_ent_t *e) { return ((u64)e->key_hi << 32) | e->key_lo; }
static inline int ent_less(const artc_ent_t *a, const artc_ent_t *b) {
    if (a->kind != b->kind) return a->kind < b->kind;
    if (ent_key(a) != ent_key(b)) return ent_key(a) < ent_key(b);
    return a->off < b->off;                                                    /* deterministic for duplicate names */
}
static void ent_sift(artc_ent_t *v, u32 start, u32 end) {
    u32 root = start;
    for (;;) {
        u32 c = 2 * root + 1; if (c > end) return;
        u32 sw = root;
        if (ent_less(&v[sw], &v[c])) sw = c;
        if (c + 1 <= end && ent_less(&v[sw], &v[c + 1])) sw = c + 1;
        if (sw == root) return;
        artc_ent_t t = v[root]; v[root] = v[sw]; v[sw] = t; root = sw;
    }
}
static void ent_sort(artc_ent_t *v, u32 n) {
    if (n < 2) return;
    for (u32 s = (n - 2) / 2 + 1; s-- > 0;) ent_sift(v, s, n - 1);
    for (u32 e = n - 1; e > 0; e--) { artc_ent_t t = v[0]; v[0] = v[e]; v[e] = t; ent_sift(v, 0, e - 1); }
}
static inline u64 meta_key(const artc_meta_t *m) { return m->key & 0xFFFFFFFFFFFFull; }
static void meta_swap(artc_meta_t *a, artc_meta_t *b) { artc_meta_t t = *a; *a = *b; *b = t; }
static void meta_sift(artc_meta_t *v, u32 start, u32 end) {
    u32 root = start;
    for (;;) {
        u32 c = 2 * root + 1; if (c > end) return;
        u32 sw = root;
        if (meta_key(&v[sw]) < meta_key(&v[c])) sw = c;
        if (c + 1 <= end && meta_key(&v[sw]) < meta_key(&v[c + 1])) sw = c + 1;
        if (sw == root) return;
        meta_swap(&v[root], &v[sw]); root = sw;
    }
}
static void meta_sort(artc_meta_t *v, u32 n) {
    if (n < 2) return;
    for (u32 s = (n - 2) / 2 + 1; s-- > 0;) meta_sift(v, s, n - 1);
    for (u32 e = n - 1; e > 0; e--) { meta_swap(&v[0], &v[e]); meta_sift(v, 0, e - 1); }
}

int artc_init(const artc_ops_t *ops, void *slot_mem, u32 slots, u32 slot_bytes, void *table_mem, u32 table_bytes) {
    C.ops = *ops; C.nslots = slots > MAX_SLOTS ? MAX_SLOTS : slots; C.slot_bytes = slot_bytes;
    C.tmem = (u8 *)table_mem; C.tcap = table_bytes; C.tused = 0;
    for (u32 i = 0; i < C.nslots; i++) { C.slot[i].state = 0; C.slot[i].pool = 0; C.slot[i].cap = slot_bytes; C.slot[i].mem = (u8 *)slot_mem + (u64)i * slot_bytes; }
    for (int s = 0; s < ARTC_SYSTEMS; s++) {
        artc_sys_t *S = &C.sys[s];
        S->fd = -1; S->count = 0; S->n_meta = 0; S->ignored = 0; S->ent = 0; S->meta = 0;
        S->indexed = 0; S->total = S->n_games = S->block_recs = S->n_blocks = S->bad_blocks = S->bad_refs = 0; S->recs_at = 0; S->fence = 0;
    }
    C.q_head = C.q_tail = 0; C.stop = 0; C.done = 0; C.mode = ARTC_OFF; C.hits = C.misses = C.loads = C.evictions = 0;
    C.store_state = 0; C.h = 0; C.h_n = C.keys_n = C.keys_cap = 0; C.res = 0; C.res_n = C.res_cap = 0;
    C.blk = 0; C.blk_sys = -1; C.blk_no = 0; C.blk_ok = 0; C.rlock = 0; C.full_logged = 0; C.rd_n = 0; C.rd_bytes = 0;
    return slot_mem && table_mem && C.nslots > 0;
}

int artc_init_hero_pool(void *mem, u32 slots, u32 slot_bytes) {
    if (!mem || !slots) return 0;
    u32 n = 0;
    for (u32 i = 0; i < slots && C.nslots < MAX_SLOTS; i++, n++) {
        artc_slot_t *s = &C.slot[C.nslots++];
        s->state = 0; s->pool = 1; s->cap = slot_bytes; s->mem = (u8 *)mem + (u64)i * slot_bytes;
    }
    return (int)n;
}

static inline u32 align64(u32 v) { return (v + 63u) & ~63u; }

/* C6: open a pack whose first entry is the LGIX game index. Only the 64-byte
 * header and the fence are read; nothing is committed unless all checks pass. */
static int open_indexed(int sys, s32 fd, const char *path, u32 total, const asset_entry_t *E0) {
    artc_sys_t *S = &C.sys[sys];
    lgix_hdr_t H; const char *why = 0; u64 nb = 0;
    if (C.store_state != 0) why = "late open";
    else if ((u64)E0->offset + E0->size > total || E0->size < sizeof H) why = "range";
    else if (C.ops.pread(C.ops.ctx, fd, &H, sizeof H, E0->offset) != (s64)sizeof H) why = "read";
    else if (H.magic != LGIX_MAGIC || H.version != 1 || H.rec_bytes != LGIX_REC_BYTES) why = "format";
    else if (H.n_games == 0 || H.n_games > LGIX_MAX_GAMES || H.block_recs == 0 || H.block_recs > LGIX_BLOCK_MAX) why = "geometry";
    else {
        nb = ((u64)H.n_games + H.block_recs - 1) / H.block_recs;
        if (nb != H.n_blocks || nb > LGIX_FENCE_MAX) why = "blocks";
        else if (H.fence_off < sizeof H || (u64)H.fence_off + nb * 8u > H.recs_off ||
                 (u64)H.recs_off + (u64)H.n_games * LGIX_REC_BYTES > E0->size) why = "layout";
    }
    u32 base = align64(C.tused);
    u64 need = nb * 8u + (C.blk ? 0u : 64u + (u64)LGIX_BLOCK_MAX * LGIX_REC_BYTES);
    if (!why && (u64)base + need > C.tcap) why = "table memory";
    u64 *F = (u64 *)(C.tmem + base);
    if (!why && C.ops.pread(C.ops.ctx, fd, F, nb * 8u, (u64)E0->offset + H.fence_off) != (s64)(nb * 8u)) why = "fence read";
    for (u64 i = 0; !why && i < nb; i++) if ((F[i] >> 48) || (i && F[i] <= F[i - 1])) why = "fence order";
    if (why) { printf("ART: %s game index refused (%s)\n", path, why); C.ops.close(C.ops.ctx, fd); return 0; }
    u32 used = base + (u32)(nb * 8u);
    if (!C.blk) { used = align64(used); C.blk = (lgix_rec_t *)(C.tmem + used); used += LGIX_BLOCK_MAX * LGIX_REC_BYTES; }
    C.tused = used;
    S->fd = fd; S->indexed = 1; S->total = total; S->n_games = H.n_games; S->block_recs = H.block_recs; S->n_blocks = (u32)nb;
    S->recs_at = (u64)E0->offset + H.recs_off; S->fence = F; S->bad_blocks = S->bad_refs = 0;
    S->count = H.n_images; S->n_meta = H.n_games; S->ignored = 0; S->ent = 0; S->meta = 0;
    printf("ART: %s: LGIX v1 index, %u games (%u images), %u blocks of %u, fence %u B; %u bytes on disk (tables %u/%u bytes)\n",
           path, (unsigned)H.n_games, (unsigned)H.n_images, (unsigned)nb, (unsigned)H.block_recs, (unsigned)(nb * 8u), (unsigned)total, (unsigned)C.tused, (unsigned)C.tcap);
    return (int)H.n_games;
}

int artc_open_system(int sys, const char *path) {
    if (sys < 0 || sys >= ARTC_SYSTEMS || !C.ops.open) return 0;
    artc_sys_t *S = &C.sys[sys];
    s32 fd = C.ops.open(C.ops.ctx, path);
    if (fd < 0) { printf("ART: %s absent (rc 0x%08x) -- placeholder covers\n", path, (unsigned)fd); return 0; }
    u32 hdr[4];
    if (C.ops.pread(C.ops.ctx, fd, hdr, 16, 0) != 16 || hdr[0] != 0x4B41504Cu || hdr[1] != 1 || hdr[2] == 0 || hdr[2] > ARTC_MAX_PACK_ENTRIES) {
        printf("ART: %s bad header\n", path); C.ops.close(C.ops.ctx, fd); return 0;
    }
    u32 count = hdr[2], total = hdr[3];
    {   /* C6: a "gameidx1" first entry selects the scalable path (the rest of the table is never read) */
        asset_entry_t e0;
        if (C.ops.pread(C.ops.ctx, fd, &e0, sizeof e0, 16) != (s64)sizeof e0) { printf("ART: %s table read failed\n", path); C.ops.close(C.ops.ctx, fd); return 0; }
        if (e0.type == 7 && name_eq(e0.name, "gameidx1")) return open_indexed(sys, fd, path, total, &e0);
    }
    if (C.store_state != 0) { printf("ART: %s game index refused (%s)\n", path, "late open"); C.ops.close(C.ops.ctx, fd); return 0; }
    u32 base = (C.tused + 63) & ~63u, n = 0, ignored = 0;
    if (base > C.tcap) { printf("ART: %s no table memory left\n", path); C.ops.close(C.ops.ctx, fd); return 0; }
    artc_ent_t *E = (artc_ent_t *)(C.tmem + base);
    u32 cat_off = 0, cat_n = 0, cat_size = 0; int have_cat = 0;
    static asset_entry_t chunk[64];                                            /* the raw table is streamed, never kept */
    for (u32 i = 0; i < count; i += 64) {
        u32 m = count - i < 64 ? count - i : 64, bytes = m * (u32)sizeof(asset_entry_t);
        if (C.ops.pread(C.ops.ctx, fd, chunk, bytes, 16 + (u64)i * sizeof(asset_entry_t)) != (s64)bytes) {
            printf("ART: %s table read failed\n", path); C.ops.close(C.ops.ctx, fd); return 0;
        }
        for (u32 j = 0; j < m; j++) {
            const asset_entry_t *T = &chunk[j];
            if ((u64)T->offset + T->size > total) { printf("ART: %s entry %u out of range\n", path, (unsigned)(i + j)); C.ops.close(C.ops.ctx, fd); return 0; }
            int kind; u64 k48;
            if (T->type == 1 && parse_name(T->name, &kind, &k48)) {
                if ((u64)base + (u64)(n + 1) * sizeof(artc_ent_t) > C.tcap) {
                    printf("ART: %s index does not fit (%u image entries so far, table memory %u/%u bytes) -- pack refused\n", path, (unsigned)n, (unsigned)base, (unsigned)C.tcap);
                    C.ops.close(C.ops.ctx, fd); return 0;
                }
                artc_ent_t *e = &E[n++];
                e->key_lo = (u32)k48; e->key_hi = (u16)(k48 >> 32); e->kind = (u8)kind; e->pad = 0;
                e->off = T->offset; e->size = T->size; e->w = (u16)(T->w > 0xFFFF ? 0 : T->w); e->h = (u16)(T->h > 0xFFFF ? 0 : T->h);
            } else if (T->type == 6 && !have_cat && name_eq(T->name, "catalog2")) {
                have_cat = 1; cat_off = T->offset; cat_n = T->w; cat_size = T->size;
            } else ignored++;
        }
    }
    ent_sort(E, n);
    u32 used = base + n * (u32)sizeof(artc_ent_t);
    /* catalog2 -> table memory, sorted by key (pointers are handed out only after this) */
    u32 n_meta = 0; const artc_meta_t *meta = 0;
    if (have_cat && cat_n && cat_n <= ARTC_MAX_PACK_ENTRIES && (u64)cat_n * sizeof(artc_meta_t) <= cat_size) {   /* C6: u64 (a corrupt count could wrap the u32 product) */
        u32 mb = cat_n * (u32)sizeof(artc_meta_t), mneed = (used + 63) & ~63u;
        if ((u64)mneed + mb > C.tcap) {                                        /* C4R1: refuse the whole pack (nothing committed), never half of it */
            printf("ART: %s catalog %u bytes does not fit (table memory %u/%u bytes) -- pack refused\n", path, (unsigned)mb, (unsigned)used, (unsigned)C.tcap);
            C.ops.close(C.ops.ctx, fd); return 0;
        }
        else if (C.ops.pread(C.ops.ctx, fd, C.tmem + mneed, mb, cat_off) == (s64)mb) {
            meta_sort((artc_meta_t *)(C.tmem + mneed), cat_n);
            meta = (const artc_meta_t *)(C.tmem + mneed); n_meta = cat_n; used = mneed + mb;
        }
    }
    C.tused = used;
    S->fd = fd; S->count = n; S->ent = E; S->meta = meta; S->n_meta = n_meta; S->ignored = ignored;
    printf("ART: %s: %u entries (%u images indexed, %u other), %u catalog records, %u bytes on disk (tables %u/%u bytes)\n",
           path, (unsigned)count, (unsigned)n, (unsigned)ignored, (unsigned)n_meta, (unsigned)total, (unsigned)C.tused, (unsigned)C.tcap);
    return (int)n_meta;
}
LP_R2_STRIP
void artc_system_info(int sys, u32 *images, u32 *ignored, u32 *records) {
    const artc_sys_t *S = (sys >= 0 && sys < ARTC_SYSTEMS) ? &C.sys[sys] : 0;
    if (images) *images = S ? S->count : 0;
    if (ignored) *ignored = S ? S->ignored : 0;
    if (records) *records = S ? S->n_meta : 0;
}

/* ---- C6 resident game table ------------------------------------------------
 * Insert-only open addressing in table memory. Writers (artc_resolve) are
 * serialised by rlock and publish a slot by release-storing its tag after the
 * record is complete; readers (render thread) acquire-load the tag, so a
 * reader sees either nothing or a finished record. Nothing is ever removed or
 * moved, so artc_meta() pointers stay valid for the whole session. */
static inline u64 res_tag(int sys, u64 k48) { return (1ull << 63) | ((u64)(u32)sys << 48) | (k48 & K48); }
static inline u32 res_hash(u64 t) { t ^= t >> 33; t *= 0xff51afd7ed558ccdull; t ^= t >> 33; t *= 0xc4ceb9fe1a85ec53ull; t ^= t >> 33; return (u32)t; }
static const artc_hslot_t *res_slot(u64 tag) {
    if (__atomic_load_n(&C.store_state, __ATOMIC_ACQUIRE) != 1) return 0;
    u32 m = C.h_n - 1, i = res_hash(tag) & m;
    for (u32 p = 0; p < C.h_n; p++, i = (i + 1) & m) {
        u64 t = __atomic_load_n(&C.h[i].tag, __ATOMIC_ACQUIRE);
        if (t == 0) return 0;
        if (t == tag) return &C.h[i];
    }
    return 0;
}
static const artc_res_t *res_find(int sys, u64 key) {
    const artc_hslot_t *s = res_slot(res_tag(sys, key));
    return (s && s->rec != RES_NONE) ? &C.res[s->rec] : 0;
}
/* called once, under rlock, by the first lookup: everything after the packs' tables */
static void store_init(void) {
    u32 base = align64(C.tused);
    u64 avail = base < C.tcap ? (u64)C.tcap - base : 0;
    u32 n = 0;
    for (u64 t = 64; t <= (1u << 20); t <<= 1) { if (t * sizeof(artc_hslot_t) + (t / 4 * 3) * sizeof(artc_res_t) + 64 <= avail) n = (u32)t; else break; }
    if (!n) { printf("ART: no table memory for the resident table\n"); __atomic_store_n(&C.store_state, -1, __ATOMIC_RELEASE); return; }
    C.h = (artc_hslot_t *)(C.tmem + base);
    for (u32 i = 0; i < n; i++) { C.h[i].tag = 0; C.h[i].rec = RES_NONE; C.h[i].pad = 0; }
    C.h_n = n; C.keys_cap = n / 4 * 3; C.keys_n = 0;
    u32 rb = align64(base + n * (u32)sizeof(artc_hslot_t));
    u64 rc = ((u64)C.tcap - rb) / sizeof(artc_res_t);
    C.res = (artc_res_t *)(C.tmem + rb); C.res_cap = rc > C.keys_cap ? C.keys_cap : (u32)rc; C.res_n = 0;
    C.tused = rb + C.res_cap * (u32)sizeof(artc_res_t);
    printf("ART: resident table %u games, %u B (tables %u/%u bytes)\n",
           (unsigned)C.res_cap, (unsigned)(C.tused - base), (unsigned)C.tused, (unsigned)C.tcap);
    __atomic_store_n(&C.store_state, 1, __ATOMIC_RELEASE);
}
static inline u64 rec_key(const lgix_rec_t *r) { return r->meta.key; }
/* one game from the drive: fence bisection (RAM) -> one block pread -> bisection. 1 = found. */
static int idx_lookup(int sys, artc_sys_t *S, u64 k, lgix_rec_t *out) {
    u32 lo = 0, hi = S->n_blocks;
    while (lo < hi) { u32 mid = lo + (hi - lo) / 2; if (S->fence[mid] <= k) lo = mid + 1; else hi = mid; }
    if (lo == 0) return 0;                                                      /* below the first key */
    u32 b = lo - 1, first = b * S->block_recs, nrec = S->n_games - first < S->block_recs ? S->n_games - first : S->block_recs;
    if (!(C.blk_ok && C.blk_sys == sys && C.blk_no == b)) {
        u64 len = (u64)nrec * LGIX_REC_BYTES, off = S->recs_at + (u64)first * LGIX_REC_BYTES;
        C.blk_ok = 0; C.rd_n++; C.rd_bytes += len;
        if (C.ops.pread(C.ops.ctx, S->fd, C.blk, len, off) != (s64)len) { printf("ART: sys %d index read failed\n", sys); return 0; }
        int bad = rec_key(&C.blk[0]) != S->fence[b];
        for (u32 j = 0; !bad && j < nrec; j++) bad = (rec_key(&C.blk[j]) >> 48) || (j && rec_key(&C.blk[j]) <= rec_key(&C.blk[j - 1]));
        if (!bad && b + 1 < S->n_blocks) bad = rec_key(&C.blk[nrec - 1]) >= S->fence[b + 1];
        if (bad) { if (!S->bad_blocks++) printf("ART: sys %d index block %u corrupt\n", sys, (unsigned)b); return 0; }
        C.blk_sys = sys; C.blk_no = b; C.blk_ok = 1;
    }
    lo = 0; hi = nrec;
    while (lo < hi) { u32 mid = lo + (hi - lo) / 2; if (rec_key(&C.blk[mid]) < k) lo = mid + 1; else hi = mid; }
    if (lo >= nrec || rec_key(&C.blk[lo]) != k) return 0;
    *out = C.blk[lo];
    return 1;
}
static void str_term(char *s, u32 n) { s[n - 1] = 0; }
static void res_fill(artc_res_t *d, const lgix_rec_t *r, artc_sys_t *S) {
    d->meta = r->meta;
    str_term(d->meta.display, sizeof d->meta.display); str_term(d->meta.region, sizeof d->meta.region); str_term(d->meta.year, sizeof d->meta.year);
    str_term(d->meta.developer, sizeof d->meta.developer); str_term(d->meta.publisher, sizeof d->meta.publisher); str_term(d->meta.genre, sizeof d->meta.genre);
    for (int k = 0; k < 4; k++) {
        const artc_ref_t *x = &r->img[k];
        int want = (r->flags >> k) & 1;
        int ok = want && x->w && x->h && x->w <= ARTC_DIM_MAX && x->h <= ARTC_DIM_MAX &&
                 (u64)x->off + x->size <= S->total && (u64)x->size >= (u64)x->w * x->h * 4u;
        if (ok) d->img[k] = *x; else { d->img[k].off = d->img[k].size = 0; d->img[k].w = d->img[k].h = 0; if (want) S->bad_refs++; }
    }
}
static void res_lock(void)   { while (__atomic_exchange_n(&C.rlock, 1, __ATOMIC_ACQUIRE)) { if (C.ops.sleep_us) C.ops.sleep_us(C.ops.ctx, 100); } }
static void res_unlock(void) { __atomic_store_n(&C.rlock, 0, __ATOMIC_RELEASE); }

const artc_meta_t *artc_meta(int sys, u64 key) {
    if (sys < 0 || sys >= ARTC_SYSTEMS) return 0;
    const artc_sys_t *S = &C.sys[sys];
    if (S->indexed) { const artc_res_t *r = res_find(sys, key); return r ? &r->meta : 0; }   /* C6: resident table only, never the drive */
    u64 k = key & 0xFFFFFFFFFFFFull;                                            /* 48-bit, as the entry names */
    u32 lo = 0, hi = S->n_meta;
    while (lo < hi) { u32 mid = lo + (hi - lo) / 2; if (meta_key(&S->meta[mid]) < k) lo = mid + 1; else hi = mid; }
    return (lo < S->n_meta && meta_key(&S->meta[lo]) == k) ? &S->meta[lo] : 0;
}
/* the image entry for (sys, key, kind) as a value (legacy table or resident table); 1 = found */
static int find_entry(int sys, u64 key, int kind, artc_ent_t *out) {
    if (sys < 0 || sys >= ARTC_SYSTEMS || kind < 0 || kind > 3) return 0;
    const artc_sys_t *S = &C.sys[sys];
    u64 k = key & 0xFFFFFFFFFFFFull;
    if (S->indexed) {
        const artc_res_t *r = res_find(sys, key);
        if (!r || !r->img[kind].size) return 0;
        out->key_lo = (u32)k; out->key_hi = (u16)(k >> 32); out->kind = (u8)kind; out->pad = 0;
        out->off = r->img[kind].off; out->size = r->img[kind].size; out->w = r->img[kind].w; out->h = r->img[kind].h;
        return 1;
    }
    if (!S->ent) return 0;
    artc_ent_t want;
    want.kind = (u8)kind; want.key_lo = (u32)k; want.key_hi = (u16)(k >> 32); want.off = 0;
    u32 lo = 0, hi = S->count;
    while (lo < hi) { u32 mid = lo + (hi - lo) / 2; if (ent_less(&S->ent[mid], &want)) lo = mid + 1; else hi = mid; }
    if (lo < S->count && S->ent[lo].kind == kind && ent_key(&S->ent[lo]) == k) { *out = S->ent[lo]; return 1; }
    return 0;
}
int artc_has(int sys, u64 key, int kind) { artc_ent_t e; return find_entry(sys, key, kind, &e); }

int artc_resolve(int sys, u64 key) {
    if (sys < 0 || sys >= ARTC_SYSTEMS) return 0;
    artc_sys_t *S = &C.sys[sys];
    if (!S->indexed) return artc_meta(sys, key) != 0 || artc_has(sys, key, ARTC_BX);   /* legacy pack: already in memory */
    u64 k = key & K48, tag = res_tag(sys, k);
    int found = 0;
    res_lock();
    if (C.store_state == 0) store_init();
    if (C.store_state == 1) {
        const artc_hslot_t *hs = res_slot(tag);
        if (hs) found = hs->rec != RES_NONE;
        else if (C.keys_n >= C.keys_cap) {
            if (!C.full_logged++) printf("ART: resident table full (%u)\n", (unsigned)C.keys_n);
        } else {
            lgix_rec_t R; u32 ri = RES_NONE; int ok = 1;
            if (idx_lookup(sys, S, k, &R)) {
                if (C.res_n < C.res_cap) { ri = C.res_n++; res_fill(&C.res[ri], &R, S); found = 1; }
                else { ok = 0; if (!C.full_logged++) printf("ART: resident table full (%u)\n", (unsigned)C.res_n); }
            }
            if (ok) {                                                           /* hits AND misses are remembered: the render thread never asks the drive */
                u32 m = C.h_n - 1, i = res_hash(tag) & m;
                while (C.h[i].tag) i = (i + 1) & m;                             /* keys_cap < h_n: a free slot exists */
                C.h[i].rec = ri;
                __atomic_store_n(&C.h[i].tag, tag, __ATOMIC_RELEASE);
                C.keys_n++;
            }
        }
    }
    res_unlock();
    return found;
}
LP_R2_STRIP
int artc_system_indexed(int sys) { return sys >= 0 && sys < ARTC_SYSTEMS && C.sys[sys].indexed; }
void artc_resident_info(u32 *keys, u32 *cap, u32 *bytes, u32 *disk_reads, u64 *disk_bytes) {
    if (keys) *keys = C.store_state == 1 ? C.keys_n : 0;
    if (cap) *cap = C.store_state == 1 ? C.res_cap : 0;
    if (bytes) *bytes = C.store_state == 1 ? C.h_n * (u32)sizeof(artc_hslot_t) + C.res_cap * (u32)sizeof(artc_res_t) : 0;
    if (disk_reads) *disk_reads = C.rd_n;
    if (disk_bytes) *disk_bytes = C.rd_bytes;
}
LP_R2_STRIP
u32 artc_table_used(void) { return C.tused; }

static artc_slot_t *find_slot(int sys, u64 key, int kind) {
    for (u32 i = 0; i < C.nslots; i++) {
        artc_slot_t *s = &C.slot[i];
        if (s->state != 0 && s->sys == sys && s->kind == kind && s->key == key) return s;
    }
    return 0;
}
static artc_slot_t *alloc_slot(u32 frame, int pool) {
    artc_slot_t *best = 0;
    for (u32 i = 0; i < C.nslots; i++) if (C.slot[i].pool == pool && C.slot[i].state == 0) return &C.slot[i];
    for (u32 i = 0; i < C.nslots; i++) {
        artc_slot_t *s = &C.slot[i];
        if (s->pool != pool) continue;
        if (__atomic_load_n(&s->state, __ATOMIC_ACQUIRE) != 2) continue;        /* never evict a loading slot */
        if (s->last_use + 1 >= frame) continue;                                  /* used this/last frame */
        if (!best || s->last_use < best->last_use) best = s;
    }
    if (best) { best->state = 0; C.evictions++; }
    return best;
}
static int queue_push(u32 idx) {
    u32 h = C.q_head, t = C.q_tail;
    if (h - t >= QUEUE_N) return 0;
    C.q[h % QUEUE_N] = idx;
    __atomic_store_n(&C.q_head, h + 1, __ATOMIC_RELEASE);
    return 1;
}
static int queue_pop(u32 *idx) {
    u32 t = C.q_tail, h = __atomic_load_n(&C.q_head, __ATOMIC_ACQUIRE);
    if (t == h) return 0;
    *idx = C.q[t % QUEUE_N];
    __atomic_store_n(&C.q_tail, t + 1, __ATOMIC_RELEASE);
    return 1;
}
static void request(int sys, u64 key, int kind, u32 frame) {
    artc_ent_t ev, *e = &ev;
    if (!find_entry(sys, key, kind, &ev)) return;
    int pool = (kind == ARTC_HR) ? 1 : 0;
    if (e->w == 0 || e->h == 0 || (u64)e->size < (u64)e->w * e->h * 4u) return;   /* C6: u64 (32768 x 32768 x 4 wrapped to 0 in u32) */
    if (C.q_head - C.q_tail >= QUEUE_N) return;                                   /* queue full: try next frame */
    artc_slot_t *s = alloc_slot(frame, pool);
    if (!s || e->size > s->cap) return;
    s->sys = sys; s->kind = kind; s->key = key; s->off = e->off; s->size = e->size; s->w = e->w; s->h = e->h;
    s->last_use = frame; s->ready_frame = 0;
    __atomic_store_n(&s->state, 1, __ATOMIC_RELEASE);
    if (!queue_push((u32)(s - C.slot))) s->state = 0;
}

const asset_img_t *artc_get(int sys, u64 key, int kind, u32 frame, u32 *ready_frame) {
    C.frame = frame;
    artc_slot_t *s = find_slot(sys, key, kind);
    if (s) {
        s->last_use = frame;
        if (__atomic_load_n(&s->state, __ATOMIC_ACQUIRE) == 2) {
            C.hits++;
            if (!s->ready_frame) s->ready_frame = frame;
            if (ready_frame) *ready_frame = s->ready_frame;
            s->img.w = s->w; s->img.h = s->h; s->img.px = (const u32 *)s->mem;
            return &s->img;
        }
        return 0;                                                                /* still loading */
    }
    C.misses++;
    if (C.mode != ARTC_OFF) request(sys, key, kind, frame);
    return 0;
}
void artc_prefetch(int sys, u64 key, int kind, u32 frame) {
    if (C.mode == ARTC_OFF) return;
    artc_slot_t *s = find_slot(sys, key, kind);
    if (s) { s->last_use = frame; return; }
    request(sys, key, kind, frame);
}

u32 artc_dominant_color(const asset_img_t *im) {
    if (!im || !im->px || im->w < 8 || im->h < 8) return 0;
    u32 cnt[64]; u64 sr[64], sg[64], sb[64];
    for (int i = 0; i < 64; i++) { cnt[i] = 0; sr[i] = sg[i] = sb[i] = 0; }
    u32 step = im->w >= 256 ? 4 : 2;
    for (u32 y = im->h / 8; y < im->h - im->h / 8; y += step) {              /* skip the outer eighth: borders, ratings boxes */
        const u32 *row = im->px + (ptrdiff_t)y * im->w;
        for (u32 x = im->w / 8; x < im->w - im->w / 8; x += step) {
            u32 p = row[x]; if ((p >> 24) < 128) continue;
            u32 r = (p >> 16) & 0xFF, g = (p >> 8) & 0xFF, b = p & 0xFF;
            u32 mx = r > g ? (r > b ? r : b) : (g > b ? g : b), mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
            if (mx < 48 || mn > 220) continue;                                    /* near-black / near-white: not a hue */
            u32 w = 1 + (mx - mn) / 16;                                           /* saturated pixels weigh more */
            u32 bin = ((r >> 6) << 4) | ((g >> 6) << 2) | (b >> 6);
            cnt[bin] += w; sr[bin] += (u64)r * w; sg[bin] += (u64)g * w; sb[bin] += (u64)b * w;
        }
    }
    int best = -1; u32 bc = 0;
    for (int i = 0; i < 64; i++) if (cnt[i] > bc) { bc = cnt[i]; best = i; }
    if (best < 0 || bc < 16) return 0;
    u32 r = (u32)(sr[best] / cnt[best]), g = (u32)(sg[best] / cnt[best]), b = (u32)(sb[best] / cnt[best]);
    u32 mx = r > g ? (r > b ? r : b) : (g > b ? g : b), mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    if (mx - mn < 36) return 0;                                                   /* too grey to be a neon */
    /* neon-ise: push saturation, normalise brightness */
    s32 R = (s32)r, G = (s32)g, B = (s32)b, M = (s32)mn;
    R = M + (R - M) * 3 / 2; G = M + (G - M) * 3 / 2; B = M + (B - M) * 3 / 2;
    s32 m2 = R > G ? (R > B ? R : B) : (G > B ? G : B); if (m2 < 1) m2 = 1;
    R = R * 255 / m2; G = G * 255 / m2; B = B * 255 / m2;
    if (R < 0) R = 0;
    if (G < 0) G = 0;
    if (B < 0) B = 0;
    if (R > 255) R = 255;
    if (G > 255) G = 255;
    if (B > 255) B = 255;
    return ((u32)R << 16) | ((u32)G << 8) | (u32)B;
}
u32 artc_dominant(int sys, u64 key, int kind) {
    artc_slot_t *s = find_slot(sys, key, kind);
    if (!s || __atomic_load_n(&s->state, __ATOMIC_ACQUIRE) != 2) return 0;
    return s->dom;
}

static void load_one(u32 idx) {
    artc_slot_t *s = &C.slot[idx];
    artc_sys_t *S = &C.sys[s->sys];
    s64 n = C.ops.pread(C.ops.ctx, S->fd, s->mem, s->size, s->off);
    if (n == (s64)s->size) {
        asset_img_t tmp = { s->w, s->h, (const u32 *)s->mem };
        s->dom = (s->kind == ARTC_BX) ? artc_dominant_color(&tmp) : 0;          /* on the loader thread, before publishing */
        C.loads++; __atomic_store_n(&s->state, 2, __ATOMIC_RELEASE);
    }
    else { printf("ART: read %u bytes at %u failed (%ld)\n", (unsigned)s->size, (unsigned)s->off, (long)n); __atomic_store_n(&s->state, 0, __ATOMIC_RELEASE); }
}
static void *loader_thread(void *arg) {
    (void)arg; u32 idx;
    while (!C.stop) {
        if (__atomic_load_n(&C.job_state, __ATOMIC_ACQUIRE) == 1) { C.job_fn(C.job_arg); __atomic_store_n(&C.job_state, 2, __ATOMIC_RELEASE); }
        else if (queue_pop(&idx)) load_one(idx);
        else C.ops.sleep_us(C.ops.ctx, 2000);
    }
    C.done = 1; return 0;
}
void artc_start(void) {
    if (!C.nslots) { C.mode = ARTC_OFF; return; }
    if (C.ops.thread && C.ops.thread(C.ops.ctx, loader_thread, 0) == 0) C.mode = ARTC_THREADED;
    else C.mode = ARTC_SYNC;
}
void artc_tick(void) {
    if (C.mode != ARTC_SYNC) return;
    u32 idx; if (queue_pop(&idx)) load_one(idx);
}
int artc_mode(void) { return C.mode; }
void artc_stats(u32 *hits, u32 *misses, u32 *loads, u32 *evictions, u32 *resident) {
    u32 r = 0; for (u32 i = 0; i < C.nslots; i++) if (C.slot[i].state == 2) r++;
    if (hits) *hits = C.hits;
    if (misses) *misses = C.misses;
    if (loads) *loads = C.loads;
    if (evictions) *evictions = C.evictions;
    if (resident) *resident = r;
}
int artc_post_job(void (*fn)(void *), void *arg) {
    if (C.mode != ARTC_THREADED || !fn) return 0;
    if (__atomic_load_n(&C.job_state, __ATOMIC_ACQUIRE) == 1) return 0;
    C.job_fn = fn; C.job_arg = arg;
    __atomic_store_n(&C.job_state, 1, __ATOMIC_RELEASE);
    return 1;
}
int artc_job_done(void) { return __atomic_load_n(&C.job_state, __ATOMIC_ACQUIRE) != 1; }

void artc_stop(void) {
    if (C.mode == ARTC_THREADED) {
        C.stop = 1;
        for (int i = 0; i < 100 && !C.done; i++) C.ops.sleep_us(C.ops.ctx, 5000);
    }
    for (int s = 0; s < ARTC_SYSTEMS; s++) if (C.sys[s].fd >= 0) { C.ops.close(C.ops.ctx, C.sys[s].fd); C.sys[s].fd = -1; }
    C.mode = ARTC_OFF;
}
