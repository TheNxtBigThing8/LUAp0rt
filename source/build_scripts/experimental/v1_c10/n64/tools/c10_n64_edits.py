#!/usr/bin/env python3
"""LUAp0rt V1_C10 -- the N64 adapter edits (Claude Opus 5.5, 2026-12-02): V1_C9's (N2a + N2c, no N3; v1_c9/n64/tools/
c9_n64_edits.py, sealed, imported and applied unchanged) plus the V1_C10 performance switch's adapter side.

  SCHEDULE (n64_softrdp.c). SoftRDP's sr_perf_set_mask (c10_softrdp_edits.py) is driven from the adapter:
    console: the hardware A / B / A. Mask 0 (A = V1_C9's rendering) for frames 1..N64_SR_PERF_ABA, E1 for the next
             N64_SR_PERF_ABA frames (B), mask 0 again after (A2). N64_SR_PERF_ABA defaults to 7200 (2 minutes at 60 VI/s,
             as V1_C8's N3 A / B / A) and must be a multiple of the 1800-frame log window: the switch is made only at a
             window boundary (n64sr_perf_window, called by main.c after the window's PROFILE / PACING lines), so every
             window runs one mask. N64_SR_PERF_ABA 0 = a fixed mask, N64_SR_PERF_FIXED (default 0).
    PC:      mask 0 unless asked: N64_SR_PERF=m (fixed mask m) or N64_SR_PERF_ABA=n (A / B / A with n VI frames per
             phase, a multiple of the PC window N64_SR_PERF_WINDOW, default 300); the PC windows run from ctl_frame.
  READ-BACK. Each window prints the mask it ran with (read back from SoftRDP) and the spans SoftRDP counted on its
    threads (LOD spans; of them, spans that took E1) -- "N64 SR PERF: frames a-b: phase B, mask 1 (E1 on), LOD spans
    ..., E1 spans ... (99.99 %)": the evidence that B really ran E1 and A / A2 really did not.
  The switch reaches SoftRDP in stream order at the next command segment cut (see c10_softrdp_edits.py); a segment cut
  before it, still rendering on the executor, finishes with its own mask -- its spans may be counted in the next window.

INSERT-ONLY with /*<C10*/ ... /*C10>*/ markers (V1_C9's keep theirs); `--prove` strips both back to V1_C6's staged source
byte for byte.
Usage: c10_n64_edits.py --stage DIR [--console] [--pc-thr SRC OUT] | --prove ORIGINAL_DIR EDITED_DIR"""
import argparse, importlib.util, os, re, sys

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
_s = importlib.util.spec_from_file_location("c9_n64_edits", os.path.normpath(os.path.join(HERE, "..", "..", "..", "v1_c9", "n64", "tools", "c9_n64_edits.py")))
C9 = importlib.util.module_from_spec(_s); _s.loader.exec_module(C9)
C8, C7 = C9.C8, C9.C7
L, R = "/*<C10*/", "/*C10>*/"
MARKED = re.compile(re.escape(L) + r".*?" + re.escape(R), re.S)


def ins(anchor, text):
    return (anchor, L + text + R)


BLOCK = r'''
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
static struct { uint32_t aba, fixed, mask, from, pc_window; uint64_t lod, e1; } c10;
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
'''
# c10_close needs the counts at RomOpen: kept apart from the window baseline.
BLOCK = BLOCK.replace("uint64_t lod, e1; } c10;", "uint64_t lod, e1, lod_open, e1_open; } c10;").replace(
    "    sr_perf_counts(&c10.lod, &c10.e1);\n    c10_apply(c10_schedule(0));\n",
    "    sr_perf_counts(&c10.lod, &c10.e1);\n    c10.lod_open = c10.lod; c10.e1_open = c10.e1;\n    c10_apply(c10_schedule(0));\n")

ADAPTER = [
    ins("uint32_t n64sr_ctl_forced = 0;                      /* PC tests: 1 = executor only, 2 = inline only, 0 = adaptive */\n", BLOCK),
    ins("    ctl.frame++; if (ctl.mode) ctl.frames_inline++;\n", r'''#ifdef N64_SR_PC
    if (c10.pc_window && ctl.frame % c10.pc_window == 0u) n64sr_perf_window(ctl.frame);   /* LUAp0rt V1_C10: PC windows */
#endif
'''),
    ins("    ctl_reset();\n", "    c10_open();                                      /* LUAp0rt V1_C10 */\n"),
    ins('           n64sr_ctl_forced ? (n64sr_ctl_forced == 2u ? " (forced inline)" : " (forced executor)") : "");\n',
        "    c10_close();                                     /* LUAp0rt V1_C10 */\n"),
]
MAIN = [
    ins("                else if (frames == 60u) { prof_start(); pf_prev_frame = frames; pacing_start(frames); }   /* the first window starts after boot */\n",
        "                if (frames >= 60u) { void n64sr_perf_window(uint32_t); n64sr_perf_window(frames); }   /* LUAp0rt V1_C10: the window's mask; A / B / A switch */\n"),
]


def strip(s):
    return C9.MARKED.sub("", MARKED.sub("", s))


def prove(orig_dir, new_dir):
    bad = n = k = k9 = 0
    for f in sorted(os.listdir(new_dir)):
        p = os.path.join(new_dir, f); o = os.path.join(orig_dir, f)
        if not os.path.isfile(p): continue
        s = open(p, "rb").read().decode("utf-8", "surrogateescape")
        m, m9 = len(MARKED.findall(s)), len(C9.MARKED.findall(s))
        if not m and not m9 and L not in s and R not in s:
            if f == "Makefile" and os.path.isfile(o) and open(o, "rb").read() != open(p, "rb").read():
                print(f"  note  {f}: V1_C7's D1 Makefile edit (console only; a replacement, as in V1_C7-V1_C9)"); continue
            if os.path.isfile(o) and open(o, "rb").read() != open(p, "rb").read():
                print(f"  FAIL  {f}: changed without markers"); bad += 1
            continue
        if not os.path.isfile(o): print(f"  FAIL  {f}: not in the original"); bad += 1; continue
        n += 1; k += m; k9 += m9; st = strip(s)
        same = st.encode("utf-8", "surrogateescape") == open(o, "rb").read() and L not in st and R not in st
        print(f"  {'ok  ' if same else 'FAIL'}  {f}: {m} V1_C10 + {m9} V1_C9 marked insertion(s); minus them = the original "
              f"{'byte for byte' if same else 'DIFFERS'}")
        bad += 0 if same else 1
    print(f"V1_C10 N64 INSERT-ONLY PROOF: {n} file(s), {k} V1_C10 + {k9} V1_C9 insertion(s): {'PASS' if not bad and n else 'FAIL'}")
    return 1 if bad or not n else 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--stage"); ap.add_argument("--console", action="store_true"); ap.add_argument("--pc-thr", nargs=2); ap.add_argument("--prove", nargs=2)
    a = ap.parse_args()
    if a.prove: return prove(*a.prove)
    n9 = n = 0
    if a.pc_thr:                                     # V1_C9's PC thread shim, exactly as c9_n64_edits.py stages it
        src, out = a.pc_thr
        open(out, "w", encoding="utf-8", newline="\n").write(open(src, encoding="utf-8").read())
        n9 += C7.apply(out, C7.PC_THR, "PC-THR (V1_C7's)")
        n9 += C7.apply(out, C8.PC_SETPRIO, "PC-THR (V1_C8's)")
    if a.stage:                                      # V1_C9's edits (c9_n64_edits.py main(), same order), then V1_C10's
        n9 += C8.apply(os.path.join(a.stage, "sr_threads_luaport.c"), C9.THR, "N2a")
        n9 += C8.apply(os.path.join(a.stage, "n64_aq.c"), C9.AQ, "N2c")
        n9 += C8.apply(os.path.join(a.stage, "n64_aq.h"), C9.HDR, "HDR")
        n9 += C8.apply(os.path.join(a.stage, "main.c"), C9.MAIN, "N2W")
        if a.console:
            n9 += C7.apply(os.path.join(a.stage, "Makefile"), C7.MK, "D1-MK (V1_C7's)")
        n += C8.apply(os.path.join(a.stage, "n64_softrdp.c"), ADAPTER, "C10-SW")
        n += C8.apply(os.path.join(a.stage, "main.c"), MAIN, "C10-WIN")
    if not n9 and not n: sys.exit("nothing to do")
    print(f"V1_C9 N64 edits: {n9} applied")
    print(f"V1_C10 N64 edits: {n} applied")


if __name__ == "__main__":
    sys.exit(main())
