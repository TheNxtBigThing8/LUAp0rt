/* N64 R3 (EXPERIMENTAL, Claude 2026-11-27) -- presentation scheduling without a vblank wait in the emulation loop.
 * GPL-2.0-or-later. */
#ifndef N64_VSCHED_H
#define N64_VSCHED_H
#include <stdint.h>
#include <stddef.h>

struct n64v_ops {
    int       (*submit)(int index, uint64_t arg);             /* queue a flip of framebuffer index (on vsync); 0 = queued */
    int       (*status)(uint64_t *completed, int64_t *last_arg); /* flips completed so far, argument of the latest; 0 = ok */
    uint32_t *(*fb)(int index);                               /* the two registered framebuffers (written, never read) */
    void      (*blit)(uint32_t *fb, const void *src, unsigned w, unsigned h, size_t pitch);
    uint64_t  (*ticks)(void);
    uint64_t  ticks_per_sec;
};

struct n64v_stats {
    uint64_t frames_in;                              /* pictures the core delivered (copied to the staging buffer) */
    uint64_t presented;                              /* pictures blitted and flipped */
    uint64_t replaced;                               /* pictures replaced by a newer one before they could be shown */
    uint64_t waits_pending;                          /* present attempts that found the previous flip still queued */
    uint64_t submit_fail;                            /* flips the system refused */
    uint64_t flips_done;                             /* flips the display completed (status count since start) */
    uint64_t max_gap;                                /* longest interval between two flips submitted (ticks) */
    uint64_t gaps_over_2v;                           /* intervals longer than two 60 Hz refreshes (33.3 ms) */
    uint64_t stuck;                                  /* times a flip stayed queued for over 250 ms (should be 0) */
    uint64_t oversize;                               /* R4: pictures larger than the staging buffer, not staged (should be 0) */
};

int  n64v_start(const struct n64v_ops *ops, void *staging, size_t staging_bytes);
void n64v_frame(const void *src, unsigned w, unsigned h, size_t pitch);   /* the core's video callback: copy only */
void n64v_present(void);                             /* after each emulated frame: show the newest picture if the
                                                        previous flip is done; never waits */
void n64v_get_stats(struct n64v_stats *s);
void n64v_window_reset(void);                        /* restart max_gap for the next log window */
#endif
