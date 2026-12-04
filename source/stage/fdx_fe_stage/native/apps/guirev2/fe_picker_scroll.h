/* LUAp0rt frontend -- horizontal scrolling for the consumer (system) picker (Fable, 2026-11-28).
 *
 * The picker row grew past the screen (8 tiles = 2,112 px of 1,920). This is the Favorites row's idea -- a window of
 * tiles that follows the focus, with a "more this way" cue at each end -- with the dashboard's eased motion:
 *   - the window follows the focus with the frontend's own bounded-list rule (ui_scroll_first: the focus keeps one
 *     neighbour visible, so the next tile is always seen before it is reached);
 *   - the pixel offset eases toward the window with the frontend's own step (ui_scroll_ease: never overshoots,
 *     settles exactly), so tiles glide instead of jumping a slot;
 *   - a row that fits is centred exactly as before and never moves: with 7 tiles this module changes nothing.
 * Pure: no drawing, no globals, no syscalls, any number of tiles. Hosted tests: ui/tools/fe_ui_test.c.
 * SPDX: original work. */
#ifndef FE_PICKER_SCROLL_H
#define FE_PICKER_SCROLL_H

#define FE_PICK_MIN_MARGIN 24      /* a scrolling row keeps at least this much screen each side of its window */

typedef struct {
    int n;          /* tiles in the row */
    int vis;        /* tiles that fit side by side (== n when the row fits) */
    int x0;         /* screen x of the window's first slot */
    int pitch;      /* tile width + gap */
    int tw, scr_w;
    int first;      /* first tile of the window (where the row is heading) */
    int px;         /* current scroll offset in px (settles at first * pitch) */
} fe_pick_t;

void fe_pick_init(fe_pick_t *p, int n, int scr_w, int tw, int gap);
/* move the window so tile `sel` is inside it (call when the focus is on the row, any frame) */
void fe_pick_follow(fe_pick_t *p, int sel);
/* one frame of eased motion toward the window */
void fe_pick_tick(fe_pick_t *p);
/* follow + arrive at once: for focus jumps nobody watches (return from a game, a card opening its system) */
void fe_pick_snap(fe_pick_t *p, int sel);
/* screen x of tile i's left edge, this frame */
int  fe_pick_x(const fe_pick_t *p, int i);
/* 1 when any part of tile i, grown by `grow` px each side (halo, focus scale), is on screen */
int  fe_pick_shown(const fe_pick_t *p, int i, int grow);
/* tiles hidden beyond the window's left (dir < 0) or right (dir > 0) end: 0 = none (no cue) */
int  fe_pick_more(const fe_pick_t *p, int dir);

#endif
