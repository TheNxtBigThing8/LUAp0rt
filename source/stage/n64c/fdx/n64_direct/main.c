/* LUAp0rt N64 consumer, DIRECT-LAUNCH (EXPERIMENTAL, Claude 2026-11-27; not part of any adopted build).
 * R4 (2026-11-27, after R3 Session G 40/0, the hardware-validated checkpoint): per-launch graphics settings from the
 * request's req_flags (n64_settings.h): internal resolution Native (default) or genuine Enhanced 2x (angrylion
 * rasterises at twice the resolution, "parallel-n64-upscaling" answered before load), and integer scaling on (default:
 * R3's picture) or off (fit) in the write-only blit, which now takes 2x frames (1280 wide); the staging buffer holds
 * a 1280x960 picture. The save id goes to the frontend in the launch block (lpl_handoff.h, offset 0x340) for the
 * universal USB backup. Everything else is R3.
 * R3 (2026-11-27, after R2 Session G): the PS5 timing record showed the frame loop waiting, not emulating -- on the
 * audio port (sceAudioOutOutput per grain) and on every vblank (plat_video_present). Now grains go through a bounded
 * ring to an output worker thread (n64_aq.c) whose port waits pace the game at the audio clock, and pictures are
 * presented by n64_vsched.c (a flip only once the previous one is done; never a wait in the frame; a self-test first,
 * else R2's blocking present). The renderer pool starts once and is joined once (n64_par.c), worker stacks come from
 * the N64 heap, the lanes line is printed after the first frame (R2's came before the renderer started), and the
 * log carries a PACING line (VI rate, the game's own drawn frames, flips, audio health) and flexible-memory checkpoints.
 * R2 (2026-11-27, after R1 Session G): the renderer on N64_RDP_LANES lanes (n64_par.c's worker pool on libkernel
 * threads, n64_thr.c; one lane -- R1's synchronous renderer -- if the threads cannot start), the r4300 accessors
 * inlined (E9), the per-worker RDP states on the heap (E10), a blit that expands each line once (n64_blit.c), and a
 * timing record (n64_prof.c) printed with every speed line: where each frame's time goes, measured on the PS5.
 * R1 (2026-11-27, after Session G): the image's own heap (n64_heap.c: freed blocks are reused; the shim's arena hands
 * it one region), the ROM buffer freed once the core has copied it, the DualSense mapping shared with the PC harness
 * and a record of what the core read (n64_input.h), integer-only log formatting (the runtime printf has no %f).
 *
 * The fourth consumer on the LUAp0rt runtime, built the way the hardware-tested PS1 consumer is built
 * (experimental/psx2x_console/psx_direct/main.c): the launch block (ext->dbg[0], native/include/luaport_launch.h)
 * carries the ROM path, this image plays it and returns.
 *   runtime (reused, unchanged): boot.inc, fault.inc, shim.c, gfx.c, savedata.c, platform.c, runtime_patch/audio.c
 *   core                       : parallel-n64 (libretro/parallel-n64 0b38167), staged by tools/n64_patch.py, LLE profile
 *                                (cached interpreter, cxd4 RSP, angrylion RDP synchronous; n64_cut*.c)
 *   new here                   : this file, n64_glue.c (the libretro frontend), n64_blit.c (write-only XRGB8888
 *                                presentation), n64_audio.c (48 kHz grains), n64_saves.c (per-game .srm),
 *                                n64_dmem.c (the core's heap in DIRECT memory), n64_libc.c
 * Memory: the core's static state (~29 MB .bss) is the boot RW region (flexible memory, like PS1's 29 MB); the ROM,
 * RDRAM and every core allocation come from one direct-memory block (N64_ARENA_BYTES), released at exit.
 * Return codes: -10xx (GBA -6xx, SNES -7xx, frontend -8xx, PS1 -9xx); N64_EXIT (-1010) is the clean exit after the
 * four-shoulder hold. GPL-2.0-or-later. */
#include "core.h"
#include "shim.h"
#include "platform.h"
#include "gfx.h"
#include "audio.h"
#include "savedata.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "boot.inc"
#include "fault.inc"

#include "luaport_launch.h"
#include "luaport_audio_ext.h"
#include "n64_glue.h"
#include "n64_dmem.h"
#include "n64_saves.h"
#include "n64_heap.h"
#include "n64_input.h"
#include "n64_thr.h"
#include "n64_prof.h"
#include "n64_aq.h"
#include "n64_vsched.h"
/*<R2*/#include "n64_r2.h"                                /* LUAp0rt R2 */
/*R2>*/#include "n64_settings.h"
#include "lpl_handoff.h"

#ifndef N64_RDP_LANES
#define N64_RDP_LANES "4"                        /* renderer lanes asked of the core (n64_par.c caps them) */
#endif
int n64t_init(void *G, void *D);
#ifndef N64_AQ_GRAINS
#define N64_AQ_GRAINS 12u                       /* audio ring: 12 grains = 3,072 frames = 64 ms at 48 kHz */
#endif
#define N64_STAGE_BYTES (1280u * 960u * 4u)       /* R4: the presentation staging buffer -- a 2x picture of a 480-line mode
                                                     (R3: 1024 x 576; a larger picture is not staged, see n64_vsched.c) */
void n64_blit_set_intscale(int on);
static struct n64_gfx gfx;                        /* R4: the launch's graphics settings (n64_settings.h) */
int  n64v_console_init(void *G, void *D, u64 video_handle, const struct n64v_ops **ops_out);
void n64_audio_set_sink(int (*s)(const int16_t *grain));
static int vsched;                                /* 1 = scheduled presentation (n64_vsched.c); 0 = R2's blocking present */
static uint64_t flex_before;

_Static_assert(PAD_CROSS == N64I_CROSS && PAD_SQUARE == N64I_SQUARE && PAD_CIRCLE == N64I_CIRCLE && PAD_TRIANGLE == N64I_TRIANGLE &&
               PAD_OPTIONS == N64I_OPTIONS && PAD_UP == N64I_UP && PAD_DOWN == N64I_DOWN && PAD_LEFT == N64I_LEFT &&
               PAD_RIGHT == N64I_RIGHT && PAD_L1 == N64I_L1 && PAD_R1 == N64I_R1 && PAD_L2 == N64I_L2 && PAD_R2 == N64I_R2 &&
               PAD_L3 == N64I_L3 && PAD_R3 == N64I_R3, "n64_input.h must use runtime/platform.h's DualSense bits");
void *rt_bump_malloc(size_t n);                      /* the shim's arena allocator, renamed for this image (Makefile) */
#define N64_HEAP_RESERVE    (256u << 10)             /* arena left to the shim after the R1 heap takes its region */

#define LPL_SYS_N64         3u                       /* the bundle's consumer index for N64 (mkbundle_n64.py) */
#define N64_RQ_DIRECT       0x2u                     /* req_flags: written by the DIRECT launcher -- no frontend follows */
#define N64_ARENA_BYTES     (256ull << 20)           /* direct memory: ROM (<= 64 MB) + the core's copy + RDRAM + heap */
#define N64_ROM_MAX         (64u << 20)
#define N64_EXIT_HOLD       15u                      /* the four-shoulder hold, as GBA, SNES and PS1 */
#define N64_SETTLE_FRAMES   300u                     /* persist a changed save once it has been unchanged this long */
#define N64_PLAY_MAX_ITERS  (240u * 60u * 60u)       /* 4 h watchdog */

#define N64_OK             0
#define N64_NO_MMAP     -1001
#define N64_BOOT_FAILED -1002
#define N64_NO_DMEM     -1003
#define N64_NO_VIDEO    -1008
#define N64_EXIT        -1010
#define N64_CORE_INIT   -1012
#define N64_ROM_READ    -1014
#define N64_ROM_FAIL    -1016
#define N64_SAVE_FAIL   -1018
#define N64_WATCHDOG    -1022

void   n64_blit(u32 *fb, const void *src, unsigned w, unsigned h, size_t pitch);
void   n64_audio_begin(int port_up);
size_t n64_audio_push(const s16 *s, size_t frames, double rate);
void   n64_audio_stats(unsigned long long *in, unsigned long long *out, unsigned long long *g);
void   n64_libc_set_clock(unsigned long long (*us)(void));

static struct lpl_block *n64_lpl;
static u32 *fb[2];
static u32 active, drew, frames_video;
static struct plat_pad_state pad;
static int pad_ok;
static u32 in_or, cur_frame;
static struct n64i_pad ipad;
static struct n64i_seen iseen;

/* ------------------------------------------------------------------------------------------- the libretro host */
static void host_video(const void *d, unsigned w, unsigned h, size_t pitch)
{
    if (!d) return;                                   /* duplicate frame: keep the picture on screen */
    {
        uint64_t m0, t0 = n64prof_enter(&m0);
        if (vsched) n64v_frame(d, w, h, pitch);       /* R3: copy only; n64v_present() shows it after the frame */
        else n64_blit(fb[active], d, w, h, pitch);
        n64prof_leave(NP_BLIT, t0, m0);
    }
    drew = 1; frames_video++;
}
static size_t host_audio(const s16 *s, size_t f)
{
    uint64_t m0, t0 = n64prof_enter(&m0);
    size_t r = n64_audio_push(s, f, n64g_sample_rate());
    n64prof_leave(NP_AUDIO, t0, m0);
    return r;
}
static void host_poll(void) {}
/* the mapping and the record of what the core read are n64_input.h's (the PC harness runs the same code) */
static s16 host_input(unsigned port, unsigned device, unsigned index, unsigned id)
{
    return n64i_state(&ipad, pad_ok, &iseen, cur_frame, port, device, index, id);
}
static void host_log(const char *m) { klog(m); }
static unsigned long long clock_us(void) { return plat_time_us(); }

/* ------------------------------------------------------------------------------------------- the timing record */
static uint64_t pf_emu, pf_present, pf_prev[NP_N], pf_prev_emu, pf_prev_present, pf_prev_wall, pf_prev_runs, pf_prev_wait;
static uint64_t pf_prev_busy[N64_AL_MAX_WORKERS];
/* S1 SCHED BEGIN */
static uint64_t pf_prev_lat[N64_AL_MAX_WORKERS];
extern uint32_t n64p_sched_mode;
/* S1 SCHED END */
static u32 pf_prev_frame;
static void prof_start(void)
{
    struct n64p_stats ps; n64p_get_stats(&ps);
    for (unsigned i = 0; i < NP_N; i++) pf_prev[i] = n64prof_acc[i];
    pf_prev_emu = pf_emu; pf_prev_present = pf_present; pf_prev_wall = n64t_ticks();
    pf_prev_runs = ps.runs; pf_prev_wait = ps.caller_wait;
    for (unsigned i = 0; i < N64_AL_MAX_WORKERS; i++) pf_prev_busy[i] = ps.busy[i];
/* S1 SCHED BEGIN */
    for (unsigned i = 0; i < N64_AL_MAX_WORKERS; i++) pf_prev_lat[i] = ps.start_lat[i];
/* S1 SCHED END */
}
static void prof_report(u32 frames)
{
    uint64_t hz = n64t_ticks_per_sec(), now = n64t_ticks(), d[NP_N], timed = 0, emu, pres, wall, cpu, other;
    u32 nf = frames - pf_prev_frame;
    struct n64p_stats ps;
    if (!hz || !nf) return;
    n64p_get_stats(&ps);
    for (unsigned i = 0; i < NP_N; i++) { d[i] = n64prof_acc[i] - pf_prev[i]; timed += d[i]; }
    emu = pf_emu - pf_prev_emu; pres = pf_present - pf_prev_present; wall = now - pf_prev_wall;
    cpu = emu > timed ? emu - timed : 0; other = wall > emu + pres ? wall - emu - pres : 0;
#define USPF(x) ((unsigned long long)((x) * 1000000ull / hz / nf))
    char busy[96]; unsigned bn = 0;                 /* R3: the lane figures in the same printf (one log line) */
    busy[0] = 0;
    for (unsigned i = 0; i < ps.lanes && i < N64_AL_MAX_WORKERS && bn + 24u < sizeof busy; i++)
        bn += (unsigned)snprintf(busy + bn, sizeof busy - bn, " %llu", USPF(ps.busy[i] - pf_prev_busy[i]));
/* S1 SCHED BEGIN */
    if (bn + 20u < sizeof busy) bn += (unsigned)snprintf(busy + bn, sizeof busy - bn, "; lane start lat");
    for (unsigned i = 1; i < ps.lanes && i < N64_AL_MAX_WORKERS && bn + 12u < sizeof busy; i++)
        bn += (unsigned)snprintf(busy + bn, sizeof busy - bn, " %llu", USPF(ps.start_lat[i] - pf_prev_lat[i]));
/* S1 SCHED END */
    printf("N64 PROFILE: frames %u-%u, us per frame: wall %llu = emulation %llu (CPU+core %llu, RSP gfx %llu, RSP audio %llu, RSP other %llu, RDP %llu, VI %llu, blit %llu, audio push %llu) + present %llu + other %llu; RDP lanes %u, batches %llu, caller wait %llu, lane busy%s\n",
           (unsigned)pf_prev_frame + 1u, (unsigned)frames, USPF(wall), USPF(emu), USPF(cpu), USPF(d[NP_RSP_GFX]), USPF(d[NP_RSP_AUD]),
           USPF(d[NP_RSP_OTH]), USPF(d[NP_RDP]), USPF(d[NP_VI]), USPF(d[NP_BLIT]), USPF(d[NP_AUDIO]), USPF(pres), USPF(other),
           (unsigned)ps.lanes, (unsigned long long)(ps.runs - pf_prev_runs), USPF(ps.caller_wait - pf_prev_wait), busy);
#undef USPF
    prof_start(); pf_prev_frame = frames;
}

/* R3: pacing, measured separately -- N64 VI frames emulated per second (the emulation speed), frames the game itself drew
 * (RSP graphics tasks), pictures shown (flips queued and completed), and audio health (grains written to the port per
 * second against the 187.5 a 48 kHz port plays, ring fill, the emulation's waits for room = pacing, the worker's waits
 * for grains = underruns). One printf. */
static uint64_t pc_wall, pc_gfx; static struct n64v_stats pc_v; static struct n64aq_stats pc_a; static u32 pc_frame;
static void pacing_start(u32 frames)
{
    pc_wall = n64t_ticks(); pc_gfx = n64prof_n_gfx; n64v_get_stats(&pc_v); n64aq_get_stats(&pc_a); pc_frame = frames;
    n64v_window_reset(); n64aq_window_reset();
}
static void pacing_report(u32 frames)
{
    uint64_t hz = n64t_ticks_per_sec(), wall = n64t_ticks() - pc_wall;
    struct n64v_stats v; struct n64aq_stats a; u32 nf = frames - pc_frame;
    if (!hz || !wall || !nf) return;
    n64v_get_stats(&v); n64aq_get_stats(&a);
#define PER_S100(x) ((unsigned long long)((x) * 100ull * hz / wall))      /* per second, x100 (two decimals) */
#define MS(x) ((unsigned long long)((x) * 1000ull / hz))
    {
        unsigned long long vi = PER_S100(nf), gf = PER_S100(n64prof_n_gfx - pc_gfx), fl = PER_S100(v.presented - pc_v.presented),
            fd = PER_S100(v.flips_done - pc_v.flips_done), go = PER_S100(a.grains_out - pc_a.grains_out);
        uint64_t fn = a.fill_n - pc_a.fill_n, fs = a.fill_sum - pc_a.fill_sum;
        printf("N64 PACING: frames %u-%u: VI %u.%02u/s, game frames drawn %u.%02u/s; display %s: flips %u.%02u/s queued, %u.%02u/s done, "
               "pictures replaced %llu, waits for a queued flip %llu, longest flip gap %llu ms, gaps over 2 refreshes %llu, stuck %llu; "
               "audio: port %u.%02u grains/s (full speed 187.50), ring fill avg %u.%02u min %u max %u of %u, emulation waits for room %llu (%llu ms), "
               "worker waits for grains %llu (%llu ms)\n",
               (unsigned)pc_frame + 1u, (unsigned)frames, (unsigned)(vi / 100u), (unsigned)(vi % 100u), (unsigned)(gf / 100u), (unsigned)(gf % 100u), vsched ? "scheduled" : "blocking",
               (unsigned)(fl / 100u), (unsigned)(fl % 100u), (unsigned)(fd / 100u), (unsigned)(fd % 100u), (unsigned long long)(v.replaced - pc_v.replaced),
               (unsigned long long)(v.waits_pending - pc_v.waits_pending), MS(v.max_gap), (unsigned long long)(v.gaps_over_2v - pc_v.gaps_over_2v),
               (unsigned long long)(v.stuck - pc_v.stuck), (unsigned)(go / 100u), (unsigned)(go % 100u), fn ? (unsigned)(fs / fn) : 0u,
               fn ? (unsigned)((fs * 100u / fn) % 100u) : 0u, a.fill_min == 0xFFFFFFFFu ? 0u : (unsigned)a.fill_min,
               (unsigned)a.fill_max, (unsigned)a.capacity, (unsigned long long)(a.full_waits - pc_a.full_waits), MS(a.full_ticks - pc_a.full_ticks),
               (unsigned long long)(a.empty_waits - pc_a.empty_waits), MS(a.empty_ticks - pc_a.empty_ticks));
    }
#undef PER_S100
#undef MS
/*<C9*/    n64aq_n2_window(frames);                         /* V1_C9 N2c: the 30 s window */
/*C9>*/    pacing_start(frames);
}

/* The shell enters every image at its first byte: runtime/linker.ld places .text._start before every other text section. */
__attribute__((section(".text._start")))
void _start(u64 eboot_base, u64 dlsym_addr, struct ext_args *ext)
{
    void *G = (void *)(eboot_base + GADGET_OFFSET);
    void *D = (void *)dlsym_addr;
    struct lpl_block *lpl_in = (struct lpl_block *)ext->dbg[0];   /* read FIRST: dbg[] is reused for output */
    s32 log_fd = -1;
    u8  log_sa[16];
    unsigned video_up = 0, pad_up = 0, audio_up = 0, audio_shared = 0, clock_up = 0, core_up = 0;
    int rc, end = N64_OK;
    u32 frames = 0, presented = 0, flips_fail = 0, frame_id = 0, settle = 0;
    u64 t0 = 0;
    unsigned char *rom = 0;
    long rom_n = 0;
    char id[24] = "";
    int heap_rc = -1;
    void *heap_region = 0;
    unsigned long long heap_avail = 0;

    ext->step = 1000;
    {
        void *early_sendto = SYM(G, D, LIBKERNEL_HANDLE, "sendto");
        void *mmap   = SYM(G, D, LIBKERNEL_HANDLE, "mmap");
        void *munmap = SYM(G, D, LIBKERNEL_HANDLE, "munmap");
        bmsg(G, early_sendto, ext->log_fd, ext->log_addr, "LUAport N64: native entry, step", 1000);
        if (!mmap) { ext->status = N64_NO_MMAP; return; }
        if (!boot_data_region(G, mmap, munmap, early_sendto, ext->log_fd, ext->log_addr)) { ext->status = N64_BOOT_FAILED; return; }
        if (!lpl_request_ok(lpl_in, LPL_SYS_N64)) {
            bmsg(G, early_sendto, ext->log_fd, ext->log_addr, "LUAport N64: NO VALID LAUNCH REQUEST -- nothing started, status", (u64)(s64)LPL_ST_NO_REQUEST);
            ext->status = LPL_ST_NO_REQUEST; return;
        }
        n64_lpl = lpl_in;
        n64_lpl->res_session = 0; n64_lpl->res_frames = 0u; n64_lpl->res_flags = 0u;
        ((unsigned char *)n64_lpl)[LPL_OFF_CONS_SAVE_ID] = 0;   /* R4: no save id until the save is prepared (lpl_handoff.h) */
        if (n64_lpl->trc_magic == LPL_TRACER_MAGIC) { n64_lpl->trc_flags &= ~LPL_TRACER_F_ACTIVE; n64_lpl->trc_magic = 0u; }
        if (!n64_dmem_init(G, D, N64_ARENA_BYTES)) {
            bmsg(G, early_sendto, ext->log_fd, ext->log_addr, "LUAport N64: direct-memory heap refused, rc", (u64)(s64)n64_dmem_rc());
            ext->status = N64_NO_DMEM; return;
        }
        {
            void *gettod = SYM(G, D, LIBKERNEL_HANDLE, "gettimeofday");
            void *sendto = SYM(G, D, LIBKERNEL_HANDLE, "sendto");
            struct shim_ps5 ps5;
            log_fd = ext->log_fd;
            for (unsigned i = 0; i < 16u; i++) log_sa[i] = ext->log_addr[i];
            ps5.gadget = G; ps5.open = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelOpen"); ps5.read = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelRead");
            ps5.write = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelWrite"); ps5.close = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelClose");
            ps5.lseek = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelLseek"); ps5.mkdir = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelMkdir");
            ps5.sendto = sendto; ps5.gettimeofday = gettod; ps5.log_fd = log_fd; ps5.log_sa = log_sa;
            shim_init(&ps5, n64_dmem_base(), n64_dmem_size());
            /* R1: the whole arena but a small reserve becomes the N64 heap (n64_heap.c) before anything allocates */
            heap_avail = n64_dmem_size() - arena_used();
            heap_avail = heap_avail > N64_HEAP_RESERVE ? heap_avail - N64_HEAP_RESERVE : 0u;
            heap_region = heap_avail ? rt_bump_malloc((size_t)heap_avail) : 0;
            heap_rc = heap_region ? n64h_init(heap_region, (size_t)heap_avail) : -2;
            klog("=== LUAp0rt N64 R4 -- fourth consumer (EXPERIMENTAL), parallel-n64 (LLE: cxd4 RSP + SoftRDP RDP) on the generic runtime\n");
            install_fault_trap(G, D, sendto, log_fd, log_sa);
        }
    }
    printf("N64: image code ends at %u, data %u B, bss %u B; direct-memory heap %llu B at %p (phys 0x%llx, direct total 0x%llx); request %s\n",
           (unsigned)(u64)__data_load, (unsigned)((u64)__data_end - (u64)__data_start), (unsigned)((u64)__bss_end - (u64)__bss_start),
           (unsigned long long)n64_dmem_size(), n64_dmem_base(), (unsigned long long)n64_dmem_phys(), (unsigned long long)n64_dmem_total(), n64_lpl->path);
    if (heap_rc == 0) printf("N64 HEAP: R1 heap up: region %llu B at %p (reuses freed blocks); arena reserve %u B\n", heap_avail, heap_region, (unsigned)N64_HEAP_RESERVE);
    else printf("N64 HEAP: R1 heap NOT up (rc %d, %llu B available) -- every request goes to the old arena\n", heap_rc, heap_avail);

    /* host services, all from the LUAp0rt runtime */
    ext->step = 1004;
    rc = plat_savedata_init(G, D, SYM(G, D, LIBKERNEL_HANDLE, "sceKernelLoadStartModule"), eboot_base, (s32)ext->dbg[3], SYM(G, D, LIBKERNEL_HANDLE, "sceKernelMkdir"));
    printf("N64: plat_savedata_init() returned %d, ready %d\n", rc, plat_savedata_is_ready());
    ext->_pad = (n64_lpl->req_flags & LPL_RQ_SPLASH_HELD) ? 1u : 0u;
    rc = plat_video_init(G, D, eboot_base, ext);
    printf("N64: plat_video_init() returned %d\n", rc);
    if (rc != 0) { end = N64_NO_VIDEO; ext->status = N64_NO_VIDEO; goto shutdown; }
    video_up = 1; fb[0] = plat_video_get_framebuffer(0); fb[1] = plat_video_get_framebuffer(1);
    active = 1;
    rc = plat_pad_init(G, D, (s32)ext->dbg[3]);
    pad_up = (rc == PLAT_PAD_OK);
    printf("N64: plat_pad_init() returned %d; Cross/Square = A/B, L2 = Z, L1/R1 = L/R, OPTIONS = START, sticks = stick / C buttons\n", rc);
    if (lpl_aud_valid(n64_lpl)) {
        rc = plat_audio_adopt(G, D, n64_lpl->aud_handle);
        if (rc == PLAT_AUD_OK) { audio_shared = 1; n64_lpl->aud_adopts++; } else n64_lpl->aud_magic = 0u;
    }
    if (!audio_shared) {
        rc = plat_audio_init(G, D);
        n64_lpl->aud_opens++;
        if (rc == PLAT_AUD_OK) { n64_lpl->aud_magic = LPL_AUD_MAGIC; n64_lpl->aud_handle = plat_audio_handle(); n64_lpl->aud_owner = LPL_AUD_OWNER_CONS; audio_shared = 1; }
        else n64_lpl->aud_open_fail++;
    }
    audio_up = (rc == PLAT_AUD_OK);
    if (!audio_up) n64_lpl->res_flags |= LPL_RF_SILENT;
    n64_audio_begin(audio_up);
    printf("N64: audio %s, handle %d\n", audio_up ? (plat_audio_is_adopted() ? "ADOPTED (session port)" : "opened") : "UNAVAILABLE (silent)", (int)plat_audio_handle());
    rc = plat_time_init(G, D);
    clock_up = (rc == PLAT_TIME_OK && plat_time_us() != 0u);
    if (clock_up) n64_libc_set_clock(clock_us);
    gfx = n64_gfx_decode(n64_lpl->req_flags);       /* R4: the launch's graphics settings, before the core starts */
/* S1 SCHED BEGIN */
/* M3 DEFAULT BEGIN */
#if N64_M3_DEFAULT
    n64p_sched_mode = n64p_sched_mode_from_request(n64_lpl->req_flags);   /* bits 13-14 = 0 (the frontend's) -> M3 */
    printf("N64 SCHED: request bits %u -> %s\n", (unsigned)((n64_lpl->req_flags >> 13) & 3u), n64p_sched_name(n64p_sched_mode));
#else
/* M3 DEFAULT END */
    n64p_sched_mode = (n64_lpl->req_flags >> 13) & 3u;   /* the S1 probe: 0 = R4 */
    printf("N64 SCHED: request mode %u (%s)\n", (unsigned)n64p_sched_mode,
           n64p_sched_mode == 0u ? "R4: inherited mask and priority" : n64p_sched_mode == 1u ? "PIN: main and lanes on their own cores" :
           n64p_sched_mode == 2u ? "PRIO: lanes one step more urgent" : "PIN+PRIO");
/* M3 DEFAULT BEGIN */
#endif
/* M3 DEFAULT END */
/* S1 SCHED END */
    n64g_set_upscaling(gfx.scale);
    n64_blit_set_intscale(gfx.intscale);
    printf("N64 GFX: internal resolution %s, integer scaling %s (request flags 0x%X: %s%s)\n",
           gfx.scale == 2u ? "Enhanced 2x (genuine: the renderer draws at twice the resolution)" : "Native",
           gfx.intscale ? "on" : "off (fit)", n64_lpl->req_flags, gfx.valid ? "settings given" : "no settings -- the defaults",
           gfx.refused ? "; the requested resolution is not supported here -- Native" : "");
    rc = n64t_init(G, D);                            /* R2: renderer worker threads (n64_par.c); one lane without them */
    n64g_set_rdp_threads(rc == 0 ? N64_RDP_LANES : "off");
    printf("N64 RDP: worker threads %s; renderer lanes requested %s (max %u); timing record %s (TSC %llu Hz)\n",
           rc == 0 ? "available (libkernel scePthread)" : "UNAVAILABLE -- one lane, as R1", rc == 0 ? N64_RDP_LANES : "1",
           (unsigned)N64_AL_MAX_WORKERS, n64t_ticks_per_sec() ? "on" : "OFF", (unsigned long long)n64t_ticks_per_sec());
    flex_before = n64t_flex_avail();
    printf("N64 FLEX: %llu B free before the worker threads start; worker stacks: %s\n", (unsigned long long)flex_before, n64t_stack_mode());
    if (audio_up) {                                  /* R3: grains through the ring; the worker does the blocking port write */
        int aq = n64aq_start(plat_audio_submit, N64_AQ_GRAINS);
        n64_audio_set_sink(n64aq_push);
        printf("N64 AUDIO QUEUE: %s; ring %u grains (%u frames, %u ms at 48 kHz)\n",
               aq == 0 ? "output worker running" : "NO WORKER -- grains go straight to the port (R2)", (unsigned)N64_AQ_GRAINS,
               (unsigned)(N64_AQ_GRAINS * N64AQ_GRAIN_FRAMES), (unsigned)(N64_AQ_GRAINS * N64AQ_GRAIN_FRAMES * 1000u / 48000u));
    }
    if (audio_up && video_up) {                      /* R3: presentation without a vblank wait -- only with audio to pace */
        const struct n64v_ops *ops = 0;
        void *stage = 0;
        if (n64v_console_init(G, D, ext->vid_handle, &ops) == 0 && (stage = malloc(N64_STAGE_BYTES)) != 0 &&
            n64v_start(ops, stage, N64_STAGE_BYTES) == 0) vsched = 1;
        else if (stage) free(stage);
    }
    printf("N64 PRESENT: %s\n", vsched ? "scheduled -- a flip only once the previous one is done; the audio clock paces the game"
                                       : "blocking (R2: plat_video_present waits for each vblank)");

    /* the ROM, read whole from USB into the direct-memory heap */
    ext->step = 1008;
    {
        FILE *f = fopen(n64_lpl->path, "rb");
        if (!f) { printf("N64: cannot open %s\n", n64_lpl->path); end = N64_ROM_READ; goto finish; }
        fseek(f, 0, 2 /* SEEK_END */); rom_n = ftell(f); fseek(f, 0, 0);
        if (rom_n < 0x1000 || rom_n > (long)N64_ROM_MAX) { fclose(f); printf("N64: ROM size %ld out of range\n", rom_n); end = N64_ROM_READ; goto finish; }
        rom = (unsigned char *)malloc((size_t)rom_n);
        if (!rom || fread(rom, 1, (size_t)rom_n, f) != (size_t)rom_n) { fclose(f); printf("N64: ROM read FAILED\n"); end = N64_ROM_READ; goto finish; }
        fclose(f);
        n64s_make_id(rom, (size_t)rom_n, id, sizeof id);
        printf("N64: ROM %ld B, header 0x%02X%02X%02X%02X, save id %s\n", rom_n, rom[0], rom[1], rom[2], rom[3], id);
    }

    /* the core */
    ext->step = 1012;
    {
        static const struct n64_host host = { host_video, host_audio, host_poll, host_input, host_log };
        if (n64g_init(&host) != 0) { end = N64_CORE_INIT; goto finish; }
        core_up = 1;
        if (n64g_load_mem(rom, (size_t)rom_n) != 0) { printf("N64: load FAILED: %s\n", n64g_last_error()); end = N64_ROM_FAIL; goto finish; }
        free(rom); rom = 0;                          /* retro_load_game copied it (libretro.c); R1's free gives it back */
        {   /* integer formatting only: the runtime printf has no %f (Session T/G printed "%f" literally) */
            double fps = n64g_fps(), sr = n64g_sample_rate();
            unsigned fm = fps > 0.0 && fps < 1000.0 ? (unsigned)(fps * 1000.0 + 0.5) : 0u;
            unsigned hz = sr > 0.0 && sr < 1000000.0 ? (unsigned)(sr + 0.5) : 0u;
            struct n64h_stats hs; n64h_get_stats(&hs);
            printf("N64: loaded; %u.%03u fps, audio %u Hz, heap in use %llu B, high water %llu B of %llu B\n", fm / 1000u, fm % 1000u, hz,
                   (unsigned long long)hs.in_use, (unsigned long long)hs.high_water, (unsigned long long)hs.region);
        }
    }
    {
        size_t sn = 0; unsigned char *sd = (unsigned char *)n64g_save_data(&sn);
        if (n64s_prepare(id, sd, sn) != 0) { end = N64_SAVE_FAIL; goto finish; }
        {                                            /* R4: the save id for the frontend's USB backup (lpl_handoff.h) */
            unsigned char *sid = (unsigned char *)n64_lpl + LPL_OFF_CONS_SAVE_ID;
            unsigned i = 0;
            for (; i + 1u < LPL_CONS_SAVE_ID_BYTES && id[i]; i++) sid[i] = (unsigned char)id[i];
            for (; i < LPL_CONS_SAVE_ID_BYTES; i++) sid[i] = 0;
            printf("N64 SAVE ID: %s handed to the frontend at launch-block offset 0x%X (%s)\n", id, LPL_OFF_CONS_SAVE_ID,
                   lpl_cons_save_id_ok(sid) ? "valid" : "INVALID -- no USB backup will be made");
        }
    }

    /* play: one retro_run() is one emulated frame; the audio submit blocks and paces it */
    ext->step = 1016;
    {
        unsigned chord = 0;
        t0 = clock_up ? plat_time_us() : 0u;
        prof_start();
        for (u32 it = 0;; it++) {
            if (it >= N64_PLAY_MAX_ITERS) { end = N64_WATCHDOG; break; }
            pad_ok = pad_up && plat_pad_read(&pad) && pad.connected;
            cur_frame = frames + 1u;
            ipad.buttons = pad.buttons; ipad.lx = pad.lx; ipad.ly = pad.ly; ipad.rx = pad.rx; ipad.ry = pad.ry;
            if (pad_ok) {
                in_or |= pad.buttons;
                if ((pad.buttons & PAD_CHORD) == PAD_CHORD) { if (++chord >= N64_EXIT_HOLD) { end = N64_OK; break; } }
                else chord = 0;
            }
            drew = 0;
            {
                uint64_t e0 = n64t_ticks();
                n64g_run_frame();
                uint64_t e1 = n64t_ticks();
                pf_emu += e1 - e0;
                if (vsched) { n64v_present(); presented++; }   /* R3: never waits; refused flips are counted at exit */
                else if (plat_video_present((int)(drew ? active : active ^ 1u), frame_id++) < 0) flips_fail++; else presented++;
                pf_present += n64t_ticks() - e1;
            }
            if (drew) active ^= 1u;
            frames++;
            ext->frame_count = frames;
            if (frames == 1u) {                       /* R3: the renderer (and its pool) starts in the first frame */
                struct n64p_stats ps; n64p_get_stats(&ps);
                printf("N64 RDP: after frame 1: renderer lanes %u of %u requested (worker threads started %u, failed %u; stacks on the N64 heap %u; pool starts %u)\n",
                       (unsigned)ps.lanes, (unsigned)ps.requested, (unsigned)ps.started, (unsigned)ps.threads_failed,
                       (unsigned)ps.heap_stacks, (unsigned)ps.pool_starts);
                printf("N64 FLEX: %llu B free with the worker threads running (before: %llu B)\n",
                       (unsigned long long)n64t_flex_avail(), (unsigned long long)flex_before);
            }
            if ((frames % N64_SETTLE_FRAMES) == 0u && n64s_settled()) { settle++; (void)n64s_persist("settle"); }
            if (frames == 1u || frames == 60u || frames == 300u || (frames % 1800u) == 0u) {
                u64 ms = clock_up ? (plat_time_us() - t0) / 1000u : 0u;
                unsigned long long ai, ao, ag; n64_audio_stats(&ai, &ao, &ag);
                struct n64h_stats hs; n64h_get_stats(&hs);
                printf("N64: frame %u in %llu ms (%u.%02u fps emulated) video frames %u, audio in %llu out %llu grains %llu, settle persists %u, heap in use %llu B, high water %llu B\n",
                       (unsigned)frames, (unsigned long long)ms, ms ? (unsigned)(frames * 1000ull / ms) : 0u,
                       ms ? (unsigned)((frames * 100000ull / ms) % 100u) : 0u, (unsigned)frames_video, ai, ao, ag, settle,
                       (unsigned long long)hs.in_use, (unsigned long long)hs.high_water);
                if (frames >= 300u) { prof_report(frames); pacing_report(frames); }
                else if (frames == 60u) { prof_start(); pf_prev_frame = frames; pacing_start(frames); }   /* the first window starts after boot */
/*<C10*/                if (frames >= 60u) { void n64sr_perf_window(uint32_t); n64sr_perf_window(frames); }   /* LUAp0rt V1_C10: the window's mask; A / B / A switch */
/*C10>*//*<R1*/                if (frames >= 60u) { void n64sr_r1_window(uint32_t); n64sr_r1_window(frames); }   /* LUAp0rt R1: placement line; A / B / C cycle */
/*R1>*/            }
        }
    }

finish:
    ext->step = 1020;
/*<R2*/    n64v_r2_stop();                                  /* LUAp0rt R2: the present worker is joined first */
/*R2>*/    if (core_up && n64s_persist("exit") < 0) printf("N64: save persist at exit FAILED -- the previous master (and .bak) stay\n");
    if (core_up) n64g_unload();
    n64p_shutdown();                                 /* R3: the renderer's workers are stopped and joined here, once */
    n64aq_stop();                                    /* R3: the audio worker is joined before the port is closed */
    {
        struct n64p_stats ps; struct n64aq_stats as; struct n64v_stats vs;
        n64p_get_stats(&ps); n64aq_get_stats(&as); n64v_get_stats(&vs);
        printf("N64 RDP: worker threads joined %u of %u started; pool starts %u, reuses %u; renderer batches %llu, worker waits that blocked %llu\n",
               (unsigned)ps.joined, (unsigned)ps.started, (unsigned)ps.pool_starts, (unsigned)ps.pool_reuses,
               (unsigned long long)ps.runs, (unsigned long long)ps.sleeps);
        printf("N64 AUDIO QUEUE: worker %s; grains in %llu, out %llu, dropped at stop %llu; emulation waits for room %llu, worker waits for grains %llu\n",
               as.worker ? (as.joined ? "joined" : "NOT JOINED") : "not used", (unsigned long long)as.grains_in,
               (unsigned long long)as.grains_out, (unsigned long long)as.dropped, (unsigned long long)as.full_waits, (unsigned long long)as.empty_waits);
        if (vsched) {
            flips_fail = (u32)vs.submit_fail;
            printf("N64 DISPLAY: scheduled presentation: pictures %llu delivered, %llu shown, %llu replaced; flips completed %llu; waits for a queued flip %llu; stuck %llu; refused %llu; too large to stage %llu\n",
                   (unsigned long long)vs.frames_in, (unsigned long long)vs.presented, (unsigned long long)vs.replaced,
                   (unsigned long long)vs.flips_done, (unsigned long long)vs.waits_pending, (unsigned long long)vs.stuck,
                   (unsigned long long)vs.submit_fail, (unsigned long long)vs.oversize);
        }
        printf("N64 FLEX: %llu B free after the worker threads were joined (before they started: %llu B)\n",
               (unsigned long long)n64t_flex_avail(), (unsigned long long)flex_before);
    }
    n64_lpl->res_session = end;
    n64_lpl->res_frames = frames;
    n64_lpl->res_flags |= LPL_RF_WROTE | (presented ? LPL_RF_PLAYED : 0u);
    ext->status = N64_EXIT;
    printf("N64: session end %d, frames %u, presented %u, video frames %u, flip failures %u, save persists %d (failures %d), unanswered env calls %u\n",
           end, (unsigned)frames, (unsigned)presented, (unsigned)frames_video, (unsigned)flips_fail, n64s_persist_count, n64s_persist_fail, n64g_unanswered());
    printf("N64 INPUT: buttons seen 0x%06x\n", (unsigned)in_or);
    printf("N64 INPUT: core queried joypad ids 0x%04x, saw pressed 0x%04x; analog queries %u; left stick x %d..%d y %d..%d; right stick x %d..%d y %d..%d\n",
           (unsigned)iseen.joy_queried, (unsigned)iseen.joy_pressed, iseen.analog_queries,
           iseen.analog_queries ? iseen.lx_min : 0, iseen.analog_queries ? iseen.lx_max : 0, iseen.analog_queries ? iseen.ly_min : 0,
           iseen.analog_queries ? iseen.ly_max : 0, iseen.analog_queries ? iseen.rx_min : 0, iseen.analog_queries ? iseen.rx_max : 0,
           iseen.analog_queries ? iseen.ry_min : 0, iseen.analog_queries ? iseen.ry_max : 0);
    for (unsigned i = 0; i < 16u; i++)
        if (iseen.first_press[i]) printf("N64 INPUT: first press of %s at frame %u\n", N64I_NAME[i], (unsigned)iseen.first_press[i]);
    {
        struct n64h_stats hs; char why[96]; n64h_get_stats(&hs);
        int walk = heap_rc == 0 ? n64h_check(why, sizeof why) : 0;
        printf("N64 HEAP: in use %llu B at exit, peak %llu B, high water %llu of %llu B; malloc %llu free %llu realloc %llu (in place %llu) calloc %llu memalign %llu; failed %llu (largest %llu B); foreign frees %llu, bad frees %llu; walk %s%s\n",
               (unsigned long long)hs.in_use, (unsigned long long)hs.peak, (unsigned long long)hs.high_water, (unsigned long long)hs.region,
               hs.n_malloc, hs.n_free, hs.n_realloc, hs.n_realloc_inplace, hs.n_calloc, hs.n_memalign, hs.n_fail, (unsigned long long)hs.largest_fail,
               hs.n_foreign_free, hs.n_bad_free, heap_rc != 0 ? "skipped (heap not up)" : walk == 0 ? "consistent" : "FAILED: ", heap_rc == 0 && walk != 0 ? why : "");
    }

shutdown:
    ext->step = 1023;
    if (n64_lpl && !(n64_lpl->res_flags & LPL_RF_WROTE)) { n64_lpl->res_session = (int)ext->status; n64_lpl->res_flags |= LPL_RF_WROTE; }
    {
        /* DIRECT (request flag 0x2, written by the N64 direct launcher, tools/mkbundle_n64.py): no frontend follows this
         * consumer, so it finalizes what a frontend would otherwise inherit -- the display service and the audio port --
         * exactly as a standalone payload does. Without the flag: hand both on, as every consumer. */
        int direct = n64_lpl && (n64_lpl->req_flags & N64_RQ_DIRECT);
        if (audio_up) {
            if (audio_shared && !direct) { s32 h = plat_audio_detach(); n64_lpl->aud_magic = LPL_AUD_MAGIC; n64_lpl->aud_handle = h; }
            else { plat_audio_shutdown(); if (n64_lpl) n64_lpl->aud_magic = 0u; }
        }
        if (pad_up) plat_pad_shutdown();
        if (video_up) plat_video_shutdown(ext, direct ? 0 : 1);
        printf("N64: %s\n", direct ? "DIRECT: display service and audio port closed (no frontend follows)" : "display service and audio port handed on to the next native entry");
    }
    {
        s32 mr = 0, rr = 0;
        int ok = n64_dmem_shutdown(&mr, &rr);
        printf("N64: direct-memory heap released -> %s (munmap %d, release %d)\n", ok ? "OK" : "FAILED", (int)mr, (int)rr);
    }
}
