#!/usr/bin/env python3
"""LUAp0rt R1 -- the CPU policy, checked statically (Claude Opus 5.5, 2026-12-03). PC only; reads, writes nothing.

  --src DIR             the staged R1 adapter: R1's marked text (/*<R1*/ ... /*R1>*/) in sr_threads_luaport.c,
                        n64_softrdp.c and main.c is checked against the policy (one guarded affinity call, no priority
                        call, no thread / stack / heap, no CPU 6 / 7 constant, the guards, the targets, the drain, the latch,
                        E1 fixed on, test hooks only in the PC test build)
  --elf ELF --ref REF   the console image vs V1_C10's: R1's symbols present, the PC test hooks absent, the record texts in
                        the image, n64t_set_affinity called only from R1's placement beyond V1_C10's own callers, and no new
                        caller of any priority setter
Prints one line per check and 'R1 STATIC CHECK: n/n PASS' (exit 0) or FAIL (exit 1)."""
import argparse, os, re, subprocess, sys

L, R = "/*<R1*/", "/*R1>*/"
MARKED = re.compile(re.escape(L) + r"(.*?)" + re.escape(R), re.S)
results = []


def check(ok, what):
    results.append((bool(ok), what)); print(f"  {'ok  ' if ok else 'FAIL'}  {what}")


def r1_text(path):
    return "".join(MARKED.findall(open(path, encoding="utf-8").read()))


def body(text, head):
    """The brace-balanced body of the first function whose header starts with `head`."""
    i = text.find(head)
    if i < 0: return ""
    j = text.find("{", i); d = 0
    for k in range(j, len(text)):
        d += {"{": 1, "}": -1}.get(text[k], 0)
        if d == 0: return text[j:k + 1]
    return ""


def src_checks(d):
    thr, sw, mn = (r1_text(os.path.join(d, f)) for f in ("sr_threads_luaport.c", "n64_softrdp.c", "main.c"))
    check(thr and sw and mn, "R1's marked text found in sr_threads_luaport.c, n64_softrdp.c and main.c")
    allr1 = thr + sw + mn
    # 1. one affinity call, inside r1_set_mask
    setm = body(thr, "static int r1_set_mask(")
    check(thr.count("n64t_set_affinity(") == 1 and setm.count("n64t_set_affinity(") == 1,
          "exactly one n64t_set_affinity call in R1's code, inside r1_set_mask")
    check("n64t_set_affinity" not in sw + mn, "no affinity call in R1's schedule (n64_softrdp.c, main.c)")
    # 2. no priority change, no thread / stack / heap
    check(not re.search(r"n64t_set_priority|set_priority_h|prio_boost\s*\(|Setprio", allr1), "no priority call in R1's code")
    check(not re.search(r"\b(malloc|calloc|realloc|free|start_thread|n64t_thread_create\w*|n64t_stack_alloc|pthread_create)\s*\(", allr1),
          "no thread, stack or heap allocation in R1's code")
    # 3. CPU 6 / 7 never named, other than the NEVER constant itself
    bad = [ln.strip() for ln in thr.splitlines() for v in re.findall(r"0x([0-9a-fA-F]+)", ln)
           if int(v, 16) & 0xC0 and "R1_CPU_NEVER" not in ln]
    check(not bad, f"no constant with CPU 6 or 7 except R1_CPU_NEVER{'' if not bad else ': ' + str(bad[:3])}")
    defs = dict(re.findall(r"#define (R1_CPU_\w+) (0x[0-9a-fA-F]+)u", thr))
    check(defs == {"R1_CPU_HOME_MAX": "0x07", "R1_CPU_3": "0x08", "R1_CPU_4": "0x10", "R1_CPU_5": "0x20", "R1_CPU_NEVER": "0xC0"},
          f"the policy constants: home CPUs 0-2, workers 3 / 4 / 5, never 6 + 7 ({defs})")
    # 4. the guards in r1_set_mask
    need = ["!r1.ok", "th != h[0] && th != h[1] && th != h[2]", "th == r1.emu", "th == n64t_self()", "!mask",
            "mask & (uint64_t)R1_CPU_NEVER", "mask != r1.home && (mask & ~(uint64_t)R1_CPU_WORKER)", "back != mask"]
    miss = [n for n in need if n not in setm]
    check(not miss, f"r1_set_mask guards: render threads only, never the emulation / calling thread, no empty / CPU 6-7 / "
                    f"non-worker mask, read-back{'' if not miss else ' -- MISSING ' + str(miss)}")
    # 5. the targets
    m = re.search(r"r1_target\[3\]\[3\] = \{(.*?)\n\};", thr, re.S)
    rows = re.findall(r"\{([^}]*)\}", m.group(1)) if m else []
    rows = [[c.strip() for c in r.split(",")] for r in rows]
    check(len(rows) == 3 and rows[0] == ["0u"] * 3 and rows[1] == ["R1_CPU_3", "R1_CPU_4", "R1_CPU_3"]
          and rows[2] == ["R1_CPU_3", "R1_CPU_4", "R1_CPU_5"], f"targets: A home, B CPUs 3 / 4 / 3, C CPUs 3 / 4 / 5 ({rows})")
    # 6. the placement: emulation thread only, drain first, latch on refusal and when not at home, home check
    pl = body(thr, "int n64sr_r1_place(")
    check("n64t_self() != r1.emu" in pl, "n64sr_r1_place: only the emulation thread places")
    check(0 <= pl.find("sr_async_wait(q)") < pl.find("r1_set_mask("), "n64sr_r1_place: the executor is drained before any request")
    check(pl.count("r1.latched = 1") == 2 and "r1.restores++" in pl and "r1_set_mask(h[i], r1.home)" in pl,
          "n64sr_r1_place: a refusal restores home once and latches; threads not at home latch without a request")
    ini = body(thr, "int n64sr_r1_init(")
    check("(m & ~(uint64_t)R1_CPU_HOME_MAX) == 0u" in ini, "n64sr_r1_init: R1 runs only when the emulation thread's mask is within CPUs 0-2")
    # 7. the test hooks only in the PC test build
    full = open(os.path.join(d, "sr_threads_luaport.c"), encoding="utf-8").read()
    hk = full.find("int n64sr_r1_try_mask(")
    check(hk > 0 and full.rfind("#ifdef N64_R1_TEST", 0, hk) > full.rfind("#endif", 0, hk), "the test hooks are inside #ifdef N64_R1_TEST")
    # 8. E1 fixed on by default (console); the schedule's phase length
    check(re.search(r"#define N64_SR_PERF_ABA 0u", sw) and re.search(r"#define N64_SR_PERF_FIXED 1u", sw),
          "E1 fixed on (N64_SR_PERF_ABA 0, N64_SR_PERF_FIXED 1)")
    check(re.search(r"#define N64_R1_PHASE_S 55u", sw), "phase length 55 s (console)")


def elf_checks(elf, ref):
    def syms(e):
        return {l.split()[-1] for l in subprocess.run(["nm", e], capture_output=True, text=True).stdout.splitlines() if l.split()}
    S, S0 = syms(elf), syms(ref)
    need = ["n64sr_r1_window", "n64sr_r1_place", "n64sr_r1_init", "n64sr_r1_snapshot", "n64sr_r1_reset"]
    check(all(s in S for s in need), "R1's functions are linked")
    check(not any(s in S for s in ["n64sr_r1_try_mask", "n64sr_r1_vi_thread", "r1pc_config", "r1pc_counts"]), "no PC test hook in the image")

    def callers(e, target):
        out = subprocess.run(["objdump", "-d", "--no-show-raw-insn", e], capture_output=True, text=True).stdout
        cur, res = None, set()
        for ln in out.splitlines():
            mh = re.match(r"^[0-9a-f]+ <([^>]+)>:$", ln)
            if mh: cur = mh.group(1); continue
            if re.search(r"\b(call|jmp)\s+[0-9a-f]+ <" + re.escape(target) + r">", ln): res.add(cur)
        return res
    a, a0 = callers(elf, "n64t_set_affinity"), callers(ref, "n64t_set_affinity")
    new = a - a0
    check(a0 <= a and new and new <= {"r1_set_mask", "n64sr_r1_place"},
          f"n64t_set_affinity callers: V1_C10's {sorted(a0)} + R1's {sorted(new)} only")
    for t in ("n64t_set_priority_h", "n64t_set_priority"):
        p, p0 = callers(elf, t), callers(ref, t)
        check(p == p0, f"{t} callers unchanged from V1_C10 ({sorted(p)})")
    b = open(elf.replace(".elf", ".bin"), "rb").read() if os.path.exists(elf.replace(".elf", ".bin")) else b""
    texts = [b"N64 R1: CPU policy", b"N64 R1: frames %u-%u: placement %s%s", b"N64 R1 LANES:", b"N64 R1 SYNC:", b"N64 R1 SESSION:",
             b"REFUSED (rc %d", b"N64 R1: OFF -- placement A only"]
    check(b and all(t in b for t in texts), "the R1 record texts are in the image")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--src"); ap.add_argument("--elf"); ap.add_argument("--ref")
    a = ap.parse_args()
    if a.src: src_checks(a.src)
    if a.elf: elf_checks(a.elf, a.ref)
    n = sum(1 for ok, _ in results if ok)
    print(f"R1 STATIC CHECK: {n}/{len(results)} {'PASS' if n == len(results) and results else 'FAIL'}")
    return 0 if n == len(results) and results else 1


if __name__ == "__main__":
    sys.exit(main())
