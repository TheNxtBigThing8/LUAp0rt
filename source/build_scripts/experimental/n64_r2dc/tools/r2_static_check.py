#!/usr/bin/env python3
"""LUAp0rt R2 -- the CPU policy and the display path's rules, checked statically (Claude Opus 5.5, 2026-12-03). PC only.

  --src DIR             the staged R2 adapter: R2's marked text (/*<R2*/ ... /*R2>*/) in n64_vsched.c, n64_softrdp.c and
                        main.c: no affinity call, no CPU constant, one thread (the present worker) with one priority request
                        at 600 read back, the stack freed only after a join, the worker joined at stop, a wait before every
                        read of what the worker writes, the renderer's three buffer-write sites released, the phase
                        controller placing only through R1 (no affinity call of its own), the stop first at exit
  --obj DIR --ref DIR   the R2 build's objects vs R1's: only main.o, n64_softrdp.o, n64_vsched.o differ; among them only
                        n64_vsched.o references a thread / priority call that R1's objects do not, and none references
                        n64t_set_affinity beyond R1's
Prints one line per check and 'R2 STATIC CHECK: n/n PASS' (exit 0) or FAIL (exit 1)."""
import argparse, os, re, subprocess, sys

L, R = "/*<R2*/", "/*R2>*/"
MARKED = re.compile(re.escape(L) + r"(.*?)" + re.escape(R), re.S)
results = []


def check(ok, what):
    results.append((bool(ok), what)); print(f"  {'ok  ' if ok else 'FAIL'}  {what}")


def r2_text(path):
    return "".join(MARKED.findall(open(path, encoding="utf-8").read()))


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
    return re.sub(r'"(\\.|[^"\\])*"', '""', t)


def src_checks(d):
    vs, sw, mn = (r2_text(os.path.join(d, f)) for f in ("n64_vsched.c", "n64_softrdp.c", "main.c"))
    full_vs = open(os.path.join(d, "n64_vsched.c"), encoding="utf-8").read()
    check(vs and sw and mn, "R2's marked text found in n64_vsched.c, n64_softrdp.c and main.c")
    allc = code_only(vs + sw + mn)
    check("set_affinity" not in allc, "R2 makes no affinity call (placement stays R1's: n64sr_r1_place via `want`)")
    check(not re.search(r"\b0x(40|80|c0|C0)u?\b|\bCPU ?[67]\b", allc), "no CPU 6 / 7 constant in R2's code")
    check(len(re.findall(r"n64t_thread_create(_stack)?\s*\(", allc)) == 1 and "n64t_thread_create_stack(&R2.th, r2_worker" in allc,
          "exactly one thread is created: the present worker (n64t_thread_create_stack, r2_worker)")
    pr = re.findall(r"n64t_set_priority(_h)?\s*\(([^;]*)\)", allc)
    check(len(pr) == 1 and "N64_R2_PRES_PRIO" in pr[0][1] and "R2.th.h" in pr[0][1],
          "exactly one priority request: the present worker's own thread, N64_R2_PRES_PRIO")
    m = re.search(r"#define N64_R2_PRES_PRIO (\d+)", vs)
    check(m and m.group(1) == "600", "the present worker's priority is 600 (the sound worker's and the VI workers' value)")
    check("n64t_get_priority(R2.th.h" in allc and "n64t_get_affinity(R2.th.h" in allc, "the worker's priority and CPU mask are read back and logged")
    stop = body(vs, "void n64v_r2_stop(void)")
    check(re.search(r"if \(n64t_thread_join\(R2\.th\) == 0\) \{ R2\.st\.joined = 1; n64t_stack_free\(R2\.stack\)", stop),
          "n64v_r2_stop joins the worker and frees its stack only after a successful join")
    st = body(vs, "static void r2_start(void)")
    check("n64t_stack_free(R2.stack)" in st and st.index("n64t_stack_free") > st.index("n64t_thread_create_stack"),
          "a worker that could not be created gives its stack back (never one a live thread uses)")
    wk = body(vs, "static void *r2_worker(void *arg)")
    check("while (!R2.job && !R2.quit) n64t_cond_wait" in wk and "if (!R2.job) break;" in wk and "R2.job = 0;" in wk,
          "the worker waits under the mutex, runs a pending present before it quits, and clears the job under the mutex")
    # every entry point that reads or writes what the worker touches waits first
    for fn in ("void n64v_r2_release(void)", "void n64v_r2_get_stats(struct n64v_r2_stats *s)", "int n64v_r2_set(unsigned mode)",
               "static void r2_present(void)"):
        b = body(vs, fn)
        check(b.replace("{", "", 1).lstrip().startswith("r2_wait_idle();"), f"{fn.split('(')[0].split()[-1]} waits for the worker first")
    fr = body(full_vs, "void n64v_frame(const void *src")
    check(fr.find("r2_wait_idle();") >= 0 and fr.find("r2_wait_idle();") < fr.find("S.have_new"), "n64v_frame waits for the worker before it touches S")
    for fn in ("void n64v_get_stats(struct n64v_stats *s)", "void n64v_window_reset(void)"):
        check("r2_wait_idle();" in body(full_vs, fn), f"{fn.split('(')[0].split()[-1]} waits for the worker before it reads / resets the counters")
    pres = body(full_vs, "void n64v_present(void)")
    check(pres.replace("{", "", 1).lstrip().startswith("/*<R2*/    if (R2.mode) { r2_present(); return; }"),
          "n64v_present: mode 0 runs R3's body unchanged; any other mode goes to R2's path first")
    check(sw.count("n64v_r2_release();") == 3, "the renderer releases a borrowed picture at its 3 output-buffer write / free sites")
    check("n64v_r2_stop();" in mn and "#include \"n64_r2.h\"" in mn, "main.c joins the present worker first at exit")
    ph = code_only(SW_body(sw))
    check("n64sr_r1_place" not in ph and "set_affinity" not in ph and "set_priority" not in ph,
          "the phase controller only names the placement; R1's code requests it (and latches a refusal)")
    check("r2_refused();" in sw, "a refusal (R1's latch) turns R2's display path off: V1_C10's behaviour is the fallback")


def SW_body(sw):
    return sw


def nm_undef(o):
    return set(subprocess.run(["nm", "-u", o], capture_output=True, text=True).stdout.split())


def obj_checks(d, ref):
    diff = []
    for o in sorted(f for f in os.listdir(d) if f.endswith(".o")):
        p, q = os.path.join(d, o), os.path.join(ref, o)
        if not os.path.exists(q) or open(p, "rb").read() != open(q, "rb").read(): diff.append(o)
    check(diff == ["main.o", "n64_softrdp.o", "n64_vsched.o"], f"objects differing from R1's: {' '.join(diff)} (only main.o n64_softrdp.o n64_vsched.o may, all three must)")
    watch = {"n64t_thread_create_stack", "n64t_thread_create", "n64t_set_priority", "n64t_set_priority_h", "n64t_set_affinity",
             "n64t_mutex_init", "n64t_cond_init", "n64t_stack_alloc", "n64t_thread_join"}
    for o in ("main.o", "n64_softrdp.o", "n64_vsched.o"):
        new = (nm_undef(os.path.join(d, o)) - nm_undef(os.path.join(ref, o))) & watch
        want = {"n64t_thread_create_stack", "n64t_set_priority_h", "n64t_mutex_init", "n64t_cond_init", "n64t_stack_alloc", "n64t_thread_join"} if o == "n64_vsched.o" else set()
        check(new <= want and "n64t_set_affinity" not in new, f"{o}: new thread-service references {sorted(new) or 'none'}"
              + (" (the present worker)" if new else ""))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--src"); ap.add_argument("--obj"); ap.add_argument("--ref")
    a = ap.parse_args()
    if a.src: src_checks(a.src)
    if a.obj: obj_checks(a.obj, a.ref)
    n = len(results); ok = sum(1 for r in results if r[0])
    print(f"R2 STATIC CHECK: {ok}/{n} {'PASS' if ok == n and n else 'FAIL'}")
    return 0 if ok == n and n else 1


if __name__ == "__main__":
    sys.exit(main())
