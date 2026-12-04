#!/usr/bin/env python3
"""LUAp0rt RC1 F1 (Claude 2026-11-28) -- derive the F1 launcher from the sealed RC1 launcher. Launcher only: the bundle
(gba FIX1 | snes ZOOM1 | psx USB1 | n64 R4 | psx2x PSX2X | frontend) is the RC1 bundle, byte for byte.

Hardware finding (first PS5 <LAN-address>, 2026-11-28 05:17:38): the N64 image's boot could not map its 25.6 MiB RW region
(hint and MAP_FIXED both -1, exit -1002) because only 14 MiB of flexible memory was left. The RC1 shell had hashed the
2,264,912-byte bundle at startup in Lua -- one read32 call per word, 566,228 calls -- and each call leaves Lua heap the shell
may not collect (a forced collect crashed the host, CE-108255-1). The heap reached 67.7 MB and the part above ~43 MB came out
of flexible memory (38 -> 14 MiB). See hw/rc1_session/RC1_N64_LAUNCH_FAILURE_ROOT_CAUSE.md.

F1 hashes the slices in native code instead. Counted edits on the RC1 launcher, each anchor exactly once:
  1 build name LUAP0RT_RC1 -> LUAP0RT_RC1_F1 (the banner line and G1.BUILD); a header note;
  2 the startup Lua slice loop is removed (nothing else between it and the slot runs bundle bytes);
  3 the memcmp-install comment no longer claims the slices were checked before it (they are checked right after it,
    before the memcmp verifier or any image is ever called);
  4 after the pristine memcmp install: the 89-byte routine from f1/native_w32fnv.S is copied to the slot tail past the
    memcmp verifier (16-byte aligned, inside one mapping, below H), proven in Lua over its own 89 bytes against a constant
    (23 read32 calls), self-tested natively twice (whole words and the trailing-byte path), and then hashes all six
    slices -- same expected values, same SHELL BUNDLE slice log lines, same REFUSED on any mismatch -- after checking that
    the six slices cover [0, BUNDLE_LEN) exactly. One SHELL BUNDLE VERIFIED line reports the Lua heap cost of the check.
Lua garbage collection is untouched (no collect, no step).
    python3 f1/mkshell_f1.py <RC1 launcher> <lp_w32fnv.bin> <F1 launcher out>
"""
import hashlib, sys

RC1_LAUNCHER_SHA = "e7d53e9d079d677b4b0ee9f31b55a5fce3e1eba87525f453bd75948bbbaa2e56"
NF_BIN_SHA_LEN = 89

src, nfbin, dst = sys.argv[1], sys.argv[2], sys.argv[3]
raw = open(src, "rb").read()
if hashlib.sha256(raw).hexdigest() != RC1_LAUNCHER_SHA:
    sys.exit("refused: the input is not the sealed RC1 launcher (e7d53e9d...)")
s = raw.decode("utf-8")
code = open(nfbin, "rb").read()
if len(code) != NF_BIN_SHA_LEN:
    sys.exit(f"refused: lp_w32fnv.bin is {len(code)} bytes, expected {NF_BIN_SHA_LEN}")


def w32fnv(b):
    h, P, M = 0xCBF29CE484222325, 0x100000001B3, (1 << 64) - 1
    full = len(b) // 4
    for i in range(full):
        h = ((h ^ int.from_bytes(b[4 * i:4 * i + 4], "little")) * P) & M
    rem = b[4 * full:]
    if rem:
        h = ((h ^ int.from_bytes(rem, "little")) * P) & M
    return h >> 32, h & 0xFFFFFFFF


def rep(old, new, what):
    global s
    n = s.count(old)
    if n != 1:
        sys.exit(f"anchor '{what}': expected exactly 1, found {n}")
    s = s.replace(old, new)


fh, fl = w32fnv(code)
kh, kl = w32fnv(code[:-1])
rows = ",\n".join("    " + ", ".join(f"0x{c:02X}" for c in code[i:i + 16]) for i in range(0, len(code), 16))

rep("-- ==========================================================================\n-- LUAp0rt launch shell (REV3.14g1)",
    "-- ==========================================================================\n"
    "-- LUAp0rt RC1 F1 (2026-11-28): the bundle slices are hashed in NATIVE code after the slot is mapped, not in Lua\n"
    "-- at startup. RC1's Lua hash (566,228 read32 calls) left 67.7 MB of Lua heap that took 24 MiB of flexible memory, so\n"
    "-- the N64 image could not map its RW region on the first PS5 (exit -1002). Bundle unchanged; see f1/mkshell_f1.py.\n"
    "-- ==========================================================================\n-- LUAp0rt launch shell (REV3.14g1)", "header")
rep('ulog("=== LUAp0rt launch shell LUAP0RT_RC1 -- frontend + consumer handoff")',
    'ulog("=== LUAp0rt launch shell LUAP0RT_RC1_F1 -- frontend + consumer handoff")', "banner")
rep('  BUILD = "LUAP0RT_RC1", BUNDLE_LEN', '  BUILD = "LUAP0RT_RC1_F1", BUNDLE_LEN', "G1.BUILD")
rep("""for _, img in ipairs(IMAGES) do
    local hi, lo = w32fnv(SHELLCODE_SCRATCH + img.off, img.len)
    local ok = (hi == img.fnv_hi and lo == img.fnv_lo)
    ulog(string.format("SHELL BUNDLE slice %s [%d, %d) w32fnv %08X%08X, expected %08X%08X -> %s",
                       img.id, img.off, img.off + img.len, hi, lo, img.fnv_hi, img.fnv_lo, ok and "MATCH" or "MISMATCH"))
    if not ok then
        stop_note("REFUSED", "bundle slice " .. img.id .. " is not the built image -- nothing executed")
        return
    end
end
""", """-- F1: the slice check moved below the pristine memcmp install (NATIVE SLICE HASH). Nothing before it runs bundle bytes.
""", "startup Lua slice loop")
rep("""-- Verify the pristine copy with a tiny w32fnv over just MC_SIZE bytes (the
-- bundle source was already fnv-checked at startup, so the expected value is
-- computed from it, not stored). A mismatch here means the RW/RX alias is
-- broken for this slot; refuse to continue.""",
    """-- Verify the pristine copy with a tiny w32fnv over just MC_SIZE bytes (the
-- expected value is computed from the bundle source). A mismatch here means the
-- RW/RX alias is broken for this slot; refuse to continue. F1: the bundle slices
-- (the frontend slice holds these bytes) are hashed right below, before the
-- verifier or any image is called.""", "memcmp install comment")

NF = f"""
-- ============================== F1 (2026-11-28): NATIVE SLICE HASH, then the bundle check ==
-- f1/native_w32fnv.S: lp_w32fnv(p, n, out) = the w32fnv above, in 89 bytes of position-independent leaf code. It lives
-- 16-byte aligned past the pristine memcmp, in the slot tail no stage writes. Before it is ever called its bytes are
-- proven in Lua (23 read32 calls) and it is self-tested twice; then it hashes every bundle slice in one native call
-- each, so the check costs a few hundred bytes of Lua heap instead of RC1's 67 MB.
local NF_CODE = {{
{rows},
}}
local NF_SIZE, NF_FNV_HI, NF_FNV_LO = {len(code)}, 0x{fh:08X}, 0x{fl:08X}     -- w32fnv of the {len(code)} bytes
local NF_KAT_HI, NF_KAT_LO = 0x{kh:08X}, 0x{kl:08X}                          -- w32fnv of the first {len(code) - 1} bytes
local NF_RX_OFF = (PRISTINE_RX_OFF + MC_SIZE + 15) & ~15
if #NF_CODE ~= NF_SIZE or NF_RX_OFF + NF_SIZE > G1.H then
    stop_note("REFUSED", string.format("native hash slot does not fit: slot+0x%X + %d > H 0x%X -- nothing entered", NF_RX_OFF, #NF_CODE, G1.H))
    return
end
local nf_rw = nil
do
    local acc = 0
    for i = 1, nmaps do
        local sz = maps[i].size
        if NF_RX_OFF >= acc and NF_RX_OFF < acc + sz then
            if NF_RX_OFF - acc + NF_SIZE > sz then
                stop_note("REFUSED", string.format("native hash crosses mapping %d boundary at slot+0x%X -- nothing entered", i, NF_RX_OFF))
                return
            end
            nf_rw = maps[i].rw + (NF_RX_OFF - acc)
            break
        end
        acc = acc + sz
    end
end
if not nf_rw then
    stop_note("REFUSED", string.format("native hash offset slot+0x%X does not land in any mapping -- nothing entered", NF_RX_OFF))
    return
end
local nf_src = malloc(NF_SIZE + 16)
for i = 1, NF_SIZE do write8(nf_src + i - 1, NF_CODE[i]) end
jit_memcpy(nf_rw, nf_src, NF_SIZE)
local nf_rx = slot_rx + NF_RX_OFF
do
    local ih, il = w32fnv(nf_rx, NF_SIZE)
    if ih ~= NF_FNV_HI or il ~= NF_FNV_LO then
        ulog(string.format("SHELL NATIVE HASH INSTALL FAILED: expected w32fnv %08X%08X, observed %08X%08X (slot+0x%X, %d bytes)",
                           NF_FNV_HI, NF_FNV_LO, ih, il, NF_RX_OFF, NF_SIZE))
        stop_note("REFUSED", "native hash readback mismatch -- nothing entered")
        return
    end
end
local nf_fn, nf_out = func_wrap(nf_rx), malloc(16)
local function native_fnv(a, n)
    write64(nf_out, 0)
    nf_fn(a, n, nf_out)
    return read32(nf_out + 4) & 0xFFFFFFFF, read32(nf_out) & 0xFFFFFFFF
end
do
    local h1, l1 = native_fnv(nf_src, NF_SIZE)
    local h2, l2 = native_fnv(nf_src, NF_SIZE - 1)
    if h1 ~= NF_FNV_HI or l1 ~= NF_FNV_LO or h2 ~= NF_KAT_HI or l2 ~= NF_KAT_LO then
        ulog(string.format("SHELL NATIVE HASH SELF-TEST FAILED: %08X%08X / %08X%08X, expected %08X%08X / %08X%08X",
                           h1, l1, h2, l2, NF_FNV_HI, NF_FNV_LO, NF_KAT_HI, NF_KAT_LO))
        stop_note("REFUSED", "native hash self-test failed -- nothing entered")
        return
    end
end
ulog(string.format("SHELL NATIVE HASH INSTALLED at slot+0x%X (%d bytes, w32fnv %08X%08X; self-test 2/2 PASS) -- the bundle check runs in native code",
                   NF_RX_OFF, NF_SIZE, NF_FNV_HI, NF_FNV_LO))
do
    local order = {{}}
    for _, img in ipairs(IMAGES) do order[#order + 1] = img end
    table.sort(order, function(a, b) return a.off < b.off end)
    local at = 0
    for _, img in ipairs(order) do
        if img.off ~= at then at = -1 break end
        at = at + img.len
    end
    if at ~= G1.BUNDLE_LEN then
        stop_note("REFUSED", "bundle slices do not cover the bundle exactly -- nothing entered")
        return
    end
end
local heap_before_check = lua_heap_kb()
for _, img in ipairs(IMAGES) do
    local hi, lo = native_fnv(SHELLCODE_SCRATCH + img.off, img.len)
    local ok = (hi == img.fnv_hi and lo == img.fnv_lo)
    ulog(string.format("SHELL BUNDLE slice %s [%d, %d) w32fnv %08X%08X, expected %08X%08X -> %s",
                       img.id, img.off, img.off + img.len, hi, lo, img.fnv_hi, img.fnv_lo, ok and "MATCH" or "MISMATCH"))
    if not ok then
        stop_note("REFUSED", "bundle slice " .. img.id .. " is not the built image -- nothing executed")
        return
    end
end
ulog(string.format("SHELL BUNDLE VERIFIED: %d slices cover [0, %d) exactly, native hash; lua heap %d KB (%+d KB for the check)",
                   #IMAGES, G1.BUNDLE_LEN, math.floor(lua_heap_kb()), math.floor(lua_heap_kb() - heap_before_check)))
"""
rep("""ulog(string.format("SHELL PRISTINE memcmp INSTALLED at slot+0x%X (%d bytes, w32fnv %08X%08X) -- used as the sole post-stage verifier",
                   PRISTINE_RX_OFF, MC_SIZE, exp_hi, exp_lo))
""", """ulog(string.format("SHELL PRISTINE memcmp INSTALLED at slot+0x%X (%d bytes, w32fnv %08X%08X) -- used as the sole post-stage verifier",
                   PRISTINE_RX_OFF, MC_SIZE, exp_hi, exp_lo))
""" + NF, "after the pristine install")

if "w32fnv(SHELLCODE_SCRATCH" in s:
    sys.exit("refused: a Lua hash over the received bundle is still in the launcher")
open(dst, "w", encoding="utf-8", newline="\n").write(s)
print(f"F1 launcher: {dst} ({len(s.encode())} B); native hash {len(code)} B w32fnv {fh:08X}{fl:08X}, KAT {kh:08X}{kl:08X}")
