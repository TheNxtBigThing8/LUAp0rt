/* N64 R2 (EXPERIMENTAL, Claude 2026-11-27) -- the console's timing record: where each emulated frame's time goes.
 * The linker wraps (Makefile -Wl,--wrap) the RSP task entry, the RDP list entry and the VI update; main.c times the
 * blit and the audio push the same way. Times are EXCLUSIVE: cxd4 calls angrylion's RDP from inside a graphics task (when
 * the microcode writes DPC_END), so a category's time excludes every timed category nested inside it -- the error in the
 * R1 PC profile, which counted the RDP inside 'RSP graphics'. Ticks are the TSC (n64_thr.c); without it, all read 0.
 * The same split as the PC harness (tools/n64_host_r2.c --profile). GPL-2.0-or-later. */
#include <stdint.h>
#include "api/m64p_plugin.h"
#include "n64_thr.h"
#include "n64_prof.h"

uint64_t n64prof_acc[NP_N];
uint64_t n64prof_n_rdp;
uint64_t n64prof_n_gfx;
static uint64_t meas;
static unsigned char *dmem;

uint64_t n64prof_enter(uint64_t *m0) { *m0 = meas; return n64t_ticks(); }
void n64prof_leave(int cat, uint64_t t0, uint64_t m0)
{
    uint64_t el = n64t_ticks() - t0;
    n64prof_acc[cat] += el - (meas - m0);
    meas = m0 + el;
}

void __real_cxd4InitiateRSP(RSP_INFO r, unsigned int *c);
void __wrap_cxd4InitiateRSP(RSP_INFO r, unsigned int *c) { dmem = r.DMEM; __real_cxd4InitiateRSP(r, c); }
unsigned int __real_cxd4DoRspCycles(unsigned int cyc);
unsigned int __wrap_cxd4DoRspCycles(unsigned int cyc)
{
    uint32_t type = dmem ? *(const uint32_t *)(dmem + 0xFC0) : 0u;
    int cat = type == 1u ? NP_RSP_GFX : type == 2u ? NP_RSP_AUD : NP_RSP_OTH;
    uint64_t m0, t0 = n64prof_enter(&m0);
    unsigned int r = __real_cxd4DoRspCycles(cyc);
    n64prof_leave(cat, t0, m0);
    if (cat == NP_RSP_GFX) n64prof_n_gfx++;
    return r;
}
void __real_angrylionProcessRDPList(void);
void __wrap_angrylionProcessRDPList(void)
{
    uint64_t m0, t0 = n64prof_enter(&m0);
    __real_angrylionProcessRDPList();
    n64prof_leave(NP_RDP, t0, m0);
    n64prof_n_rdp++;
}
void __real_angrylionUpdateScreen(void);
void __wrap_angrylionUpdateScreen(void)
{
    uint64_t m0, t0 = n64prof_enter(&m0);
    __real_angrylionUpdateScreen();
    n64prof_leave(NP_VI, t0, m0);
}
