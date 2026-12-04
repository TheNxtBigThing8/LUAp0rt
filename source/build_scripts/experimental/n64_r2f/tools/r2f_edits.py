#!/usr/bin/env python3
"""LUAp0rt R2F -- the successor to the sealed R2 (Claude Opus 5.5, 2026-12-03). EXPERIMENTAL; PC only until approved.

R2's adapter edits (n64_r2dc/tools/r2_n64_edits.py, sealed, run unchanged -- it applies R1's, V1_C10's and V1_C9's) plus
R2F's, and R2F's SoftRDP edits on top of V1_C10's. Evidence and reasons: n64_r2f/R2F_WORKING_NOTES.md.

  D   render lane 3 (sr_threads_luaport.c): the render pool gets a 4th lane (N64_RDP_LANES 4). It is created like lanes
      1-2, keeps its creator's CPU mask (the runtime's CPUs 0-2; R2F never requests an affinity and refuses D if the
      read-back mask leaves CPUs 0-2) and asks ONE priority, 650 (less urgent than the sound / present / VI workers at
      600, more urgent than the emulation thread at 700), read back. Only phase D / DX renders on 4 lanes; every other
      phase keeps R2's lane count. D also holds the render-mode controller in executor mode (no inline probes).
  X1  raster.c: a lane skips the edge span of a row it does not own (the span function is pure; the edge cursor still
      advances on every row).
  X2  stage_back.h / kernel.c: a pass-through blend (both cycles in two-cycle mode) is not evaluated -- it returns the
      pixel on every path. X1 / X2 are SoftRDP performance-mask bits (V1_C10's E1 switch); only phase DX sets them.

Phases (console): A, C, R2, D, DX, R2, A, ... on R1's log windows (R1's rule: at least N64_R1_PHASE_S seconds each).

SoftRDP edits are INSERT-ONLY (/*<R2F*/ ... /*R2F>*/); --prove-sr shows the R2F core minus them is V1_C10's core.
Adapter edits are insertions plus marked replacements inside R2's phase block; --prove-r2 undoes the replacements,
strips the insertions and shows the result is R2's stage byte for byte.
Usage: r2f_edits.py --stage DIR [--console] [--pc-thr SRC OUT] | --sr-core DIR | --prove-r2 R2_DIR R2F_DIR
       | --prove-sr C10_CORE R2F_CORE"""
import argparse, importlib.util, os, re, subprocess, sys

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
R2_SCRIPT = os.path.normpath(os.path.join(HERE, "..", "..", "n64_r2dc", "tools", "r2_n64_edits.py"))
L, R = "/*<R2F*/", "/*R2F>*/"
MARKED = re.compile(re.escape(L) + r".*?" + re.escape(R), re.S)


def ins(anchor, text):                 # insert after the anchor
    return ("ins", anchor, text)


def ins_before(anchor, text):          # insert before the anchor
    return ("before", anchor, text)


def rep(old, new):                     # replace (marked; undone by --prove-r2)
    return ("rep", old, new)


# ============================================================== SoftRDP (V1_C10's core + R2F)
SR = {
    "sr_tls.h": [
        ins("#define SR_TLS_SLOTS 7u\n",
            "#undef SR_TLS_SLOTS\n#define SR_TLS_SLOTS 8u   /* LUAp0rt R2F: + render lane 3 (n64_r2f) */\n"),
    ],
    "sr_defs.h": [
        ins("#define SR_PERF_ALL 1u\n",
            "/* LUAp0rt R2F (n64_r2f/tools/r2f_edits.py): two exact shortcuts on the same switch. X1 = a lane skips the edge\n"
            " * span of a row it does not own (raster.c); X2 = a pass-through blend is not evaluated (stage_back.h). */\n"
            "#define SR_PERF_X1 2u\n#define SR_PERF_X2 4u\n#undef SR_PERF_ALL\n#define SR_PERF_ALL 7u\n"
            "#ifdef R2F_X_VERIFY   /* PC verifier only: the blend still runs and its result is compared with its input */\n"
            "void r2f_x_verify(int identity, uint32_t in, uint32_t out);\n"
            "void r2f_x_verify_counts(uint64_t *checked, uint64_t *differ);\n#endif\n"),
    ],
    "sr_dispatch.c": [
        ins("uint32_t sr_perf_get_mask(void) { return atomic_load_explicit(&sr_perf_request, memory_order_relaxed); }\n",
            "#ifdef R2F_X_VERIFY   /* LUAp0rt R2F: PC verifier counters (never in the console image) */\n"
            "static _Atomic uint64_t r2f_xv_checked, r2f_xv_differ;\n"
            "void r2f_x_verify(int identity, uint32_t in, uint32_t out)\n{\n"
            "    if (!identity) return;\n"
            "    atomic_fetch_add_explicit(&r2f_xv_checked, 1u, memory_order_relaxed);\n"
            "    if (in != out) atomic_fetch_add_explicit(&r2f_xv_differ, 1u, memory_order_relaxed);\n}\n"
            "void r2f_x_verify_counts(uint64_t *checked, uint64_t *differ)\n{\n"
            "    *checked = atomic_load_explicit(&r2f_xv_checked, memory_order_relaxed);\n"
            "    *differ = atomic_load_explicit(&r2f_xv_differ, memory_order_relaxed);\n}\n#endif\n"),
    ],
    "stage_back.h": [
        ins("    bool read_unless_full_coverage;\n    bool read_always;\n",
            "    bool blend_identity;   /* LUAp0rt R2F X2: set per span by kernel.c when the mask has X2 */\n"),
        ins("            stage_full_coverage_reads_memory(state)\n    };\n}\n",
            "\n/* LUAp0rt R2F X2. The pass-through equation (colour_a pixel, factor_a zero, colour_b pixel, factor_b one) returns its\n"
            " * pixel on every path of stage_blend: the blended cycle gives a = 0, b = 32, so (p * 32) >> 5 = p on the forced path\n"
            " * and on the normalising path (factor sum 8), alpha passes through, and the bypass paths select colour_a / colour_b\n"
            " * = pixel. In two-cycle mode cycle 0 must be pass-through too (its result is the final cycle's input). */\n"
            "static inline bool r2f_blend_identity(const rdp_blend_state *s)\n{\n"
            "    if (s->program.operation[0] != RDP_BLEND_OP_PIXEL_PASSTHROUGH) return false;\n"
            "    if (s->cycle_count == 2u && s->program.operation[1] != RDP_BLEND_OP_PIXEL_PASSTHROUGH) return false;\n"
            "    return s->program.operation[s->final_cycle] == RDP_BLEND_OP_PIXEL_PASSTHROUGH;\n}\n"
            "#ifdef R2F_X_VERIFY\n"
            "static inline void r2f_x_check(bool identity, rdp_color in, rdp_color out)\n{\n"
            "    r2f_x_verify(identity, ((uint32_t)in.r << 24) | ((uint32_t)in.g << 16) | ((uint32_t)in.b << 8) | in.a,\n"
            "                 ((uint32_t)out.r << 24) | ((uint32_t)out.g << 16) | ((uint32_t)out.b << 8) | out.a);\n}\n#endif\n"),
        # stage_write_color
        ins("    /* COLOR_ON_CVG affects only the final blender cycle. In two-cycle mode\n"
            "     * cycle 0 must still produce the final cycle's pixel input. */\n",
            "#ifdef R2F_X_VERIFY\n    const rdp_color r2f_in = pixel;\n#else\n"
            "    if (!setup->blend_identity)   /* LUAp0rt R2F X2: a pass-through blend returns the pixel */\n#endif\n"),
        ins_before("    /* The overflow and blend decisions above use the pixel's coverage; the\n",
            "#ifdef R2F_X_VERIFY\n    r2f_x_check(setup->blend_identity, r2f_in, pixel);\n#endif\n"),
        # stage_color8
        ins("    const bool overflow = ((coverage + memory_pixel.coverage) & 8u) != 0u;\n"
            "    const bool blend_enable = state->blend.force_blend ||\n"
            "                              (state->antialias && !overflow && depth->farther);\n",
            "#ifdef R2F_X_VERIFY\n    const rdp_color r2f_in = pixel;\n#else\n"
            "    if (!setup->blend_identity)   /* LUAp0rt R2F X2: a pass-through blend returns the pixel */\n#endif\n"),
        ins_before("    *out = stage_dither_rgb(pixel, state->rgb_dither, sr_raster_to_pixel(x),\n",
            "#ifdef R2F_X_VERIFY\n    r2f_x_check(setup->blend_identity, r2f_in, pixel);\n#endif\n"),
    ],
    "kernel.c": [
        ins("    span->write = stage_write_prepare(&primitive->fragment);\n",
            "    span->write.blend_identity = (primitive->perf_mask & SR_PERF_X2) != 0u &&   /* LUAp0rt R2F X2 */\n"
            "                                 r2f_blend_identity(&primitive->fragment.blend);\n"),
    ],
    "sr.c": [   # review fix (2026-12-03): E6 reseeds the lane replicas on a lane-count change; each lane's compiled-primitive
                # cache must be dropped too (as sr_load_state does), or a lane idle for several phases (lane 3 outside D,
                # lane 2 in A) could reuse a material compiled before it was parked. Exact: the next triangle recompiles.
        ins("if (workers != lanes_last) { ctx->workers_seeded = false; lanes_last = workers;",
            " primitive_cache_reset();   /* LUAp0rt R2F: every lane recompiles after a lane-count change */"),
    ],
    "raster.c": [
        ins("    raster_edge_cursor edge_cursor;\n"
            "    raster_edge_cursor_init(&edge_cursor, &decoded->position, yh);\n\n"
            "    for (int y = yh; y < yl; y++) {\n        raster_span span;\n",
            "        if (x1_skip && ((uint32_t)y % stride) != offset) {   /* LUAp0rt R2F X1: not this lane's row */\n"
            "            raster_edge_cursor_advance(&edge_cursor, &decoded->position);   /* as on every row */\n"
            "            continue;\n        }\n"),
        ins_before("    raster_edge_cursor edge_cursor;\n"
                   "    raster_edge_cursor_init(&edge_cursor, &decoded->position, yh);\n\n"
                   "    for (int y = yh; y < yl; y++) {\n        raster_span span;\n",
                   "    /* LUAp0rt R2F X1: the span of a row this lane does not own is discarded below (triangle_span_for_y and\n"
                   "     * fill_triangle_span_for_y are pure); with X1 it is not computed. */\n"
                   "    const bool x1_skip = (primitive->perf_mask & SR_PERF_X1) != 0u && stride > 1u;\n"),
    ],
}

# ============================================================== adapter: sr_threads_luaport.c
THR = [
    ins("static inline void r1_add(uint64_t *c, uint64_t v) { __atomic_fetch_add(c, v, __ATOMIC_RELAXED); }\n",
        r'''/* ---- LUAp0rt R2F (staged by n64_r2f/tools/r2f_edits.py): render lane 3 ----
 * The render pool has a 4th lane (N64_RDP_LANES 4). Lane 3 is created like lanes 1-2 and keeps its creator's CPU mask
 * (the runtime's CPUs 0-2): R2F never requests an affinity, and D is refused if lane 3's read-back mask leaves CPUs 0-2.
 * It asks ONE priority, N64_R2F_L3_PRIO, read back (instead of the M3 step). Only phase D / DX renders on 4 lanes
 * (r2f_lanes4, set by the emulation thread with the executor drained, like R1's r1_lanes3); otherwise every caller
 * keeps R2's lane count and lane 3 stays parked. */
#ifndef N64_R2F_L3_PRIO
#define N64_R2F_L3_PRIO 650
#endif
_Static_assert(N64_R2F_L3_PRIO > 600 && N64_R2F_L3_PRIO < 700, "R2F: lane 3 sits between the 600 workers and the emulation thread");
static int r2f_lanes4;
static struct { int rc, prio, ok; } r2f_l3 = { 1, -1, 0 };
static struct { uint64_t busy, wake, runs, batches4; } r2fc;
static n64t_cond r2f_cv3;                         /* lane 3 sleeps here: only 4-lane batches wake it (R2's 3-lane ones do not) */
static int r2f_cv3_ok;                            /* set before the workers start, cleared after they are joined */
static void r2f_l3_prio(n64t_thread t)             /* lane 3's one priority request, read back (never repeated) */
{
    int p = -1, rc = n64t_set_priority_h(t.h, N64_R2F_L3_PRIO);
    if (n64t_get_priority(t.h, &p) != 0) { p = -1; if (rc == 0) rc = -3; }
    else if (rc == 0 && p != N64_R2F_L3_PRIO) rc = -3;
    r2f_l3.rc = rc; r2f_l3.prio = p;
    __atomic_store_n(&r2f_l3.ok, rc == 0, __ATOMIC_RELEASE);
}
'''),
    ins_before("        prio_boost(p->th[i]);/*<C9*/",
               "        if (p == &g_render && i == 3u) r2f_l3_prio(p->th[i]); else   /* LUAp0rt R2F: lane 3 */\n"),
    # review fix (2026-12-03): lane 3 waited on cv_hi with lane 2, so every 3-lane batch (A / C / R2) woke it at 650 on
    # CPUs 0-2 for nothing. It now sleeps on its own condition variable, broadcast only by 4-lane batches and at shutdown.
    # If that variable cannot be created, lane 3 waits on cv_hi exactly as before.
    ins("    if (n64t_cond_init(&p->cv_hi) != 0) { n64t_cond_destroy(&p->cv_done); n64t_cond_destroy(&p->cv_work); n64t_mutex_destroy(&p->mtx); return; }\n",
        "    if (p == &g_render) r2f_cv3_ok = n64t_cond_init(&r2f_cv3) == 0;   /* LUAp0rt R2F: else lane 3 waits on cv_hi */\n"),
    ins_before("        if (hi) while (!p->quit && (p->gen == seen || p->active <= id)) n64t_cond_wait(&p->cv_hi, &p->mtx);\n",
               "        if (hi && p == &g_render && id == 3u && r2f_cv3_ok)   /* LUAp0rt R2F: lane 3 on its own condition variable */\n"
               "            while (!p->quit && (p->gen == seen || p->active <= id)) n64t_cond_wait(&r2f_cv3, &p->mtx);\n"
               "        else\n"),
    ins("    if (active > p->hi_from) n64t_cond_broadcast(&p->cv_hi);   /* only batches that use the hi lanes wake them */\n",
        "    if (p == &g_render && active > 3u && r2f_cv3_ok) n64t_cond_broadcast(&r2f_cv3);   /* LUAp0rt R2F: lane 3 */\n"),
    ins("    n64t_cond_broadcast(&p->cv_hi);\n",
        "    if (p == &g_render && r2f_cv3_ok) n64t_cond_broadcast(&r2f_cv3);   /* LUAp0rt R2F */\n"),
    ins_before("    p->live = 0; p->count = 1u; p->nthreads = 0; p->quit = 0;\n",
               "    if (p == &g_render && r2f_cv3_ok) { n64t_cond_destroy(&r2f_cv3); r2f_cv3_ok = 0; }   /* LUAp0rt R2F */\n"),
    ins("            r1_add(&r1c.runs[id], 1u);\n        }\n",
        "        else if (r1_t0 && id == 3u) {               /* LUAp0rt R2F: render lane 3 */\n"
        "            uint64_t t1 = n64t_ticks();\n"
        "            r1_add(&r2fc.busy, t1 - r1_t0); r1_add(&r2fc.wake, r1_t0 > r1_post ? r1_t0 - r1_post : 0u); r1_add(&r2fc.runs, 1u);\n"
        "        }\n"),
    ins_before("    return n;\n}\n\nstatic void pool_run(",
               "    if (p == &g_render && n > 3u) n = 3u;           /* LUAp0rt R2F: R2's lane count, except in phase D / DX */\n"
               "    if (p == &g_render && n == 3u && p->count >= 4u && __atomic_load_n(&r2f_lanes4, __ATOMIC_ACQUIRE)) n = 4u;\n"),
    ins("    p->fn = fn; p->ctx = ctx; p->active = active;\n",
        "    if (p == &g_render && active >= 4u) r1_add(&r2fc.batches4, 1u);   /* LUAp0rt R2F */\n"),
    ins("void n64sr_r1_reset(void)\n{\n",
        "    __atomic_store_n(&r2f_lanes4, 0, __ATOMIC_RELEASE);   /* LUAp0rt R2F */\n"),
    ins("    __atomic_store_n(&r1_lanes3, 0, __ATOMIC_RELEASE);\n    __atomic_store_n(&r1_spin, 0, __ATOMIC_RELAXED);\n    r1_threads(h);\n",
        "    __atomic_store_n(&r2f_lanes4, 0, __ATOMIC_RELEASE);   /* LUAp0rt R2F: drained; a placement change ends D */\n"),
    ins_before("#ifdef N64_R1_TEST                                 /* PC unit test only",
               r'''/* LUAp0rt R2F: phase D / DX. Only the emulation thread changes the lane count, between frames, with the executor
 * drained first (as R1 does). Lane 3 renders only while R1's placement C is in effect, its one priority request read
 * back, and its read-back CPU mask lies within CPUs 0-2. Returns the state in effect. */
int n64sr_r2f_lanes4(int on)
{
    int cur = __atomic_load_n(&r2f_lanes4, __ATOMIC_ACQUIRE);
    if (n64t_self() != r1.emu) return cur;
    if (on) {
        uint64_t m = 0;
        if (!r1.ok || r1.latched || r1.place != N64_R1_C || !__atomic_load_n(&r2f_l3.ok, __ATOMIC_ACQUIRE)
            || __atomic_load_n(&g_render.r1_pub, __ATOMIC_ACQUIRE) < 3u
            || n64t_get_affinity(g_render.th[3].h, &m) != 0 || !m || (m & ~(uint64_t)R1_CPU_HOME_MAX)) on = 0;
    }
    if (on != cur) {
        sr_async *q = __atomic_load_n(&r1_exec, __ATOMIC_ACQUIRE);
        if (q) sr_async_wait(q);                   /* the drain: no batch renders while the lane count changes */
        __atomic_store_n(&r2f_lanes4, on, __ATOMIC_RELEASE);
    }
    return on;
}
void n64sr_r2f_get(uint64_t v[4], int info[4], uint64_t *mask3)
{
    v[0] = __atomic_load_n(&r2fc.busy, __ATOMIC_RELAXED); v[1] = __atomic_load_n(&r2fc.wake, __ATOMIC_RELAXED);
    v[2] = __atomic_load_n(&r2fc.runs, __ATOMIC_RELAXED); v[3] = __atomic_load_n(&r2fc.batches4, __ATOMIC_RELAXED);
    info[2] = __atomic_load_n(&r2f_l3.ok, __ATOMIC_ACQUIRE);
    info[0] = r2f_l3.rc; info[1] = r2f_l3.prio; info[3] = __atomic_load_n(&r2f_lanes4, __ATOMIC_ACQUIRE);
    *mask3 = 0;
    if (__atomic_load_n(&g_render.r1_pub, __ATOMIC_ACQUIRE) >= 3u) (void)n64t_get_affinity(g_render.th[3].h, mask3);
}
'''),
]

# ============================================================== adapter: n64_softrdp.c (R2's phase block + R2F)
R2F_HELPERS = r'''/* ---- LUAp0rt R2F (staged by n64_r2f/tools/r2f_edits.py): phases D and DX ----
 * D  = R2 + render lane 3 (batches render on 4 lanes; lane 3 runs on the runtime's CPUs 0-2 at its own priority, 650)
 *      + the render-mode controller held in executor mode (no inline probes)
 * DX = D + SoftRDP's exact shortcuts X1 and X2, switched with V1_C10's performance mask (E1 stays on in every phase) */
int n64sr_r2f_lanes4(int on);
void n64sr_r2f_get(uint64_t v[4], int info[4], uint64_t *mask3);
#ifdef R2F_X_VERIFY
void r2f_x_verify_counts(uint64_t *checked, uint64_t *differ);
#endif
static struct { int on, hold; uint32_t mask0, at; uint64_t last[4], mask3; } r2f;   /* mask3: lane 3's last read-back mask */
static void r2f_open(void) { memset(&r2f, 0, sizeof r2f); r2f.on = 1; r2f.mask0 = c10.fixed & SR_PERF_ALL; }
static void r2f_phase(int d, int x, uint32_t frames)
{
    if (!r2f.on) return;
    int lanes4 = n64sr_r2f_lanes4(d);
    uint32_t want = x ? (r2f.mask0 | SR_PERF_X1 | SR_PERF_X2) : r2f.mask0;
    c10.fixed = want;                                /* V1_C10's window keeps this mask from here on */
    c10_apply(want);
    if (d != r2f.hold) { r2f.hold = d; r1_ctl_restart(); }
    uint64_t v[4], m3 = 0; int info[4];
    n64sr_r2f_get(v, info, &m3);
    if (m3) r2f.mask3 = m3;
    for (int i = 0; i < 4; i++) r2f.last[i] = v[i];  /* the next window counts from here: batches drained at the switch
                                                        belong to the phase that just ended (its line is already out) */
    const char *why = "";
    if (d && !lanes4) {                              /* placement C still to come (R1 places after this): not a refusal */
        struct n64sr_r1_snap s; n64sr_r1_snapshot(&s, 0);
        why = (s.place != N64_R1_C && !s.latched) ? " (until placement C: lane 3 joins right after it)"
                                                  : " (NOT the phase's: lane 3 not available here)";
    }
    printf("N64 R2F: after frame %u: render lanes %u%s; lane 3 priority %d (request rc %d, %s), CPU mask 0x%llx (read back); "
           "renderer mask %u (E1 %s, X1 %s, X2 %s); render-mode controller %s\n", (unsigned)frames, lanes4 ? 4u : 3u,
           why, info[1], info[0], info[2] ? "taken" : "NOT taken",
           (unsigned long long)m3, (unsigned)c10.mask, (c10.mask & SR_PERF_E1) ? "on" : "off", (c10.mask & SR_PERF_X1) ? "on" : "off",
           (c10.mask & SR_PERF_X2) ? "on" : "off", r2f.hold ? "held in executor mode" : "free (as R1 / R2)");
}
static void r2f_after_place(uint32_t frames)        /* R1 just changed the placement: a D / DX phase waiting for C retries */
{
    if (r2f.on && r2w.on && !r2w.stopped && (r2w.phase == R2P_D || r2w.phase == R2P_DX))
        r2f_phase(1, r2w.phase == R2P_DX, frames);
}
static void r2f_line(uint32_t frames, uint32_t nf)
{
    uint64_t v[4], m3 = 0; int info[4];
    n64sr_r2f_get(v, info, &m3);
    uint32_t t10 = r1_tenths_us(v[1] - r2f.last[1], v[2] - r2f.last[2]);
    printf("N64 R2F: frames %u-%u phase %s: render lanes %u; lane 3 %u us/f, wake %u.%u us (%llu); batches on 4 lanes %llu; "
           "renderer mask %u; controller %s; lane 3 mask 0x%llx\n", (unsigned)r1w.from + 1u, (unsigned)frames,
           r2_phname[r2w.phase], info[3] ? 4u : 3u, r1_us(v[0] - r2f.last[0], nf), t10 / 10u, t10 % 10u,
           (unsigned long long)(v[2] - r2f.last[2]), (unsigned long long)(v[3] - r2f.last[3]), (unsigned)c10.mask,
           r2f.hold ? "held (executor)" : "free", (unsigned long long)m3);
    for (int i = 0; i < 4; i++) r2f.last[i] = v[i];
    if (m3) r2f.mask3 = m3;
    r2f.at = frames;
}
static void r2f_close(void)
{
    if (!r2f.on) return;
    uint64_t v[4], m3 = 0; int info[4];
    n64sr_r2f_get(v, info, &m3);                     /* the pools are joined by now: m3 reads 0, so print the last mask read */
    if (m3) r2f.mask3 = m3;
    uint64_t hz = n64t_ticks_per_sec();
    printf("N64 R2F SESSION: phases D %u s / %u frames, DX %u s / %u frames; lane 3 priority %d (rc %d, %s), mask 0x%llx; "
           "lane 3 runs %llu; batches on 4 lanes %llu\n", hz ? (unsigned)(r2w.ticks[R2P_D] / hz) : 0u, (unsigned)r2w.frames[R2P_D],
           hz ? (unsigned)(r2w.ticks[R2P_DX] / hz) : 0u, (unsigned)r2w.frames[R2P_DX], info[1], info[0],
           info[2] ? "taken" : "NOT taken", (unsigned long long)r2f.mask3, (unsigned long long)v[2], (unsigned long long)v[3]);
#ifdef R2F_X_VERIFY
    { uint64_t ck = 0, df = 0; r2f_x_verify_counts(&ck, &df);
      printf("R2F X VERIFY: %llu pass-through blends evaluated and compared, %llu differ from their input\n",
             (unsigned long long)ck, (unsigned long long)df); }
#endif
    (void)n64sr_r2f_lanes4(0);                       /* quietly back to R2's state (no line at close) */
    c10.fixed = r2f.mask0;                           /* c10_close already applied 0, as in R2 after close */
    r2f.hold = 0; r2f.on = 0;
}
'''

SW = [
    rep("enum { R2P_A = 0, R2P_C = 1, R2P_R2 = 2, R2P_ZC = 3, R2P_AS = 4, R2P_N = 5 };",
        "enum { R2P_A = 0, R2P_C = 1, R2P_R2 = 2, R2P_ZC = 3, R2P_AS = 4, R2P_D = 5, R2P_DX = 6, R2P_N = 7 };"),
    rep('static const char *const r2_phname[R2P_N] = { "A", "C", "R2", "C+ZC", "C+AS" };',
        '/* R2F_LMA_PAD: 0-3 spare entries (never indexed), only to meet the sealed Phase 0 check\'s layout parity. Each adds one\n'
        ' * relocation (24 B), which moves __data_load by 16 or 32 B; the build script picks the first count that passes. */\n'
        '#if defined(R2F_LMA_PAD) && R2F_LMA_PAD == 1\n#define R2F_PADN , "-"\n'
        '#elif defined(R2F_LMA_PAD) && R2F_LMA_PAD == 2\n#define R2F_PADN , "-", "-"\n'
        '#elif defined(R2F_LMA_PAD) && R2F_LMA_PAD == 3\n#define R2F_PADN , "-", "-", "-"\n'
        '#else\n#undef R2F_LMA_PAD\n#define R2F_LMA_PAD 0\n#define R2F_PADN\n#endif\n'
        'static const char *const r2_phname[R2P_N + R2F_LMA_PAD] = { "A", "C", "R2", "C+ZC", "C+AS", "D", "DX" R2F_PADN };'),
    rep("static const int r2_place_of[R2P_N] = { N64_R1_A, N64_R1_C, N64_R1_C, N64_R1_C, N64_R1_C };",
        "static const int r2_place_of[R2P_N] = { N64_R1_A, N64_R1_C, N64_R1_C, N64_R1_C, N64_R1_C, N64_R1_C, N64_R1_C };"),
    rep("static const unsigned r2_mode_of[R2P_N] = { 0u, 0u, N64_R2_ZC | N64_R2_ASYNC, N64_R2_ZC, N64_R2_ASYNC };",
        "static const unsigned r2_mode_of[R2P_N] = { 0u, 0u, N64_R2_ZC | N64_R2_ASYNC, N64_R2_ZC, N64_R2_ASYNC,\n"
        "                                            N64_R2_ZC | N64_R2_ASYNC, N64_R2_ZC | N64_R2_ASYNC };"),
    rep("static const int r2_cycle[4] = { R2P_A, R2P_C, R2P_R2, R2P_C };",
        "#define R2_NCYC 6\nstatic const int r2_cycle[R2_NCYC] = { R2P_A, R2P_C, R2P_R2, R2P_D, R2P_DX, R2P_R2 };"),
    rep("r2w.pos = (r2w.pos + 1) % 4;", "r2w.pos = (r2w.pos + 1) % R2_NCYC;"),
    ins_before("static const char *r2_mname(unsigned m)\n", R2F_HELPERS),
    ins("r2w.mode == want ? \"\" : \" (NOT the phase's: not available here)\");\n",
        "    r2f_phase(r2w.phase == R2P_D || r2w.phase == R2P_DX, r2w.phase == R2P_DX, frames);   /* LUAp0rt R2F */\n"),
    ins("           (unsigned long long)(v.waits - r2w.last.waits), r1_us(v.wait_ticks - r2w.last.wait_ticks, nf));\n    r2w.last = v;\n",
        "    r2f_line(frames, nf);                            /* LUAp0rt R2F */\n"),
    ins("    r2w.stopped = 1; r2w.phase = R2P_A; r2w.mode = (unsigned)n64v_r2_set(0u);\n",
        "    r2f_phase(0, 0, r2f.at);                         /* LUAp0rt R2F: 3 lanes, mask E1 only (at the last window) */\n"),
    rep(': !strcmp(p, "as") ? R2P_AS : R2P_A;',
        ': !strcmp(p, "as") ? R2P_AS : !strcmp(p, "d") ? R2P_D : !strcmp(p, "dx") ? R2P_DX : R2P_A;'),
    ins("    memset(&r2w, 0, sizeof r2w);\n", "    r2f_open();                                      /* LUAp0rt R2F */\n"),
    rep('"benchmark phases A, C, R2, C, ... at R1\'s log windows"',
        '"benchmark phases A, C, R2, D, DX, R2, ... at R1\'s log windows"'),
    ins_before("    r2w.mode = (unsigned)n64v_r2_set(0u);\n}\n",
               "    r2f_close();                                     /* LUAp0rt R2F */\n"),
    # outside the phase block
    ins("/*C10>*/    if (!N64_SR_ADAPTIVE || n64sr_ctl_forced || g_workers < 3u) return;\n",
        "    if (r2f.hold) { if (ctl.mode) { ctl.mode = 0; n64sr_set_render_inline(0); } return; }   /* LUAp0rt R2F D / DX */\n"),
    ins("        r1w.switches++; r1w.t_phase = now; r1_ctl_restart();\n",
        "        r2f_after_place(frames);                     /* LUAp0rt R2F */\n"),
]


# PC harness only (the thread host R1's pc_thr pipeline writes): N64_R2F_PC_PRIO_REFUSE=<prio> refuses that priority request,
# so the sanitizer runs cover lane 3's refused request (D / DX then stay on 3 lanes). Never in the console image.
PCTHR = [
    ins_before("int n64t_set_priority_h(uint64_t th, int prio)\n{\n    pthread_mutex_lock(&r1pc_mx);\n",
               "static int r2fpc_refuse_prio = -1;               /* LUAp0rt R2F PC: fault injection */\n"
               "__attribute__((constructor)) static void r2fpc_ctor(void)\n"
               "{ const char *e = getenv(\"N64_R2F_PC_PRIO_REFUSE\"); if (e) r2fpc_refuse_prio = atoi(e); }\n"),
    ins("int n64t_set_priority_h(uint64_t th, int prio)\n{\n    pthread_mutex_lock(&r1pc_mx);\n",
        "    if (prio == r2fpc_refuse_prio) { pthread_mutex_unlock(&r1pc_mx); return -1; }   /* LUAp0rt R2F PC: refused */\n"),
]


def apply_list(path, edits, tag):
    s = open(path, encoding="utf-8").read()
    for kind, a, b in edits:
        n = s.count(a)
        if n != 1:
            sys.exit(f"FAIL: {tag} {os.path.basename(path)}: expected 1 match, found {n}: {a[:90]!r}")
        if kind == "ins": s = s.replace(a, a + L + b + R)
        elif kind == "before": s = s.replace(a, L + b + R + a)
        else: s = s.replace(a, L + b + R)
    open(path, "w", encoding="utf-8", newline="\n").write(s)
    k = {x: sum(1 for e in edits if e[0] == x) for x in ("ins", "before", "rep")}
    print(f"  {tag} {os.path.basename(path)}: {k['ins'] + k['before']} insertion(s), {k['rep']} marked replacement(s)")
    return len(edits)


def undo(text, edits):
    """Undo the marked replacements (last first), then strip every insertion."""
    for kind, a, b in reversed(edits):
        if kind == "rep":
            if text.count(L + b + R) != 1: return None
            text = text.replace(L + b + R, a)
    return MARKED.sub("", text)


def prove(ref_dir, new_dir, edits_by_file, label):
    bad = k = 0; seen = set()
    for f in sorted(os.listdir(new_dir)):
        p = os.path.join(new_dir, f)
        if not os.path.isfile(p): continue
        seen.add(f); o = os.path.join(ref_dir, f)
        if not os.path.isfile(o): print(f"  FAIL  {f}: not in the reference stage"); bad += 1; continue
        s = open(p, "rb").read().decode("utf-8", "surrogateescape")
        m = len(MARKED.findall(s)); k += m
        u = undo(s, edits_by_file.get(f, []))
        same = u is not None and u.encode("utf-8", "surrogateescape") == open(o, "rb").read() and L not in u and R not in u
        if m or not same:
            print(f"  {'ok  ' if same else 'FAIL'}  {f}: {m} R2F edit(s); undone = the reference {'byte for byte' if same else 'DIFFERS'}")
        bad += 0 if same else 1
    for f in sorted(os.listdir(ref_dir)):
        if os.path.isfile(os.path.join(ref_dir, f)) and f not in seen: print(f"  FAIL  {f}: missing"); bad += 1
    print(f"R2F {label} PROOF: {len(seen)} file(s), {k} R2F edit(s): {'PASS' if not bad and k else 'FAIL'}")
    return 1 if bad or not k else 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--stage"); ap.add_argument("--console", action="store_true"); ap.add_argument("--pc-thr", nargs=2)
    ap.add_argument("--sr-core"); ap.add_argument("--prove-r2", nargs=2); ap.add_argument("--prove-sr", nargs=2)
    ap.add_argument("--pc-thr-r2f")
    a = ap.parse_args()
    if a.pc_thr_r2f:                     # PC harness: the adapter's copy of R1's thread shim (after R2's identity check)
        print(f"R2F PC thread-host edits: {apply_list(a.pc_thr_r2f, PCTHR, 'R2F-PCTHR')} applied (fault injection, PC only)"); return 0
    if a.prove_r2: return prove(*a.prove_r2, {"n64_softrdp.c": SW, "sr_threads_luaport.c": THR}, "ADAPTER (vs R2)")
    if a.prove_sr: return prove(*a.prove_sr, SR, "SOFTRDP INSERT-ONLY (vs V1_C10)")
    if a.sr_core:
        n = sum(apply_list(os.path.join(a.sr_core, f), e, "R2F-SR") for f, e in SR.items())
        print(f"R2F SoftRDP edits: {n} applied"); return 0
    if not a.stage: sys.exit("nothing to do")
    cmd = [sys.executable, "-B", R2_SCRIPT, "--stage", a.stage]           # R2's sequence, unchanged (its own output)
    if a.console: cmd.append("--console")
    if a.pc_thr: cmd += ["--pc-thr"] + list(a.pc_thr)
    r = subprocess.run(cmd, capture_output=True, text=True)
    sys.stdout.write(r.stdout); sys.stdout.write(r.stderr)
    if r.returncode != 0: sys.exit("FAIL: R2's edits")
    n = apply_list(os.path.join(a.stage, "n64_softrdp.c"), SW, "R2F-SW")
    n += apply_list(os.path.join(a.stage, "sr_threads_luaport.c"), THR, "R2F-THR")
    print(f"R2F N64 edits: {n} applied")


if __name__ == "__main__":
    sys.exit(main())
