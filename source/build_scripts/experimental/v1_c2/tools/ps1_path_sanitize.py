#!/usr/bin/env python3
"""LUAp0rt v1.0 candidate V1_C2 (Claude 2026-11-29) -- remove the private build path from the two PS1 images, exactly.
Operator authorization (2026-11-29): "I authorize the controlled removal of the private Windows build path from both PS1 images
before the final PS5 acceptance session." Requirements: separate candidate; prove the path is not needed at runtime first;
exact-length neutral replacement (size, offsets and termination preserved); change only those bytes; verify the differences.

The path is gcc's __FILE__ for LuaPSX's libpcsxcore/cdriso.c, compiled in from the build folder. In the source it is used only
as the first %s of SysPrintf("File IO error in <%s:%s>.\n", __FILE__, __func__) (three places) and in assert() messages.
This tool proves the same on the linked images and only then writes patched copies:
  1  find every occurrence of the private prefix in each image (.bin) and its ELF; each must be ONE NUL-terminated string
  2  map the ELF string to its virtual address; the .bin holds the same bytes at (vaddr - lowest loaded address)
  3  every instruction in the ELF that refers to an address inside the string (rip-relative or immediate) is listed with its
     function and the call that follows it; every 4- or 8-byte data word whose value falls inside the string is listed.
     REQUIRED: all references point at the string's FIRST byte (none into the replaced part), and every referring function
     passes it on to a print / assert routine only
  4  write copies: the private prefix replaced by a same-length neutral prefix ("/./././…/" ending in "/"); the tail from
     "luapsx/" on unchanged, so a merged suffix string (if any) stays valid; the terminating NUL unchanged
  5  verify: the copies have the same size as the originals; the differing bytes are exactly the replaced prefix, in the
     .bin and in the ELF; nothing else differs
    python3 -B ps1_path_sanitize.py <out dir> <name>=<bin>:<elf> [...]"""
import os, re, subprocess, sys

sys.dont_write_bytecode = True
PRIV = b"/mnt/c/Users/"
KEEP = b"luapsx/"


def sections(elf):
    out = subprocess.run(["readelf", "-S", "-W", elf], capture_output=True, text=True, check=True).stdout
    secs = []
    for m in re.finditer(r"\]\s+(\S+)\s+(PROGBITS|NOBITS|INIT_ARRAY|FINI_ARRAY)\s+([0-9a-f]+)\s+([0-9a-f]+)\s+([0-9a-f]+)\s+\S+\s+(\S*)", out):
        name, typ, addr, off, size, flags = m.group(1), m.group(2), int(m.group(3), 16), int(m.group(4), 16), int(m.group(5), 16), m.group(6)
        secs.append((name, typ, addr, off, size, flags))
    return secs


def strings_at(blob, pat):
    hits = []
    for m in re.finditer(re.escape(pat), blob):
        a = m.start(); b = blob.index(b"\x00", a)
        assert blob[a - 1:a] == b"\x00", "the private prefix is not the start of a string"
        hits.append((a, b, blob[a:b]))
    return hits


def audit(name, binp, elfp):
    b, e = open(binp, "rb").read(), open(elfp, "rb").read()
    hb, he = strings_at(b, PRIV), strings_at(e, PRIV)
    assert len(hb) == 1 and len(he) == 1, f"{name}: want exactly one private string in each file, found bin {len(hb)}, elf {len(he)}"
    (ba, bb, s), (ea, eb, s2) = hb[0], he[0]
    assert s == s2 and s.endswith(b"/libpcsxcore/cdriso.c") and KEEP in s, f"{name}: unexpected string {s!r}"
    secs = sections(elfp)
    sec = next(x for x in secs if x[1] == "PROGBITS" and x[3] <= ea < x[3] + x[4])
    va = sec[2] + (ea - sec[3])
    base = min(x[2] for x in secs if "A" in x[5])               # the images are linked at 0 (position-independent, .rela.dyn)
    assert va - base == ba, f"{name}: the .bin offset {ba:#x} is not vaddr - base ({va - base:#x})"
    end = va + len(s)
    # instruction references
    dis = subprocess.run(["objdump", "-d", "--no-show-raw-insn", "-w", elfp], capture_output=True, text=True, check=True).stdout.splitlines()
    # .text also holds the read-only data from __rodata_start on; objdump decodes those bytes (the strings themselves) as
    # instructions. Only real code -- below __rodata_start -- can refer to the string.
    nm = subprocess.run(["nm", elfp], capture_output=True, text=True, check=True).stdout
    ro = next((int(l.split()[0], 16) for l in nm.splitlines() if l.endswith(" __rodata_start")), None)
    assert ro is not None and ro <= va, f"{name}: __rodata_start not found below the string"
    fn, refs, skipped = None, [], 0
    for k, line in enumerate(dis):
        m = re.match(r"^[0-9a-f]+ <(.+)>:$", line)
        if m: fn = m.group(1); continue
        a = re.match(r"^\s*([0-9a-f]+):", line)
        if not a: continue
        if int(a.group(1), 16) >= ro: skipped += 1; continue
        body = line.split(":", 1)[1] if ":" in line else line          # not the instruction's own address
        for v in re.findall(r"#\s*(?:0x)?([0-9a-f]+)|\$0x([0-9a-f]+)|\b([0-9a-f]{3,16}) <", body):
            x = int(v[0] or v[1] or v[2], 16)
            if va <= x < end:
                nxt = next((dis[j].split("\t", 1)[-1].strip() for j in range(k + 1, min(k + 12, len(dis))) if re.search(r"\bcall", dis[j])), "no call within 12 instructions")
                refs.append((fn, x - va, line.split("\t", 1)[-1].strip(), nxt))
    # data references: a pointer stored in data is a .rela.dyn entry (r_offset, r_info, r_addend = the target address) and,
    # in case the linker also wrote it, an 8-byte word in .data
    import struct
    data = []
    rh = subprocess.run(["readelf", "-S", "-W", elfp], capture_output=True, text=True, check=True).stdout
    m = re.search(r"\]\s+\.rela\.dyn\s+RELA\s+([0-9a-f]+)\s+([0-9a-f]+)\s+([0-9a-f]+)", rh)
    if m:
        ro, rs = int(m.group(2), 16), int(m.group(3), 16)
        for k in range(ro, ro + rs, 24):
            r_off, r_info, r_add = struct.unpack_from("<QQq", e, k)
            if va <= r_add < end: data.append((f".rela.dyn entry for {r_off:#x}", 8, r_add - va))
    for name_, typ, addr, off, size, flags in secs:
        if name_ == ".data":
            for k in range(off, off + size - 7, 8):
                x = struct.unpack_from("<Q", e, k)[0]
                if va <= x < end: data.append((f".data {addr + k - off:#x}", 8, x - va))
    return dict(name=name, bin=binp, elf=elfp, b=b, e=e, ba=ba, ea=ea, s=s, va=va, sec=sec[0], refs=refs, data=data, ro=ro, skipped=skipped)


def neutral(prefix_len):
    p = b"/" + b"./" * ((prefix_len - 1) // 2)
    if len(p) < prefix_len: p = b"/" + p                      # odd remainder: "//./././"
    assert len(p) == prefix_len and p.endswith(b"/")
    return p


def main():
    out = sys.argv[1]; os.makedirs(out, exist_ok=True); ok = True
    for spec in sys.argv[2:]:
        name, rest = spec.split("=", 1); binp, elfp = rest.split(":", 1)
        r = audit(name, binp, elfp); s = r["s"]; cut = s.index(KEEP)
        print(f"== {name}: '{s.decode()}' ({len(s)} B + NUL) at .bin {r['ba']:#x} / ELF file {r['ea']:#x} / vaddr {r['va']:#x} in {r['sec']}")
        for fn, d, ins, call in r["refs"]: print(f"   code ref  {fn:<28} +{d:<3} {ins:<46} -> {call}")
        for where, w, d in r["data"]: print(f"   data ref  {where} ({w}-byte) -> string +{d}")
        bad = [x for x in r["refs"] if x[1] != 0] + [x for x in r["data"] if x[2] != 0]
        prints = all(re.search(r"<(SysPrintf|printf|__assert_fail|__assert|psx_printf|rt_printf|plat_printf|log_printf|[a-z_]*printf[a-z_]*)[@>+]", c) for _, _, _, c in r["refs"])
        good = not bad and not r["data"] and prints
        what = (f"{len(r['refs'])} code reference(s), all at the string's first byte, each followed by a print / assert call" if r["refs"]
                else "no instruction refers to it")
        print(f"   {'ok  ' if good else 'FAIL'}  {what}; data pointers to it: {len(r['data'])} "
              f"(code region below __rodata_start {r['ro']:#x}; {r['skipped']} decoded data bytes past it ignored)")
        if not good: ok = False; continue
        new = neutral(cut) + s[cut:]
        assert len(new) == len(s) and b"<user>" not in new and b"Users" not in new
        nb = bytearray(r["b"]); ne = bytearray(r["e"])
        nb[r["ba"]:r["ba"] + len(s)] = new; ne[r["ea"]:r["ea"] + len(s)] = new
        for orig, cur, start in ((r["b"], nb, r["ba"]), (r["e"], ne, r["ea"])):
            diff = [i for i in range(len(orig)) if orig[i] != cur[i]]
            assert len(cur) == len(orig) and diff and min(diff) >= start and max(diff) < start + cut, "a byte outside the replaced prefix differs"
            assert cur[start + len(s)] == 0, "the terminating NUL moved"
        bo = os.path.join(out, os.path.basename(binp)); eo = os.path.join(out, os.path.basename(elfp))
        open(bo, "wb").write(nb); open(eo, "wb").write(ne)
        db = sum(1 for i in range(len(nb)) if nb[i] != r["b"][i]); de = sum(1 for i in range(len(ne)) if ne[i] != r["e"][i])
        print(f"   now '{new.decode()}'")
        print(f"   ok    written: .bin {len(nb)} B ({db} bytes differ, all inside the {cut}-byte prefix at {r['ba']:#x}); ELF {len(ne)} B ({de} bytes differ, same span); sizes unchanged; NUL unchanged")
    print("PS1 PATH SANITIZE: " + ("PASS" if ok else "FAIL (nothing written for the failed image)"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
