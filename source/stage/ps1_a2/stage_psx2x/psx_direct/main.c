/* LUAp0rt PS1 consumer, DIRECT-LAUNCH (EXPERIMENTAL, not part of any adopted build).
 *
 * The third consumer on the LUAp0rt runtime, built the way snes_direct is built: the frontend chooses the disc, the
 * launch block (ext->dbg[0], native/include/luaport_launch.h) carries the path, this image plays it and returns.
 *   runtime (reused, unchanged): boot.inc, fault.inc, shim.c, gfx.c, savedata.c, platform.c (the G3a splash variant),
 *                                runtime_patch/audio.c (the session audio port)
 *   core (reused, unchanged)   : LuaPSX's PCSX-ReARMed subset (interpreter, gpulib + dfxvideo, dfsound) and its glue
 *   new here                   : this file, psx_bridge.c (the core calls), psx_saves.c (per-game cards),
 *                                psx_audio_lp.c (LuaPSX psxaudio.c with the drain on plat_audio_submit)
 * Return codes: -9xx (GBA -6xx, SNES -7xx, frontend -8xx); PSX_EXIT (-910) is the clean exit after the four-shoulder hold.
 * GPL-2.0-or-later (contains LuaPSX-derived runtime code). */
#include "core.h"
#include "shim.h"
#include "platform.h"
#include "gfx.h"
#include "audio.h"
#include "savedata.h"

#include <stdio.h>
#include <stdlib.h>

#include "boot.inc"
#include "fault.inc"

#include "luaport_launch.h"
#include "luaport_audio_ext.h"
#include "psx_bridge.h"
#include "psx_saves.h"
#include "lp_zoom_chord.h"                        /* ZOOM1: the L3+R3+OPTIONS gesture, shared with the SNES consumer */

#define LPL_SYS_PS1         2u                     /* == the frontend's consumer index for PlayStation (main.c g_consumers) */
#define PSX_ARENA_SIZE      (24u * 1024u * 1024u)  /* LuaPSX's arena: PSX RAM, BIOS, VRAM, SPU and the CD reader live here */
#define PSX_EXIT_HOLD       15u                    /* the four-shoulder hold, as GBA and SNES                              */
#define PSX_SETTLE_FRAMES   300u                   /* persist a changed card once it has been unchanged this long (~5 s)   */
#define PSX_PLAY_MAX_ITERS  (240u * 60u * 60u)     /* 4 h watchdog                                                         */
#define PSX_ANALOG_HOLD     60u                    /* L3 + R3 held this many frames (~1 s) = the DualShock ANALOG button  */

#define PSX_OK             0
#define PSX_NO_MMAP     -901
#define PSX_BOOT_FAILED -902
#define PSX_NO_ARENA    -903
#define PSX_NO_VIDEO    -908
#define PSX_EXIT        -910
#define PSX_CORE_INIT   -912
#define PSX_NO_BIOS     -914
#define PSX_DISC_FAIL   -916
#define PSX_CARD_FAIL   -918
#define PSX_WATCHDOG    -922

static struct lpl_block *psx_lpl;
/* input record: what the existing pad service handed to the core this session (no new input path) */
static u32 in_or, ana_toggles, zoom_toggles;
static struct zc_state zc;                      /* ZOOM1: L3+R3 (ANALOG, 1 s) and L3+R3+OPTIONS (ZOOM) never act together */
/* ZOOM1: the zoom setting lives in the launch block's reserved0[0] (0x2C4): the shell zeroes the block once per LUAp0rt
   session and neither the shell nor the frontend writes that byte, so it is remembered from game to game until LUAp0rt
   exits, and every session starts with the hardware-proven picture. SNES uses reserved0[1]. */
void psx_blit_set_zoom(int on);
static int ana_mode;
static u8  in_lo[4] = { 255, 255, 255, 255 }, in_hi[4];
int psxglue_toggle_analog(void);

void psx_audio_init(void *gadget, void *audio_out, s32 handle);   /* psx_audio_lp.c */

/* The shell enters every image at its first byte: runtime/linker.ld places .text._start before every other text section. */
__attribute__((section(".text._start")))
/* PS1 A1 BEGIN */
#ifndef PS1_A1_DIAG
#define PS1_A1_DIAG 0
#endif
#if PS1_A1_DIAG
/* PS1-A1 diagnostic counters (ps1_a1/tools/p1a1_apply.py has the why). Reads the clock, the drained grain count and the
   ring fill; changes nothing. The same accounting as GBA-A1 (hardware-proven on the GBA loop). */
#define PS1_A1_WINDOW      600u
#define PS1_A1_LATE_US   25024u                     /* 1.5 x 16683 us: the frame missed a 59.94 Hz refresh */
#define PS1_A1_EMU_US    12000u
#define PS1_A1_QUICK_US    500u
struct ps1_a1_acc {
    u64 n, np, period, emu, flip, aud, fill_sum;
    u32 period_max, emu_max, flip_max, aud_max, late, emu_over, quick, zero, grains, fill_min, fill_max;
};
static struct ps1_a1_acc a1_w, a1_s;                /* the current window, the whole session */
static u64 a1_t_frame, a1_t_flip0, a1_t_flip1, a1_prev;
static u32 a1_first;
static void a1_zero(struct ps1_a1_acc *a)
{
    a->n = a->np = a->period = a->emu = a->flip = a->aud = a->fill_sum = 0u;
    a->period_max = a->emu_max = a->flip_max = a->aud_max = a->late = a->emu_over = a->quick = a->zero = a->grains = 0u;
    a->fill_min = 0xFFFFFFFFu; a->fill_max = 0u;
}
static void a1_reset(void) { a1_zero(&a1_w); a1_zero(&a1_s); a1_prev = 0u; a1_first = 0u; }
static void a1_add(struct ps1_a1_acc *a, u32 period, u32 emu, u32 flip, u32 aud, u32 grains, u32 fill)
{
    a->n++;
    if (period) { a->np++; a->period += period; if (period > a->period_max) a->period_max = period; if (period > PS1_A1_LATE_US) a->late++; }
    a->emu += emu;   if (emu > a->emu_max) a->emu_max = emu;   if (emu > PS1_A1_EMU_US) a->emu_over++;
    a->flip += flip; if (flip > a->flip_max) a->flip_max = flip;
    a->aud += aud;   if (aud > a->aud_max) a->aud_max = aud;
    a->grains += grains; if (!grains) a->zero++; else if (aud < PS1_A1_QUICK_US) a->quick++;
    a->fill_sum += fill; if (fill < a->fill_min) a->fill_min = fill; if (fill > a->fill_max) a->fill_max = fill;
}
static void a1_print(const char *what, u32 f0, u32 f1, const struct ps1_a1_acc *a)
{
    u32 n = a->n ? (u32)a->n : 1u, np = a->np ? (u32)a->np : 1u;
    u32 fps = a->period ? (u32)(a->np * 100000000ull / a->period) : 0u;          /* x100 */
    u32 gps = a->period ? (u32)((u64)a->grains * 100000000ull / a->period) : 0u; /* x100 */
    printf("PS1 A1 %s: frames %u-%u: %u.%02u fps; period avg %u max %u us, late (>25 ms) %u; emu+gpu avg %u max %u us, over 12 ms %u; "
           "flip wait avg %u max %u us; audio avg %u max %u us; grains %u (%u.%02u/s of 187.50), zero-grain frames %u, quick submits %u; "
           "ring fill min %u avg %u max %u\n",
           what, (unsigned)f0, (unsigned)f1, (unsigned)(fps / 100u), (unsigned)(fps % 100u),
           (unsigned)(a->period / np), (unsigned)a->period_max, (unsigned)a->late,
           (unsigned)(a->emu / n), (unsigned)a->emu_max, (unsigned)a->emu_over,
           (unsigned)(a->flip / n), (unsigned)a->flip_max, (unsigned)(a->aud / n), (unsigned)a->aud_max,
           (unsigned)a->grains, (unsigned)(gps / 100u), (unsigned)(gps % 100u), (unsigned)a->zero, (unsigned)a->quick,
           (unsigned)(a->fill_min == 0xFFFFFFFFu ? 0u : a->fill_min), (unsigned)(a->fill_sum / n), (unsigned)a->fill_max);
}
#endif
/* PS1 A1 END */
/* PS1 A2 BEGIN */
#ifndef PS1_A2_DEFER
#define PS1_A2_DEFER 0
#endif
#ifndef PS1_A2_RATE
#define PS1_A2_RATE 0
#endif
#ifndef PS1_A2_RATE_AB
#define PS1_A2_RATE_AB 0
#endif
#if PS1_A2_RATE_AB && !PS1_A2_RATE
#error PS1_A2_RATE_AB needs PS1_A2_RATE
#endif
#if PS1_A2_DEFER
/* PS1-A2 deferred flip wait (ps1_a2/tools/p1a2_apply.py has the why). The two calls are gba_a2/platform.c's A2 block. */
int  plat_video_submit_deferred(int index, u32 frame_id);
void plat_video_wait_deferred(void);
static u32 a2_pending;                    /* 1 while ONE deferred flip's completion event is outstanding          */
static u32 a2_waits, a2_waits_long;       /* pre-draw waits this session; those over 2 ms (the display held us)   */
static u32 a2_wait_max, a2_presub;        /* longest pre-draw wait (us); waits before a flip of a frame that drew nothing */
static u32 a2_drained;                    /* the last flip, consumed at finish:                                   */
static u64 a2_wait_us;                    /* this frame's pre-draw wait (us), folded into A1's flip bucket        */
/* psx_blit.c calls this first, before it writes a single pixel into the buffer it was handed: until the outstanding
   flip has completed, that buffer may still be the one on screen. */
void ps1_a2_before_fb_write(void)
{
    if (a2_pending) {
        u64 t0 = plat_time_us();
        plat_video_wait_deferred();
        a2_pending = 0u;
        u64 w = plat_time_us() - t0;
        a2_wait_us += w;
        a2_waits++;
        if (w > 2000u) a2_waits_long++;
        if (w > a2_wait_max) a2_wait_max = (u32)w;
    }
}
/* The only code that writes either framebuffer, clears included, is psx_blit_vram() (psx_blit.c, unchanged), and its only
   caller is the glue's sink_vout_flip(). The link wraps that one call (-Wl,--wrap=psx_blit_vram): the wait happens here,
   then the unchanged blit runs. The blit writes exactly when fb && w > 0 && h > 0 (its own early return), so the wait is
   taken exactly then. The blit's machine code, and the read-back guard's proof about it, stay those of B_P2F2. */
void __real_psx_blit_vram(u32 *fb, const void *vram, int byte_off, int bgr24, int w, int h);
void __wrap_psx_blit_vram(u32 *fb, const void *vram, int byte_off, int bgr24, int w, int h)
{
    if (fb && w > 0 && h > 0) ps1_a2_before_fb_write();
    __real_psx_blit_vram(fb, vram, byte_off, bgr24, w, h);
}
#endif
#if PS1_A2_RATE
void psx_a2_set_pace(int on);              /* psx_audio_lp.c: 1 = 59.90 fps, 0 = 60.00 fps (today's ratio) */
extern u64 psx_aud_in, psx_aud_out;
static u32 a2_pace_on, a2_pace_switches;
#endif
/* PS1 A2 END */
void _start(u64 eboot_base, u64 dlsym_addr, struct ext_args *ext)
{
    void *G = (void *)(eboot_base + GADGET_OFFSET);
    void *D = (void *)dlsym_addr;
    struct lpl_block *lpl_in = (struct lpl_block *)ext->dbg[0];   /* read FIRST: dbg[] is reused for output */
    void *arena_base = 0, *arena_munmap = 0;
    s32 log_fd = -1;
    u8  log_sa[16];
    unsigned video_up = 0, pad_up = 0, audio_up = 0, audio_shared = 0, clock_up = 0;
    u32 *fb[2] = { 0, 0 };
    int rc, end = PSX_OK;
    u32 frames = 0, presented = 0, flips_fail = 0, active = 0, frame_id = 0;
    u64 t0 = 0;
    char bios[160], id[24];

    ext->step = 900;
    {
        void *early_sendto = SYM(G, D, LIBKERNEL_HANDLE, "sendto");
        void *mmap   = SYM(G, D, LIBKERNEL_HANDLE, "mmap");
        void *munmap = SYM(G, D, LIBKERNEL_HANDLE, "munmap");
        arena_munmap = munmap;
        bmsg(G, early_sendto, ext->log_fd, ext->log_addr, "LUAport PS1: native entry, step", 900);
        if (!mmap) { ext->status = PSX_NO_MMAP; return; }
        if (!boot_data_region(G, mmap, munmap, early_sendto, ext->log_fd, ext->log_addr)) { ext->status = PSX_BOOT_FAILED; return; }
        if (!lpl_request_ok(lpl_in, LPL_SYS_PS1)) {             /* the only way in: no picker */
            bmsg(G, early_sendto, ext->log_fd, ext->log_addr, "LUAport PS1: NO VALID LAUNCH REQUEST -- nothing started, status", (u64)(s64)LPL_ST_NO_REQUEST);
            ext->status = LPL_ST_NO_REQUEST; return;
        }
        psx_lpl = lpl_in;
        psx_lpl->res_session = 0; psx_lpl->res_frames = 0u; psx_lpl->res_flags = 0u;
/* USB1 GAME ID BEGIN */
        psx_lpl->reserved0[2] = 0u;   /* USB1: no save id for the frontend's PS1 backup until this session's cards are ready */
/* USB1 GAME ID END */
        if (psx_lpl->trc_magic == LPL_TRACER_MAGIC) { psx_lpl->trc_flags &= ~LPL_TRACER_F_ACTIVE; psx_lpl->trc_magic = 0u; }
        {
            void *gettod = SYM(G, D, LIBKERNEL_HANDLE, "gettimeofday");
            void *sendto = SYM(G, D, LIBKERNEL_HANDLE, "sendto");
            struct shim_ps5 ps5;
            void *arena;
            log_fd = ext->log_fd;
            for (unsigned i = 0; i < 16u; i++) log_sa[i] = ext->log_addr[i];
            arena = (void *)NC(G, mmap, 0, PSX_ARENA_SIZE, 3, 0x1002, (u64)-1, 0);
            if ((s64)arena == -1) { bmsg(G, sendto, log_fd, log_sa, "LUAport PS1: 24 MiB arena refused, status", (u64)(s64)PSX_NO_ARENA); ext->status = PSX_NO_ARENA; return; }
            ps5.gadget = G; ps5.open = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelOpen"); ps5.read = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelRead");
            ps5.write = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelWrite"); ps5.close = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelClose");
            ps5.lseek = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelLseek"); ps5.mkdir = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelMkdir");
            ps5.sendto = sendto; ps5.gettimeofday = gettod; ps5.log_fd = log_fd; ps5.log_sa = log_sa;
            shim_init(&ps5, arena, PSX_ARENA_SIZE);
            arena_base = arena;
            klog("=== LUAp0rt PS1 -- third consumer (EXPERIMENTAL), PCSX-ReARMed on the generic runtime\n");
            install_fault_trap(G, D, sendto, log_fd, log_sa);
        }
    }
    printf("PS1: image code ends at %u, data %u B, bss %u B, arena %u B; direct launch %s\n", (unsigned)(u64)__data_load,
           (unsigned)((u64)__data_end - (u64)__data_start), (unsigned)((u64)__bss_end - (u64)__bss_start), (unsigned)PSX_ARENA_SIZE, psx_lpl->path);

    /* host services, all from the LUAp0rt runtime */
    ext->step = 904;
    rc = plat_savedata_init(G, D, SYM(G, D, LIBKERNEL_HANDLE, "sceKernelLoadStartModule"), eboot_base, (s32)ext->dbg[3], SYM(G, D, LIBKERNEL_HANDLE, "sceKernelMkdir"));
    printf("PS1: plat_savedata_init() returned %d, ready %d\n", rc, plat_savedata_is_ready());
    ext->_pad = (psx_lpl->req_flags & LPL_RQ_SPLASH_HELD) ? 1u : 0u;   /* keep the frontend's splash until the first game frame */
    rc = plat_video_init(G, D, eboot_base, ext);
    printf("PS1: plat_video_init() returned %d\n", rc);
    if (rc != 0) { end = PSX_NO_VIDEO; ext->status = PSX_NO_VIDEO; goto shutdown; }
    video_up = 1; fb[0] = plat_video_get_framebuffer(0); fb[1] = plat_video_get_framebuffer(1);
    active = 1;                                                    /* the splash is on buffer 0: the first game frame goes to 1 */
    rc = plat_pad_init(G, D, (s32)ext->dbg[3]);
    pad_up = (rc == PLAT_PAD_OK);
    printf("PS1: plat_pad_init() returned %d; DualShock, starts DIGITAL (a game may switch it); L3+R3 held 1 s = ANALOG\n", rc);
    if (lpl_aud_valid(psx_lpl)) {
        rc = plat_audio_adopt(G, D, psx_lpl->aud_handle);
        if (rc == PLAT_AUD_OK) { audio_shared = 1; psx_lpl->aud_adopts++; } else psx_lpl->aud_magic = 0u;
    }
    if (!audio_shared) {
        rc = plat_audio_init(G, D);
        psx_lpl->aud_opens++;
        if (rc == PLAT_AUD_OK) { psx_lpl->aud_magic = LPL_AUD_MAGIC; psx_lpl->aud_handle = plat_audio_handle(); psx_lpl->aud_owner = LPL_AUD_OWNER_CONS; audio_shared = 1; }
        else psx_lpl->aud_open_fail++;
    }
    audio_up = (rc == PLAT_AUD_OK);
    if (!audio_up) psx_lpl->res_flags |= LPL_RF_SILENT;
    psx_audio_init(0, 0, audio_up ? plat_audio_handle() : -1);
    printf("PS1: audio %s, handle %d\n", audio_up ? (plat_audio_is_adopted() ? "ADOPTED (session port)" : "opened") : "UNAVAILABLE (silent)", (int)plat_audio_handle());
    rc = plat_time_init(G, D);
    clock_up = (rc == PLAT_TIME_OK && plat_time_us() != 0u);

    /* the core */
    ext->step = 908;
    rc = psxb_configure(1, bios, sizeof bios);
    printf("PS1: BIOS %s\n", rc == PSXB_OK ? bios : "NOT FOUND -- using the core's HLE BIOS (lower compatibility)");
    if (psxb_init() != 0) { end = PSX_CORE_INIT; goto finish; }
    if (psxb_load_disc(psx_lpl->path) != 0) { end = PSX_DISC_FAIL; goto finish; }
    psxs_make_id(psxb_disc_id(), psx_lpl->path, id, sizeof id);
    printf("PS1: disc id '%s' -> save id %s, region %s\n", psxb_disc_id(), id, psxb_region_pal() ? "PAL (50 Hz)" : "NTSC (60 Hz)");
    if (psxs_prepare(id) != 0) { end = PSX_CARD_FAIL; goto finish; }
    psxb_set_cards(psxs_card_path(0), psxs_card_path(1));
/* USB1 GAME ID BEGIN */
    /* USB1: hand the save id (9 chars, e.g. SLUS00067) to the frontend in the launch block's spare bytes reserved0[2..11]
     * (0x2C6..0x2CF; [0] and [1] are the PS1 / SNES zoom), NUL-terminated, so its PS1 save backup looks at THIS game's
     * two master cards only. Nobody else writes these bytes; [2] is cleared at every PS1 entry above. */
    for (unsigned i = 0; i < 10u; i++) psx_lpl->reserved0[2 + i] = (unsigned char)(i < 9u ? id[i] : 0);
/* USB1 GAME ID END */

    if (psx_lpl->reserved0[0] == 1u) { psx_blit_set_zoom(1); printf("PS1: ZOOM ON (remembered for this session)\n"); }
    /* play: one Execute() is one emulated frame; the audio submit blocks and paces it (59.94 / 50 Hz, not the display's 60) */
    ext->step = 912;
    {
        struct plat_pad_state pad;
        unsigned chord = 0, settle = 0;
        t0 = clock_up ? plat_time_us() : 0u;
/* PS1 A1 BEGIN */
#if PS1_A1_DIAG
        a1_reset();
#endif
/* PS1 A1 END */
/* PS1 A2 BEGIN */
#if PS1_A2_DEFER
        /* No flip can be outstanding here: nothing before the loop flips with a deferred wait, and every exit of the
           previous session consumed its last event at finish:. */
        if (a2_pending) {
            printf("PS1 A2: WARNING -- an outstanding flip was recorded at session start; it is consumed now\n");
            plat_video_wait_deferred();
            a2_pending = 0u;
        }
        a2_waits = a2_waits_long = a2_wait_max = a2_presub = a2_drained = 0u;
        a2_wait_us = 0u;
        printf("PS1 A2: deferred flip wait ON -- each flip is submitted on vsync and its completion is awaited just "
               "before the next frame is written into a framebuffer\n");
#endif
#if PS1_A2_RATE
        a2_pace_on = PS1_A2_RATE_AB ? 0u : 1u;
        a2_pace_switches = 0u;
        psx_a2_set_pace((int)a2_pace_on);
        printf("PS1 A2: audio pace %s%s\n", a2_pace_on ? "59.90 fps (801.336 output frames per PS1 frame)" : "60.00 fps (800 per frame)",
               PS1_A2_RATE_AB ? "; A/B: the pace alternates every 3600 frames, 60.00 first" : "");
#endif
/* PS1 A2 END */
        for (u32 it = 0;; it++) {
            if (it >= PSX_PLAY_MAX_ITERS) { end = PSX_WATCHDOG; break; }
            if (pad_up && plat_pad_read(&pad) && pad.connected) {
                unsigned zev, gb = zc_step(&zc, pad.buttons, PAD_L3, PAD_R3, PAD_OPTIONS, PSX_ANALOG_HOLD, &zev);
                psxglue_set_pad(0, gb);                      /* the gesture's buttons are held back from the game */
                psxglue_set_sticks(0, pad.lx, pad.ly, pad.rx, pad.ry);
                {
                    const u8 ax[4] = { pad.lx, pad.ly, pad.rx, pad.ry };
                    in_or |= pad.buttons;
                    for (int k = 0; k < 4; k++) { if (ax[k] < in_lo[k]) in_lo[k] = ax[k]; if (ax[k] > in_hi[k]) in_hi[k] = ax[k]; }
                }
                if (zev == ZC_EV_HOLD) {                     /* L3+R3 held 1 s without OPTIONS: the ANALOG button, as before */
                    ana_mode = psxglue_toggle_analog(); ana_toggles++;
                    printf("PS1: ANALOG %s (L3+R3 held 1 s)\n", ana_mode ? "ON" : "OFF");
                } else if (zev == ZC_EV_ZOOM) {              /* ZOOM1: L3+R3+OPTIONS, one toggle per gesture */
                    u8 z = (u8)(psx_lpl->reserved0[0] != 1u);
                    psx_lpl->reserved0[0] = z; zoom_toggles++;
                    psx_blit_set_zoom(z);
                    printf("PS1: ZOOM %s (L3+R3+OPTIONS)\n", z ? "ON" : "OFF");
                }
                if ((pad.buttons & PAD_CHORD) == PAD_CHORD) { if (++chord >= PSX_EXIT_HOLD) { end = PSX_OK; break; } }
                else chord = 0;
            }
            psxglue_set_target(fb[active]);
/* PS1 A1 BEGIN */
#if PS1_A1_DIAG
            a1_t_frame = plat_time_us();
#endif
/* PS1 A1 END */
/* PS1 A2 BEGIN */
#if PS1_A2_DEFER
            a2_wait_us = 0u;
#endif
/* PS1 A2 END */
            psxb_run_frame();
            {
                int drew = psxglue_frame_drawn();
/* PS1 A1 BEGIN */
#if PS1_A1_DIAG
                a1_t_flip0 = plat_time_us();
#endif
/* PS1 A1 END */
/* PS1 A2 BEGIN */
#if PS1_A2_DEFER && PS1_A1_DIAG
                a1_t_flip0 -= a2_wait_us;   /* A1's buckets stay comparable: the moved wait counts as flip wait, not emulation */
#endif
#if PS1_A2_DEFER
                {
                    /* A frame that drew nothing re-shows the buffer on screen, as before. Its outstanding event (left only
                       when no pixel was written this frame) is consumed first, so at most one is ever outstanding. */
                    if (a2_pending) { plat_video_wait_deferred(); a2_pending = 0u; a2_presub++; }
                    int a2_rc = plat_video_submit_deferred((int)(drew ? active : active ^ 1u), frame_id++);
                    if (a2_rc < 0) flips_fail++;
                    else { presented++; if (a2_rc == 0) a2_pending = 1u; }
                }
#else
/* PS1 A2 END */
                if (plat_video_present((int)(drew ? active : active ^ 1u), frame_id++) < 0) flips_fail++; else presented++;
/* PS1 A2 BEGIN */
#endif
/* PS1 A2 END */
/* PS1 A1 BEGIN */
#if PS1_A1_DIAG
                a1_t_flip1 = plat_time_us();
                {
                    u32 a1_g = (u32)psx_lp_audio_flush();
                    u64 a1_t3 = plat_time_us();
                    u32 a1_fill = psx_audio_queued();
                    u32 a1_per = a1_prev ? (u32)(a1_t_frame - a1_prev) : 0u;
                    u32 a1_emu = (u32)(a1_t_flip0 - a1_t_frame), a1_fl = (u32)(a1_t_flip1 - a1_t_flip0), a1_au = (u32)(a1_t3 - a1_t_flip1);
                    a1_add(&a1_w, a1_per, a1_emu, a1_fl, a1_au, a1_g, a1_fill);
                    a1_add(&a1_s, a1_per, a1_emu, a1_fl, a1_au, a1_g, a1_fill);
                    a1_prev = a1_t_frame;
                    if (a1_w.n >= PS1_A1_WINDOW) {
                        a1_print("window", a1_first + 1u, (u32)frames + 1u, &a1_w);
                        a1_first = (u32)frames + 1u; a1_zero(&a1_w);
                    }
                }
#else
/* PS1 A1 END */
                (void)psx_lp_audio_flush();
/* PS1 A1 BEGIN */
#endif
/* PS1 A1 END */
                if (drew) active ^= 1u;
            }
            frames++;
            ext->frame_count = frames;
/* PS1 A2 BEGIN */
#if PS1_A2_RATE_AB
            if ((frames % 3600u) == 0u) {    /* A/B: 6 whole A1 windows per pace */
                a2_pace_on ^= 1u;
                a2_pace_switches++;
                psx_a2_set_pace((int)a2_pace_on);
                printf("PS1 A2: audio pace %s from frame %u\n", a2_pace_on ? "59.90" : "60.00", (unsigned)frames + 1u);
            }
#endif
/* PS1 A2 END */
            if ((frames % PSX_SETTLE_FRAMES) == 0u && psxs_settled()) {  /* safe flushing: a changed card, stable for a whole window */
                settle++; (void)psxs_persist("settle");
            }
            if (frames == 1u || frames == 60u || frames == 300u || (frames % 1800u) == 0u) {
                int w = 0, h = 0, bpp = 0;
                u64 ms = clock_up ? (plat_time_us() - t0) / 1000u : 0u;
                unsigned cdn, cdlo, cdhi;
                psxglue_video_geometry(&w, &h, &bpp);
                psxb_cd_window(&cdn, &cdlo, &cdhi);                  /* HW1b: CD sectors read in this window, and where */
                printf("PS1: frame %u in %llu ms (%u.%02u fps emulated) flips %u, %dx%d bpp %d, audio queued %u, settle persists %u, cd %u reads lba %u-%u\n",
                       (unsigned)frames, (unsigned long long)ms, ms ? (unsigned)(frames * 1000ull / ms) : 0u,
                       ms ? (unsigned)((frames * 100000ull / ms) % 100u) : 0u, psxglue_frames(), w, h, bpp, psx_audio_queued(), settle, cdn, cdlo, cdhi);
            }
        }
    }

finish:
/* PS1 A2 BEGIN */
#if PS1_A2_DEFER
    /* EVERY exit of the loop is a `break` that lands here (the gotos above are before the loop, with nothing outstanding).
       Consume the last frame's completion event before anything else: the video service and its event queue are kept
       for the frontend and the next image, which must never inherit an extra event. */
    if (a2_pending) {
        plat_video_wait_deferred();
        a2_pending = 0u;
        a2_drained++;
    }
#endif
/* PS1 A2 END */
    ext->step = 916;
    if (psxs_persist("exit") < 0) printf("PS1: card persist at exit FAILED -- the working copy stays in /temp0/luaport_psx\n");
    if (end != PSX_CORE_INIT) psxb_shutdown();
    psx_lpl->res_session = end;
    psx_lpl->res_frames = frames;
    psx_lpl->res_flags |= LPL_RF_WROTE | (presented ? LPL_RF_PLAYED : 0u);
    ext->status = PSX_EXIT;
/* PS1 A1 BEGIN */
#if PS1_A1_DIAG
    if (a1_s.n) {
        if (a1_w.n) a1_print("window", a1_first + 1u, (u32)frames, &a1_w);
        a1_print("SESSION", 1u, (u32)frames, &a1_s);
    }
#endif
/* PS1 A1 END */
/* PS1 A2 BEGIN */
#if PS1_A2_DEFER
    printf("PS1 A2 SESSION: deferred flip wait ON; pre-draw waits %u, over 2 ms %u, longest %u us; waits before a no-draw flip %u; "
           "last flip consumed at finish %u; outstanding now %u (REQUIRE 0)\n",
           (unsigned)a2_waits, (unsigned)a2_waits_long, (unsigned)a2_wait_max, (unsigned)a2_presub, (unsigned)a2_drained,
           (unsigned)a2_pending);
#endif
#if PS1_A2_RATE
    printf("PS1 A2 PACE: %s; pace switches %u, now %s; resampler in %llu out %llu frames\n",
           PS1_A2_RATE_AB ? "A/B every 3600 frames" : "59.90 fixed", (unsigned)a2_pace_switches, a2_pace_on ? "59.90" : "60.00",
           (unsigned long long)psx_aud_in, (unsigned long long)psx_aud_out);
#endif
/* PS1 A2 END */
    printf("PS1: session end %d, frames %u, presented %u, flip failures %u, card persists %d (failures %d)\n",
           end, (unsigned)frames, (unsigned)presented, (unsigned)flips_fail, psxs_persist_count, psxs_persist_fail);
    printf("PS1 INPUT: buttons seen 0x%06x; sticks L x %u-%u y %u-%u, R x %u-%u y %u-%u; ANALOG toggles %u (last %s)\n",
           (unsigned)in_or, in_lo[0], in_hi[0], in_lo[1], in_hi[1], in_lo[2], in_hi[2], in_lo[3], in_hi[3], (unsigned)ana_toggles, ana_mode ? "ON" : "OFF");
    printf("PS1 ZOOM: toggles %u, now %s\n", (unsigned)zoom_toggles, psx_lpl->reserved0[0] == 1u ? "ON" : "OFF");
    printf("PS1: arena peak %llu of %u B\n", (unsigned long long)arena_used(), (unsigned)PSX_ARENA_SIZE);   /* bump allocator: the high-water mark */

shutdown:
    ext->step = 919;
    if (psx_lpl && !(psx_lpl->res_flags & LPL_RF_WROTE)) { psx_lpl->res_session = (int)ext->status; psx_lpl->res_flags |= LPL_RF_WROTE; }
    if (audio_up) {
        if (audio_shared) { s32 h = plat_audio_detach(); psx_lpl->aud_magic = LPL_AUD_MAGIC; psx_lpl->aud_handle = h; }
        else plat_audio_shutdown();
    }
    if (pad_up) plat_pad_shutdown();
    if (video_up) plat_video_shutdown(ext, 1);
    if (arena_base && arena_munmap) {
        s64 m = (s64)NC(G, arena_munmap, (u64)arena_base, PSX_ARENA_SIZE, 0, 0, 0, 0);
        printf("PS1: consumer arena released -> %d\n", (int)m);
    }
}
