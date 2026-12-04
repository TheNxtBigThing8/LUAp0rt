#!/bin/bash
# LUAp0rt v1.0 candidate V1_C2 (Claude 2026-11-29) -- the PRIVACY-SANITIZED release candidate. V1_C1 (B_U2 PC baseline + Fable's
# FE3) with exactly two kinds of change, both authorized by the operator on 2026-11-29:
#   1  both PS1 images: the private build path (gcc __FILE__ of LuaPSX cdriso.c, used only as log text) replaced by a same-length
#      neutral path (tools/ps1_path_sanitize.py proves the use and the byte span first). 71 bytes per image; nothing else.
#   2  a PUBLIC launcher: the development launcher with exactly one line changed, LOG_DEST "<LAN-address>" -> "127.0.0.1" (the
#      console's own loopback: log packets never leave it; every send is inside pcall). The DEVELOPMENT launcher keeps
#      <LAN-address> so the acceptance session's log can be read; both launchers load the same bundle.
# V1_C1, B_U2_PC, B_U1 and PS1_A2R are only read. WSL; PC only; no arguments; nothing is sent.
# Writes only experimental/v1_c2/{images,out} and $HOME/luaport_exp/v1c2_stage.
set -euo pipefail
[ $# -eq 0 ] || { echo "refused: this driver takes no arguments"; exit 2; }
V="$(cd "$(dirname "$0")" && pwd)"; ROOT="$(cd "$V/../.." && pwd)"; P="$ROOT/experimental/post_rc1"; F="$ROOT/experimental/fable_v1"
C1="$ROOT/experimental/v1_c1"; NF="$ROOT/experimental/n64_frontend"; T=LUAP0RT_V1_C2; OUT="$V/out"; IMG="$V/images"
ST="$HOME/luaport_exp/v1c2_stage"; rm -rf "$ST" "$IMG"; mkdir -p "$ST" "$OUT" "$IMG"
fail() { echo "FAIL: $*"; exit 3; }
want() { [ "$(sha256sum "$1" | cut -c1-64)" = "$2" ] || fail "$1 is not the pinned file ($2)"; }
export PYTHONDONTWRITEBYTECODE=1
# ---- I ------------------------------------------------------------------------------------------------------------------------
CK="$P/checkpoints/B_U2_PC"
for c in B_U2_PC:85a773a2 B_U1:6e223b49 PS1_A2R:5cedf6fd; do n=${c%%:*}; s=${c##*:}
  ( cd "$P/checkpoints/$n" && sha256sum -c --quiet checkpoint.sha256 ) && [ "$(sha256sum "$P/checkpoints/$n/checkpoint.sha256" | cut -c1-8)" = "$s" ] || fail "I: checkpoint $n ($s)"; done
( cd "$C1" && sha256sum -c --quiet v1c1_files.sha256 ) && [ "$(sha256sum "$C1/v1c1_files.sha256" | cut -c1-8)" = 554cb05b ] || fail "I: the V1_C1 work area (554cb05b)"
want "$C1/out/luaport.LUAP0RT_V1_C1.bundle.bin" 296d278ce2e28f78983d02ee792c593188db78a5841232664402b6c4b5af10c1
want "$C1/out/luaport.LUAP0RT_V1_C1.lua" b15a518d6da90b0e51ef5ec889948487e18e1b56431cf206e4e6ba25a1337122
GA="$P/gba_a2/out"; SA="$P/snes_a2/out"; PF="$P/ps1_a2/out"; M3="$P/n64_m3/out"; FE="$F/out/guirev2.LUAP0RT_V1_FE3"
want "$GA/gba_direct.GBA_A2.bin" 3daa8b6c8689879d8fc10f4caba3111eb158779f7f3636cba350c256d5c6a168
want "$GA/gba_direct.GBA_A2.elf" e58fb9b3ecd0e990713daded66f2eed72aa84a7f21f4b21727e6b5df8e02c9f1
want "$SA/snes_direct_sa2_noa1.bin" 0e546c349d9d72abec56f8f074e791b02055ca803d24ea95a40f631f398970db
want "$SA/snes_direct_sa2_noa1.elf" b22a1b178570b9f1c65f63632accd747c98ac6790a1b1707612aafd8e419353f
want "$PF/psx_direct_usb1_a2dr.bin" d09cfe6d8e30c5ff02a5e357afbff161b05080b3a60013fc11f33b6ca757e822
want "$PF/psx_direct_usb1_a2dr.elf" 1daa5807438a522d8c33920b5b520a5426701b7fb0ec366a1a1bdd6221038be4
want "$PF/psx_direct_psx2x_a2dr.bin" dab851db59903f8f3a2150bfb027bb55c744462ce5f8a92a81b98d28f33cc75f
want "$PF/psx_direct_psx2x_a2dr.elf" fb6c858c295cdacf8f75ecbde3515b5106f419c4bb0169d55e058b34b1c28d9c
want "$M3/n64_direct.bin" 24d142dea61b1dda1866ff48224f18192f12835906f5c9073940a9112f01cccc
want "$M3/n64_direct.elf" 822a7e8ff623f2c3c8a33447064b22dd8d66e573880ef9e81aec383d85d8a3cd
want "$FE.bin" 651c7189aea900bb3002c4bc81969cbead1b9636f0081e60d26358cb461372e4
want "$FE.elf" cb81fb3f0c41dbec6a27e12986b5c380bb1d9639a90c79ffd2095aa2bda3ea28
want "$NF/tools/mkbundle_rc.py" 1dbbf52579958e9ec94a0d2af8d479c5c337cac769f9874d3e8cefca65401082
( cd "$F/milestones/FE3" && sha256sum -c --quiet milestone.sha256 ) || fail "I: Fable's FE3 milestone"
echo "I  inputs: checkpoints B_U2_PC 85a773a2, B_U1 6e223b49, PS1_A2R 5cedf6fd and the V1_C1 work area 554cb05b verify; every image pinned"
# ---- S: the two PS1 images, sanitized into images/ (the originals are only read) -----------------------------------------------
python3 -B "$V/tools/ps1_path_sanitize.py" "$IMG" native="$PF/psx_direct_usb1_a2dr.bin:$PF/psx_direct_usb1_a2dr.elf" \
  enhanced2x="$PF/psx_direct_psx2x_a2dr.bin:$PF/psx_direct_psx2x_a2dr.elf" > "$OUT/ps1_path_sanitize.txt" || { cat "$OUT/ps1_path_sanitize.txt"; fail "S: sanitize"; }
want "$PF/psx_direct_usb1_a2dr.bin" d09cfe6d8e30c5ff02a5e357afbff161b05080b3a60013fc11f33b6ca757e822
want "$PF/psx_direct_psx2x_a2dr.bin" dab851db59903f8f3a2150bfb027bb55c744462ce5f8a92a81b98d28f33cc75f
for f in "$IMG"/*; do ! grep -qaE "<user>|/mnt/c|C:\\\\Users" "$f" || fail "S: $f still carries a private string"; done
echo "S  $(grep -c '^   ok    written' "$OUT/ps1_path_sanitize.txt") PS1 images sanitized: $(grep -o '[0-9]* bytes differ, all inside the [0-9]*-byte prefix' "$OUT/ps1_path_sanitize.txt" | head -1); originals untouched"
# ---- D: bundle + development launcher + public launcher ----------------------------------------------------------------------
PN="$IMG/psx_direct_usb1_a2dr"; P2="$IMG/psx_direct_psx2x_a2dr"
python3 -B "$NF/tools/mkbundle_rc.py" --build "$T" --frontend-elf "$FE.elf" --frontend-bin "$FE.bin" \
  --gba-elf "$GA/gba_direct.GBA_A2.elf" --gba-bin "$GA/gba_direct.GBA_A2.bin" \
  --snes-elf "$SA/snes_direct_sa2_noa1.elf" --snes-bin "$SA/snes_direct_sa2_noa1.bin" \
  --psx-elf "$PN.elf" --psx-bin "$PN.bin" --n64-elf "$M3/n64_direct.elf" --n64-bin "$M3/n64_direct.bin" \
  --psx2x-elf "$P2.elf" --psx2x-bin "$P2.bin" --template "$ROOT/native/launcher/luaport_shell.lua.in" \
  --out-bundle "$OUT/luaport.$T.bundle.bin" --out-lua "$ST/luaport.$T.rc1style.lua" --out-truth "$OUT/luaport.$T.truth.txt" > "$OUT/luaport.$T.mkbundle.log" || { cat "$OUT/luaport.$T.mkbundle.log"; fail "D: bundle"; }
python3 -B "$P/tools/mkshell_nh.py" --selftest > "$OUT/mkshell_nh_selftest.txt" || fail "D: the native-hash transform self-test"
python3 -B "$P/tools/mkshell_nh.py" "$ST/luaport.$T.rc1style.lua" "$OUT/luaport.$T.lua" > "$OUT/mkshell_nh.txt" || { cat "$OUT/mkshell_nh.txt"; fail "D: launcher"; }
python3 - "$OUT/luaport.$T.lua" "$OUT/luaport.$T.public.lua" <<'PY' || fail "D: public launcher"
import sys
s = open(sys.argv[1], encoding="utf-8").read()
old, new = 'local LOG_DEST = "<LAN-address>"\n', 'local LOG_DEST = "127.0.0.1"\n'
assert s.count(old) == 1 and s.count("LOG_DEST") == 2, "the launcher must have exactly one LOG_DEST line (and one use)"
open(sys.argv[2], "w", encoding="utf-8", newline="\n").write(s.replace(old, new))
PY
luac5.4 -p "$OUT/luaport.$T.lua" && luac5.4 -p "$OUT/luaport.$T.public.lua" || fail "D: a launcher does not parse"
python3 - "$OUT" "$C1/out" "$PF" "$IMG" <<'PY' || fail "D: comparison with V1_C1"
import re, sys, os
o, c1, pf, img = sys.argv[1:5]
rd = lambda p: open(p, "rb").read()
b2, b1 = rd(f"{o}/luaport.LUAP0RT_V1_C2.bundle.bin"), rd(f"{c1}/luaport.LUAP0RT_V1_C1.bundle.bin")
assert len(b2) == len(b1), "the bundle length changed"
t2 = {l.split()[0]: l for l in open(f"{o}/luaport.LUAP0RT_V1_C2.truth.txt").read().splitlines() if l.split()}
t1 = {l.split()[0]: l for l in open(f"{c1}/luaport.LUAP0RT_V1_C1.truth.txt").read().splitlines() if l.split()}
diff = sorted(k for k in t1 if t1[k] != t2.get(k))
assert diff == ["build", "bundle", "launcher", "psx", "psx2x"], f"truth records that differ from V1_C1: {diff}"
for k in ("psx", "psx2x"):
    strip = lambda s: re.sub(r"w32fnv \S+|sha256 \S+", "", s)
    assert strip(t1[k]) == strip(t2[k]), f"{k}: more than the image hash changed in the truth record"
off = {k: int(re.search(r"off (\d+)", t2[k]).group(1)) for k in ("psx", "psx2x")}
d = [i for i in range(len(b1)) if b1[i] != b2[i]]
spans = {"psx": (off["psx"] + 0x3b8cf, 79), "psx2x": (off["psx2x"] + 0x555f2, 79)}
inside = all(any(a <= i < a + n for a, n in spans.values()) for i in d)
assert d and inside, "a bundle byte outside the two replaced prefixes differs"
assert b"<user>" not in b2 and b"/mnt/c" not in b2, "the bundle still carries a private string"
l2, l1, lp = (open(p, encoding="utf-8").read().splitlines() for p in (f"{o}/luaport.LUAP0RT_V1_C2.lua", f"{c1}/luaport.LUAP0RT_V1_C1.lua", f"{o}/luaport.LUAP0RT_V1_C2.public.lua"))
ch = [i for i, (a, b) in enumerate(zip(l1, l2)) if a != b]
assert len(l1) == len(l2) and all(("LUAP0RT_V1_C1" in l1[i]) or l1[i].lstrip().startswith(("[2] =", "[9] =")) for i in ch), \
    f"development launcher lines changed outside the build name / bundle / PS1 records: {[l1[i][:60] for i in ch if not ('LUAP0RT_V1_C1' in l1[i] or l1[i].lstrip().startswith(('[2] =', '[9] =')))]}"
cp = [i for i, (a, b) in enumerate(zip(l2, lp)) if a != b]
assert len(lp) == len(l2) and len(cp) == 1 and lp[cp[0]].strip() == 'local LOG_DEST = "127.0.0.1"', "the public launcher differs in more than the log address line"
assert not re.search(r"10\.0\.0\.\d+", "\n".join(lp)), "the public launcher still carries a 10.0.0.x address"
print(f"   bundle {len(b2)} B, same length as V1_C1; {len(d)} bytes differ, all inside the two 79-byte path prefixes (PS1 Native at slice +0x3b8cf, 2x at +0x555f2)")
print(f"   truth: only build/bundle/launcher and the two PS1 records' image hashes differ from V1_C1; placement, sizes, memcmp, pristine unchanged")
print(f"   development launcher: {len(ch)} of {len(l2)} lines differ from V1_C1's (build name, bundle hash, the two PS1 hashes); log destination <LAN-address> kept")
print(f"   public launcher: exactly 1 line differs from the development launcher: line {cp[0] + 1}, local LOG_DEST = \"127.0.0.1\"; no 10.0.0.x address left")
PY
echo "D  bundle + development launcher + public launcher; $(tail -n 1 "$OUT/mkshell_nh_selftest.txt")"
sha256sum "$IMG"/* "$OUT/luaport.$T.bundle.bin" "$OUT/luaport.$T.lua" "$OUT/luaport.$T.public.lua" "$OUT/luaport.$T.truth.txt" | sed -E 's#  .*/(images|out)/#  \1/#'
echo "V1_C2 BUILD: PASS"
