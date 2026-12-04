#!/usr/bin/env python3
"""LUAp0rt V1_C6 E8 -- the RS-1 correction to SoftRDP (Claude Opus 5.5, 2026-12-01). PC only.

Runs AFTER v1_c5/n64/tools/softrdp_patch.py (the sealed V1_C5P tool, E1..E7, unchanged) on the tree it staged, and
applies E8 as exact, counted text replacements; any mismatch stops the build. The vendored archive is never modified.

RS-1 (v1_c5/V1_C5P_DECISIONS.md): SoftRDP's workers own scanlines by index (y % lanes), but a pixel lives at
color_image.address + (y * width + x) * bpp. A command that can touch a column at or past the image width (a fill
rectangle whose inclusive right edge is the width, as in Mortal Kombat 4) writes into memory of a LATER scanline, which
another worker owns, with no ordering between the two: a data race (ThreadSanitizer: fill_rect_16).

E8 keeps every pixel and every command order of upstream and removes the cross-worker access:
  * the command producer (sr.c, where upstream already cuts segments for its render-target and texture hazards) tracks
    the colour image, the scissor and the cycle type, and computes for each draw command an UPPER BOUND on the last
    column any of its render paths can touch (raster.c: clip_rect_to_scissor, the span clamps to the scissor, and the
    coverage gate in render_segment, which skips a pixel with no covered sample before any memory access);
  * a draw whose bound reaches the image width -- or whose colour image (or depth image, when depth is used) runs past
    the end of RDRAM and wraps, or whose colour and depth images overlap -- is placed in a segment of its own, cut
    before and after with upstream's own segment cut (cmdbuf_cut: every worker joins at each cut);
  * in such a segment the lead worker renders every scanline (offset 0, stride 1: upstream's single-worker path) and
    the other workers replay the commands (their state stays identical) but render no scanline;
  * a texture load closes such a segment (a load replays on every worker and reads RDRAM).
Every other segment runs exactly as before. 8bpp images are left alone: every 8bpp writer already runs on the lead
worker (raster.c: ordered_hidden). With one worker (no executor) nothing changes at all.

E9 closes the second hazard of the same family, found by the V1_C6 ThreadSanitizer matrix (Majora's Mask, 15 reports,
present in V1_C5P too): a texture load replays on every worker and reads RDRAM, while the pending draws of the same
segment write it on their own workers. Upstream cuts the segment before such a load (tmem_load_needs_flush), but its test
looks only at the texture image's BASE address against the colour / depth image's extent under the CURRENT scissor: a
load whose rows reach into the image from an earlier base, or one after the scissor was narrowed, slipped through.
E9 keeps upstream's test and adds the exact one: the byte range the load unit will read (tmem.c load_lines: first and
last line, first texel, step count and size, 8 bytes per read, the image masked like RDRAM) against the colour and depth
ranges the pending draws can have written (every row any draw on this image has reached -- fb_height -- or the scissor's,
whichever is more). An overlap, or a range that wraps the end of RDRAM, cuts the segment as upstream's own test does.
E9 can only add cuts. With one worker (no executor) it does nothing.

SR_RS1_STATS (PC harness builds only): counts the draws and segments affected and prints one line at sr_destroy.

Usage: softrdp_rs1_patch.py --stage STAGE   (STAGE = the --stage given to softrdp_patch.py)
"""
import argparse, os, sys

sys.dont_write_bytecode = True

FUNCS = r'''
/* LUAp0rt V1_C6 E8 (RS-1; staged by v1_c6/n64/tools/softrdp_rs1_patch.py). Workers own scanlines by index, and a pixel
 * lives at color_image.address + (y * width + x) * bpp: a command that can touch a column at or past the image width
 * reaches memory of a later scanline, which another worker owns. Such a draw, with the state commands after it up to
 * the next ordinary draw or texture load, runs as a segment of its own on the lead worker alone (the other workers
 * replay it and render no scanline), joined by upstream's segment cuts before and after: the same pixels in the same
 * order as one worker. rs1_last_column is an upper bound on the columns each render path reaches, so the test can
 * only add cuts, never miss one. */
#ifdef SR_RS1_STATS
#include <stdio.h>
#endif
static bool rs1_is_draw(rdp_command_id id)
{
    return (id >= RDP_CMD_FILL_TRIANGLE && id <= RDP_CMD_SHADE_TEXTURE_ZBUFFER_TRIANGLE) ||
           id == RDP_CMD_TEXTURE_RECTANGLE || id == RDP_CMD_TEXTURE_RECTANGLE_FLIP ||
           id == RDP_CMD_FILL_RECTANGLE;
}

/* The last hardware column a draw can touch:
 *  - fill and copy treat the scissor's high x edge as inclusive (clip_rect_to_scissor; the fill span clamp;
 *    a copy triangle's span ends at floor(edge)), one and two cycle as exclusive: a pixel there has no sample
 *    left of the clamped edge, and render_segment skips it before any memory access;
 *  - a rectangle also stops at its own right edge: xl >> 2 as decoded, (xl - 1) >> 2 for a one- or two-cycle
 *    texture rectangle. At 2x every bound holds in hardware columns (the raster grid is the scaled hardware grid). */
static uint32_t rs1_last_column(const sr_context *ctx, const rdp_command *cmd, bool whole)
{
    const uint32_t sx1 = ctx->rs1_scissor_x1;
    uint32_t last = whole ? sx1 >> 2 : (sx1 ? (sx1 - 1u) >> 2 : 0u);
    if (cmd->id == RDP_CMD_TEXTURE_RECTANGLE || cmd->id == RDP_CMD_TEXTURE_RECTANGLE_FLIP ||
        cmd->id == RDP_CMD_FILL_RECTANGLE) {
        const uint32_t xl = cmd->decoded.rect.xl;
        const uint32_t rect = (!whole && cmd->id != RDP_CMD_FILL_RECTANGLE)
            ? (xl ? (xl - 1u) >> 2 : 0u) : xl >> 2;
        if (rect < last) last = rect;
    }
    return last;
}

static bool rs1_crosses_rows(const sr_context *ctx, const rdp_command *cmd)
{
    if (ctx->rs1_size == (uint32_t)RDP_SIZE_8BPP) return false;   /* lead worker only already */
    const bool whole = ctx->rs1_cycle == (uint8_t)RDP_CYCLE_FILL || ctx->rs1_cycle == (uint8_t)RDP_CYCLE_COPY;
    const uint32_t width = ctx->rs1_width;
    if (rs1_last_column(ctx, cmd, whole) >= width) return true;
    /* Rows a draw can reach: up to (scissor y1 - 1) >> 2 (every path clips there). An image that runs past the end
     * of RDRAM wraps (mask_addr) onto other scanlines; so do overlapping colour and depth images. */
    const uint64_t rdram = ctx->memory.rdram_size;
    const uint64_t rows = ctx->rs1_scissor_y1 ? (uint64_t)((ctx->rs1_scissor_y1 - 1u) >> 2) + 1u : 0u;
    const uint64_t bpp = ctx->rs1_size == (uint32_t)RDP_SIZE_32BPP ? 4u
                       : ctx->rs1_size == (uint32_t)RDP_SIZE_16BPP ? 2u : 1u;
    const uint64_t color_begin = ctx->rs1_color_addr;
    const uint64_t color_end = color_begin + rows * width * bpp;
    if (color_end > rdram) return true;
    if (!whole && (ctx->fb_z_update || ctx->fb_z_compare)) {
        const uint64_t depth_begin = ctx->fb_depth_addr & (ctx->memory.rdram_size - 1u);
        const uint64_t depth_end = depth_begin + rows * width * 2u;
        if (depth_end > rdram) return true;
        if (depth_begin < color_end && color_begin < depth_end) return true;
    }
    return false;
}

/* Called for every decoded command, after hazard_track and before the command is buffered. */
static void rs1_track(sr_context *ctx, const rdp_command *cmd)
{
    switch (cmd->id) {
    case RDP_CMD_SET_COLOR_IMAGE:
        ctx->rs1_color_addr = cmd->decoded.set_color_image.address & (ctx->memory.rdram_size - 1u);
        ctx->rs1_width = cmd->decoded.set_color_image.width;
        ctx->rs1_size = (uint32_t)cmd->decoded.set_color_image.size;
        return;
    case RDP_CMD_SET_SCISSOR:
        ctx->rs1_scissor_x1 = cmd->decoded.set_scissor.x1;
        ctx->rs1_scissor_y1 = cmd->decoded.set_scissor.y1;
        return;
    case RDP_CMD_SET_OTHER_MODES:
        ctx->rs1_cycle = (uint8_t)cmd->decoded.set_other_modes.cycle_type;
        return;
    case RDP_CMD_LOAD_TILE:
    case RDP_CMD_LOAD_BLOCK:
    case RDP_CMD_LOAD_TLUT:
        /* a load replays on every worker and reads RDRAM: never in a segment the lead writes alone */
        if (ctx->rs1_serial_open && !cmdbuf_cut(ctx)) cmdbuf_flush(ctx);
        ctx->rs1_serial_open = false;
        return;
    default:
        break;
    }
    if (!ctx->executor || !rs1_is_draw(cmd->id)) return;   /* one worker: nothing runs side by side */
    const bool serial = rs1_crosses_rows(ctx, cmd);
#ifdef SR_RS1_STATS
    ctx->rs1_draws++;
    if (serial) ctx->rs1_serial_draws++;
#endif
    if (serial == ctx->rs1_serial_open) return;
    if (!cmdbuf_cut(ctx)) cmdbuf_flush(ctx);
    ctx->rs1_serial_open = serial;
}

'''

# (tag, file, old, new, expected count)
EDITS = [
    ("E8a", "src/core/sr_internal.h",
     "    uint32_t color_addr, depth_addr, color_bytes, depth_bytes;\n} command_batch;\n",
     "    uint32_t color_addr, depth_addr, color_bytes, depth_bytes;\n"
     "    bool rs1_serial;   /* LUAp0rt V1_C6 E8 (RS-1): rendered by the lead worker alone */\n"
     "} command_batch;\n", 1),
    ("E8b", "src/core/sr_internal.h",
     "    uint32_t vi_frame_count;\n};\n",
     "    uint32_t vi_frame_count;\n"
     "    /* LUAp0rt V1_C6 E8 (RS-1): the producer's view of the state the workers will draw with (rdp_state_init's\n"
     "     * defaults until a command sets it), and whether the open segment is one for the lead worker alone. */\n"
     "    uint32_t rs1_color_addr, rs1_width, rs1_size, rs1_scissor_x1, rs1_scissor_y1;\n"
     "    uint8_t rs1_cycle;\n"
     "    bool rs1_serial_open;\n"
     "    uint64_t rs1_draws, rs1_serial_draws, rs1_serial_segments;   /* SR_RS1_STATS only */\n"
     "};\n", 1),
    ("E8c", "src/core/sr.c",
     "    sr_result result[SR_THREADS_MAX];\n} replay_job;\n",
     "    sr_result result[SR_THREADS_MAX];\n"
     "    bool rs1_serial;   /* LUAp0rt V1_C6 E8 */\n"
     "} replay_job;\n", 1),
    ("E8d", "src/core/sr.c",
     "    rdp->worker_offset = worker_id;\n    rdp->worker_stride = worker_count;\n",
     "    rdp->worker_offset = worker_id;\n    rdp->worker_stride = worker_count;\n"
     "    if (j->rs1_serial) {   /* LUAp0rt V1_C6 E8: the lead renders every scanline; the others none (y % 2 is never 2) */\n"
     "        rdp->worker_offset = worker_id == 0u ? 0u : 2u;\n"
     "        rdp->worker_stride = worker_id == 0u ? 1u : 2u;\n"
     "    }\n", 1),
    ("E8e", "src/core/sr.c",
     "    if (workers > 1u) ctx->workers_seeded = true;\n",
     "    if (workers > 1u) ctx->workers_seeded = true;\n"
     "    job.rs1_serial = batch->rs1_serial && workers > 1u;   /* LUAp0rt V1_C6 E8 */\n"
     "#ifdef SR_RS1_STATS\n"
     "    if (job.rs1_serial) ctx->rs1_serial_segments++;\n"
     "#endif\n", 1),
    ("E8f", "src/core/sr.c",
     "    segment.depth_addr = ctx->fb_depth_addr;\n",
     "    segment.depth_addr = ctx->fb_depth_addr;\n"
     "    segment.rs1_serial = ctx->rs1_serial_open;   /* LUAp0rt V1_C6 E8 */\n", 1),
    ("E8g", "src/core/sr.c",
     "    ctx->fb_depth_access_pending = false;\n}\n",
     "    ctx->fb_depth_access_pending = false;\n"
     "    ctx->rs1_serial_open = false;   /* LUAp0rt V1_C6 E8: every cut and flush closes the segment */\n"
     "}\n", 1),
    ("E8h", "src/core/sr.c",
     "static void rdp_state_init(rdp_state *state)\n{\n",
     FUNCS + "static void rdp_state_init(rdp_state *state)\n{\n", 1),
    ("E8i", "src/core/sr.c",
     "            hazard_track(ctx, &probe);\n        }\n\n        if (!cmdbuf_append(ctx, ctx->cmd_words, ctx->cmd_word_count)) {\n",
     "            hazard_track(ctx, &probe);\n"
     "            rs1_track(ctx, &probe);   /* LUAp0rt V1_C6 E8 */\n"
     "        }\n\n        if (!cmdbuf_append(ctx, ctx->cmd_words, ctx->cmd_word_count)) {\n", 1),
    ("E8j", "src/core/sr.c",
     "            if (rdp_decode_command(&probe) == SR_OK) hazard_track(ctx, &probe);\n",
     "            if (rdp_decode_command(&probe) == SR_OK) {\n"
     "                hazard_track(ctx, &probe);\n"
     "                rs1_track(ctx, &probe);   /* LUAp0rt V1_C6 E8: the flush closed the segment */\n"
     "            }\n", 1),
    ("E8k", "src/core/sr.c",
     "    ctx->scissor_yhi = 480u << 2;  /* matches rdp_state_init's scissor default */\n",
     "    ctx->scissor_yhi = 480u << 2;  /* matches rdp_state_init's scissor default */\n"
     "    ctx->rs1_width = 320u;   /* LUAp0rt V1_C6 E8: rdp_state_init's colour image and scissor */\n"
     "    ctx->rs1_size = (uint32_t)RDP_SIZE_16BPP;\n"
     "    ctx->rs1_scissor_x1 = 640u << 2;\n"
     "    ctx->rs1_scissor_y1 = 480u << 2;\n"
     "    ctx->rs1_cycle = (uint8_t)RDP_CYCLE_1;\n", 1),
    ("E8l", "src/core/sr.c",
     "void sr_destroy(sr_context *ctx)\n{\n    if (!ctx) return;\n    sr_async_destroy(ctx->executor);\n",
     "void sr_destroy(sr_context *ctx)\n{\n    if (!ctx) return;\n    sr_async_destroy(ctx->executor);\n"
     "#ifdef SR_RS1_STATS\n"
     "    fprintf(stderr, \"SR RS-1: %llu of %llu draws on the lead worker alone, %llu segments (scale %d)\\n\",\n"
     "            (unsigned long long)ctx->rs1_serial_draws, (unsigned long long)ctx->rs1_draws,\n"
     "            (unsigned long long)ctx->rs1_serial_segments, (int)SOFTRDP_SCALE);\n"
     "#endif\n", 1),
]

E9_FUNC = r'''/* LUAp0rt V1_C6 E9 (RS-1, the load hazard; staged by v1_c6/n64/tools/softrdp_rs1_patch.py). True when the bytes this
 * load will read can overlap what the pending draws of the open segment write: then the load must see their output, so
 * the segment is cut before it (upstream's rule; its own base-address test, tmem_load_needs_flush, is kept beside this).
 * The read range follows tmem.c load_lines; the written range covers every row any draw on this image has reached. */
static bool rs1_load_overlaps(const sr_context *ctx, const rdp_command *cmd)
{
    if (!ctx->executor || (!ctx->fb_color_write_pending && !ctx->fb_depth_write_pending)) return false;
    const uint64_t rdram = ctx->memory.rdram_size;
    if (!rdram) return true;
    const bool block = cmd->id == RDP_CMD_LOAD_BLOCK, tlut = cmd->id == RDP_CMD_LOAD_TLUT;
    const uint32_t size = ctx->rs1_tex_size, frac = block ? 0u : 2u;
    const uint32_t first_line = block ? (cmd->decoded.load.tl & 0x3ffu) : ((uint32_t)cmd->decoded.load.tl >> 2);
    const uint32_t last_line = block ? first_line : ((uint32_t)cmd->decoded.load.th >> 2);
    const uint32_t first_texel = (uint32_t)cmd->decoded.load.sl >> frac;
    const uint32_t texels = ((((uint32_t)cmd->decoded.load.sh >> frac) - first_texel) + 1u) & 0xfffu;
    const bool entry = tlut && size == (uint32_t)RDP_SIZE_16BPP, nibble = size == (uint32_t)RDP_SIZE_4BPP;
    const uint64_t step_bytes = entry ? 2u : nibble ? 1u : 8u;
    const uint32_t step_texels = entry ? 1u : nibble ? 4u : (16u >> size);
    const uint64_t steps = (texels + step_texels - 1u) / step_texels;
    const uint64_t base = ctx->tex_addr & (rdram - 1u), width = ctx->rs1_tex_width;
    const uint64_t first = (base + ((((uint64_t)first_line * width + first_texel) << size) >> 1)) & ~7ull;
    const uint64_t last = base + ((((uint64_t)last_line * width + first_texel) << size) >> 1) +
                          (steps ? steps - 1u : 0u) * step_bytes + 8u;
    if (last > rdram) return true;   /* the read wraps the end of RDRAM */
    uint64_t rows = ctx->scissor_yhi ? ((uint64_t)(ctx->scissor_yhi - 1u) >> 2) + 1u : 1u;
    if (ctx->fb_height > rows) rows = ctx->fb_height;
    const uint64_t w = ctx->rs1_width;
    if (ctx->fb_color_write_pending) {
        const uint64_t bpp = ctx->rs1_size == (uint32_t)RDP_SIZE_32BPP ? 4u
                           : ctx->rs1_size == (uint32_t)RDP_SIZE_16BPP ? 2u : 1u;
        const uint64_t c0 = ctx->rs1_color_addr, c1 = c0 + rows * w * bpp;
        if (c1 > rdram || (first < c1 && c0 < last)) return true;
    }
    if (ctx->fb_depth_write_pending) {
        const uint64_t d0 = ctx->fb_depth_addr & (rdram - 1u), d1 = d0 + rows * w * 2u;
        if (d1 > rdram || (first < d1 && d0 < last)) return true;
    }
    return false;
}

'''

EDITS += [
    ("E9a", "src/core/sr_internal.h",
     "    uint64_t rs1_draws, rs1_serial_draws, rs1_serial_segments;   /* SR_RS1_STATS only */\n",
     "    uint64_t rs1_draws, rs1_serial_draws, rs1_serial_segments;   /* SR_RS1_STATS only */\n"
     "    uint32_t rs1_tex_width, rs1_tex_size;   /* LUAp0rt V1_C6 E9: the texture image the next load reads */\n"
     "    uint64_t rs1_load_cuts;                 /* SR_RS1_STATS only: loads E9 cut that upstream's test let through */\n", 1),
    ("E9b", "src/core/sr.c",
     "static bool hazard_needs_flush(const sr_context *ctx, const rdp_command *cmd)\n{\n",
     E9_FUNC + "static bool hazard_needs_flush(const sr_context *ctx, const rdp_command *cmd)\n{\n", 1),
    ("E9c", "src/core/sr.c",
     "        return tmem_load_needs_flush(ctx);\n    default:\n        return false;\n    }\n}\n\n/* Applied after any flush",
     "        if (tmem_load_needs_flush(ctx)) return true;\n"
     "        if (!rs1_load_overlaps(ctx, cmd)) return false;   /* LUAp0rt V1_C6 E9 */\n"
     "#ifdef SR_RS1_STATS\n"
     "        ((sr_context *)ctx)->rs1_load_cuts++;\n"
     "#endif\n"
     "        return true;\n"
     "    default:\n        return false;\n    }\n}\n\n/* Applied after any flush", 1),
    ("E9d", "src/core/sr.c",
     "    case RDP_CMD_SET_OTHER_MODES:\n        ctx->rs1_cycle = (uint8_t)cmd->decoded.set_other_modes.cycle_type;\n        return;\n",
     "    case RDP_CMD_SET_OTHER_MODES:\n        ctx->rs1_cycle = (uint8_t)cmd->decoded.set_other_modes.cycle_type;\n        return;\n"
     "    case RDP_CMD_SET_TEXTURE_IMAGE:   /* LUAp0rt V1_C6 E9 */\n"
     "        ctx->rs1_tex_width = cmd->decoded.set_texture_image.width;\n"
     "        ctx->rs1_tex_size = (uint32_t)cmd->decoded.set_texture_image.size;\n"
     "        return;\n", 1),
    ("E9e", "src/core/sr.c",
     "    ctx->rs1_cycle = (uint8_t)RDP_CYCLE_1;\n",
     "    ctx->rs1_cycle = (uint8_t)RDP_CYCLE_1;\n"
     "    ctx->rs1_tex_width = 1u;   /* LUAp0rt V1_C6 E9: rdp_state_init's texture image */\n"
     "    ctx->rs1_tex_size = (uint32_t)RDP_SIZE_16BPP;\n", 1),
    ("E9f", "src/core/sr.c",
     "    fprintf(stderr, \"SR RS-1: %llu of %llu draws on the lead worker alone, %llu segments (scale %d)\\n\",\n"
     "            (unsigned long long)ctx->rs1_serial_draws, (unsigned long long)ctx->rs1_draws,\n"
     "            (unsigned long long)ctx->rs1_serial_segments, (int)SOFTRDP_SCALE);\n",
     "    fprintf(stderr, \"SR RS-1: %llu of %llu draws on the lead worker alone, %llu segments; %llu loads cut by E9 (scale %d)\\n\",\n"
     "            (unsigned long long)ctx->rs1_serial_draws, (unsigned long long)ctx->rs1_draws,\n"
     "            (unsigned long long)ctx->rs1_serial_segments, (unsigned long long)ctx->rs1_load_cuts, (int)SOFTRDP_SCALE);\n", 1),
]

# what the stage must already be (the V1_C5P tool's edits), so E8 never lands on another tree
PRE = [("src/core/sr_defs.h", "LUAp0rt V1_C5P E5"), ("src/core/sr.c", "LUAp0rt V1_C5P E6"), ("src/core/sr.c", "sr_render_inline()"),
       ("src/core/sr_defs.h", "LUAp0rt V1_C5 E1")]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--stage", required=True)
    a = ap.parse_args()
    root = os.path.join(a.stage, "softrdp")
    for rel, mark in PRE:
        if mark not in open(os.path.join(root, rel), encoding="utf-8").read():
            sys.exit(f"FAIL: {rel} lacks '{mark}': run v1_c5/n64/tools/softrdp_patch.py on this stage first")
    if "LUAp0rt V1_C6 E8" in open(os.path.join(root, "src/core/sr.c"), encoding="utf-8").read():
        sys.exit("FAIL: E8 is already applied to this stage")
    for tag, rel, old, new, want in EDITS:
        p = os.path.join(root, rel)
        s = open(p, encoding="utf-8").read()
        n = s.count(old)
        if n != want:
            sys.exit(f"FAIL: {tag} {rel}: expected {want} match(es), found {n}")
        open(p, "w", encoding="utf-8", newline="\n").write(s.replace(old, new))
        print(f"  {tag} {rel}: applied ({n})")
    print(f"RS-1 correction E8 + E9 staged at {root}: {len(EDITS)} edit(s)")


if __name__ == "__main__":
    main()
