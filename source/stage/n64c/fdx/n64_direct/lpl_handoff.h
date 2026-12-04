/* N64 R4 (Claude 2026-11-27) -- the consumer -> frontend save-id hand-off: a generic slot for the universal save service.
 *
 * The frontend's USB backup must know which save file belongs to the game just played. PS1 hands its 9-char id over in
 * reserved0[2..11] (USB1); reserved0 is now full. This slot is for N64 and every later consumer:
 *   where   16 bytes at launch-block offset 0x340 -- the tracer record's trc_reserved[4] ("padding to 64 bytes"),
 *           which no frontend, shell or consumer source writes (checked: every tracer write sets named fields only)
 *   what    the consumer's save id, NUL-terminated, 1..15 characters of [A-Za-z0-9_]; for N64 the file name stem of
 *           /savedata0/n64/<id>.srm, e.g. "NSME_635A2BFF"
 *   who     the consumer clears byte 0 at entry and writes the id once its save is prepared (before the first frame);
 *           the frontend reads it only after a CLEAN return of that system, validates it, and never writes it
 *   absent  byte 0 == 0 (consumer failed before its save was prepared): no backup, reported
 * GPL-2.0-or-later. */
#ifndef LPL_HANDOFF_H
#define LPL_HANDOFF_H

#define LPL_OFF_CONS_SAVE_ID   0x340u
#define LPL_CONS_SAVE_ID_BYTES 16u

static inline int lpl_cons_save_id_ok(const unsigned char *p)
{
    unsigned i;
    for (i = 0; i < LPL_CONS_SAVE_ID_BYTES; i++) {
        unsigned char c = p[i];
        if (!c) return i > 0;
        if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_')) return 0;
    }
    return 0;                                          /* no NUL within 16 bytes */
}

#endif
