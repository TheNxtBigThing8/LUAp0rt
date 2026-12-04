/* V2 asset pack loader + blit + atlas text. See assets.h. */
#include "assets.h"
#include "space_r2.h"
#include <stdio.h>

static assets_alloc_fn g_alloc;
void assets_set_allocator(assets_alloc_fn fn) { g_alloc = fn; }

static u8  *g_pak;
static u32  g_pak_size;
static u32  g_count;
static const asset_entry_t *g_tab;

/* REV3.11: the artwork cache pack lives in its own slot */
static u8  *g_art;
static u32  g_art_size, g_art_count;
static const asset_entry_t *g_art_tab;

static int name_eq(const char *a, const char *b) {
    for (int i = 0; i < 16; i++) {
        if (a[i] != b[i]) return 0;
        if (!a[i]) return 1;
    }
    return 1;
}

static const asset_entry_t *find_in(const asset_entry_t *tab, u32 count, const char *name, u32 type) {
    if (!tab) return 0;
    for (u32 i = 0; i < count; i++)
        if (tab[i].type == type && name_eq(tab[i].name, name)) return &tab[i];
    return 0;
}
static const asset_entry_t *find(const char *name, u32 type) { return find_in(g_tab, g_count, name, type); }

int assets_ready(void) { return g_pak != 0; }
u32 assets_bytes(void) { return g_pak_size; }

static int load_pack(void *G, void *mmap_fn, void *fn_open, void *fn_read, void *fn_close,
                     const char *path, const char *tag, u8 **out_buf, u32 *out_size, u32 *out_count, const asset_entry_t **out_tab)
{
    *out_buf = 0; *out_tab = 0; *out_count = 0; *out_size = 0;
    if (!mmap_fn || !fn_open || !fn_read || !fn_close) { printf("%s: syscalls unresolved\n", tag); return 0; }

    s32 fd = (s32)NC(G, fn_open, (u64)path, 0 /* O_RDONLY */, 0, 0, 0, 0);
    if (fd < 0) { printf("%s: %s not found (rc 0x%08x)\n", tag, path, (unsigned)fd); return 0; }

    u32 hdr[4];
    s64 n = (s64)NC(G, fn_read, (u64)fd, (u64)hdr, 16, 0, 0, 0);
    if (n != 16 || hdr[0] != 0x4B41504Cu /* "LPAK" */ || hdr[1] != 1) {
        printf("%s: bad header (n=%ld magic 0x%08x ver %u)\n", tag, (long)n, (unsigned)hdr[0], (unsigned)hdr[1]);
        NC(G, fn_close, (u64)fd, 0, 0, 0, 0, 0); return 0;
    }
    u32 count = hdr[2], total = hdr[3];
    if (count == 0 || count > 256 || total < 16 + 48 * count || total > (64u << 20)) {
        printf("%s: implausible pack (count %u total %u)\n", tag, (unsigned)count, (unsigned)total);
        NC(G, fn_close, (u64)fd, 0, 0, 0, 0, 0); return 0;
    }
    u8 *buf = g_alloc ? (u8 *)g_alloc((u64)total) : 0;
    const char *where = buf ? "direct" : "flexible";
    if (!buf) buf = (u8 *)NC(G, mmap_fn, 0, (u64)total, 3, 0x1002, (u64)-1, 0);
    if ((s64)buf == -1 || !buf) { printf("%s: mmap %u failed\n", tag, (unsigned)total); NC(G, fn_close, (u64)fd, 0, 0, 0, 0, 0); return 0; }
    printf("%s: %u bytes in %s memory\n", tag, (unsigned)total, where);
    for (int i = 0; i < 16; i++) buf[i] = ((u8 *)hdr)[i];
    u32 got = 16;
    while (got < total) {
        s64 r = (s64)NC(G, fn_read, (u64)fd, (u64)(buf + got), (u64)(total - got), 0, 0, 0);
        if (r <= 0) break;
        got += (u32)r;
    }
    NC(G, fn_close, (u64)fd, 0, 0, 0, 0, 0);
    if (got != total) { printf("%s: short read %u/%u\n", tag, (unsigned)got, (unsigned)total); return 0; }

    const asset_entry_t *tab = (const asset_entry_t *)(buf + 16);
    for (u32 i = 0; i < count; i++) {
        if ((u64)tab[i].offset + tab[i].size > total) { printf("%s: entry %u out of range\n", tag, (unsigned)i); return 0; }
    }
    *out_buf = buf; *out_size = total; *out_count = count; *out_tab = tab;
    printf("%s: loaded %s (%u bytes, %u entries)\n", tag, path, (unsigned)total, (unsigned)count);
    return 1;
}

int assets_load(void *G, void *mmap_fn, void *fn_open, void *fn_read, void *fn_close, const char *path)
{
    int ok = load_pack(G, mmap_fn, fn_open, fn_read, fn_close, path, "ASSETS", &g_pak, &g_pak_size, &g_count, &g_tab);
    if (!ok) printf("ASSETS: -- drawn visuals, no audio pack\n");
    return ok;
}

/* ---- REV3.11 artwork cache ---------------------------------------------- */
LP_R2_STRIP
int assets_art_load(void *G, void *mmap_fn, void *fn_open, void *fn_read, void *fn_close, const char *path)
{
    int ok = load_pack(G, mmap_fn, fn_open, fn_read, fn_close, path, "ART", &g_art, &g_art_size, &g_art_count, &g_art_tab);
    if (!ok) printf("ART: -- placeholder covers\n");
    return ok;
}
LP_R2_STRIP
int assets_art_ready(void) { return g_art != 0; }
u32 assets_art_bytes(void) { return g_art_size; }
u32 assets_art_count(void) {
    const asset_entry_t *e = find_in(g_art_tab, g_art_count, "catalog", 5);
    return e ? e->w : 0;
}
u64 assets_art_key(const char *name) {
    /* normalise: lowercase alphanumerics, extension (last '.') stripped */
    int len = 0, dot = -1;
    while (name[len]) { if (name[len] == '.') dot = len; len++; }
    int end = dot > 0 ? dot : len;
    u64 h = 0xcbf29ce484222325ull;
    for (int i = 0; i < end; i++) {
        unsigned char c = (unsigned char)name[i];
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + 32);
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))) continue;
        h ^= c; h *= 0x100000001b3ull;
    }
    return h;
}
LP_R2_STRIP
int assets_art_img(const char *kind, u64 key, asset_img_t *out) {
    if (!g_art || !out) return 0;
    char nm[16]; nm[0] = kind[0]; nm[1] = kind[1]; nm[2] = ':';
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 12; i++) nm[3 + i] = hex[(key >> (44 - 4 * i)) & 0xF];
    nm[15] = 0;
    const asset_entry_t *e = find_in(g_art_tab, g_art_count, nm, 1);
    if (!e || e->w == 0 || e->h == 0 || e->size < e->w * e->h * 4) return 0;
    out->w = e->w; out->h = e->h; out->px = (const u32 *)(g_art + e->offset);
    return 1;
}
LP_R2_STRIP
const asset_catalog_rec_t *assets_art_catalog(u64 key) {
    const asset_entry_t *e = find_in(g_art_tab, g_art_count, "catalog", 5);
    if (!e || e->size < e->w * sizeof(asset_catalog_rec_t)) return 0;
    const asset_catalog_rec_t *r = (const asset_catalog_rec_t *)(g_art + e->offset);
    for (u32 i = 0; i < e->w; i++) if (r[i].key == key) return &r[i];
    return 0;
}

/* Lookups return pointers into static slots (one per kind is enough: callers
 * fetch each asset once at startup and keep the pointer). */
const asset_img_t *assets_img(const char *name) {
    static asset_img_t slots[16]; static int next;
    const asset_entry_t *e = find(name, 1);
    if (!e || e->w == 0 || e->h == 0 || e->size < e->w * e->h * 4) return 0;
    asset_img_t *s = &slots[next++ & 15];
    s->w = e->w; s->h = e->h; s->px = (const u32 *)(g_pak + e->offset);
    return s;
}
const asset_font_t *assets_font(const char *name) {
    static asset_font_t slots[4]; static int next;
    const asset_entry_t *a = find(name, 2);
    if (!a) return 0;
    char gname[16]; int i = 0;
    while (name[i] && i < 13) { gname[i] = name[i]; i++; }
    gname[i++] = '_'; gname[i++] = 'g'; gname[i] = 0;
    const asset_entry_t *g = find(gname, 3);
    if (!g || g->size < g->param * sizeof(asset_glyph_t)) return 0;
    asset_font_t *f = &slots[next++ & 3];
    f->w = a->w; f->h = a->h; f->a = g_pak + a->offset;
    f->g = (const asset_glyph_t *)(g_pak + g->offset); f->n = g->param;
    f->line_h = a->param; f->ascent = a->reserved;
    return f;
}
const asset_pcm_t *assets_pcm(const char *name) {
/* FABLE V1 BEGIN F2 sounds: sixteen descriptor places */
#if defined(GUIREV2_FABLE_V1) && GUIREV2_FABLE_V1
    static asset_pcm_t slots[16]; static int next;
#else
/* FABLE V1 END */
    static asset_pcm_t slots[8]; static int next;
/* FABLE V1 BEGIN F2 sounds: sixteen descriptor places (end) */
#endif
/* FABLE V1 END */
    const asset_entry_t *e = find(name, 4);
    if (!e || e->size < 4) return 0;
/* FABLE V1 BEGIN F2 sounds: sixteen descriptor places (index) */
#if defined(GUIREV2_FABLE_V1) && GUIREV2_FABLE_V1
    asset_pcm_t *p = &slots[next++ & 15];
#else
/* FABLE V1 END */
    asset_pcm_t *p = &slots[next++ & 7];
/* FABLE V1 BEGIN F2 sounds: sixteen descriptor places (index) (end) */
#endif
/* FABLE V1 END */
    p->pcm = (const s16 *)(g_pak + e->offset); p->frames = e->size / 4; p->loop = (int)e->param;
    return p;
}

/* ---- blit ------------------------------------------------------------------ */
static inline void blend(u32 *dst, u32 src, u32 sa) {
    if (sa == 0) return;
    if (sa >= 255) { *dst = 0xFF000000u | (src & 0x00FFFFFFu); return; }
    u32 inv = 255 - sa, d = *dst;
    u32 r = (((src >> 16) & 0xFF) * sa + ((d >> 16) & 0xFF) * inv) >> 8;
    u32 g = (((src >>  8) & 0xFF) * sa + ((d >>  8) & 0xFF) * inv) >> 8;
    u32 b = ((src & 0xFF) * sa + (d & 0xFF) * inv) >> 8;
    *dst = 0xFF000000u | (r << 16) | (g << 8) | b;
}

void asset_blit(fb_t *fb, const asset_img_t *im, int dx, int dy, int dw, int dh, u8 alpha_mul)
{
    if (!fb || !im || dw <= 0 || dh <= 0) return;
    int x0 = dx < 0 ? 0 : dx, y0 = dy < 0 ? 0 : dy;
    int x1 = dx + dw > fb->w ? fb->w : dx + dw, y1 = dy + dh > fb->h ? fb->h : dy + dh;
    if (x0 >= x1 || y0 >= y1) return;

    if (dw == (int)im->w && dh == (int)im->h) {                  /* 1:1 fast path */
        for (int y = y0; y < y1; y++) {
            u32 *row = fb->pixels + (ptrdiff_t)y * fb->pitch;
            const u32 *src = im->px + (ptrdiff_t)(y - dy) * im->w + (x0 - dx);
            for (int x = x0; x < x1; x++, src++) {
                u32 s = *src, sa = alpha_mul >= 255 ? (s >> 24) : (((s >> 24) * (u32)(alpha_mul + 1)) >> 8);
                blend(&row[x], s, sa);
            }
        }
        return;
    }
    /* bilinear, 16.16 fixed point */
    u32 sx_step = (u32)(((u64)(im->w - 1) << 16) / (u32)(dw > 1 ? dw - 1 : 1));
    u32 sy_step = (u32)(((u64)(im->h - 1) << 16) / (u32)(dh > 1 ? dh - 1 : 1));
    for (int y = y0; y < y1; y++) {
        u32 *row = fb->pixels + (ptrdiff_t)y * fb->pitch;
        u32 syf = (u32)(y - dy) * sy_step; u32 sy = syf >> 16, fy = (syf >> 8) & 0xFF;
        if (sy >= im->h - 1) { sy = im->h - 1; fy = 0; }
        const u32 *r0 = im->px + (ptrdiff_t)sy * im->w;
        const u32 *r1 = (sy + 1 < im->h) ? r0 + im->w : r0;
        u32 sxf = (u32)(x0 - dx) * sx_step;
        for (int x = x0; x < x1; x++, sxf += sx_step) {
            u32 sx = sxf >> 16, fx = (sxf >> 8) & 0xFF;
            if (sx >= im->w - 1) { sx = im->w - 1; fx = 0; }
            u32 p00 = r0[sx], p01 = r0[sx + (fx ? 1 : 0)], p10 = r1[sx], p11 = r1[sx + (fx ? 1 : 0)];
            u32 w00 = (256 - fx) * (256 - fy) >> 8, w01 = fx * (256 - fy) >> 8;
            u32 w10 = (256 - fx) * fy >> 8,         w11 = fx * fy >> 8;
            u32 a = ((p00 >> 24) * w00 + (p01 >> 24) * w01 + (p10 >> 24) * w10 + (p11 >> 24) * w11) >> 8;
            u32 r = (((p00 >> 16) & 0xFF) * w00 + ((p01 >> 16) & 0xFF) * w01 + ((p10 >> 16) & 0xFF) * w10 + ((p11 >> 16) & 0xFF) * w11) >> 8;
            u32 g = (((p00 >> 8) & 0xFF) * w00 + ((p01 >> 8) & 0xFF) * w01 + ((p10 >> 8) & 0xFF) * w10 + ((p11 >> 8) & 0xFF) * w11) >> 8;
            u32 b = ((p00 & 0xFF) * w00 + (p01 & 0xFF) * w01 + (p10 & 0xFF) * w10 + (p11 & 0xFF) * w11) >> 8;
            blend(&row[x], (r << 16) | (g << 8) | b, alpha_mul >= 255 ? a : ((a * (u32)(alpha_mul + 1)) >> 8));
        }
    }
}

/* REV3.11: nearest-neighbour scaled blit for cover art in motion. ~1:1 cost
 * per DESTINATION pixel (one source load + blend), no filtering; used for
 * the cover-flow cases whose size changes every frame, where bilinear would
 * cost ~3x. Falls back to the 1:1 fast path when sizes match. */
void asset_blit_nn(fb_t *fb, const asset_img_t *im, int dx, int dy, int dw, int dh, u8 alpha_mul)
{
    if (!fb || !im || dw <= 0 || dh <= 0) return;
    if (dw == (int)im->w && dh == (int)im->h) { asset_blit(fb, im, dx, dy, dw, dh, alpha_mul); return; }
    int x0 = dx < 0 ? 0 : dx, y0 = dy < 0 ? 0 : dy;
    int x1 = dx + dw > fb->w ? fb->w : dx + dw, y1 = dy + dh > fb->h ? fb->h : dy + dh;
    if (x0 >= x1 || y0 >= y1) return;
    u32 sx_step = (u32)(((u64)im->w << 16) / (u32)dw), sy_step = (u32)(((u64)im->h << 16) / (u32)dh);
    for (int y = y0; y < y1; y++) {
        u32 sy = ((u32)(y - dy) * sy_step) >> 16; if (sy >= im->h) sy = im->h - 1;
        const u32 *src = im->px + (ptrdiff_t)sy * im->w;
        u32 *row = fb->pixels + (ptrdiff_t)y * fb->pitch;
        u32 sxf = (u32)(x0 - dx) * sx_step;
        for (int x = x0; x < x1; x++, sxf += sx_step) {
            u32 sx = sxf >> 16; if (sx >= im->w) sx = im->w - 1;
            u32 s = src[sx]; blend(&row[x], s, alpha_mul >= 255 ? (s >> 24) : (((s >> 24) * (u32)(alpha_mul + 1)) >> 8));
        }
    }
}

/* ---- atlas text ------------------------------------------------------------ */
static const asset_glyph_t *glyph(const asset_font_t *f, u32 cp) {
    if (cp >= 32 && cp < 127 && f->n >= 95 && f->g[cp - 32].cp == cp) return &f->g[cp - 32];
    for (u32 i = 0; i < f->n; i++) if (f->g[i].cp == cp) return &f->g[i];
    return 0;
}

int asset_text_w(const asset_font_t *f, const char *s) {
    if (!f || !s) return 0;
    int w = 0;
    for (const u8 *p = (const u8 *)s; *p; p++) { const asset_glyph_t *g = glyph(f, *p); if (g) w += g->adv; }
    return w;
}

int asset_text(fb_t *fb, const asset_font_t *f, int x, int y, const char *s, u32 color)
{
    if (!fb || !f || !s) return 0;
    int pen = x;
    u32 cr = (color >> 16) & 0xFF, cg = (color >> 8) & 0xFF, cb = color & 0xFF, ca = color >> 24;
    for (const u8 *p = (const u8 *)s; *p; p++) {
        const asset_glyph_t *g = glyph(f, *p);
        if (!g) continue;
        int gx = pen + g->xoff, gy = y + g->yoff;          /* yoff is relative to the baseline */
        for (int yy = 0; yy < g->h; yy++) {
            int py = gy + yy; if (py < 0 || py >= fb->h) continue;
            const u8 *arow = f->a + (ptrdiff_t)(g->y + yy) * f->w + g->x;
            u32 *row = fb->pixels + (ptrdiff_t)py * fb->pitch;
            for (int xx = 0; xx < g->w; xx++) {
                int px = gx + xx; if (px < 0 || px >= fb->w) continue;
                u32 a = arow[xx]; if (!a) continue;
                blend(&row[px], (cr << 16) | (cg << 8) | cb, (a * ca) >> 8);
            }
        }
        pen += g->adv;
    }
    return pen - x;
}
