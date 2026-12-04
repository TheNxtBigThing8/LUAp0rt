#ifndef GUIREV2_ASSETS_H
#define GUIREV2_ASSETS_H

/* V2 asset pack: luaport_assets.pak, generated on the PC by tools/mkassets.py
 * and uploaded to /temp0 with the frozen tools/upload.py. Loaded ONCE at
 * startup into cached RAM (mmap) and used in place -- images are ARGB8888 as
 * stored, font atlases are 8-bit alpha, PCM is S16 stereo 48 kHz.
 *
 * Everything here degrades gracefully: if the pack is absent or invalid,
 * assets_ready() is 0 and the GUI keeps its REV3.9 drawn visuals. */

#include "../../../native/include/luap0rt_gui.h"
#include "../../../../LUAp0rtRuntimePOC/LUAport_Reusable_Runtime_layer/runtime/core.h"

typedef struct {
    char name[16];
    u32  type, w, h, offset, size, param, reserved, pad;
} asset_entry_t;                       /* 48 bytes, matches mkassets.py */

typedef struct {                       /* 24 bytes, matches mkassets.py */
    u32 cp;
    u16 x, y, w, h;                    /* atlas rectangle                  */
    s16 xoff, yoff;                    /* pen-relative, y down             */
    u16 adv, pad;
    u32 line_h;
} asset_glyph_t;

typedef struct { u32 w, h; const u32 *px; } asset_img_t;
typedef struct {
    u32 w, h; const u8 *a;             /* alpha atlas                      */
    const asset_glyph_t *g; u32 n;     /* glyph table                      */
    u32 line_h, ascent;
} asset_font_t;
typedef struct { const s16 *pcm; u32 frames; int loop; } asset_pcm_t;

/* Reads the pack into an anonymous mmap. mmap_fn/open/read/close are the
 * libkernel entry points (resolved by the caller through SYM). Returns 1 on
 * success, 0 if the file is missing or malformed (logs why via printf). */
int assets_load(void *G, void *mmap_fn, void *fn_open, void *fn_read, void *fn_close,
                const char *path);
/* REV3.11b: optional allocator for pack storage (direct memory). When set and
 * it returns non-NULL, packs are read into its memory instead of an anonymous
 * mmap (which draws on the host's ~38 MiB flexible budget). */
typedef void *(*assets_alloc_fn)(u64 bytes);
void assets_set_allocator(assets_alloc_fn fn);
int assets_ready(void);
u32 assets_bytes(void);

const asset_img_t  *assets_img(const char *name);

/* ---- REV3.11: artwork cache pack (luaport_art.pak, tools/mkartpack.py) ----
 * A SECOND, optional pack: real box art / snaps / title screens for the
 * operator's own ROMs plus a small catalog. Loaded once at startup like the
 * main pack; absent = graceful fallback to the drawn placeholder covers. */
typedef struct {
    u64  key;                          /* FNV-1a-64 of the normalised name  */
    char display[96];                  /* title without region tags         */
    char region[16];
    u32  flags;                        /* 1 boxart, 2 snap, 4 title         */
    u32  system;
    u8   reserved[32];
} asset_catalog_rec_t;                 /* 160 bytes, matches mkartpack.py    */

int  assets_art_load(void *G, void *mmap_fn, void *fn_open, void *fn_read, void *fn_close, const char *path);
int  assets_art_ready(void);
u32  assets_art_bytes(void);
u32  assets_art_count(void);           /* catalog records */
/* Key of a ROM/game name: lowercase alphanumerics only, extension stripped. */
u64  assets_art_key(const char *name);
/* kind: "bx" (box art) / "sn" (snap) / "tt" (title). Fills *out, returns 1 if present. */
int  assets_art_img(const char *kind, u64 key, asset_img_t *out);
const asset_catalog_rec_t *assets_art_catalog(u64 key);
const asset_font_t *assets_font(const char *name);     /* "font_title" / "font_ui" / "font_small" */
const asset_pcm_t  *assets_pcm(const char *name);

/* Alpha-blended blit; 1:1 fast path when dw==w && dh==h, bilinear otherwise.
 * alpha_mul scales the source alpha (255 = as stored). */
void asset_blit(fb_t *fb, const asset_img_t *im, int dx, int dy, int dw, int dh, u8 alpha_mul);
/* REV3.11: nearest-neighbour scaled blit (cheap; for covers in motion). */
void asset_blit_nn(fb_t *fb, const asset_img_t *im, int dx, int dy, int dw, int dh, u8 alpha_mul);

/* Proportional text from an alpha atlas. y is the TOP of the line box (the
 * glyph offsets are PIL "left-ascender" metrics, so a line occupies
 * [y, y + line_h)). Returns the pen advance in pixels. Clipped. */
int asset_text(fb_t *fb, const asset_font_t *f, int x, int y, const char *s, u32 color);
int asset_text_w(const asset_font_t *f, const char *s);

#endif
