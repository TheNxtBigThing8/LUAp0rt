/* N64 R2 -- the console's timing record (n64_prof.c). GPL-2.0-or-later. */
#ifndef N64_PROF_H
#define N64_PROF_H
#include <stdint.h>
enum { NP_RSP_GFX, NP_RSP_AUD, NP_RSP_OTH, NP_RDP, NP_VI, NP_BLIT, NP_AUDIO, NP_N };
extern uint64_t n64prof_acc[NP_N];                  /* exclusive ticks per category since boot */
extern uint64_t n64prof_n_rdp;                       /* RDP list entries */
extern uint64_t n64prof_n_gfx;                       /* RSP graphics tasks = frames the game drew (R3) */
uint64_t n64prof_enter(uint64_t *m0);
void     n64prof_leave(int cat, uint64_t t0, uint64_t m0);
#endif
