/* V2 UI audio mixer. See audio_mix.h.
 *
 * G5 (REV3.16g5) CONTROLLED COPY of apps/guirev2/audio_mix.c (protected,
 * sha256 99a8c3d5...). The protected file is not modified; the guirev2
 * Makefile links THIS copy instead. Exactly ONE behavioural addition:
 *
 *   amix_join() -- after amix_stop() has seen the thread's `done` flag, the
 *   thread is JOINED (scePthreadJoin) so libkernel releases its stack and
 *   thread object. The original never joined the mixer thread: every frontend
 *   entry under the launch shell left one more exited-but-unjoined thread
 *   behind, and its resources stayed charged to the process for the whole
 *   session. The join is attempted only when `done` is set (the thread has
 *   left its loop), so it can never block the hand-off; a thread that did not
 *   stop is reported and left alone, exactly as before.
 *
 * The two reference-runtime includes are the same headers as in the original,
 * reached through the Makefile's -I$(RT)/runtime instead of a path relative to
 * apps/guirev2/, because this copy lives two directories higher. */
#include "audio_mix.h"
#include "audio.h"
#include "platform.h"
#include "luaport_audio_ext.h"
#include <stdio.h>

/* V1_C7 D1 (diagnostic only): the scheduler's view of the new mixer thread and of the main (drawing) thread, read once
   per frontend entry on the main thread. The main thread is the one every consumer image ran on, so its mask also shows
   that a consumer's pin (the N64's M3) was given back across the hand-over. Nothing is changed. */
static void d1_thread_note(void *G, void *D, u64 mixer)
{
    void *self = resolve_sym(G, D, LIBKERNEL_HANDLE, "scePthreadSelf");
    void *ga = resolve_sym(G, D, LIBKERNEL_HANDLE, "scePthreadGetaffinity");
    void *gp = resolve_sym(G, D, LIBKERNEL_HANDLE, "scePthreadGetprio");
    u64 th[2];
    th[0] = mixer; th[1] = self ? (u64)NC(G, self, 0, 0, 0, 0, 0, 0) : 0u;
    for (int i = 0; i < 2; i++) {
        u64 m = 0; s32 p = -1, ra = -1, rp = -1;
        if (ga && th[i]) ra = (s32)NC(G, ga, th[i], (u64)&m, 0, 0, 0, 0);
        if (gp && th[i]) rp = (s32)NC(G, gp, th[i], (u64)&p, 0, 0, 0, 0);
        printf("AUDIO D1: %s thread priority %d (rc 0x%x), CPU affinity 0x%llx (rc 0x%x)\n", i ? "main (drawing)" : "mixer",
               (int)p, (unsigned)rp, (unsigned long long)m, (unsigned)ra);
    }
}

#define GRAIN   SAMPLES_PER_BUF          /* 256 frames */

typedef struct {
    volatile int active;
    const s16 *pcm; u32 frames; volatile u32 pos;
} voice_t;

/* Music fade: a per-grain gain ramp in Q16 applied to the music bus only.
 * Fade-in ~2.5 s after start, fade-out ~0.5 s on exit (bounded, so the
 * CHORD exit stays quick). One grain is 256/48000 s = 5.33 ms. */
#define FADE_IN_GRAINS   469          /* ~2.5 s */
#define FADE_OUT_GRAINS   94          /* ~0.5 s */

static struct {
    const asset_pcm_t *music; u32 mpos;
    const asset_pcm_t *sfx[AMIX_SFX_N];
    voice_t voices[4];
    volatile int music_vol, sfx_vol, music_mute, sfx_mute;
    volatile int stop, done, mode;
    volatile int fade_out;               /* set by amix_stop(): ramp music to 0 */
    volatile int gain_q16;               /* 0..65536 current music gain      */
    u64 grains;
    s16 grain[GRAIN * 2];
    void *G, *usleep;
    u64 thread;                          /* ScePthread handle (pointer-sized) */
} A;

static inline s32 clamp16(s32 v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }

/* Mixes exactly one grain into A.grain. Runs on the audio thread (or the main
 * thread in fallback mode). Touches no libc, no printf. */
static void mix_grain(void) {
    /* advance the fade ramp once per grain */
    if (A.fade_out) {
        int g = A.gain_q16 - 65536 / FADE_OUT_GRAINS; A.gain_q16 = g < 0 ? 0 : g;
    } else if (A.gain_q16 < 65536) {
        int g = A.gain_q16 + 65536 / FADE_IN_GRAINS; A.gain_q16 = g > 65536 ? 65536 : g;
    }
    /* effective music volume = user volume * fade gain (Q8 * Q16 >> 16 = Q8) */
    int mv = A.music_mute ? 0 : (int)(((s64)A.music_vol * A.gain_q16) >> 16);
    int sv = A.sfx_mute ? 0 : A.sfx_vol;
    for (u32 i = 0; i < GRAIN; i++) {
        s32 l = 0, r = 0;
        if (A.music && mv) {
            const s16 *m = A.music->pcm + (ptrdiff_t)A.mpos * 2;
            l += (m[0] * mv) >> 8; r += (m[1] * mv) >> 8;
            if (++A.mpos >= A.music->frames) A.mpos = A.music->loop ? 0 : A.music->frames - 1;
        } else if (A.music) {
            /* keep the loop position advancing while muted/faded so unmute
               resumes where the track would be, not where it was paused */
            if (++A.mpos >= A.music->frames) A.mpos = A.music->loop ? 0 : A.music->frames - 1;
        }
        for (int v = 0; v < 4; v++) {
            voice_t *vo = &A.voices[v];
            if (!vo->active) continue;
            if (vo->pos >= vo->frames) { vo->active = 0; continue; }
            const s16 *p = vo->pcm + (ptrdiff_t)vo->pos * 2;
            l += (p[0] * sv) >> 8; r += (p[1] * sv) >> 8;
            vo->pos++;
        }
        A.grain[i * 2] = (s16)clamp16(l); A.grain[i * 2 + 1] = (s16)clamp16(r);
    }
    A.grains++;
}

/* LUAp0rt FDX F2 (staged by n64_fdx/tools/f2_patch.py): the mixer thread runs at 600, the N64 sound worker's value on the
   same port, instead of the 700 it is created with (tied with the drawing thread). Set ONCE per frontend visit, right
   after the thread is created, and read back; refused or not taken -> the created value stays (or is put back), logged.
   Only this thread's priority changes; its CPU mask and everything it does stay. */
#define F2_MIXER_PRIO 600
static void f2_fix(void *G, void *D, u64 th)
{
    s32 base = -1, r0 = -1, rc = -1, rb = -1, rp = -1;
    void *setp = resolve_sym(G, D, LIBKERNEL_HANDLE, "scePthreadSetprio");
    void *getp = resolve_sym(G, D, LIBKERNEL_HANDLE, "scePthreadGetprio");
    if (getp && th) r0 = (s32)NC(G, getp, th, (u64)&base, 0, 0, 0, 0);
    if (setp && getp && th && r0 == 0) {
        rc = (s32)NC(G, setp, th, (u64)(s64)F2_MIXER_PRIO, 0, 0, 0, 0);
        rp = (s32)NC(G, getp, th, (u64)&rb, 0, 0, 0, 0);
    }
    if (rc == 0 && rp == 0 && rb == F2_MIXER_PRIO) {
        printf("AUDIO F2: mixer priority %d (fixed; created %d; set rc 0x0, read back %d rc 0x0)\n", F2_MIXER_PRIO, (int)base, (int)rb);
        return;
    }
    s32 rc2 = -1, rb2 = -1;
    if (rc == 0 && base >= 0) {                     /* it moved but did not read back as asked: put the created value back */
        rc2 = (s32)NC(G, setp, th, (u64)(s64)base, 0, 0, 0, 0);
        (void)NC(G, getp, th, (u64)&rb2, 0, 0, 0, 0);
    }
    printf("AUDIO F2: mixer priority %d NOT taken (Setprio %s, Getprio %s; created %d rc 0x%x; set rc 0x%x, read back %d rc 0x%x; "
           "put back rc 0x%x, read back %d) -- the mixer stays as created\n", F2_MIXER_PRIO, setp ? "resolved" : "NOT resolved",
           getp ? "resolved" : "NOT resolved", (int)base, (unsigned)r0, (unsigned)rc, (int)rb, (unsigned)rp, (unsigned)rc2, (int)rb2);
}

static void *audio_thread(void *arg) {
    (void)arg;
    /* 6-grain prefill at zero volume is unnecessary for a UI: the first
       submits block on an empty queue and return quickly. */
    while (!A.stop) {
        mix_grain();
        if (plat_audio_submit(A.grain) != PLAT_AUD_OK) {
            /* port gone: back off instead of spinning */
            if (A.usleep) NC(A.G, A.usleep, 5000, 0, 0, 0, 0, 0);
        }
    }
    A.done = 1;
    return 0;
}

int amix_start(void *G, void *D, const asset_pcm_t *music, const asset_pcm_t *const sfx[AMIX_SFX_N]) {
    A.G = G; A.music = music; A.mpos = 0;
    for (int i = 0; i < AMIX_SFX_N; i++) A.sfx[i] = sfx ? sfx[i] : 0;
    for (int v = 0; v < 4; v++) A.voices[v].active = 0;
    /* defaults: music ~28 % (72/256), SFX ~86 % (220/256); music fades in */
    A.music_vol = 72; A.sfx_vol = 220; A.music_mute = 0; A.sfx_mute = 0;
    A.fade_out = 0; A.gain_q16 = 0;
    A.stop = 0; A.done = 0; A.grains = 0; A.mode = AMIX_OFF;
    A.usleep = resolve_sym(G, D, LIBKERNEL_HANDLE, "sceKernelUsleep");

    if (plat_audio_handle() < 0) return A.mode;     /* port never opened */

    void *create = resolve_sym(G, D, LIBKERNEL_HANDLE, "scePthreadCreate");
    if (create) {
        A.thread = 0;
        s32 rc = (s32)NC(G, create, (u64)&A.thread, 0, (u64)audio_thread, 0, (u64)"luaport_ui_audio", 0);
        if (rc == 0 && A.thread) { A.mode = AMIX_THREADED; d1_thread_note(G, D, A.thread); f2_fix(G, D, A.thread); return A.mode; }   /* V1_C7 D1; FDX F2 */
    }
    A.mode = AMIX_MAINTHREAD;
    return A.mode;
}

int amix_mode(void) { return A.mode; }

void amix_play(int id) {
    if (A.mode == AMIX_OFF || id < 0 || id >= AMIX_SFX_N || !A.sfx[id] || A.sfx_mute) return;
    for (int v = 0; v < 4; v++) {
        voice_t *vo = &A.voices[v];
        if (vo->active) continue;
        vo->pcm = A.sfx[id]->pcm; vo->frames = A.sfx[id]->frames; vo->pos = 0;
        __atomic_store_n(&vo->active, 1, __ATOMIC_RELEASE);
        return;
    }
}

void amix_set_music_vol(int v) { A.music_vol = v < 0 ? 0 : v > 256 ? 256 : v; }
void amix_set_sfx_vol(int v)   { A.sfx_vol   = v < 0 ? 0 : v > 256 ? 256 : v; }
void amix_set_music_mute(int m){ A.music_mute = !!m; }
void amix_set_sfx_mute(int m)  { A.sfx_mute   = !!m; }
int  amix_music_vol(void)  { return A.music_vol; }
int  amix_sfx_vol(void)    { return A.sfx_vol; }
int  amix_music_mute(void) { return A.music_mute; }
int  amix_sfx_mute(void)   { return A.sfx_mute; }
u64  amix_grains(void)     { return A.grains; }

void amix_pump(void) {
    if (A.mode != AMIX_MAINTHREAD) return;
    mix_grain();
    plat_audio_submit(A.grain);
}

void amix_stop(void *G, void *D) {
    (void)D;
    if (A.mode != AMIX_THREADED) { A.mode = AMIX_OFF; return; }
    /* 1. gentle fade-out: the thread ramps the music gain to 0 over ~0.5 s;
          wait for it (bounded at ~0.8 s even if a submit stalls). */
    A.fade_out = 1;
    for (int i = 0; i < 160 && A.gain_q16 > 0; i++)
        if (A.usleep) NC(G, A.usleep, 5000, 0, 0, 0, 0, 0);
    /* 2. stop the thread; it is at most one blocking submit (~5.3 ms) away. */
    A.stop = 1;
    for (int i = 0; i < 40 && !A.done; i++)
        if (A.usleep) NC(G, A.usleep, 5000, 0, 0, 0, 0, 0);
    A.mode = AMIX_OFF;
}

/* G5: reclaim the mixer thread. Returns the scePthreadJoin result (0 = joined,
   stack and thread object released), AMIX_JOIN_NONE when no thread was ever
   started or it was joined already, AMIX_JOIN_RUNNING when amix_stop() did not
   see `done` (the thread is still inside a blocking submit; joining would wait
   on it, so it is left alone and reported), AMIX_JOIN_NOSYM when
   scePthreadJoin cannot be resolved. `done` is written by the thread function
   as its last statement, so a join after `done` completes as soon as libkernel
   finishes the thread's exit path -- a few microseconds, never a hand-off
   stall. The handle is cleared after a successful join so a second call is a
   no-op. */
int amix_join(void *G, void *D) {
    if (!A.thread) return AMIX_JOIN_NONE;
    if (!A.done) return AMIX_JOIN_RUNNING;
    void *join = resolve_sym(G, D, LIBKERNEL_HANDLE, "scePthreadJoin");
    if (!join) return AMIX_JOIN_NOSYM;
    s32 rc = (s32)NC(G, join, A.thread, 0, 0, 0, 0, 0);
    if (rc == 0) A.thread = 0;
    return rc;
}

int amix_thread_pending(void) { return A.thread != 0; }
