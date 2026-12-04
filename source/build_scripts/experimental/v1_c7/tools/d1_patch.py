#!/usr/bin/env python3
"""LUAp0rt V1_C7 -- D1, the sound-port deadline diagnostics (Claude Opus 5.5, 2026-12-01). DIAGNOSTIC ONLY: nothing that
is played, mixed, queued or timed changes. Counted, exact text edits on STAGED copies; the originals are only read and
any mismatch stops the build. Line endings of each source are kept.

  --runtime OUT   native/runtime_patch/audio.c (the ONE controlled runtime sound file: frontend, N64, SNES, GBA) ->
                  OUT/audio.c + OUT/luaport_d1_meter.h:
                    R1 the meter's clock (sceKernelReadTsc / sceKernelGetTscFrequency) resolved with the port's symbols;
                       one line "AUDIO D1: port deadline meter ON (TSC .. Hz)"
                    R2 plat_audio_submit: the clock read before and after the blocking port call, d1_note() -- the
                       producer (mixer thread / N64 sound worker / SNES main loop) only adds to counters, never prints
                    R3 plat_audio_detach / plat_audio_shutdown: "AUDIO D1 SESSION: ..." -- this image's whole run (the
                       main thread, after the producer stopped)
                    R4 plat_audio_d1_tick(who, every): a window line "AUDIO D1 <who>: ..." every <every> calls, for a
                       consumer's own periodic report (main thread)
  --mixer OUT     native/runtime_patch/audio_mix.c (the frontend mixer, G5 controlled copy) -> OUT/audio_mix.c:
                    M1 at amix_start, on the main thread: the scheduler's view of the new mixer thread and of the main
                       (drawing) thread -- priority and CPU affinity, read only ("AUDIO D1: ... thread ...")
  --fe-main FILE  the composed frontend main.c (Fable's FE4 + the backend S4 patch), edited in place in the build stage:
                    F1 perf_frame: plat_audio_d1_tick("FRONTEND", 10) -- one window line every 10 PERF windows (~10 s)
The N64 tick (D1-MAIN) is in n64/tools/c7_n64_edits.py. The SNES uses its existing, hardware-run SNES-A1 timing
diagnostics (SNES_A1_DIAG=1: per 600 frames the longest core frame, flip wait and gap between two submits) plus R3;
its main.c is not edited.
"""
import argparse, os, shutil, sys

HERE = os.path.dirname(os.path.abspath(__file__)); V7 = os.path.normpath(os.path.join(HERE, ".."))
ROOT = os.path.normpath(os.path.join(V7, "..", ".."))
RT_AUDIO = os.path.join(ROOT, "native", "runtime_patch", "audio.c")
RT_MIX = os.path.join(ROOT, "native", "runtime_patch", "audio_mix.c")
METER = os.path.join(V7, "runtime", "luaport_d1_meter.h")

R = [
    ('#include <stdio.h>\n',
     '#include <stdio.h>\n'
     '\n'
     '/* V1_C7 D1 (diagnostic only; nothing played changes): the PS5 port deadline meter, luaport_d1_meter.h. The two log\n'
     '   texts live in .data on the console (the N64 image\'s code must end below 0xB0000); -DC7_FMT_LITERAL compiles them as\n'
     '   literals so gcc checks the formats (tests/d1_meter_test.sh). */\n'
     '#include "luaport_d1_meter.h"\n'
     '#define D1F_LINE "AUDIO D1 %s: port submits %llu, no wait %llu; gaps over 5.3 ms %llu, over 10.7 ms %llu (excess %llu us); longest gap %llu us\\n"\n'
     '#define D1F_ON "AUDIO D1: port deadline meter ON (TSC %llu Hz)\\n"\n'
     '#ifdef C7_FMT_LITERAL\n'
     '#define D1S(x) x\n'
     '#else\n'
     '#define D1S(x) d1s_##x\n'
     'static char d1s_D1F_LINE[] = D1F_LINE, d1s_D1F_ON[] = D1F_ON;\n'
     '#endif\n'
     'static struct d1_meter D1M;\n'
     'static void *d1_tsc;                                  /* sceKernelReadTsc; NULL = the meter is off */\n'
     'static __attribute__((noinline)) d1u64 d1_now(void *g) { return (d1u64)NC(g, d1_tsc, 0, 0, 0, 0, 0, 0); }\n'
     'static void d1_print(const char *who, const struct d1_counts *c, d1u64 mx)\n'
     '{\n'
     '    printf(D1S(D1F_LINE), who, c->calls, c->nowait, c->late1, c->late2, d1_us(&D1M, c->excess), d1_us(&D1M, mx));\n'
     '}\n'
     'void plat_audio_d1_tick(const char *who, unsigned every)   /* a consumer\'s main thread, from its own periodic report */\n'
     '{\n'
     '    struct d1_counts w;\n'
     '    d1u64 mx;\n'
     '    if (!D1M.hz || ++D1M.ticks < every) return;\n'
     '    D1M.ticks = 0u;\n'
     '    mx = d1_window(&D1M, &w);\n'
     '    d1_print(who, &w, mx);\n'
     '}\n'
     'static void d1_session(void)                          /* the main thread, after the producer has stopped */\n'
     '{\n'
     '    struct d1_counts t;\n'
     '    d1u64 mx;\n'
     '    if (!D1M.hz) return;\n'
     '    mx = d1_total(&D1M, &t);\n'
     '    d1_print("SESSION", &t, mx);\n'
     '}\n'),
    ('    return PLAT_AUD_OK;\n}\n\nint plat_audio_init(void *G, void *D) {\n',
     '    if (!D1M.hz) {                                    /* V1_C7 D1: the meter\'s clock, once per image */\n'
     '        void *f = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelGetTscFrequency");\n'
     '        d1u64 hz;\n'
     '        d1_tsc = SYM(G, D, LIBKERNEL_HANDLE, "sceKernelReadTsc");\n'
     '        hz = (f && d1_tsc) ? (d1u64)NC(G, f, 0, 0, 0, 0, 0, 0) : 0u;\n'
     '        if (hz >= 1000000u) { d1_init(&D1M, hz); printf(D1S(D1F_ON), hz); } else d1_tsc = 0;   /* no clock: no D1 lines */\n'
     '    }\n'
     '    return PLAT_AUD_OK;\n}\n\nint plat_audio_init(void *G, void *D) {\n'),
    ('    rc = (s32)NC(A.gadget, A.aud_out, (u64)A.handle, (u64)grain, 0, 0, 0, 0);\n\n    A.submitted++;\n',
     '    {\n'
     '        d1u64 t0 = d1_tsc ? d1_now(A.gadget) : 0u;    /* V1_C7 D1 */\n'
     '        rc = (s32)NC(A.gadget, A.aud_out, (u64)A.handle, (u64)grain, 0, 0, 0, 0);\n'
     '        if (d1_tsc) d1_note(&D1M, t0, d1_now(A.gadget));\n'
     '    }\n\n    A.submitted++;\n'),
    ('    (void)plat_audio_flush();\n    printf("AUDIO: handle %d DETACHED',
     '    (void)plat_audio_flush();\n    d1_session();                                     /* V1_C7 D1 */\n    printf("AUDIO: handle %d DETACHED'),
    ('        (void)plat_audio_flush();\n        rc = (s32)NC(A.gadget, A.aud_close,',
     '        (void)plat_audio_flush();\n        d1_session();                                 /* V1_C7 D1 */\n        rc = (s32)NC(A.gadget, A.aud_close,'),
]
M = [
    ('#include "luaport_audio_ext.h"\n',
     '#include "luaport_audio_ext.h"\n'
     '#include <stdio.h>\n'
     '\n'
     '/* V1_C7 D1 (diagnostic only): the scheduler\'s view of the new mixer thread and of the main (drawing) thread, read once\n'
     '   per frontend entry on the main thread. The main thread is the one every consumer image ran on, so its mask also shows\n'
     '   that a consumer\'s pin (the N64\'s M3) was given back across the hand-over. Nothing is changed. */\n'
     'static void d1_thread_note(void *G, void *D, u64 mixer)\n'
     '{\n'
     '    void *self = resolve_sym(G, D, LIBKERNEL_HANDLE, "scePthreadSelf");\n'
     '    void *ga = resolve_sym(G, D, LIBKERNEL_HANDLE, "scePthreadGetaffinity");\n'
     '    void *gp = resolve_sym(G, D, LIBKERNEL_HANDLE, "scePthreadGetprio");\n'
     '    u64 th[2];\n'
     '    th[0] = mixer; th[1] = self ? (u64)NC(G, self, 0, 0, 0, 0, 0, 0) : 0u;\n'
     '    for (int i = 0; i < 2; i++) {\n'
     '        u64 m = 0; s32 p = -1, ra = -1, rp = -1;\n'
     '        if (ga && th[i]) ra = (s32)NC(G, ga, th[i], (u64)&m, 0, 0, 0, 0);\n'
     '        if (gp && th[i]) rp = (s32)NC(G, gp, th[i], (u64)&p, 0, 0, 0, 0);\n'
     '        printf("AUDIO D1: %s thread priority %d (rc 0x%x), CPU affinity 0x%llx (rc 0x%x)\\n", i ? "main (drawing)" : "mixer",\n'
     '               (int)p, (unsigned)rp, (unsigned long long)m, (unsigned)ra);\n'
     '    }\n'
     '}\n'),
    ('        if (rc == 0 && A.thread) { A.mode = AMIX_THREADED; return A.mode; }\n',
     '        if (rc == 0 && A.thread) { A.mode = AMIX_THREADED; d1_thread_note(G, D, A.thread); return A.mode; }   /* V1_C7 D1 */\n'),
]
F = [
    ('           (unsigned long)(p->diag_us / p->n), (unsigned)p->diag_frames);   /* REV3.13u2: diag = overlay draw time averaged over the window (part of panels); diag_frames = frames it was drawn on */\n',
     '           (unsigned long)(p->diag_us / p->n), (unsigned)p->diag_frames);   /* REV3.13u2: diag = overlay draw time averaged over the window (part of panels); diag_frames = frames it was drawn on */\n'
     '    { extern void plat_audio_d1_tick(const char *, unsigned); plat_audio_d1_tick("FRONTEND", 10u); }   /* V1_C7 D1: the port deadline, every 10 PERF windows */\n'),
]


def apply(src, dst, edits, tag):
    b = open(src, "rb").read().decode("utf-8")
    crlf = "\r\n" in b
    s = b.replace("\r\n", "\n") if crlf else b
    for old, new in edits:
        n = s.count(old)
        if n != 1:
            sys.exit(f"FAIL: {tag} {os.path.basename(src)}: expected 1 match, found {n}: {old[:80]!r}")
        s = s.replace(old, new)
    if crlf: s = s.replace("\n", "\r\n")
    open(dst, "wb").write(s.encode("utf-8"))
    print(f"  {tag} {os.path.basename(dst)}: {len(edits)} edit(s){' (CRLF kept)' if crlf else ''}")
    return len(edits)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--runtime"); ap.add_argument("--mixer"); ap.add_argument("--fe-main")
    a = ap.parse_args()
    n = 0
    if a.runtime:
        os.makedirs(a.runtime, exist_ok=True)
        n += apply(RT_AUDIO, os.path.join(a.runtime, "audio.c"), R, "D1-RT")
        shutil.copy2(METER, os.path.join(a.runtime, "luaport_d1_meter.h"))
    if a.mixer:
        os.makedirs(a.mixer, exist_ok=True)
        n += apply(RT_MIX, os.path.join(a.mixer, "audio_mix.c"), M, "D1-MIX")
    if a.fe_main:
        n += apply(a.fe_main, a.fe_main, F, "D1-FE")
    if not n: sys.exit("nothing to do")
    print(f"V1_C7 D1 edits: {n} applied")


if __name__ == "__main__":
    main()
