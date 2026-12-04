/* LUAport M10 -- runtime/audio.c
 *
 * =============================================================================
 * LUAp0rt G4 CONTROLLED COPY (native/runtime_patch/audio.c). Built by BOTH the
 * frontend (apps/guirev2) and the direct-launch GBA consumer (consumers/
 * gba_direct) in place of the pinned/reference runtime/audio.c, which stays
 * byte-identical in its two trees. The changes, and nothing else:
 *
 *   1. THE "STALE HANDLES 0..7" LOOP IS GONE. It closed guessed integers that
 *      are not handles on this firmware (real handles are 0x2000000N) and so
 *      released nothing; closing values this program did not receive from an
 *      open is exactly what the G4 brief forbids.
 *   2. plat_audio_shutdown() FLUSHES (output with a NULL buffer = wait for the
 *      queued grain) BEFORE closing, and LOGS THE CLOSE'S RETURN VALUE. The
 *      original ignored it, which is why 7 "closed" ports could be 7 leaked
 *      ports without a single line saying so.
 *   3. plat_audio_adopt() / plat_audio_detach() let ONE open port be handed
 *      from image to image (frontend -> consumer -> frontend ...) so that a
 *      session opens exactly one port however many games it launches, and the
 *      close happens once, at operator exit, where its result is harmless and
 *      visible. plat_audio_close_probe() is the operator-exit diagnostic that
 *      decides between "close returns an error" and "close succeeds but does
 *      not free" -- the one question the G3a log could not answer.
 *
 * Every original entry point keeps its name, signature and behaviour for a
 * caller that never uses the additions (open at init, close at shutdown).
 *
 * G5 (REV3.16g5): LOG LABEL FIX ONLY. The G4 hardware log printed every flush
 * and adopt-verify as "0x00000100 unknown": sceAudioOutOutput returns the
 * number of frames it queued/drained (256 = one grain) on SUCCESS, and only
 * 0x8026xxxx on failure. The lines now say "OK, frames drained" for rc >= 0
 * and a flush gets its own line only when it FAILS. No behaviour changed; the
 * adopt/reject decision never depended on the label.
 * =============================================================================
 * THE PS5 AUDIO OUTPUT LAYER. THE ONLY FILE IN THE TREE THAT NAMES sceAudioOut.
 * =============================================================================
 *
 * Adapted from LuaPSX/src/main.c:396-440 (bring-up), :756-761 (submission
 * placement) and :102-128 (the error decoder). Those lines are proven on retail
 * hardware; the ORDER of the bring-up is load-bearing and is reproduced here
 * rather than rationalised.
 *
 * WHY THIS IS A SEPARATE OBJECT: see the long note in runtime/audio.h. In one
 * line -- m7-verify, m8-verify and m9-verify FAIL if the string `sceAudioOut`
 * appears in their image, every image links platform.o whole with no
 * --gc-sections, so audio cannot live in platform.c without breaking three
 * frozen verifiers.
 *
 * THIS FILE CONTAINS NO EMULATOR CONCEPT. No GBA, no sample rate conversion, no
 * ring buffer, no mixing, no timing model. Rate conversion and buffering are the
 * GBA adapter's job (adapters/gba/gba_audio.c) precisely so that this layer
 * stays reusable by a future core, exactly as platform.c was reusable across
 * LuaGB -> LuaMD -> LuaPSX -> LUAport.
 *
 * runtime/platform.c IS NOT MODIFIED BY M10.
 */

#include "core.h"
#include "shim.h"
#include "audio.h"
#include "luaport_audio_ext.h"

/* Resolves to runtime/libc/stdio.h -- LUAport's freestanding stand-in, NOT the
   system libc -- through the -Iruntime/libc already carried by $(M10_INCLUDES)
   (Makefile:4716). printf is declared there at line 55, outside the file's
   #ifndef NULL block, so it is visible unconditionally. This is the same one
   line, in the same position, that runtime/platform.c:4 and runtime/shim.c:5
   already use; no target in this tree links a system libc. */
#include <stdio.h>

/* V1_C7 D1 (diagnostic only; nothing played changes): the PS5 port deadline meter, luaport_d1_meter.h. The two log
   texts live in .data on the console (the N64 image's code must end below 0xB0000); -DC7_FMT_LITERAL compiles them as
   literals so gcc checks the formats (tests/d1_meter_test.sh). */
#include "luaport_d1_meter.h"
#define D1F_LINE "AUDIO D1 %s: port submits %llu, no wait %llu; gaps over 5.3 ms %llu, over 10.7 ms %llu (excess %llu us); longest gap %llu us\n"
#define D1F_ON "AUDIO D1: port deadline meter ON (TSC %llu Hz)\n"
#ifdef C7_FMT_LITERAL
#define D1S(x) x
#else
#define D1S(x) d1s_##x
static char d1s_D1F_LINE[] = D1F_LINE, d1s_D1F_ON[] = D1F_ON;
#endif
static struct d1_meter D1M;
static void *d1_tsc;                                  /* sceKernelReadTsc; NULL = the meter is off */
static __attribute__((noinline)) d1u64 d1_now(void *g) { return (d1u64)NC(g, d1_tsc, 0, 0, 0, 0, 0, 0); }
static void d1_print(const char *who, const struct d1_counts *c, d1u64 mx)
{
    printf(D1S(D1F_LINE), who, c->calls, c->nowait, c->late1, c->late2, d1_us(&D1M, c->excess), d1_us(&D1M, mx));
}
void plat_audio_d1_tick(const char *who, unsigned every)   /* a consumer's main thread, from its own periodic report */
{
    struct d1_counts w;
    d1u64 mx;
    if (!D1M.hz || ++D1M.ticks < every) return;
    D1M.ticks = 0u;
    mx = d1_window(&D1M, &w);
    d1_print(who, &w, mx);
}
static void d1_session(void)                          /* the main thread, after the producer has stopped */
{
    struct d1_counts t;
    d1u64 mx;
    if (!D1M.hz) return;
    mx = d1_total(&D1M, &t);
    d1_print("SESSION", &t, mx);
}

/* Resolved entry points and the open handle. All in .bss, which is why
   plat_audio_init() must run after boot_data_region(). Same shape as
   platform.c's V and T structures. */
static struct {
    void *gadget;
    void *aud_open;
    void *aud_out;
    void *aud_close;
    void *aud_init;
    s32   handle;
    u64   submitted;
    u64   errors;
    s32   last_close_rc;   /* G4: verbatim return of the last close            */
    s32   last_flush_rc;   /* G4: verbatim return of the last NULL output      */
    u32   adopted;         /* G4: 1 when the handle came from plat_audio_adopt */
} A;

/* sceAudioOut return codes, from the SDK reference. Carried verbatim from
   LuaPSX/src/main.c:105-128.

   NOTE THE ABSENCE OF THE SUBSTRING "sceAudioOut" IN EVERY RETURN VALUE. That
   is deliberate and it is checked: m10-verify allows exactly five sceAudioOut*
   names in .rodata and fails on a sixth, so an error string that happened to
   spell one would break the build. */
const char *plat_audio_err_name(s32 e) {
    switch ((u32)e) {
        case 0x80260001u: return "NOT_OPENED";
        case 0x80260002u: return "BUSY";
        case 0x80260003u: return "INVALID_PORT";
        case 0x80260004u: return "INVALID_POINTER";
        case 0x80260005u: return "PORT_FULL";
        case 0x80260006u: return "INVALID_SIZE (len must be 256/512/768/1024)";
        case 0x80260007u: return "INVALID_FORMAT";
        case 0x80260008u: return "INVALID_SAMPLE_FREQ (only 48000 is legal)";
        case 0x80260009u: return "INVALID_VOLUME";
        case 0x8026000au: return "INVALID_PORT_TYPE (userId/type combination)";
        case 0x8026000cu: return "INVALID_CONF_TYPE";
        case 0x8026000du: return "OUT_OF_MEMORY";
        case 0x8026000eu: return "ALREADY_INIT";
        case 0x8026000fu: return "NOT_INIT";
        case 0x80260010u: return "MEMORY";
        case 0x80260011u: return "SYSTEM_RESOURCE";
        case 0x80260012u: return "TRANS_EVENT";
        case 0x80260013u: return "INVALID_FLAG";
        case 0x80260014u: return "INVALID_MIXLEVEL";
        case 0x80260015u: return "INVALID_ARG";
        default:          return "unknown";
    }
}

/* G4: the module load + symbol resolution that init and adopt share. Leaves
   A.handle untouched. */
static int aud_resolve(void *G, void *D) {
    A.gadget = G;

    klog("AUDIO: resolving symbols\n");

    void *load_mod = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelLoadStartModule");
    if (!load_mod) {
        klog("AUDIO: FAIL sceKernelLoadStartModule unresolved\n");
        return PLAT_AUD_ESYMBOL;
    }

    s32 aud_mod = (s32)NC(G, load_mod, (u64)"libSceAudioOut.sprx", 0, 0, 0, 0, 0);
    printf("AUDIO: libSceAudioOut.sprx -> handle 0x%08x\n", (unsigned)aud_mod);
    if (aud_mod < 0) {
        printf("AUDIO: FAIL module load -> 0x%08x\n", (unsigned)aud_mod);
        return PLAT_AUD_EMODULE;
    }

    A.aud_open  = SYM(G, D, aud_mod, "sceAudioOutOpen");
    A.aud_out   = SYM(G, D, aud_mod, "sceAudioOutOutput");
    A.aud_close = SYM(G, D, aud_mod, "sceAudioOutClose");
    A.aud_init  = SYM(G, D, aud_mod, "sceAudioOutInit");

    if (!A.aud_open || !A.aud_out || !A.aud_close) {
        printf("AUDIO: FAIL symbols open=%p out=%p close=%p init=%p\n",
               A.aud_open, A.aud_out, A.aud_close, A.aud_init);
        return PLAT_AUD_ESYMBOL;
    }
    if (!D1M.hz) {                                    /* V1_C7 D1: the meter's clock, once per image */
        void *f = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelGetTscFrequency");
        d1u64 hz;
        d1_tsc = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelReadTsc");
        hz = (f && d1_tsc) ? (d1u64)NC(G, f, 0, 0, 0, 0, 0, 0) : 0u;
        if (hz >= 1000000u) { d1_init(&D1M, hz); printf(D1S(D1F_ON), hz); } else d1_tsc = 0;   /* no clock: no D1 lines */
    }
    return PLAT_AUD_OK;
}

int plat_audio_init(void *G, void *D) {
    int rr;

    A.handle    = -1;
    A.submitted = 0;
    A.errors    = 0;
    A.adopted   = 0;

    rr = aud_resolve(G, D);
    if (rr != PLAT_AUD_OK) return rr;

    /* G4: NO "STALE HANDLES 0..7" LOOP. On this firmware handles are
       0x2000000N, so closing 0..7 never released anything (the G3a log shows
       the loop running before every one of the 7 opens that still descended to
       PORT_FULL), and closing values this program did not receive from an open
       is what the G4 brief forbids. The port lifecycle is handled by the
       adopt/detach contract instead. */
    klog("AUDIO: no blind close of guessed handles (G4)\n");

    /* ALREADY_INIT IS SUCCESS. The library is usually already initialised in
       this process because the host game got there first; treating 0x8026000E
       as an error would fail every normal run. */
    if (A.aud_init) {
        s32 ir = (s32)NC(G, A.aud_init, 0, 0, 0, 0, 0, 0);
        if (ir != 0 && (u32)ir != 0x8026000eu)
            printf("AUDIO: sceAudioOutInit -> 0x%08x %s\n",
                   (unsigned)ir, plat_audio_err_name(ir));
        else
            printf("AUDIO: sceAudioOutInit -> 0x%08x %s\n",
                   (unsigned)ir, (ir == 0) ? "OK" : "ALREADY_INIT (fine)");
    }

    /* 0xFF, NOT a user id. See the contract note in audio.h. A MAIN port
       REQUIRES SCE_USER_SERVICE_USER_ID_SYSTEM; a real user id returns
       0x8026000A INVALID_PORT_TYPE and is the logged reference bug. */
    A.handle = (s32)NC(G, A.aud_open, 0xFF, 0, 0,
                       SAMPLES_PER_BUF, SAMPLE_RATE, AUDIO_S16_STEREO);

    if (A.handle < 0) {
        printf("AUDIO: FAIL open -> 0x%08x %s\n",
               (unsigned)A.handle, plat_audio_err_name(A.handle));
        klog("AUDIO: a MAIN port requires user id 0xFF. If this returned "
             "INVALID_PORT_TYPE the id is wrong, not the format\n");
        return PLAT_AUD_EOPEN;
    }

    printf("AUDIO: up (handle %d, %d Hz, grain %d frames, S16 stereo)\n",
           (int)A.handle, SAMPLE_RATE, SAMPLES_PER_BUF);
    return PLAT_AUD_OK;
}

int plat_audio_submit(const s16 *grain) {
    s32 rc;

    if (A.handle < 0 || !A.aud_out || !grain)
        return PLAT_AUD_ENOTOPEN;

    /* BLOCKS until the previously queued grain has been consumed. The caller
       bounds how many of these it issues per video frame and times the span --
       LUAport is paced by vsync, not by audio. */
    {
        d1u64 t0 = d1_tsc ? d1_now(A.gadget) : 0u;    /* V1_C7 D1 */
        rc = (s32)NC(A.gadget, A.aud_out, (u64)A.handle, (u64)grain, 0, 0, 0, 0);
        if (d1_tsc) d1_note(&D1M, t0, d1_now(A.gadget));
    }

    A.submitted++;
    if (rc < 0) {
        A.errors++;
        /* Logged only for the first few, so a systematic failure is visible
           without a per-frame flood destroying the timing it would explain. */
        if (A.errors <= 4)
            printf("AUDIO: submit -> 0x%08x %s\n",
                   (unsigned)rc, plat_audio_err_name(rc));
        return (int)rc;
    }
    return PLAT_AUD_OK;
}

s32 plat_audio_handle(void)    { return A.handle; }
u64 plat_audio_submitted(void) { return A.submitted; }
u64 plat_audio_errors(void)    { return A.errors; }

/* ======================= G4: lifecycle additions ========================= */

s32 plat_audio_flush(void) {
    s32 rc;
    if (A.handle < 0 || !A.aud_out) return PLAT_AUD_ENOTOPEN;
    /* A NULL buffer asks the library to wait until the grain queued by the last
       submit has been consumed. After it returns, no memory of this image is
       still being read by the audio server -- the condition for handing the port
       to another image or closing it. Bounded by one grain (~5.3 ms). */
    rc = (s32)NC(A.gadget, A.aud_out, (u64)A.handle, 0, 0, 0, 0, 0);
    A.last_flush_rc = rc;
    /* G5: the library returns the number of frames it queued/drained (>= 0,
       0x100 = one 256-frame grain on hardware) -- that is SUCCESS. Only a
       negative (0x8026xxxx) value is a failure and gets its own line. */
    if (rc < 0)
        printf("AUDIO: flush (NULL output) on handle %d FAILED -> 0x%08x %s\n",
               (int)A.handle, (unsigned)rc, plat_audio_err_name(rc));
    return rc;
}

int plat_audio_adopt(void *G, void *D, s32 handle) {
    int rr;
    s32 rc;

    A.handle    = -1;
    A.submitted = 0;
    A.errors    = 0;
    A.adopted   = 0;

    if (handle < 0) return PLAT_AUD_ENOTOPEN;

    rr = aud_resolve(G, D);
    if (rr != PLAT_AUD_OK) return rr;

    /* Verify the handle before trusting it: a wait-for-completion on a port that
       is not open comes back NOT_OPENED / INVALID_PORT. Any other value (0 when
       idle, or a pointer-argument complaint on a firmware that rejects NULL)
       means the port exists and is ours. The verdict is logged verbatim. */
    rc = (s32)NC(G, A.aud_out, (u64)handle, 0, 0, 0, 0, 0);
    if ((u32)rc == 0x80260001u || (u32)rc == 0x80260003u) {
        printf("AUDIO: ADOPT REJECTED: handle %d -> 0x%08x %s (a fresh open follows)\n",
               (int)handle, (unsigned)rc, plat_audio_err_name(rc));
        return PLAT_AUD_ENOTOPEN;
    }
    A.handle        = handle;
    A.adopted       = 1;
    A.last_flush_rc = rc;
    printf("AUDIO: ADOPTED the session port (handle %d, verify -> 0x%08x %s); no open was issued\n",
           (int)handle, (unsigned)rc, rc == 0 ? "idle" : rc > 0 ? "OK, frames drained" : plat_audio_err_name(rc));
    return PLAT_AUD_OK;
}

s32 plat_audio_detach(void) {
    s32 h = A.handle;
    if (h < 0) return -1;
    (void)plat_audio_flush();
    d1_session();                                     /* V1_C7 D1 */
    printf("AUDIO: handle %d DETACHED after %llu grains (%llu errors) -- left OPEN for the next LUAp0rt image (flush rc 0x%08x = %s)\n",
           (int)h, (unsigned long long)A.submitted, (unsigned long long)A.errors,
           (unsigned)A.last_flush_rc, A.last_flush_rc >= 0 ? "OK, frames drained" : plat_audio_err_name(A.last_flush_rc));
    A.handle = -1;
    return h;
}

s32 plat_audio_last_close_rc(void) { return A.last_close_rc; }
s32 plat_audio_last_flush_rc(void) { return A.last_flush_rc; }
int plat_audio_is_adopted(void)    { return (int)A.adopted; }

int plat_audio_close_probe(void) {
    s32 h1, h2, c1, c2;
    if (!A.aud_open || !A.aud_close || !A.aud_out) return -1;
    h1 = (s32)NC(A.gadget, A.aud_open, 0xFF, 0, 0, SAMPLES_PER_BUF, SAMPLE_RATE, AUDIO_S16_STEREO);
    if (h1 < 0) {
        printf("AUDIO PROBE: open #1 -> 0x%08x %s (no port could be opened; nothing to probe)\n",
               (unsigned)h1, plat_audio_err_name(h1));
        return -2;
    }
    c1 = (s32)NC(A.gadget, A.aud_close, (u64)h1, 0, 0, 0, 0, 0);
    h2 = (s32)NC(A.gadget, A.aud_open, 0xFF, 0, 0, SAMPLES_PER_BUF, SAMPLE_RATE, AUDIO_S16_STEREO);
    c2 = (h2 >= 0) ? (s32)NC(A.gadget, A.aud_close, (u64)h2, 0, 0, 0, 0, 0) : 0;
    printf("AUDIO PROBE: open #1 -> handle %d; close #1 -> 0x%08x %s\n",
           (int)h1, (unsigned)c1, c1 == 0 ? "OK" : plat_audio_err_name(c1));
    if (h2 >= 0)
        printf("AUDIO PROBE: open #2 -> handle %d; close #2 -> 0x%08x %s\n",
               (int)h2, (unsigned)c2, c2 == 0 ? "OK" : plat_audio_err_name(c2));
    else
        printf("AUDIO PROBE: open #2 -> 0x%08x %s (no second port; the first close did not free one)\n",
               (unsigned)h2, plat_audio_err_name(h2));
    if (h2 == h1) {
        klog("AUDIO PROBE VERDICT: a close FREES its port in this process (the same handle came back)\n");
        return 1;
    }
    printf("AUDIO PROBE VERDICT: a close does NOT free its port here (handle moved %d -> %d, close rc 0x%08x) -- the G3a leak reproduced in isolation\n",
           (int)h1, (int)h2, (unsigned)c1);
    return 0;
}

void plat_audio_shutdown(void) {
    if (A.handle >= 0 && A.aud_close) {
        s32 rc;
        (void)plat_audio_flush();
        d1_session();                                 /* V1_C7 D1 */
        rc = (s32)NC(A.gadget, A.aud_close, (u64)A.handle, 0, 0, 0, 0, 0);
        A.last_close_rc = rc;
        printf("AUDIO: handle %d close -> 0x%08x %s after %llu grains (%llu errors; flush rc 0x%08x = %s; %s)\n",
               (int)A.handle, (unsigned)rc, rc == 0 ? "OK" : plat_audio_err_name(rc),
               (unsigned long long)A.submitted,
               (unsigned long long)A.errors,
               (unsigned)A.last_flush_rc, A.last_flush_rc >= 0 ? "OK, frames drained" : plat_audio_err_name(A.last_flush_rc),
               A.adopted ? "adopted handle" : "opened by this image");
    }
    A.handle   = -1;
    A.aud_init = 0;
    /* G4: A.aud_open / A.aud_out / A.aud_close are retained so that
       plat_audio_close_probe() can run after the real close at operator exit;
       with handle == -1 nothing else reaches them (submit/flush/detach all
       check the handle first). */
}
