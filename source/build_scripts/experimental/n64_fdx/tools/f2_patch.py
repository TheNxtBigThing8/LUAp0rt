#!/usr/bin/env python3
"""LUAp0rt FDX F2 -- the frontend mixer thread at a fixed priority 600 (Claude Opus 5.5, 2026-12-04). EXPERIMENTAL.

Evidence (n64_fdx/R2F_HW1_EAR_CORRELATION.md, R2F hardware session 2026-12-04, R2's F1 A/B 700 / 600 in every visit):
right after each N64 game the frontend mixer at 700 (as created, tied with the drawing thread) was late in 7-11 % of its
port submits (39-214 per 10 s) and the operator heard crackle; before any game and after PS1 / SNES / GBA it was clean at
both priorities. The one post-N64 window at 600 was on time at once (1877 submits, 0 late). The menu kept its frame rate
at 600. 600 is the N64 sound worker's value on the same sound port (hardware-proven since R3).

F2 replaces F1's alternation with ONE request per frontend visit: right after the mixer thread is created, the main
thread sets it to 600 with scePthreadSetprio and reads it back. If the request is refused or does not read back, the
mixer stays at (or is put back to) the priority it was created with, and the line says so. Nothing mixed, queued,
buffered or timed changes; no CPU mask; no other thread. main.c is not touched (no per-window tick).

Counted, exact text edit on V1_C7's D1-STAGED audio_mix.c (v1_c7/tools/d1_patch.py output; the sealed originals are only read):
  Y1  the F2 function f2_fix (before audio_thread)
  Y2  amix_start: f2_fix(G, D, A.thread) after D1's thread note (the mixer thread was just created)
Usage: f2_patch.py --mixer FILE"""
import argparse, os, sys

Y1 = ('static void *audio_thread(void *arg) {\n',
      '/* LUAp0rt FDX F2 (staged by n64_fdx/tools/f2_patch.py): the mixer thread runs at 600, the N64 sound worker\'s value on the\n'
      '   same port, instead of the 700 it is created with (tied with the drawing thread). Set ONCE per frontend visit, right\n'
      '   after the thread is created, and read back; refused or not taken -> the created value stays (or is put back), logged.\n'
      '   Only this thread\'s priority changes; its CPU mask and everything it does stay. */\n'
      '#define F2_MIXER_PRIO 600\n'
      'static void f2_fix(void *G, void *D, u64 th)\n'
      '{\n'
      '    s32 base = -1, r0 = -1, rc = -1, rb = -1, rp = -1;\n'
      '    void *setp = resolve_sym(G, D, LIBKERNEL_HANDLE, "scePthreadSetprio");\n'
      '    void *getp = resolve_sym(G, D, LIBKERNEL_HANDLE, "scePthreadGetprio");\n'
      '    if (getp && th) r0 = (s32)NC(G, getp, th, (u64)&base, 0, 0, 0, 0);\n'
      '    if (setp && getp && th && r0 == 0) {\n'
      '        rc = (s32)NC(G, setp, th, (u64)(s64)F2_MIXER_PRIO, 0, 0, 0, 0);\n'
      '        rp = (s32)NC(G, getp, th, (u64)&rb, 0, 0, 0, 0);\n'
      '    }\n'
      '    if (rc == 0 && rp == 0 && rb == F2_MIXER_PRIO) {\n'
      '        printf("AUDIO F2: mixer priority %d (fixed; created %d; set rc 0x0, read back %d rc 0x0)\\n", F2_MIXER_PRIO, (int)base, (int)rb);\n'
      '        return;\n'
      '    }\n'
      '    s32 rc2 = -1, rb2 = -1;\n'
      '    if (rc == 0 && base >= 0) {                     /* it moved but did not read back as asked: put the created value back */\n'
      '        rc2 = (s32)NC(G, setp, th, (u64)(s64)base, 0, 0, 0, 0);\n'
      '        (void)NC(G, getp, th, (u64)&rb2, 0, 0, 0, 0);\n'
      '    }\n'
      '    printf("AUDIO F2: mixer priority %d NOT taken (Setprio %s, Getprio %s; created %d rc 0x%x; set rc 0x%x, read back %d rc 0x%x; "\n'
      '           "put back rc 0x%x, read back %d) -- the mixer stays as created\\n", F2_MIXER_PRIO, setp ? "resolved" : "NOT resolved",\n'
      '           getp ? "resolved" : "NOT resolved", (int)base, (unsigned)r0, (unsigned)rc, (int)rb, (unsigned)rp, (unsigned)rc2, (int)rb2);\n'
      '}\n'
      '\n'
      'static void *audio_thread(void *arg) {\n')
Y2 = ('        if (rc == 0 && A.thread) { A.mode = AMIX_THREADED; d1_thread_note(G, D, A.thread); return A.mode; }   /* V1_C7 D1 */\n',
      '        if (rc == 0 && A.thread) { A.mode = AMIX_THREADED; d1_thread_note(G, D, A.thread); f2_fix(G, D, A.thread); return A.mode; }   /* V1_C7 D1; FDX F2 */\n')


def apply(path, edits, tag):
    b = open(path, "rb").read().decode("utf-8")
    crlf = "\r\n" in b
    s = b.replace("\r\n", "\n") if crlf else b
    for old, new in edits:
        n = s.count(old)
        if n != 1: sys.exit(f"FAIL: {tag} {os.path.basename(path)}: expected 1 match, found {n}: {old[:80]!r}")
        s = s.replace(old, new)
    if crlf: s = s.replace("\n", "\r\n")
    open(path, "wb").write(s.encode("utf-8"))
    print(f"  {tag} {os.path.basename(path)}: {len(edits)} edit(s){' (CRLF kept)' if crlf else ''}")
    return len(edits)


def main():
    ap = argparse.ArgumentParser(); ap.add_argument("--mixer", required=True)
    a = ap.parse_args()
    print(f"FDX F2 edits: {apply(a.mixer, [Y1, Y2], 'F2-MIX')} applied")


if __name__ == "__main__":
    main()
