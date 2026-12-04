#ifndef GUIREV2_FOG_H
#define GUIREV2_FOG_H

/* REV3.11: reactive floor fog. A thin band of illuminated mist that lies on
 * the glossy floor under the consumer tiles / game cases.
 *
 * Physics-inspired, not simulated: one horizontal 1-D field (64 random cells
 * + two sine octaves) is ADVECTED by a scalar velocity with momentum and
 * drag; LEFT/RIGHT navigation injects an impulse in that direction (stronger
 * for faster navigation), the field coasts and settles. A parting dip
 * follows the focused case's base (eased), with a slow swirl at its rim.
 * Colour is the consumer accent folded into cool mist; it eases on consumer
 * change so there is never a reset.
 *
 * Rendering reuses the anim.c technique: 8 density levels x a vertical
 * profile table of premultiplied additive colour, 4-px runs added with 64-bit
 * SWAR saturating adds into the cached shadow buffer. No per-pixel multiply,
 * no allocation, no libc. */

#include "../../../native/include/luap0rt_gui.h"
#include "../../../../LUAp0rtRuntimePOC/LUAport_Reusable_Runtime_layer/runtime/core.h"

void fog_init(u32 seed);
/* Scene: floor line and band [top, bot) in screen rows (bot - top <= 256),
 * accent 0x00RRGGBB, intensity Q8 (256 = full). Eased by fog_update(). */
void fog_set_scene(int floor_y, int top, int bot, u32 accent_rgb, int intensity_q8);
/* Navigation impulse: dir -1 (LEFT) / +1 (RIGHT); strength_q8 256 = nominal. */
void fog_impulse(int dir, int strength_q8);
/* Centre x of the focused case base; settled = 1 once the flow has stopped. */
void fog_set_focus(int x, int settled);
void fog_update(u32 t_ms);
/* tier: 2 full band, 1 half band, 0 nothing. */
void fog_draw(fb_t *fb, int tier);
u32  fog_pixels_est(int tier);
int  fog_velocity_px_s(void);            /* for the diagnostics panel */

#endif
