/* LUAp0rt SNES -- adapters/snes/snes_input.h
 *
 * DualSense -> SNES joypad. The generic runtime reports a pad word
 * (runtime/platform.h PAD_* bits, no key mapping); this adapter assigns SNES
 * meaning to it and feeds the core through its public controller API. SNES
 * button numbers live here and in the core only.
 *
 *   Cross    -> B        Circle   -> A
 *   Square   -> Y        Triangle -> X
 *   L1 / R1  -> L / R    OPTIONS  -> START     TOUCHPAD -> SELECT
 *   D-pad    -> D-pad
 *   L1+R1+L2+R2 held 15 frames -> return to the picker (LUAp0rt convention) */
#ifndef LUAPORT_SNES_INPUT_H
#define LUAPORT_SNES_INPUT_H

#include "platform.h"
#include "snes_core.h"

#define SNES_INPUT_CHORD_FRAMES 15u

void snes_input_apply(Snes *s, const struct plat_pad_state *pad);

/* Call once per frame with the raw pad word; returns 1 on the frame the
 * return-to-picker chord has been held for SNES_INPUT_CHORD_FRAMES. */
int  snes_input_chord(u32 buttons);
void snes_input_chord_reset(void);

#endif
