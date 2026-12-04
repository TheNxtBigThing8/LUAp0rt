#!/usr/bin/env python3
"""PS1 HW1c (EXPERIMENTAL) -- machine-code guard against PS5 framebuffer READ-BACK in the LINKED PS1 program.

The PS5 framebuffer is write-combined memory: a store is cheap, every read is an uncached transaction (~235 ns, GUI REV3.7).
HW1b's blit copied screen rows from the framebuffer with memcpy (a byte loop in rt_shim.o): ~0.87 s per drawn frame on the
PS5, invisible on the PC. This guard reads the linked ELF, not the C source:

  G1 the blit unit's code   every text section the link map places from <unit> (psx_blit.o) -- after gc-sections and
                            inlining -- is found, disassembled from the ELF, and counted
  G2 no copy/move routine   no call or tail jump from that code to anything except the unit's own functions and printf
                            (the PS1 VIEW record); memcpy / memmove / memset / bcopy / any other callee = FAIL
  G3 no string reads        no movs / lods / cmps / scas (rep or not) -- the inline forms of a copy or compare
  G4 identity               the unit's object file (--obj) is the code that was linked: its section bytes equal the ELF's
                            bytes at the linked address except inside its own relocation fields, so the trapped-memory
                            run (tools/fb_trap_test.c, which links this same object) exercises the shipped machine code
  G5 callers                every call site of psx_blit_vram in the whole image is listed (expected: LuaPSX's video sink)

Exit 0 = G1-G4 pass. Usage: fb_readback_guard.py --elf E --map M --obj O [--unit psx_blit.o]"""
import argparse, re, subprocess, sys

RELOC_LEN = {"R_X86_64_PC32": 4, "R_X86_64_PLT32": 4, "R_X86_64_32": 4, "R_X86_64_32S": 4, "R_X86_64_64": 8,
             "R_X86_64_GOTPCREL": 4, "R_X86_64_GOTPCRELX": 4, "R_X86_64_REX_GOTPCRELX": 4}
STRING_READ = re.compile(r"^(?:rep[a-z]*\s+)?(?:movs|lods|cmps|scas)[bwlq]?\b")


def run(*cmd):
    return subprocess.run(cmd, check=True, capture_output=True, text=True).stdout


def unit_sections(map_text, unit):
    """(name, addr, size) of every non-empty text section the link placed from <unit> (the memory map, not the discard list)"""
    body = map_text.split("Linker script and memory map", 1)[-1]
    out, pend = [], None
    for ln in body.splitlines():
        m = re.match(r"^ (\.text\S*)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S+)$", ln)
        if m:
            name, a, s, f = m.groups(); pend = None
        else:
            if re.match(r"^ (\.text\S*)\s*$", ln): pend = ln.strip(); continue
            m = re.match(r"^\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S+)$", ln)
            if not (m and pend): pend = None; continue
            name, (a, s, f) = pend, m.groups(); pend = None
        if f.endswith("/" + unit) and int(s, 16) > 0:
            out.append((name, int(a, 16), int(s, 16)))
    return out


def disasm(elf, a, n):
    txt = run("objdump", "-d", "--no-show-raw-insn", f"--start-address={a:#x}", f"--stop-address={a + n:#x}", elf)
    ins = []
    for ln in txt.splitlines():
        m = re.match(r"^\s+([0-9a-f]+):\s+(\S.*)$", ln)
        if m: ins.append((int(m.group(1), 16), m.group(2).strip()))
    return ins


def sections(path):
    """name -> (addr, file offset, size, type) from the section headers"""
    out = {}
    for ln in run("readelf", "-SW", path).splitlines():
        m = re.match(r"^\s+\[\s*\d+\]\s+(\S+)\s+(\S+)\s+([0-9a-f]+)\s+([0-9a-f]+)\s+([0-9a-f]+)\s", ln)
        if m: out[m.group(1)] = (int(m.group(3), 16), int(m.group(4), 16), int(m.group(5), 16), m.group(2))
    return out


def file_bytes(path, off, n):
    with open(path, "rb") as f:
        f.seek(off)
        return f.read(n)


def elf_bytes_at(path, secs, addr, n):
    """the linked bytes at a virtual address, read straight from the ELF file"""
    for a, off, size, typ in secs.values():
        if typ == "PROGBITS" and a <= addr and addr + n <= a + size:
            return file_bytes(path, off + addr - a, n)
    return b""


def obj_relocs(obj, sec):
    txt = run("readelf", "-rW", obj)
    rel, on = [], False
    for ln in txt.splitlines():
        if ln.startswith("Relocation section"):
            on = f"'.rela{sec}'" in ln; continue
        m = re.match(r"^([0-9a-f]+)\s+[0-9a-f]+\s+(R_X86_64_\w+)", ln)
        if on and m: rel.append((int(m.group(1), 16), m.group(2)))
    return rel


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--elf", required=True); ap.add_argument("--map", required=True); ap.add_argument("--obj", required=True)
    ap.add_argument("--unit", default="psx_blit.o")
    a = ap.parse_args()
    bad = 0
    def res(ok, what):
        nonlocal bad
        print(f"  {'PASS' if ok else 'FAIL'}  {what}")
        if not ok: bad += 1
    secs = unit_sections(open(a.map, encoding="utf-8", errors="replace").read(), a.unit)
    syms = {}
    for ln in run("nm", "-n", a.elf).splitlines():
        p = ln.split()
        if len(p) == 3: syms.setdefault(int(p[0], 16), p[2])
    own = {name.split(".text.", 1)[-1] for name, _, _ in secs}
    allins = {name: disasm(a.elf, ad, n) for name, ad, n in secs}
    res(bool(secs) and all(allins.values()), f"G1 {a.unit} code in the linked image: " +
        ", ".join(f"{name} at {ad:#x} ({n} B, {len(allins[name])} instructions)" for name, ad, n in secs))
    calls, strs, stos = [], [], []
    for name, ins in allins.items():
        for ad, t in ins:
            m = re.match(r"^(?:call|jmp)[a-z]*\s+([0-9a-f]+) <([^>+]+)(?:\+0x[0-9a-f]+)?>", t)
            # ZOOM1: a call whose target lies inside the unit's own linked text is the unit's own code -- also when the
            # unit was compiled without -ffunction-sections (the pinned SNES adapter: one .text holding every function)
            inside = m and any(sa <= int(m.group(1), 16) < sa + sn for _, sa, sn in secs)
            if m and m.group(2) not in own and not inside: calls.append((name, ad, m.group(2)))
            if re.match(r"^(?:call|jmp)[a-z]*\s+\*", t): calls.append((name, ad, "indirect: " + t))
            if STRING_READ.match(t): strs.append((name, ad, t))
            if re.match(r"^(?:rep[a-z]*\s+)?stos", t): stos.append((name, ad, t))
    forbidden = [c for c in calls if c[2] != "printf"]
    res(not forbidden, "G2 calls out of the blit code: " + (", ".join(sorted({c[2] for c in calls})) or "none") +
        (f"  FORBIDDEN: " + "; ".join(f"{t} called at {ad:#x} in {n}" for n, ad, t in forbidden) if forbidden else
         " (printf = the PS1 VIEW record only); no memcpy / memmove / memset / bcopy"))
    res(not strs, "G3 string-read instructions (movs/lods/cmps/scas): " + (str(len(strs)) + ": " + "; ".join(t for _, _, t in strs[:3]) if strs else "none") +
        (f"; string stores (write-only): {len(stos)}" if stos else ""))
    # G4: the object's bytes == the ELF's bytes at the linked address, outside relocation fields
    g4 = []
    es, os_ = sections(a.elf), sections(a.obj)
    for name, ad, n in secs:
        eb = elf_bytes_at(a.elf, es, ad, n)
        ob = file_bytes(a.obj, os_[name][1], os_[name][2]) if name in os_ else b""
        if len(ob) != n or len(eb) != n: g4.append(f"{name}: object {len(ob)} B, linked {len(eb)} of {n} B"); continue
        mask = set()
        for off, typ in obj_relocs(a.obj, name):
            ln_ = RELOC_LEN.get(typ)
            if ln_ is None: g4.append(f"{name}: relocation type {typ} not handled"); continue
            lo = off - 2 if "GOTPCRELX" in typ else off      # a relaxed GOT load may rewrite its opcode / ModRM
            mask.update(range(lo, off + ln_))
        diff = [i for i in range(n) if i not in mask and ob[i] != eb[i]]
        if diff: g4.append(f"{name}: {len(diff)} byte(s) differ outside relocations, first at +{diff[0]:#x}")
        else: g4.append(f"{name}: {n} B equal outside {len(mask)} relocated byte(s)")
    res(all("equal outside" in s for s in g4), "G4 the object file is the linked code: " + "; ".join(g4))
    # G5: callers of psx_blit_vram in the whole image (informative)
    full = run("objdump", "-d", "--no-show-raw-insn", a.elf)
    fn, callers = "?", []
    for ln in full.splitlines():
        m = re.match(r"^[0-9a-f]+ <(.+)>:$", ln)
        if m: fn = m.group(1); continue
        if re.search(r"(?:call|jmp)\S*\s+[0-9a-f]+ <psx_blit_vram>", ln): callers.append(fn)
    print(f"  INFO  G5 call sites of psx_blit_vram in the image: {', '.join(callers) or 'none'}")
    print(f"FB READBACK GUARD: {'PASS (G1-G4)' if bad == 0 else str(bad) + ' FAIL'}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
