/* LUAp0rt frontend -- N64 frontend UI: drawing and input glue (Fable, 2026-11-28).
 *
 * Included ONCE by main.c, at file scope, inside the "N64FE UI BEGIN ui glue" block (after al() / ease_out_q8). It is
 * main.c text: it uses the frontend's own primitives and state by name (draw_consumer_tile, blit_tile_plate,
 * draw_reflection, draw_row_chevron, draw_ring_panel, ui_text, al, nav_pressed, edge_pressed, amix_play ...), so the
 * new elements are drawn with the same code as everything around them. Nothing here allocates memory or calls the
 * system. The decisions live in fe_picker_scroll.c and fe_gfx_ui.c (pure, host-tested); this file only draws them.
 * SPDX: original work. */
#include "fe_picker_scroll.h"
#include "fe_gfx_ui.h"
#include "fe_gfx_settings.h"

/* the tile arrays (g_tile_plate, g_tile_face, g_tile_dom, lib_fc_by) hold 8 entries: enough for the 8 tiles of this
   build. A 9th consumer must raise them first (each tile costs 3 x 322 KB of direct memory) -- fail the build, not
   the picture. The scrolling itself has no limit. */
#define FE_TILE_CAP 8
_Static_assert(sizeof(g_consumers) / sizeof(g_consumers[0]) <= FE_TILE_CAP, "a 9th consumer needs larger tile arrays (see the Fable handoff)");

static fe_pick_t  g_pick;                    /* the consumer picker's window and scroll offset */
static fe_gfxui_t g_gfxui = { -1 };          /* focus on the game page's GRAPHICS row (-1: not there) */

/* once per frame, after input: the picker follows the focus -- eased for a step along the row; at once while the
   dashboard is not showing or when the focus jumps (return from a game, a card opening its system), so the row is
   never seen sliding to catch up. The GRAPHICS row loses the focus whenever the action column does. */
static void fe_ui_frame(int dash, int consumer_idx, int on_actions)
{
    static int prev;
    int d = consumer_idx - prev; prev = consumer_idx;
    if (!dash || d > 1 || d < -1) fe_pick_snap(&g_pick, consumer_idx);
    else { fe_pick_follow(&g_pick, consumer_idx); fe_pick_tick(&g_pick); }
    if (!on_actions) fe_gfxui_reset(&g_gfxui);
}

/* the picker row: baked plates for the unfocused tiles, the live focused tile, the floor reflections, and a chevron
   at each end that has more tiles (the Favorites row's cue). Tiles wholly off screen are skipped. */
static void fe_draw_picker(fb_t *fb, const focus_state_t *fs, const asset_img_t *const *art, int tw, int th, int row_y, int dy, int32_t focus_scale)
{
    int foc = fs->region == REG_PICKER ? fs->consumer_idx : -1;
    for (int i = 0; i < N_CONSUMERS; i++) {
        if (i == foc || !fe_pick_shown(&g_pick, i, 0)) continue;
        int x = fe_pick_x(&g_pick, i);
        if (g_tile_plate_ok && i < FE_TILE_CAP) blit_tile_plate(fb, x, row_y + dy, i);
        else draw_consumer_tile(fb, x, row_y + dy, tw, th, i, &g_consumers[i], art[i], 0, 0);
    }
    if (foc >= 0) draw_consumer_tile(fb, fe_pick_x(&g_pick, foc), row_y + dy, tw, th, foc, &g_consumers[foc], art[foc], 1, focus_scale);
    for (int i = 0; i < N_CONSUMERS; i++) {                                    /* glossy floor: mirrored card bases */
        if (!fe_pick_shown(&g_pick, i, tw / 8)) continue;
        int rx = fe_pick_x(&g_pick, i), rw = tw, rb = row_y + th + dy, ra = 0x5C;
        if (i == foc) {
            int dw = (tw * (focus_scale - 256)) >> 8, dh = (th * (focus_scale - 256)) >> 8;
            rx -= dw / 2; rw += dw; rb = row_y - dh / 2 - 10 + th + dh + dy; ra = 0x84;
        }
/* FABLE FE4 BEGIN F-5 tile reflection follows the tile */
#if !GUIREV2_FE4
/* FABLE FE4 END */
        draw_reflection(fb, rx, rw, rb, 40, ra);
/* FABLE FE4 BEGIN F-5 tile reflection follows the tile (end) */
#else
        fe4_reflection(fb, rx, rw, rb, 40, ra, 24);
#endif
/* FABLE FE4 END */
    }
    if (fe_pick_more(&g_pick, -1)) draw_row_chevron(fb, 4, row_y + dy + th / 2, "<");
    if (fe_pick_more(&g_pick, +1)) draw_row_chevron(fb, fb->w - 44, row_y + dy + th / 2, ">");
}

/* the GRAPHICS row of the details grid: one chip per control, in the pills' shape. The focused chip takes the
   action rows' focus look (accent fill, white ring); a value that is not hardware-validated is amber (ring and ink,
   or the whole chip when focused). Returns the next row's y. */
static int fe_draw_gfx_row(fb_t *fb, int x, int vx, int yy, const consumer_row *cr, unsigned sys, uint64_t key, int focus, int pa)
{
    int n = fe_gfxui_count(sys);
    ui_text(fb, TK_SMALL, x + 32, yy + 2, FE_GFXUI_ROW_LABEL, al(C_TEXT_DIM, pa));
    for (int s = 0, cx = vx; s < n; s++) {
        const char *t = fe_gfxui_value(sys, key, s);
        int w = ui_text_w(TK_SMALL, t) + 22, sel = focus == s;
        int ex = fe_gfxui_experimental(sys, key, s);
        uint32_t c = ex ? C_AMBER : cr->accent;
        draw_ring_panel(fb, cx, yy, w, 28, 14, al(argb_with_alpha(c, sel ? 0xC8 : 0x30), pa), al(sel ? argb_with_alpha(C_WHITE, 0x90) : argb_with_alpha(c, 0xA0), pa), sel ? 2 : 1);
        ui_text(fb, TK_SMALL, cx + 11, yy + 3, t, al(sel ? C_WHITE : ex ? C_AMBER : C_TEXT, pa));   /* amber ink: the mark survives the blue panel when the chip is not focused */
        cx += w + 8;
    }
    return yy + 36;
}

/* the action column's input while the game has a GRAPHICS row. 1 = this frame's input was taken (the page's own
   action handling is skipped); 0 = handle the frame as before. Up is read as an edge only while the focus is on
   Play, so the action rows' own hold-repeat is never consumed here. */
static int fe_gfx_page_input(edge_t *b, u64 now_us, unsigned sys, uint64_t key, int at_play)
{
    unsigned k = 0;
    if (g_gfxui.focus < 0) {
        if (!at_play || !edge_pressed(b, PAD_UP)) return 0;
        k = UI_K_UP;
    } else {
        if (nav_pressed(b, PAD_LEFT, now_us)) k |= UI_K_LEFT;
        else if (nav_pressed(b, PAD_RIGHT, now_us)) k |= UI_K_RIGHT;
        if (edge_pressed(b, PAD_UP))     k |= UI_K_UP;
        if (edge_pressed(b, PAD_DOWN))   k |= UI_K_DOWN;
        if (edge_pressed(b, PAD_CROSS))  k |= UI_K_CROSS;
        if (edge_pressed(b, PAD_CIRCLE)) k |= UI_K_CIRCLE;
        if (edge_pressed(b, PAD_R1))     k |= UI_K_R1;
    }
    int r = fe_gfxui_input(&g_gfxui, sys, key, k, at_play);
    if (r == FE_GFXUI_MOVED || r == FE_GFXUI_REFUSED) amix_play(AMIX_SFX_TICK);
    else if (r == FE_GFXUI_CHANGED) {
        struct fe_gfx g = fe_gfx_get(sys, key);
/* FABLE V1 BEGIN F2 sounds: a graphics chip changed */
#if GUIREV2_FABLE_V1
        amix_play(AMIX_SFX_TOGGLE);
#else
/* FABLE V1 END */
        amix_play(AMIX_SFX_CONFIRM);
/* FABLE V1 BEGIN F2 sounds: a graphics chip changed (end) */
#endif
/* FABLE V1 END */
        printf("UI: graphics for this game -> internal resolution %s, integer scaling %s\n", fe_gfx_res_name(g.res), fe_gfx_intscale_name(g.intscale));
    }
    return r != FE_GFXUI_PASS;
}
