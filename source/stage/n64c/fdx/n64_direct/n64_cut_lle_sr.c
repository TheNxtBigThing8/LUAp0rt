/* LUAp0rt V1_C5 (Claude Opus 5.5, 2026-11-30) -- the LLE profile's cut for the SoftRDP image.
 *
 * Same purpose as post_rc1/n64_m3/n64_direct/n64_cut_lle.c (the private angrylion image keeps that file unchanged):
 * every RSP task runs on cxd4, so the HLE RSP (mupen64plus-rsp-hle) is not carried, and these definitions, linked before
 * the core archive, keep it out. The SoftRDP image has no HLE display-list emitter at all (it lived in the old renderer's
 * directory), so the two emitter stubs are gone; the core's own hook angrylion_zboss_shadow (rsp_core.c, a developer
 * oracle reached only with the env variables ZB_SHADOW/ZB_END, and getenv is NULL here) keeps its no-op.
 * If a cut entry is ever reached it says so once and does no work. GPL-2.0-or-later (LUAp0rt N64 integration). */
#include <stdio.h>
#include "api/m64p_plugin.h"

static int n64_cut_warned;
static void n64_cut_warn(const char *what)
{
    if (!n64_cut_warned) { n64_cut_warned = 1; printf("N64 CUT: %s reached -- not carried in the LLE profile (rsp plugin must be cxd4)\n", what); }
}

unsigned int hleDoRspCycles(unsigned int Cycles) { n64_cut_warn("hleDoRspCycles"); return Cycles; }
void hleInitiateRSP(RSP_INFO Rsp_Info, unsigned int *CycleCount) { (void)Rsp_Info; (void)CycleCount; n64_cut_warn("hleInitiateRSP"); }
void hleRomClosed(void) { }
void resample_hq_set_quality(int taps) { (void)taps; }
int angrylion_zboss_shadow(unsigned char *rdram, unsigned int rdram_size, unsigned char *dmem)
{ (void)rdram; (void)rdram_size; (void)dmem; return 0; }
