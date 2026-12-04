#!/usr/bin/env python3
"""LUAp0rt RC1 F2 (Claude 2026-11-28) -- derive the F2 launcher from the F1 launcher as sent (ddbfdb8b). Launcher only; the
bundle is the RC1 bundle, byte for byte.

Hardware finding (first PS5 <LAN-address>, 2026-11-28 05:35:56, F1): "SHELL NATIVE HASH INSTALL FAILED: expected w32fnv
14D6E5937036AFCC, observed 7B3F9BDD2F14BC67" -> REFUSED, nothing entered. 7B3F9BDD2F14BC67 is the w32fnv of 89 ZERO bytes:
jit_memcpy runs in the compiler (JIT) process, and F1 gave it a source buffer from the main process's malloc(), which the
compiler process does not see. Every proven copy (the pristine memcmp, every image stage) reads from SHELLCODE_SCRATCH, the
buffer the bundle is received into, which it does see.

F2: the routine's bytes are written into SHELLCODE_SCRATCH past the bundle (offset align16(BUNDLE_LEN) = 2,264,912, 89 bytes,
inside the 0x400000 the receive loop uses) and copied from there -- the same source path as every image. Everything else is F1:
the Lua readback of the slot copy against 14D6E5937036AFCC, the two native self-tests (now over the scratch copy, which the main
process reads as it does for the memcmp verifier), the six slice hashes, the coverage check. Counted edits, each anchor once:
  1 build name LUAP0RT_RC1_F1 -> LUAP0RT_RC1_F2 (banner and G1.BUILD); a header note;
  2 the routine's source buffer: malloc() -> SHELLCODE_SCRATCH + align16(BUNDLE_LEN), refused if it would pass 0x400000.
    python3 f2/mkshell_f2.py <F1 launcher as sent> <F2 launcher out>
"""
import hashlib, sys

F1_SHA = "ddbfdb8bc55290e822664a34ecd1f976331dde38f8593c07dabe2739b7fb459d"
src, dst = sys.argv[1], sys.argv[2]
raw = open(src, "rb").read()
if hashlib.sha256(raw).hexdigest() != F1_SHA:
    sys.exit("refused: the input is not the F1 launcher as sent (ddbfdb8b...)")
s = raw.decode("utf-8")


def rep(old, new, what):
    global s
    n = s.count(old)
    if n != 1:
        sys.exit(f"anchor '{what}': expected exactly 1, found {n}")
    s = s.replace(old, new)


rep("-- LUAp0rt RC1 F1 (2026-11-28): the bundle slices are hashed in NATIVE code",
    "-- LUAp0rt RC1 F2 (2026-11-28): F1 with the routine copied from SHELLCODE_SCRATCH (jit_memcpy runs in the compiler process,\n"
    "-- which does not see main-process malloc(): F1 on the first PS5 copied 89 zero bytes and refused). See f2/mkshell_f2.py.\n"
    "-- LUAp0rt RC1 F1 (2026-11-28): the bundle slices are hashed in NATIVE code", "header")
rep('ulog("=== LUAp0rt launch shell LUAP0RT_RC1_F1 -- frontend + consumer handoff")',
    'ulog("=== LUAp0rt launch shell LUAP0RT_RC1_F2 -- frontend + consumer handoff")', "banner")
rep('  BUILD = "LUAP0RT_RC1_F1", BUNDLE_LEN', '  BUILD = "LUAP0RT_RC1_F2", BUNDLE_LEN', "G1.BUILD")
rep("""local nf_src = malloc(NF_SIZE + 16)
for i = 1, NF_SIZE do write8(nf_src + i - 1, NF_CODE[i]) end
""", """-- F2: jit_memcpy reads its source in the compiler process, which sees SHELLCODE_SCRATCH (every image copy reads it) but not
-- main-process malloc() (F1 on the first PS5: 89 zero bytes arrived, readback 7B3F9BDD2F14BC67, refused). The routine is
-- staged in the scratch tail past the bundle, inside the 0x400000 the receive loop uses, and copied from there.
local NF_SCR_OFF = (G1.BUNDLE_LEN + 15) & ~15
if NF_SCR_OFF + NF_SIZE > 0x400000 then
    stop_note("REFUSED", string.format("native hash staging at scratch+0x%X does not fit below 0x400000 -- nothing entered", NF_SCR_OFF))
    return
end
local nf_src = SHELLCODE_SCRATCH + NF_SCR_OFF
for i = 1, NF_SIZE do write8(nf_src + i - 1, NF_CODE[i]) end
""", "routine source buffer")
if "malloc(NF_SIZE" in s:
    sys.exit("refused: a main-process buffer is still the routine's copy source")
open(dst, "w", encoding="utf-8", newline="\n").write(s)
print(f"F2 launcher: {dst} ({len(s.encode())} B); routine staged at SHELLCODE_SCRATCH + align16(BUNDLE_LEN)")
