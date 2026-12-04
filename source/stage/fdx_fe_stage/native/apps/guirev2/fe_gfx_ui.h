/* LUAp0rt frontend -- the per-game graphics controls on the game page (Fable, 2026-11-28).
 *
 * Two independent controls, shown as chips on one GRAPHICS row of the details grid (under SOURCE, above Play):
 *     Internal Resolution   Native | Enhanced 2x      what the emulator renders
 *     Integer Scaling       On | Off                  how the picture is placed on the screen
 * Everything is driven by the backend's capability bits (fe_gfx_settings.h): a system that offers nothing shows no
 * row and behaves exactly as before; a system that offers one control shows one chip. Nothing here names a system, so
 * PlayStation gets the same row the moment the backend reports capabilities for it.
 *
 * Honest status: a value whose hardware-validation bit is not set is "experimental" -- the chip turns amber, the
 * focused chip's help line says so, and the Play row carries a note while that value is selected.
 *
 * Navigation (the page's action column): Up on Play moves onto the row; Left / Right move between the chips; X changes
 * the focused chip; Down returns to Play. Anything else (Circle, R1 ...) leaves the row and is handled by the page.
 * Neither control is "zoom": the in-game zoom chord (L3 + R3 + OPTIONS) and the exit chord (L1 + R1 + L2 + R2) are
 * not touched or named here.
 *
 * This module is the model only: pure C, no drawing, no globals. It calls fe_gfx_caps / fe_gfx_get / fe_gfx_set and
 * nothing else of the backend. The drawing is ui/fe_ui_draw.inc. Hosted tests: ui/tools/fe_ui_test.c.
 * SPDX: original work. */
#ifndef FE_GFX_UI_H
#define FE_GFX_UI_H
#include <stdint.h>

enum { FE_GFXUI_RES = 0, FE_GFXUI_INT = 1 };            /* control kinds */
#define FE_GFXUI_ROW_LABEL "GRAPHICS"

typedef struct { int focus; } fe_gfxui_t;               /* -1: the focus is not on the row; else the chip's slot */

/* controls this system shows (0, 1 or 2), and the kind in each slot (left to right) */
int         fe_gfxui_count(unsigned sys);
int         fe_gfxui_kind(unsigned sys, int slot);
/* the chip's text for this game: "Native" / "Enhanced 2x", "Integer On" / "Integer Off" */
const char *fe_gfxui_value(unsigned sys, uint64_t key, int slot);
/* 1: the value now selected in this slot has not been validated on hardware */
int         fe_gfxui_experimental(unsigned sys, uint64_t key, int slot);
/* one line for the focused chip: what the selected value does (and its status when experimental) */
const char *fe_gfxui_help(unsigned sys, uint64_t key, int slot);
/* a note for the Play row while an experimental value is selected for this game, else 0 */
const char *fe_gfxui_play_note(unsigned sys, uint64_t key);
/* change the slot's value to its other choice. Returns fe_gfx_set's result (0 = stored; < 0 = kept as it was) */
int         fe_gfxui_toggle(unsigned sys, uint64_t key, int slot);

/* input. keys: UI_K_* bits that fired this frame (ui_logic.h); at_play: the action focus is on Play.
 * PASS = not ours (the page handles the frame as before); every other result means the frame's input was taken. */
enum { FE_GFXUI_PASS = 0, FE_GFXUI_EATEN, FE_GFXUI_MOVED, FE_GFXUI_CHANGED, FE_GFXUI_REFUSED };
int         fe_gfxui_input(fe_gfxui_t *u, unsigned sys, uint64_t key, unsigned keys, int at_play);
/* the page menu's "Display / Graphics" row: put the focus on the first chip. 1 = done, 0 = this system has no row */
int         fe_gfxui_enter(fe_gfxui_t *u, unsigned sys);
static inline void fe_gfxui_reset(fe_gfxui_t *u) { u->focus = -1; }

#endif
