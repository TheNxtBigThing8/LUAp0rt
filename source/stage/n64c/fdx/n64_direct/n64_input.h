/* N64 R1 (EXPERIMENTAL, Claude 2026-11-27) -- the DualSense -> RetroPad mapping, shared by the console program
 * (main.c) and the PC harness (tools/n64_host_r1.c) so the PC input check runs the exact console code, plus a record
 * of what the core asked for and saw (logged at the end of a session: the evidence Session G lacked).
 *
 * parallel-n64's standard layout (emulate_game_controller_via_libretro.c, alternate mapping off):
 *   RetroPad B = N64 A, Y = B, L2 = Z, L = L, R = R, START = START, D-pad = D-pad, left stick = stick,
 *   right stick = C buttons; R2 held turns the face buttons into C buttons (r/l/d/u_cbutton, set by n64_glue.c).
 * DualSense -> RetroPad below: Cross = B (N64 A), Square = Y (N64 B), Circle = A, Triangle = X, OPTIONS = START.
 * The bit values are runtime/platform.h's; the face buttons and OPTIONS are the ones the SNES consumer plays with on
 * the PS5. main.c checks at compile time that they agree. */
#ifndef N64_INPUT_H
#define N64_INPUT_H
#include <stdint.h>

#define N64I_L3 0x00000002u
#define N64I_R3 0x00000004u
#define N64I_OPTIONS 0x00000008u
#define N64I_UP 0x00000010u
#define N64I_RIGHT 0x00000020u
#define N64I_DOWN 0x00000040u
#define N64I_LEFT 0x00000080u
#define N64I_L2 0x00000100u
#define N64I_R2 0x00000200u
#define N64I_L1 0x00000400u
#define N64I_R1 0x00000800u
#define N64I_TRIANGLE 0x00001000u
#define N64I_CIRCLE 0x00002000u
#define N64I_CROSS 0x00004000u
#define N64I_SQUARE 0x00008000u

struct n64i_pad { uint32_t buttons; uint8_t lx, ly, rx, ry; };

struct n64i_seen {
    uint32_t joy_queried, joy_pressed;       /* RetroPad ids the core asked for / saw pressed */
    uint32_t first_press[16];                /* frame of the first press per id (0 = never) */
    unsigned analog_queries;
    int16_t  lx_min, lx_max, ly_min, ly_max, rx_min, rx_max, ry_min, ry_max;   /* what the core read */
};

static const uint32_t N64I_MAP[16] = {       /* RetroPad id -> DualSense bit */
    N64I_CROSS, N64I_SQUARE, 0, N64I_OPTIONS, N64I_UP, N64I_DOWN, N64I_LEFT, N64I_RIGHT,
    N64I_CIRCLE, N64I_TRIANGLE, N64I_L1, N64I_R1, N64I_L2, N64I_R2, N64I_L3, N64I_R3 };
static const char *const N64I_NAME[16] = {
    "B=N64 A (Cross)", "Y=N64 B (Square)", "SELECT", "START (OPTIONS)", "UP", "DOWN", "LEFT", "RIGHT",
    "A (Circle)", "X (Triangle)", "L (L1)", "R (R1)", "L2=Z", "R2=C mode", "L3", "R3" };

static inline int16_t n64i_axis(uint8_t v) { int c = ((int)v - 128) * 256; return (int16_t)(c > 32767 ? 32767 : c < -32768 ? -32768 : c); }

/* the libretro input_state answer; ok = this frame's pad read succeeded */
static inline int16_t n64i_state(const struct n64i_pad *p, int ok, struct n64i_seen *s, uint32_t frame,
                                 unsigned port, unsigned device, unsigned index, unsigned id)
{
    if (port != 0) return 0;
    if (device == 1u /* RETRO_DEVICE_JOYPAD */ && id < 16u) {
        s->joy_queried |= 1u << id;
        int on = ok && (p->buttons & N64I_MAP[id]) != 0;
        if (on) { s->joy_pressed |= 1u << id; if (!s->first_press[id]) s->first_press[id] = frame ? frame : 1u; }
        return (int16_t)on;
    }
    if (device == 5u /* RETRO_DEVICE_ANALOG */ && index < 2u && id < 2u) {
        s->analog_queries++;
        if (!ok) return 0;
        int16_t v = n64i_axis(index == 0 ? (id == 0 ? p->lx : p->ly) : (id == 0 ? p->rx : p->ry));
        int16_t *mn = index == 0 ? (id == 0 ? &s->lx_min : &s->ly_min) : (id == 0 ? &s->rx_min : &s->ry_min);
        int16_t *mx = index == 0 ? (id == 0 ? &s->lx_max : &s->ly_max) : (id == 0 ? &s->rx_max : &s->ry_max);
        if (v < *mn) *mn = v; if (v > *mx) *mx = v;
        return v;
    }
    return 0;
}
#endif
