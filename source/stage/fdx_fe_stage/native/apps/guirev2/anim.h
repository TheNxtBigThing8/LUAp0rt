#ifndef GUIREV2_ANIM_H
#define GUIREV2_ANIM_H

/* REV3.10-anim: animated background layer (flowing light ribbons, breathing
 * nebula, twinkling stars, floating particles). Drawn into the CACHED shadow
 * buffer right after the baked backdrop copy and before any tile/text, so it
 * always sits behind the UI.
 *
 * Design rules (performance first):
 *   - no per-frame allocation, no asset decoding, no libc;
 *   - geometry from a 1024-entry integer sine LUT (Q14) and Q32 phase
 *     accumulators driven by the frame clock (t_ms), so motion is frame-time
 *     based and loops forever without a reset;
 *   - colour from precomputed PREMULTIPLIED additive tables (8 brightness
 *     levels per ribbon / nebula), so the per-pixel work is one table load
 *     and one SWAR saturating add;
 *   - ribbons rasterised in 16-pixel column strips, row-major inside the
 *     strip, so each 64-byte cache line is fetched once and written once;
 *   - every write is clipped against fb->w / fb->h (verified by the hosted
 *     harness with canary guard bands). */

#include "../../../native/include/luap0rt_gui.h"
#include "../../../../LUAp0rtRuntimePOC/LUAport_Reusable_Runtime_layer/runtime/core.h"

enum { ANIM_TIER_MIN = 0, ANIM_TIER_RIBBONS = 1, ANIM_TIER_FULL = 2 };

void anim_init(u32 seed);
/* Target look: accent (0x00RRGGBB, tints the ribbons ~25 %) and global
 * intensity (Q8, 256 = full). Eased over ~320 ms by anim_update(). */
void anim_set_target(u32 accent_rgb, int intensity_q8);
/* Advance the clock (ms since GUI start) and ease tint/intensity. */
void anim_update(u32 t_ms);
/* Draw all layers enabled for tier into fb (ARGB, pitch in pixels). */
void anim_draw(fb_t *fb, int tier);
/* Honest cost estimate: pixels touched per frame at tier (upper bound). */
u32  anim_pixels_est(int tier);
/* Counts for the startup log. */
int  anim_ribbons(void); int anim_nebulae(void); int anim_stars(void); int anim_particles(void);

#endif
