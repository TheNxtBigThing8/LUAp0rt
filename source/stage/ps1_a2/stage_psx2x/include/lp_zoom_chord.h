/* LUAp0rt ZOOM1 (EXPERIMENTAL) -- the L3 + R3 + OPTIONS picture-zoom gesture, shared by the PS1 and SNES consumers.
 * Header only; tools/zoom_chord_test.c runs this exact code on the PC.
 *
 * One call per polled pad frame. zc_step() returns the buttons the GAME may see this frame and reports at most one
 * event. The rules (one gesture = one action):
 *   ZOOM   L3, R3 and OPTIONS all down -- pressed together or staggered in any order -- fires once. L3, R3 and OPTIONS
 *          are hidden from the game from that frame until all three are up again.
 *   HOLD   L3 + R3 held hold_frames frames WITHOUT OPTIONS (PS1: the DualShock ANALOG button, 60 frames). OPTIONS joining
 *          before that frame turns the gesture into ZOOM and resets the count, so ANALOG can never fire with it.
 *          Once HOLD has fired the gesture is spent: OPTIONS pressed afterwards does nothing and is hidden from the game
 *          until L3, R3 and OPTIONS are all up (no ZOOM after an ANALOG toggle in the same gesture).
 *   PAIR   L3 + R3 were down together and both came up without OPTIONS ever joining and without HOLD (SNES: the
 *          diagnostics overlay, which fired on the L3+R3 press before ZOOM1 and now fires on the release).
 *   OPTIONS alone: held back up to ZC_OPT_WAIT frames (67 ms at 60 Hz) in case a stick button follows within that
 *          window -- the gesture pressed OPTIONS-first. If none does, the game gets OPTIONS (START) from then on, for as
 *          long as it is held; a tap released inside the window is replayed to the game for 2 frames. A START press is
 *          therefore never lost, only up to 4 frames late.
 *   OPTIONS together with one stick button: a ZOOM gesture forming -- OPTIONS is hidden from the game; if the gesture is
 *          abandoned, OPTIONS stays hidden until L3, R3 and OPTIONS are all up (never a stray START).
 * L3 / R3 alone or together (before ZOOM) reach the game as before: the PS1 analog-mode buttons, unmapped on the SNES. */
#ifndef LP_ZOOM_CHORD_H
#define LP_ZOOM_CHORD_H

#define ZC_OPT_WAIT  4u
#define ZC_EV_ZOOM   1u
#define ZC_EV_HOLD   2u
#define ZC_EV_PAIR   4u
#define ZC_VOID      8u      /* spent without an action: an abandoned gesture */

struct zc_state {
    unsigned hold;           /* frames L3 + R3 have been down together, without OPTIONS        */
    unsigned char spent;     /* 0, or the action this gesture took (ZC_EV_ZOOM/HOLD, ZC_VOID)   */
    unsigned char pair;      /* L3 + R3 were down together in this gesture                      */
    unsigned char form;      /* OPTIONS was down together with a stick button in this gesture  */
    unsigned char optw;      /* frames OPTIONS (alone) has been held back                       */
    unsigned char tap;       /* frames of a replayed OPTIONS tap still to give the game         */
};

static inline unsigned zc_step(struct zc_state *z, unsigned b, unsigned l3, unsigned r3, unsigned opt,
                               unsigned hold_frames, unsigned *ev)
{
    const unsigned st = l3 | r3;
    const unsigned s = b & (st | opt);
    *ev = 0u;
    if (z->spent) {                                     /* one gesture, one action: wait until all three are up */
        if (s) return b & ~(opt | (z->spent == ZC_EV_ZOOM ? st : 0u));
        z->spent = 0u; z->hold = 0u; z->pair = 0u; z->form = 0u; z->optw = 0u;
        return b;
    }
    if (s == (st | opt)) {                              /* ZOOM, however it was pressed */
        z->spent = ZC_EV_ZOOM; z->hold = 0u; z->optw = 0u; z->tap = 0u;
        *ev = ZC_EV_ZOOM;
        return b & ~s;
    }
    if (s & st) {                                       /* a stick button is down */
        if (s & opt) {                                  /* ...with OPTIONS: a ZOOM forming; START held back */
            z->form = 1u; z->hold = 0u; z->optw = 0u; z->tap = 0u;
            return b & ~opt;
        }
        z->optw = 0u;
        if ((s & st) == st) {
            z->pair = 1u;
            if (hold_frames && !z->form && ++z->hold == hold_frames) { z->spent = ZC_EV_HOLD; *ev = ZC_EV_HOLD; }
        } else z->hold = 0u;
        return b;
    }
    /* no stick button down */
    z->hold = 0u;
    if (z->form) {                                      /* an abandoned ZOOM: OPTIONS never reaches the game */
        z->form = 0u; z->pair = 0u;
        if (s & opt) { z->spent = ZC_VOID; return b & ~opt; }
        return b;
    }
    if (z->pair) {                                      /* L3 + R3 together, released without OPTIONS */
        z->pair = 0u;
        if (s & opt) { z->spent = ZC_VOID; return b & ~opt; }
        *ev = ZC_EV_PAIR;
        return b;
    }
    if (s & opt) {                                      /* OPTIONS alone: held back for ZC_OPT_WAIT frames */
        if (z->optw < ZC_OPT_WAIT) { z->optw++; return b & ~opt; }
        z->optw = ZC_OPT_WAIT + 1u;                     /* given to the game from now on */
        return b;
    }
    if (z->optw && z->optw <= ZC_OPT_WAIT) z->tap = 2u; /* released before the game ever saw it: replay the tap */
    z->optw = 0u;
    if (z->tap) { z->tap--; return b | opt; }
    return b;
}

#endif
