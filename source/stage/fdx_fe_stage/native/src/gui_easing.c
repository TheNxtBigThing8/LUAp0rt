/* Q8.8 fixed-point easing curves for GUI focus animations.
 *
 * Freestanding-safe: no libc, no float, no FP registers (per LUAp0rt
 * consumer convention). Inputs clamp to [0..256] which represents
 * animation progress in Q8.8; outputs are scale/translate coefficients
 * suitable for the tile and cover focus transitions.
 *
 * This file is standalone and compiles under gcc -ffreestanding
 * -nostdlib -fno-pic -mcmodel=small -mno-red-zone against the LUAp0rt
 * consumer flat-binary ABI. It links into the frontend .text at a
 * placement determined by the picker's existing H/placement invariants
 * (see u1f_shell.lua.in lines 136-157); the frontend linker script is
 * expected to assign it per existing conventions.
 */

#include "../include/luap0rt_gui.h"

/* cubic-bezier(.2, .9, .25, 1.2) overshoots slightly, giving the
 * perceived "pop" when a tile enlarges. We approximate it as a shifted
 * back-ease: f(t) = 1 - (1-t) * (1-t) * (1 - c*(1-t))  with c = 1.70158.
 *
 * In Q8.8: let u = 256 - t, then f*256 = 256 - (u*u/256) * (256 - c*u/256).
 * c * 256 ≈ 436  (1.70158 * 256).
 */
int32_t gui_ease_out_back(int32_t t_q8)
{
    if (t_q8 <= 0) return 0;
    if (t_q8 >= 256) return 256;

    int32_t u = 256 - t_q8;               /* Q8.8 */
    int32_t uu = (u * u) >> 8;            /* Q8.8 */
    int32_t cu = (436 * u) >> 8;          /* Q8.8, overshoot coefficient term */
    int32_t tail = 256 - cu;              /* (1 - c*(1-t)) in Q8.8 */
    if (tail < -512) tail = -512;         /* clamp to avoid runaway on edge */
    int32_t sub = (uu * tail) >> 8;       /* Q8.8 */
    int32_t r = 256 - sub;
    if (r < 0)   r = 0;
    if (r > 320) r = 320;                 /* allow modest overshoot >1.0 */
    return r;
}

/* Smooth deceleration for most everyday transitions. */
int32_t gui_ease_out_quad(int32_t t_q8)
{
    if (t_q8 <= 0) return 0;
    if (t_q8 >= 256) return 256;
    int32_t u = 256 - t_q8;
    int32_t r = 256 - ((u * u) >> 8);
    return r;
}
