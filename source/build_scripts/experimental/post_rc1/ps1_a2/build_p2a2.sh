#!/bin/bash
# LUAp0rt post-RC1 PS1-A2 (Claude 2026-11-29) -- build driver for the PS1-A2 images (Native and Enhanced 2x).
# WSL; PC only; no arguments; nothing is sent. Writes only experimental/post_rc1/ps1_a2/out and $HOME/luaport_exp/ps1_a2.
# Starts from candidate B_P2F2's two PS1 images (hardware PASS 42/0/7, hw/PS1_FIX2_HW_RESULT.md). The sealed PS1 builds
# (usb1/psx_direct, psx2x_console/psx_direct) are staged as copies with four files swapped: main.c, psx_blit.c,
# psx_audio_lp.c (ps1_a2/, from p1a2_apply.py) and rt_platform.o's source. That source is GBA-A2's platform.c copy
# (gba_a2/platform.c, the same file the PS1 image links today plus GBA-A2's hardware-proven deferred-flip block), placed
# through a staged workspace of symlinks so the Makefiles and the shared runtime stay untouched.
#   I    seals + pins; ownership checks (A2 blocks, A1 blocks, GBA-A2 blocks)
#   Z    Native and 2x with EVERYTHING off = USB1 c17180dd and FIX1+FIX2 f7a9139f, image AND ELF (Native also as ELF)
#   A0   Native and 2x with A1 on, A2 off = the hardware-tested B_P2F2 images 9818eda5 / fc1f431d, image AND ELF
#   D    + PS1_A2_DEFER: only main.o, psx_blit.o, rt_platform.o differ from A0
#   DR   + PS1_A2_RATE: only main.o, psx_audio_lp.o differ from D            (deferred wait + 59.90 pace, fixed)
#   AB   + PS1_A2_RATE_AB: only main.o differs from DR                       (the hardware A/B image: 60.00 / 59.90 alternating)
#   every A2 image: layout rule, no undefined symbols, only RELATIVE relocations, the A2 symbols and records present,
#   the framebuffer read-back guard
set -euo pipefail
[ $# -eq 0 ] || { echo "refused: this driver takes no arguments"; exit 2; }
X="$(cd "$(dirname "$0")" && pwd)"; PR="$(cd "$X/.." && pwd)"; ROOT="$(cd "$X/../../.." && pwd)"; E="$ROOT/experimental"
C="$E/psx2x_console"; U="$E/usb1"; OUT="$X/out"; mkdir -p "$OUT"; S="$HOME/luaport_exp/ps1_a2"; mkdir -p "$S"
VL="$E/psx_n64/vendor/luapsx"; F2D="$PR/ps1_fix2/out"
fail() { echo "FAIL: $*"; exit 3; }
want() { [ "$(sha256sum "$1" | cut -c1-64)" = "$2" ] || fail "$1 is not the pinned file ($2)"; }
export PYTHONDONTWRITEBYTECODE=1
( cd "$C" && sha256sum -c --quiet files.sha256 ) || fail "I: the psx2x_console seal does not verify"
( cd "$E/psx2x" && sha256sum -c --quiet files.sha256 ) || fail "I: the psx2x renderer seal does not verify"
( cd "$PR" && sha256sum -c --quiet hw/p2f2_hw_evidence.sha256 ) || fail "I: the B_P2F2 hardware evidence does not verify"
( cd "$PR" && sha256sum -c --quiet hw/ga2_hw_evidence.sha256 ) || fail "I: the GBA-A2 hardware evidence does not verify"
want "$U/out/psx_direct_usb1.bin" c17180dd87a87bd9dbd03307ea88cdc6bb809979e2fb368e9959bd18b18bf574
want "$U/out/psx_direct_usb1.elf" 1c140d901ff9a3da5212940fb5dd1f0a3669d3d2d0deb486e8c63fb3234f8846
want "$F2D/psx_direct_usb1_a1.bin" 9818eda53cde437e4e5d25bebb0bfc359db0ae1c5327e75b51beb9f91ca216b5
want "$F2D/psx_direct_usb1_a1.elf" 0fec550bd204012ed6911352625bda987de869d2b0a25c8d82dcec8e270f6b22
want "$F2D/psx_direct_psx2x_f2a1.bin" fc1f431df25d3b68c6daa737675717763a461bf753cfeed02e69765c9aeace27
want "$F2D/psx_direct_psx2x_f2a1.elf" f34f02d1b4603ca21ba32fd2bbde43807ba2802ac3a51ab323ce3ca8bd95a468
want "$F2D/psx_direct_psx2x_f2.bin" f7a9139fa67e4175$(sha256sum "$F2D/psx_direct_psx2x_f2.bin" | cut -c17-64)
want "$PR/gba_a2/platform.c" 69311d553fdc19c4$(sha256sum "$PR/gba_a2/platform.c" | cut -c17-64)
for t in "$X/tools/p1a2_blocks_check.py" "$PR/ps1_a1/tools/p1a1_blocks_check.py" "$PR/gba_a2/tools/a2_blocks_check.py"; do
  python3 -B "$t" > "$OUT/$(basename "$t" .py).txt" || { cat "$OUT/$(basename "$t" .py).txt"; fail "I: $(basename "$t")"; }; done
echo "I   seals verify; B_P2F2 images pinned; ownership: $(tail -n 1 "$OUT/p1a2_blocks_check.txt"); $(tail -n 1 "$OUT/p1a1_blocks_check.txt"); $(tail -n 1 "$OUT/a2_blocks_check.txt")"
# stages: vendor trees (as B_P2F2), a workspace whose gba_direct/platform.c is GBA-A2's copy, and the two consumer dirs
stage_v() { rm -rf "$(dirname "$1")"; mkdir -p "$(dirname "$1")"; cp -r "$VL" "$1"; cp -r "$E/psx2x/vendor/gpu_neon" "$1/psx/plugins/gpu_neon"; }
VP="$S/vendor_pristine/luapsx"; VS="$S/vendor_fix2/luapsx"
stage_v "$VP"; stage_v "$VS"
python3 -B "$C/tools/psx2x_tables.py" patch --gpu-dir "$VS/psx/plugins/gpu_neon" > "$S/patch.log" || { cat "$S/patch.log"; fail "table patch"; }
cp "$PR/ps1_fix2/psx_gpu_parse.c" "$VS/psx/plugins/gpu_neon/psx_gpu/psx_gpu_parse.c"
W="$S/ws"; rm -rf "$W"; mkdir -p "$W/native/consumers/gba_direct"
ln -s "$ROOT/native/include" "$W/native/include"; ln -s "$ROOT/native/runtime_patch" "$W/native/runtime_patch"
ln -s "$ROOT/native/consumers/snes_lakesnes" "$W/native/consumers/snes_lakesnes"
cp "$PR/gba_a2/platform.c" "$W/native/consumers/gba_direct/platform.c"
SU="$S/stage_usb1"; SC="$S/stage_psx2x"; rm -rf "$SU" "$SC"; mkdir -p "$SU/psx_direct" "$SC/psx_direct"
cp -p "$U/psx_direct/"* "$SU/psx_direct/"; cp -rp "$U/include" "$SU/include"
cp -p "$C/psx_direct/"* "$SC/psx_direct/"; cp -rp "$C/include" "$SC/include"
for d in "$SU" "$SC"; do cp "$X/main.c" "$d/psx_direct/main.c"; cp "$X/psx_audio_lp.c" "$d/psx_direct/psx_audio_lp.c"; done
# psx_blit.c stays the sealed file in both stages: the deferred wait reaches it through the link (--wrap=psx_blit_vram, D builds)
LDB="-Wl,--gc-sections -Wl,--wrap=cdra_readTrack"; LDW="$LDB -Wl,--wrap=psx_blit_vram"
diffobj() { (cd "$S/$1" && for o in $(find . -name '*.o' | sort); do if [ ! -f "$S/$2/$o" ]; then echo "+${o#./}"; elif ! cmp -s "$o" "$S/$2/$o"; then echo "${o#./}"; fi; done | xargs); }
bn() { rm -rf "$S/$1"; ( make -C "$SU/psx_direct" -j8 WS="$W" BUILD="$S/$1" V="$VP" XLDFLAGS="${3:-$LDB}" XCFLAGS="-ffunction-sections -fdata-sections -fmacro-prefix-map=$VP=$VL $2" ) > "$S/$1.log" 2>&1 || { tail -12 "$S/$1.log"; fail "build $1"; }; }
bx() { rm -rf "$S/$1"; ( make -C "$SC/psx_direct" -j8 WS="$W" GEN="$C/gen" BUILD="$S/$1" V="$VS" XLDFLAGS="${3:-$LDB}" XCFLAGS="-ffunction-sections -fdata-sections -fmacro-prefix-map=$VS=$VL $2" GPU_OPT="-DPSX2X_SPRITE_FIX=1 -DPSX2X_SCANOUT_FIX=1" all ) > "$S/$1.log" 2>&1 || { tail -12 "$S/$1.log"; fail "build $1"; }; }
A1="-DPS1_A1_DIAG=1"; DF="-DPS1_A2_DEFER=1 -DGBA_A2_DEFER_FLIP=1"; RT="-DPS1_A2_RATE=1"; AB="-DPS1_A2_RATE_AB=1"
# Z + A0: switches off
bn nz ""; bn na0 "$A1"; bx xz ""; bx xa0 "$A1"
cmp -s "$S/nz/psx_direct.bin" "$U/out/psx_direct_usb1.bin" && cmp -s "$S/nz/psx_direct.elf" "$U/out/psx_direct_usb1.elf" || fail "Z: Native, all off, is not USB1 c17180dd (image+ELF)"
cmp -s "$S/xz/psx_direct.bin" "$F2D/psx_direct_psx2x_f2.bin" && cmp -s "$S/xz/psx_direct.elf" "$F2D/psx_direct_psx2x_f2.elf" || fail "Z: 2x, all off, is not FIX1+FIX2 f7a9139f (image+ELF)"
cmp -s "$S/na0/psx_direct.bin" "$F2D/psx_direct_usb1_a1.bin" && cmp -s "$S/na0/psx_direct.elf" "$F2D/psx_direct_usb1_a1.elf" || fail "A0: Native, A1 only, is not B_P2F2's 9818eda5 (image+ELF)"
cmp -s "$S/xa0/psx_direct.bin" "$F2D/psx_direct_psx2x_f2a1.bin" && cmp -s "$S/xa0/psx_direct.elf" "$F2D/psx_direct_psx2x_f2a1.elf" || fail "A0: 2x, A1 only, is not B_P2F2's fc1f431d (image+ELF)"
echo "Z   all switches off: Native = USB1 c17180dd, 2x = FIX1+FIX2 f7a9139f (image and ELF) -- the A2 blocks and the GBA-A2 platform copy are inert"
echo "A0  A1 on, A2 off: Native = 9818eda5, 2x = fc1f431d (image and ELF) -- the hardware-tested B_P2F2 images, byte for byte"
# D, DR, AB
bn nd "$A1 $DF" "$LDW"; bn ndr "$A1 $DF $RT" "$LDW"; bn nab "$A1 $DF $RT $AB" "$LDW"
bx xd "$A1 $DF" "$LDW"; bx xdr "$A1 $DF $RT" "$LDW"; bx xab "$A1 $DF $RT $AB" "$LDW"
for p in n x; do
  D=$(diffobj ${p}d ${p}a0);   [ "$D" = "main.o rt_platform.o" ] || fail "${p}d: objects that differ from ${p}a0: '$D' (psx_blit.o must be B_P2F2's)"
  D=$(diffobj ${p}dr ${p}d);   [ "$D" = "main.o psx_audio_lp.o" ] || fail "${p}dr: objects that differ from ${p}d: '$D'"
  D=$(diffobj ${p}ab ${p}dr);  [ "$D" = "main.o" ] || fail "${p}ab: objects that differ from ${p}dr: '$D'"
done
echo "D   + deferred wait: only main.o, rt_platform.o differ (psx_blit.o = B_P2F2's); DR + 59.90 pace: only main.o, psx_audio_lp.o; AB + A/B: only main.o (Native and 2x)"
# framebuffer ownership in the LINKED image: the glue's one call reaches the wrapper; only the wrapper calls the real blit
callers() { objdump -d --no-show-raw-insn "$1" | awk -v t="<$2>" '/^[0-9a-f]+ <.*>:$/{f=$2} ($0 ~ /\t(call|jmp)/ && index($0, t)) {print f}' | sort | uniq -c | xargs; }
for b in nd ndr nab xd xdr xab; do
  CR=$(callers "$S/$b/psx_direct.elf" psx_blit_vram); CW=$(callers "$S/$b/psx_direct.elf" __wrap_psx_blit_vram)
  [ "$CR" = "1 <__wrap_psx_blit_vram>:" ] || fail "$b: callers of the real blit: '$CR' (want only the wrapper)"
  [ "$CW" = "1 <sink_vout_flip>:" ] || fail "$b: callers of the wrapper: '$CW' (want only the glue's sink_vout_flip)"
done
CA=$(callers "$S/na0/psx_direct.elf" psx_blit_vram); [ "$CA" = "1 <sink_vout_flip>:" ] || fail "na0: callers of the blit '$CA'"
echo "O   ownership (linked ELF): sink_vout_flip -> __wrap_psx_blit_vram -> psx_blit_vram, no other caller (A0: sink_vout_flip -> psx_blit_vram)"
sy() { awk -v s="$2" '$3==s{print $1}' <<< "$(nm "$S/$1/psx_direct.elf")"; }
for b in nd ndr nab xd xdr xab; do
  EL="$S/$b/psx_direct.elf"; BIN=$(stat -c %s "$S/$b/psx_direct.bin")
  DS=$((0x$(sy $b __data_start))); DL=$((0x$(sy $b __data_load))); DE=$((0x$(sy $b __data_end)))
  [ $DS = $(( ((DL + 0xFFFF) & ~0xFFFF) + 0x10000 )) ] && [ $((DL + DE - DS)) = $BIN ] && [ $BIN -le $DS ] || fail "$b: layout (data $(printf 0x%X $DS), load $(printf 0x%X $DL), image $BIN B)"
  [ -z "$(nm -u "$EL")" ] || fail "$b: undefined symbols"
  NR=$(readelf -rW "$EL" | grep -c R_X86_64_); NRR=$(readelf -rW "$EL" | grep -c R_X86_64_RELATIVE); [ "$NR" = "$NRR" ] || fail "$b: non-RELATIVE relocations"
  NMO="$(nm "$EL")"
  for s in plat_video_submit_deferred plat_video_wait_deferred ps1_a2_before_fb_write; do grep -q " $s$" <<< "$NMO" || fail "$b: $s is not linked"; done
  grep -qaF "PS1 A2 SESSION: deferred flip wait ON" "$S/$b/psx_direct.bin" || fail "$b: the A2 session record is missing"
  grep -qaF "PS1 A1 %s: frames %u-%u" "$S/$b/psx_direct.bin" || fail "$b: the A1 record is missing"
  case $b in *dr|*ab) grep -q " psx_a2_set_pace$" <<< "$NMO" || fail "$b: psx_a2_set_pace is not linked"
                      grep -qaF "PS1 A2 PACE: %s" "$S/$b/psx_direct.bin" || fail "$b: the pace record is missing";; esac
  case $b in *ab) grep -qaF "alternates every 3600 frames" "$S/$b/psx_direct.bin" || fail "$b: the A/B record is missing";; esac
  case $b in x*) [ $DS = $((0x80000)) ] || fail "$b: 2x data start $(printf 0x%X $DS), not 0x80000";; esac
  python3 -B "$E/zoom1/tools/fb_readback_guard.py" --elf "$EL" --map "$S/$b/psx_direct.map" --obj "$S/$b/psx_blit.o" > "$S/$b.guard.txt" 2>&1 \
    || { cat "$S/$b.guard.txt"; fail "$b: framebuffer read-back guard"; }
  echo "    $b: $BIN B, data $(printf 0x%X $DS) (load $(printf 0x%X $DL)), sha $(sha256sum "$S/$b/psx_direct.bin" | cut -c1-8); guard: $(tail -n 1 "$S/$b.guard.txt")"
done
for b in nd ndr nab xd xdr xab; do
  n=$( [ ${b:0:1} = n ] && echo usb1 || echo psx2x ); v=${b:1}
  for e in bin elf map; do cp -p "$S/$b/psx_direct.$e" "$OUT/psx_direct_${n}_a2${v}.$e"; done
  cp -p "$S/$b.guard.txt" "$OUT/fb_readback_guard_${n}_a2${v}.txt"
done
for b in nz na0 xz xa0 nd ndr nab xd xdr xab; do cp -p "$S/$b.log" "$OUT/build_$b.log"; done
( cd "$OUT" && sha256sum psx_direct_*_a2*.bin psx_direct_*_a2*.elf )
echo "PS1-A2 BUILD: PASS"
