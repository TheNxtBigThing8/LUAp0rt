#!/usr/bin/env python3
"""LUAp0rt integrated release candidate (Claude 2026-11-28) -- ONE bundle: the frontend + GBA + SNES + PS1 + N64 consumers,
plus the PS1 Enhanced 2x image, and its launcher.

Built from experimental/psx_n64/launcher/mkbundle_exp.py (imported, never edited: its image(), w32fnv and lua_img derive
every fact from the ELF/bin pairs) and the two hardware-run launcher edits it already carries forward:
  G  geometry H 0xC0000 = THREE 0x40000 mappings (768 KiB) -- the N64 R3 session's slot (hardware-run 2026-11-27, 40/0).
     Placement stays H - __data_start for every image, so the frontend sits at slot+0x70000, GBA and PS1 at 0x60000,
     SNES at 0x90000, the PS1 2x image at 0x40000, N64 at 0.
  K  SLOT+H CHECK (FRONTEND_PSX2X, hardware-run 2026-11-27): the largest RW span at slot+H is proven unmapped before
     anything is staged; any mapped page = REFUSED, nothing executed. (The N64 span, 0x1990000, is the largest: 1,636 pages.)
  R  SHELL-L1 R1 (--shell-l1r, as every USB1 send): the 300 ms post-return wait is skipped only when the consumer the
     shell launched returned its own clean exit.
and one new edit:
  A  PS1 image choice. CONS[2] (the hardware-passed USB1 PS1 image, dfxvideo) carries `alt = 9`; CONS[9] is the PSX2X
     image (psx_gpu genuine 2x, hardware-passed standalone 2026-11-27, the same PS1 main.c). When the frontend's request
     for system 2 has the graphics bits VALID (0x100) with resolution code 1 (Enhanced 2x) -- fe_gfx_req_flags in the
     frontend, n64_settings.h's layout -- the shell stages and enters CONS[9] instead. Every other request takes CONS[2]
     exactly as before. Both images accept system 2 and return -910.
Consumers: CONS[0] gba -610, [1] snes -710, [2] psx -910, [3] n64 -1010 (N64_EXIT), [9] psx2x -910 (only via `alt`).

usage: mkbundle_rc.py --build NAME --frontend-elf/bin --gba-elf/bin --snes-elf/bin --psx-elf/bin --n64-elf/bin
                      --psx2x-elf/bin --template luaport_shell.lua.in --out-bundle B --out-lua L --out-truth T
"""
import argparse, hashlib, importlib.util, os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
EXP = os.path.normpath(os.path.join(HERE, "..", "..", "psx_n64", "launcher", "mkbundle_exp.py"))
spec = importlib.util.spec_from_file_location("mkbundle_exp", EXP)
m = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m)
assert (m.H, m.PAGE, m.CHUNK, m.MAPS) == (0x60000, 0x4000, 0x40000, 2), "mkbundle_exp.py geometry is not the proven one"
m.H, m.MAPS = 0xC0000, 3
GUARD_SRC = os.path.normpath(os.path.join(HERE, "..", "..", "psx2x_console", "tools", "mkbundle_psx2x.py"))
GUARD = open(GUARD_SRC, encoding="utf-8").read().split("GUARD = '''", 1)[1].split("'''", 1)[0]
ANCHOR_SLOT = ('ulog(string.format("SHELL SLOT rx %s..%s (%d mappings; the reservation ends AT slot+H %s)",\n'
               '                   hx(slot_rx), hx(slot_rx + G1.H), nmaps, hx(slot_rx + G1.H)))\n')
ALT_ANCHOR = "    local c = G1.CONS[sys]\n"
ALT_BLOCK = """    local c = G1.CONS[sys]
    -- RC (N64 frontend, 2026-11-28): the frontend's per-game graphics choice can ask for a consumer's alternate image. Only
    -- the PS1 has one: request flags VALID (0x100) with resolution code 1 (bits 9..11) = Enhanced 2x -> the PSX2X image.
    -- Every other request (and every other system) takes the consumer's own image exactly as before.
    if c and c.alt and G1.CONS[c.alt] then
        local rq = r32(0x2C0)
        if (rq & 0x100) ~= 0 and ((rq >> 9) & 7) == 1 then
            ulog(string.format("SHELL IMAGE: system %d request flags 0x%X ask for Enhanced 2x -> %s instead of %s", sys, rq, G1.CONS[c.alt].id, c.id))
            c = G1.CONS[c.alt]
        end
    end
"""
CONSUMERS = [  # (key, id, cli prefix, clean exit, extra)
    (0, "gba", "gba", -610, ""), (1, "snes", "snes", -710, ""), (2, "psx", "psx", -910, ", alt = 9"),
    (3, "n64", "n64", -1010, ""), (9, "psx2x", "psx2x", -910, ""),
]


def once(s, old, new, what):
    if s.count(old) != 1:
        sys.exit(f"{what}: expected exactly one anchor, found {s.count(old)}")
    return s.replace(old, new)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", required=True)
    for p in ["frontend"] + [c[2] for c in CONSUMERS]:
        ap.add_argument(f"--{p}-elf", required=True); ap.add_argument(f"--{p}-bin", required=True)
    for p in ("template", "out-bundle", "out-lua", "out-truth"):
        ap.add_argument(f"--{p}", required=True)
    a = ap.parse_args()
    fe = m.image("frontend", a.frontend_elf, a.frontend_bin)
    imgs = [(k, m.image(ident, getattr(a, f"{p}_elf"), getattr(a, f"{p}_bin")), clean, extra) for k, ident, p, clean, extra in CONSUMERS]
    off, parts, offs = 0, [], {}
    for k, img, _, _ in imgs:
        offs[k] = off; parts.append(img["data"]); off += img["len"]
    fe_off = off
    bundle = b"".join(parts) + fe["data"]
    if len(bundle) > 0x400000:
        sys.exit(f"bundle {len(bundle)} B exceeds the shell's 4 MiB receive buffer")
    sha = hashlib.sha256(bundle).hexdigest()
    ends = [fe["place"] + fe["len"]] + [img["place"] + img["len"] for _, img, _, _ in imgs]
    if max(ends) + 64 > m.H:
        sys.exit("the pristine verifier does not fit after the largest image end")
    data = "\n".join([
        "local G1 = {",
        f'  BUILD = "{a.build}", BUNDLE_LEN = {len(bundle)}, BUNDLE_SHA256 = "{sha}",',
        f"  H = {m.H:#x}, PAGE = {m.PAGE:#x}, CHUNK = {m.CHUNK:#x}, MAPS = {m.MAPS}, N_CONS = {len(imgs)},",
        f"  FE = {m.lua_img(fe, fe_off)},",
        "  CONS = {",
    ] + [f"    [{k}] = {m.lua_img(img, offs[k], f', clean = {clean}{extra}')}," for k, img, clean, extra in imgs] + [
        "  },",
        "}",
        "local AUTO = { cycles = 0, dwell_ms = 4000, play_frames = 600 }",
    ])
    tpl = open(a.template, encoding="utf-8").read()
    for key in ("@@DATA@@", "@@BUILD@@"):
        if tpl.count(key) != 1:
            sys.exit(f"template: expected exactly one {key}")
    lua = tpl.replace("@@DATA@@", data).replace("@@BUILD@@", a.build)
    if "@@" in lua:
        sys.exit("template: unrendered @@ marker")
    lua = once(lua, m.SHELL_L1_ANCHOR, m.SHELL_L1R_BLOCK, "R post-return wait")
    lua = once(lua, m.SHELL_L1R_CALL_ANCHOR, m.SHELL_L1R_CALL, "R consumer native_call")
    lua = once(lua, ANCHOR_SLOT, ANCHOR_SLOT + GUARD, "K SLOT+H CHECK")
    lua = once(lua, ALT_ANCHOR, ALT_BLOCK, "A PS1 image choice")
    open(a.out_bundle, "wb").write(bundle)
    open(a.out_lua, "w", encoding="utf-8", newline="\n").write(lua)
    raw = lua.encode("utf-8")
    lines = [f"build            {a.build}",
             "shell-l1r        ON (R1: wait skipped only when the consumer the shell launched returned its own clean exit)",
             f"bundle           {len(bundle)} B  sha256 {sha}",
             f"geometry         H {m.H:#x}  PAGE {m.PAGE:#x}  CHUNK {m.CHUNK:#x}  MAPS {m.MAPS}  (three 0x40000 mappings); SLOT+H CHECK; PS1 2x image choice (alt)"]
    for k, img, clean, extra in imgs + [(None, fe, None, "")]:
        o = fe_off if k is None else offs[k]
        lines.append(f"{img['id']:<16} off {o}  len {img['len']}  place {img['place']:#x}  data_start {img['data_start']:#x}  "
                     f"bss_end {img['bss_end']:#x}  rw_span {m.pgup(img['bss_end'] - img['data_start']):#x}  "
                     f"w32fnv {img['fnv_hi']:08X}{img['fnv_lo']:08X}  memcmp_off {img['memcmp_off']:#x}  memcmp_size {img['memcmp_size']}"
                     + (f"  CONS[{k}] clean {clean}{extra.replace(', ', '  ')}" if k is not None else "") + f"  sha256 {hashlib.sha256(img['data']).hexdigest()}")
    lines.append(f"pristine         slot+0x{max(ends):X} (largest image end)")
    lines.append(f"launcher         {len(raw)} B  sha256 {hashlib.sha256(raw).hexdigest()}")
    truth = "\n".join(lines) + "\n"
    open(a.out_truth, "w", encoding="utf-8", newline="\n").write(truth)
    sys.stdout.write(truth)


if __name__ == "__main__":
    main()
