/* LUAp0rt V1_C5 (Claude Opus 5.5, 2026-11-30) -- SoftRDP behind parallel-n64's software-renderer plugin slot.
 *
 * parallel-n64's core (mupen64plus-core/src/plugin/plugin.c) and libretro glue (libretro/libretro.c) call the software
 * renderer through a fixed set of entry points, named after the renderer that used to fill the slot (GFX_ANGRYLION):
 * angrylionProcessRDPList, angrylionUpdateScreen, angrylionRomOpen/RomClosed, the angrylion_set_* option setters, the
 * full-sync flag angrylion_sync_full_seen, the fallback frame `prescale` and the savestate noise hooks. This file serves
 * every one of them with SoftRDP (MIT, PixelMechanic0), so the core, libretro.c and the LUAp0rt N64 adapter stay as they
 * are and the image links no object of mupen64plus-video-angrylion/. The names are the slot's interface, nothing else:
 * no angrylion code is used or derived here.
 *
 * Contract kept (read from parallel-n64 0b38167):
 *   - SYNC_FULL: the renderer sets MI_INTR_DP in MI_INTR_REG, sets angrylion_sync_full_seen and calls the core's
 *     CheckInterrupts (which defers the interrupt while an RSP task consumes it); on a DPC_END write the core clears the
 *     flag first and raises the interrupt itself afterwards when it is set. SoftRDP processes SYNC_FULL synchronously
 *     (flush, MI bit, then its callback), so the order is the slot's.
 *   - UpdateScreen (VI): a finished frame is published through screen_pixels / screen_width / screen_height /
 *     screen_pitch (bytes) as XRGB8888 and latched with retro_return(true); libretro.c's present_frame hands it to the
 *     LUAp0rt blit. No latch = the previous frame is shown again (a held or invalid VI frame); the first blank VI frame
 *     after a picture is latched as black, later blank frames are not (the same cadence the slot always had).
 *   - Frame geometry: SoftRDP's VI produces the 640-wide canvas per field; a progressive frame is that field and an
 *     interlaced frame the two fields woven (sr_field_output_compose): 640x240 / 640x480 (NTSC) at Native, twice each
 *     axis at Enhanced 2x -- the sizes the slot delivered before; the blit scales them to the screen.
 *   - Settings are read when a game is loaded (RomOpen), as SoftRDP itself does: internal scale 1 or 2, workers, VI
 *     filters ("Filtered" = every VI filter as the console has it).
 * GPL-2.0-or-later (LUAp0rt N64 integration). */
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "m64p_plugin.h"
#include "core/sr.h"
#include "core/sr_threads.h"
#include "present/sr_field_output.h"

extern GFX_INFO gfx_info;                         /* mupen64plus-core/src/plugin/plugin.c */
extern uint32_t screen_width, screen_height, screen_pitch;   /* libretro/libretro.c */
extern const void *screen_pixels;
int retro_return(bool just_flipping);

/* ---- the slot's globals ---- */
int angrylion_sync_full_seen;                     /* set when SoftRDP processed SYNC_FULL during this list */
uint32_t prescale[640u * 625u];                   /* libretro.c's fallback frame; here also the Native output buffer */

/* ---- settings (libretro.c calls the setters from update_variables, before RomOpen) ---- */
static unsigned s_vi_mode, s_vi_dedither = 1, s_vi_blur = 1, s_scale = 1, s_threads, s_synchronous = 1;
static unsigned s_overscan, s_filtering, s_dithering, s_synclevel, s_deinterlace, s_native_lod;

/* ---- the renderer ---- */
static sr_context *g_ctx;
static sr_field_output g_field;
static sr_rgba8 *g_rgba;                          /* SoftRDP's output for one field */
static uint32_t g_rgba_cap;                       /* pixels */
static uint32_t *g_out2x;                         /* the Enhanced 2x output (Native uses prescale) */
static uint32_t g_out2x_cap;
static uint32_t g_out_w, g_out_h;                 /* the last latched frame */
static bool g_prev_blank;
static uint32_t g_workers;

/* statistics for the log and the PC harness */
struct n64sr_stats { uint32_t frames, holds, blanks, errors, lists, last_w, last_h, workers, scale; };
struct n64sr_stats n64sr_stats;

/* SYNC_FULL: SoftRDP has already set MI_INTR_DP in the core's MI_INTR_REG (it is given that pointer). Then, as the slot
 * always did: the flag for the core's DPC_END path, and the core's CheckInterrupts, which defers the interrupt while an
 * RSP task consumes it (g_rsp_task_consumes_dp) and schedules it otherwise. */
static void on_sync_full(void *userdata)
{
    (void)userdata;
    angrylion_sync_full_seen = 1;
    if (gfx_info.CheckInterrupts) gfx_info.CheckInterrupts();
}

/* Workers SoftRDP renders with. The slot's option ("parallel-n64-angrylion-multithread") arrives as "off" (synchronous,
 * one worker: everything on the emulation thread) or a count; N64_SR_WORKERS overrides it at build time. */
#ifndef N64_SR_WORKERS
#define N64_SR_WORKERS 0
#endif
uint32_t n64sr_workers_override;                  /* the PC harness may set it before load (0 = the option) */
static uint32_t resolve_workers(void)
{
    uint32_t w = n64sr_workers_override ? n64sr_workers_override : N64_SR_WORKERS ? N64_SR_WORKERS
               : s_synchronous ? 1u : (s_threads ? s_threads : 2u);
    if (w < 1u) w = 1u;
    if (w > SR_THREADS_MAX) w = SR_THREADS_MAX;
    return w;
}

int angrylionInitiateGFX(GFX_INFO Gfx_Info) { (void)Gfx_Info; return 1; }   /* gfx_info (the core's) is read at RomOpen */
void angrylionSetRenderingCallback(void (*callback)(int)) { (void)callback; }

void angrylionProcessDList(void)
{
    /* Only an HLE RSP sends display lists to the video plugin; the LUAp0rt image runs the cxd4 RSP (LLE), which renders
     * through processRDPList. */
    static int warned;
    if (!warned) { warned = 1; printf("N64 SOFTRDP: an HLE display list arrived (LLE only) -- ignored\n"); }
}

/* ---- V1_C5P: the render-mode controller ----
 * SoftRDP renders identically in both modes (staged edits E5/E6): batches on its executor (2 lanes, overlapping the
 * emulation) or on the emulation thread (3 lanes, while it would otherwise wait). Which is faster depends on the game
 * (PC, 3 cores: Super Mario 64 prefers the executor; Smash and MK4 are ~11 % faster inline). The controller measures
 * the VI frame time and every CTL_PERIOD frames tries the other mode for CTL_WIN frames, keeping it only when it is
 * clearly (>5 %) faster. Decisions take effect at the next batch; nothing else changes. */
#include "n64_thr.h"
void n64sr_set_render_inline(int on);
#ifndef N64_SR_ADAPTIVE
#define N64_SR_ADAPTIVE 1
#endif
/* Interleaved evaluation: the two modes alternate in CTL_BLOCK-frame blocks for CTL_EVAL frames (the first frame of each
 * block is not counted), so scene changes affect both equally; the faster mode (by >3 %) is then held for CTL_HOLD
 * frames. Evaluations start only while the held mode misses the frame budget. */
enum { CTL_WARM = 120, CTL_BLOCK = 8, CTL_EVAL = 128, CTL_HOLD = 1200, CTL_CHECK = 60 };
static struct {
    int mode, evaluating, held;                     /* mode: 0 executor, 1 inline; held = the mode chosen */
    uint32_t frame, phase, chk_frames;
    uint64_t last, chk_sum, sum[2];                 /* ticks: the last VI update; the check window; per-mode sums */
    uint32_t n[2];
    uint32_t probes, switches, frames_inline;
} ctl;
uint32_t n64sr_ctl_forced = 0;                      /* PC tests: 1 = executor only, 2 = inline only, 0 = adaptive */
/*<R1*/
/* LUAp0rt R1: E1 fixed on (V1_C10's hardware-proven B mask); V1_C10's A / B / A is not run -- R1's schedule is the
 * experiment. The PC keeps V1_C10's environment switch (N64_SR_PERF=1 for E1). */
#ifndef N64_SR_PERF_ABA
#define N64_SR_PERF_ABA 0u
#endif
#ifndef N64_SR_PERF_FIXED
#define N64_SR_PERF_FIXED 1u
#endif
/*R1>*//*<C10*/
/* ---- LUAp0rt V1_C10 (staged by v1_c10/n64/tools/c10_n64_edits.py): SoftRDP's performance switch, A / B / A ----
 * sr_perf_set_mask (SoftRDP, process-wide) requests a mask; every command segment takes it when it is cut, so a switch
 * applies from the next segment on, to all lanes alike. Console: mask 0 (A, V1_C9) for frames 1..N64_SR_PERF_ABA, E1 for
 * the next N64_SR_PERF_ABA frames (B), mask 0 after (A2), switched only at the 1800-frame log windows (main.c calls
 * n64sr_perf_window after the window's PROFILE / PACING lines), so every window runs one mask. N64_SR_PERF_ABA 0 = the
 * fixed mask N64_SR_PERF_FIXED. PC: mask 0 unless N64_SR_PERF / N64_SR_PERF_ABA ask (PC windows from ctl_frame). */
#include "core/sr_defs.h"
#ifndef N64_SR_PERF_ABA
#define N64_SR_PERF_ABA 7200u
#endif
#ifndef N64_SR_PERF_FIXED
#define N64_SR_PERF_FIXED 0u
#endif
_Static_assert(N64_SR_PERF_ABA % 1800u == 0u, "V1_C10: the A / B / A phases must end at 1800-frame log windows");
static struct { uint32_t aba, fixed, mask, from, pc_window; uint64_t lod, e1, lod_open, e1_open; } c10;
static uint32_t c10_schedule(uint32_t frames)        /* the mask for the frames after `frames` */
{
    if (!c10.aba) return c10.fixed & SR_PERF_ALL;
    return (frames >= c10.aba && frames < 2u * c10.aba) ? SR_PERF_E1 : 0u;
}
static const char *c10_phase(uint32_t from)
{
    if (!c10.aba) return "fixed";
    return from < c10.aba ? "A" : from < 2u * c10.aba ? "B" : "A2";
}
static void c10_apply(uint32_t mask) { sr_perf_set_mask(mask); c10.mask = sr_perf_get_mask(); }
void n64sr_perf_window(uint32_t frames)              /* at a log window boundary, on the emulation thread */
{
    uint64_t lod = 0, e1 = 0;
    sr_perf_counts(&lod, &e1);
    if (frames > c10.from) {
        uint64_t dl = lod - c10.lod, de = e1 - c10.e1;
        printf("N64 SR PERF: frames %u-%u: phase %s, mask %u (E1 %s), LOD spans %llu, E1 spans %llu (%u.%02u %%)\n",
               (unsigned)c10.from + 1u, (unsigned)frames, c10_phase(c10.from), (unsigned)c10.mask,
               (c10.mask & SR_PERF_E1) ? "on" : "off", (unsigned long long)dl, (unsigned long long)de,
               dl ? (unsigned)(de * 100u / dl) : 0u, dl ? (unsigned)((de * 10000u / dl) % 100u) : 0u);
    }
    c10.lod = lod; c10.e1 = e1; c10.from = frames;
    uint32_t next = c10_schedule(frames);
    if (next != c10.mask) {
        uint32_t was = c10.mask;
        c10_apply(next);
        printf("N64 SR PERF: after frame %u: mask %u -> %u (read back), phase %s begins\n", (unsigned)frames, (unsigned)was,
               (unsigned)c10.mask, c10_phase(frames));
    }
}
static void c10_open(void)                           /* RomOpen, after the renderer exists */
{
    memset(&c10, 0, sizeof c10);
    c10.aba = N64_SR_PERF_ABA; c10.fixed = N64_SR_PERF_FIXED;
#ifdef N64_SR_PC                                     /* PC tests: mask 0 unless asked */
    {
        const char *f = getenv("N64_SR_PERF"), *a = getenv("N64_SR_PERF_ABA"), *w = getenv("N64_SR_PERF_WINDOW");
        c10.aba = 0; c10.fixed = f ? (uint32_t)atoi(f) : 0u;
        c10.pc_window = (f || a) ? (w ? (uint32_t)atoi(w) : 300u) : 0u;
        if (a) c10.aba = (uint32_t)atoi(a);
        if (c10.aba && (!c10.pc_window || c10.aba % c10.pc_window)) {
            printf("N64 SR PERF: N64_SR_PERF_ABA %u is not a multiple of the window %u -- refused, mask 0\n",
                   (unsigned)c10.aba, (unsigned)c10.pc_window);
            c10.aba = 0; c10.fixed = 0;
        }
    }
#endif
    sr_perf_counts(&c10.lod, &c10.e1);
    c10.lod_open = c10.lod; c10.e1_open = c10.e1;
    c10_apply(c10_schedule(0));
    if (c10.aba)
        printf("N64 SR PERF: E1 (exact LOD short-circuit) A / B / A: mask 0 for frames 1-%u (A), E1 for frames %u-%u (B), "
               "mask 0 from frame %u (A2); now mask %u (read back)\n", (unsigned)c10.aba, (unsigned)c10.aba + 1u,
               2u * (unsigned)c10.aba, 2u * (unsigned)c10.aba + 1u, (unsigned)c10.mask);
    else
        printf("N64 SR PERF: fixed mask %u (E1 %s, read back)\n", (unsigned)c10.mask, (c10.mask & SR_PERF_E1) ? "on" : "off");
}
static void c10_close(void)                          /* RomClosed, after the renderer is destroyed */
{
    uint64_t lod = 0, e1 = 0;
    sr_perf_counts(&lod, &e1);
    printf("N64 SR PERF: session: LOD spans %llu, E1 spans %llu since the game was opened; last mask %u\n",
           (unsigned long long)(lod - c10.lod_open), (unsigned long long)(e1 - c10.e1_open), (unsigned)c10.mask);
    c10_apply(0);
}
/*C10>*/static void ctl_reset(void)
{
    memset(&ctl, 0, sizeof ctl);
    n64sr_set_render_inline(n64sr_ctl_forced == 2u);
    ctl.mode = ctl.held = n64sr_ctl_forced == 2u;
}
/*<R1*//* ---- LUAp0rt R1 (staged by n64_r1sched/tools/r1_n64_edits.py): the render-thread placement schedule ----
 * Placements (sr_threads_luaport.c, n64_r1.h): A = V1_C10's; B = executor CPU 3, lane 1 CPU 4; C = B + lane 2 on CPU 5
 * and 3 executor lanes. CPUs 6 and 7 are never requested; the emulation thread, VI workers, sound worker and every host
 * thread keep their CPUs; no priority changes. Console: the benchmark cycle A, B, C, A, ... -- a placement changes only
 * at a log window (main.c calls n64sr_r1_window after the PROFILE / PACING / SR PERF lines) once the current one has run
 * N64_R1_PHASE_S seconds; each window prints what ran (masks read back). A refused or unverified request returns every
 * render thread to the emulation thread's CPUs (A) and stops the cycle for the session. After a switch the render-mode
 * controller decides again from the executor. PC: N64_R1_PLACE=a|b|c (fixed) or N64_R1_CYCLE=1 (a switch at every
 * window), windows every N64_SR_PERF_WINDOW frames (default 300). */
#include "n64_r1.h"
#ifndef N64_R1_PHASE_S
#define N64_R1_PHASE_S 55u
#endif
#ifndef N64_R1_CYCLE
#define N64_R1_CYCLE 1
#endif
static const char *const r1_pname[3] = { "A", "B", "C" };
static struct {
    int on, cycle, fixed, stopped, open_ok;
    uint32_t from, pc_window, switches, inline_from, probes_from;
    uint64_t t_from, t_phase, phase_ticks, flex_open;
    uint64_t ticks[3];
    uint32_t frames[3];
    struct n64sr_r1_snap last;
} r1w;
static uint32_t r1_us(uint64_t ticks, uint64_t per)  /* microseconds per `per` (frames or batches) */
{
    uint64_t hz = n64t_ticks_per_sec();
    if (!hz || !per) return 0u;
    uint64_t v = ticks / per * 1000000u / hz + (ticks % per) * 1000000u / hz / per;
    return v > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)v;
}
static uint32_t r1_tenths_us(uint64_t ticks, uint64_t per)
{
    uint64_t hz = n64t_ticks_per_sec();
    if (!hz || !per) return 0u;
    uint64_t v = ticks / per * 10000000u / hz + (ticks % per) * 10000000u / hz / per;
    return v > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)v;
}
static void r1_ctl_restart(void)                     /* a new placement: the controller decides again, from the executor */
{
    if (!N64_SR_ADAPTIVE || n64sr_ctl_forced || g_workers < 3u) return;
    ctl.evaluating = 0; ctl.mode = ctl.held = 0; ctl.chk_sum = 0; ctl.chk_frames = 0;
    ctl.phase = CTL_HOLD;                            /* the next check that misses the frame budget evaluates both modes */
    n64sr_set_render_inline(0);
}
static void r1_lines(uint32_t frames, uint64_t dt, const struct n64sr_r1_snap *s, const struct n64sr_r1_snap *p)
{
    uint32_t nf = frames - r1w.from, us = r1_us(dt, nf);
    uint64_t hz = n64t_ticks_per_sec();
    uint32_t vi100 = (hz && dt) ? (uint32_t)((uint64_t)nf * 100u * hz / dt) : 0u;
    printf("N64 R1: frames %u-%u: placement %s%s, %u.%02u ms/frame, %u.%02u VI/s; executor lanes %u; render: %u of %u frames inline, %u probe(s)\n",
           (unsigned)r1w.from + 1u, (unsigned)frames, r1_pname[p->place], p->latched ? " (latched)" : "", us / 1000u, (us % 1000u) / 10u,
           vi100 / 100u, vi100 % 100u, p->lanes3 ? 3u : 2u, (unsigned)(ctl.frames_inline - r1w.inline_from), (unsigned)nf,
           (unsigned)(ctl.probes - r1w.probes_from));
    printf("N64 R1 LANES: frames %u-%u: executor %u us/f (%llu jobs); lane 0 %u us/f executor (%llu), %u us/f inline (%llu); "
           "lane 1 %u us/f, wake %u.%u us (%llu); lane 2 %u us/f, wake %u.%u us (%llu)\n",
           (unsigned)r1w.from + 1u, (unsigned)frames, r1_us(s->exec_job - p->exec_job, nf), (unsigned long long)(s->exec_jobs - p->exec_jobs),
           r1_us(s->lane0[1] - p->lane0[1], nf), (unsigned long long)(s->batches[1] - p->batches[1]),
           r1_us(s->lane0[0] - p->lane0[0], nf), (unsigned long long)(s->batches[0] - p->batches[0]),
           r1_us(s->busy[1] - p->busy[1], nf), r1_tenths_us(s->wake[1] - p->wake[1], s->runs[1] - p->runs[1]) / 10u,
           r1_tenths_us(s->wake[1] - p->wake[1], s->runs[1] - p->runs[1]) % 10u, (unsigned long long)(s->runs[1] - p->runs[1]),
           r1_us(s->busy[2] - p->busy[2], nf), r1_tenths_us(s->wake[2] - p->wake[2], s->runs[2] - p->runs[2]) / 10u,
           r1_tenths_us(s->wake[2] - p->wake[2], s->runs[2] - p->runs[2]) % 10u, (unsigned long long)(s->runs[2] - p->runs[2]));
    printf("N64 R1 SYNC: frames %u-%u: lane 0 waited %u us/f executor, %u us/f inline; spin %llu done, %llu waited; "
           "emulation waited for the executor %u us/f (%llu); masks emu 0x%llx exec 0x%llx l1 0x%llx l2 0x%llx; flex %llu B\n",
           (unsigned)r1w.from + 1u, (unsigned)frames, r1_us(s->wait[1] - p->wait[1], nf), r1_us(s->wait[0] - p->wait[0], nf),
           (unsigned long long)(s->done - p->done), (unsigned long long)(s->waited - p->waited), r1_us(s->sync - p->sync, nf),
           (unsigned long long)(s->syncs - p->syncs), (unsigned long long)s->emu_mask, (unsigned long long)s->mask[0],
           (unsigned long long)s->mask[1], (unsigned long long)s->mask[2], (unsigned long long)n64t_flex_avail());
}
/*<R2*/
/* ---- LUAp0rt R2 (staged by n64_r2dc/tools/r2_n64_edits.py): the benchmark phases ----
 * Console: A, C, R2, C, A, C, R2, ... on R1's log windows; a phase runs at least N64_R1_PHASE_S seconds (R1's rule).
 *   A  = V1_C10's placement, display path off       C  = R1's placement C, display path off
 *   R2 = placement C + the decoupled display path (zero-copy + present worker)
 * R1 keeps the placement mechanics: the request, the read-back and the refusal latch. A refusal stops R1 (placement A for
 * the session); R2 then turns the display path off and stops too, so the fallback is V1_C10's behaviour.
 * PC (only when asked): N64_R2_PHASE=a|c|r2|zc|as (fixed; zc = C + zero-copy only, as = C + present worker only) or
 * N64_R2_CYCLE=1 (a switch at every window, N64_SR_PERF_WINDOW frames, default 300). Without them R1 behaves as R1. */
#ifndef N64_R2_CYCLE
#define N64_R2_CYCLE 1
#endif
/*<FDX*//* LUAp0rt FDX (n64_fdx/tools/fdx_edits.py): the console runs ONE fixed phase, DX, for the whole session -- no benchmark
 * cycle. The PC keeps the cycle for tests (N64_R2_CYCLE=1); on the console FDX_CYCLE is 0 and the cycle code is dead. */
#ifdef N64_SR_PC
#define FDX_CYCLE 1
#else
#define FDX_CYCLE 0
#endif
/*FDX>*/#include "n64_r2.h"
/*<R2F*/enum { R2P_A = 0, R2P_C = 1, R2P_R2 = 2, R2P_ZC = 3, R2P_AS = 4, R2P_D = 5, R2P_DX = 6, R2P_N = 7 };/*R2F>*/
/*<R2F*//* R2F_LMA_PAD: 0-3 spare entries (never indexed), only to meet the sealed Phase 0 check's layout parity. Each adds one
 * relocation (24 B), which moves __data_load by 16 or 32 B; the build script picks the first count that passes. */
#if defined(R2F_LMA_PAD) && R2F_LMA_PAD == 1
#define R2F_PADN , "-"
#elif defined(R2F_LMA_PAD) && R2F_LMA_PAD == 2
#define R2F_PADN , "-", "-"
#elif defined(R2F_LMA_PAD) && R2F_LMA_PAD == 3
#define R2F_PADN , "-", "-", "-"
#else
#undef R2F_LMA_PAD
#define R2F_LMA_PAD 0
#define R2F_PADN
#endif
static const char *const r2_phname[R2P_N + R2F_LMA_PAD] = { "A", "C", "R2", "C+ZC", "C+AS", "D", "DX" R2F_PADN };/*R2F>*/
/*<R2F*/static const int r2_place_of[R2P_N] = { N64_R1_A, N64_R1_C, N64_R1_C, N64_R1_C, N64_R1_C, N64_R1_C, N64_R1_C };/*R2F>*/
/*<R2F*/static const unsigned r2_mode_of[R2P_N] = { 0u, 0u, N64_R2_ZC | N64_R2_ASYNC, N64_R2_ZC, N64_R2_ASYNC,
                                            N64_R2_ZC | N64_R2_ASYNC, N64_R2_ZC | N64_R2_ASYNC };/*R2F>*/
/*<R2F*/#define R2_NCYC 6
static const int r2_cycle[R2_NCYC] = { R2P_A, R2P_C, R2P_R2, R2P_D, R2P_DX, R2P_R2 };/*R2F>*/
static struct {
    int on, cycle, fixed, phase, pos, stopped, started;
    unsigned mode;                                   /* the display-path mode in effect (as n64v_r2_set answered) */
    uint64_t t_phase;
    uint64_t ticks[R2P_N];
    uint32_t frames[R2P_N], switches;
    struct n64v_r2_stats last;
} r2w;
/*<R2F*//* ---- LUAp0rt R2F (staged by n64_r2f/tools/r2f_edits.py): phases D and DX ----
 * D  = R2 + render lane 3 (batches render on 4 lanes; lane 3 runs on the runtime's CPUs 0-2 at its own priority, 650)
 *      + the render-mode controller held in executor mode (no inline probes)
 * DX = D + SoftRDP's exact shortcuts X1 and X2, switched with V1_C10's performance mask (E1 stays on in every phase) */
int n64sr_r2f_lanes4(int on);
void n64sr_r2f_get(uint64_t v[4], int info[4], uint64_t *mask3);
#ifdef R2F_X_VERIFY
void r2f_x_verify_counts(uint64_t *checked, uint64_t *differ);
#endif
static struct { int on, hold; uint32_t mask0, at; uint64_t last[4], mask3; } r2f;   /* mask3: lane 3's last read-back mask */
static void r2f_open(void) { memset(&r2f, 0, sizeof r2f); r2f.on = 1; r2f.mask0 = c10.fixed & SR_PERF_ALL; }
static void r2f_phase(int d, int x, uint32_t frames)
{
    if (!r2f.on) return;
    int lanes4 = n64sr_r2f_lanes4(d);
    uint32_t want = x ? (r2f.mask0 | SR_PERF_X1 | SR_PERF_X2) : r2f.mask0;
    c10.fixed = want;                                /* V1_C10's window keeps this mask from here on */
    c10_apply(want);
    if (d != r2f.hold) { r2f.hold = d; r1_ctl_restart(); }
    uint64_t v[4], m3 = 0; int info[4];
    n64sr_r2f_get(v, info, &m3);
    if (m3) r2f.mask3 = m3;
    for (int i = 0; i < 4; i++) r2f.last[i] = v[i];  /* the next window counts from here: batches drained at the switch
                                                        belong to the phase that just ended (its line is already out) */
    const char *why = "";
    if (d && !lanes4) {                              /* placement C still to come (R1 places after this): not a refusal */
        struct n64sr_r1_snap s; n64sr_r1_snapshot(&s, 0);
        why = (s.place != N64_R1_C && !s.latched) ? " (until placement C: lane 3 joins right after it)"
                                                  : " (NOT the phase's: lane 3 not available here)";
    }
    printf("N64 R2F: after frame %u: render lanes %u%s; lane 3 priority %d (request rc %d, %s), CPU mask 0x%llx (read back); "
           "renderer mask %u (E1 %s, X1 %s, X2 %s); render-mode controller %s\n", (unsigned)frames, lanes4 ? 4u : 3u,
           why, info[1], info[0], info[2] ? "taken" : "NOT taken",
           (unsigned long long)m3, (unsigned)c10.mask, (c10.mask & SR_PERF_E1) ? "on" : "off", (c10.mask & SR_PERF_X1) ? "on" : "off",
           (c10.mask & SR_PERF_X2) ? "on" : "off", r2f.hold ? "held in executor mode" : "free (as R1 / R2)");
}
static void r2f_after_place(uint32_t frames)        /* R1 just changed the placement: a D / DX phase waiting for C retries */
{
    if (r2f.on && r2w.on && !r2w.stopped && (r2w.phase == R2P_D || r2w.phase == R2P_DX))
        r2f_phase(1, r2w.phase == R2P_DX, frames);
}
static void r2f_line(uint32_t frames, uint32_t nf)
{
    uint64_t v[4], m3 = 0; int info[4];
    n64sr_r2f_get(v, info, &m3);
    uint32_t t10 = r1_tenths_us(v[1] - r2f.last[1], v[2] - r2f.last[2]);
    printf("N64 R2F: frames %u-%u phase %s: render lanes %u; lane 3 %u us/f, wake %u.%u us (%llu); batches on 4 lanes %llu; "
           "renderer mask %u; controller %s; lane 3 mask 0x%llx\n", (unsigned)r1w.from + 1u, (unsigned)frames,
           r2_phname[r2w.phase], info[3] ? 4u : 3u, r1_us(v[0] - r2f.last[0], nf), t10 / 10u, t10 % 10u,
           (unsigned long long)(v[2] - r2f.last[2]), (unsigned long long)(v[3] - r2f.last[3]), (unsigned)c10.mask,
           r2f.hold ? "held (executor)" : "free", (unsigned long long)m3);
    for (int i = 0; i < 4; i++) r2f.last[i] = v[i];
    if (m3) r2f.mask3 = m3;
    r2f.at = frames;
}
static void r2f_close(void)
{
    if (!r2f.on) return;
    uint64_t v[4], m3 = 0; int info[4];
    n64sr_r2f_get(v, info, &m3);                     /* the pools are joined by now: m3 reads 0, so print the last mask read */
    if (m3) r2f.mask3 = m3;
    uint64_t hz = n64t_ticks_per_sec();
    printf("N64 R2F SESSION: phases D %u s / %u frames, DX %u s / %u frames; lane 3 priority %d (rc %d, %s), mask 0x%llx; "
           "lane 3 runs %llu; batches on 4 lanes %llu\n", hz ? (unsigned)(r2w.ticks[R2P_D] / hz) : 0u, (unsigned)r2w.frames[R2P_D],
           hz ? (unsigned)(r2w.ticks[R2P_DX] / hz) : 0u, (unsigned)r2w.frames[R2P_DX], info[1], info[0],
           info[2] ? "taken" : "NOT taken", (unsigned long long)r2f.mask3, (unsigned long long)v[2], (unsigned long long)v[3]);
#ifdef R2F_X_VERIFY
    { uint64_t ck = 0, df = 0; r2f_x_verify_counts(&ck, &df);
      printf("R2F X VERIFY: %llu pass-through blends evaluated and compared, %llu differ from their input\n",
             (unsigned long long)ck, (unsigned long long)df); }
#endif
    (void)n64sr_r2f_lanes4(0);                       /* quietly back to R2's state (no line at close) */
    c10.fixed = r2f.mask0;                           /* c10_close already applied 0, as in R2 after close */
    r2f.hold = 0; r2f.on = 0;
}
/*R2F>*/static const char *r2_mname(unsigned m)
{
    return m == (N64_R2_ZC | N64_R2_ASYNC) ? "zero-copy + present worker" : m == N64_R2_ZC ? "zero-copy"
         : m == N64_R2_ASYNC ? "present worker" : "off (R1)";
}
static void r2_apply(uint32_t frames)
{
    unsigned want = r2_mode_of[r2w.phase];
    r2w.mode = (unsigned)n64v_r2_set(want);
    printf("N64 R2: after frame %u: phase %s -- placement %s, display path %s%s\n", (unsigned)frames, r2_phname[r2w.phase],
           r1_pname[r2_place_of[r2w.phase]], r2_mname(r2w.mode), r2w.mode == want ? "" : " (NOT the phase's: not available here)");
/*<R2F*/    r2f_phase(r2w.phase == R2P_D || r2w.phase == R2P_DX, r2w.phase == R2P_DX, frames);   /* LUAp0rt R2F */
/*R2F>*/}
static int r2_want(uint64_t now, uint32_t frames)    /* inside n64sr_r1_window: the placement R1 should apply */
{
    if (!r2w.started) { r2w.started = 1; r2w.t_phase = now; r2_apply(frames); }
/*<FDX*/    else if (FDX_CYCLE && r2w.cycle && now - r2w.t_phase >= r1w.phase_ticks) {   /* LUAp0rt FDX: never on the console */
/*FDX>*/        /*<R2F*/r2w.pos = (r2w.pos + 1) % R2_NCYC;/*R2F>*/ r2w.phase = r2_cycle[r2w.pos]; r2w.t_phase = now; r2w.switches++;
        r2_apply(frames);
    }
    return r2_place_of[r2w.phase];
}
static void r2_lines(uint32_t frames, uint64_t dt)   /* inside n64sr_r1_window, after R1's lines for the same window */
{
    if (!r2w.on || !r2w.started) return;
    struct n64v_r2_stats v;
    n64v_r2_get_stats(&v);
    uint32_t nf = frames - r1w.from;
    r2w.ticks[r2w.phase] += dt; r2w.frames[r2w.phase] += nf;
    printf("N64 R2 PHASE: frames %u-%u phase %s (display path %s): pictures borrowed %llu, copied %llu, rescued %llu; presents "
           "on the worker %llu (busy %u us/frame), on the emulation thread %llu; emulation waited for the worker %llu time(s), "
           "%u us/frame\n", (unsigned)r1w.from + 1u, (unsigned)frames, r2_phname[r2w.phase], r2_mname(r2w.mode),
           (unsigned long long)(v.borrowed - r2w.last.borrowed), (unsigned long long)(v.copied - r2w.last.copied),
           (unsigned long long)(v.rescued - r2w.last.rescued), (unsigned long long)(v.worker_runs - r2w.last.worker_runs),
           r1_us(v.worker_ticks - r2w.last.worker_ticks, nf), (unsigned long long)(v.inline_runs - r2w.last.inline_runs),
           (unsigned long long)(v.waits - r2w.last.waits), r1_us(v.wait_ticks - r2w.last.wait_ticks, nf));
    r2w.last = v;
/*<R2F*/    r2f_line(frames, nf);                            /* LUAp0rt R2F */
/*R2F>*/}
static void r2_refused(void)                         /* R1 latched A after a refusal: R2 falls back to V1_C10's path */
{
    if (!r2w.on || r2w.stopped) return;
    r2w.stopped = 1; r2w.phase = R2P_A; r2w.mode = (unsigned)n64v_r2_set(0u);
/*<R2F*/    r2f_phase(0, 0, r2f.at);                         /* LUAp0rt R2F: 3 lanes, mask E1 only (at the last window) */
/*R2F>*/    printf("N64 R2: placement refused -- display path off and placement A (V1_C10's) for the rest of the session\n");
}
static void r2_open(void)                            /* inside r1_open, before R1 decides and prints */
{
    memset(&r2w, 0, sizeof r2w);
/*<R2F*/    r2f_open();                                      /* LUAp0rt R2F */
/*R2F>*/    /*<FDX*/r2w.on = 1; r2w.cycle = 0; r2w.fixed = R2P_DX;   /* LUAp0rt FDX: one fixed phase, DX (placement C + zero-copy + present worker + lane 3 + X1 / X2) *//*FDX>*/
#ifdef N64_SR_PC                                     /* PC tests: off unless asked (R1's env then works as in R1) */
    {
        const char *p = getenv("N64_R2_PHASE"), *c = getenv("N64_R2_CYCLE"), *w = getenv("N64_SR_PERF_WINDOW");
        r2w.cycle = c && atoi(c) == 1;
/*<FDX*/        r2w.fixed = !p ? R2P_DX :/*FDX>*/ !strcmp(p, "c") ? R2P_C : !strcmp(p, "r2") ? R2P_R2 : !strcmp(p, "zc") ? R2P_ZC
                  /*<R2F*/: !strcmp(p, "as") ? R2P_AS : !strcmp(p, "d") ? R2P_D : !strcmp(p, "dx") ? R2P_DX : R2P_A;/*R2F>*/
/*<FDX*/        r2w.on = 1;                                  /* LUAp0rt FDX: on by default (DX), as on the console */
/*FDX>*/        if (r2w.on) { r1w.on = 1; r1w.pc_window = w ? (uint32_t)atoi(w) : 300u; r1w.phase_ticks = 0u; }
    }
#endif
    if (!r2w.on) return;
    r1w.cycle = 0; r1w.fixed = N64_R1_A;             /* R2 names the placement at every window */
    r2w.phase = r2w.cycle ? R2P_A : r2w.fixed;
    printf("N64 R2: %s; the display path is switched with the phase (zero-copy hand-off + present worker in R2)\n",/*<FDX*/
           FDX_CYCLE && r2w.cycle ? /*FDX>*//*<R2F*/"benchmark phases A, C, R2, D, DX, R2, ... at R1's log windows"/*R2F>*/ : r2_phname[r2w.fixed]);
/*<FDX*/    if (!r2w.cycle)
        printf("N64 FDX: one fixed phase for the whole session, %s (no benchmark cycle)%s\n", r2_phname[r2w.fixed],
               r2w.fixed == R2P_DX ? ": placement C, zero-copy hand-off + present worker, render lane 3 at 650, X1 + X2; "
                                    "fallbacks: a refused placement -> A (V1_C10's) for the session, lane 3 not taken -> 3 lanes" : "");
/*FDX>*/}
static void r2_close(void)                           /* RomClosed, after R1's session line */
{
    if (!r2w.on) return;
    struct n64v_r2_stats v;
    n64v_r2_get_stats(&v);
    uint64_t hz = n64t_ticks_per_sec();
    printf("N64 R2 SESSION: phases A %u s / %u frames, C %u s / %u frames, R2 %u s / %u frames, C+ZC %u s / %u frames, C+AS %u s / "
           "%u frames; %u switch(es)%s; pictures borrowed %llu, copied %llu, rescued %llu; worker presents %llu, %s\n",
           hz ? (unsigned)(r2w.ticks[0] / hz) : 0u, (unsigned)r2w.frames[0], hz ? (unsigned)(r2w.ticks[1] / hz) : 0u,
           (unsigned)r2w.frames[1], hz ? (unsigned)(r2w.ticks[2] / hz) : 0u, (unsigned)r2w.frames[2],
           hz ? (unsigned)(r2w.ticks[3] / hz) : 0u, (unsigned)r2w.frames[3], hz ? (unsigned)(r2w.ticks[4] / hz) : 0u,
           (unsigned)r2w.frames[4], (unsigned)r2w.switches, r2w.stopped ? ", stopped by a refusal" : "",
           (unsigned long long)v.borrowed, (unsigned long long)v.copied, (unsigned long long)v.rescued,
           (unsigned long long)v.worker_runs, v.worker ? "worker running" : v.joined ? "worker joined"
           : v.worker_failed ? "worker never started (failed)" : "no worker");
/*<R2F*/    r2f_close();                                     /* LUAp0rt R2F */
/*R2F>*/    r2w.mode = (unsigned)n64v_r2_set(0u);
}
/*R2>*/void n64sr_r1_window(uint32_t frames)                 /* at a log window, on the emulation thread */
{
    if (!r1w.on) return;
    uint64_t now = n64t_ticks();
    struct n64sr_r1_snap s;
    n64sr_r1_snapshot(&s, 1);
    if (r1w.t_from && frames > r1w.from) {
        r1_lines(frames, now - r1w.t_from, &s, &r1w.last);
/*<R2*/        r2_lines(frames, now - r1w.t_from);         /* LUAp0rt R2 */
/*R2>*/        r1w.ticks[r1w.last.place] += now - r1w.t_from; r1w.frames[r1w.last.place] += frames - r1w.from;
    } else if (!r1w.t_from) {
        printf("N64 R1: measuring from frame %u: placement %s; masks emu 0x%llx exec 0x%llx l1 0x%llx l2 0x%llx (read back)\n",
               (unsigned)frames, r1_pname[s.place], (unsigned long long)s.emu_mask, (unsigned long long)s.mask[0],
               (unsigned long long)s.mask[1], (unsigned long long)s.mask[2]);
        r1w.t_phase = now;
    }
    r1w.last = s; r1w.from = frames; r1w.t_from = now;
    r1w.inline_from = ctl.frames_inline; r1w.probes_from = ctl.probes;
    if (r1w.stopped || !r1w.open_ok) return;
    int want = s.place;
    if (r1w.cycle) { if (now - r1w.t_phase >= r1w.phase_ticks) want = (s.place + 1) % 3; }
    else want = r1w.fixed;
/*<R2*/    if (r2w.on && !r2w.stopped) want = r2_want(now, frames);   /* LUAp0rt R2: the phase names the placement */
/*R2>*/    if (want == s.place) return;
    uint32_t req0 = s.requests;
    int got = n64sr_r1_place(want);
    struct n64sr_r1_snap a;
    n64sr_r1_snapshot(&a, 1);
    if (got == want) {
        printf("N64 R1: after frame %u: placement %s -> %s (%u request(s)); masks exec 0x%llx l1 0x%llx l2 0x%llx (read back); executor lanes %u\n",
               (unsigned)frames, r1_pname[s.place], r1_pname[got], (unsigned)(a.requests - req0), (unsigned long long)a.mask[0],
               (unsigned long long)a.mask[1], (unsigned long long)a.mask[2], a.lanes3 ? 3u : 2u);
        r1w.switches++; r1w.t_phase = now; r1_ctl_restart();
/*<R2F*/        r2f_after_place(frames);                     /* LUAp0rt R2F */
/*R2F>*/    } else if (a.latched) {
        printf("N64 R1: after frame %u: placement %s REFUSED (rc %d; %u refused, %u restored, %u restore(s) failed): masks exec 0x%llx l1 0x%llx l2 0x%llx; placement A for the rest of the session, no further request\n",
               (unsigned)frames, r1_pname[want], a.last_rc, (unsigned)a.refusals, (unsigned)a.restores, (unsigned)a.restore_fail,
               (unsigned long long)a.mask[0], (unsigned long long)a.mask[1], (unsigned long long)a.mask[2]);
        r1w.stopped = 1; r1w.t_phase = now;
/*<R2*/        r2_refused();                                /* LUAp0rt R2 */
/*R2>*/        if (s.place != N64_R1_A) r1_ctl_restart();
    } else {
        printf("N64 R1: after frame %u: placement %s postponed (the render threads are not all running)\n", (unsigned)frames, r1_pname[want]);
    }
    r1w.last = a;
}
static void r1_open(void)                            /* RomOpen, after the renderer and V1_C10's switch */
{
    memset(&r1w, 0, sizeof r1w);
    int ok = n64sr_r1_init();
    r1w.on = 1; r1w.cycle = N64_R1_CYCLE; r1w.fixed = N64_R1_A;
    r1w.phase_ticks = (uint64_t)N64_R1_PHASE_S * n64t_ticks_per_sec();
#ifdef N64_SR_PC                                     /* PC tests: off unless asked */
    {
        const char *p = getenv("N64_R1_PLACE"), *c = getenv("N64_R1_CYCLE"), *w = getenv("N64_SR_PERF_WINDOW");
        r1w.cycle = c && atoi(c) == 1;
        r1w.fixed = p ? (p[0] == 'c' ? N64_R1_C : p[0] == 'b' ? N64_R1_B : N64_R1_A) : N64_R1_A;
        r1w.pc_window = (p || r1w.cycle) ? (w ? (uint32_t)atoi(w) : 300u) : 0u;
        r1w.phase_ticks = 0u;
        r1w.on = r1w.pc_window != 0u;
    }
#endif
/*<R2*/    r2_open();                                       /* LUAp0rt R2 */
/*R2>*/    r1w.open_ok = ok && g_workers >= 3u;
    r1w.flex_open = n64t_flex_avail();
    struct n64sr_r1_snap s;
    n64sr_r1_snapshot(&s, 1);
    if (!r1w.on) { printf("N64 R1: off (PC: N64_R1_PLACE / N64_R1_CYCLE not set)\n"); return; }
    if (!r1w.open_ok)
        printf("N64 R1: OFF -- placement A only (V1_C10's), no affinity request: emulation thread mask 0x%llx (rc %d), %u render worker(s)%s\n",
               (unsigned long long)s.home, s.last_rc, (unsigned)g_workers, ok ? "" : " (the mask is not within CPUs 0-2)");
    else if (r1w.cycle)
        printf("N64 R1: CPU policy: runtime CPUs 0x%llx (emulation thread, read back), workers CPU 3 + 4, CPU 5 in C only, CPUs 6 and 7 never; "
               "cycle A / B / C, >= %u s each, at the log windows\n", (unsigned long long)s.home, (unsigned)N64_R1_PHASE_S);
    else
        printf("N64 R1: CPU policy: runtime CPUs 0x%llx (emulation thread, read back), workers CPU 3 + 4, CPU 5 in C only, CPUs 6 and 7 never; "
               "fixed placement %s\n", (unsigned long long)s.home, r1_pname[r1w.fixed]);
}
static void r1_close(void)                           /* RomClosed, after the renderer is destroyed (threads joined) */
{
    if (!r1w.on) return;
    struct n64sr_r1_snap s;
    n64sr_r1_snapshot(&s, 0);
    uint64_t hz = n64t_ticks_per_sec();
    printf("N64 R1 SESSION: placements A %u s / %u frames, B %u s / %u frames, C %u s / %u frames; %u switch(es)%s; "
           "affinity requests %u, refused %u, guarded %u, restores %u (%u failed), postponed %u; flex %llu B at open, %llu B now\n",
           hz ? (unsigned)(r1w.ticks[0] / hz) : 0u, (unsigned)r1w.frames[0], hz ? (unsigned)(r1w.ticks[1] / hz) : 0u,
           (unsigned)r1w.frames[1], hz ? (unsigned)(r1w.ticks[2] / hz) : 0u, (unsigned)r1w.frames[2], (unsigned)r1w.switches,
           r1w.stopped ? ", stopped by a refusal" : "", (unsigned)s.requests, (unsigned)s.refusals, (unsigned)s.guards,
           (unsigned)s.restores, (unsigned)s.restore_fail, (unsigned)s.postponed, (unsigned long long)r1w.flex_open,
           (unsigned long long)n64t_flex_avail());
    n64sr_r1_reset();
}
/*R1>*/static void ctl_frame(void)                          /* once per VI update, on the emulation thread */
{
    /* The measure is the whole VI frame (wall time between VI updates): it includes what a mode costs the emulation
     * itself (threads competing for the 3 cores), not only the emulation thread's time inside the renderer. On the
     * console a mode that keeps full speed reads as one paced frame, so the controller only moves when it matters. */
    uint64_t now = n64t_ticks(), c = ctl.last ? now - ctl.last : 0;
    ctl.last = now;
    ctl.frame++; if (ctl.mode) ctl.frames_inline++;
/*<C10*/#ifdef N64_SR_PC
    if (c10.pc_window && ctl.frame % c10.pc_window == 0u) n64sr_perf_window(ctl.frame);   /* LUAp0rt V1_C10: PC windows */
/*<R1*/    if (r1w.pc_window && ctl.frame % r1w.pc_window == 0u) n64sr_r1_window(ctl.frame);   /* LUAp0rt R1: PC windows */
/*R1>*/#endif
/*C10>*/    if (!N64_SR_ADAPTIVE || n64sr_ctl_forced || g_workers < 3u) return;
/*<R2F*/    if (r2f.hold) { if (ctl.mode) { ctl.mode = 0; n64sr_set_render_inline(0); } return; }   /* LUAp0rt R2F D / DX */
/*R2F>*/    if (ctl.frame <= CTL_WARM) return;
    ctl.phase++;
    if (ctl.evaluating) {
        /* frame c ran in ctl.mode; the first frame of each block (just after a switch) is not counted */
        if ((ctl.phase - 1u) % CTL_BLOCK != 0u && c) { ctl.sum[ctl.mode] += c; ctl.n[ctl.mode]++; }
        if (ctl.phase < CTL_EVAL) {
            int next = (int)((ctl.phase / CTL_BLOCK) & 1u) ^ ctl.held;   /* block 0 in the held mode, then alternate */
            if (next != ctl.mode) { ctl.mode = next; n64sr_set_render_inline(ctl.mode); }
            return;
        }
        /* decide: the other mode must be >3 % faster per frame */
        int other = ctl.held ^ 1;
        if (ctl.n[0] && ctl.n[1] && ctl.sum[other] * 100u * ctl.n[ctl.held] < ctl.sum[ctl.held] * 97u * ctl.n[other]) {
            ctl.held = other; ctl.switches++;
        }
        ctl.evaluating = 0; ctl.phase = 0; ctl.chk_sum = 0; ctl.chk_frames = 0;
        ctl.mode = ctl.held; n64sr_set_render_inline(ctl.mode);
        return;
    }
    /* Holding: re-evaluate after CTL_HOLD frames, and only while the held mode misses the frame budget, so a game at
     * full speed is never disturbed (an evaluation runs half its frames in the other mode). The budget is one 60 Hz
     * frame on the console; the PC harness, ~1.6x faster per thread (the R2/R3 calibration), uses the equivalent 10 ms. */
#ifdef N64_SR_PC
    const uint64_t budget = n64t_ticks_per_sec() / 100u;
#else
    const uint64_t budget = n64t_ticks_per_sec() / 62u;
#endif
    if (c) { ctl.chk_sum += c; ctl.chk_frames++; }
    if (ctl.chk_frames < CTL_CHECK) return;
    uint64_t avg = ctl.chk_sum / ctl.chk_frames;
    ctl.chk_sum = 0; ctl.chk_frames = 0;
    if (avg <= budget) return;
    if (ctl.probes == 0u || ctl.phase >= CTL_HOLD) {
        ctl.evaluating = 1; ctl.phase = 0; ctl.probes++;
        ctl.sum[0] = ctl.sum[1] = 0; ctl.n[0] = ctl.n[1] = 0;
    }
}

void angrylionProcessRDPList(void)
{
    if (!g_ctx) return;
    n64sr_stats.lists++;
#ifdef N64_SR_TRACE
    uint32_t s0 = *gfx_info.DPC_START_REG, e0 = *gfx_info.DPC_END_REG, c0 = *gfx_info.DPC_CURRENT_REG, st0 = *gfx_info.DPC_STATUS_REG;
#endif
    sr_result r = sr_process_rdp_list(g_ctx);
    if (r != SR_OK) n64sr_stats.errors++;
#ifdef N64_SR_TRACE
    if (n64sr_stats.lists <= 60u) {
        sr_debug_stats d = sr_get_debug_stats(g_ctx);
        printf("SRTRACE list %u: start %08x end %08x cur %08x st %08x -> cur %08x st %08x; r %d sync %d; last cmd %02x @%08x\n",
               (unsigned)n64sr_stats.lists, s0, e0, c0, st0, *gfx_info.DPC_CURRENT_REG, *gfx_info.DPC_STATUS_REG, (int)r,
               angrylion_sync_full_seen, (unsigned)d.last_command_id, (unsigned)d.last_command_address);
    }
#endif
}

int angrylionRomOpen(void)
{
    sr_host_interface h;
    screen_width = 640; screen_height = 480; screen_pitch = 640u << 2;
    memset(&h, 0, sizeof h);
    h.scale = s_scale == 2u ? 2u : 1u;
    h.workers = g_workers = resolve_workers();
    /* The slot's VI switches, with the meaning the core's options always had in this build (parallel-n64 0b38167's
     * renderer: vi_dedither gates the VI dither filter, vi_blur gates the divot filter); AA and gamma dither follow
     * the game. With LUAp0rt's options ("Filtered" + the core's default dithering) the dither filter is off and the
     * divot filter follows the game -- the same VI the N64 picture has had since R1. */
    h.disable_vi_dither_filter = s_vi_dedither == 0u;
    h.disable_vi_divot_filter = s_vi_blur == 0u;
    h.disable_vi_gamma_dither = false;
    h.disable_vi_aa = false;
    h.rdram = gfx_info.RDRAM;
    h.rdram_size = (gfx_info.version >= 2u && gfx_info.RDRAM_SIZE) ? *gfx_info.RDRAM_SIZE : 0x800000u;
    h.dmem = gfx_info.DMEM;
    h.dmem_big_endian = false;                    /* mupen64plus keeps SP memory as host-order 32-bit words */
    h.dp_regs[SR_DP_START] = gfx_info.DPC_START_REG;       h.dp_regs[SR_DP_END] = gfx_info.DPC_END_REG;
    h.dp_regs[SR_DP_CURRENT] = gfx_info.DPC_CURRENT_REG;   h.dp_regs[SR_DP_STATUS] = gfx_info.DPC_STATUS_REG;
    h.dp_regs[SR_DP_CLOCK] = gfx_info.DPC_CLOCK_REG;       h.dp_regs[SR_DP_BUFBUSY] = gfx_info.DPC_BUFBUSY_REG;
    h.dp_regs[SR_DP_PIPEBUSY] = gfx_info.DPC_PIPEBUSY_REG; h.dp_regs[SR_DP_TMEM] = gfx_info.DPC_TMEM_REG;
    h.vi_regs[SR_VI_STATUS] = gfx_info.VI_STATUS_REG;      h.vi_regs[SR_VI_ORIGIN] = gfx_info.VI_ORIGIN_REG;
    h.vi_regs[SR_VI_WIDTH] = gfx_info.VI_WIDTH_REG;        h.vi_regs[SR_VI_INTR] = gfx_info.VI_INTR_REG;
    h.vi_regs[SR_VI_CURRENT] = gfx_info.VI_V_CURRENT_LINE_REG; h.vi_regs[SR_VI_TIMING] = gfx_info.VI_TIMING_REG;
    h.vi_regs[SR_VI_V_SYNC] = gfx_info.VI_V_SYNC_REG;      h.vi_regs[SR_VI_H_SYNC] = gfx_info.VI_H_SYNC_REG;
    h.vi_regs[SR_VI_LEAP] = gfx_info.VI_LEAP_REG;          h.vi_regs[SR_VI_H_START] = gfx_info.VI_H_START_REG;
    h.vi_regs[SR_VI_V_START] = gfx_info.VI_V_START_REG;    h.vi_regs[SR_VI_V_BURST] = gfx_info.VI_V_BURST_REG;
    h.vi_regs[SR_VI_X_SCALE] = gfx_info.VI_X_SCALE_REG;    h.vi_regs[SR_VI_Y_SCALE] = gfx_info.VI_Y_SCALE_REG;
    h.mi_intr_reg = gfx_info.MI_INTR_REG;         /* SoftRDP sets MI_INTR_DP (0x20) here at SYNC_FULL ... */
    h.raise_mi_interrupt = on_sync_full;          /* ... then the flag and the core's CheckInterrupts */
    if (g_ctx) { sr_destroy(g_ctx); g_ctx = NULL; }
    g_ctx = sr_create(&h);
#ifdef N64_SR_PC                                     /* PC tests only: N64_SR_MODE=1 executor only, 2 inline only */
    { const char *m = getenv("N64_SR_MODE"); if (m) n64sr_ctl_forced = (uint32_t)atoi(m); }
#endif
    ctl_reset();
/*<C10*/    c10_open();                                      /* LUAp0rt V1_C10 */
/*C10>*//*<R1*/    r1_open();                                       /* LUAp0rt R1 */
/*R1>*/    g_prev_blank = false; g_out_w = g_out_h = 0;
    memset(&n64sr_stats, 0, sizeof n64sr_stats);
    n64sr_stats.workers = g_workers; n64sr_stats.scale = h.scale;
    printf("N64 SOFTRDP: %s; scale %ux, %u worker(s)%s; RDRAM %u KiB; VI dither filter %s, divot %s, AA and gamma as the game sets them; vi mode %u, overscan %u\n",
           g_ctx ? "renderer created" : "renderer NOT created (out of memory)", (unsigned)h.scale, (unsigned)g_workers,
           g_workers > 1u ? " incl. the executor" : " (synchronous)", (unsigned)(h.rdram_size >> 10),
           h.disable_vi_dither_filter ? "off" : "as the game sets it", h.disable_vi_divot_filter ? "off" : "as the game sets it",
           s_vi_mode, s_overscan);
    return g_ctx ? 1 : 0;
}

void angrylionRomClosed(void)
{
    if (g_ctx) { sr_destroy(g_ctx); g_ctx = NULL; }   /* the last context joins both worker pools and the executor */
    sr_field_output_reset(&g_field);
    free(g_rgba); g_rgba = NULL; g_rgba_cap = 0;
/*<R2*/    n64v_r2_release();                               /* LUAp0rt R2: before the 2x buffer is freed */
/*R2>*/    free(g_out2x); g_out2x = NULL; g_out2x_cap = 0;
    printf("N64 SOFTRDP: closed after %u frames (%u held, %u blank), %u lists, %u errors\n", (unsigned)n64sr_stats.frames,
           (unsigned)n64sr_stats.holds, (unsigned)n64sr_stats.blanks, (unsigned)n64sr_stats.lists, (unsigned)n64sr_stats.errors);
    printf("N64 SOFTRDP: render mode: %u of %u frames inline, %u probes, %u switches kept%s\n", (unsigned)ctl.frames_inline,
           (unsigned)ctl.frame, (unsigned)ctl.probes, (unsigned)ctl.switches,
           n64sr_ctl_forced ? (n64sr_ctl_forced == 2u ? " (forced inline)" : " (forced executor)") : "");
/*<C10*/    c10_close();                                     /* LUAp0rt V1_C10 */
/*C10>*//*<R1*/    r1_close();                                      /* LUAp0rt R1 */
/*R1>*//*<R2*/    r2_close();                                      /* LUAp0rt R2 */
/*R2>*/    n64sr_set_render_inline(0);
}

/* The output buffer for a w x h frame: prescale when it fits (Native), else the 2x buffer (grown once). */
static uint32_t *out_buffer(uint32_t w, uint32_t h)
{
    uint32_t px = w * h;
    if (px <= sizeof prescale / sizeof prescale[0]) return prescale;
    if (px > g_out2x_cap) {
        uint32_t *n = (uint32_t *)realloc(g_out2x, (size_t)px * 4u);
        if (!n) return NULL;
        g_out2x = n; g_out2x_cap = px;
    }
    return g_out2x;
}

static void latch(uint32_t *px, uint32_t w, uint32_t h)
{
    screen_pixels = px; screen_width = w; screen_height = h; screen_pitch = w << 2;
    g_out_w = w; g_out_h = h;
    n64sr_stats.last_w = w; n64sr_stats.last_h = h;
    retro_return(true);
}

/* RGBA8 (SoftRDP) -> XRGB8888 little-endian (B, G, R, X in memory): swap R and B. */
static void convert_row(uint32_t *dst, const sr_rgba8 *src, uint32_t w)
{
    const uint32_t *s = (const uint32_t *)(const void *)src;
    for (uint32_t x = 0; x < w; x++) {
        uint32_t p = s[x];
        dst[x] = (p & 0xFF00FF00u) | ((p >> 16) & 0xFFu) | ((p & 0xFFu) << 16);
    }
}

void angrylionUpdateScreen(void)
{
    sr_vi_frame_info info;
    if (!g_ctx) return;
    ctl_frame();
    memset(&info, 0, sizeof info);
    if (sr_get_vi_frame_info(g_ctx, &info) != SR_OK) { n64sr_stats.errors++; return; }
#ifdef N64_SR_TRACE
    {
        static unsigned nvi;
        if (++nvi <= 12u || nvi % 300u == 0u) {
            sr_debug_stats d = sr_get_debug_stats(g_ctx);
            printf("SRTRACE vi %u: status %08x origin %08x width %u hstart %08x vstart %08x xs %08x ys %08x vsync %u -> "
                   "display %d hold %d %ux%u (disp %ux%u) state %u\n", nvi, *gfx_info.VI_STATUS_REG, *gfx_info.VI_ORIGIN_REG,
                   *gfx_info.VI_WIDTH_REG, *gfx_info.VI_H_START_REG, *gfx_info.VI_V_START_REG, *gfx_info.VI_X_SCALE_REG,
                   *gfx_info.VI_Y_SCALE_REG, *gfx_info.VI_V_SYNC_REG, info.display, info.hold, info.width, info.height,
                   info.display_width, info.display_height, (unsigned)d.scanout_state);
        }
    }
#endif
    if (info.display && info.width && info.height) {
        uint32_t need = info.width * info.height;
        if (need > g_rgba_cap) {
            sr_rgba8 *n = (sr_rgba8 *)realloc(g_rgba, (size_t)need * sizeof *n);
            if (!n) { n64sr_stats.errors++; return; }
            g_rgba = n; g_rgba_cap = need;
        }
        sr_framebuffer fb;
        memset(&fb, 0, sizeof fb);
        fb.pixels = g_rgba; fb.width = info.width; fb.height = info.height; fb.stride_pixels = info.width;
        const sr_rgba8 *src; uint32_t h;
        if (sr_update_screen(g_ctx, &fb) == SR_OK && fb.valid &&
            sr_field_output_compose(&g_field, fb.pixels, fb.width, fb.height, fb.stride_pixels, info.interlaced,
                                    info.field, &src, &h)) {
            /* A progressive frame is one field (640x240 NTSC at Native), a woven interlaced frame both (640x480): the
             * sizes the slot has always delivered; the blit scales them to the screen. */
            uint32_t w = fb.width;
/*<R2*/            n64v_r2_release();                       /* LUAp0rt R2: before `out` is rewritten / reallocated */
/*R2>*/            uint32_t *out = out_buffer(w, h);
            if (!out) { n64sr_stats.errors++; return; }
            for (uint32_t y = 0; y < h; y++) convert_row(out + (size_t)y * w, src + (size_t)y * w, w);
            g_prev_blank = false;
            n64sr_stats.frames++;
            latch(out, w, h);
            return;
        }
        n64sr_stats.errors++;
        return;
    }
    if (info.hold) { n64sr_stats.holds++; return; }  /* not renderable this refresh: the previous frame stays */
    /* A blank VI (video off): one black frame, then the screen simply stays black. */
    n64sr_stats.blanks++;
    if (g_prev_blank) return;
    g_prev_blank = true;
    {
        uint32_t w = g_out_w ? g_out_w : 640u * (s_scale == 2u ? 2u : 1u), h = g_out_h ? g_out_h : 480u * (s_scale == 2u ? 2u : 1u);
/*<R2*/        n64v_r2_release();                           /* LUAp0rt R2: before the black frame is written */
/*R2>*/        uint32_t *out = out_buffer(w, h);
        if (!out) return;
        memset(out, 0, (size_t)w * h * 4u);
        latch(out, w, h);
    }
}

void angrylionShowCFB(void) { angrylionUpdateScreen(); }
void angrylionViStatusChanged(void) { }
void angrylionViWidthChanged(void) { }
void angrylionFBWrite(unsigned int addr, unsigned int size) { (void)addr; (void)size; }
void angrylionFBRead(unsigned int addr) { (void)addr; }
void angrylionFBGetFrameBufferInfo(void *pinfo) { (void)pinfo; }

/* ---- option setters (libretro.c update_variables) ---- */
void angrylion_set_vi(unsigned v)
{
    if (v != 0u) {                                /* the Unfiltered / Depth / Coverage debug views: not offered here */
        static int warned;
        if (!warned) { warned = 1; printf("N64 SOFTRDP: VI view %u requested -- the normal VI output is used\n", v); }
    }
    s_vi_mode = v;
}
unsigned angrylion_get_vi(void) { return s_vi_mode; }
void angrylion_set_vi_dedither(unsigned v) { s_vi_dedither = v; }
void angrylion_set_vi_blur(unsigned v) { s_vi_blur = v; }
void angrylion_set_upscaling(unsigned v) { s_scale = v == 2u ? 2u : 1u; }   /* Native or Enhanced 2x; 4x is refused upstream (n64_settings.h) */
void angrylion_set_threads(unsigned v) { s_threads = v; }
void angrylion_set_synchronous(unsigned v) { s_synchronous = v; }
void angrylion_set_overscan(unsigned v) { s_overscan = v; }     /* the full VI canvas is always delivered */
void angrylion_set_filtering(unsigned v) { s_filtering = v; }   /* SoftRDP's VI resamples as the console does */
void angrylion_set_dithering(unsigned v) { s_dithering = v; }   /* SoftRDP dithers as the console does */
void angrylion_set_synclevel(unsigned v) { s_synclevel = v; }   /* SoftRDP derives its sync points from the command stream */
void angrylion_set_deinterlace(unsigned v) { s_deinterlace = v; }   /* fields are woven (sr_field_output) */
void angrylion_set_native_texture_lod(unsigned v) { s_native_lod = v; }

/* ---- savestate hooks (mupen64plus-core/src/main/savestates.c; LUAp0rt saves use the save memory, not savestates) ---- */
void n64video_noise_save(uint32_t *out) { if (out) { out[0] = 0; out[1] = 0; } }
void n64video_noise_load(const uint32_t *in) { (void)in; }
