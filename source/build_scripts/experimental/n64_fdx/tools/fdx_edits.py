#!/usr/bin/env python3
"""LUAp0rt FDX -- fixed DX, the successor to the sealed R2F (Claude Opus 5.5, 2026-12-04). EXPERIMENTAL; PC only until approved.

R2F's edits (n64_r2f/tools/r2f_edits.py, sealed, run unchanged -- it applies R2's, R1's, V1_C10's and V1_C9's) plus FDX's
7 marked edits, all in the adapter's n64_softrdp.c (R2's phase block). Nothing else changes: SoftRDP is R2F's, every other
adapter file is R2F's. Evidence: n64_r2f/hw/R2F_HW_SESSION_HANDOFF.md and n64_fdx/R2F_HW1_EAR_CORRELATION.md (2026-12-04:
DX was the fastest or equal-fastest phase on every screen and the only one with no sound-ring gaps on MK4; the operator
heard MK4 clean exactly in D / DX).

  F1  FDX_CYCLE: 1 on the PC (the benchmark cycle stays available to PC tests with N64_R2_CYCLE=1), 0 on the console
  F2  r2_want: the cycle step only when FDX_CYCLE -- on the console the cycle code is compiled out
  F3  r2_open (console): one fixed phase, DX, for the whole session (was: the benchmark cycle A, C, R2, D, DX, R2)
  F4  r2_open (PC): with no N64_R2_PHASE the phase is DX, as on the console (was: A)
  F5  r2_open (PC): R2 on by default, as on the console (was: only when asked), so a PC run without phase variables runs
      the console's default path
  F6  r2_open: the session's first line names the fixed phase (the cycle's text is compiled out on the console)
  F7  r2_open: one record line, "N64 FDX: ...", naming the phase and its fallbacks

Unchanged (R1 / R2 / R2F, sealed): a refused placement latches A for the session (V1_C10's placement, display path off,
3 lanes, renderer mask E1 only); lane 3's priority not taken keeps DX on 3 lanes; CPUs 6 and 7 are never requested; no new
thread, no new priority or affinity request; GBA, SNES and PS1 are not built here.

Edits are marked /*<FDX*/ ... /*FDX>*/. --prove-r2f undoes the marked replacements, strips the insertions and shows the
result is R2F's stage byte for byte.
Usage: fdx_edits.py --stage DIR [--console] [--pc-thr SRC OUT] | --prove-r2f R2F_DIR FDX_DIR"""
import argparse, os, re, subprocess, sys

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
R2F_SCRIPT = os.path.normpath(os.path.join(HERE, "..", "..", "n64_r2f", "tools", "r2f_edits.py"))
L, R = "/*<FDX*/", "/*FDX>*/"
MARKED = re.compile(re.escape(L) + r".*?" + re.escape(R), re.S)


def ins(anchor, text): return ("ins", anchor, text)
def rep(old, new): return ("rep", old, new)


SW = [
    ins("#ifndef N64_R2_CYCLE\n#define N64_R2_CYCLE 1\n#endif\n",
        "/* LUAp0rt FDX (n64_fdx/tools/fdx_edits.py): the console runs ONE fixed phase, DX, for the whole session -- no benchmark\n"
        " * cycle. The PC keeps the cycle for tests (N64_R2_CYCLE=1); on the console FDX_CYCLE is 0 and the cycle code is dead. */\n"
        "#ifdef N64_SR_PC\n#define FDX_CYCLE 1\n#else\n#define FDX_CYCLE 0\n#endif\n"),
    rep("    else if (r2w.cycle && now - r2w.t_phase >= r1w.phase_ticks) {\n",
        "    else if (FDX_CYCLE && r2w.cycle && now - r2w.t_phase >= r1w.phase_ticks) {   /* LUAp0rt FDX: never on the console */\n"),
    rep("r2w.on = 1; r2w.cycle = N64_R2_CYCLE; r2w.fixed = R2P_A;",
        "r2w.on = 1; r2w.cycle = 0; r2w.fixed = R2P_DX;   /* LUAp0rt FDX: one fixed phase, DX (placement C + zero-copy + "
        "present worker + lane 3 + X1 / X2) */"),
    rep("        r2w.fixed = !p ? R2P_A :", "        r2w.fixed = !p ? R2P_DX :"),
    rep("        r2w.on = p || r2w.cycle;\n",
        "        r2w.on = 1;                                  /* LUAp0rt FDX: on by default (DX), as on the console */\n"),
    rep("\n           r2w.cycle ? ", "\n           FDX_CYCLE && r2w.cycle ? "),
    ins(": r2_phname[r2w.fixed]);\n",
        "    if (!r2w.cycle)\n"
        "        printf(\"N64 FDX: one fixed phase for the whole session, %s (no benchmark cycle)%s\\n\", r2_phname[r2w.fixed],\n"
        "               r2w.fixed == R2P_DX ? \": placement C, zero-copy hand-off + present worker, render lane 3 at 650, X1 + X2; \"\n"
        "                                    \"fallbacks: a refused placement -> A (V1_C10's) for the session, lane 3 not taken -> 3 lanes\" : \"\");\n"),
]


def apply_list(path, edits, tag):
    s = open(path, encoding="utf-8").read()
    for kind, a, b in edits:
        n = s.count(a)
        if n != 1:
            sys.exit(f"FAIL: {tag} {os.path.basename(path)}: expected 1 match, found {n}: {a[:90]!r}")
        s = s.replace(a, a + L + b + R) if kind == "ins" else s.replace(a, L + b + R)
    open(path, "w", encoding="utf-8", newline="\n").write(s)
    k = sum(1 for e in edits if e[0] == "ins")
    print(f"  {tag} {os.path.basename(path)}: {k} insertion(s), {len(edits) - k} marked replacement(s)")
    return len(edits)


def undo(text, edits):
    for kind, a, b in reversed(edits):
        if kind == "rep":
            if text.count(L + b + R) != 1: return None
            text = text.replace(L + b + R, a)
    return MARKED.sub("", text)


def prove(ref_dir, new_dir):
    bad = k = 0; seen = set()
    for f in sorted(os.listdir(new_dir)):
        p = os.path.join(new_dir, f)
        if not os.path.isfile(p): continue
        seen.add(f); o = os.path.join(ref_dir, f)
        if not os.path.isfile(o): print(f"  FAIL  {f}: not in the reference stage"); bad += 1; continue
        s = open(p, "rb").read().decode("utf-8", "surrogateescape")
        m = len(MARKED.findall(s)); k += m
        u = undo(s, SW if f == "n64_softrdp.c" else [])
        same = u is not None and u.encode("utf-8", "surrogateescape") == open(o, "rb").read() and L not in u and R not in u
        if m or not same:
            print(f"  {'ok  ' if same else 'FAIL'}  {f}: {m} FDX edit(s); undone = R2F's {'byte for byte' if same else 'DIFFERS'}")
        if m and f != "n64_softrdp.c": print(f"  FAIL  {f}: FDX edits outside n64_softrdp.c"); bad += 1
        bad += 0 if same else 1
    for f in sorted(os.listdir(ref_dir)):
        if os.path.isfile(os.path.join(ref_dir, f)) and f not in seen: print(f"  FAIL  {f}: missing"); bad += 1
    ok = not bad and k == len(SW)
    print(f"FDX ADAPTER (vs R2F) PROOF: {len(seen)} file(s), {k} FDX edit(s): {'PASS' if ok else 'FAIL'}")
    return 0 if ok else 1


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--stage"); ap.add_argument("--console", action="store_true"); ap.add_argument("--pc-thr", nargs=2)
    ap.add_argument("--prove-r2f", nargs=2)
    a = ap.parse_args()
    if a.prove_r2f: return prove(*a.prove_r2f)
    if not a.stage: sys.exit("nothing to do")
    cmd = [sys.executable, "-B", R2F_SCRIPT, "--stage", a.stage]           # R2F's sequence, unchanged (its own output)
    if a.console: cmd.append("--console")
    if a.pc_thr: cmd += ["--pc-thr"] + list(a.pc_thr)
    r = subprocess.run(cmd, capture_output=True, text=True)
    sys.stdout.write(r.stdout); sys.stdout.write(r.stderr)
    if r.returncode != 0: sys.exit("FAIL: R2F's edits")
    n = apply_list(os.path.join(a.stage, "n64_softrdp.c"), SW, "FDX-SW")
    print(f"FDX N64 edits: {n} applied")
    return 0


if __name__ == "__main__":
    sys.exit(main())
