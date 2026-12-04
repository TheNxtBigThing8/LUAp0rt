#!/usr/bin/env python3
"""LUAp0rt V1_C5: stage SoftRDP from the pinned archive and apply LUAp0rt's staged edits (Claude Opus 5.5, 2026-11-30).

The vendored archive (vendor/softrdp-8444c312.tar.gz) is never modified. This tool verifies it, extracts it to STAGE and
applies each edit as an exact, counted text replacement; any mismatch stops the build.

  E1  src/core/sr_defs.h  SR_ALWAYS_INLINE becomes overridable (#ifndef guard). The console build defines it as plain
      `inline`: upstream forces every pipeline stage inline into four span renderers, which makes the renderer 3.1 MB of
      code at -O2 (2.6 MB at -Os); the PS5's executable pool gives the N64 image a 768 KiB slot (EXMEM-S2: a fourth
      256 KiB mapping fails), leaving about 316 KB for the renderer. With plain `inline` the compiler chooses, and the
      whole renderer (both scales) is about 300 KB. Code generation only: the semantics are unchanged.

  E2  src/core/vi.c, E3 src/core/primitive.c: no thread-local storage. Upstream keeps the VI's per-row scratch buffers
      and the primitive cache in `_Thread_local` variables (465 KiB per thread). The console image has no TLS at all
      (the runtime's linker script: "__thread (absent repo-wide)"; no loader sets up a TLS block, and %fs belongs to the
      host thread), and on the PC glibc cannot place that much static TLS in the 256 KiB heap stacks. Each such variable
      becomes one copy per SoftRDP thread, chosen by sr_tls_slot() (src/core/sr_tls.h, written here; implemented by the
      LUAp0rt platform layer, softrdp_glue/sr_threads_luaport.c, from the running stack). Same per-thread semantics.

  E4  the smallest render batch is a build parameter (default = upstream's 8192 words).
  E5  (V1_C5P) the render mode is chosen at run time: cmdbuf_flush asks sr_render_inline() (the LUAp0rt platform
      layer) whether to hand a batch to the executor (upstream's asynchronous path) or to render it on the calling
      thread through upstream's own synchronous path (the one it uses without an executor; it first waits for the
      executor, so batches stay in order). The platform layer gives the executor fewer lanes than the calling thread.
  E6  the worker replicas are reseeded whenever the lane count of a batch differs from the previous batch's (the same
      seeding upstream does for the first batch), so every lane replays from the canonical state.
      Output is identical in both modes and for every lane count (the scanline partition is upstream's).
  E7  (V1_C5P) SR_HOT_INLINE marks the four hottest pixel-path helpers (triangle_texture, sample_texels,
      stage_blend_cycle, stage_lod_resolve; the sampling profile's top callees of render_segment). Default = as
      SR_ALWAYS_INLINE (no change); the console image forces only these inline (+5.4 KB, inside the 768 KiB slot).

Usage: softrdp_patch.py --archive ARCHIVE --stage STAGE
"""
import argparse, hashlib, gzip, io, os, shutil, sys, tarfile

ARCHIVE_SHA = "90437e845fbd189b3f0a129a5bb21dea0de7f15cfc98753e02e0a15f7f82fd61"   # the .tar.gz
TAR_SHA = "0a6247db2f7ad963ebfd2ac700c435d713e5e81acad05d6492da68cc03236d5c"       # = git archive --prefix=softrdp/ 8444c312
SR_TLS_H = """/* LUAp0rt V1_C5 (staged by tools/softrdp_patch.py) -- per-thread storage without TLS.
 * SR_TLS_SLOTS copies of each former _Thread_local variable; sr_tls_slot() says which copy the calling thread owns:
 * 0 for the emulation thread (every thread SoftRDP did not create), 1.. for the executor and the pool workers, each of
 * which runs on a heap stack registered by the LUAp0rt platform layer (softrdp_glue/sr_threads_luaport.c).
 * `const`: a thread's slot never changes while it runs, so the compiler may reuse one answer within a function.
 * GPL-2.0-or-later (LUAp0rt N64 integration). */
#ifndef SR_TLS_H
#define SR_TLS_H
#include <stdint.h>
#define SR_TLS_SLOTS 7u
uint32_t sr_tls_slot(void) __attribute__((const));
#endif
"""
NOISE_OLD = "    static _Thread_local uint16_t noise[VI_MAX_OUTPUT_WIDTH * SOFTRDP_SCALE]; \\\n"
NOISE_NEW = ("    static uint16_t noise_slots[SR_TLS_SLOTS][VI_MAX_OUTPUT_WIDTH * SOFTRDP_SCALE]; \\\n"
             "    uint16_t *const noise = noise_slots[sr_tls_slot()];                       \\\n")
EDITS = [
    ("E1", "src/core/sr_defs.h",
     "#define SR_ALWAYS_INLINE __attribute__((always_inline)) inline\n",
     "#ifndef SR_ALWAYS_INLINE   /* LUAp0rt V1_C5 E1: overridable; the console image defines it as plain inline */\n"
     "#define SR_ALWAYS_INLINE __attribute__((always_inline)) inline\n"
     "#endif\n"
     "int sr_render_inline(void);   /* LUAp0rt V1_C5P E5: the platform layer's render mode (1 = on the caller) */\n"
     "#ifndef SR_HOT_INLINE      /* LUAp0rt V1_C5P E7: the few hottest pixel-path helpers; default as SR_ALWAYS_INLINE */\n"
     "#define SR_HOT_INLINE SR_ALWAYS_INLINE\n"
     "#endif\n", 1),
    ("E7a", "src/core/kernel.c", "static SR_ALWAYS_INLINE texture_sample triangle_texture(",
     "static SR_HOT_INLINE texture_sample triangle_texture(", 1),
    ("E7b", "src/core/kernel.c", "static SR_ALWAYS_INLINE texture_sample sample_texels(",
     "static SR_HOT_INLINE texture_sample sample_texels(", 1),
    ("E7c", "src/core/stage_back.h", "static SR_ALWAYS_INLINE rdp_color stage_blend_cycle(",
     "static SR_HOT_INLINE rdp_color stage_blend_cycle(", 1),
    ("E7d", "src/core/stage_front.h", "static SR_ALWAYS_INLINE stage_lod_result stage_lod_resolve(",
     "static SR_HOT_INLINE stage_lod_result stage_lod_resolve(", 1),
    ("E5", "src/core/sr.c", "    queued_batch *owned = ctx->executor ? malloc(sizeof(*owned)) : NULL;\n",
     "    queued_batch *owned = (ctx->executor && !sr_render_inline()) ? malloc(sizeof(*owned)) : NULL;\n", 1),
    ("E6", "src/core/sr.c", "    const uint32_t workers = sr_threads_count();\n",
     "    const uint32_t workers = sr_threads_count();\n"
     "    {   /* LUAp0rt V1_C5P E6: the lane count may differ per batch (executor vs caller): reseed when it changes */\n"
     "        static uint32_t lanes_last;\n"
     "        if (workers != lanes_last) { ctx->workers_seeded = false; lanes_last = workers; }\n"
     "    }\n", 1),
    ("E2a", "src/core/vi.c",
     "    static _Thread_local vi_aa_texel texels[3][ROW_TEXELS];\n"
     "    static _Thread_local vi_filtered_texel stage[VI_MAX_SOURCE_WIDTH * SOFTRDP_SCALE + 2u];\n",
     "    /* LUAp0rt V1_C5 E2: per-thread copies without TLS (sr_tls.h) */\n"
     "    static vi_aa_texel texels_slots[SR_TLS_SLOTS][3][ROW_TEXELS];\n"
     "    static vi_filtered_texel stage_slots[SR_TLS_SLOTS][VI_MAX_SOURCE_WIDTH * SOFTRDP_SCALE + 2u];\n"
     "    const uint32_t tls_slot = sr_tls_slot();\n"
     "    vi_aa_texel (*const texels)[ROW_TEXELS] = texels_slots[tls_slot];\n"
     "    vi_filtered_texel *const stage = stage_slots[tls_slot];\n", 1),
    ("E2b", "src/core/vi.c",
     "    static _Thread_local uint8_t dither[(VI_MAX_SOURCE_WIDTH * SOFTRDP_SCALE + 2u) *\n"
     "                                        sizeof(vi_aa_texel)];\n",
     "    static uint8_t dither_slots[SR_TLS_SLOTS][(VI_MAX_SOURCE_WIDTH * SOFTRDP_SCALE + 2u) *\n"
     "                                              sizeof(vi_aa_texel)];\n"
     "    uint8_t *const dither = dither_slots[tls_slot];\n", 1),
    ("E2c", "src/core/vi.c",
     "        static _Thread_local sr_rgba8 blended[VI_MAX_SOURCE_WIDTH * SOFTRDP_SCALE];\n",
     "        static sr_rgba8 blended_slots[SR_TLS_SLOTS][VI_MAX_SOURCE_WIDTH * SOFTRDP_SCALE];\n"
     "        sr_rgba8 *const blended = blended_slots[sr_tls_slot()];\n", 1),
    ("E2d", "src/core/vi.c", NOISE_OLD, NOISE_NEW, 2),
    ("E2e", "src/core/vi.c",
     "    static _Thread_local sr_rgba8 blended[VI_MAX_SOURCE_WIDTH * SOFTRDP_SCALE]; \\\n",
     "    static sr_rgba8 blended_slots[SR_TLS_SLOTS][VI_MAX_SOURCE_WIDTH * SOFTRDP_SCALE]; \\\n"
     "    sr_rgba8 *const blended = blended_slots[sr_tls_slot()];                    \\\n", 1),
    ("E2f", "src/core/vi.c", '#include "vi.h"\n', '#include "vi.h"\n#include "sr_tls.h"   /* LUAp0rt V1_C5 E2 */\n', 1),
    ("E3a", "src/core/primitive.c",
     "static _Thread_local rdp_primitive_state cache_primitive;\n"
     "static _Thread_local uint32_t cache_tile;\n"
     "static _Thread_local uint8_t cache_max_level;\n"
     "static _Thread_local bool cache_has_texture;\n"
     "static _Thread_local bool cache_has_shade;\n"
     "static _Thread_local bool cache_fill_mode;\n"
     "static _Thread_local bool cache_valid;\n"
     "static _Thread_local bool cache_dirty;\n"
     "static _Atomic uint32_t cache_generation = 1u;\n"
     "static _Thread_local uint32_t cache_seen_generation;\n",
     "/* LUAp0rt V1_C5 E3: the per-thread primitive cache without TLS (sr_tls.h): one copy per SoftRDP thread. */\n"
     "typedef struct sr_prim_cache {\n"
     "    rdp_primitive_state primitive;\n"
     "    uint32_t tile;\n"
     "    uint8_t max_level;\n"
     "    bool has_texture, has_shade, fill_mode, valid, dirty;\n"
     "    uint32_t seen_generation;\n"
     "} sr_prim_cache;\n"
     "static sr_prim_cache sr_prim_cache_slots[SR_TLS_SLOTS];\n"
     "#define cache_primitive (sr_prim_cache_slots[sr_tls_slot()].primitive)\n"
     "#define cache_tile (sr_prim_cache_slots[sr_tls_slot()].tile)\n"
     "#define cache_max_level (sr_prim_cache_slots[sr_tls_slot()].max_level)\n"
     "#define cache_has_texture (sr_prim_cache_slots[sr_tls_slot()].has_texture)\n"
     "#define cache_has_shade (sr_prim_cache_slots[sr_tls_slot()].has_shade)\n"
     "#define cache_fill_mode (sr_prim_cache_slots[sr_tls_slot()].fill_mode)\n"
     "#define cache_valid (sr_prim_cache_slots[sr_tls_slot()].valid)\n"
     "#define cache_dirty (sr_prim_cache_slots[sr_tls_slot()].dirty)\n"
     "static _Atomic uint32_t cache_generation = 1u;\n"
     "#define cache_seen_generation (sr_prim_cache_slots[sr_tls_slot()].seen_generation)\n", 1),
    ("E3b", "src/core/primitive.c", '#include "primitive.h"\n',
     '#include "primitive.h"\n#include "sr_tls.h"   /* LUAp0rt V1_C5 E3 */\n', 1),
    # E4: the smallest render batch becomes a build parameter (default = upstream's 8192 words: no change unless set)
    ("E4a", "src/core/sr.c", "    ctx->batch_target_words = 8192u;\n",
     "#ifndef SR_BATCH_MIN_WORDS   /* LUAp0rt V1_C5 E4: build parameter, upstream's value by default */\n"
     "#define SR_BATCH_MIN_WORDS 8192u\n#endif\n    ctx->batch_target_words = SR_BATCH_MIN_WORDS;\n", 1),
    ("E4b", "src/core/sr.c", "        ctx->batch_target_words = target < 8192u ? 8192u :\n",
     "        ctx->batch_target_words = target < SR_BATCH_MIN_WORDS ? SR_BATCH_MIN_WORDS :\n", 1),
]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--archive", required=True)
    ap.add_argument("--stage", required=True)
    a = ap.parse_args()
    raw = open(a.archive, "rb").read()
    if hashlib.sha256(raw).hexdigest() != ARCHIVE_SHA:
        sys.exit("FAIL: the SoftRDP archive is not the pinned file")
    tar = gzip.decompress(raw)
    if hashlib.sha256(tar).hexdigest() != TAR_SHA:
        sys.exit("FAIL: the archive content is not git archive 8444c312")
    if os.path.exists(a.stage):
        shutil.rmtree(a.stage)
    os.makedirs(a.stage)
    with tarfile.open(fileobj=io.BytesIO(tar)) as t:
        for m in t.getmembers():
            if not (m.name == "softrdp" or m.name.startswith("softrdp/")) or ".." in m.name.split("/") or m.issym() or m.islnk():
                sys.exit(f"FAIL: unexpected archive member {m.name}")
        t.extractall(a.stage, filter="data")
    root = os.path.join(a.stage, "softrdp")
    for tag, rel, old, new, want in EDITS:
        p = os.path.join(root, rel)
        s = open(p, encoding="utf-8").read()
        n = s.count(old)
        if n != want:
            sys.exit(f"FAIL: {tag} {rel}: expected {want} match(es), found {n}")
        open(p, "w", encoding="utf-8", newline="\n").write(s.replace(old, new))
        print(f"  {tag} {rel}: applied ({n})")
    open(os.path.join(root, "src/core/sr_tls.h"), "w", encoding="utf-8", newline="\n").write(SR_TLS_H)
    for rel in ("src/core/vi.c", "src/core/primitive.c"):
        if "_Thread_local" in open(os.path.join(root, rel), encoding="utf-8").read():
            sys.exit(f"FAIL: {rel} still declares _Thread_local storage")
    print(f"staged SoftRDP 8444c312 at {root}: {len(EDITS)} edit(s), sr_tls.h written; no _Thread_local left")


if __name__ == "__main__":
    main()
