/* ==========================================================================
 * LUAp0rt Frontend REV1 — Public component header
 *
 * Scope: declarations ONLY. These structs and functions must later be
 * implemented against the existing `platform_rt.c` framebuffer / input /
 * audio surface. Compiling this file as freestanding x86-64 against the
 * existing core.h / platform_rt.c and linking it into a flat binary
 * bundled via tools/mkbundle.py is the next-stage work.
 *
 * Not shipped as a hardware-runnable iteration in offline REV1 — the
 * GCC-WSL build pipeline is not available in this session, and no PS5
 * transmission is authorized.
 *
 * SPDX: original work for LUAp0rt. No Sony assets referenced.
 * ========================================================================== */
#ifndef LUAP0RT_GUI_H
#define LUAP0RT_GUI_H

#include <stdint.h>
#include <stddef.h>

/* -------------------------------------------------- Palette (hex ARGB) -- */
#define GUI_BG          0xFF050816u
#define GUI_BG_2        0xFF0B1430u
#define GUI_BG_3        0xFF0F1A42u
#define GUI_FG          0xFFE8ECFFu
#define GUI_FG_DIM      0xFF9099C9u
#define GUI_FG_MUTED    0xFF5A608Au
#define GUI_ACCENT      0xFF6A8BFFu
#define GUI_ACCENT_2    0xFFA070FFu
#define GUI_GOOD        0xFF4AD3A0u
#define GUI_WARN        0xFFF2B45Au

#define GUI_PANEL_ALPHA     0x8C     /* 0.55 of 0xFF */
#define GUI_PANEL_RGB       0x121C44 /* rgb(18,28,68) */

/* ----------------------------------------------------- Layout constants -- */
#define GUI_TILE_W          220
#define GUI_TILE_H          280
#define GUI_TILE_GAP        18
#define GUI_TILE_RADIUS     22
#define GUI_COVER_MIN       140
#define GUI_COVER_GAP       18
#define GUI_COVER_RADIUS    14
#define GUI_FOCUS_SCALE_Q8  275      /* 1.08 as Q8.8: round(1.08*256) = 276; use 275 */
#define GUI_FOCUS_LIFT_Y    6

/* ----------------------------------------------------- Framebuffer view -- */
typedef struct {
    uint32_t *pixels;        /* ARGB, row-major, pitch in pixels */
    int32_t   w, h;
    int32_t   pitch;
} fb_t;

/* ----------------------------------------------------- Input events ----- */
typedef enum {
    INPUT_NONE = 0,
    INPUT_LEFT, INPUT_RIGHT, INPUT_UP, INPUT_DOWN,
    INPUT_CONFIRM, INPUT_BACK,
    INPUT_L1, INPUT_R1,
    INPUT_START, INPUT_SELECT,
} input_code_t;

typedef struct {
    input_code_t code;
    uint32_t     t_ms;       /* timestamp (CPU ticks → ms, platform-provided) */
    uint32_t     repeat;     /* 0 = first press, N = repeat count */
} input_event_t;

/* ----------------------------------------------------- Easing helpers --- */
/* Q8.8 fixed-point easing. Input [0..256] → output [0..256]. */
int32_t gui_ease_out_back(int32_t t_q8);        /* cubic-bezier(.2,.9,.25,1.2) */
int32_t gui_ease_out_quad(int32_t t_q8);

/* ----------------------------------------------------- Draw primitives -- */
/* Transparent-rounded-rect fill + 1px alpha edge (for panels). */
void gui_draw_panel(fb_t *fb, int x, int y, int w, int h,
                    int radius, uint32_t fill_argb, uint32_t edge_argb);

/* Radial glow splat into fb underneath the component. Alpha-additive. */
void gui_draw_glow(fb_t *fb, int cx, int cy, int radius_px,
                   uint32_t inner_argb, uint32_t outer_argb);

/* Bitmap-font text via existing atlas (from existing gfx.h). */
void gui_draw_text(fb_t *fb, int x, int y, const char *s,
                   uint32_t color_argb, int size_px);

/* ----------------------------------------------------- Consumer tile --- */
typedef struct {
    const char   *name;              /* "SNES", "GBA", … */
    const char   *subtitle;          /* "16-bit · SnesC0re" */
    const char   *status;            /* "READY" or "NOT INSTALLED" */
    uint32_t      accent_argb;       /* per-consumer accent */
    int           is_available;      /* 0 = greyed / disabled */
    void         *icon;              /* glyph bitmap pointer (optional) */
    int           icon_w, icon_h;
    void         *user_data;         /* consumer-dispatch table pointer */
} consumer_desc_t;

typedef struct consumer_tile_s consumer_tile_t;

consumer_tile_t *consumer_tile_new(const consumer_desc_t *desc);
void             consumer_tile_set_focus(consumer_tile_t *t, int focused_q8);
void             consumer_tile_render(consumer_tile_t *t, fb_t *fb,
                                      int x, int y, uint32_t t_ms);

/* ----------------------------------------------------- Consumer row ---- */
typedef struct consumer_row_s consumer_row_t;

consumer_row_t *consumer_row_new(void);
int             consumer_row_add(consumer_row_t *r, const consumer_desc_t *d);
void            consumer_row_input(consumer_row_t *r, const input_event_t *ev);
void            consumer_row_render(consumer_row_t *r, fb_t *fb,
                                    int x, int y, int w, uint32_t t_ms);
int             consumer_row_focus_index(const consumer_row_t *r);

/* ----------------------------------------------------- Cover tile ----- */
typedef struct {
    const char *title;
    const char *year;
    uint32_t    art_a_argb, art_b_argb;   /* linear gradient endpoints */
    void       *cover_bitmap;             /* optional override; NULL = gradient only */
    int         cover_w, cover_h;
    void       *launch_token;             /* passed to consumer on launch */
} cover_desc_t;

typedef struct cover_tile_s cover_tile_t;

cover_tile_t *cover_tile_new(const cover_desc_t *d);
void          cover_tile_set_focus(cover_tile_t *t, int focused_q8);
void          cover_tile_render(cover_tile_t *t, fb_t *fb,
                                int x, int y, int w, int h, uint32_t t_ms);

/* ----------------------------------------------------- Library grid --- */
typedef struct library_grid_s library_grid_t;

library_grid_t *library_grid_new(const cover_desc_t *covers, int n);
void            library_grid_input(library_grid_t *g, const input_event_t *ev);
void            library_grid_render(library_grid_t *g, fb_t *fb,
                                    int x, int y, int w, int h, uint32_t t_ms);
int             library_grid_focus_index(const library_grid_t *g);

/* ----------------------------------------------------- Submenu -------- */
typedef struct {
    const char *label;
    const char *hint;        /* e.g. "×", "▲", "L1" */
    int         enabled;
    void      (*on_select)(void *user);
    void       *user;
} submenu_item_t;

typedef struct submenu_s submenu_t;

submenu_t *submenu_new(const submenu_item_t *items, int n);
void       submenu_input(submenu_t *m, const input_event_t *ev);
void       submenu_render(submenu_t *m, fb_t *fb,
                          int x, int y, int w, int h, uint32_t t_ms);

/* ----------------------------------------------------- Focus manager -- */
/* Routes input between the consumer row, library grid, and submenu.
   Enforces that focus is never lost. */

typedef enum {
    FOCUS_CONSUMER_ROW = 0,
    FOCUS_LIBRARY_GRID,
    FOCUS_SUBMENU,
} focus_region_t;

typedef struct {
    consumer_row_t *row;
    library_grid_t *lib;
    submenu_t      *menu;
    focus_region_t  region;
} focus_mgr_t;

void focus_mgr_input(focus_mgr_t *fm, const input_event_t *ev);

/* ----------------------------------------------------- Audio hooks ---- */
/* Thin wrappers over existing sceAudioOutOutput path.
   The frontend uses a single output stream; music + SFX mix into it.
   On consumer launch, call fade_out_frontend() before releasing
   the stream to the consumer. */

void frontend_audio_init(void);
void frontend_audio_play_sfx(int sfx_id);        /* 0=nav 1=confirm 2=back 3=open */
void frontend_audio_set_music(const void *loop_pcm, size_t n_samples);
void frontend_audio_fade_out_frontend(uint32_t ms);
void frontend_audio_shutdown(void);

#endif /* LUAP0RT_GUI_H */
