/* LUAp0rt frontend -- the per-game graphics controls: model. See fe_gfx_ui.h. SPDX: original work. */
#include "fe_gfx_ui.h"
#include "fe_gfx_settings.h"
#include "ui_logic.h"            /* UI_K_* */

int fe_gfxui_count(unsigned sys)
{
    unsigned c = fe_gfx_caps(sys);
    return ((c & FE_GFX_CAP_RES_2X) != 0) + ((c & FE_GFX_CAP_INTSCALE) != 0);
}

int fe_gfxui_kind(unsigned sys, int slot)
{
    return (slot == 0 && (fe_gfx_caps(sys) & FE_GFX_CAP_RES_2X)) ? FE_GFXUI_RES : FE_GFXUI_INT;
}

const char *fe_gfxui_value(unsigned sys, uint64_t key, int slot)
{
    struct fe_gfx g = fe_gfx_get(sys, key);
    if (fe_gfxui_kind(sys, slot) == FE_GFXUI_RES) return fe_gfx_res_name(g.res);
    return g.intscale ? "Integer On" : "Integer Off";
}

int fe_gfxui_experimental(unsigned sys, uint64_t key, int slot)
{
    unsigned c = fe_gfx_caps(sys); struct fe_gfx g = fe_gfx_get(sys, key);
    if (fe_gfxui_kind(sys, slot) == FE_GFXUI_RES) return g.res != FE_GFX_RES_NATIVE && !(c & FE_GFX_CAP_RES_2X_HW);
    return !g.intscale && !(c & FE_GFX_CAP_INTSCALE_HW);
}

const char *fe_gfxui_help(unsigned sys, uint64_t key, int slot)
{
    struct fe_gfx g = fe_gfx_get(sys, key); int ex = fe_gfxui_experimental(sys, key, slot);
    if (fe_gfxui_kind(sys, slot) == FE_GFXUI_RES) {
        if (g.res == FE_GFX_RES_NATIVE) return "The console's own resolution";
        return ex ? "Experimental: finer detail, may run slower" : "Twice the detail in every direction";
    }
    if (g.intscale) return "Sharp, whole-pixel picture";
    return ex ? "Experimental: larger, full-height picture" : "Larger picture, fills the screen height";
}

const char *fe_gfxui_play_note(unsigned sys, uint64_t key)
{
    int n = fe_gfxui_count(sys);
    for (int s = 0; s < n; s++)
        if (fe_gfxui_experimental(sys, key, s))
            return fe_gfxui_kind(sys, s) == FE_GFXUI_RES ? "Enhanced 2x is experimental" : "Integer Off is experimental";
    return 0;
}

int fe_gfxui_toggle(unsigned sys, uint64_t key, int slot)
{
    struct fe_gfx g = fe_gfx_get(sys, key);
    if (fe_gfxui_kind(sys, slot) == FE_GFXUI_RES) g.res = g.res == FE_GFX_RES_NATIVE ? FE_GFX_RES_2X : FE_GFX_RES_NATIVE;
    else g.intscale = !g.intscale;
    return fe_gfx_set(sys, key, g);
}

int fe_gfxui_enter(fe_gfxui_t *u, unsigned sys)
{
    if (!fe_gfxui_count(sys)) { u->focus = -1; return 0; }
    u->focus = 0; return 1;
}

int fe_gfxui_input(fe_gfxui_t *u, unsigned sys, uint64_t key, unsigned keys, int at_play)
{
    int n = fe_gfxui_count(sys);
    if (n == 0) { u->focus = -1; return FE_GFXUI_PASS; }
    if (u->focus < 0) {                                   /* not on the row: Up on Play steps onto it */
        if (at_play && (keys & UI_K_UP)) { u->focus = 0; return FE_GFXUI_MOVED; }
        return FE_GFXUI_PASS;
    }
    if (u->focus >= n) u->focus = n - 1;
    if (keys & UI_K_LEFT)  { if (u->focus > 0)     { u->focus--; return FE_GFXUI_MOVED; } return FE_GFXUI_EATEN; }
    if (keys & UI_K_RIGHT) { if (u->focus + 1 < n) { u->focus++; return FE_GFXUI_MOVED; } return FE_GFXUI_EATEN; }
    if (keys & UI_K_CROSS) return fe_gfxui_toggle(sys, key, u->focus) == 0 ? FE_GFXUI_CHANGED : FE_GFXUI_REFUSED;
    if (keys & UI_K_DOWN)  { u->focus = -1; return FE_GFXUI_MOVED; }          /* back onto Play */
    if (keys & UI_K_UP)    return FE_GFXUI_EATEN;                              /* the row is the top of the column */
    if (keys) u->focus = -1;                                                   /* Circle, R1 ...: the page's own key */
    return FE_GFXUI_PASS;
}
