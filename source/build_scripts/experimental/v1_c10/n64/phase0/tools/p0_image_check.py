#!/usr/bin/env python3
"""LUAp0rt V1_C10 Phase 0 (Claude Opus 5.5, 2026-12-02) -- independent checks of one N64 console image (ELF + flat bin).

Reads the ELF itself (a small ELF64 reader, no readelf / pyelftools) and checks, against the console loader as written:
  L  layout     _start at 0; __data_start = 0xC0000 = H; 64 KiB / 16 B alignment; bin = code + .data image exactly;
                the blob ends at least 16 KiB below the data region; relocation table inside the blob; GOT inside .data;
                two PT_LOAD segments (R-X at 0, RW- at the data region), no TLS.
  B  boot copy  a simulation of runtime/boot.inc boot_data_region: the RW region [base + __data_start, base + __bss_end)
                is mapped; .data's initial image is copied byte by byte from base + __data_load; every non-zero GOT slot
                and every R_X86_64_RELATIVE entry is applied. Every read must come from the code window (the blob),
                every write must land in the RW region's .data part (a write into the RX code window would fault; one
                into .bss would be wiped by the .bss clear that follows), the source never overlaps the RW region.
  R  relocs     every entry RELATIVE; target in [__data_start, __data_end - 8]; addend inside the image.
  S  shell      luaport_shell.lua.in's static invariants (lines 321-326) and mkbundle_rc.py's pristine rule with the
                bundle geometry H 0xC0000, PAGE 0x4000, CHUNK 0x40000, MAPS 3: placement H - __data_start page aligned,
                code window below H, RW region at slot + H, the 36-byte pristine memcmp after the blob inside the last
                mapping, and max end + 64 <= H.
  p0_image_check.py ELF BIN [--tag T] [--rw-span 0x...]  -> prints one record; exit 0 = PASS
"""
import argparse, hashlib, struct, sys

H, PAGE, CHUNK, MAPS, MARGIN, MC_SIZE = 0xC0000, 0x4000, 0x40000, 3, 0x4000, 36


def pgup(v):
    return (v + PAGE - 1) & ~(PAGE - 1)


class Elf:
    def __init__(self, path):
        self.b = b = open(path, "rb").read()
        assert b[:4] == b"\x7fELF" and b[4] == 2 and b[5] == 1, "not an ELF64 little-endian file"
        (self.type, self.machine, _, self.entry, phoff, shoff, _, _, phentsize, phnum, shentsize, shnum,
         shstrndx) = struct.unpack_from("<HHIQQQIHHHHHH", b, 16)
        self.ph = [struct.unpack_from("<IIQQQQQQ", b, phoff + i * phentsize) for i in range(phnum)]
        sh = [struct.unpack_from("<IIQQQQIIQQ", b, shoff + i * shentsize) for i in range(shnum)]
        strtab = sh[shstrndx]
        nm = lambda off, tab: b[tab[4] + off: b.index(b"\0", tab[4] + off)].decode()
        self.sec = {}
        for s in sh:
            self.sec[nm(s[0], strtab)] = s
        self.sym = {}
        for s in sh:
            if s[1] == 2:   # SHT_SYMTAB
                link = sh[s[6]]
                for i in range(s[5] // 24):
                    n, info, other, shndx, val, size = struct.unpack_from("<IBBHQQ", b, s[4] + i * 24)
                    if n:
                        self.sym[nm(n, link)] = val

    def data(self, name):
        s = self.sec[name]
        return self.b[s[4]: s[4] + s[5]]


def check(elf_path, bin_path, want_span=None):
    e, blob = Elf(elf_path), open(bin_path, "rb").read()
    y = e.sym
    bad, info = [], []
    req = lambda c, m: c or bad.append(m)
    for k in ("_start", "__data_load", "__data_start", "__data_end", "__got_start", "__got_end", "__bss_start",
              "__bss_end", "__rela_start", "__rela_end", "__image_end"):
        req(k in y, f"symbol {k} missing")
    if bad:
        return bad, info
    DL, DS, DE, GS, GE, BS, BE, RS, RE = (y[k] for k in ("__data_load", "__data_start", "__data_end", "__got_start",
                                          "__got_end", "__bss_start", "__bss_end", "__rela_start", "__rela_end"))
    n = DE - DS
    blob_end = DL + n
    # ---- L
    req(y["_start"] == 0 and e.entry == 0, f"_start / entry not at 0 ({y['_start']:#x}, {e.entry:#x})")
    req(DS == H, f"__data_start {DS:#x} is not H {H:#x}")
    req(DS % 0x10000 == 0 and DL % 16 == 0, "alignment (__data_start 64 KiB, __data_load 16 B)")
    req(len(blob) == blob_end, f"bin {len(blob)} B is not code + .data image ({blob_end} B)")
    req(blob_end + MARGIN <= DS, f"blob end {blob_end:#x} is within 16 KiB of the data region {DS:#x}")
    req(RS <= RE <= DL and RS % 8 == 0 and (RE - RS) % 24 == 0, "relocation table not inside the blob / misaligned")
    req(DS <= GS <= GE <= DE and GS % 8 == 0 and GE % 8 == 0, "GOT not inside .data")
    req(DE <= BS <= BE and DE % 16 == 0, ".bss does not follow .data")
    loads = [p for p in e.ph if p[0] == 1]
    req(not any(p[0] == 7 for p in e.ph), "a PT_TLS segment")
    req(len(loads) == 2, f"{len(loads)} PT_LOAD segments (want 2)")
    if len(loads) == 2:
        t, d = loads
        # the text segment ends at __rela_end; the ALIGN(16) before __data_load is filled with zeros by objcopy
        req(t[3] == 0 and t[1] == 5 and t[5] == t[6] and DL - 16 < t[5] <= DL, f"text PT_LOAD: vaddr {t[3]:#x} flags {t[1]} filesz {t[5]:#x} (want 0, R-X, just below {DL:#x})")
        req(d[3] == DS and d[1] == 6 and d[5] == n and d[6] == BE - DS, f"data PT_LOAD: vaddr {d[3]:#x} flags {d[1]} filesz {d[5]:#x} memsz {d[6]:#x}")
        req(e.b[t[2]: t[2] + t[5]] == blob[:t[5]] and not any(blob[t[5]:DL]), "bin [0, __data_load) is not the text segment's bytes + zero alignment fill")
        req(e.b[d[2]: d[2] + d[5]] == blob[DL:], "bin [__data_load, end) is not .data's initial image")
    req(e.data(".data") == blob[DL: DL + e.sec[".data"][5]] and e.sec[".data"][3] == DS, ".data section != the image at __data_load")
    # ---- R
    rela = blob[RS:RE]
    ents = [struct.unpack_from("<QQq", rela, i) for i in range(0, len(rela), 24)]
    nrel = len(ents)
    req(all((inf & 0xFFFFFFFF) == 8 for _, inf, _ in ents), "a non-RELATIVE relocation")
    req(all(DS <= off <= DE - 8 for off, _, _ in ents), "a relocation target outside .data (the RX window or .bss)")
    req(all(0 <= add < BE for _, _, add in ents), "a relocation addend outside the image")
    # ---- B (boot_data_region simulation)
    base = 0x7_2340_0000                          # any page-aligned slot address
    rx = (base, base + H)                        # the slot's code window (RX)
    rw0, rw1 = base + DS, base + BE              # the boot RW mapping
    req(rx[1] == rw0, "the RW region does not begin exactly at slot + H")
    src0, src1 = base + DL, base + DL + n
    req(src1 <= rw0 and rx[0] <= src0, "the copy source overlaps the RW region / is outside the code window")
    mem = bytearray(BE - DS)
    reads = writes_bad = 0
    for i in range(n):                           # the byte loop, as boot.inc
        a = src0 + i
        if not (rx[0] <= a < rx[1]) or rw0 <= a < rw1:
            writes_bad += 1
        mem[i] = blob[DL + i]
        reads += 1
    got_fixed = 0
    for g in range(GS, GE, 8):                   # GOT: += load base for every non-zero slot
        v = struct.unpack_from("<Q", mem, g - DS)[0]
        if v:
            req(v < BE, f"GOT slot at {g:#x} holds {v:#x}, outside the image")
            struct.pack_into("<Q", mem, g - DS, base + v)
            got_fixed += 1
    for off, inf, add in ents:                   # RELATIVE: *(base + off) = base + addend
        a = base + off
        if not (rw0 <= a and a + 8 <= base + DE):
            writes_bad += 1
            continue
        struct.pack_into("<Q", mem, off - DS, base + add)
    req(writes_bad == 0, f"{writes_bad} boot access(es) outside their region")
    req(not any(mem[DE - DS:]), ".bss is not zero after the boot steps")
    # ---- S (the shell's static invariants with this image as the consumer)
    place = H - DS
    req((H + CHUNK - 1) // CHUNK == MAPS, "H does not fit the slot")
    req(len(blob) <= DS, "blob larger than __data_start")
    req(place % PAGE == 0 and place >= 0, "placement not page-aligned")
    req(place + pgup(len(blob)) <= H, "code window reaches H")
    req(place + DS == H, "RW region does not begin at slot + H")
    pr = place + len(blob)
    req(pr + 64 <= H, "the pristine verifier does not fit after the image (mkbundle_rc.py: max end + 64 <= H)")
    last0 = (MAPS - 1) * CHUNK
    req(not (pr < last0 < pr + MC_SIZE), "the pristine memcmp would cross a mapping boundary")
    span = pgup(BE - DS)
    if want_span is not None:
        req(span == want_span, f"RW span {span:#x} != {want_span:#x}")
    info = [f"code end {DL:#x}, .data {n} B, blob end {blob_end:#x} ({DS - blob_end} B below the data region; "
            f"{DS - MARGIN - blob_end} B of code room left), data region {DS:#x}, .bss end {BE:#x}, RW span {span:#x}",
            f"relocations {nrel} (all RELATIVE, all into .data), GOT slots fixed {got_fixed}, boot copy {reads} B: every "
            f"read in the code window, every write in .data, .bss clear",
            f"shell: placement {place:#x}, code window [{place:#x}, {place + pgup(len(blob)):#x}), RW at slot+{H:#x}, "
            f"pristine at slot+{pr:#x} ({H - pr} B before H); bin sha256 {hashlib.sha256(blob).hexdigest()[:8]}"]
    return bad, info


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("elf"); ap.add_argument("bin"); ap.add_argument("--tag", default="image")
    ap.add_argument("--rw-span", type=lambda v: int(v, 0))
    a = ap.parse_args()
    bad, info = check(a.elf, a.bin, a.rw_span)
    for l in info:
        print(f"  {a.tag}: {l}")
    for b in bad:
        print(f"  {a.tag}: FAIL {b}")
    print(f"P0 IMAGE CHECK {a.tag}: {'PASS' if not bad else 'FAIL'}")
    sys.exit(0 if not bad else 1)


if __name__ == "__main__":
    main()
