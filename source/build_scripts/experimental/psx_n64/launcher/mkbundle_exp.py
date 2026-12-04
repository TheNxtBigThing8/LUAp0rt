#!/usr/bin/env python3
"""LUAp0rt launch bundle builder (REV3.14g1) -- EXPERIMENTAL COPY for the PS1 consumer (PS1 + N64 challenge, 2026-11-26).

Only differences from native/launcher/mkbundle.py (which stays the sealed tool): optional --psx-elf/--psx-bin add a
third consumer, system 2 (LPL_SYS_PS1 in experimental/psx_n64/psx_direct/main.c) with clean exit -910 (PSX_EXIT),
placed after SNES in the bundle; N_CONS counts the consumers given. Without --psx-* every output is byte-identical
to the sealed tool's. The slot geometry (H 0x60000, two mappings) is NOT changed: the PS1 image must fit it.

Concatenates the consumer image(s) and the frontend image into one bundle and
renders native/launcher/luaport_shell.lua.in with the facts the shell needs:
sizes, offsets, placement, the 64-bit word FNV of every image and the bundle
length. Every fact is DERIVED from the ELF/bin pair (nm + the bytes), never
typed, and the proven slot geometry is asserted rather than assumed.

usage:
  mkbundle.py --build REV3.14g1 --frontend-elf F.elf --frontend-bin F.bin \
              --gba-elf G.elf --gba-bin G.bin --template shell.lua.in \
              --out-bundle B.bin --out-lua L.lua [--out-truth T.txt]

SHELL-L1 (2026-11-25, build switch --shell-l1, default OFF): without the switch every output is
byte-identical to before. With it, the one post-return wait line of native_call() is replaced by
SHELL_L1_BLOCK: the 300 ms margin is skipped only after a consumer returned exactly its own clean
exit; every other return keeps it. The 1.5 s settle before a native entry is not touched.
"""
import argparse
import hashlib
import subprocess
import sys

# The hardware-proven slot geometry (u1f_shell: H 0x60000, two mappings).
H, PAGE, CHUNK, MAPS = 0x60000, 0x4000, 0x40000, 2
MASK64 = (1 << 64) - 1
FNV_OFF = (0xCBF29CE4 << 32) | 0x84222325
FNV_P = 0x100000001B3


# SHELL-L1: the exact template line it replaces (must occur exactly once), and its replacement.
SHELL_L1_ANCHOR = "    sleep_ms(300)                        -- let the returned image's threads finish their last instructions\n"
SHELL_L1_BLOCK = """\
    -- SHELL-L1 (mkbundle --shell-l1): the 300 ms post-return margin is skipped ONLY when a consumer returned
    -- exactly its own clean exit. A consumer image creates no thread (it resolves no scePthreadCreate), hands
    -- the audio port back flushed and releases its own arena before it returns, so none of its code can still
    -- run. The frontend's returns (its mixer join does not gate FE_LAUNCH) and every other consumer status keep
    -- the 300 ms exactly as before. The settle before the next native entry is unchanged.
    local l1_st, l1_id = read64(ext + 0x00), nil
    if ext == EXT_CO then
        for _, l1_c in pairs(G1.CONS) do
            if addr == l1_c.entry and l1_st == l1_c.clean then l1_id = l1_c.id end
        end
    end
    if l1_id then
        ulog(string.format("SHELL L1: %s returned its clean exit %d -- post-return wait skipped (0 ms instead of 300 ms)", l1_id, l1_st))
    else
        sleep_ms(300)                        -- let the returned image's threads finish their last instructions
    end
"""


# SHELL-L1 R1 (EXPERIMENTAL, 2026-11-26, switch --shell-l1r; replaces --shell-l1 for bundles with a PS1 consumer). Fixes the
# shared-address defect: SHELL_L1_BLOCK names "the consumer that returned" by entry address, but GBA and PS1 are both placed at
# slot+0, so a PS1 return of -610 (or a GBA return of -910) counted as the OTHER consumer's clean exit and skipped the wait.
# R1 records the consumer the shell itself is launching (RUN.l1_cons, set at the launch site, cleared after the call) and
# skips the 300 ms only when THAT consumer returned exactly ITS OWN clean exit. Two counted replacements; nothing else moves.
SHELL_L1R_CALL_ANCHOR = "            native_call(c.entry, EXT_CO)\n"
SHELL_L1R_CALL = """            RUN.l1_cons = c                      -- SHELL-L1 R1: the consumer this entry is for, held by the shell itself
            native_call(c.entry, EXT_CO)
            RUN.l1_cons = nil
"""
SHELL_L1R_BLOCK = """    -- SHELL-L1 (mkbundle --shell-l1) revision R1 (mkbundle_exp --shell-l1r): the 300 ms post-return margin is skipped
    -- ONLY when the consumer the shell itself just launched (RUN.l1_cons, set at the launch site) returned exactly ITS
    -- OWN clean exit (GBA -610, SNES -710, PS1 -910). Two consumers may share an entry address (GBA and PS1 are both at
    -- slot+0), so the address alone never names the consumer. A consumer image creates no thread, hands the audio port
    -- back flushed and releases its own arena before it returns. The frontend's returns and every other status keep the
    -- 300 ms exactly as before; the settle before the next native entry and the reclaim are unchanged.
    local l1_st, l1_c, l1_id = read64(ext + 0x00), RUN.l1_cons, nil
    if ext == EXT_CO and l1_c and addr == l1_c.entry and l1_st == l1_c.clean then l1_id = l1_c.id end
    if l1_id then
        ulog(string.format("SHELL L1: %s returned its clean exit %d -- post-return wait skipped (0 ms instead of 300 ms)", l1_id, l1_st))
    else
        sleep_ms(300)                        -- let the returned image's threads finish their last instructions
    end
"""


def w32fnv(data: bytes):
    """64-bit FNV-1a over little-endian 32-bit words; mirrors w32fnv() in the shell."""
    h = FNV_OFF
    full = len(data) // 4
    for i in range(full):
        h = ((h ^ int.from_bytes(data[4 * i:4 * i + 4], "little")) * FNV_P) & MASK64
    rem = len(data) - full * 4
    if rem:
        h = ((h ^ int.from_bytes(data[4 * full:], "little")) * FNV_P) & MASK64
    return (h >> 32) & 0xFFFFFFFF, h & 0xFFFFFFFF


def symbols(elf):
    """Return {name: offset}. For sized symbols (--print-size), also records size
    as a parallel entry under (name + '@size'); 4 tokens: offset size kind name."""
    out = subprocess.run(["nm", "--print-size", elf], check=True, capture_output=True, text=True).stdout
    table = {}
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 4:
            table[parts[3]] = int(parts[0], 16)
            table[parts[3] + "@size"] = int(parts[1], 16)
        elif len(parts) == 3:
            table[parts[2]] = int(parts[0], 16)
    return table


def pgup(v):
    return (v + PAGE - 1) & ~(PAGE - 1)


def image(ident, elf, binf):
    sym = symbols(elf)
    data = open(binf, "rb").read()
    for need in ("_start", "__data_start", "__bss_end", "memcmp"):
        if need not in sym:
            sys.exit(f"{ident}: symbol {need} missing from {elf}")
    if sym["_start"] != 0:
        sys.exit(f"{ident}: _start is at {sym['_start']:#x}, must be 0")
    # G5c: memcmp is statically linked from runtime/shim.c into every image.
    # The shell copies memcmp bytes from this image's slice into a PRISTINE
    # location in the JIT slot's never-overwritten tail and uses that
    # position-independent copy as its sole post-stage verifier. The offset
    # and size here are relative to the image's _start (which is at
    # slot_rx + img.place); size comes from nm --print-size.
    if "memcmp@size" not in sym:
        sys.exit(f"{ident}: memcmp has no size entry from nm (need nm --print-size output)")
    img = {"id": ident, "len": len(data), "data": data, "data_start": sym["__data_start"],
           "bss_end": sym["__bss_end"], "place": H - sym["__data_start"],
           "memcmp_off": sym["memcmp"], "memcmp_size": sym["memcmp@size"]}
    img["fnv_hi"], img["fnv_lo"] = w32fnv(data)
    # the invariants the shell re-checks on the console
    if img["len"] > img["data_start"]:
        sys.exit(f"{ident}: blob ({img['len']}) larger than __data_start ({img['data_start']:#x})")
    if img["place"] < 0 or img["place"] % PAGE:
        sys.exit(f"{ident}: placement {img['place']:#x} is negative or not page-aligned")
    if img["place"] + pgup(img["len"]) > H:
        sys.exit(f"{ident}: code window reaches H")
    if img["bss_end"] <= img["data_start"]:
        sys.exit(f"{ident}: empty RW region")
    return img


def lua_img(img, off, extra=""):
    return (f'{{ id = "{img["id"]}", off = {off}, len = {img["len"]}, data_start = {img["data_start"]:#x}, '
            f'bss_end = {img["bss_end"]:#x}, place = {img["place"]:#x}, '
            f'fnv_hi = 0x{img["fnv_hi"]:08X}, fnv_lo = 0x{img["fnv_lo"]:08X}, '
            f'memcmp_off = {img["memcmp_off"]:#x}, memcmp_size = {img["memcmp_size"]}{extra} }}')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", required=True)
    ap.add_argument("--frontend-elf", required=True)
    ap.add_argument("--frontend-bin", required=True)
    ap.add_argument("--gba-elf", required=True)
    ap.add_argument("--gba-bin", required=True)
    # SAVE_SNES_V1: an optional second consumer, system 1 (LPL_SYS_SNES). Without these two
    # arguments the bundle, the Lua and the truth file are byte-identical to before.
    ap.add_argument("--snes-elf")
    ap.add_argument("--snes-bin")
    # EXPERIMENTAL: an optional third consumer, system 2 (PS1). Without these two arguments nothing changes.
    ap.add_argument("--psx-elf")
    ap.add_argument("--psx-bin")
    ap.add_argument("--template", required=True)
    ap.add_argument("--out-bundle", required=True)
    ap.add_argument("--out-lua", required=True)
    ap.add_argument("--out-truth")
    # G5 AUTO-CYCLE harness (default OFF = the product shell). --auto-cycles N renders a
    # shell that writes the launch block's AUTO record, so the frontend and consumer drive
    # N launch/return cycles themselves and exit; evidence arrives on UDP as usual.
    ap.add_argument("--auto-cycles", type=int, default=0)
    ap.add_argument("--auto-dwell-ms", type=int, default=4000)
    ap.add_argument("--auto-play-frames", type=int, default=600)
    # SHELL-L1 (default OFF = the proven timing): see SHELL_L1_BLOCK.
    ap.add_argument("--shell-l1", action="store_true")
    # EXPERIMENTAL SHELL-L1 R1 (default OFF): see SHELL_L1R_BLOCK. Not combinable with --shell-l1.
    ap.add_argument("--shell-l1r", action="store_true")
    a = ap.parse_args()
    if not (0 <= a.auto_cycles <= 40):
        sys.exit("--auto-cycles must be 0 (off) .. 40 (LPL_AUTO_MAX_CYCLES)")

    if (H + CHUNK - 1) // CHUNK != MAPS:
        sys.exit("slot geometry: H does not fit MAPS mappings")

    gba = image("gba", a.gba_elf, a.gba_bin)
    fe = image("frontend", a.frontend_elf, a.frontend_bin)
    if bool(a.snes_elf) != bool(a.snes_bin):
        sys.exit("--snes-elf and --snes-bin go together")
    snes = image("snes", a.snes_elf, a.snes_bin) if a.snes_elf else None
    if bool(a.psx_elf) != bool(a.psx_bin):
        sys.exit("--psx-elf and --psx-bin go together")
    psx = image("psx", a.psx_elf, a.psx_bin) if a.psx_elf else None

    # bundle layout: consumer(s) first (GBA at offset 0, then SNES if any), frontend after them -- as u1f did
    # EXPERIMENTAL: GBA, then SNES (if any), then PS1 (if any), then the frontend
    gba_off = 0
    off = gba["len"]
    snes_off = psx_off = None
    if snes:
        snes_off, off = off, off + snes["len"]
    if psx:
        psx_off, off = off, off + psx["len"]
    fe_off = off
    bundle = gba["data"] + (snes["data"] if snes else b"") + (psx["data"] if psx else b"") + fe["data"]
    sha = hashlib.sha256(bundle).hexdigest()

    data = "\n".join([
        "local G1 = {",
        f'  BUILD = "{a.build}", BUNDLE_LEN = {len(bundle)}, BUNDLE_SHA256 = "{sha}",',
        f"  H = {H:#x}, PAGE = {PAGE:#x}, CHUNK = {CHUNK:#x}, MAPS = {MAPS}, N_CONS = {1 + bool(snes) + bool(psx)},",
        f"  FE = {lua_img(fe, fe_off)},",
        "  CONS = {",
        # system 0 == LPL_SYS_GBA; -610 is the GBA consumer's clean exit (M16C_EXIT)
        f"    [0] = {lua_img(gba, gba_off, ', clean = -610')},",
    ] + ([
        # system 1 == LPL_SYS_SNES; -710 is the SNES consumer's clean exit (SNES_EXIT)
        f"    [1] = {lua_img(snes, snes_off, ', clean = -710')},",
    ] if snes else []) + ([
        # EXPERIMENTAL: system 2 == LPL_SYS_PS1; -910 is the PS1 consumer's clean exit (PSX_EXIT)
        f"    [2] = {lua_img(psx, psx_off, ', clean = -910')},",
    ] if psx else []) + [
        "  },",
        "}",
        f"local AUTO = {{ cycles = {a.auto_cycles}, dwell_ms = {a.auto_dwell_ms}, play_frames = {a.auto_play_frames} }}",
    ])

    tpl = open(a.template, encoding="utf-8").read()
    for key in ("@@DATA@@", "@@BUILD@@"):
        if tpl.count(key) != 1:
            sys.exit(f"template: expected exactly one {key}, found {tpl.count(key)}")
    lua = tpl.replace("@@DATA@@", data).replace("@@BUILD@@", a.build)
    if "@@" in lua:
        sys.exit("template: unrendered @@ marker left in the output")
    if a.shell_l1:
        if lua.count(SHELL_L1_ANCHOR) != 1:
            sys.exit(f"--shell-l1: expected exactly one post-return wait line in the template, found {lua.count(SHELL_L1_ANCHOR)}")
        lua = lua.replace(SHELL_L1_ANCHOR, SHELL_L1_BLOCK)
    if a.shell_l1r:
        if a.shell_l1:
            sys.exit("--shell-l1 and --shell-l1r are alternatives")
        for anchor, what in ((SHELL_L1_ANCHOR, "post-return wait line"), (SHELL_L1R_CALL_ANCHOR, "consumer native_call line")):
            if lua.count(anchor) != 1:
                sys.exit(f"--shell-l1r: expected exactly one {what} in the template, found {lua.count(anchor)}")
        lua = lua.replace(SHELL_L1_ANCHOR, SHELL_L1R_BLOCK).replace(SHELL_L1R_CALL_ANCHOR, SHELL_L1R_CALL)

    open(a.out_bundle, "wb").write(bundle)
    open(a.out_lua, "w", encoding="utf-8", newline="\n").write(lua)

    lines = [
        f"build            {a.build}",
        f"auto-cycle       {'OFF (product shell)' if a.auto_cycles == 0 else f'ON cycles {a.auto_cycles} dwell {a.auto_dwell_ms} ms play {a.auto_play_frames} frames'}",
        f"bundle           {len(bundle)} B  sha256 {sha}",
        f"geometry         H {H:#x}  PAGE {PAGE:#x}  CHUNK {CHUNK:#x}  MAPS {MAPS}",
    ]
    if a.shell_l1:
        lines.insert(2, "shell-l1         ON (post-return wait skipped after a consumer's own clean exit; 300 ms kept otherwise; settle unchanged)")
    if a.shell_l1r:
        lines.insert(2, "shell-l1r        ON (R1: wait skipped only when the consumer the shell launched returned its own clean exit; 300 ms kept otherwise; settle unchanged)")
    for img, off in ((gba, gba_off),) + (((snes, snes_off),) if snes else ()) + (((psx, psx_off),) if psx else ()) + ((fe, fe_off),):
        lines.append(
            f"{img['id']:<16} off {off}  len {img['len']}  place {img['place']:#x}  data_start {img['data_start']:#x}  "
            f"bss_end {img['bss_end']:#x}  rw_span {pgup(img['bss_end'] - img['data_start']):#x}  "
            f"w32fnv {img['fnv_hi']:08X}{img['fnv_lo']:08X}  memcmp_off {img['memcmp_off']:#x}  "
            f"memcmp_size {img['memcmp_size']}  sha256 {hashlib.sha256(img['data']).hexdigest()}")
    lines.append(f"launcher         {len(lua.encode('utf-8'))} B  sha256 {hashlib.sha256(lua.encode('utf-8')).hexdigest()}")
    truth = "\n".join(lines) + "\n"
    if a.out_truth:
        open(a.out_truth, "w", encoding="utf-8", newline="\n").write(truth)
    sys.stdout.write(truth)


if __name__ == "__main__":
    main()
