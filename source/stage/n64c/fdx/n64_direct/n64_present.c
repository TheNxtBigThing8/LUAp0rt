/* N64 R3 (EXPERIMENTAL, Claude 2026-11-27) -- the console's operations for the presentation scheduler (n64_vsched.c).
 * The display service stays the shared runtime's (plat_video_init / plat_video_shutdown, unchanged): this file only
 * queues flips on the same handle (ext->vid_handle, exported by plat_video_init) and READS the flip status, so the
 * emulation loop never waits for a vblank. Symbols are resolved by name, as platform.c resolves its own:
 *   sceVideoOutSubmitFlip(handle, index, 1 = on vsync, arg)    the call plat_video_present makes
 *   sceVideoOutGetFlipStatus(handle, &status)                  completed-flip count (+0) and last completed arg (+24)
 * Before the scheduler is used, a self-test queues one flip of the (black) framebuffer 0 and polls the status for up
 * to 250 ms: the completed count must advance and the last argument must equal the one queued. If anything is missing
 * or differs, main.c keeps R2's blocking plat_video_present -- never an unverified layout. GPL-2.0-or-later. */
#include "core.h"
#include "platform.h"
#include "n64_thr.h"
#include "n64_vsched.h"
#include <stdio.h>

void n64_blit(u32 *fb, const void *src, unsigned w, unsigned h, size_t pitch);

static void *TG, *f_flip, *f_status, *f_usleep;
static u64 vhandle;
static u8 status_buf[128] __attribute__((aligned(16)));

static int op_submit(int index, uint64_t arg)
{
    return (s32)NC(TG, f_flip, vhandle, (u64)index, 1, arg, 0, 0);
}
static int op_status(uint64_t *completed, int64_t *last_arg)
{
    for (unsigned i = 0; i < sizeof status_buf; i++) status_buf[i] = 0;
    if ((s32)NC(TG, f_status, vhandle, (u64)status_buf, 0, 0, 0, 0) != 0) return -1;
    *completed = *(const u64 *)(status_buf + 0);
    *last_arg = *(const s64 *)(status_buf + 24);
    return 0;
}
static uint32_t *op_fb(int index) { return plat_video_get_framebuffer(index); }
static void op_blit(uint32_t *fb, const void *src, unsigned w, unsigned h, size_t pitch) { n64_blit(fb, src, w, h, pitch); }

static struct n64v_ops OPS = { op_submit, op_status, op_fb, op_blit, n64t_ticks, 0 };

/* 0 = the scheduler may be used (OPS ready); otherwise the reason is printed and R2's blocking present stays */
int n64v_console_init(void *G, void *D, u64 video_handle, const struct n64v_ops **ops_out)
{
    void *load_mod = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelLoadStartModule");
    s32 vmod;
    uint64_t c0 = 0, c1 = 0; int64_t a0 = 0, a1 = 0;
    TG = G; vhandle = video_handle; *ops_out = 0;
    f_usleep = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelUsleep");
    if (!load_mod || !f_usleep || !n64t_ticks_per_sec()) { printf("N64 PRESENT: no module loader / usleep / TSC -- blocking present (R2)\n"); return -1; }
    vmod = (s32)NC(G, load_mod, (u64)"libSceVideoOut.sprx", 0, 0, 0, 0, 0);   /* already loaded: returns its handle */
    f_flip = SYM(G, D, vmod, "sceVideoOutSubmitFlip");
    f_status = SYM(G, D, vmod, "sceVideoOutGetFlipStatus");
    if (!f_flip || !f_status) { printf("N64 PRESENT: SubmitFlip %p / GetFlipStatus %p unresolved -- blocking present (R2)\n", f_flip, f_status); return -1; }
    if (op_status(&c0, &a0) != 0) { printf("N64 PRESENT: GetFlipStatus failed -- blocking present (R2)\n"); return -1; }
    {
        u64 arg = (u64)(a0 > 0 ? a0 : 0) + 1000u;   /* an argument the display cannot already report */
        s32 r = op_submit(0, arg);
        unsigned waited = 0;
        if (r != 0) { printf("N64 PRESENT: self-test flip -> 0x%08x -- blocking present (R2)\n", (unsigned)r); return -1; }
        for (; waited < 250u; waited++) {
            NC(G, f_usleep, 1000, 0, 0, 0, 0, 0);
            if (op_status(&c1, &a1) == 0 && c1 > c0 && a1 == (s64)arg) break;
        }
        if (waited >= 250u) {
            printf("N64 PRESENT: self-test FAILED (count %llu -> %llu, last arg %lld, queued %llu) -- blocking present (R2)\n",
                   (unsigned long long)c0, (unsigned long long)c1, (long long)a1, (unsigned long long)arg);
            return -1;
        }
        printf("N64 PRESENT: self-test OK: flip completed in about %u ms (count %llu -> %llu, last arg %lld); scheduled presentation, no vblank wait in the frame\n",
               waited + 1u, (unsigned long long)c0, (unsigned long long)c1, (long long)a1);
    }
    OPS.ticks_per_sec = n64t_ticks_per_sec();
    *ops_out = &OPS;
    return 0;
}
