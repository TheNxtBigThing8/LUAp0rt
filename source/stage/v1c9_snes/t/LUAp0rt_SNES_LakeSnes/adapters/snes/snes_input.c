/* LUAp0rt SNES -- adapters/snes/snes_input.c  (see snes_input.h) */
#include <stdint.h>
#include <stdbool.h>

#include "snes.h"           /* snes_setButtonState */
#include "snes_input.h"

/* LakeSnes button numbers (bit positions of Input.currentState). */
enum {
    SB_B = 0, SB_Y = 1, SB_SELECT = 2, SB_START = 3,
    SB_UP = 4, SB_DOWN = 5, SB_LEFT = 6, SB_RIGHT = 7,
    SB_A = 8, SB_X = 9, SB_L = 10, SB_R = 11
};

static u32 chord_held;

void snes_input_apply(Snes *s, const struct plat_pad_state *pad)
{
    u32 b;
    if (!s || !pad) return;
    b = pad->buttons;

    snes_setButtonState(s, 1, SB_B,      (b & PAD_CROSS)    ? true : false);
    snes_setButtonState(s, 1, SB_A,      (b & PAD_CIRCLE)   ? true : false);
    snes_setButtonState(s, 1, SB_Y,      (b & PAD_SQUARE)   ? true : false);
    snes_setButtonState(s, 1, SB_X,      (b & PAD_TRIANGLE) ? true : false);
    snes_setButtonState(s, 1, SB_L,      (b & PAD_L1)       ? true : false);
    snes_setButtonState(s, 1, SB_R,      (b & PAD_R1)       ? true : false);
    snes_setButtonState(s, 1, SB_START,  (b & PAD_OPTIONS)  ? true : false);
    snes_setButtonState(s, 1, SB_SELECT, (b & PAD_TOUCHPAD) ? true : false);
    snes_setButtonState(s, 1, SB_UP,     (b & PAD_UP)       ? true : false);
    snes_setButtonState(s, 1, SB_DOWN,   (b & PAD_DOWN)     ? true : false);
    snes_setButtonState(s, 1, SB_LEFT,   (b & PAD_LEFT)     ? true : false);
    snes_setButtonState(s, 1, SB_RIGHT,  (b & PAD_RIGHT)    ? true : false);
}

int snes_input_chord(u32 buttons)
{
    if ((buttons & PAD_CHORD) == PAD_CHORD) {
        chord_held++;
        if (chord_held == SNES_INPUT_CHORD_FRAMES) return 1;
    } else {
        chord_held = 0;
    }
    return 0;
}

void snes_input_chord_reset(void)
{
    chord_held = 0;
}
