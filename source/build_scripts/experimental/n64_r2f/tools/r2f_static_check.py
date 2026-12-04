#!/usr/bin/env python3
"""LUAp0rt R2F -- the CPU policy and lane 3's rules, checked statically (Claude Opus 5.5, 2026-12-03). PC only.

  --src DIR             the staged R2F adapter: R2F's marked text (/*<R2F*/ ... /*R2F>*/) only in sr_threads_luaport.c and
                        n64_softrdp.c; no affinity request, no CPU 6 / 7 constant, no thread created; exactly one priority
                        request (lane 3's own thread, N64_R2F_L3_PRIO = 650, between the 600 workers and the emulation
                        thread's 700) read back; the lane count changed only by the emulation thread with the executor
                        drained, only in placement C without a latched refusal, only with lane 3's read-back mask within
                        the runtime's CPUs 0-2; R2's lane count everywhere else; a placement change or reset ends D
  --sr DIR              the staged SoftRDP core: X1 only under SR_PERF_X1 with more than one lane, X2 only under SR_PERF_X2,
                        the verifier only under R2F_X_VERIFY, SR_TLS_SLOTS 8
  --obj DIR --ref DIR   the R2F build's objects vs R2's: adapter objects differing are exactly n64_softrdp.o and
                        sr_threads_luaport.o, plus main.o in exactly one byte (the lane-count string "4"); the rest are SoftRDP's (sr1_* / sr2_* / sr_dispatch / sr_field_output); no
                        object gains a reference to an affinity or thread-creation call
Prints one line per check and 'R2F STATIC CHECK: n/n PASS' (exit 0) or FAIL (exit 1)."""
import argparse, os, re, subprocess, sys

L, R = "/*<R2F*/", "/*R2F>*/"
MARKED = re.compile(re.escape(L) + r"(.*?)" + re.escape(R), re.S)
results = []


def check(ok, what):
    results.append((bool(ok), what)); print(f"  {'ok  ' if ok else 'FAIL'}  {what}")


def marked(path):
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
    t = re.sub(r"//[^\n]*", "", t)
    return re.sub(r'"(\\.|[^"\\])*"', '""', t)


def src_checks(d):
    files = sorted(f for f in os.listdir(d) if f.endswith((".c", ".h")))
    having = [f for f in files if L in open(os.path.join(d, f), encoding="utf-8", errors="replace").read()]
    check(having == ["n64_softrdp.c", "sr_threads_luaport.c"], f"R2F's marked text is in exactly n64_softrdp.c and sr_threads_luaport.c ({having})")
    th = marked(os.path.join(d, "sr_threads_luaport.c")); sw = marked(os.path.join(d, "n64_softrdp.c"))
    allc = code_only(th + sw)
    check("set_affinity" not in allc, "R2F makes no affinity request (lane 3 keeps its creator's mask; placement stays R1's)")
    hexm = [int(h, 16) for h in re.findall(r"\b0x([0-9a-fA-F]+)[uUlL]*\b", allc)]
    check(not any(v & 0xC0 for v in hexm if v <= 0xFF) and not re.search(r"<<\s*\(?\s*[67]\b|\bCPU_?[67]\b|R1_CPU_[67]", allc),
          "no CPU 6 / 7 constant in R2F's code (no byte mask with bit 6 or 7, no shift by 6 or 7)")
    check(not re.search(r"thread_create|start_thread\s*\(", allc), "R2F creates no thread (lane 3 is created by the pool like lanes 1-2)")
    pr = re.findall(r"n64t_set_priority(_h)?\s*\(([^;]*)\)", allc)
    check(len(pr) == 1 and pr[0][1].replace(" ", "") == "t.h,N64_R2F_L3_PRIO", f"exactly one priority request: lane 3's own thread, N64_R2F_L3_PRIO ({pr})")
    m = re.search(r"#define N64_R2F_L3_PRIO (\d+)", th)
    check(m and m.group(1) == "650", "lane 3's priority is 650")
    check("_Static_assert(N64_R2F_L3_PRIO > 600 && N64_R2F_L3_PRIO < 700" in th, "a build-time check keeps it between the 600 workers and the emulation thread's 700")
    l3 = body(th, "static void r2f_l3_prio(n64t_thread t)")
    check("n64t_get_priority(t.h, &p)" in l3 and "p != N64_R2F_L3_PRIO) rc = -3" in l3 and "rc == 0, __ATOMIC_RELEASE" in l3,
          "the request is read back; a value that does not read back counts as refused (lane 3 then never renders)")
    full = open(os.path.join(d, "sr_threads_luaport.c"), encoding="utf-8").read()
    pi = body(full, "static void pool_init(")
    check("if (p == &g_render && i == 3u) r2f_l3_prio(p->th[i]); else" in pi and pi.count("r2f_l3_prio(") == 1,
          "the request is made once, for render worker 3, when the pool starts (instead of the generic priority step)")
    l4 = body(th, "int n64sr_r2f_lanes4(int on)")
    check(l4.find("if (n64t_self() != r1.emu) return cur;") >= 0, "only the emulation thread changes the lane count")
    guard = ("!r1.ok", "r1.latched", "r1.place != N64_R1_C", "r2f_l3.ok", "g_render.r1_pub", "n64t_get_affinity(g_render.th[3].h, &m) != 0",
             "!m", "(m & ~(uint64_t)R1_CPU_HOME_MAX)")
    check(all(g in l4 for g in guard), "4 lanes only with R1 on, no latched refusal, placement C, lane 3's priority taken, its handle "
          "published and its read-back mask nonzero and within the runtime's CPUs")
    i_w, i_s = l4.find("sr_async_wait(q)"), l4.find("__atomic_store_n(&r2f_lanes4, on")
    check(0 <= i_w < i_s, "the executor is drained before the lane count changes")
    lc = body(full, "static uint32_t lanes_for_caller(")
    check("if (p == &g_render && n > 3u) n = 3u;" in lc
          and "if (p == &g_render && n == 3u && p->count >= 4u && __atomic_load_n(&r2f_lanes4, __ATOMIC_ACQUIRE)) n = 4u;" in lc,
          "every caller keeps R2's lane count (at most 3); only D / DX on R1's 3-lane executor gets 4")
    check(th.count("__atomic_store_n(&r2f_lanes4, 0, __ATOMIC_RELEASE)") == 2, "R1's reset and every placement change end D (2 sites)")
    pw, prn, psd = body(full, "static void *pool_worker("), body(full, "static void pool_run("), body(full, "static void pool_shutdown(")
    check("if (hi && p == &g_render && id == 3u && r2f_cv3_ok)" in pw and "n64t_cond_wait(&r2f_cv3, &p->mtx)" in pw
          and prn.count("n64t_cond_broadcast(&r2f_cv3)") == 1 and "active > 3u && r2f_cv3_ok) n64t_cond_broadcast(&r2f_cv3)" in prn
          and "n64t_cond_broadcast(&r2f_cv3)" in psd and "n64t_cond_destroy(&r2f_cv3)" in psd,
          "lane 3 sleeps on its own condition variable: woken only by 4-lane batches and at shutdown (3-lane batches leave it asleep)")
    swc = code_only(sw)
    check("set_priority" not in swc and "set_affinity" not in swc and "n64sr_r1_place" not in swc,
          "the phase code (n64_softrdp.c) requests nothing itself: lane count via n64sr_r2f_lanes4, mask via V1_C10's c10_apply")
    check("if (r2f.hold) { if (ctl.mode) { ctl.mode = 0; n64sr_set_render_inline(0); } return; }" in sw,
          "in D / DX the render-mode controller stays in executor mode")
    check("(void)n64sr_r2f_lanes4(0);" in body(sw, "static void r2f_close(void)") and "c10.fixed = r2f.mask0" in body(sw, "static void r2f_close(void)"),
          "at the end of the session lane 3 is parked and the renderer mask restored")


def sr_checks(d):
    ws = lambda t: re.sub(r"\s+", " ", code_only(t))
    k = ws(marked(os.path.join(d, "kernel.c"))); r = ws(marked(os.path.join(d, "raster.c"))); sb = marked(os.path.join(d, "stage_back.h"))
    check("(primitive->perf_mask & SR_PERF_X2) != 0u && r2f_blend_identity(" in k, "X2 is set per span only under the mask bit SR_PERF_X2")
    check("(primitive->perf_mask & SR_PERF_X1) != 0u && stride > 1u" in r, "X1 only under SR_PERF_X1 and with more than one lane")
    check("raster_edge_cursor_advance(&edge_cursor, &decoded->position); continue;" in r, "a skipped row still advances the edge walk")
    bi = body(sb, "r2f_blend_identity(")
    check(bi.count("RDP_BLEND_OP_PIXEL_PASSTHROUGH") == 3, "X2 = every blender cycle that runs is pass-through")
    check(sb.count("#ifdef R2F_X_VERIFY") >= 2 and sb.count("if (!setup->blend_identity)") == 2,
          "both blend sites skip only when blend_identity; the verifier build runs the blend and compares instead")
    srfull = re.sub(r"\s+", " ", open(os.path.join(d, "sr.c"), encoding="utf-8").read())
    check(ws(marked(os.path.join(d, "sr.c"))).count("primitive_cache_reset();") == 1
          and ("lanes_last = workers;" + L + " primitive_cache_reset();") in srfull,
          "a lane-count change (E6 reseed) also drops every lane's compiled-primitive cache")
    t = open(os.path.join(d, "sr_tls.h"), encoding="utf-8").read()
    check("#define SR_TLS_SLOTS 8u" in t, "SR_TLS_SLOTS 8 (one slot more for lane 3)")


def nm_undef(o):
    return set(subprocess.run(["nm", "-u", o], capture_output=True, text=True).stdout.split())


def obj_checks(d, ref):
    diff = []
    for o in sorted(f for f in os.listdir(d) if f.endswith(".o")):
        p, q = os.path.join(d, o), os.path.join(ref, o)
        if not os.path.exists(q) or open(p, "rb").read() != open(q, "rb").read(): diff.append(o)
    srx = re.compile(r"^(sr[12]_\w+|sr_dispatch|sr_field_output)\.o$")
    adapter = [o for o in diff if not srx.match(o)]
    if "main.o" in adapter:      # main.c is R2's; only the lane-count string N64_RDP_LANES ("3" -> "4") may differ
        a, b = open(os.path.join(d, "main.o"), "rb").read(), open(os.path.join(ref, "main.o"), "rb").read()
        pos = [i for i in range(min(len(a), len(b))) if a[i] != b[i]] if len(a) == len(b) else None
        check(pos is not None and len(pos) == 1 and a[pos[0]] == 0x34 and b[pos[0]] == 0x33 and a[pos[0] + 1] == 0,
              "main.o (R2's source) differs from R2's in exactly one byte: the lane-count string \"3\" -> \"4\" (N64_RDP_LANES)")
        adapter.remove("main.o")
    check(adapter == ["n64_softrdp.o", "sr_threads_luaport.o"], f"adapter objects differing from R2's (main.o aside): {' '.join(adapter)} (exactly n64_softrdp.o sr_threads_luaport.o)")
    srd = [o for o in diff if srx.match(o)]
    check(True, f"SoftRDP objects differing from R2's: {len(srd)} ({' '.join(srd)})")
    watch = {"n64t_thread_create_stack", "n64t_thread_create", "n64t_set_affinity", "n64t_stack_alloc"}
    for o in diff:
        new = (nm_undef(os.path.join(d, o)) - nm_undef(os.path.join(ref, o))) & (watch | {"n64t_set_priority_h", "n64t_get_priority"})
        check(not (new & watch) and (o == "sr_threads_luaport.o" or not new), f"{o}: new thread-service references {sorted(new) or 'none'}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--src"); ap.add_argument("--sr"); ap.add_argument("--obj"); ap.add_argument("--ref")
    a = ap.parse_args()
    if a.src: src_checks(a.src)
    if a.sr: sr_checks(a.sr)
    if a.obj: obj_checks(a.obj, a.ref)
    n = len(results); ok = sum(1 for r in results if r[0])
    print(f"R2F STATIC CHECK: {ok}/{n} {'PASS' if ok == n and n else 'FAIL'}")
    return 0 if ok == n and n else 1


if __name__ == "__main__":
    sys.exit(main())
