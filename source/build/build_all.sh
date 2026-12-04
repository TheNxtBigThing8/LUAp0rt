#!/bin/bash
# LUAp0rt 1.0 -- build everything from this source archive alone: the six console programs, the console bundle and the
# public launcher, then compare every result with the released files byte for byte. WSL / Ubuntu (x86-64).
# Needs: gcc 15.2.0 + binutils 2.46 (for identical bytes; see records/toolchain.txt), GNU make, python3, luac5.4 (optional).
#   bash build/build_all.sh            (from the extracted archive; no arguments; builds in place, about a minute)
# Results: out/ . Last line: "LUAP0RT 1.0 PORTABLE BUILD: PASS" when all 9 files are the released ones.
set -uo pipefail
[ $# -eq 0 ] || { echo "usage: bash build/build_all.sh   (no arguments)"; exit 2; }
A="$(cd "$(dirname "$0")/.." && pwd -P)"; BD="$A/build"; WK="$A/build_work"; O="$A/out"; NJ="${NJ:-$(nproc)}"
case "$A" in *[[:space:]]*) echo "STOP: the archive's folder path has a space or tab in it; extract it to a folder without one"; exit 2;; esac
fail() { echo "FAIL: $*"; exit 3; }
export PYTHONDONTWRITEBYTECODE=1 LC_ALL=C
echo "toolchain: $(gcc --version | head -1); $(ld --version | head -1)"
gcc --version | head -1 | grep -q " 15\.2\.0" && ld --version | head -1 | grep -q " 2\.46" || echo "note: not gcc 15.2.0 / binutils 2.46: the programs should still build, but their bytes will differ"
rm -rf "$WK" "$O"; mkdir -p "$WK/steps" "$O"
for f in "$BD"/steps/*.sh; do sed "s#@A@#$A#g" "$f" > "$WK/steps/$(basename "$f")"; done
J=0
jc() { J=$((J + 1)); if [ "$J" -ge "$NJ" ]; then wait -n || fail "a compile failed (see above)"; J=$((J - 1)); fi; }
jb() { while [ "$J" -gt 0 ]; do wait -n || fail "a compile failed (see above)"; J=$((J - 1)); done; }
# each step runs the recipe lines as make ran them: no pipefail (`objdump | grep -q` must not fail on SIGPIPE), no nounset
step() { echo "== $1"; local t0=$SECONDS; ( set +u +o pipefail; source "$WK/steps/$1.sh" ) > "$WK/$1.log" 2>&1 || { tail -30 "$WK/$1.log"; fail "$1"; }
         grep -q "^FAIL: " "$WK/$1.log" && { tail -30 "$WK/$1.log"; fail "$1"; }; echo "   done in $((SECONDS - t0)) s (log build_work/$1.log)"; }
( step layout ) || exit 3
( step gba ) || exit 3
( step snes ) || exit 3
( step ps1 ) || exit 3
( step ps1_2x ) || exit 3
( step frontend ) || exit 3
( step n64_core ) || exit 3
( step n64_core_o2 ) || exit 3
( step n64_adapter ) || exit 3
# ---- the image checks that need nothing private (the drivers' others compare with private reference builds) ----
N="$A/stage/n64c/fdx/build"
python3 -B "$A/build_scripts/experimental/v1_c10/n64/phase0/tools/p0_image_check.py" "$N/n64_direct.elf" "$N/n64_direct.bin" --tag fdx > "$WK/p0_image_check.txt" || { cat "$WK/p0_image_check.txt"; fail "the N64 Phase 0 image check"; }
python3 -B "$A/build_scripts/experimental/zoom1/tools/fb_readback_guard.py" --elf "$N/n64_direct.elf" --map "$N/n64_direct.map" --obj "$N/n64_blit.o" --unit n64_blit.o > "$WK/fb_readback_guard.txt" 2>&1 || { cat "$WK/fb_readback_guard.txt"; fail "the N64 framebuffer read-back guard"; }
echo "== image checks: $(tail -n 1 "$WK/p0_image_check.txt"); $(tail -n 1 "$WK/fb_readback_guard.txt"); GBA / SNES check_image.sh + sizereport.py ran in their steps"
# ---- the bundle and the public launcher (the bundle step of n64_fdx/build_fdx.sh) ----
echo "== bundle and launcher"
T="$WK/tools"; mkdir -p "$T"
while read -r h f; do mkdir -p "$T/$(dirname "$f")"; cp "$A/build_scripts/$f" "$T/$f"; done < "$BD/tools.sha256"
( cd "$T" && sha256sum -c --quiet "$BD/tools.sha256" ) || fail "a bundle / launcher tool is not the pinned file"
mkdir -p "$T/experimental/n64_frontend/out/f1"
as --64 -o "$WK/lp_w32fnv.o" "$T/experimental/n64_frontend/f1/native_w32fnv.S" && objcopy -O binary -j .text "$WK/lp_w32fnv.o" "$T/experimental/n64_frontend/out/f1/lp_w32fnv.bin" || fail "the launcher's native hash routine"
[ -z "$(objdump -r "$WK/lp_w32fnv.o" | grep R_X86_64)" ] || fail "the native hash routine has relocations"
cp "$T/experimental/n64_frontend/out/f1/lp_w32fnv.bin" "$O/lp_w32fnv.bin"
python3 - "$T/native/launcher/luaport_shell.lua.in" "$WK/luaport_shell.public.lua.in" <<'PY' || fail "the launcher template"
import sys
s = open(sys.argv[1], encoding="utf-8", newline="").read()
old, new = 'local LOG_DEST = "<LAN-address>"\n', 'local LOG_DEST = "127.0.0.1"\n'
assert s.count(old) == 1 and s.count("LOG_DEST") == 2, "the template must have exactly one LOG_DEST line (and one use)"
open(sys.argv[2], "w", encoding="utf-8", newline="").write(s.replace(old, new))
PY
python3 -B "$T/experimental/n64_frontend/tools/mkbundle_rc.py" --build LUAP0RT_FDX --frontend-elf "$A/stage/fdx_fe_stage/build/fdx/guirev2.elf" --frontend-bin "$A/stage/fdx_fe_stage/build/fdx/guirev2.bin" \
  --gba-elf "$A/stage/v1_c4_gba/s4/gba_direct.elf" --gba-bin "$A/stage/v1_c4_gba/s4/gba_direct.bin" --snes-elf "$A/stage/v1c9_snes/n/snes_direct.elf" --snes-bin "$A/stage/v1c9_snes/n/snes_direct.bin" --psx-elf "$A/stage/ps1_a2/ndr/psx_direct.elf" --psx-bin "$A/stage/ps1_a2/ndr/psx_direct.bin" \
  --n64-elf "$A/stage/n64c/fdx/build/n64_direct.elf" --n64-bin "$A/stage/n64c/fdx/build/n64_direct.bin" --psx2x-elf "$A/stage/ps1_a2/xdr/psx_direct.elf" --psx2x-bin "$A/stage/ps1_a2/xdr/psx_direct.bin" --template "$WK/luaport_shell.public.lua.in" \
  --out-bundle "$O/luaport.LUAP0RT_FDX.bundle.bin" --out-lua "$WK/luaport.LUAP0RT_FDX.rc1style.lua" --out-truth "$WK/luaport.LUAP0RT_FDX.truth.txt" \
  > "$WK/mkbundle.log" || { cat "$WK/mkbundle.log"; fail "the bundle"; }
python3 -B "$BD/tools/mkshell_nh_public.py" "$T" "$WK/luaport.LUAP0RT_FDX.rc1style.lua" "$O/luaport.LUAP0RT_FDX.lua" > "$WK/mkshell_nh.txt" || { cat "$WK/mkshell_nh.txt"; fail "the launcher"; }
if command -v luac5.4 >/dev/null; then luac5.4 -p "$O/luaport.LUAP0RT_FDX.lua" || fail "the launcher does not parse"; else echo "note: luac5.4 not installed; the launcher's syntax check was skipped (the hash gate below still applies)"; fi
cp "$A/stage/v1_c4_gba/s4/gba_direct.bin" "$O/gba_direct.bin"; cp "$A/stage/v1c9_snes/n/snes_direct.bin" "$O/snes_direct.bin"
cp "$A/stage/ps1_a2/ndr/psx_direct.bin" "$O/psx_direct_native.bin"; cp "$A/stage/ps1_a2/xdr/psx_direct.bin" "$O/psx_direct_2x.bin"
cp "$A/stage/fdx_fe_stage/build/fdx/guirev2.bin" "$O/guirev2.bin"; cp "$N/n64_direct.bin" "$O/n64_direct.bin"
# ---- the gate: every result byte for byte the released file ----
echo "== the released files, byte for byte"
( cd "$A" && sha256sum -c "$BD/expected.sha256" ) | sed 's/^/   /'
if ( cd "$A" && sha256sum -c --quiet "$BD/expected.sha256" ) >/dev/null 2>&1; then
  echo "LUAP0RT 1.0 PORTABLE BUILD: PASS -- all $(grep -c . "$BD/expected.sha256") files are the released ones"
else echo "LUAP0RT 1.0 PORTABLE BUILD: FAIL -- see the lines above"; exit 1; fi
