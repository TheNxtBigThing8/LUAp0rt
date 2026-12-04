/* N64 R1 (EXPERIMENTAL, Claude 2026-11-27) -- the N64 image's own heap; see n64_heap.h. GPL-2.0-or-later.
 *
 * Build variants (one source, so the PC checks run the code the console runs):
 *   N64H_CONSOLE  the console image: the region is given by main.c (n64h_init) from the shim's arena; a request that
 *                 arrives before n64h_init falls back to the arena (rt_bump_malloc) and is never freed (as before)
 *   N64H_HOSTMAP  PC harness: the region is mmap'd on first use (glibc may allocate before main)
 *   N64H_BUMP     PC harness only: the OLD console behaviour (bump arena, free does nothing, realloc copies n bytes),
 *                 to reproduce Session G's growth on the PC
 * Every variant defines malloc, free, calloc, realloc, posix_memalign, memalign, aligned_alloc, malloc_usable_size.
 *
 * Chunk layout: [prev_size | head] payload...   head = size | flags; size includes the 16-byte header, multiple of 16.
 *   F_FREE   this chunk is free (then it sits in a bin and next/prev link it)
 *   F_PFREE  the previous chunk is free (then prev_size is valid)
 * Free chunks are always coalesced, so a free chunk never has a free neighbour. The region ends with a 16-byte
 * sentinel header of size 0 that is never free. */
#include <stddef.h>
#include <stdint.h>
#include "n64_heap.h"

void *memcpy(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);

#define N64H_EINVAL 22
#define N64H_ENOMEM 12

#ifdef N64H_BUMP
/* ------------------------------------------------------------------ OLD behaviour (PC reproduction only) ---- */
#include <sys/mman.h>
static unsigned char *B_base; static size_t B_size, B_pos;
static struct n64h_stats BS;
static void b_init(void)
{
    B_size = (size_t)256 << 20;
    void *m = mmap(0, B_size + ((size_t)64 << 20), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    B_base = m == MAP_FAILED ? 0 : (unsigned char *)m; BS.region = B_size;
}
void *malloc(size_t n)
{
    if (!B_base) b_init();
    size_t need = (n + 15) & ~(size_t)15;
    BS.n_malloc++;
    if (!B_base || need > B_size - B_pos) { BS.n_fail++; if (n > BS.largest_fail) BS.largest_fail = n; return 0; }
    void *p = B_base + B_pos; B_pos += need;
    BS.in_use = BS.peak = BS.high_water = B_pos;
    return p;
}
void free(void *p) { if (p) BS.n_free++; }
void *calloc(size_t n, size_t sz) { BS.n_calloc++; size_t t = n * sz; if (sz && t / sz != n) return 0; void *p = malloc(t); if (p) memset(p, 0, t); return p; }
void *realloc(void *p, size_t n) { BS.n_realloc++; void *q = malloc(n); if (q && p) memcpy(q, p, n); return q; }
int posix_memalign(void **out, size_t al, size_t n)
{
    BS.n_memalign++;
    if (al < sizeof(void *) || (al & (al - 1))) return N64H_EINVAL;
    void *p = malloc(n + al);
    if (!p) return N64H_ENOMEM;
    *out = (void *)(((uintptr_t)p + al - 1) & ~(uintptr_t)(al - 1));
    return 0;
}
void *memalign(size_t al, size_t n) { void *p = 0; return posix_memalign(&p, al < 16 ? 16 : al, n) ? 0 : p; }
void *aligned_alloc(size_t al, size_t n) { return memalign(al, n); }
size_t malloc_usable_size(void *p) { (void)p; return 0; }
int n64h_init(void *mem, size_t size) { (void)mem; (void)size; return 0; }
int n64h_ready(void) { return B_base != 0; }
void n64h_reset_marks(void) {}
void n64h_get_stats(struct n64h_stats *s) { *s = BS; s->free_bytes = s->largest_free = B_size - B_pos; }
int n64h_check(char *why, size_t why_n) { (void)why; (void)why_n; return 0; }

#else
/* ------------------------------------------------------------------ the R1 heap ------------------------------ */
#define HDR      16u
#define MINCHUNK 32u
#define F_FREE   1u
#define F_PFREE  2u
#define FLAGS    15u
#define SL_BITS  4u
#define SL_N     16u
#define FL_N     25u                      /* fl 0: exact 16-byte classes below 256; fl 1..24: msb 8..31 */
#define MAX_REQ  (((size_t)1 << 31) - 4096)

typedef struct chunk { size_t prev_size, head; struct chunk *next, *prev; } chunk;

#define CSIZE(c)  ((c)->head & ~(size_t)FLAGS)
#define AT(c, o)  ((chunk *)((char *)(c) + (o)))
#define MEMP(c)   ((void *)((char *)(c) + HDR))
#define CHUNKP(p) ((chunk *)((char *)(p) - HDR))

static struct {
    char *base, *end;                     /* end = the sentinel header */
    unsigned fl_map, sl_map[FL_N];
    chunk *bins[FL_N][SL_N];
    struct n64h_stats st;
} H;

static inline unsigned msb(size_t v) { return 63u - (unsigned)__builtin_clzll((unsigned long long)v); }
static inline void map_size(size_t s, unsigned *fl, unsigned *sl)
{
    if (s < 256) { *fl = 0; *sl = (unsigned)(s >> 4); return; }
    unsigned m = msb(s);
    *fl = m - 7u; *sl = (unsigned)(s >> (m - SL_BITS)) & (SL_N - 1u);
}
static void bin_insert(chunk *c)
{
    unsigned fl, sl; map_size(CSIZE(c), &fl, &sl);
    chunk *h = H.bins[fl][sl];
    c->next = h; c->prev = 0; if (h) h->prev = c;
    H.bins[fl][sl] = c; H.fl_map |= 1u << fl; H.sl_map[fl] |= 1u << sl;
}
static void bin_remove(chunk *c)
{
    unsigned fl, sl; map_size(CSIZE(c), &fl, &sl);
    if (c->prev) c->prev->next = c->next; else H.bins[fl][sl] = c->next;
    if (c->next) c->next->prev = c->prev;
    if (!H.bins[fl][sl]) { H.sl_map[fl] &= ~(1u << sl); if (!H.sl_map[fl]) H.fl_map &= ~(1u << fl); }
}
static chunk *bin_find(size_t s)          /* a free chunk of size >= s, or 0 */
{
    size_t r = s;
    if (s >= 256) r = s + ((size_t)1 << (msb(s) - SL_BITS)) - 1u;     /* round up: every chunk of the bin fits */
    unsigned fl, sl; map_size(r, &fl, &sl);
    if (fl >= FL_N) return 0;
    unsigned m = H.sl_map[fl] & (~0u << sl);
    if (!m) {
        unsigned f = fl + 1u < 32u ? H.fl_map & (~0u << (fl + 1u)) : 0u;
        if (!f) return 0;
        fl = (unsigned)__builtin_ctz(f); m = H.sl_map[fl];
    }
    return H.bins[fl][(unsigned)__builtin_ctz(m)];
}
static inline size_t req_size(size_t n)
{
    size_t s = (n + HDR + 15u) & ~(size_t)15u;
    return s < MINCHUNK ? MINCHUNK : s;
}
static inline int ours(const void *p) { return (const char *)p >= H.base + HDR && (const char *)p < H.end; }
static inline void note_alloc(chunk *c)       /* after in_use was raised: peak and high water */
{
    if (H.st.in_use > H.st.peak) H.st.peak = H.st.in_use;
    size_t hw = (size_t)((char *)c + CSIZE(c) - H.base); if (hw > H.st.high_water) H.st.high_water = hw;
}
/* c is allocated with size cs >= s: give back the tail [s, cs) when it is big enough to be a chunk */
static void trim(chunk *c, size_t s)
{
    size_t cs = CSIZE(c);
    if (cs - s < MINCHUNK) return;
    chunk *r = AT(c, s), *n = AT(c, cs);
    size_t rs = cs - s;
    c->head = s | (c->head & F_PFREE);
    H.st.in_use -= rs;
    if (n->head & F_FREE) { bin_remove(n); rs += CSIZE(n); n = AT(r, rs); }
    r->head = rs | F_FREE;
    n->prev_size = rs; n->head |= F_PFREE;
    bin_insert(r);
}
/* a valid allocated chunk of ours? (never trusts a bad pointer: a bad free is counted and ignored) */
static int valid_used(const void *p)
{
    if (((uintptr_t)p & 15u) || !ours(p)) return 0;
    chunk *c = CHUNKP(p);
    size_t cs = CSIZE(c);
    if (c->head & F_FREE) return 0;
    if (cs < MINCHUNK || (cs & 15u) || (char *)c + cs > H.end) return 0;
    if (AT(c, cs)->head & F_PFREE) return 0;
    return 1;
}

int n64h_init(void *mem, size_t size)
{
    uintptr_t b = ((uintptr_t)mem + 15u) & ~(uintptr_t)15u;
    if (!mem || size < 4096 || H.base) return -1;
    size -= (size_t)(b - (uintptr_t)mem); size &= ~(size_t)15u;
    H.base = (char *)b; H.end = H.base + size - HDR;
    chunk *c = (chunk *)H.base, *e = (chunk *)H.end;
    c->prev_size = 0; c->head = (size - HDR) | F_FREE;
    e->prev_size = size - HDR; e->head = F_PFREE;            /* sentinel: size 0, never free */
    bin_insert(c);
    H.st.region = size;
    return 0;
}
int n64h_ready(void) { return H.base != 0; }
void n64h_reset_marks(void) { H.st.peak = H.st.in_use; H.st.high_water = 0; }   /* tests: measure one phase */

#if defined(N64H_HOSTMAP)
#include <sys/mman.h>
static void lazy_init(void)
{
    size_t sz = (size_t)256 << 20;
    void *m = mmap(0, sz, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (m != MAP_FAILED) n64h_init(m, sz);
}
#define EARLY(n) (lazy_init(), H.base ? 0 : (void *)0)
#elif defined(N64H_CONSOLE)
void *rt_bump_malloc(size_t n);           /* the shim's arena, renamed for the N64 image only (Makefile) */
#define EARLY(n) rt_bump_malloc(n)
#else
#define EARLY(n) ((void *)0)
#endif

void *malloc(size_t n)
{
    if (!H.base) { void *e = EARLY(n); if (!H.base) return e; }
    H.st.n_malloc++;
    if (n > MAX_REQ) goto fail;
    size_t s = req_size(n);
    chunk *c = bin_find(s);
    if (!c) goto fail;
    bin_remove(c);
    size_t cs = CSIZE(c);
    chunk *n2 = AT(c, cs);
    c->head = cs | (c->head & F_PFREE);                       /* allocated (a free chunk never has F_PFREE) */
    n2->head &= ~(size_t)F_PFREE;
    H.st.in_use += cs;
    trim(c, s);
    note_alloc(c);                                            /* after the trim: the block as handed out */
    return MEMP(c);
fail:
    H.st.n_fail++; if (n > H.st.largest_fail) H.st.largest_fail = n;
    return 0;
}

void free(void *p)
{
    if (!p) return;
    if (!H.base || !ours(p)) { H.st.n_foreign_free++; return; }   /* arena memory from before n64h_init: kept */
    if (!valid_used(p)) { H.st.n_bad_free++; return; }
    H.st.n_free++;
    chunk *c = CHUNKP(p);
    size_t s = CSIZE(c);
    H.st.in_use -= s;
    chunk *n = AT(c, s);
    if (c->head & F_PFREE) { chunk *pv = AT(c, -(ptrdiff_t)c->prev_size); bin_remove(pv); s += CSIZE(pv); c = pv; }
    if (n->head & F_FREE) { bin_remove(n); s += CSIZE(n); }
    c->head = s | F_FREE;
    n = AT(c, s); n->prev_size = s; n->head |= F_PFREE;
    bin_insert(c);
}

void *calloc(size_t n, size_t sz)
{
    size_t t = n * sz;
    if (sz && t / sz != n) { H.st.n_fail++; return 0; }
    void *p = malloc(t);
    if (p) { H.st.n_calloc++; memset(p, 0, t); }
    return p;
}

void *realloc(void *p, size_t n)
{
    if (!p) return malloc(n);
    if (!n) { free(p); return 0; }
    H.st.n_realloc++;
    if (!H.base || !ours(p)) {               /* arena memory from before n64h_init: size unknown, copy n (as before) */
        void *q = malloc(n); if (q) memcpy(q, p, n); return q;
    }
    if (!valid_used(p)) { H.st.n_bad_free++; return 0; }
    if (n > MAX_REQ) { H.st.n_fail++; if (n > H.st.largest_fail) H.st.largest_fail = n; return 0; }
    chunk *c = CHUNKP(p);
    size_t s = req_size(n), cs = CSIZE(c);
    if (s <= cs) { trim(c, s); H.st.n_realloc_inplace++; return p; }
    chunk *nx = AT(c, cs);
    if ((nx->head & F_FREE) && cs + CSIZE(nx) >= s) {          /* grow into the free chunk that follows */
        size_t add = CSIZE(nx);
        bin_remove(nx);
        c->head = (cs + add) | (c->head & F_PFREE);
        AT(c, cs + add)->head &= ~(size_t)F_PFREE;
        H.st.in_use += add;
        trim(c, s);
        note_alloc(c);
        H.st.n_realloc_inplace++;
        return p;
    }
    void *q = malloc(n);
    if (!q) return 0;
    memcpy(q, p, cs - HDR);
    free(p);
    return q;
}

int posix_memalign(void **out, size_t al, size_t n)
{
    if (al < sizeof(void *) || (al & (al - 1))) return N64H_EINVAL;
    if (al <= 16) { void *p = malloc(n); if (!p) return N64H_ENOMEM; *out = p; return 0; }
    if (!H.base) {                                            /* before init: align inside an arena block */
        void *e = EARLY(n + al);
        if (!H.base) {
            if (!e) return N64H_ENOMEM;
            *out = (void *)(((uintptr_t)e + al - 1) & ~(uintptr_t)(al - 1));
            return 0;
        }
    }
    if (n > MAX_REQ || al > MAX_REQ / 2) { H.st.n_fail++; if (n > H.st.largest_fail) H.st.largest_fail = n; return N64H_ENOMEM; }
    void *raw = malloc(n + al + MINCHUNK);
    if (!raw) return N64H_ENOMEM;
    H.st.n_memalign++;
    chunk *c = CHUNKP(raw);
    if (!((uintptr_t)raw & (al - 1))) { trim(c, req_size(n)); *out = raw; return 0; }
    uintptr_t am = ((uintptr_t)raw + MINCHUNK + al - 1) & ~(uintptr_t)(al - 1);
    chunk *a = CHUNKP((void *)am);
    size_t lead = (size_t)((char *)a - (char *)c), cs = CSIZE(c);
    a->prev_size = lead; a->head = cs - lead;                 /* allocated; its predecessor is still "allocated" */
    c->head = lead | (c->head & F_PFREE);
    H.st.n_free--;                                            /* the lead piece is not a caller's free */
    free(MEMP(c));                                            /* the lead piece goes back (coalesces, flags a) */
    trim(a, req_size(n));
    *out = MEMP(a);
    return 0;
}
void *memalign(size_t al, size_t n) { void *p = 0; return posix_memalign(&p, al < sizeof(void *) ? sizeof(void *) : al, n) ? 0 : p; }
void *aligned_alloc(size_t al, size_t n) { return memalign(al, n); }
size_t malloc_usable_size(void *p) { return (p && H.base && valid_used(p)) ? CSIZE(CHUNKP(p)) - HDR : 0; }

void n64h_get_stats(struct n64h_stats *s)
{
    *s = H.st;
    s->free_bytes = H.st.region ? H.st.region - HDR - H.st.in_use : 0;
    s->largest_free = 0;
    if (H.fl_map) {
        unsigned fl = msb(H.fl_map);
        for (unsigned sl = SL_N; sl-- > 0;)
            if (H.sl_map[fl] & (1u << sl)) {
                for (chunk *c = H.bins[fl][sl]; c; c = c->next) if (CSIZE(c) > s->largest_free) s->largest_free = CSIZE(c);
                break;
            }
    }
}

#ifndef N64H_CONSOLE
/* PC diagnostics only: every chunk, in address order */
void n64h_walk(void (*cb)(void *p, size_t size, int is_free, void *ctx), void *ctx)
{
    if (!H.base) return;
    for (chunk *c = (chunk *)H.base; (char *)c < H.end; c = AT(c, CSIZE(c))) cb(MEMP(c), CSIZE(c), !!(c->head & F_FREE), ctx);
}
#endif

static int bad(char *why, size_t n, const char *m) { size_t i = 0; if (n) { for (; m[i] && i + 1 < n; i++) why[i] = m[i]; why[i] = 0; } return -1; }
int n64h_check(char *why, size_t why_n)
{
    if (!H.base) return bad(why, why_n, "not initialised");
    size_t used = 0, nfree = 0, prev = 0; int prev_free = 0;
    chunk *c = (chunk *)H.base;
    while ((char *)c < H.end) {
        size_t cs = CSIZE(c);
        if (cs < MINCHUNK || (cs & 15u) || (char *)c + cs > H.end) return bad(why, why_n, "chunk size out of range");
        if (!!(c->head & F_PFREE) != prev_free) return bad(why, why_n, "F_PFREE disagrees with the previous chunk");
        if (prev_free && c->prev_size != prev) return bad(why, why_n, "prev_size mismatch");
        if (c->head & F_FREE) {
            if (prev_free) return bad(why, why_n, "two adjacent free chunks");
            unsigned fl, sl; map_size(cs, &fl, &sl);
            chunk *b = H.bins[fl][sl]; while (b && b != c) b = b->next;
            if (!b) return bad(why, why_n, "free chunk missing from its bin");
            nfree++;
        } else used += cs;
        prev_free = !!(c->head & F_FREE); prev = cs;
        c = AT(c, cs);
    }
    if ((char *)c != H.end) return bad(why, why_n, "walk does not end at the sentinel");
    if (!!(c->head & F_PFREE) != prev_free) return bad(why, why_n, "sentinel F_PFREE disagrees");
    if (used != H.st.in_use) return bad(why, why_n, "in_use accounting mismatch");
    size_t inbins = 0;
    for (unsigned fl = 0; fl < FL_N; fl++) for (unsigned sl = 0; sl < SL_N; sl++) {
        int has = H.bins[fl][sl] != 0;
        if (has != !!(H.sl_map[fl] & (1u << sl))) return bad(why, why_n, "second-level bitmap mismatch");
        for (chunk *b = H.bins[fl][sl]; b; b = b->next) { if (!(b->head & F_FREE)) return bad(why, why_n, "allocated chunk in a bin"); inbins++; }
    }
    for (unsigned fl = 0; fl < FL_N; fl++) if (!!H.sl_map[fl] != !!(H.fl_map & (1u << fl))) return bad(why, why_n, "first-level bitmap mismatch");
    if (inbins != nfree) return bad(why, why_n, "bins hold a chunk the walk did not see");
    if (why_n) why[0] = 0;
    return 0;
}
#endif
