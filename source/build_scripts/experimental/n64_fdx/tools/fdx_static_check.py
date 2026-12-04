#!/usr/bin/env python3
"""LUAp0rt FDX -- the fixed-DX rules, checked statically (Claude Opus 5.5, 2026-12-04). PC only.

  --src DIR --ref R2F_DIR   the staged FDX adapter vs R2F's: FDX's marked text (/*<FDX*/ ... /*FDX>*/) only in n64_softrdp.c;
                            every other file R2F's byte for byte; on the console (N64_SR_PC not defined) r2_open sets ONE
                            fixed phase, DX, with the cycle off, FDX_CYCLE is 0 and gates both the cycle step and the cycle's
                            text; FDX's code requests nothing (no priority, affinity, thread, CPU 6 / 7); the fallbacks --
                            r2_refused, r2f_phase, r2f_after_place, r2f_close, R1's refusal latch and lane 3's code -- are
                            R2F's byte for byte
  --obj DIR --objref DIR    the FDX build's objects vs R2F's (BR2F): exactly n64_softrdp.o differs; it gains no reference
                            to a thread, priority or affinity call; the cycle text is in R2F's object and not in FDX's
Prints one line per check and 'FDX STATIC CHECK: n/n PASS' (exit 0) or FAIL (exit 1)."""
import argparse, os, re, subprocess, sys

L, R = "/*<FDX*/", "/*FDX>*/"
MARKED = re.compile(re.escape(L) + r"(.*?)" + re.escape(R), re.S)
results = []


def check(ok, what):
    results.append((bool(ok), what)); print(f"  {'ok  ' if ok else 'FAIL'}  {what}")


def body(text, head):
    i = text.find(head)
    if i < 0: return ""
    j = text.find("{", i); d = 0
    for k in range(j, len(text)):
        d += {"{": 1, "}": -1}.get(text[k], 0)
        if d == 0: return text[j:k + 1]
    return ""


def code_only(t):
    t = re.sub(r"/\*.*?\*/", "", t, flags=re.S)
    t = re.sub(r"//[^\n]*", "", t)
    return re.sub(r'"(\\.|[^"\\])*"', '""', t)


def console(t):
    """The text the console compiles: #ifdef N64_SR_PC ... #else / #endif blocks resolved to their console side."""
    out, stack = [], []
    for ln in t.split("\n"):
        s = re.sub(r"^(?:/\*<?[A-Za-z0-9]+>?\*/)+", "", ln.strip())     # an edit marker may precede a directive
        if s.startswith("#ifdef N64_SR_PC"): stack.append("pc"); continue
        if s.startswith(("#ifdef", "#ifndef", "#if ")): stack.append("x")
        elif s.startswith("#else") and stack and stack[-1] in ("pc", "con"):
            stack[-1] = "con" if stack[-1] == "pc" else "pc"; continue
        elif s.startswith("#endif") and stack:
            if stack.pop() in ("pc", "con"): continue
        if "pc" not in stack: out.append(ln)
    return "\n".join(out)


def src_checks(d, ref):
    files = sorted(f for f in os.listdir(d) if f.endswith((".c", ".h")))
    having = [f for f in files if L in open(os.path.join(d, f), encoding="utf-8", errors="replace").read()]
    check(having == ["n64_softrdp.c"], f"FDX's marked text is in exactly n64_softrdp.c ({having})")
    other = [f for f in sorted(os.listdir(ref)) if os.path.isfile(os.path.join(ref, f)) and f != "n64_softrdp.c"]
    same = [f for f in other if open(os.path.join(ref, f), "rb").read() == open(os.path.join(d, f), "rb").read()]
    check(len(same) == len(other) and "sr_threads_luaport.c" in same,
          f"every other adapter file is R2F's byte for byte ({len(same)}/{len(other)}, lane 3's sr_threads_luaport.c included)")
    sw = open(os.path.join(d, "n64_softrdp.c"), encoding="utf-8").read()
    rf = open(os.path.join(ref, "n64_softrdp.c"), encoding="utf-8").read()
    fdx = code_only("".join(MARKED.findall(sw)))
    check(not re.search(r"set_priority|set_affinity|thread_create|n64sr_r1_place|n64sr_r2f_lanes4", fdx),
          "FDX's code requests nothing itself (no priority, affinity, thread or placement call; lane count only via R2F's phase code)")
    hexm = [int(h, 16) for h in re.findall(r"\b0x([0-9a-fA-F]+)[uUlL]*\b", fdx)]
    check(not any(v & 0xC0 for v in hexm if v <= 0xFF) and not re.search(r"<<\s*\(?\s*[67]\b|\bCPU_?[67]\b", fdx),
          "no CPU 6 / 7 constant in FDX's code")
    con = console(sw)
    check(re.search(r"#define FDX_CYCLE 0\b", con) and not re.search(r"#define FDX_CYCLE 1\b", con)
          and re.search(r"#define FDX_CYCLE 1\b", sw), "FDX_CYCLE is 0 on the console, 1 only on the PC")
    op = re.sub(r"/\*.*?\*/", "", body(con, "static void r2_open(void)"), flags=re.S)
    check("r2w.on = 1; r2w.cycle = 0; r2w.fixed = R2P_DX;" in op and "getenv" not in op and "N64_R2_CYCLE" not in op,
          "console r2_open: R2 on, cycle off, ONE fixed phase DX (no environment, no N64_R2_CYCLE)")
    check("r2w.phase = r2w.cycle ? R2P_A : r2w.fixed;" in op, "the phase in effect from the first window is the fixed one (DX)")
    wn = re.sub(r"/\*.*?\*/", "", body(con, "static int r2_want("), flags=re.S)
    check("else if (FDX_CYCLE && r2w.cycle && now - r2w.t_phase >= r1w.phase_ticks) {" in wn and wn.count("r2w.switches++") == 1,
          "r2_want's only phase switch is behind FDX_CYCLE (dead on the console)")
    check("FDX_CYCLE && r2w.cycle ? " in op and "N64 FDX: one fixed phase for the whole session" in op,
          "the cycle's text is behind FDX_CYCLE; the session's first lines name the fixed phase")
    for fn in ("static void r2_refused(void)", "static void r2f_phase(", "static void r2f_after_place(", "static void r2f_close(void)",
               "static void r2_apply(", "static void r2_close(void)", "static void r2f_line(", "static void r2_lines("):
        check(body(sw, fn) and body(sw, fn) == body(rf, fn), f"{fn.replace('static void ', '').rstrip('(')} is R2F's byte for byte")
    rr = body(sw, "static void r2_refused(void)")
    check("r2w.stopped = 1; r2w.phase = R2P_A; r2w.mode = (unsigned)n64v_r2_set(0u);" in rr and "r2f_phase(0, 0, r2f.at);" in rr,
          "the A fallback: a refused placement stops R2 (display path off, placement A) and parks lane 3 / X1 / X2")
    check(sw.count("r2_refused();") == 1 and rf.count("r2_refused();") == 1, "R1's refusal latch still calls the fallback (one site, as R2F)")


def nm(o, *a):
    return subprocess.run(["nm", *a, o], capture_output=True, text=True).stdout


def obj_checks(d, ref):
    diff = sorted(o for o in os.listdir(d) if o.endswith(".o")
                  and (not os.path.exists(os.path.join(ref, o)) or open(os.path.join(d, o), "rb").read() != open(os.path.join(ref, o), "rb").read()))
    check(diff == ["n64_softrdp.o"], f"objects differing from R2F's: {' '.join(diff)} (exactly n64_softrdp.o)")
    a, b = os.path.join(d, "n64_softrdp.o"), os.path.join(ref, "n64_softrdp.o")
    new = set(nm(a, "-u").split()) - set(nm(b, "-u").split())
    check(not new, f"n64_softrdp.o references nothing R2F's does not ({sorted(new) or 'none new'})")
    ta, tb = open(a, "rb").read(), open(b, "rb").read()
    check(b"benchmark phases" in tb and b"benchmark phases" not in ta, "the benchmark-cycle text is in R2F's object, not in FDX's (compiled out)")
    check(b"N64 FDX: one fixed phase" in ta, "FDX's record text is in the object")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--src"); ap.add_argument("--ref"); ap.add_argument("--obj"); ap.add_argument("--objref")
    a = ap.parse_args()
    if a.src: src_checks(a.src, a.ref)
    if a.obj: obj_checks(a.obj, a.objref)
    n = len(results); ok = sum(1 for r in results if r[0])
    print(f"FDX STATIC CHECK: {ok}/{n} {'PASS' if ok == n and n else 'FAIL'}")
    return 0 if ok == n and n else 1


if __name__ == "__main__":
    sys.exit(main())
