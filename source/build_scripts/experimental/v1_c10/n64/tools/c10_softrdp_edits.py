#!/usr/bin/env python3
"""LUAp0rt V1_C10 -- SoftRDP edits on the staged tree (V1_C6's: softrdp-8444c312 + V1_C5 E1-E7 + RS-1 E8/E9) (Claude Opus 5.5,
2026-12-02). PC and console; INSERT-ONLY with /*<C10*/ ... /*C10>*/ markers: `--prove` strips them back to V1_C6's staged
source byte for byte.

  E1   EXACT LOD SHORT-CIRCUIT (kernel.c). A triangle with RDP_DRAW_LOD in its plan computes, per pixel, two more
       perspective divides (the x and y neighbours) and stage_lod_resolve, giving {fraction, tile0, tile1}. E1 skips that
       work only for a primitive whose result provably cannot change any pixel:
         A  texture_lod off and the combiner never reads LOD_FRACTION: the tiles are not used (triangle_texture samples
            the base pair) and the fraction is never read -> nothing of the result reaches the output;
         B  lod_max_level 0, no sharpen, no detail: every branch of stage_lod_resolve gives distant = true, so the
            result is the constant {0xff, base, base} (fraction 0xff; level := max_level = 0; tile1 := tile0).
       The E1 path samples exactly what the LOD path samples (A: texture / texture_cycle1; B: lod_textures[base] /
       lod_textures_cycle1[base]) at the pixel's own (s, t), computed as before (the LOD path's divide cache only ever
       returns the divide of the same inputs; it is reset per span). The sampler choice (GENERIC under LOD) and
       texel1_separate keep their LOD-path values: E1 changes nothing but the skipped computation.
  MASK THE A / B SWITCH, AT A SYNCHRONISED BOUNDARY. sr_perf_set_mask() (sr_dispatch.c, process-wide, both scales) sets
       a request; every command segment copies it when it is cut (pending_segment, in stream order, on the producer);
       execute_batch hands the segment's mask to every lane of its replay, which installs it in its own slot
       (primitive_set_perf_mask) before replaying; every primitive takes its lane's mask when it is compiled or
       refreshed from the cache. So all lanes render a given primitive with the same mask, and a switch takes effect
       at the first segment cut after it. Default 0: V1_C9's behaviour exactly.
  COUNT per thread (one writer per slot, own cache line, relaxed loads / stores; no lock, no contention): LOD spans
       and E1 spans; sr_perf_counts() sums them for the window records (the read-back that E1 really ran).
Usage: c10_softrdp_edits.py --stage DIR | --prove ORIGINAL_DIR EDITED_DIR    (DIR = the staged tree's softrdp/src/core)"""
import argparse, os, re, sys

sys.dont_write_bytecode = True
L, R = "/*<C10*/", "/*C10>*/"
MARKED = re.compile(re.escape(L) + r".*?" + re.escape(R), re.S)


def ins(anchor, text):
    return (anchor, L + text + R)


DEFS = [ins("#include <stdint.h>\n", r'''
/* LUAp0rt V1_C10 (staged by v1_c10/n64/tools/c10_softrdp_edits.py): the performance switch. Bit E1 = the exact LOD
 * short-circuit. sr_perf_set_mask / sr_perf_get_mask / sr_perf_counts live in sr_dispatch.c (process-wide: both scale
 * copies share them, like the thread pool); sr_perf_note is the per-thread counter used by the kernel. */
#define SR_PERF_E1 1u
#define SR_PERF_ALL 1u
void sr_perf_set_mask(uint32_t mask);
uint32_t sr_perf_get_mask(void);
void sr_perf_counts(uint64_t *lod_spans, uint64_t *e1_spans);
void sr_perf_note(uint32_t slot, int e1);
''')]
DISPATCH = [ins("#include <stdlib.h>\n", r'''
/* LUAp0rt V1_C10: the performance switch (see sr_defs.h). The request is read by the producer when it cuts a command
 * segment; the counters have one writer per thread slot (SoftRDP's own slots, sr_tls.h), each on its own cache line. */
#include <stdatomic.h>
#include "sr_tls.h"
static _Atomic uint32_t sr_perf_request;
static struct { _Atomic uint64_t lod, e1; char pad[48]; } sr_perf_slot_count[SR_TLS_SLOTS];
void sr_perf_set_mask(uint32_t mask) { atomic_store_explicit(&sr_perf_request, mask & SR_PERF_ALL, memory_order_relaxed); }
uint32_t sr_perf_get_mask(void) { return atomic_load_explicit(&sr_perf_request, memory_order_relaxed); }
void sr_perf_note(uint32_t slot, int e1)
{
    if (slot >= SR_TLS_SLOTS) return;
    atomic_store_explicit(&sr_perf_slot_count[slot].lod, atomic_load_explicit(&sr_perf_slot_count[slot].lod, memory_order_relaxed) + 1u, memory_order_relaxed);
    if (e1) atomic_store_explicit(&sr_perf_slot_count[slot].e1, atomic_load_explicit(&sr_perf_slot_count[slot].e1, memory_order_relaxed) + 1u, memory_order_relaxed);
}
void sr_perf_counts(uint64_t *lod_spans, uint64_t *e1_spans)
{
    uint64_t l = 0, e = 0;
    for (uint32_t i = 0; i < SR_TLS_SLOTS; i++) {
        l += atomic_load_explicit(&sr_perf_slot_count[i].lod, memory_order_relaxed);
        e += atomic_load_explicit(&sr_perf_slot_count[i].e1, memory_order_relaxed);
    }
    if (lod_spans) *lod_spans = l;
    if (e1_spans) *e1_spans = e;
}
''')]
INTERNAL = [ins("    bool rs1_serial;   /* LUAp0rt V1_C6 E8 (RS-1): rendered by the lead worker alone */\n",
                "    uint32_t perf_mask;   /* LUAp0rt V1_C10: the performance switch, captured when the segment is cut */\n")]
SRC = [
    ins("    bool rs1_serial;   /* LUAp0rt V1_C6 E8 */\n", "    uint32_t perf_mask;   /* LUAp0rt V1_C10 */\n"),
    ins("    rdp->worker_stride = worker_count;\n",
        "    primitive_set_perf_mask(j->perf_mask);   /* LUAp0rt V1_C10: this lane renders the segment with its mask */\n"),
    ins("    job.rs1_serial = batch->rs1_serial && workers > 1u;   /* LUAp0rt V1_C6 E8 */\n",
        "    job.perf_mask = batch->perf_mask;   /* LUAp0rt V1_C10 */\n"),
    ins("    segment.rs1_serial = ctx->rs1_serial_open;   /* LUAp0rt V1_C6 E8 */\n",
        "    segment.perf_mask = sr_perf_get_mask();   /* LUAp0rt V1_C10: in stream order, on the producer */\n"),
]
PRIM_H = [
    ins("    bool texture_lod;\n", "    uint32_t perf_mask;   /* LUAp0rt V1_C10: the lane's mask when this primitive was compiled / refreshed */\n"),
    ins("void primitive_cache_reset(void);\n",
        "void primitive_set_perf_mask(uint32_t mask);   /* LUAp0rt V1_C10: the calling lane's mask (replay_run) */\n"),
]
PRIM_C = [
    ins("#include <string.h>\n", r'''
/* LUAp0rt V1_C10: each SoftRDP thread's current performance mask (one slot per thread, as the primitive cache). */
static uint32_t sr_perf_lane_mask[SR_TLS_SLOTS];
void primitive_set_perf_mask(uint32_t mask) { sr_perf_lane_mask[sr_tls_slot()] = mask; }
'''),
    ins("    primitive->detail_lod = registers->other_modes.detail_lod;\n",
        "    primitive->perf_mask = sr_perf_lane_mask[sr_tls_slot()];   /* LUAp0rt V1_C10 */\n"),
    ins("    cache_primitive.color.primitive_counter = registers->primitive_counter;\n",
        "    cache_primitive.perf_mask = sr_perf_lane_mask[sr_tls_slot()];   /* LUAp0rt V1_C10 */\n"),
]
NS = [ins("#define primitive_cache_reset SR_NS(primitive_cache_reset)\n",
          "#define primitive_set_perf_mask SR_NS(primitive_set_perf_mask)\n")]
KERNEL = [
    ins("    uint8_t finish;\n", r'''
    /* LUAp0rt V1_C10 E1: this span's LOD result cannot change any pixel; e1_tex0 / e1_tex1 are what the LOD path samples. */
    bool e1;
    const rdp_texture_sample_state *e1_tex0, *e1_tex1;
'''),
    ins("""    if (!span->lod)
        return sample_texels(span, &primitive->texture, &primitive->texture_cycle1,
                             s, t, 0u, full);
""", r'''    /* LUAp0rt V1_C10 E1: the LOD result is unused (A) or the constant {0xff, base, base} (B); see kernel_span_prepare. */
    if (span->e1)
        return sample_texels(span, span->e1_tex0, span->e1_tex1, s, t, 0xffu, full);
'''),
    ins("""    if (color->needs_texel0) out.texel0 = sr_rgba_from_color(texel0);
    if (span->texel1_separate) out.texel1 = sr_rgba_from_wide(texel1);
    else if (color->needs_texel0) out.texel1 = out.texel0;
    if (!color->needs_texel0 && span->texel1_separate) out.texel0 = out.texel1;
    return out;
}
""", r'''
/* LUAp0rt V1_C10 E1: whether a LOD primitive's stage_lod_resolve result provably cannot change any pixel.
 *   A  texture_lod off and no LOD_FRACTION read: triangle_texture samples the base pair; the fraction is never read.
 *   B  lod_max_level 0, no sharpen, no detail: every branch gives distant, so {fraction 0xff, tile0 = tile1 = base}. */
static inline bool c10_e1_lod_inert(const rdp_primitive_state *primitive)
{
    if (!primitive->texture_lod && !primitive->color.needs_lod_fraction) return true;
    return primitive->lod_max_level == 0u && !primitive->sharpen_lod && !primitive->detail_lod;
}
'''),
    ins("    span->texel1_separate = stage_texel1_separate(primitive, span->lod);\n", r'''    /* LUAp0rt V1_C10 E1 (span->lod, the sampler and texel1_separate keep their values: only the LOD work is skipped). */
    if (span->lod) {
        span->e1 = (primitive->perf_mask & SR_PERF_E1) != 0u && c10_e1_lod_inert(primitive);
        if (span->e1) {
            const uint8_t base = primitive->lod_base_tile;
            span->e1_tex0 = primitive->texture_lod ? &primitive->lod_textures[base] : &primitive->texture;
            span->e1_tex1 = primitive->texture_lod ? &primitive->lod_textures_cycle1[base] : &primitive->texture_cycle1;
        }
        sr_perf_note(sr_tls_slot(), span->e1);
    }
'''),
    ins('#include "tmem.h"\n', '#include "sr_tls.h"   /* LUAp0rt V1_C10 */\n'),
]
FILES = [("sr_defs.h", DEFS, "MASK"), ("sr_dispatch.c", DISPATCH, "MASK"), ("sr_internal.h", INTERNAL, "MASK"),
         ("sr.c", SRC, "MASK"), ("primitive.h", PRIM_H, "MASK"), ("primitive.c", PRIM_C, "MASK"),
         ("sr_namespace.h", NS, "MASK"), ("kernel.c", KERNEL, "E1")]


def apply(path, edits, tag):
    raw = open(path, "rb").read()
    if b"\r" in raw: sys.exit(f"FAIL: {tag} {os.path.basename(path)}: CR line ends (refused)")
    s = raw.decode("utf-8")
    if L in s or R in s: sys.exit(f"FAIL: {tag} {os.path.basename(path)}: already edited")
    for old, new in edits:
        n = s.count(old)
        if n != 1: sys.exit(f"FAIL: {tag} {os.path.basename(path)}: expected 1 match, found {n}: {old[:80]!r}")
        s = s.replace(old, old + new)
    open(path, "wb").write(s.encode("utf-8"))
    print(f"  {tag} {os.path.basename(path)}: {len(edits)} insertion(s)")
    return len(edits)


def prove(orig_dir, new_dir):
    bad = n = k = 0
    for f in sorted(os.listdir(new_dir)):
        p = os.path.join(new_dir, f); o = os.path.join(orig_dir, f)
        if not os.path.isfile(p): continue
        s = open(p, "rb").read().decode("utf-8", "surrogateescape")
        m = len(MARKED.findall(s))
        if not m and L not in s and R not in s:
            if os.path.isfile(o) and open(o, "rb").read() != open(p, "rb").read():
                print(f"  FAIL  {f}: changed without markers"); bad += 1
            continue
        if not os.path.isfile(o): print(f"  FAIL  {f}: not in the original"); bad += 1; continue
        n += 1; k += m; st = MARKED.sub("", s)
        same = st.encode("utf-8", "surrogateescape") == open(o, "rb").read() and L not in st and R not in st
        print(f"  {'ok  ' if same else 'FAIL'}  {f}: {m} marked insertion(s); minus them = the original {'byte for byte' if same else 'DIFFERS'}")
        bad += 0 if same else 1
    for f in sorted(os.listdir(orig_dir)):
        if os.path.isfile(os.path.join(orig_dir, f)) and not os.path.isfile(os.path.join(new_dir, f)):
            print(f"  FAIL  {f}: missing in the edited tree"); bad += 1
    print(f"V1_C10 SOFTRDP INSERT-ONLY PROOF: {n} file(s), {k} insertion(s): {'PASS' if not bad and n else 'FAIL'}")
    return 1 if bad or not n else 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--stage"); ap.add_argument("--prove", nargs=2)
    a = ap.parse_args()
    if a.prove: return prove(*a.prove)
    if not a.stage: sys.exit(__doc__)
    n = sum(apply(os.path.join(a.stage, f), e, t) for f, e, t in FILES)
    print(f"V1_C10 SoftRDP edits: {n} applied ({sum(len(e) for f, e, t in FILES if t == 'E1')} E1, "
          f"{sum(len(e) for f, e, t in FILES if t == 'MASK')} switch / counters)")


if __name__ == "__main__":
    sys.exit(main())
