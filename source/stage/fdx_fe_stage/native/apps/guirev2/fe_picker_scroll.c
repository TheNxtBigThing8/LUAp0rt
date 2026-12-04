/* LUAp0rt frontend -- horizontal scrolling for the consumer picker. See fe_picker_scroll.h. SPDX: original work. */
#include "fe_picker_scroll.h"
#include "ui_logic.h"            /* ui_scroll_first, ui_scroll_ease: the frontend's own list rule and easing step */

void fe_pick_init(fe_pick_t *p, int n, int scr_w, int tw, int gap)
{
    p->n = n < 0 ? 0 : n; p->scr_w = scr_w; p->tw = tw; p->pitch = tw + gap; p->first = 0; p->px = 0;
    int vis = p->n, row_w = vis * tw + (vis - 1) * gap;
    if (row_w > scr_w) {                                   /* does not fit: the widest window that leaves the margins */
        vis = (scr_w - 2 * FE_PICK_MIN_MARGIN + gap) / p->pitch;
        if (vis < 1) vis = 1;
        row_w = vis * tw + (vis - 1) * gap;
    }
    p->vis = vis;
    p->x0 = (scr_w - row_w) / 2;                           /* a row that fits: the dashboard's own centring, unchanged */
}

void fe_pick_follow(fe_pick_t *p, int sel) { p->first = ui_scroll_first(sel, p->n, p->vis, p->first); }
void fe_pick_tick(fe_pick_t *p)            { p->px = ui_scroll_ease(p->px, p->first * p->pitch); }
void fe_pick_snap(fe_pick_t *p, int sel)   { fe_pick_follow(p, sel); p->px = p->first * p->pitch; }

int fe_pick_x(const fe_pick_t *p, int i)   { return p->x0 + i * p->pitch - p->px; }

int fe_pick_shown(const fe_pick_t *p, int i, int grow)
{
    int x = fe_pick_x(p, i) - grow;
    return x < p->scr_w && x + p->tw + 2 * grow > 0;
}

int fe_pick_more(const fe_pick_t *p, int dir)
{
    if (dir < 0) return p->first;
    int r = p->n - p->first - p->vis;
    return r > 0 ? r : 0;
}
