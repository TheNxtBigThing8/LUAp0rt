/* =============================================================================
 * LUAp0rt SNES -- apps/snes/main.c
 * THE SECOND LUAp0rt CONSUMER: LakeSnes on the frozen generic runtime.
 * =============================================================================
 *
 * Modelled on the hardware-proven frozen GBA launcher app (M16C): the
 * same native entry, the same bootstrap order (relocations -> arena -> shim ->
 * fault trap -> savedata -> scan -> video -> pad -> audio -> clock), the same
 * once-per-payload runtime with a per-session arena mark/rewind, the same
 * four-shoulder chord back to the picker, and CIRCLE at the picker as the only
 * payload exit. Nothing GBA is included; every SNES fact lives in
 * the adapters/snes directory, and the frozen runtime is used through its public headers
 * exactly as the GBA consumer uses them.
 *
 * =============================================================================
 * LUAp0rt SNES DIRECT (S1) -- native/consumers/snes_direct/main.c
 * A copy of the pinned apps/snes/main.c (sha256 bae683a07b85bc8be24f45d9e745f768082a9338689682e45021bf6d809b5c01) with ONE
 * new way in: the frontend's launch block (native/include/luaport_launch.h,
 * pointer in ext->dbg[0]), exactly as consumers/gba_direct does for GBA:
 *   - without a well-formed SNES launch request nothing is started (-640);
 *   - no folder scan and no picker: ONE session on the block's ROM path, then
 *     back to the frontend with the clean exit SNES_EXIT (-710);
 *   - the result of that session goes back in the block (res_session,
 *     res_frames, res_flags);
 *   - ONE audio port per process (G4): the frontend's open port is adopted and
 *     handed back open (native/runtime_patch/audio.c);
 *   - the frontend's launch-tracer record (G3b) is ended at entry: this build
 *     does not draw it, and the next Play must start it afresh;
 *   - a battery game whose existing save cannot be used is not started
 *     (SNES_SAVE_HELD, snes_direct_policy.h): the file is never overwritten.
 * The core, the battery saves (/savedata0/snes/<FNV>.srm: restore before the
 * first frame, settle and boundary commits), the presentation and the input are
 * the pinned code, unchanged. Every edit is marked "SNES DIRECT".
 * =============================================================================
 *
 * ON-SCREEN DEBUG IS THE PRIMARY HARDWARE EVIDENCE. Eleven stage markers are
 * kept as state and drawn on every screen this payload shows: the boot status
 * screen, the picker (right column), the play HUD (side pillars, abbreviated)
 * and the session summary. The UDP log carries the same facts plus numbers.
 *
 *   RUNTIME INIT / SNES ARENA / SNES CORE INIT / ROM SCAN / ROM LOAD /
 *   SNES RESET / FIRST FRAME / VIDEO / INPUT / AUDIO / SAVE SERVICE
 *
 * Steps 500-519 and statuses -701..-722 are bands disjoint from every GBA
 * image, so a photograph or a log line can never be attributed to the wrong
 * consumer. lua/snes.lua.in decodes both.
 * ========================================================================== */

#include "core.h"
#include "shim.h"
#include "platform.h"
#include "gfx.h"
#include "audio.h"
#include "savedata.h"

#include <stdio.h>
#include <stdlib.h>

#include "boot.inc"
#include "fault.inc"

#include "snes_core.h"
#include "snes_store.h"
#include "snes_rom.h"
#include "snes_present.h"
#include "snes_input.h"
#include "lp_zoom_chord.h"   /* ZOOM1: the L3+R3+OPTIONS gesture, shared with the PS1 consumer */
#include "snes_audio.h"
#include "snes_save.h"
#include "snes_chip.h"

#include "luaport_launch.h"      /* SNES DIRECT: the frontend's launch request (ext->dbg[0])               */
#include "luaport_audio_ext.h"   /* SNES DIRECT: plat_audio_adopt / plat_audio_detach (runtime_patch/audio.c) */
#include "snes_direct_policy.h"  /* SNES DIRECT: which battery games may start (save safety)                  */

/* ---------------------------------------------------------------- limits -- */
#define SNES_ARENA_SIZE     (16u * 1024u * 1024u)   /* the SNES consumer arena */
#define SNES_ROM_DIR        "/temp0/roms/snes"   /* organised ROM root (2026-09-24) */
#define SNES_ROM_LABEL      "/TEMP0/ROMS/SNES"
#define SNES_PICKER_MAX_FRAMES  36000u              /* 10 minutes idle      */
#define SNES_HOLD_MAX_FRAMES     1800u              /* 30 s on a failure screen */
#define SNES_BOOT_HOLD_FRAMES     150u              /* 2.5 s boot status    */
#define SNES_SUMMARY_FRAMES       240u              /* 4 s session summary  */
#define SNES_PLAY_MAX_ITERS   (240u * 60u * 60u)    /* 4 h watchdog         */
#define SNES_REPEAT_DELAY          18u
#define SNES_REPEAT_RATE            5u
#define SNES_SPLASH_FRAMES         45u              /* 0.75 s clean splash  */

/* Picker layout: the polished GBA launcher's conventions (its ROW_Y0/ROW_DY,
 * COL_*, PANEL_* and RELEASE_* constants), applied to the SNES picker. */
#define PK_ROWS             16u
#define PK_ROW_Y0           32
#define PK_ROW_DY            9
#define PK_COL_CURSOR        4
#define PK_COL_NAME         16
#define PK_COL_RIGHT       372
#define PK_PANEL_X          96
#define PK_PANEL_Y0        199
#define PK_PANEL_DY          9
#define PK_RELEASE_SETTLE   12u
#define PK_RELEASE_MASK  (PAD_CHORD | PAD_CROSS | PAD_CIRCLE | PAD_TRIANGLE | PAD_SQUARE)
#define PK_NAME_CHARS       44u    /* (PK_COL_RIGHT - PK_COL_NAME) / 8            */
#define PK_NAME_CHARS_DIAG  34u    /* the stage table sits at x 296 in DIAG mode */
#define PAD_DIAG_TOGGLE  (PAD_L3 | PAD_R3)   /* in-game diagnostics toggle: unmapped by the SNES adapter */

/* --------------------------------------------------------------- statuses -- */
#define SNES_ST_OK               0
#define SNES_NO_MMAP          -701
#define SNES_BOOT_FAILED      -702
#define SNES_NO_ARENA         -703
#define SNES_NO_SYMS          -704   /* open/getdents unresolved             */
#define SNES_SD_INIT_BAD      -705   /* recorded, NOT fatal                  */
#define SNES_SCAN_FAILED      -706
#define SNES_NO_ROMS          -707   /* NO SNES ROM FOUND -- not a core fault */
#define SNES_NO_VIDEO         -708
#define SNES_NO_PAD           -709
#define SNES_EXIT             -710   /* CIRCLE at the picker -- CLEAN EXIT    */
#define SNES_PICKER_TIMEOUT   -711
#define SNES_CORE_INIT_FAILED -712
#define SNES_NO_AUDIO         -713   /* recorded, NOT fatal                  */
#define SNES_TIME_INIT_BAD    -714   /* recorded, NOT fatal                  */
#define SNES_NO_BUFFERS       -715   /* payload-scope arena buffers refused  */
#define SNES_ROM_READ_FAIL    -716   /* session-local                        */
#define SNES_ROM_LOAD_FAIL    -717   /* session-local                        */
#define SNES_RESET_BAD        -718   /* session-local                        */
#define SNES_FIRST_FRAME_BAD  -719   /* session-local                        */
#define SNES_ARENA_REWIND_BAD -720   /* payload-fatal                        */
#define SNES_ARENA_LEAK       -721   /* payload-fatal                        */
#define SNES_WATCHDOG         -722   /* session-local                        */
/* SNES-C0 R3: deterministic enhancement-chip refusal BEFORE snes_core_load.
 * Session-local like -716/-717 (never a consumer exit status, never
 * session_fatal). By the approved R3 strategy it is DELIBERATELY NOT added
 * to lua/snes.lua.in's statusname() or the shell's status_text table: both
 * decoders fall back gracefully, and the canonical shell has no byte room
 * (42,289 of 42,291). Chip name + ident travel via UDP log, dbg[7], the
 * refusal screen and the picker panel instead. */
#define SNES_CHIP_UNSUPPORTED -723   /* session-local; R3: not in status tables */
/* V1_C4 BEGIN (SNES chips) */
#ifndef SNES_V1C4_CHIPS
#define SNES_V1C4_CHIPS 0
#endif
#if SNES_V1C4_CHIPS
/* SNES-C1-A4: the running chip cartridge made a known-unsupported OPERATIONAL access (the core latched it and kept
 * the access harmless). The session ends at once WITHOUT the step-516 boundary commit (settle commits already made
 * stand), the summary names the feature, the frontend returns. Session-local like -723; not in the status tables. */
#define SNES_SA1_FEATURE_UNSUPPORTED -724
#endif
/* V1_C4 END */

/* ------------------------------------------------------------------ steps -- */
#define STEP_ENTRY      500
#define STEP_RUNTIME    501
#define STEP_MEASURE    502
#define STEP_SYMBOLS    503
#define STEP_SAVEDATA   504
#define STEP_SCAN       505
#define STEP_HOST       506   /* video, pad, audio                            */
#define STEP_CLOCK      507
#define STEP_COREINIT   508
#define STEP_PICKER     509
#define STEP_LATCHED    510
#define STEP_ROMREAD    511
#define STEP_ROMLOAD    512
#define STEP_RESTORE    513
#define STEP_FIRSTFRAME 514
#define STEP_SESSION    515
#define STEP_COMMIT     516
#define STEP_SUMMARY    517
#define STEP_BOUNDARY   518
#define STEP_EXIT       519

/* ----------------------------------------------------------------- colours -- */
#define C_BG     0xFF0D0F18u
#define C_TEXT   0xFFF4F5FFu
#define C_HEAD   0xFF9B8CFFu
#define C_INFO   0xFF59C7FFu
#define C_OK     0xFF63E6A5u
#define C_WARN   0xFFFFD166u
#define C_ERR    0xFFFF6B7Au
#define C_MUTED  0xFF8A8FB0u
#define C_SEL    0xFFFFFFFFu
#define C_BAND   0xFF14172Au

/* =========================================================== stage markers == */
enum {
    ST_RUNTIME = 0, ST_ARENA, ST_CORE, ST_SCAN, ST_LOAD, ST_RESET,
    ST_FRAME1, ST_VIDEO, ST_INPUT, ST_AUDIO, ST_SAVE, ST_COUNT
};
#define SV_PENDING 0u
#define SV_PASS    1u
#define SV_FAIL    2u
#define SV_NA      3u

static const char *const stage_name[ST_COUNT] = {
    "RUNTIME INIT", "SNES ARENA", "SNES CORE INIT", "ROM SCAN", "ROM LOAD",
    "SNES RESET", "FIRST FRAME", "VIDEO", "INPUT", "AUDIO", "SAVE SERVICE"
};
/* <= 7 characters: the play HUD pillar is 14 columns wide. */
static const char *const stage_short[ST_COUNT] = {
    "RUNTIME", "ARENA", "CORE", "SCAN", "LOAD", "RESET",
    "FRAME 1", "VIDEO", "INPUT", "AUDIO", "SAVE"
};

static unsigned stage_val[ST_COUNT];
static char     stage_det[ST_COUNT][20];

static void stage_set(unsigned i, unsigned v, const char *det)
{
    unsigned k = 0;
    if (i >= ST_COUNT) return;
    stage_val[i] = v;
    if (det) { while (det[k] && k < 19u) { stage_det[i][k] = det[k]; k++; } }
    stage_det[i][k] = '\0';
    printf("SNES: %s: %s %s\n", stage_name[i],
           v == SV_PASS ? "PASS" : v == SV_FAIL ? "FAIL" : v == SV_NA ? "N/A" : "PENDING",
           stage_det[i]);
}

static const char *stage_word(unsigned v)
{
    return v == SV_PASS ? "PASS" : v == SV_FAIL ? "FAIL" : v == SV_NA ? "N/A" : "....";
}

static u32 stage_col(unsigned v)
{
    return v == SV_PASS ? C_OK : v == SV_FAIL ? C_ERR : v == SV_NA ? C_MUTED : C_WARN;
}

/* ================================================================= state === */
static u32  surface[UI_W * UI_H];        /* 518,400 B, the UI surface (.bss) */
static u32 *fb0, *fb1;
static u32  frame_id;                    /* monotonic across the payload      */
static unsigned ui_active;
/* S1P1 SPLASH BEGIN */
#if SNES_DIRECT_SPLASH_HELD
static unsigned snes_splash_live;        /* S1P1 change 3: 1 while the frontend's launch splash is the frame on screen */
#endif
/* S1P1 SPLASH END */

static struct snes_store store;
static struct snes_lib   lib;
static u8    dirbuf[SNES_STORE_DIRBUF];

static Snes          *core;              /* once per payload                  */
static unsigned char *fbcopy;            /* SNES_FB_BYTES, arena, payload scope */
static unsigned char *batt_scratch;      /* SNES_BATTERY_MAX, arena, payload scope */

static unsigned video_up, pad_up, audio_up, clock_up, save_up;
static unsigned sessions_started, sessions_clean, total_presented;
static unsigned input_seen;              /* any button ever observed pressed  */
static u32      input_last;
static unsigned picker_row;              /* preserved across sessions         */

/* Presentation state, payload lifetime only (no saved configuration). */
static unsigned diag_mode;               /* 0 normal (default), 1 diagnostics */
static unsigned present_mode = SNES_PRESENT_FILL;   /* FILL (default) / PERFECT / ZOOM1 WIDE */
static struct zc_state zc;               /* ZOOM1: L3+R3 (diagnostics, on release) and L3+R3+OPTIONS (zoom) */
static unsigned zoom_toggles;
static struct snes_present_plan plan_cur; /* the rectangle being drawn        */
static unsigned plan_valid;

/* Adapter-owned facts learned when an entry is launched in this payload.
 * SNES-C0: plus the enhancement-chip inspection result (chip_checked) -- a
 * refused entry records why without ever reaching the core. */
struct rom_meta {
    unsigned launched, rom_size, ram_size, pal, type;
    unsigned chip_checked, chip_refused, chip_unknown, chip_id, chip_ident;
    const char *chip_name;
    char     title[24];
};
static struct rom_meta meta[SNES_LIB_MAX_ENTRIES];

static char linebuf[96];

static const char *present_mode_name(unsigned m)
{
    return m == SNES_PRESENT_FILL ? "INTEGER FILL" : m == SNES_PRESENT_PERFECT ? "PIXEL PERFECT" :
           m == SNES_PRESENT_WIDE ? "ZOOM WIDE 6X5" : "DIAGNOSTICS";
}

/* Computes the plan for the current mode and geometry and logs it. */
static void plan_update(const struct snes_core_geom *g)
{
    struct snes_present_plan np;
    snes_present_plan(diag_mode ? SNES_PRESENT_DIAG : present_mode, g, &np);
    if (!plan_valid || snes_present_plan_differs(&plan_cur, &np)) {
        plan_cur = np; plan_valid = 1u;
        printf("SNES: present %s%s%s geo %ux%u%s%s -> %ux%u at %u,%u scale %ux%u rows %u from %u step %u crop %u\n",
               present_mode_name(np.mode_used), np.fallback ? " FALLBACK " : "", np.fallback ? np.reason : "",
               np.width, np.height, np.interlaced ? " INTERLACE" : "", np.hires ? " HIRES" : "",
               np.dst_w, np.dst_h, np.dst_x, np.dst_y, np.sx, np.sy, np.rows, np.row0, np.row_step, np.crop_top);
    }
}

/* ================================================================ drawing === */
static void ui_present(void)
{
    u32 *fb = (ui_active & 1u) ? fb1 : fb0;
    if (fb) blit_ui(fb, surface);
    (void)plat_video_present((int)(ui_active & 1u), frame_id++);
    total_presented++;
    ui_active ^= 1u;
/* S1P1 SPLASH BEGIN */
#if SNES_DIRECT_SPLASH_HELD
    snes_splash_live = 0u;                /* any screen of this consumer (e.g. a failure) replaces the held splash */
#endif
/* S1P1 SPLASH END */
}

/* Partial blit: UI rect (ux,uy,uw,uh) scaled 4x into the hardware framebuffer.
   Write-only into the framebuffer, as the GBA consumer measured it must be. */
static void hud_blit_rect(u32 *fb, unsigned ux, unsigned uy, unsigned uw, unsigned uh)
{
    unsigned x, y, sx, sy;
    if (!fb) return;
    if (ux + uw > (unsigned)UI_W) uw = (unsigned)UI_W - ux;
    if (uy + uh > (unsigned)UI_H) uh = (unsigned)UI_H - uy;
    for (y = 0; y < uh; y++) {
        const u32 *srow = surface + (uy + y) * (unsigned)UI_W + ux;
        for (sy = 0; sy < (unsigned)UI_SCALE; sy++) {
            u32 *drow = fb + ((uy + y) * (unsigned)UI_SCALE + sy) * (unsigned)SCR_W
                           + ux * (unsigned)UI_SCALE;
            for (x = 0; x < uw; x++) {
                u32 c = srow[x];
                for (sx = 0; sx < (unsigned)UI_SCALE; sx++) drow[x * (unsigned)UI_SCALE + sx] = c;
            }
        }
    }
}

static void draw_stage_table(int x, int y, int full)
{
    unsigned i;
    for (i = 0; i < ST_COUNT; i++) {
        int yy = y + (int)i * 10;
        if (full) {
            draw_str(surface, x, yy, stage_name[i], C_TEXT);
            draw_str(surface, x + 15 * 8, yy, stage_word(stage_val[i]), stage_col(stage_val[i]));
            draw_str(surface, x + 20 * 8, yy, stage_det[i], C_MUTED);
        } else {
            draw_str(surface, x, yy, stage_short[i], C_TEXT);
            draw_str(surface, x + 8 * 8, yy, stage_word(stage_val[i]), stage_col(stage_val[i]));
        }
    }
}

static void draw_masthead(const char *sub)
{
    ui_fill(surface, C_BG);
    draw_str(surface, 8, 6, "LUAP0RT SNES", C_HEAD);
    draw_str(surface, 8 + 13 * 8, 6, "- SUPER NINTENDO FOR PLAYSTATION 5", C_MUTED);
    draw_hline(surface, 16, 8, UI_W - 8, C_HEAD);
    if (sub) draw_str(surface, 8, 22, sub, C_INFO);
}

/* The clean splash: masthead, name, one status word. No engineering content. */
static void splash_screen(const char *line)
{
    draw_masthead(0);
    draw_centered(surface, 112, "LUAP0RT SNES", C_SEL);
    draw_centered(surface, 126, "SUPER NINTENDO FOR PLAYSTATION 5", C_INFO);
    if (line) draw_centered(surface, 152, line, C_MUTED);
}

/* A full-screen status screen: masthead, stage table, up to three lines. */
static void status_screen(const char *sub, const char *l1, const char *l2, const char *l3)
{
    draw_masthead(sub);
    draw_stage_table(8, 40, 1);
    if (l1) draw_str(surface, 8, 160, l1, C_TEXT);
    if (l2) draw_str(surface, 8, 172, l2, C_TEXT);
    if (l3) draw_str(surface, 8, 184, l3, C_WARN);
}

/* Hold a screen for `frames` or until CROSS/CIRCLE is pressed and released. */
static unsigned hold_screen(unsigned frames, unsigned dismiss_mask)
{
    struct plat_pad_state pad;
    unsigned f, armed = 0;
    for (f = 0; f < frames; f++) {
        (void)plat_pad_read(&pad);
        if (pad.connected) {
            if (pad.buttons & dismiss_mask) armed = 1u;
            else if (armed) return f;
        }
        ui_present();
    }
    return f;
}

/* ================================================================ picker ==== */
/* "512 KB" / "4 MB" / "N BYTES" / "NOT MEASURED", as the GBA picker formats it. */
static void fmt_size(char *dst, unsigned cap, unsigned bytes)
{
    if (bytes == 0u)                       snprintf(dst, cap, "NOT MEASURED");
    else if ((bytes % (1024u * 1024u)) == 0u) snprintf(dst, cap, "%u MB", bytes / (1024u * 1024u));
    else if ((bytes % 1024u) == 0u)        snprintf(dst, cap, "%u KB", bytes / 1024u);
    else                                   snprintf(dst, cap, "%u BYTES", bytes);
}

/* Copies up to `maxchars` characters; a longer name is cut and stamped with a
 * VISIBLE "..." so an abbreviation can never pass for the whole name. The
 * scanner already stores names without their .sfc/.smc extension. */
static void fit_name(char *dst, unsigned cap, const char *src, unsigned maxchars)
{
    unsigned n = 0u, k;
    if (!dst || cap == 0u) return;
    if (maxchars > cap - 1u) maxchars = cap - 1u;
    while (src && src[n]) n++;
    if (n <= maxchars) {
        for (k = 0; k < n; k++) dst[k] = src[k];
        dst[n] = '\0';
        return;
    }
    if (maxchars < 4u) { dst[0] = '\0'; return; }
    for (k = 0; k < maxchars - 3u; k++) dst[k] = src[k];
    dst[k++] = '.'; dst[k++] = '.'; dst[k++] = '.';
    dst[k] = '\0';
}

static void picker_draw(unsigned sel, unsigned first, unsigned n, int gated, int cross_armed)
{
    unsigned i;
    int x;
    char nm[SNES_LIB_NAME_MAX + 4];
    char sz[24];

    draw_masthead(0);

    /* ---- the source line and the count ------------------------------------
     * Each run advances by its measured glyph count (the GBA picker's rule),
     * so a longer root label can never run into the count. */
    snprintf(linebuf, sizeof linebuf, "ROMS %s", SNES_ROM_LABEL);
    draw_str(surface, PK_COL_CURSOR, 22, linebuf, C_SEL);
    x = PK_COL_CURSOR + 8 * (str_len(linebuf) + 3);
    snprintf(linebuf, sizeof linebuf, "%u SNES ROM%s", n, n == 1u ? "" : "S");
    draw_str(surface, x, 22, linebuf, C_INFO);
    x += 8 * (str_len(linebuf) + 3);
    if (lib.rej_size || lib.overflow) {
        snprintf(linebuf, sizeof linebuf, "%u UNAVAILABLE", lib.rej_size + lib.overflow);
        draw_str(surface, x, 22, linebuf, C_WARN);
    }

    /* ---- the sixteen rows -------------------------------------------------- */
    for (i = 0; i < PK_ROWS && first + i < n; i++) {
        unsigned idx = first + i;
        int y = PK_ROW_Y0 + (int)i * PK_ROW_DY;
        u32 col = (idx == sel) ? C_SEL : C_TEXT;
        fit_name(nm, sizeof nm, lib.e[idx].name, diag_mode ? PK_NAME_CHARS_DIAG : PK_NAME_CHARS);
        if (idx == sel) draw_str(surface, PK_COL_CURSOR, y, ">", C_SEL);
        draw_str(surface, PK_COL_NAME, y, nm, col);
    }
    draw_hline(surface, 178, 4, UI_W - 4, C_HEAD);

    /* ---- the scroll indicator, only when the library does not fit --------- */
    if (n > PK_ROWS) {
        snprintf(linebuf, sizeof linebuf, "%u OF %u%s%s", sel + 1u, n,
                 first > 0u ? "    UP FOR MORE" : "",
                 first + PK_ROWS < n ? "    DOWN FOR MORE" : "");
        draw_str(surface, PK_COL_CURSOR, 183, linebuf, C_MUTED);
    }
    draw_hline(surface, 194, 4, UI_W - 4, C_HEAD);

    /* ---- the information panel: scan facts now, core facts once launched -- */
    if (sel < n) {
        const struct snes_lib_entry *e = &lib.e[sel];
        const struct rom_meta *m = &meta[sel];
        int y = PK_PANEL_Y0;

        draw_str(surface, PK_COL_CURSOR, y, "NAME", C_MUTED);
        fit_name(nm, sizeof nm, e->name, (unsigned)(UI_W - 4 - PK_PANEL_X) / 8u);
        draw_str(surface, PK_PANEL_X, y, nm, C_INFO);
        y += PK_PANEL_DY;

        fmt_size(sz, sizeof sz, e->size);
        snprintf(linebuf, sizeof linebuf, "%s", sz);
        draw_str(surface, PK_COL_CURSOR, y, "SIZE", C_MUTED);
        draw_str(surface, PK_PANEL_X, y, linebuf, C_INFO);
        draw_str(surface, PK_PANEL_X + 8 * 14, y, "STATUS", C_MUTED);
        if (m->chip_refused)
            draw_str(surface, PK_PANEL_X + 8 * 21, y, "REFUSED", C_ERR);
        else
            draw_str(surface, PK_PANEL_X + 8 * 21, y, m->launched ? "PLAYED" : "READY", C_OK);
        y += PK_PANEL_DY;

        if (m->chip_refused) {
            /* SNES-C0: say WHY, in the rows a launched entry would use. */
            draw_str(surface, PK_COL_CURSOR, y, "CHIP", C_MUTED);
            snprintf(linebuf, sizeof linebuf, "%s  ID 0x%04X",
                     m->chip_name ? m->chip_name : "?", m->chip_ident);
            draw_str(surface, PK_PANEL_X, y, linebuf, C_ERR);
            y += PK_PANEL_DY;
            draw_str(surface, PK_PANEL_X, y, m->chip_unknown
                     ? "UNRECOGNIZED COPROCESSOR -- REFUSED"
                     : "NOT SUPPORTED YET -- REFUSED", C_WARN);
        } else if (m->launched) {
            draw_str(surface, PK_COL_CURSOR, y, "TITLE", C_MUTED);
            draw_str(surface, PK_PANEL_X, y, m->title[0] ? m->title : "(BLANK)", C_TEXT);
            y += PK_PANEL_DY;
            fmt_size(sz, sizeof sz, m->ram_size);
            snprintf(linebuf, sizeof linebuf, "%s   SRAM %s   %s",
                     m->type == 1u ? "LOROM" : m->type == 2u ? "HIROM" : m->type == 3u ? "EXHIROM" : "UNKNOWN",
                     m->ram_size ? sz : "NONE", m->pal ? "PAL" : "NTSC");
            draw_str(surface, PK_COL_CURSOR, y, "CART", C_MUTED);
            draw_str(surface, PK_PANEL_X, y, linebuf, C_TEXT);
        }
    }

    /* ---- diagnostics: the stage table and the session line, as before ----- */
    if (diag_mode) {
        draw_str(surface, 296, 22, "STAGES", C_HEAD);
        draw_stage_table(296, PK_ROW_Y0, 0);
        snprintf(linebuf, sizeof linebuf, "SESS %u CLEAN %u", sessions_started, sessions_clean);
        draw_str(surface, 296, 160, linebuf, C_MUTED);
        snprintf(linebuf, sizeof linebuf, "FRAMES %u", total_presented);
        draw_str(surface, 296, 169, linebuf, C_MUTED);
    }

    /* ---- the shared footer anchors ---------------------------------------- */
    draw_hline(surface, UI_H - 34, 4, UI_W - 4, C_HEAD);
    if (gated)
        draw_str(surface, PK_COL_CURSOR, UI_H - 26, "RELEASE THE BUTTONS", C_WARN);
    else if (cross_armed)
        draw_str(surface, PK_COL_CURSOR, UI_H - 26, "RELEASE ( X ) TO LAUNCH", C_SEL);
    else
        draw_str(surface, PK_COL_CURSOR, UI_H - 26,
                 "UP/DOWN MOVE   L1/R1 PAGE   ( X ) LAUNCH   ( O ) EXIT", C_MUTED);
    snprintf(linebuf, sizeof linebuf, "( TRI ) %s  ( SQ ) DIAG %s  L1+R1+L2+R2 IN GAME",
             present_mode_name(present_mode), diag_mode ? "ON" : "OFF");
    draw_str(surface, PK_COL_CURSOR, UI_H - 16, linebuf, C_MUTED);
}

static int picker(struct ext_args *ext)
{
    struct plat_pad_state pad;
    unsigned f, hold = 0, prev, first = 0, settle = 0;
    unsigned cross_armed = 0, circle_armed = 0;
    unsigned n = lib.count;

    if (picker_row >= n) picker_row = 0;

    /* Re-entry release gate (the GBA launcher's rule): prime the previous
       state from a LIVE read so an edge can only be one that happens after
       this instant, and act on nothing until every launch/exit/toggle button
       has been clear for PK_RELEASE_SETTLE consecutive frames. */
    (void)plat_pad_read(&pad);
    prev = pad.connected ? pad.buttons : 0u;

    for (f = 0; f < SNES_PICKER_MAX_FRAMES; f++) {
        unsigned b, edge, fall, repeat, gated;

        (void)plat_pad_read(&pad);
        b = pad.connected ? pad.buttons : 0u;
        if (b) input_seen = 1u;
        edge = b & ~prev;
        fall = prev & ~b;
        prev = b;

        if (b & PK_RELEASE_MASK) { if (settle < PK_RELEASE_SETTLE) settle = 0u; }
        else if (settle < PK_RELEASE_SETTLE) settle++;
        gated = (settle < PK_RELEASE_SETTLE) ? 1u : 0u;

        if (!gated) {
            if (b & (PAD_UP | PAD_DOWN)) hold++; else hold = 0;
            repeat = (hold > SNES_REPEAT_DELAY && ((hold - SNES_REPEAT_DELAY) % SNES_REPEAT_RATE) == 0u) ? 1u : 0u;

            if ((edge & PAD_UP)   || (repeat && (b & PAD_UP)))   { if (picker_row > 0) picker_row--; }
            if ((edge & PAD_DOWN) || (repeat && (b & PAD_DOWN))) { if (picker_row + 1u < n) picker_row++; }
            if (edge & PAD_L1) { picker_row = (picker_row >= PK_ROWS) ? picker_row - PK_ROWS : 0u; }
            if (edge & PAD_R1) { picker_row += PK_ROWS; if (picker_row >= n) picker_row = n - 1u; }

            /* Launch and exit fire on the RELEASE edge, armed by the press. */
            if (edge & PAD_CROSS)  cross_armed = 1u;
            if (edge & PAD_CIRCLE) circle_armed = 1u;
            if ((fall & PAD_CROSS) && cross_armed)   return (int)picker_row;
            if ((fall & PAD_CIRCLE) && circle_armed) return -1;

            if (edge & PAD_TRIANGLE) {
                present_mode = (present_mode == SNES_PRESENT_FILL) ? SNES_PRESENT_PERFECT : SNES_PRESENT_FILL;
                printf("SNES: presentation mode -> %s\n", present_mode_name(present_mode));
            }
            if (edge & PAD_SQUARE) {
                diag_mode ^= 1u;
                printf("SNES: diagnostics -> %s\n", diag_mode ? "ON" : "OFF");
            }
        }

        if (picker_row < first) first = picker_row;
        if (picker_row >= first + PK_ROWS) first = picker_row - PK_ROWS + 1u;

        picker_draw(picker_row, first, n, (int)gated, (int)cross_armed);
        ui_present();
        (void)ext;
    }
    return -2;
}

#ifdef SNES_PROFILE
/* ===================================================== MEASUREMENT ONLY ==== */
/* Per-phase wall-clock timing of the play loop, from the runtime's existing
 * microsecond clock. Compiled in ONLY with -DSNES_PROFILE (make PROFILE=1);
 * the shipping baseline never carries it. Nothing here changes behaviour: the
 * phases are timed where they already are, in the order they already run. */
enum { PF_IN, PF_CORE, PF_PIX, PF_BLIT, PF_HUD, PF_PRES, PF_APULL, PF_ADRAIN,
       PF_OTHER, PF_TOTAL, PF_COUNT };
static const char *pf_name[PF_COUNT] = { "IN", "CORE", "PIX", "BLIT", "HUD", "PRES",
                                         "APULL", "ADRAIN", "OTHER", "TOTAL" };
struct prof { u64 sum[PF_COUNT]; u64 peak[PF_COUNT]; unsigned n, le17, le34, gt34; };
static struct prof pf_win, pf_life, pf_shown;   /* window / session / last window (HUD) */
static char pf_line[240];

static void pf_add(struct prof *p, int k, u64 us)
{
    p->sum[k] += us;
    if (us > p->peak[k]) p->peak[k] = us;
}
static void pf_frame(struct prof *p, u64 total_us)
{
    p->n++;
    if (total_us <= 17000u) p->le17++;          /* fits one 60 Hz period      */
    else if (total_us <= 34000u) p->le34++;     /* missed one vsync           */
    else p->gt34++;                             /* missed two or more         */
}
static void pf_zero(struct prof *p)
{
    unsigned i;
    for (i = 0; i < PF_COUNT; i++) { p->sum[i] = 0u; p->peak[i] = 0u; }
    p->n = 0u; p->le17 = 0u; p->le34 = 0u; p->gt34 = 0u;
}
static void pf_print(const char *tag, const struct prof *p)
{
    unsigned i, o;
    if (!p->n) return;
    o = (unsigned)snprintf(pf_line, sizeof pf_line, "SNES: PROF %s n %u avg_us", tag, p->n);
    for (i = 0; i < PF_COUNT && o < sizeof pf_line; i++)
        o += (unsigned)snprintf(pf_line + o, sizeof pf_line - o, " %s %u", pf_name[i], (unsigned)(p->sum[i] / p->n));
    printf("%s\n", pf_line);
    o = (unsigned)snprintf(pf_line, sizeof pf_line, "SNES: PROF %s peak_us", tag);
    for (i = 0; i < PF_COUNT && o < sizeof pf_line; i++)
        o += (unsigned)snprintf(pf_line + o, sizeof pf_line - o, " %s %u", pf_name[i], (unsigned)p->peak[i]);
    printf("%s\n", pf_line);
    printf("SNES: PROF %s frames <=17ms %u <=34ms %u >34ms %u\n", tag, p->le17, p->le34, p->gt34);
}
#define PF_T()    (clock_up ? plat_time_us() : 0u)
#define PF_LAP(k) do { u64 pf_now_ = PF_T(); pf_add(&pf_win, (k), pf_now_ - pf_t); \
                       pf_add(&pf_life, (k), pf_now_ - pf_t); pf_t = pf_now_; } while (0)
#else
#define PF_LAP(k) do { } while (0)
#endif

/* ============================================================ play HUD ===== */
static void hud_draw(u32 *fb, const char *name, unsigned frames, unsigned fps100,
                     const struct snes_audio_stats *aud, const struct snes_save_state *sv,
                     unsigned nonzero_px)
{
    unsigned i;

    /* top band: UI rows 0..14 */
    fill_rect(surface, 0, 0, UI_W, 15, C_BAND);
    snprintf(linebuf, sizeof linebuf, "LUAP0RT SNES  %s", name);
    draw_str(surface, 4, 4, linebuf, C_HEAD);
    /* bottom band: UI rows 255..269 */
    fill_rect(surface, 0, 255, UI_W, 15, C_BAND);
    draw_str(surface, 4, 259, "HOLD L1+R1+L2+R2 = PICKER   CROSS B  CIRCLE A  SQUARE Y  TRIANGLE X", C_MUTED);
    /* left pillar: UI cols 0..111 */
    fill_rect(surface, 0, 15, 112, 240, C_BG);
    draw_str(surface, 4, 20, "STAGES", C_HEAD);
    for (i = 0; i < ST_COUNT; i++) {
        int y = 32 + (int)i * 10;
        draw_str(surface, 4, y, stage_short[i], C_TEXT);
        draw_str(surface, 4 + 8 * 8, y, stage_word(stage_val[i]), stage_col(stage_val[i]));
    }
    /* left pillar, below the stages: presentation facts (14 columns) */
    if (plan_valid) {
        draw_str(surface, 4, 146, plan_cur.mode_used == SNES_PRESENT_DIAG ? "DIAG 2X" :
                 plan_cur.mode_used == SNES_PRESENT_FILL ? "FILL 5X" : "PERFECT", C_HEAD);
        snprintf(linebuf, sizeof linebuf, "%uX%u%s%s", plan_cur.width, plan_cur.height,
                 plan_cur.interlaced ? " I" : "", plan_cur.hires ? " H" : "");
        draw_str(surface, 4, 156, linebuf, C_TEXT);
        draw_str(surface, 4, 166, present_mode == SNES_PRESENT_FILL ? "MODE FILL" : present_mode == SNES_PRESENT_WIDE ? "MODE ZOOM" : "MODE PERF", C_MUTED);
        if (plan_cur.fallback) {
            draw_str(surface, 4, 176, "FILL->PERF", C_WARN);
            draw_str(surface, 4, 186, plan_cur.reason, C_WARN);
        }
    }
    draw_str(surface, 4, 200, "L3+R3 DIAG", C_MUTED);
    /* right pillar: UI cols 368..479 */
    fill_rect(surface, 368, 15, 112, 240, C_BG);
    draw_str(surface, 372, 20, "LIVE", C_HEAD);
    snprintf(linebuf, sizeof linebuf, "F %u", frames);            draw_str(surface, 372, 32, linebuf, C_TEXT);
    snprintf(linebuf, sizeof linebuf, "FPS %u.%u", fps100 / 100u, (fps100 / 10u) % 10u);
    draw_str(surface, 372, 42, linebuf, C_TEXT);
    snprintf(linebuf, sizeof linebuf, "PX %u", nonzero_px);       draw_str(surface, 372, 52, linebuf, C_TEXT);
    snprintf(linebuf, sizeof linebuf, "AFILL %u", aud->fill);     draw_str(surface, 372, 62, linebuf, C_TEXT);
    snprintf(linebuf, sizeof linebuf, "GRAIN %u", aud->grains);   draw_str(surface, 372, 72, linebuf, C_TEXT);
    snprintf(linebuf, sizeof linebuf, "UNDER %u", aud->underruns);draw_str(surface, 372, 82, linebuf, C_TEXT);
    snprintf(linebuf, sizeof linebuf, "PEAK %u", aud->peak);      draw_str(surface, 372, 92, linebuf, C_TEXT);
    snprintf(linebuf, sizeof linebuf, "PAD %s", input_seen ? "SEEN" : "NONE");
    draw_str(surface, 372, 102, linebuf, input_seen ? C_OK : C_WARN);
    snprintf(linebuf, sizeof linebuf, "SRAM %uK", sv->ram_size / 1024u);
    draw_str(surface, 372, 112, linebuf, C_TEXT);
    draw_str(surface, 372, 122, sv->ram_size ? (sv->pending ? "SAV PEND" : "SAV IDLE") : "SAV NONE",
             sv->ram_size ? (sv->pending ? C_WARN : C_OK) : C_MUTED);
    snprintf(linebuf, sizeof linebuf, "COMMIT %u", sv->commits); draw_str(surface, 372, 132, linebuf, C_TEXT);
    snprintf(linebuf, sizeof linebuf, "SESS %u", sessions_started); draw_str(surface, 372, 142, linebuf, C_MUTED);
#ifdef SNES_PROFILE
    /* MEASUREMENT ONLY: averages (ms) of the last completed 600-frame window. */
    if (pf_shown.n) {
        static const int order[8] = { PF_CORE, PF_PIX, PF_BLIT, PF_HUD, PF_PRES, PF_APULL, PF_ADRAIN, PF_TOTAL };
        for (i = 0; i < 8u; i++) {
            unsigned t10 = (unsigned)(pf_shown.sum[order[i]] / pf_shown.n / 100u);   /* 0.1 ms units */
            snprintf(linebuf, sizeof linebuf, "%s %u.%u", pf_name[order[i]], t10 / 10u, t10 % 10u);
            draw_str(surface, 372, 152 + (int)i * 10, linebuf, order[i] == PF_TOTAL ? C_HEAD : C_TEXT);
        }
        snprintf(linebuf, sizeof linebuf, "MISS %u/%u", pf_shown.le34 + pf_shown.gt34, pf_shown.n);
        draw_str(surface, 372, 232, linebuf, C_WARN);
    }
#endif

    hud_blit_rect(fb, 0, 0, UI_W, 15);
    hud_blit_rect(fb, 0, 255, UI_W, 15);
    hud_blit_rect(fb, 0, 15, 112, 240);
    hud_blit_rect(fb, 368, 15, 112, 240);
}

static unsigned count_nonzero(const unsigned char *px)
{
    /* Sample every 8th pixel of every 4th row: 512*480/32 = 7680 samples. */
    unsigned y, x, n = 0;
    for (y = 0; y < SNES_FB_H; y += 4u) {
        const u32 *row = (const u32 *)(px + y * SNES_FB_STRIDE);
        for (x = 0; x < SNES_FB_W; x += 8u) if (row[x] & 0x00FFFFFFu) n++;
    }
    return n;
}

/* SNES DIRECT: non-NULL = this payload was started by the frontend for ONE game. Assigned only after the
   relocations (a static is not writable before them); 0 means the pinned picker build's behaviour. */
static struct lpl_block *snes_lpl;
/* SNES A1 BEGIN */
#ifndef SNES_A1_DIAG
#define SNES_A1_DIAG 0
#endif
#if SNES_A1_DIAG
#include <string.h>                        /* memset (runtime libc)                                              */
/* SNES-A1 read-only diagnostics (snes_a1/tools/sa1_apply.py has the why). The calls below are reached through the
   link (-Wl,--wrap=..., the SNES-A1 build only); each times the real call and returns its result unchanged. */
#define A1_WIN     600u
#define A1_LATE_US 25024u                  /* 1.5 x 16683 us: the frame missed a 59.94 Hz refresh                 */
#define A1_GAP_US  16000u                  /* a 3-grain port runs dry after 16.0 ms without a new grain            */
#define A1_GAP4_US 21333u                  /* the same for a 4-grain port                                         */
struct a1acc {
    u64 n, np, per, core, flip, drain, pull, obs, fill_sum, gap_excess;
    u32 per_max, core_max, flip_max, drain_max, call_max, obs_max, late, grains, zero, gaps, gaps4, gap_max;
    u32 fill_min, fill_max, sp, s0, sm;
};
static struct a1acc a1w, a1s;              /* the current window, the whole session                              */
static unsigned a1_on;                     /* 1 while the session loop runs                                       */
static u64 a1_prev, a1_last_sub;           /* the previous iteration's start; the end of the last submit          */
static u32 a1_first, a1_u0, a1_o0;         /* the window's first frame; ring under/over counts at session start   */
static u32 f_core, f_flip, f_drain, f_call, f_pull, f_obs, f_grains;   /* this frame                             */
static u64 a1_sv_t0, a1_sv_t1;             /* save commit: prepare start; write-window open end                   */
static u32 a1_sv_prep, a1_sv_open, a1_sv_n, a1_sv_max, a1_sv_tot;
static void a1_zero(struct a1acc *a)
{
    memset(a, 0, sizeof *a);
    a->fill_min = 0xFFFFFFFFu;
}
static void a1_both_gap(u32 g)
{
    struct a1acc *a[2] = { &a1w, &a1s };
    for (int i = 0; i < 2; i++) {
        if (g > A1_GAP_US) { a[i]->gaps++; a[i]->gap_excess += g - A1_GAP_US; }
        if (g > A1_GAP4_US) a[i]->gaps4++;
        if (g > a[i]->gap_max) a[i]->gap_max = g;
    }
}
static void a1_print(const char *kind, u32 f0, u32 f1, const struct a1acc *a)
{
    u32 n = a->n ? (u32)a->n : 1u, np = a->np ? (u32)a->np : 1u;
    u32 fps = a->per ? (u32)(a->np * 100000000ull / a->per) : 0u;
    u32 gps = a->per ? (u32)((u64)a->grains * 100000000ull / a->per) : 0u;
    printf("SNES A1 %s: frames %u-%u: %u.%02u fps; period avg %u max %u us, late %u; core avg %u max %u; flip wait avg %u max %u; "
           "drain avg %u max %u (one call max %u); pull avg %u; save-observe avg %u max %u us\n",
           kind, f0, f1, fps / 100u, fps % 100u, (u32)(a->per / np), a->per_max, a->late, (u32)(a->core / n), a->core_max,
           (u32)(a->flip / n), a->flip_max, (u32)(a->drain / n), a->drain_max, a->call_max, (u32)(a->pull / n), (u32)(a->obs / n), a->obs_max);
    printf("SNES A1 %s audio: frames %u-%u: grains %u (%u.%02u/s of 187.50), zero-grain %u; submit gaps >16 ms %u (excess %u us), "
           ">21.3 ms %u, max %u us; ring fill min %u avg %u max %u; servo +4 %u, 0 %u, -4 %u\n",
           kind, f0, f1, a->grains, gps / 100u, gps % 100u, a->zero, a->gaps, (u32)a->gap_excess, a->gaps4, a->gap_max,
           a->fill_min == 0xFFFFFFFFu ? 0u : a->fill_min, (u32)(a->fill_sum / n), a->fill_max, a->sp, a->s0, a->sm);
}
static void a1_add(struct a1acc *a, u32 per, u32 fill)
{
    a->n++;
    if (per) { a->np++; a->per += per; if (per > a->per_max) a->per_max = per; if (per > A1_LATE_US) a->late++; }
    a->core += f_core;   if (f_core > a->core_max) a->core_max = f_core;
    a->flip += f_flip;   if (f_flip > a->flip_max) a->flip_max = f_flip;
    a->drain += f_drain; if (f_drain > a->drain_max) a->drain_max = f_drain;
    if (f_call > a->call_max) a->call_max = f_call;
    a->pull += f_pull;
    a->obs += f_obs;     if (f_obs > a->obs_max) a->obs_max = f_obs;
    a->grains += f_grains; if (!f_grains) a->zero++;
    a->fill_sum += fill; if (fill < a->fill_min) a->fill_min = fill; if (fill > a->fill_max) a->fill_max = fill;
}
/* Called at the top of every loop iteration: closes the previous frame (period = start to start) and opens this one. */
static void a1_frame(unsigned iter)
{
    u64 now = plat_time_us();
    if (a1_prev) {
        struct snes_audio_stats st;
        snes_audio_stats(&st);
        u32 per = (u32)(now - a1_prev);
        a1_add(&a1w, per, st.fill);
        a1_add(&a1s, per, st.fill);
        if (a1w.n >= A1_WIN) { a1_print("window", a1_first, iter - 1u, &a1w); a1_zero(&a1w); a1_first = iter; }
    }
    a1_prev = now;
    f_core = f_flip = f_drain = f_call = f_pull = f_obs = f_grains = 0u;
}
static void a1_session_start(void)
{
    struct snes_audio_stats st;
    snes_audio_stats(&st);
    a1_zero(&a1w); a1_zero(&a1s);
    a1_prev = 0u; a1_last_sub = 0u; a1_first = 1u; a1_u0 = st.underruns; a1_o0 = st.overruns;
    a1_on = 1u;
    printf("SNES A1: diagnostics ON -- timing through the link, nothing changed; windows of %u frames\n", A1_WIN);
}
static void a1_session_end(unsigned iter)
{
    struct snes_audio_stats st;
    a1_on = 0u;
    snes_audio_stats(&st);
    if (a1w.n) a1_print("window", a1_first, iter - 1u, &a1w);
    if (a1s.n) a1_print("SESSION", 1u, iter - 1u, &a1s);
    printf("SNES A1 SESSION extra: ring underruns %u, overruns %u (this session); save commits in play %u, longest %u us, total %u us\n",
           st.underruns - a1_u0, st.overruns - a1_o0, a1_sv_n, a1_sv_max, a1_sv_tot);
}
void __real_snes_core_run_frame(Snes *s);
void __wrap_snes_core_run_frame(Snes *s)
{
    u64 t = plat_time_us();
    __real_snes_core_run_frame(s);
    if (a1_on) f_core += (u32)(plat_time_us() - t);
}
unsigned __real_snes_audio_pull(Snes *s);
unsigned __wrap_snes_audio_pull(Snes *s)
{
    u64 t = plat_time_us();
    unsigned r = __real_snes_audio_pull(s);
    if (a1_on) {
        f_pull += (u32)(plat_time_us() - t);
        if (r > SNES_AUDIO_FRAME_NOMINAL) { a1w.sp++; a1s.sp++; }
        else if (r < SNES_AUDIO_FRAME_NOMINAL) { a1w.sm++; a1s.sm++; }
        else { a1w.s0++; a1s.s0++; }
    }
    return r;
}
unsigned __real_snes_audio_drain(unsigned max_grains);
unsigned __wrap_snes_audio_drain(unsigned max_grains)
{
    u64 t = plat_time_us();
    unsigned g = __real_snes_audio_drain(max_grains);
    u64 e = plat_time_us();
    if (a1_on) {
        u32 d = (u32)(e - t);
        f_drain += d; if (d > f_call) f_call = d;
        f_grains += g;
        if (g) {
            if (a1_last_sub) a1_both_gap((u32)(t - a1_last_sub));
            a1_last_sub = e;
        }
    }
    return g;
}
int __real_plat_video_present(int index, u32 frame_id);
int __wrap_plat_video_present(int index, u32 frame_id)
{
    u64 t = plat_time_us();
    int r = __real_plat_video_present(index, frame_id);
    if (a1_on) f_flip += (u32)(plat_time_us() - t);
    return r;
}
int __real_snes_save_observe(struct snes_save_state *st, Snes *s);
int __wrap_snes_save_observe(struct snes_save_state *st, Snes *s)
{
    u64 t = plat_time_us();
    int r = __real_snes_save_observe(st, s);
    if (a1_on) f_obs += (u32)(plat_time_us() - t);
    return r;
}
int __real_snes_core_battery_save(Snes *s, unsigned char *dst);
int __wrap_snes_core_battery_save(Snes *s, unsigned char *dst)
{
    u64 t = plat_time_us();
    int r = __real_snes_core_battery_save(s, dst);
    a1_sv_t0 = t; a1_sv_prep = (u32)(plat_time_us() - t);
    return r;
}
int __real_plat_savedata_begin_write(void);
int __wrap_plat_savedata_begin_write(void)
{
    u64 t = plat_time_us();
    int r = __real_plat_savedata_begin_write();
    a1_sv_t1 = plat_time_us();
    a1_sv_open = (u32)(a1_sv_t1 - t);
    if (!a1_sv_t0 || a1_sv_t0 > t) a1_sv_t0 = t;
    return r;
}
int __real_plat_savedata_end_write(void);
int __wrap_plat_savedata_end_write(void)
{
    u64 t = plat_time_us();
    int r = __real_plat_savedata_end_write();
    u64 e = plat_time_us();
    u32 tot = a1_sv_t0 ? (u32)(e - a1_sv_t0) : 0u;
    if (a1_on) { a1_sv_n++; a1_sv_tot += tot; if (tot > a1_sv_max) a1_sv_max = tot; }
    printf("SNES A1 SAVE: commit (%s): total %u us = prepare %u + window open %u + write %u + window close %u; close rc %d\n",
           a1_on ? "in play" : "outside play", tot, a1_sv_prep, a1_sv_open, (u32)(t - a1_sv_t1), (u32)(e - t), r);
    a1_sv_t0 = 0u; a1_sv_prep = 0u;
    return r;
}
#endif
/* SNES A1 END */
/* SNES A2 BEGIN */
#ifndef SNES_A2_DEFER
#define SNES_A2_DEFER 0
#endif
#if SNES_A2_DEFER
/* SNES-A2 deferred flip wait (snes_a2/tools/sa2_apply.py has the why). The two calls are gba_a2/platform.c's A2 block. */
int  plat_video_submit_deferred(int index, u32 frame_id);
void plat_video_wait_deferred(void);
static u32 a2_pending;                    /* 1 while ONE deferred flip's completion event is outstanding          */
static u32 a2_waits, a2_waits_long;       /* pre-draw waits this session; those over 2 ms (the display held us)   */
static u32 a2_wait_max, a2_presub;        /* longest pre-draw wait (us); waits at a submit (none expected)        */
static u32 a2_drained;                    /* the last flip, consumed right after the loop                        */
/* Consume the outstanding flip's completion event, timed; with SNES-A1 on it is A1's flip wait. */
static void a2_wait_now(void)
{
    u64 t0 = plat_time_us();
    plat_video_wait_deferred();
    a2_pending = 0u;
    u32 w = (u32)(plat_time_us() - t0);
    a2_waits++;
    if (w > 2000u) a2_waits_long++;
    if (w > a2_wait_max) a2_wait_max = w;
#if SNES_A1_DIAG
    if (a1_on) f_flip += w;
#endif
}
#endif
/* SNES A2 END */
static unsigned snes_audio_shared;   /* SNES DIRECT (G4): the port belongs to the session; handed back open */
/* V1_C4 BEGIN (S4) */
#ifndef SNES_V1C4_S4
#define SNES_V1C4_S4 0
#endif
#if SNES_V1C4_S4
#define S4_LPL_SAVE_ID 0x340u   /* lpl_handoff.h LPL_OFF_CONS_SAVE_ID: the frontend's first-copy backup reads it */
_Static_assert(__builtin_offsetof(struct lpl_block, trc_reserved) == S4_LPL_SAVE_ID &&
               sizeof(((struct lpl_block *)0)->trc_reserved) == 16u, "S4: the save-id slot is the tracer record's trc_reserved");
static void s4_handover(unsigned identity)   /* "<8 lower hex>" + NUL; byte 0 last, so a partial id never reads as valid */
{
    static const char hx[] = "0123456789abcdef";
    unsigned char *d = (unsigned char *)snes_lpl + S4_LPL_SAVE_ID;
    int i;
    for (i = 7; i >= 1; i--) d[i] = (unsigned char)hx[(identity >> (4 * (7 - i))) & 0xFu];
    d[8] = 0u;
    d[0] = (unsigned char)hx[(identity >> 28) & 0xFu];
    printf("SNES S4: save id %s handed to the frontend (launch block 0x340) for its USB backup\n", (const char *)d);
}
#endif
/* V1_C4 END */
/* V1_C4 BEGIN (SNES chips) */
#if SNES_V1C4_CHIPS
static void fc_adr_text(char *dst, unsigned cap, unsigned adr)   /* "$xxxx" register, "$xxxxxx" bus address */
{
    snprintf(dst, cap, adr > 0xFFFFu ? "$%06X" : "$%04X", adr);
}
static void sa1_failclosed_report(const struct snes_core_failclosed *fc, unsigned frames_emu)
{
    char at[12];
    fc_adr_text(at, sizeof at, fc->adr);
    printf("SNES: SA-1 FEATURE NOT SUPPORTED: %s %s by %s f=%u (triggers %u, emulated %u) -- status %d, boundary commit SKIPPED\n",
           fc->group, at, fc->side, fc->frame, fc->count, frames_emu, SNES_SA1_FEATURE_UNSUPPORTED);
}
#endif
/* V1_C4 END */

/* =============================================================== session === */
static int session_run(struct ext_args *ext, unsigned sel)
{
    const struct snes_lib_entry *e = &lib.e[sel];
    /* SNES DIRECT: the frontend's path (up to 255 characters) and title, never a copy into the 128-byte
       library entry; the picker build keeps using the entry. */
    const char *rom_path = snes_lpl ? snes_lpl->path  : e->path;
    const char *rom_name = snes_lpl ? snes_lpl->title : e->name;
    struct snes_rom_image img;
    struct snes_save_state sv;
    struct snes_audio_stats aud;
    struct plat_pad_state pad;
    u64 mark, mark_after;
    unsigned iter, frames_emu = 0, frames_pres = 0, flip_fail = 0;
    unsigned nonzero_px = 0, fps100 = 0, settle_commits = 0;
    u64 t0 = 0, t_last = 0; unsigned f_last = 0;
    int rc, end_status = SNES_ST_OK, chord = 0;
    struct snes_core_geom geom;
    unsigned clear_pending = 0;
/* V1_C4 BEGIN (SNES chips) */
#if SNES_V1C4_CHIPS
    struct snes_core_failclosed fc = { 0u, 0u, 0u, "NONE", "-" };
    unsigned fc_hit = 0u;
#endif
/* V1_C4 END */

    sessions_started++;
    stage_set(ST_LOAD,   SV_PENDING, "");
    stage_set(ST_RESET,  SV_PENDING, "");
    stage_set(ST_FRAME1, SV_PENDING, "");

    mark = arena_mark();
    printf("SNES: SESSION %u  %s  arena mark %u\n", sessions_started, rom_path, (unsigned)mark);

    /* ---- step 511: ROM read into the arena ------------------------------ */
    ext->step = STEP_ROMREAD;
    rc = snes_rom_read(rom_path, &img);
    if (rc != SNES_ROM_OK) {
        snprintf(linebuf, sizeof linebuf, "READ RC %d", rc);
        stage_set(ST_LOAD, SV_FAIL, linebuf);
        end_status = SNES_ROM_READ_FAIL;
        goto done;
    }
    ext->dbg[0] = img.len; ext->dbg[1] = img.fnv;
    snprintf(linebuf, sizeof linebuf, "%uK FNV %08X", img.len / 1024u, img.fnv);
    printf("SNES: ROM read %u bytes, cap %u, fnv %08x\n", img.len, img.cap, img.fnv);

    /* ---- step 511b (SNES-C0): enhancement-chip identification ----------- */
    /* Pure inspection of the raw image; the buffer is not modified and the
       core is not touched. Recognized-but-unimplemented chips and unknown
       coprocessor configurations refuse HERE -- before snes_core_load, before
       any reset, before any first frame -- so no unsupported cartridge ever
       executes under plain mapping. Plain carts continue unchanged. */
    {
        struct snes_chip_view cv;
        (void)snes_chip_inspect(img.data, img.len, &cv);
        meta[sel].chip_checked = 1u;
        meta[sel].chip_refused = cv.refuse;
        meta[sel].chip_unknown = cv.unknown;
        meta[sel].chip_id      = cv.id;
        meta[sel].chip_ident   = cv.ident;
        meta[sel].chip_name    = cv.name;
        ext->dbg[7] = ((u64)cv.ident << 16) | (u64)cv.id; /* slot 7: unused; 3 is the user id INPUT */
        printf("SNES: CHIP %s ident=0x%04X header%s type %u save %s -- %s\n",
               cv.name, cv.ident, cv.headered ? "+512" : " bare", cv.cart_type,
               snes_chip_save_name(cv.save_class),
               cv.refuse ? "REFUSED" : "SUPPORTED PATH");
        if (cv.refuse) {
            printf("SNES: CHIP %s ident=0x%04X -- REFUSED\n", cv.name, cv.ident);
            snprintf(linebuf, sizeof linebuf, "CHIP %s", cv.name);
            stage_set(ST_LOAD, SV_FAIL, linebuf);
            end_status = SNES_CHIP_UNSUPPORTED;
            goto done;
        }
    }

    /* ---- step 512: core load + hard reset ------------------------------- */
    ext->step = STEP_ROMLOAD;
    if (!snes_core_load(core, img.data, img.len)) {
        stage_set(ST_LOAD, SV_FAIL, "CORE REFUSED");
        end_status = SNES_ROM_LOAD_FAIL;
        goto done;
    }
    stage_set(ST_LOAD, SV_PASS, linebuf);
    {
        int was_pal = snes_core_is_pal(core);
        snes_core_force_ntsc(core);       /* the donor forced NTSC timing too */
        if (snes_core_frames(core) != 0u) {
            stage_set(ST_RESET, SV_FAIL, "FRAMES != 0");
            end_status = SNES_RESET_BAD;
            goto done;
        }
        stage_set(ST_RESET, SV_PASS, was_pal ? "PAL->NTSC" : "NTSC");
        printf("SNES: rom %u ram %u region %s\n", snes_core_rom_size(core),
               snes_core_ram_size(core), was_pal ? "PAL (forced NTSC)" : "NTSC");
        /* Cache the facts the core just established for the picker's panel:
           no file is re-read and no header is re-parsed for this. */
        meta[sel].launched = 1u;
        meta[sel].rom_size = snes_core_rom_size(core);
        meta[sel].ram_size = snes_core_ram_size(core);
        meta[sel].pal      = was_pal ? 1u : 0u;
        meta[sel].type     = snes_core_cart_type(core);
        snes_core_cart_title(core, meta[sel].title, sizeof meta[sel].title);
        printf("SNES: cart \"%s\" %s\n", meta[sel].title, snes_core_cart_type_name(core));
    }

    /* ---- step 513: battery restore -------------------------------------- */
    ext->step = STEP_RESTORE;
    (void)snes_save_bind(&sv, core, img.fnv);
    if (!save_up) {
        stage_set(ST_SAVE, SV_FAIL, "NO SERVICE");
    } else if (!sv.ram_size) {
        stage_set(ST_SAVE, SV_PASS, "NO BATTERY ROM");
    } else {
        rc = snes_save_restore(&sv, core, batt_scratch);
        if (rc == SNES_SAVE_OK)          snprintf(linebuf, sizeof linebuf, "RESTORED %uB", sv.restored_bytes);
        else if (rc == SNES_SAVE_NOFILE) snprintf(linebuf, sizeof linebuf, "NEW %uB", sv.ram_size);
        else                             snprintf(linebuf, sizeof linebuf, "RESTORE %s", snes_save_rcname(rc));
        stage_set(ST_SAVE, rc >= 0 ? SV_PASS : SV_FAIL, linebuf);
        printf("SNES: save %s -> %s\n", sv.path, snes_save_rcname(rc));
    }
    /* SNES DIRECT: a battery game whose existing save cannot be used, or that has no save service, is NOT
       started: it could only run on empty battery RAM, and its first save would overwrite the file. */
    if (snes_lpl && !snes_direct_save_ok(sv.ram_size, (int)save_up, sv.restore_rc)) {
        printf("SNES: battery save %s %s -- the game is NOT started; the file is left exactly as it is\n",
               sv.path, save_up ? snes_save_rcname(sv.restore_rc) : "has no save service");
        stage_set(ST_SAVE, SV_FAIL, save_up ? "UNUSABLE - NOT STARTED" : "NO SERVICE - NOT STARTED");
        end_status = SNES_SAVE_HELD;
        goto done;
    }

    snes_audio_reset();
    snes_input_chord_reset();
/* S1P1 SPLASH BEGIN */
#if SNES_DIRECT_SPLASH_HELD
    unsigned s1p_held = snes_splash_live;   /* the frontend's splash is still the frame on screen (buffer 0) */
    snes_splash_live = 0u;
    if (s1p_held) {                         /* clear only the buffer that is not shown; buffer 0 is cleared as it comes up */
        snes_present_clear(fb1);
        clear_pending = 1u;
    } else {
#endif
/* S1P1 SPLASH END */
    snes_present_clear(fb0);
    snes_present_clear(fb1);
/* S1P1 SPLASH BEGIN */
#if SNES_DIRECT_SPLASH_HELD
    }
#endif
/* S1P1 SPLASH END */

    /* ---- step 514: controlled first frame ------------------------------- */
    ext->step = STEP_FIRSTFRAME;
    snes_core_run_frame(core);
    frames_emu++;
/* V1_C4 BEGIN (SNES chips) */
#if SNES_V1C4_CHIPS
    if (snes_core_failclosed(core, &fc)) {             /* -724 at the first frame: nothing deferred is outstanding yet */
        end_status = SNES_SA1_FEATURE_UNSUPPORTED;
        sa1_failclosed_report(&fc, frames_emu);
        goto done;
    }
#endif
/* V1_C4 END */
    /* The core returns at the START of vblank with the visible lines rendered;
       its frame counter only moves when the raster wraps, i.e. during the next
       call (snes_core.h). Attempt 2 demanded counter == 1 here and failed on
       hardware with NO ADVANCE. Advance = in vblank, or counter moved (a DMA
       that swallowed the vblank), exactly what the donor presents from. */
    if (!snes_core_in_vblank(core) && snes_core_frames(core) == 0u) {
        stage_set(ST_FRAME1, SV_FAIL, "NO ADVANCE");
        end_status = SNES_FIRST_FRAME_BAD;
        goto done;
    }
    snes_core_get_pixels(core, fbcopy);
    nonzero_px = count_nonzero(fbcopy);
    snprintf(linebuf, sizeof linebuf, "VBL %u PX %u", snes_core_frames(core), nonzero_px);
    stage_set(ST_FRAME1, SV_PASS, linebuf);
    snes_audio_stats(&aud);
    /* The presentation plan for this session: the geometry the core just
       decided, the mode the operator chose (or the diagnostics layout). Both
       framebuffers were cleared above, so no letterbox residue remains. */
    snes_core_geometry(core, &geom);
    plan_valid = 0u;
    plan_update(&geom);
/* S1P1 SPLASH BEGIN */
#if SNES_DIRECT_SPLASH_HELD
    if (s1p_held) {                         /* the first game frame is drawn off screen (buffer 1), then shown */
        if (diag_mode) {
            snes_present_blit(fb1, fbcopy);
            hud_draw(fb1, rom_name, 1u, 0u, &aud, &sv, nonzero_px);
        } else {
            snes_present_draw(fb1, fbcopy, &plan_cur);
        }
        if (plat_video_present(1, frame_id++) < 0) flip_fail++; else { frames_pres++; total_presented++; }
    } else {
#endif
/* S1P1 SPLASH END */
    if (diag_mode) {
        snes_present_blit(fb0, fbcopy);
        hud_draw(fb0, rom_name, 1u, 0u, &aud, &sv, nonzero_px);
    } else {
        snes_present_draw(fb0, fbcopy, &plan_cur);
    }
    if (plat_video_present(0, frame_id++) < 0) flip_fail++; else { frames_pres++; total_presented++; }
/* S1P1 SPLASH BEGIN */
#if SNES_DIRECT_SPLASH_HELD
    }
#endif
/* S1P1 SPLASH END */
    printf("SNES: first frame presented, nonzero sample px %u\n", nonzero_px);

    /* ---- step 515: the session ------------------------------------------ */
    ext->step = STEP_SESSION;
    t0 = clock_up ? plat_time_us() : 0u; t_last = t0;
#ifdef SNES_PROFILE
    pf_zero(&pf_win); pf_zero(&pf_life); pf_zero(&pf_shown);
#endif
/* SNES A1 BEGIN */
#if SNES_A1_DIAG
    a1_session_start();
#endif
/* SNES A1 END */
/* SNES A2 BEGIN */
#if SNES_A2_DEFER
    /* Nothing is outstanding here: every flip before the loop is a blocking plat_video_present(), and the previous
       session consumed its last event right after its loop. */
    if (a2_pending) {
        printf("SNES A2: WARNING -- an outstanding flip was recorded at session start; it is consumed now\n");
        plat_video_wait_deferred();
        a2_pending = 0u;
    }
    a2_waits = a2_waits_long = a2_wait_max = a2_presub = a2_drained = 0u;
    printf("SNES A2: deferred flip wait ON -- each flip is submitted on vsync and its completion is awaited just before "
           "the next frame is written into a framebuffer\n");
#endif
/* SNES A2 END */
    for (iter = 1; iter < SNES_PLAY_MAX_ITERS; iter++) {
/* S1P1 SPLASH BEGIN */
#if SNES_DIRECT_SPLASH_HELD
        unsigned active = (iter + s1p_held) & 1u;   /* after a held splash the first frame was buffer 1: go on from buffer 0 */
#else
/* S1P1 SPLASH END */
        unsigned active = iter & 1u;
/* S1P1 SPLASH BEGIN */
#endif
/* S1P1 SPLASH END */
        u32 *fb = active ? fb1 : fb0;
/* SNES A1 BEGIN */
#if SNES_A1_DIAG
        a1_frame(iter);
#endif
/* SNES A1 END */
#ifdef SNES_PROFILE
        u64 pf_t = PF_T(), pf_start = pf_t;
#endif

        if (plat_pad_read(&pad) && pad.connected) {
            struct plat_pad_state gp = pad;
            unsigned zev;
            if (pad.buttons) { input_seen = 1u; input_last = pad.buttons; }
            gp.buttons = zc_step(&zc, pad.buttons, PAD_L3, PAD_R3, PAD_OPTIONS, 0u, &zev);
            snes_input_apply(core, &gp);          /* ZOOM1: the gesture's OPTIONS (START) never reaches the game */
            if (snes_input_chord(pad.buttons)) { chord = 1; break; }
            /* L3+R3 together toggles diagnostics; both are unmapped by the SNES
               adapter, so this never reaches the game. One toggle per press --
               ZOOM1: on the RELEASE, and only when OPTIONS never joined (that is the zoom). */
            if (zev == ZC_EV_PAIR) {
                diag_mode ^= 1u;
                plan_valid = 0u;                 /* re-plan and clear below */
                printf("SNES: diagnostics -> %s (in game)\n", diag_mode ? "ON" : "OFF");
            } else if (zev == ZC_EV_ZOOM) {      /* ZOOM1: L3+R3+OPTIONS, one toggle per gesture */
                present_mode = present_mode == SNES_PRESENT_WIDE ? SNES_PRESENT_FILL : SNES_PRESENT_WIDE;
                if (snes_lpl) snes_lpl->reserved0[1] = (unsigned char)(present_mode == SNES_PRESENT_WIDE);
                zoom_toggles++;
                plan_valid = 0u;                 /* re-plan and clear both buffers below */
                printf("SNES: ZOOM %s (L3+R3+OPTIONS)\n", present_mode == SNES_PRESENT_WIDE ? "ON" : "OFF");
            }
        }
        PF_LAP(PF_IN);

        snes_core_run_frame(core);
        frames_emu++;
/* V1_C4 BEGIN (SNES chips) */
#if SNES_V1C4_CHIPS
        if (snes_core_failclosed(core, &fc)) { fc_hit = 1u; break; }   /* -724: out through the A2 drain below; no commit */
#endif
/* V1_C4 END */
        PF_LAP(PF_CORE);
        /* OPTIMIZATION 1 (2026-09-24): grain submission is DISTRIBUTED, not
         * burst. plat_audio_submit blocks until the previously queued grain has
         * been consumed, so four back-to-back submits after the vsync wait cost
         * up to two grain periods on the frame's critical path (measured: avg
         * 2.65 ms, peak 11.75 ms). One grain is now handed over at each of three
         * existing loop points ~5 ms apart -- after the vsync wait (below, with
         * the pull), here after the core frame, and after the HUD before the
         * flip -- plus one surplus grain here only when the ring holds at least
         * its target cushion. Same grains, same ring, same servo, same frozen
         * call; only WHEN each submit happens changes. No sleep, no pacing. */
        if (audio_up) {
            (void)snes_audio_drain(1u);
            snes_audio_stats(&aud);
            if (aud.fill >= SNES_AUDIO_TARGET_FILL) (void)snes_audio_drain(1u);
            PF_LAP(PF_ADRAIN);
        }
        snes_core_get_pixels(core, fbcopy);
        if ((iter % 30u) == 0u) {
            nonzero_px = count_nonzero(fbcopy);
            if (nonzero_px && stage_val[ST_VIDEO] == SV_PASS && stage_det[ST_VIDEO][0] != 'S') {
                snprintf(linebuf, sizeof linebuf, "SNES PX %u", nonzero_px);
                stage_set(ST_VIDEO, SV_PASS, linebuf);
            }
            if (input_seen && stage_val[ST_INPUT] == SV_PASS && stage_det[ST_INPUT][0] != 'P') {
                snprintf(linebuf, sizeof linebuf, "PRESSED %05X", input_last);
                stage_set(ST_INPUT, SV_PASS, linebuf);
            }
        }
        PF_LAP(PF_PIX);
        if (clock_up && (iter % 60u) == 0u) {
            u64 now = plat_time_us();
            if (now > t_last) fps100 = (unsigned)(((u64)(frames_pres - f_last) * 100000000ull) / (now - t_last));
            t_last = now; f_last = frames_pres;
        }
        PF_LAP(PF_OTHER);

        /* Geometry is the core's per-frame decision (overscan, interlace,
           hires); a change re-plans the rectangle, and a different rectangle
           clears each framebuffer once as it comes up for drawing. */
        snes_core_geometry(core, &geom);
        if (!plan_valid || geom.width != plan_cur.width || geom.height != plan_cur.height ||
            geom.interlaced != plan_cur.interlaced || geom.hires != plan_cur.hires) {
            struct snes_present_plan old = plan_cur;
            unsigned had = plan_valid;
            plan_update(&geom);
            if (!had || snes_present_plan_differs(&old, &plan_cur)) clear_pending = 2u;
        }
/* SNES A2 BEGIN */
#if SNES_A2_DEFER
        if (a2_pending) a2_wait_now();     /* fb was on screen until the outstanding flip completes */
#endif
/* SNES A2 END */
        if (clear_pending) { snes_present_clear(fb); clear_pending--; }
        if (diag_mode) {
            snes_present_blit(fb, fbcopy);
            PF_LAP(PF_BLIT);
            snes_audio_stats(&aud);
            hud_draw(fb, rom_name, frames_emu, fps100, &aud, &sv, nonzero_px);
            PF_LAP(PF_HUD);
        } else {
            snes_present_draw(fb, fbcopy, &plan_cur);
            PF_LAP(PF_BLIT);
            snes_audio_stats(&aud);              /* the counters stay live for the log */
            PF_LAP(PF_HUD);
        }
        if (audio_up) {                       /* OPT 1: third grain, before the flip */
            (void)snes_audio_drain(1u);
            PF_LAP(PF_ADRAIN);
        }
/* SNES A2 BEGIN */
#if SNES_A2_DEFER
        {
            if (a2_pending) { a2_wait_now(); a2_presub++; }   /* never expected: every frame draws first */
            int a2_rc = plat_video_submit_deferred((int)active, frame_id++);
            if (a2_rc < 0) flip_fail++;
            else { frames_pres++; total_presented++; if (a2_rc == 0) a2_pending = 1u; }
        }
#else
/* SNES A2 END */
        if (plat_video_present((int)active, frame_id++) < 0) flip_fail++;
        else { frames_pres++; total_presented++; }
/* SNES A2 BEGIN */
#endif
/* SNES A2 END */
        PF_LAP(PF_PRES);

        if (audio_up) {
            (void)snes_audio_pull(core);
            PF_LAP(PF_APULL);
            (void)snes_audio_drain(1u);       /* OPT 1: first grain, right after the vsync wait */
            if ((iter % 300u) == 0u) {
                snes_audio_stats(&aud);
                if (aud.grains && aud.nonzero && stage_det[ST_AUDIO][0] != 'G') {
                    snprintf(linebuf, sizeof linebuf, "GRAINS %u PK %u", aud.grains, aud.peak);
                    stage_set(ST_AUDIO, SV_PASS, linebuf);
                }
            }
            PF_LAP(PF_ADRAIN);
        }

        if (save_up && snes_save_observe(&sv, core)) {
            rc = snes_save_commit(&sv, core, batt_scratch);
            printf("SNES: settle commit -> %s (%u bytes)\n", snes_save_rcname(rc), sv.committed_bytes);
            if (rc == SNES_SAVE_OK) settle_commits++;
            snprintf(linebuf, sizeof linebuf, "SETTLE %s", snes_save_rcname(rc));
            stage_set(ST_SAVE, rc == SNES_SAVE_OK ? SV_PASS : SV_FAIL, linebuf);
        }

        if ((iter % 600u) == 0u)
            printf("SNES: frame %u presented %u fps100 %u afill %u grains %u under %u over %u\n",
                   frames_emu, frames_pres, fps100, aud.fill, aud.grains, aud.underruns, aud.overruns);
        PF_LAP(PF_OTHER);
#ifdef SNES_PROFILE
        {
            u64 tot = pf_t - pf_start;
            pf_add(&pf_win, PF_TOTAL, tot); pf_add(&pf_life, PF_TOTAL, tot);
            pf_frame(&pf_win, tot);         pf_frame(&pf_life, tot);
            if ((iter % 600u) == 0u) { pf_shown = pf_win; pf_print("WIN", &pf_win); pf_zero(&pf_win); }
        }
#endif
    }
/* SNES A2 BEGIN */
#if SNES_A2_DEFER
    /* EVERY exit of the loop lands here (the chord's break or the loop end). Consume the last frame's completion event
       before anything else touches video. */
    if (a2_pending) {
        plat_video_wait_deferred();
        a2_pending = 0u;
        a2_drained++;
    }
    printf("SNES A2 SESSION: deferred flip wait ON; pre-draw waits %u, over 2 ms %u, longest %u us; waits at a submit %u; "
           "last flip consumed after the loop %u; outstanding now %u (REQUIRE 0)\n",
           a2_waits, a2_waits_long, a2_wait_max, a2_presub, a2_drained, a2_pending);
#endif
/* SNES A2 END */
/* SNES A1 BEGIN */
#if SNES_A1_DIAG
    a1_session_end(iter);
#endif
/* SNES A1 END */
/* V1_C4 BEGIN (SNES chips) */
#if SNES_V1C4_CHIPS
    if (fc_hit) {                                      /* -724: the step-516 boundary commit is SKIPPED */
        end_status = SNES_SA1_FEATURE_UNSUPPORTED;
        sa1_failclosed_report(&fc, frames_emu);
        goto done;
    }
#endif
/* V1_C4 END */
    if (!chord) end_status = SNES_WATCHDOG;
#ifdef SNES_PROFILE
    pf_print("SESSION", &pf_life);
#endif

    /* ---- step 516: commit ----------------------------------------------- */
    ext->step = STEP_COMMIT;
    if (save_up && sv.ram_size) {
        rc = snes_save_commit(&sv, core, batt_scratch);
        printf("SNES: boundary commit -> %s (%u bytes, %u commits)\n",
               snes_save_rcname(rc), sv.committed_bytes, sv.commits);
        if (rc == SNES_SAVE_OK)               snprintf(linebuf, sizeof linebuf, "SAVED %uB", sv.committed_bytes);
        else if (rc == SNES_SAVE_NOTPENDING)  snprintf(linebuf, sizeof linebuf, "UNCHANGED C%u", sv.commits);
        else                                  snprintf(linebuf, sizeof linebuf, "COMMIT %s", snes_save_rcname(rc));
        stage_set(ST_SAVE, rc >= 0 ? SV_PASS : SV_FAIL, linebuf);
    }

/* V1_C4 BEGIN (S4) */
#if SNES_V1C4_S4
    if (snes_lpl && end_status == SNES_ST_OK && save_up && sv.ram_size &&
        (sv.commit_rc == SNES_SAVE_OK || sv.commit_rc == SNES_SAVE_NOTPENDING) &&
        (sv.restore_rc == SNES_SAVE_OK || sv.commits > 0u))
        s4_handover(sv.identity);
#endif
/* V1_C4 END */
done:
    /* ---- step 517: summary ---------------------------------------------- */
    ext->step = STEP_SUMMARY;
    snes_audio_stats(&aud);
    ext->dbg[0] = frames_emu; ext->dbg[1] = frames_pres;
    ext->dbg[4] = (u64)(s64)end_status;
    if (end_status == SNES_ST_OK) sessions_clean++;
    if (snes_lpl) {                      /* SNES DIRECT: the frontend learns how the game ended */
        snes_lpl->res_session = end_status;
        snes_lpl->res_frames  = frames_pres;
        snes_lpl->res_flags  |= LPL_RF_WROTE | (frames_pres ? LPL_RF_PLAYED : 0u);
        printf("SNES ZOOM: toggles %u, now %s\n", zoom_toggles, snes_lpl->reserved0[1] == 1u ? "ON" : "OFF");
    }
    {
        u64 ms = (clock_up && t0) ? (plat_time_us() - t0) / 1000u : 0u;
        ext->dbg[2] = ms;
        snprintf(linebuf, sizeof linebuf, "SESSION %u  %s", sessions_started, rom_name);
        status_screen(linebuf, 0, 0, 0);
        {
            char l1[80], l2[80], l3[80];
            if (end_status == SNES_CHIP_UNSUPPORTED) {
                /* SNES-C0 refusal summary: the chip facts replace the frame/
                   audio lines (nothing ran; both would be zeros). */
                snprintf(l1, sizeof l1, "%s", meta[sel].chip_unknown
                         ? "UNKNOWN COPROCESSOR" : "ENHANCEMENT CHIP NOT SUPPORTED");
                snprintf(l2, sizeof l2, "%s  ID 0x%04X",
                         meta[sel].chip_name ? meta[sel].chip_name : "?",
                         meta[sel].chip_ident);
            } else
/* V1_C4 BEGIN (SNES chips) */
#if SNES_V1C4_CHIPS
            if (end_status == SNES_SA1_FEATURE_UNSUPPORTED) {   /* the game ran until that access; no boundary commit */
                char at[12];
                fc_adr_text(at, sizeof at, fc.adr);
                snprintf(l1, sizeof l1, "SA-1 FEATURE NOT SUPPORTED: %s %s", fc.group, at);
                snprintf(l2, sizeof l2, "BY %s AT FRAME %u  FRAMES %u  NO SAVE COMMIT", fc.side, fc.frame, frames_emu);
            } else
#endif
/* V1_C4 END */
            if (end_status == SNES_SAVE_HELD) {   /* SNES DIRECT: say which save and why */
                snprintf(l1, sizeof l1, "BATTERY SAVE %s", sv.path);
                snprintf(l2, sizeof l2, "%s - LEFT AS IT IS; THE GAME WAS NOT STARTED", save_up ? snes_save_rcname(sv.restore_rc) : "NO SAVE SERVICE");
            } else {
                snprintf(l1, sizeof l1, "FRAMES %u EMULATED  %u PRESENTED  %u MS  FLIP FAIL %u",
                         frames_emu, frames_pres, (unsigned)ms, flip_fail);
                snprintf(l2, sizeof l2, "AUDIO GRAINS %u UNDER %u OVER %u PEAK %u  PAD %s",
                         aud.grains, aud.underruns, aud.overruns, aud.peak, input_seen ? "SEEN" : "NONE");
            }
            if (end_status == SNES_ST_OK)
                snprintf(l3, sizeof l3, "SESSION CLEAN - RETURNING TO %s (SETTLE COMMITS %u)", snes_lpl ? "LUAP0RT" : "PICKER", settle_commits);
            else
                snprintf(l3, sizeof l3, "SESSION ENDED WITH STATUS %d - RETURNING TO %s", end_status, snes_lpl ? "LUAP0RT" : "PICKER");
            draw_str(surface, 8, 160, l1, C_TEXT);
            draw_str(surface, 8, 172, l2, C_TEXT);
            draw_str(surface, 8, 184, l3, end_status == SNES_ST_OK ? C_OK : C_ERR);
        }
        draw_str(surface, 8, 200, "CROSS: CONTINUE", C_MUTED);
        printf("SNES: session %u end status %d frames %u presented %u ms %u\n",
               sessions_started, end_status, frames_emu, frames_pres, (unsigned)ms);
        /* Normal mode: a clean session returns straight to the picker; the
           summary is shown only for an abnormal session, or always in
           diagnostics mode. The log line above is printed either way. */
        if (diag_mode || end_status != SNES_ST_OK)
            (void)hold_screen(end_status == SNES_ST_OK ? SNES_SUMMARY_FRAMES : SNES_HOLD_MAX_FRAMES,
                              PAD_CROSS | PAD_CIRCLE);
    }

    /* ---- step 518: boundary -- rewind the consumer arena ---------------- */
    ext->step = STEP_BOUNDARY;
    if (!arena_rewind(mark)) {
        printf("SNES: ***** arena_rewind(%u) REFUSED *****\n", (unsigned)mark);
        return SNES_ARENA_REWIND_BAD;
    }
    mark_after = arena_mark();
    if (mark_after != mark) {
        printf("SNES: ***** arena watermark %u != %u after rewind *****\n",
               (unsigned)mark_after, (unsigned)mark);
        return SNES_ARENA_LEAK;
    }
    printf("SNES: boundary OK, arena back at %u\n", (unsigned)mark);
    return SNES_ST_OK;
}

/* ============================================================ native entry == */
/* The loader calls offset 0 of the JIT mapping and boot.inc takes &_start as the
 * image base, so _start MUST be the first byte of .text. linker.ld places
 * .text._start before every other text input section; this attribute puts
 * _start there, exactly as the frozen GBA consumer does. */
__attribute__((section(".text._start")))
void _start(u64 eboot_base, u64 dlsym_addr, struct ext_args *ext)
{
    void *G = (void *)(eboot_base + GADGET_OFFSET);
    void *D = (void *)dlsym_addr;
    unsigned i;
    int rc;
    s32 log_fd = -1;
    u8  log_sa[16];
    /* U1G-B: the 16 MiB consumer arena is munmap'd on the way out (report 28).
       Captured here at function scope so the shutdown path can reach both the
       arena base and the already-resolved munmap; the arena itself is owned and
       used only within the nested bring-up block below. */
    void *arena_base   = 0;
    void *arena_munmap = 0;
    /* SNES DIRECT: read the shell's launch block address FIRST -- dbg[] is reused for output below. Stack
       only: nothing of this image is writable before the relocations. */
    struct lpl_block *lpl_in = (struct lpl_block *)ext->dbg[0];

    /* ---- step 500: native entry -- stack and arguments only ------------- */
    ext->step = STEP_ENTRY;
    {
        void *early_sendto = SYM(G, D, LIBKERNEL_HANDLE, "sendto");
        s32   early_fd     = ext->log_fd;
        u8   *early_sa     = ext->log_addr;
        void *mmap   = SYM(G, D, LIBKERNEL_HANDLE, "mmap");
        void *munmap = SYM(G, D, LIBKERNEL_HANDLE, "munmap");
        arena_munmap = munmap;      /* U1G-B: reuse this resolution at shutdown */

        bmsg(G, early_sendto, early_fd, early_sa, "LUAport SNES: native entry, step", STEP_ENTRY);
        bmsg(G, early_sendto, early_fd, early_sa, "LUAport SNES: image base", (u64)&_start);

        if (!mmap) {
            bmsg(G, early_sendto, early_fd, early_sa, "LUAport SNES: no mmap, status", (u64)(s64)SNES_NO_MMAP);
            ext->status = SNES_NO_MMAP;
            return;
        }
        if (!boot_data_region(G, mmap, munmap, early_sendto, early_fd, early_sa)) {
            bmsg(G, early_sendto, early_fd, early_sa, "LUAport SNES: relocations failed, status", (u64)(s64)SNES_BOOT_FAILED);
            ext->status = SNES_BOOT_FAILED;
            return;
        }
        bmsg(G, early_sendto, early_fd, early_sa, "LUAport SNES: relocations OK, step", STEP_RUNTIME);

        /* SNES DIRECT: THE ONLY WAY IN. Without a well-formed SNES launch request this build starts
           nothing and shows nothing -- there is no picker to fall back to. No arena, video, pad or audio
           exists yet, so there is nothing to tear down; the shell reclaims the boot RW region. */
        if (!lpl_request_ok(lpl_in, LPL_SYS_SNES)) {
            bmsg(G, early_sendto, early_fd, early_sa, "LUAport SNES: NO VALID LAUNCH REQUEST -- nothing started, status",
                 (u64)(s64)LPL_ST_NO_REQUEST);
            ext->status = LPL_ST_NO_REQUEST;
            return;
        }
        snes_lpl = lpl_in;
        /* ZOOM1: the setting lives in the launch block's reserved0[1] (0x2C5): zeroed by the shell once per LUAp0rt
           session, written by nobody else -- remembered from game to game, the adopted picture at every session start */
        if (snes_lpl->reserved0[1] == 1u) { present_mode = SNES_PRESENT_WIDE; printf("SNES: ZOOM ON (remembered for this session)\n"); }
        snes_lpl->res_session = 0;
        snes_lpl->res_frames  = 0u;
        snes_lpl->res_flags   = 0u;
/* V1_C4 BEGIN (S4) */
#if SNES_V1C4_S4
        ((unsigned char *)snes_lpl)[S4_LPL_SAVE_ID] = 0u;   /* no save id until this session vouches for one */
#endif
/* V1_C4 END */
        /* SNES DIRECT: this consumer does not draw the frontend's launch tracer (G3b). End the record here,
           as the GBA consumer does at its first game frame, so the next Play starts it afresh. */
        if (snes_lpl->trc_magic == LPL_TRACER_MAGIC) {
            snes_lpl->trc_flags &= ~LPL_TRACER_F_ACTIVE;
            snes_lpl->trc_magic  = 0u;
        }
/* S1P1 SPLASH BEGIN */
#if SNES_DIRECT_SPLASH_HELD
        /* S1P1 change 3: the frontend says its launch splash (logo + loading bar) is the frame on screen. Keep it there:
           the video service must not blank it, and the legacy STARTING / READY screens are not drawn. */
        snes_splash_live = (snes_lpl->req_flags & LPL_RQ_SPLASH_HELD) ? 1u : 0u;
#endif
/* S1P1 SPLASH END */

        /* ---- step 501: runtime bring-up --------------------------------- */
        ext->step = STEP_RUNTIME;
        {
            void *gettod = SYM(G, D, LIBKERNEL_HANDLE, "gettimeofday");
            void *sendto = SYM(G, D, LIBKERNEL_HANDLE, "sendto");
            void *kopen  = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelOpen");
            void *kread  = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelRead");
            void *kwrite = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelWrite");
            void *kclose = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelClose");
            void *klseek = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelLseek");
            void *kmkdir = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelMkdir");
            void *arena;
            struct shim_ps5 ps5;

            log_fd = ext->log_fd;
            for (i = 0; i < 16u; i++) log_sa[i] = ext->log_addr[i];

            arena = (void *)NC(G, mmap, 0, SNES_ARENA_SIZE, 3, 0x1002, (u64)-1, 0);
            if ((s64)arena == -1) {
                bmsg(G, sendto, log_fd, log_sa, "LUAport SNES: 16 MiB arena refused, status", (u64)(s64)SNES_NO_ARENA);
                ext->status = SNES_NO_ARENA;
                return;
            }

            ps5.gadget = G;      ps5.open   = kopen;   ps5.read = kread;
            ps5.write  = kwrite; ps5.close  = kclose;  ps5.lseek = klseek;
            ps5.mkdir  = kmkdir; ps5.sendto = sendto;  ps5.gettimeofday = gettod;
            ps5.log_fd = log_fd; ps5.log_sa = log_sa;
            shim_init(&ps5, arena, SNES_ARENA_SIZE);
            arena_base = arena;     /* U1G-B: release this on the shutdown path */

            klog("LUAport SNES: runtime init OK -- LakeSnes consumer on the generic runtime\n");
            klog("=== LUAp0rt SNES -- second consumer bring-up\n");
            install_fault_trap(G, D, sendto, log_fd, log_sa);
        }
    }
    for (i = 0; i < ST_COUNT; i++) stage_set(i, SV_PENDING, "");
    stage_set(ST_RUNTIME, SV_PASS, "SHIM UP");
    stage_set(ST_ARENA, SV_PASS, "16 MIB MAPPED");

    /* ---- step 502: image measurement ------------------------------------ */
    ext->step = STEP_MEASURE;
    printf("SNES: text+rodata+rela ends at %u\n", (unsigned)(u64)__data_load);
    printf("SNES: data bytes %u\n", (unsigned)((u64)__data_end - (u64)__data_start));
    printf("SNES: bss bytes %u\n", (unsigned)((u64)__bss_end - (u64)__bss_start));
    printf("SNES: arena %u bytes\n", (unsigned)SNES_ARENA_SIZE);

    /* ---- step 503: symbol resolution ------------------------------------ */
    ext->step = STEP_SYMBOLS;
    if (snes_lpl) {                      /* SNES DIRECT: the frontend chose the game; no folder is read */
        printf("SNES: DIRECT LAUNCH from LUAp0rt -- no folder scan, no picker: %s\n", snes_lpl->path);
    } else if (!snes_store_init(&store, G, D)) {
        printf("SNES: getdents/open unresolved (%s)\n", store.getdents_name);
        stage_set(ST_SCAN, SV_FAIL, "NO GETDENTS");
    } else {
        printf("SNES: directory API resolved via %s\n", store.getdents_name);
    }

    /* ---- step 504: savedata layer (generic) ----------------------------- */
    ext->step = STEP_SAVEDATA;
    {
        void *kmkdir  = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelMkdir");
        void *loadmod = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelLoadStartModule");
        rc = plat_savedata_init(G, D, loadmod, eboot_base, (s32)ext->dbg[3], kmkdir);
        printf("SNES: plat_savedata_init() returned %d\n", rc);
        if (rc == PLAT_SD_OK && plat_savedata_is_ready()) {
            save_up = 1u;
            stage_set(ST_SAVE, SV_PASS, "READY");
        } else {
            snprintf(linebuf, sizeof linebuf, "INIT RC %d", rc);
            stage_set(ST_SAVE, SV_FAIL, linebuf);
        }
    }

    /* ---- step 505: ROM scan --------------------------------------------- */
    ext->step = STEP_SCAN;
    lib.count = 0;
    if (store.ready) {
        rc = snes_store_scan(&store, SNES_ROM_DIR, &lib, dirbuf, SNES_STORE_DIRBUF);
        printf("SNES: scan %s -> %d (%s), seen %u, rej ext %u dir %u hidden %u size %u long %u, calls %u\n",
               SNES_ROM_DIR, rc, snes_store_errname((s32)rc), lib.seen, lib.rej_ext, lib.rej_dir,
               lib.rej_hidden, lib.rej_size, lib.rej_toolong, lib.calls);
        for (i = 0; i < lib.count; i++)
            printf("SNES: ROM %u  %s  %u bytes\n", i, lib.e[i].path, lib.e[i].size);
        if (rc < 0) {
            snprintf(linebuf, sizeof linebuf, "%s", snes_store_errname((s32)rc));
            stage_set(ST_SCAN, SV_FAIL, linebuf);
        } else {
            snprintf(linebuf, sizeof linebuf, "%u ROMS OF %u", lib.count, lib.seen);
            stage_set(ST_SCAN, SV_PASS, linebuf);
        }
        ext->dbg[0] = lib.count; ext->dbg[1] = lib.seen; ext->dbg[2] = lib.rej_ext;
    }

    /* ---- step 506: video, pad, audio (once per payload) ----------------- */
    ext->step = STEP_HOST;
/* S1P1 SPLASH BEGIN */
#if SNES_DIRECT_SPLASH_HELD
    ext->_pad = snes_splash_live;           /* G3a (P1): non-zero asks ../gba_direct/platform.c to skip its two reuse fills */
#endif
/* S1P1 SPLASH END */
    rc = plat_video_init(G, D, eboot_base, ext);
    printf("SNES: plat_video_init() returned %d\n", rc);
    if (rc != PLAT_VID_OK) {
        stage_set(ST_VIDEO, SV_FAIL, "PORT");
        ext->dbg[4] = (u64)(s64)rc;
        ext->status = SNES_NO_VIDEO;
        return;
    }
    video_up = 1u;
    fb0 = plat_video_get_framebuffer(0);
    fb1 = plat_video_get_framebuffer(1);
    stage_set(ST_VIDEO, SV_PASS, plat_video_is_vsync_paced() ? "PORT VSYNC" : "PORT SLEEP");

    /* first visible frame as early as possible: the clean splash */
/* S1P1 SPLASH BEGIN */
#if SNES_DIRECT_SPLASH_HELD
    if (snes_splash_live) printf("SNES: launch splash held -- the legacy STARTING / READY screens are skipped\n");
    if (!snes_splash_live) {
#endif
/* S1P1 SPLASH END */
    splash_screen("STARTING");
    ui_present();
/* S1P1 SPLASH BEGIN */
#if SNES_DIRECT_SPLASH_HELD
    }
#endif
/* S1P1 SPLASH END */

    rc = plat_pad_init(G, D, (s32)ext->dbg[3]);
    printf("SNES: plat_pad_init(user 0x%08X) returned %d\n", (unsigned)ext->dbg[3], rc);
    if (rc == PLAT_PAD_OK) { pad_up = 1u; stage_set(ST_INPUT, SV_PASS, "PAD OPEN"); }
    else { snprintf(linebuf, sizeof linebuf, "PAD RC %d", rc); stage_set(ST_INPUT, SV_FAIL, linebuf); }

    /* SNES DIRECT (G4): ONE audio port per process. Adopt the session port the frontend left open in the
       launch block; open one only when there is no valid record (then record it for the frontend). */
    rc = PLAT_AUD_ENOTOPEN;
    snes_audio_shared = 0u;
    if (lpl_aud_valid(snes_lpl)) {
        rc = plat_audio_adopt(G, D, snes_lpl->aud_handle);
        if (rc == PLAT_AUD_OK) { snes_audio_shared = 1u; snes_lpl->aud_adopts++; }
        else { printf("SNES: session audio record (handle %d) not adoptable (rc %d) -- record dropped, opening\n", snes_lpl->aud_handle, rc); snes_lpl->aud_magic = 0u; }
    }
    if (rc != PLAT_AUD_OK) {
        rc = plat_audio_init(G, D);
        if (snes_lpl) {
            snes_lpl->aud_opens++;
            if (rc == PLAT_AUD_OK) { snes_lpl->aud_magic = LPL_AUD_MAGIC; snes_lpl->aud_handle = plat_audio_handle(); snes_lpl->aud_owner = LPL_AUD_OWNER_CONS; snes_audio_shared = 1u; }
            else snes_lpl->aud_open_fail++;
        }
    }
    printf("SNES: audio %s returned %d, handle %d%s\n", plat_audio_is_adopted() ? "ADOPT (session port)" : "plat_audio_init()", rc,
           (int)plat_audio_handle(), snes_audio_shared ? " -- session-owned, will be handed back open" : "");
    if (snes_lpl) printf("AUDIO LEDGER: session opens %u, open failures %u, adoptions %u, closes %u\n",
                         (unsigned)snes_lpl->aud_opens, (unsigned)snes_lpl->aud_open_fail, (unsigned)snes_lpl->aud_adopts, (unsigned)snes_lpl->aud_closes);
    if (rc != PLAT_AUD_OK && snes_lpl) snes_lpl->res_flags |= LPL_RF_SILENT;   /* G4: reported, not fatal: the game runs silent */
    if (rc == PLAT_AUD_OK) { audio_up = 1u; stage_set(ST_AUDIO, SV_PASS, "PORT OPEN"); }
    else { snprintf(linebuf, sizeof linebuf, "%s", plat_audio_err_name((s32)rc)); stage_set(ST_AUDIO, SV_FAIL, linebuf); }

    /* ---- step 507: clock (non-fatal) ------------------------------------ */
    ext->step = STEP_CLOCK;
    rc = plat_time_init(G, D);
    clock_up = (rc == PLAT_TIME_OK && plat_time_us() != 0u) ? 1u : 0u;
    printf("SNES: plat_time_init() returned %d, clock %s\n", rc, clock_up ? "live" : "DEAD");

    /* ---- step 508: core init (once per payload) ------------------------- */
    ext->step = STEP_COREINIT;
    {
        u64 before = arena_used();
        core = snes_core_init();
        if (!core) {
            stage_set(ST_CORE, SV_FAIL, "ALLOC");
            printf("SNES: snes_core_init() returned NULL\n");
        } else {
            snprintf(linebuf, sizeof linebuf, "%uK ARENA", (unsigned)((arena_used() - before) / 1024u));
            stage_set(ST_CORE, SV_PASS, linebuf);
            printf("SNES: core up, %u bytes of arena, frames %u\n",
                   (unsigned)(arena_used() - before), snes_core_frames(core));
        }
        fbcopy = (unsigned char *)malloc(SNES_FB_BYTES);
        batt_scratch = (unsigned char *)malloc(SNES_BATTERY_MAX);
        printf("SNES: payload buffers fb %s battery %s, arena used %u\n",
               fbcopy ? "ok" : "NULL", batt_scratch ? "ok" : "NULL", (unsigned)arena_used());
    }
    ext->dbg[5] = arena_used();

    /* ---- boot status screen: only when a stage failed; else the splash ---- */
    {
        unsigned any_fail = 0u;
        for (i = 0; i < ST_COUNT; i++) if (stage_val[i] == SV_FAIL) any_fail = 1u;
        if (any_fail) {
            status_screen("BOOT STATUS", "A BRING-UP STAGE FAILED -- STAGES ABOVE ARE LIVE HARDWARE EVIDENCE", 0, 0);
            (void)hold_screen(SNES_BOOT_HOLD_FRAMES * 2u, 0u);
        } else {
/* S1P1 SPLASH BEGIN */
#if SNES_DIRECT_SPLASH_HELD
            if (!snes_splash_live) {        /* the 0.75 s READY screen is purely cosmetic: skipped while the splash is held */
#endif
/* S1P1 SPLASH END */
            splash_screen("READY");
            (void)hold_screen(SNES_SPLASH_FRAMES, 0u);
/* S1P1 SPLASH BEGIN */
#if SNES_DIRECT_SPLASH_HELD
            }
#endif
/* S1P1 SPLASH END */
        }
    }

    if (!core || !fbcopy || !batt_scratch) {
        status_screen("SNES CORE INIT FAILED", "THE CORE OR ITS BUFFERS COULD NOT BE ALLOCATED",
                      "FROM THE 16 MIB CONSUMER ARENA.", "CIRCLE: EXIT");
        (void)hold_screen(SNES_HOLD_MAX_FRAMES, PAD_CIRCLE | PAD_CROSS);
        ext->status = core ? SNES_NO_BUFFERS : SNES_CORE_INIT_FAILED;
        goto shutdown;
    }
    if (!pad_up) {
        status_screen("CONTROLLER NOT AVAILABLE", "SCEPADGETHANDLE NEEDS A SIGNED-IN USER.",
                      "SIGN A USER IN ON THE CONSOLE AND RE-RUN.", 0);
        (void)hold_screen(SNES_HOLD_MAX_FRAMES, 0u);
        ext->status = SNES_NO_PAD;
        goto shutdown;
    }
    if (!snes_lpl && (!store.ready || stage_val[ST_SCAN] == SV_FAIL)) {   /* SNES DIRECT: no folder was read */
        status_screen("ROM LIBRARY UNREADABLE", "THE ROM DIRECTORY COULD NOT BE ENUMERATED.", SNES_ROM_LABEL, "CIRCLE: EXIT");
        (void)hold_screen(SNES_HOLD_MAX_FRAMES, PAD_CIRCLE | PAD_CROSS);
        ext->status = store.ready ? SNES_SCAN_FAILED : SNES_NO_SYMS;
        goto shutdown;
    }
    if (!snes_lpl && lib.count == 0u) {    /* SNES DIRECT: the frontend named the game */
        snprintf(linebuf, sizeof linebuf, "%u ENTRIES LISTED IN %s, NONE IS A .SFC OR .SMC FILE",
                 lib.seen, SNES_ROM_LABEL);
        status_screen("NO SNES ROM FOUND", linebuf,
                      "UPLOAD A ROM TO /TEMP0 AND RE-RUN. THIS IS NOT A CORE FAILURE.",
                      "CIRCLE: EXIT");
        (void)hold_screen(SNES_HOLD_MAX_FRAMES, PAD_CIRCLE | PAD_CROSS);
        ext->status = SNES_NO_ROMS;
        goto shutdown;
    }

    /* SNES DIRECT: ONE session on the requested game, then back to LUAp0rt. A session that ends badly
       (ROM unreadable, chip refused, watchdog) is still a CLEAN return: its reason travels in
       res_session and the frontend shows it. Only a session that cannot be released (arena) is not. */
    if (snes_lpl) {
        ext->step = STEP_LATCHED;
        printf("SNES: direct launch  %s\n", snes_lpl->path);
        rc = session_run(ext, 0u);
        if (rc != SNES_ST_OK) {
            status_screen("SESSION DID NOT RELEASE", "THE ARENA WATERMARK DID NOT RETURN.",
                          "LUAP0RT STOPPED RATHER THAN START ANOTHER GAME.", "CIRCLE: EXIT");
            (void)hold_screen(SNES_HOLD_MAX_FRAMES, PAD_CIRCLE | PAD_CROSS);
            ext->status = rc;
        } else {
            ext->status = SNES_EXIT;
        }
        goto shutdown;
    }

    /* ==================================================================== */
    /* THE PICKER LOOP -- one payload, one process, one arena, N sessions.   */
    /* ==================================================================== */
    for (;;) {
        int sel;
        ext->step = STEP_PICKER;
        sel = picker(ext);
        if (sel == -1) { ext->status = SNES_EXIT; break; }
        if (sel == -2) { ext->status = SNES_PICKER_TIMEOUT; break; }
        ext->step = STEP_LATCHED;
        printf("SNES: picker chose %d  %s\n", sel, lib.e[sel].path);

        rc = session_run(ext, (unsigned)sel);
        if (rc != SNES_ST_OK) {
            /* Only the boundary failures reach here: the session cannot be
               released, so LUAp0rt stops rather than stack another on top. */
            status_screen("SESSION DID NOT RELEASE", "THE ARENA WATERMARK DID NOT RETURN.",
                          "LUAP0RT STOPPED RATHER THAN START ANOTHER GAME.", "CIRCLE: EXIT");
            (void)hold_screen(SNES_HOLD_MAX_FRAMES, PAD_CIRCLE | PAD_CROSS);
            ext->status = rc;
            break;
        }
    }

shutdown:
    /* ---- step 519: payload exit ----------------------------------------- */
    ext->step = STEP_EXIT;
    ext->dbg[5] = sessions_started;
    ext->dbg[6] = sessions_clean;
    ext->dbg[7] = total_presented;
    ext->frame_count = total_presented;
    printf("SNES: exit status %d, sessions %u clean %u, frames presented %u\n",
           (int)ext->status, sessions_started, sessions_clean, total_presented);
    if (snes_lpl && !(snes_lpl->res_flags & LPL_RF_WROTE)) {   /* SNES DIRECT: no session ran -- say why */
        snes_lpl->res_session = (int)ext->status;
        snes_lpl->res_frames  = 0u;
        snes_lpl->res_flags  |= LPL_RF_WROTE;
    }
    if (audio_up) {
        if (snes_lpl && snes_audio_shared) {   /* SNES DIRECT (G4): the session owns the port; hand it back OPEN */
            s32 h = plat_audio_detach();
            snes_lpl->aud_magic = LPL_AUD_MAGIC; snes_lpl->aud_handle = h;
            printf("SNES: audio port %d handed back to the frontend OPEN (flush rc 0x%08x) -- no close by this image\n",
                   (int)h, (unsigned)plat_audio_last_flush_rc());
        } else {
            plat_audio_shutdown();
        }
    }
    if (pad_up)   plat_pad_shutdown();
    /* Report 46: a consumer return always KEEPS the session video service. */
    if (video_up) plat_video_shutdown(ext, 1);
    /* U1G-B: release the 16 MiB consumer arena LAST -- after every arena user
       and after audio/pad/video teardown, none of which reads the arena once
       closed. Guarded and one-shot; no arena-resident pointer is touched past
       this point. Mirrors the m0diag munmap and the platform.c framebuffer
       release (report 28). */
    if (arena_base && arena_munmap) {
        s64 mrc = (s64)NC(G, arena_munmap, (u64)arena_base, SNES_ARENA_SIZE, 0, 0, 0, 0);
        printf("SNES: consumer arena released (%u bytes) -> %d\n",
               (unsigned)SNES_ARENA_SIZE, (int)mrc);
        arena_base = 0;
    }
}
