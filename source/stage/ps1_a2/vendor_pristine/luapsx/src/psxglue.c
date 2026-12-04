/* The frontend PCSX-ReARMed expects, made concrete against the PS5 payload.
 *
 * ReARMed is normally driven by either its own SDL frontend or the libretro
 * one. Both are far larger than we need: this is the minimum that lets the
 * core run, with video going to our blit path and everything host-specific
 * either implemented or stubbed to fail LOUDLY.
 *
 * The symbol list here is not invented. The core was linked on its own and the
 * undefined symbols enumerated, so every function below exists because
 * something in libpcsxcore actually calls it.
 *
 * Anything genuinely unreachable on our path -- compressed disc images, the
 * dynarec, vibration -- logs when hit rather than returning a plausible value.
 * A silent stub in an emulator surfaces later as inexplicable behaviour, which
 * on a target where each run costs a game relaunch is the expensive kind of
 * bug.
 */

#include "core.h"
#include "shim.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

#include "psxcommon.h"
#include "r3000a.h"
#include "psxcounters.h"
#include "ui.h"
#include "plugins.h"
#include "psemu_plugin_defs.h"
#include "cdrom-async.h"
#include "misc.h"
#include "r3000a.h"
#include "frontend/plugin_lib.h"

/* ------------------------------------------------------------ Sys* ------ */

void SysPrintf(const char *fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    klog(buf);
}

void SysMessage(const char *fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    klog("psx: ");
    klog(buf);
    klog("\n");
}

/* Statically linked plugins, via ReARMed's own built-in scheme.
 *
 * There is NO "skip the plugin loader" path in the core: LoadPlugins always
 * goes through SysLoadLibrary/SysLoadSym. Returning NULL -- which looked
 * reasonable for a build with no dynamic linking -- just makes LoadPlugins
 * fail with "Could not load GPU plugin".
 *
 * The scheme upstream uses instead: Config.Gpu is the literal string
 * "builtin_gpu", SysLoadLibrary recognises it and hands back a FAKE handle,
 * and SysLoadSym routes that handle to plugin_link(), which returns the real
 * statically-linked function addresses from frontend/plugin.c. */
/* PLUGIN_DL_BASE and the id enum come from the real header rather than being
   guessed -- upstream uses 0xfbad0000, not a small sentinel. */
#include "frontend/plugin.h"

static const char *builtin_plugins[] = { "builtin_gpu", "builtin_spu" };
static const enum builtint_plugins_e builtin_plugin_ids[] = { PLUGIN_GPU, PLUGIN_SPU };

void *SysLoadLibrary(const char *lib) {
    const char *base = strrchr(lib, '/');
    base = base ? base + 1 : lib;

    for (unsigned i = 0; i < sizeof(builtin_plugins) / sizeof(builtin_plugins[0]); i++)
        if (strcmp(base, builtin_plugins[i]) == 0)
            return (void *)(unsigned long)(PLUGIN_DL_BASE + builtin_plugin_ids[i]);

    /* No dynamic loading in a payload: anything not built in is a real error,
       and saying so beats a mysterious null-pointer call later. */
    klog("psx: no such builtin plugin: ");
    klog(base);
    klog("\n");
    return NULL;
}

void *SysLoadSym(void *lib, const char *sym) {
    unsigned long id = (unsigned long)lib;
    unsigned long n  = sizeof(builtin_plugins) / sizeof(builtin_plugins[0]);

    if (id >= (unsigned long)PLUGIN_DL_BASE &&
        id <  (unsigned long)PLUGIN_DL_BASE + n) {
        void *f = plugin_link((enum builtint_plugins_e)(id - PLUGIN_DL_BASE), sym);
        if (!f) {
            /* The symbol table in frontend/plugin.c is fixed, so a miss here
               means the core wants an entry point that build does not export. */
            char dbg[160];
            snprintf(dbg, sizeof(dbg),
                     "psx: plugin_link miss: id=%lu sym=%s\n",
                     id - (unsigned long)PLUGIN_DL_BASE, sym ? sym : "?");
            klog(dbg);
        }
        return f;
    }

    {
        char dbg[160];
        snprintf(dbg, sizeof(dbg),
                 "psx: SysLoadSym bad handle 0x%lx (base 0x%lx, n=%lu) sym=%s\n",
                 id, (unsigned long)PLUGIN_DL_BASE, n, sym ? sym : "?");
        klog(dbg);
    }
    return NULL;
}

/* MUST return NULL when nothing has failed.
 *
 * CheckErr() in plugins.c treats any non-NULL return as an error and aborts
 * the load -- upstream returns dlerror(), which is NULL when clean. Returning
 * a constant description here made every SUCCESSFUL symbol lookup report
 * "Error loading GPUinit", which looked like a missing symbol and sent me
 * hunting through plugin_link for a problem that was not there. */
const char *SysLibError(void) { return NULL; }
void SysCloseLibrary(void *lib) { (void)lib; }

void SysUpdate(void) { }
void SysRunGui(void) { }
void SysClose(void) { }

/* ------------------------------------------------------------ SysReset -- */

/* The core calls this to reset the machine; upstream frontends route it to
   EmuReset so cheats and search state are dropped too. */
void SysReset(void) {
    EmuReset();
}

/* ------------------------------------------------------- plugin_lib ----- */

/* Frontend-owned input state. Upstream these live in plugin_lib.c, which also
   drags in the SDL/menu layer -- so they are defined here instead. Types match
   plugin_lib.h exactly; a mismatch would silently corrupt adjacent globals.
   PSE_PAD_TYPE_STANDARD is 4, which is what a plain digital pad reports. */
/* PSE_PAD_TYPE_ANALOGPAD (7), not STANDARD (4).
 *
 * This makes the emulated controller a DualShock rather than a digital pad,
 * which is what a real PS1 has had plugged into it since 1997. It does NOT
 * force analog mode on: pad.c models the real thing, so padMode starts at 0
 * (digital) exactly as a DualShock powers up, games can command analog
 * themselves, and padToggleAnalog() is the physical ANALOG button.
 *
 * With STANDARD the sticks were dead and no game could enable them, which is
 * the difference between Crash 3 or Spyro being playable and being awkward. */
int in_type[8] = {
    PSE_PAD_TYPE_ANALOGPAD, PSE_PAD_TYPE_ANALOGPAD,
    PSE_PAD_TYPE_ANALOGPAD, PSE_PAD_TYPE_ANALOGPAD,
    PSE_PAD_TYPE_ANALOGPAD, PSE_PAD_TYPE_ANALOGPAD,
    PSE_PAD_TYPE_ANALOGPAD, PSE_PAD_TYPE_ANALOGPAD
};
int multitap1 = 0;
int multitap2 = 0;
int in_analog_left[8][2]  = {{ 127, 127 }};
int in_analog_right[8][2] = {{ 127, 127 }};
int in_mouse[8][2];

/* The video callback block. A ZEROED one is not "feature absent" -- it is a
 * crash.
 *
 * gpulib calls cbs->pl_vout_flip() UNCONDITIONALLY from vout_blank(), which
 * runs off GPUvBlank during psxReset -> psxExecuteBios. With the struct zeroed
 * that is a call through a NULL pointer, and it fired before a single frame was
 * emulated:
 *
 *   SysReset -> EmuReset -> psxReset -> psxExecuteBios -> psxBranchTest
 *     -> psxRcntUpdate -> GPUvBlank -> vout_blank -> SIGSEGV
 *
 * gpu.c also DEREFERENCES cbs->gpu_frame_count while setting up frameskip, so
 * that pointer has to be real storage, not just non-NULL. The optional hooks
 * (pl_set_gpu_caps, pl_vout_set_raw_vram, gpu_state_change) are NULL-checked
 * upstream and are left null on purpose.
 *
 * This stage is headless: the sink records geometry and counts flips so the
 * benchmark can prove frames are actually being produced. The real blit
 * replaces sink_vout_flip and nothing else has to change. */
struct rearmed_cbs pl_rearmed_cbs;

static unsigned sink_frames;
static int sink_w, sink_h, sink_bpp;
static int sink_dims_changed;

static void sink_get_layer_pos(int *x, int *y, int *w, int *h) {
    *x = 0; *y = 0; *w = sink_w; *h = sink_h;
}
static int  sink_vout_open(void)  { return 0; }
static void sink_vout_close(void) { }

static void sink_vout_set_mode(int w, int h, int raw_w, int raw_h, int bpp) {
    (void)raw_w; (void)raw_h;
    sink_w = w; sink_h = h; sink_bpp = bpp;
}

/* Where this frame is drawn. main.c points it at the back buffer before each
 * Execute() and flips after, so the emulator writes straight into the
 * framebuffer with no intermediate copy -- at PSX resolutions that copy would
 * be up to 1.2MB per frame, which is real work to spend on nothing. NULL means
 * "no target yet", which is the case during the BIOS boot inside psxReset. */
static u32 *sink_target;
static int  sink_drew;

void psxglue_set_target(void *fb) { sink_target = (u32 *)fb; sink_drew = 0; }
int  psxglue_frame_drawn(void)    { return sink_drew; }

static void sink_vout_flip(const void *vram, int vram_offset, int bgr24,
                           int x, int y, int w, int h, int dims_changed) {
    /* x and y are gpulib's own centring within its notion of the screen. We
       centre in the 1920x1080 framebuffer ourselves from w/h, so they are not
       used here -- honouring both would offset the picture twice. */
    (void)x; (void)y;

    if (w) sink_w = w;
    if (h) sink_h = h;
    if (dims_changed) sink_dims_changed = 1;

    if (sink_target) {
        psx_blit_vram(sink_target, vram, vram_offset, bgr24, w, h);
        sink_drew = 1;
    }
    sink_frames++;
}

/* gpulib picks the mmap path on __linux__, which is defined for the PAYLOAD
   build too -- we cross-compile with the Linux gcc -- so map_vram() would call
   gpu.mmap(). Routing it through the shim allocator keeps VRAM (~2MB) inside
   the same arena as everything else, which is what the memory budget is
   reckoned against. The Makefile also pins GPULIB_USE_MMAP so the choice is
   explicit rather than inherited from a host predefine. */
static void *sink_mmap(unsigned int size)            { return malloc(size); }
static void  sink_munmap(void *ptr, unsigned int sz) { (void)sz; free(ptr); }

unsigned psxglue_frames(void) { return sink_frames; }
void psxglue_video_geometry(int *w, int *h, int *bpp) {
    if (w) *w = sink_w;
    if (h) *h = sink_h;
    if (bpp) *bpp = sink_bpp;
}

/* A resolution change means the new picture is smaller than the old one in at
   least one axis, so the previous frame's edges would be left stranded around
   it. The caller clears BOTH buffers once and clears the flag. */
int psxglue_take_dims_changed(void) {
    int v = sink_dims_changed;
    sink_dims_changed = 0;
    return v;
}

/* MUST run before LoadPlugins: plugin.c hands &pl_rearmed_cbs to
   GPUrearmedCallbacks() from inside LoadPlugins, so anything set afterwards is
   too late for the fields gpulib copies out. */
void psxglue_video_init(void) {
    memset(&pl_rearmed_cbs, 0, sizeof(pl_rearmed_cbs));
    pl_rearmed_cbs.pl_get_layer_pos = sink_get_layer_pos;
    pl_rearmed_cbs.pl_vout_open     = sink_vout_open;
    pl_rearmed_cbs.pl_vout_set_mode = sink_vout_set_mode;
    pl_rearmed_cbs.pl_vout_flip     = sink_vout_flip;
    pl_rearmed_cbs.pl_vout_close    = sink_vout_close;
    pl_rearmed_cbs.mmap             = sink_mmap;
    pl_rearmed_cbs.munmap           = sink_munmap;

    /* Dereferenced by gpu.c, not merely stored. */
    pl_rearmed_cbs.gpu_frame_count  = &frame_counter;
    pl_rearmed_cbs.gpu_hcnt         = &hSyncCount;

    pl_rearmed_cbs.thread_rendering = 0;   /* no threads in the payload */
    pl_rearmed_cbs.frameskip        = 0;
}


/* pl_rearmed_cbs is the interface between the core and whatever is drawing.
   Only the members the core actually reads are filled in; the rest stay zero,
   which the core treats as "feature absent". */

/* Digital pad state, one word per port. Bit set = button HELD.
 *
 * The PSX wire protocol is active-low, which is why this was initialised to
 * 0xFFFF -- but the inversion is plugin.c's job, not ours:
 *
 *     pad->buttonStatus = ~in_keystate[pad_index];
 *
 * so 0xFFFF here means EVERY BUTTON PRESSED from the moment the machine
 * powers on. Zero is "nothing held". No host test could have caught this;
 * nothing in the harness reads the pad. */
unsigned short in_keystate[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };

/* DualSense button word -> PSX pad word.
 *
 * These two orderings are the same, because the PSX pad ordering is the one
 * the whole PlayStation line kept:
 *
 *     DKEY_L3=1  R3=2  START=3  UP=4  RIGHT=5  DOWN=6  LEFT=7
 *          L2=8  R2=9  L1=10   R1=11  TRIANGLE=12 CIRCLE=13 CROSS=14 SQUARE=15
 *     DS   L3=0x0002 R3=0x0004 OPTIONS=0x0008 UP=0x0010 RIGHT=0x0020 ...
 *          ... SQUARE=0x8000
 *
 * i.e. bit N to bit N for everything except bit 0. The DualSense has no
 * SELECT, so the touchpad click (0x100000) stands in for it -- games that use
 * SELECT for a map or status screen are otherwise unplayable. */
#define DS_TOUCHPAD 0x00100000u

void psxglue_set_pad(int port, unsigned int ds_buttons) {
    if (port < 0 || port > 7) return;
    unsigned short k = (unsigned short)(ds_buttons & 0xFFFEu);
    if (ds_buttons & DS_TOUCHPAD) k |= 1u;      /* DKEY_SELECT */
    in_keystate[port] = k;
}

/* Analog stick state.
 *
 * ScePadData puts leftStick at byte 4 and rightStick at byte 6, each a pair of
 * uint8_t in 0..255 (SDK reference, Obtaining Data Output from the Controller).
 * The PSX wants the same 0..255 range with 128 centred, so the values pass
 * straight through -- but only after in_type says ANALOGPAD, or pad.c never
 * reports them to the game at all.
 *
 * plugin.c reads these as in_analog_left[port][0] = X, [1] = Y. */
void psxglue_set_sticks(int port, unsigned lx, unsigned ly,
                        unsigned rx, unsigned ry) {
    if (port < 0 || port > 7) return;
    in_analog_left[port][0]  = (int)(lx & 0xFF);
    in_analog_left[port][1]  = (int)(ly & 0xFF);
    in_analog_right[port][0] = (int)(rx & 0xFF);
    in_analog_right[port][1] = (int)(ry & 0xFF);
}

/* The DualShock ANALOG button. The DualSense has no equivalent key, so this is
   driven from the picker rather than a chord -- every button on the pad
   belongs to the game. Returns the new mode: 1 analog, 0 digital. */
int psxglue_toggle_analog(void) {
    int r = padToggleAnalog(0);
    padToggleAnalog(1);          /* keep port 2 in step */
    return r;
}

void pl_frame_limit(void) {
    /* This is how the frontend gets control back, and it is NOT optional.
     *
     * psxCpu->Execute() is `while (!regs->stop) execI_(...)` -- it runs
     * forever. Nothing in libpcsxcore ever sets psxRegs.stop; upstream that is
     * the frontend's job, and we dropped the frontend. So an empty
     * pl_frame_limit() means the first Execute() call never returns: the
     * harness sat in "running" burning CPU and produced no output, which reads
     * exactly like a hang in the emulated BIOS rather than a missing hook.
     *
     * psxcounters.c calls EmuUpdate() -> pl_frame_limit() at VBlankStart,
     * exactly once per frame, so setting stop here yields one frame per
     * Execute() call. The CALLER must clear psxRegs.stop before each call or
     * every subsequent one returns immediately.
     *
     * Actual frame PACING stays ours: sceAudioOutOutput blocks and clocks the
     * emulator, as in LuaGB and LuaMD. This only bounds the work unit. */
    #ifdef PSXGLUE_TRACE_FRAME
    { static int n; if (n < 3) { char b[64];
        snprintf(b, sizeof b, "psx: pl_frame_limit #%d\n", ++n); klog(b); } }
    #endif
    psxRegs.stop = 1;
}

void pl_timing_prepare(int is_pal) { (void)is_pal; }
void pl_start_watchdog(void) { }
void pl_init(void) { }

/* plugins.h declares this void. It was written as int here and only surfaced
   once psxcounters.h pulled plugins.h into this TU -- a reminder that a stub
   the compiler never sees a prototype for is a stub nothing is checking. */
void pl_gun_byte2(int port, unsigned char byte) { (void)port; (void)byte; }

void plat_trigger_vibrate(int pad, int low, int high) {
    (void)pad; (void)low; (void)high;   /* DualSense rumble: possible, later */
}

/* Pad ports are implemented by frontend/plugin.c, which we link -- it reads
   in_keystate above. Defining them here as well was a duplicate.
*/

/* ------------------------------------------------------ zlib stubs ------ */

/* Only reachable for compressed disc images (.chd/.gz). We stream a raw .bin,
   so any call here means the CD path took a branch we did not expect -- worth
   knowing about rather than silently failing. */
static void zlib_unreachable(const char *who) {
    klog("psx: zlib stub hit: ");
    klog(who);
    klog(" -- compressed images are not supported in this build\n");
}

void *gzopen(const char *path, const char *mode) {
    (void)path; (void)mode; zlib_unreachable("gzopen"); return NULL;
}
int gzread(void *f, void *buf, unsigned len) {
    (void)f; (void)buf; (void)len; zlib_unreachable("gzread"); return -1;
}
int gzwrite(void *f, const void *buf, unsigned len) {
    (void)f; (void)buf; (void)len; zlib_unreachable("gzwrite"); return -1;
}
int gzclose(void *f) { (void)f; return 0; }
long gzseek(void *f, long off, int whence) {
    (void)f; (void)off; (void)whence; zlib_unreachable("gzseek"); return -1;
}
int inflate(void *strm, int flush) {
    (void)strm; (void)flush; zlib_unreachable("inflate"); return -2;
}
int inflateInit2_(void *strm, int bits, const char *ver, int size) {
    (void)strm; (void)bits; (void)ver; (void)size;
    zlib_unreachable("inflateInit2_"); return -2;
}
int inflateReset(void *strm) { (void)strm; return -2; }
int uncompress(void *dst, unsigned long *dlen, const void *src, unsigned long slen) {
    (void)dst; (void)dlen; (void)src; (void)slen;
    zlib_unreachable("uncompress"); return -2;
}

/* ---------------------------------------------------- dynarec stubs ----- */

/* Interpreter-only build. The dynarec would want an 8-32MB code cache and the
   whole JIT pool measured 768KB, so this is a deliberate exclusion, not an
   oversight. Config.Cpu must stay CPU_INTERPRETER; if it does not, these fire.
   psxRec is referenced by r3000a.c's dispatch table even when unused. */
static void ndrc_unreachable(const char *who) {
    klog("psx: dynarec stub hit: ");
    klog(who);
    klog(" -- this build is interpreter-only, check Config.Cpu\n");
}

void ndrc_freeze(void *f, int mode) { (void)f; (void)mode; ndrc_unreachable("ndrc_freeze"); }

/* ndrc_g is DATA, not a function.
 *
 * It was stubbed as `void ndrc_g(void)` because it appeared in the undefined
 * symbol list next to ndrc_freeze and both looked like dynarec entry points.
 * The linker cannot tell the difference -- a symbol is an address either way --
 * so the build was clean and the mistake only showed up as a SIGSEGV in
 * Apply_Hacks_Cdrom, which does:
 *
 *     ndrc_g.hacks_pergame = 0;
 *
 * i.e. a WRITE through that symbol. As a function it lived in .text, so this
 * stored into read-only memory. On console that is a write into the
 * PROT_READ|PROT_EXECUTE JIT mapping -- an unexplained fault deep in disc
 * setup, indistinguishable at a glance from the relocation bug.
 *
 * Real definition from new_dynarec/new_dynarec.h. The interpreter still reads
 * and writes these fields even with DRC_DISABLE, so it must be genuine
 * writable storage, not a stub. */
struct ndrc_globals {
    int hacks;
    int hacks_pergame;
    int hacks_old;
    int did_compile;
    int cycle_multiplier_old;
    struct {
        void *handle;
        void *lock;
        void *cond;
        void *dirty_start;
        void *dirty_end;
        unsigned int busy_addr;
        int exit;
    } thread;
};
struct ndrc_globals ndrc_g;

/* ------------------------------------------------- open the plugins ----- */

/* LoadPlugins() only INITIALISES: it does GPU_init/SPU_init/cdra_init and
 * stops. Opening is the frontend's job, and upstream that lives in
 * OpenPlugins() in frontend/main.c -- declared in plugins.h but not built here,
 * so calling it would not link.
 *
 * Two things have to happen, in this order:
 *
 *  1. plugin_call_rearmed_cbs() hands &pl_rearmed_cbs to GPUrearmedCallbacks,
 *     which is what finally reaches vout_set_config() and gives vout_pl.c its
 *     `cbs` pointer. That pointer is a file-static SEPARATE from gpu.c's copy,
 *     and until it is set every vout_* entry point dereferences NULL. It
 *     crashed at si_addr=0x10 -- the offset of pl_vout_set_mode -- from inside
 *     psxReset, before any frame was drawn.
 *
 *  2. GPU_open()/SPU_open(). GPUopen() calls cbs->pl_vout_open() and does the
 *     first mode change, so it must come after (1).
 */
static unsigned long gpu_disp;

int psxglue_open_plugins(void) {
    plugin_call_rearmed_cbs();

    if (GPU_open(&gpu_disp, "LuaPSX", NULL) != 0) {
        klog("psx: GPU_open failed\n");
        return -1;
    }
    if (SPU_open() != 0) {
        klog("psx: SPU_open failed\n");
        return -1;
    }
    return 0;
}

void psxglue_close_plugins(void) {
    SPU_close();
    GPU_close();
}

/* --------------------------------------------------------- disc load ---- */

/* Mount a disc image and reset the machine onto it.
 *
 * This is the whole disc-specific half of bring-up, factored out so that boot
 * and disc-change are literally the same code. cdra_close() first matters:
 * cdra_open() on an already-open reader would leak the previous handle, and
 * after a few swaps the emulator would run out of file slots.
 *
 * SysReset() must come after CheckCdrom(), because CheckCdrom sets
 * Config.PsxType/PsxRegion from the disc and the reset configures the counters
 * from those. */
int psxglue_load_disc(const char *path) {
    printf("disc: loading %s\n", path);

    cdra_close();
    SetIsoFile(path);

    if (cdra_open() < 0) {
        klog("disc: cdra_open FAILED -- image not opened\n");
        return -1;
    }
    if (CheckCdrom() == -1) {
        klog("disc: CheckCdrom FAILED -- unreadable or unsupported\n");
        return -1;
    }

    SysReset();

    /* The assert covering this is compiled out under NDEBUG, and a zero step
       presents as a hang rather than an error. */
    if (psxRegs.subCycleStep < 0x10000) {
        klog("disc: FATAL subCycleStep is 0 -- cycle would never advance\n");
        return -1;
    }

    if (LoadCdrom() != 0) {
        klog("disc: LoadCdrom FAILED\n");
        return -1;
    }

    printf("disc: booted, region %d type %d\n", Config.PsxRegion, Config.PsxType);
    return 0;
}

