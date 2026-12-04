#!/usr/bin/env python3
"""PSX2X CONSOLE (EXPERIMENTAL, Claude 2026-11-27) -- bundle + launcher for the PS1 2x candidate.

A thin wrapper over experimental/psx_n64/launcher/mkbundle_exp.py (only imported, never edited). Two differences, both
needed because the psx_gpu PS1 image's data region begins at 0x80000:

  1 slot geometry H 0x80000 = TWO mappings of 0x40000 (the proven shape of today's slot is two mappings, 0x40000 +
    0x20000; only the second grows). 512 KiB of new JIT, against the 1,152-1,408 KiB pool EXMEM-S2 bracketed on 7.61
    (three adjacent 0x40000 mappings beside the live 384 KiB slot). Every other image keeps its own bytes: placement is
    H - __data_start, so the frontend moves to slot+0x30000, GBA to slot+0x20000, SNES to slot+0x50000, PS1 sits at 0.
  2 SLOT+H CHECK, inserted once right after the slot is built: every image's boot maps its RW region at slot+H (hint
    first, MAP_FIXED fallback, runtime/boot.inc). The wider slot moves that address, so before any image is staged the
    shell queries every 16 KiB page of the largest RW span with sceKernelQueryMemoryProtection and REFUSES (nothing
    executed) if any page is already mapped. Bounded: at most 2,048 queries.

Arguments are mkbundle_exp.py's, unchanged.
"""
import hashlib, importlib.util, os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
EXP = os.path.normpath(os.path.join(HERE, "..", "..", "psx_n64", "launcher", "mkbundle_exp.py"))
spec = importlib.util.spec_from_file_location("mkbundle_exp", EXP)
m = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m)

H_NEW, MAPS_NEW = 0x80000, 2
assert (m.H, m.PAGE, m.CHUNK, m.MAPS) == (0x60000, 0x4000, 0x40000, 2), "mkbundle_exp.py geometry is not the proven one"
m.H, m.MAPS = H_NEW, MAPS_NEW

ANCHOR = ('ulog(string.format("SHELL SLOT rx %s..%s (%d mappings; the reservation ends AT slot+H %s)",\n'
          '                   hx(slot_rx), hx(slot_rx + G1.H), nmaps, hx(slot_rx + G1.H)))\n')
GUARD = '''
-- PSX2X CONSOLE (EXPERIMENTAL, 2026-11-27): SLOT+H CHECK. Every image's boot maps its RW region at slot+H (address hint
-- first, MAP_FIXED fallback -- runtime/boot.inc). The wider slot moved that address, so prove the largest RW span is
-- unmapped before anything is staged, and refuse otherwise: no RW region may land on another object. Bounded: one
-- query per 16 KiB page, at most 2,048.
do
    local qa = dlsym(LIBKERNEL_HANDLE, "sceKernelQueryMemoryProtection")
    if type(qa) ~= "number" or qa == 0 then
        stop_note("REFUSED", "slot+H check: sceKernelQueryMemoryProtection unresolved -- nothing executed") return
    end
    local qmp, qs, qe, qp = func_wrap(qa), malloc(8), malloc(8), malloc(8)
    local span = 0
    for _, img in ipairs(IMAGES) do
        local s = pgup(img.bss_end - img.data_start)
        if s > span then span = s end
    end
    local a0, npages = slot_rx + G1.H, span // G1.PAGE
    if npages < 1 or npages > 2048 then
        stop_note("REFUSED", string.format("slot+H check: largest RW span 0x%X out of bounds -- nothing executed", span)) return
    end
    for i = 0, npages - 1 do
        local a = a0 + i * G1.PAGE
        write64(qs, 0) write64(qe, 0) write32(qp, 0)
        if qmp(a, qs, qe, qp) == 0 then
            stop_note("REFUSED", string.format("slot+H check: slot+%s (0x%X) is already mapped (0x%X..0x%X prot 0x%X); an image's RW region would land on it -- nothing executed",
                      hx(G1.H + i * G1.PAGE), a, read64(qs), read64(qe), read32(qp) & 0xFF)) return
        end
    end
    ulog(string.format("SHELL SLOT+H CHECK: [%s, %s) unmapped (%d pages queried, largest RW span 0x%X) -- no RW region can land on another object",
                       hx(a0), hx(a0 + span), npages, span))
end
'''


def main():
    m.main()
    out_lua = sys.argv[sys.argv.index("--out-lua") + 1]
    lua = open(out_lua, encoding="utf-8").read()
    if lua.count(ANCHOR) != 1:
        sys.exit(f"slot+H check: expected exactly one SHELL SLOT line in the rendered launcher, found {lua.count(ANCHOR)}")
    if f"H = {H_NEW:#x}" not in lua or f"MAPS = {MAPS_NEW}" not in lua:
        sys.exit("geometry: the rendered launcher does not carry H 0x80000 / MAPS 2")
    lua = lua.replace(ANCHOR, ANCHOR + GUARD)
    open(out_lua, "w", encoding="utf-8", newline="\n").write(lua)
    raw = lua.encode("utf-8")
    note = (f"psx2x          geometry H {H_NEW:#x} MAPS {MAPS_NEW} (two 0x40000 mappings); SLOT+H CHECK inserted after the SHELL SLOT line\n"
            f"launcher         {len(raw)} B  sha256 {hashlib.sha256(raw).hexdigest()}  (with the SLOT+H CHECK)\n")
    if "--out-truth" in sys.argv:
        tp = sys.argv[sys.argv.index("--out-truth") + 1]
        t = [ln for ln in open(tp, encoding="utf-8").read().splitlines(True) if not ln.startswith("launcher ")]
        open(tp, "w", encoding="utf-8", newline="\n").write("".join(t) + note)
    sys.stdout.write(note)


if __name__ == "__main__":
    main()
