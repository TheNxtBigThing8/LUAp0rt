#!/bin/bash
# LUAp0rt FDX (Claude Opus 5.5, 2026-12-04) -- the N64 console image of FDX, fixed DX: R2F's image build
# (n64_r2f/build_n64_r2f.sh, sealed; every step, flag, guard and check kept) with FDX's 7 edits on top:
#   - SoftRDP: R2F's exactly (V1_C10's core + R2F's 13 insert-only edits; proved against V1_C10's core);
#   - adapter: R2F's edits unchanged (they run R2's, R1's, V1_C10's, V1_C9's first), then FDX's 7 marked edits in
#     n64_softrdp.c only: the console runs ONE fixed phase, DX, for the whole session, with no benchmark cycle (the cycle
#     code is compiled out); proved against R2F's stage. The fallbacks are R1 / R2 / R2F's, unchanged.
# B10 must be V1_C10's image (dc722fe5), BR1 R1's (0757a2bb), BR2 R2's (32059411) and BR2F R2F's (afd64313) byte for byte
# (linked here from their sources); the FDX image may differ from BR2F only in n64_softrdp.o. WSL; PC only; nothing is
# sent. Writes only experimental/n64_fdx/out/n64 and $HOME/luaport_exp/n64c/fdx.
set -euo pipefail
X="$(cd "$(dirname "$0")" && pwd)"; ROOT="$(cd "$X/../.." && pwd)"; V7="$ROOT/experimental/v1_c7"
T5="$ROOT/experimental/v1_c5/n64"; V5="$ROOT/experimental/v1_c5"; V6N="$ROOT/experimental/v1_c6/n64"
V10N="$ROOT/experimental/v1_c10/n64"; P0="$V10N/phase0"; LDS="$P0/linker_n64_p0.ld"; R1="$ROOT/experimental/n64_r1sched"
R2D="$ROOT/experimental/n64_r2dc"; R2F="$ROOT/experimental/n64_r2f"; M3="$ROOT/experimental/post_rc1/n64_m3"; OUT="$X/out/n64"; S="$HOME/luaport_exp/n64c/fdx"
ST="$S/stageB/parallel-n64"; SROPT="${SROPT:--O2}"
HOT_RE='^\./(mupen64plus-rsp-cxd4|mupen64plus-core/src/device/r4300)/'
VT="$M3/vendor/parallel-n64-0b38167.tar.gz"
fail() { echo "FAIL: $*"; exit 3; }
( cd "$P0" && python3 -B tools/p0_seal.py check ) > /dev/null || fail "the Phase 0 seal (617d9975) does not verify"
[ "$(sha256sum "$V10N/out/n64_direct_sr.bin" | cut -c1-8)" = dc722fe5 ] || fail "V1_C10's image (dc722fe5) is not at v1_c10/n64/out"
[ "$(sha256sum "$R1/out/n64/n64_direct_sr.bin" | cut -c1-8)" = 0757a2bb ] || fail "R1's image (0757a2bb) is not at n64_r1sched/out/n64"
[ "$(sha256sum "$R2D/out/n64/n64_direct_sr.bin" | cut -c1-8)" = 32059411 ] || fail "R2's image (32059411) is not at n64_r2dc/out/n64"
[ "$(sha256sum "$R2F/out/n64/n64_direct_sr.bin" | cut -c1-8)" = afd64313 ] || fail "R2F's image (afd64313) is not at n64_r2f/out/n64"
mkdir -p "$OUT"; rm -rf "${S:?}"; mkdir -p "$S"; rm -f "$OUT"/build_link_pad*.log
# ---- P ---- (as V1_C10 / R1 / R2)
if [ ! -f "$M3/tools/n64_patch.py" ]; then
  echo "P  skipped: the private edit tool is not present (public source package)"
  python3 -B "$T5/tools/core_stage_pub.py" --archive "$VT" --stage "$S/stageB" > "$S/stageB.txt" || { cat "$S/stageB.txt"; fail "public core stage"; }
  python3 -B "$T5/tools/n64_patch_pub.py" --stage "$ST" --gen "$ST/luaport_gen" > "$S/patchB.txt" || { cat "$S/patchB.txt"; fail "public edits"; }
else
mkdir -p "$S/stageA"; gzip -dc "$VT" | tar -x -C "$S/stageA"
python3 -B "$M3/tools/n64_patch.py" --stage "$S/stageA/parallel-n64" --gen "$S/stageA/parallel-n64/luaport_gen" > "$S/patchA.txt" || fail "private edits"
rm -rf "$S/stageA/parallel-n64/mupen64plus-video-angrylion"
python3 -B "$T5/tools/make_patch_pub.py" "$M3/tools/n64_patch.py" "$S/n64_patch_pub.py" > "$S/make_patch_pub.txt" || fail "public patch tool"
cmp -s "$S/n64_patch_pub.py" "$T5/tools/n64_patch_pub.py" || fail "v1_c5 tools/n64_patch_pub.py is not what make_patch_pub.py derives from n64_patch.py"
python3 -B "$T5/tools/core_stage_pub.py" --archive "$VT" --stage "$S/stageB" > "$S/stageB.txt" || { cat "$S/stageB.txt"; fail "public core stage"; }
python3 -B "$T5/tools/n64_patch_pub.py" --stage "$ST" --gen "$ST/luaport_gen" > "$S/patchB.txt" || { cat "$S/patchB.txt"; fail "public edits"; }
[ ! -e "$ST/mupen64plus-video-angrylion" ] || fail "the public stage has the old renderer's directory"
( cd "$S" && diff -rq stageA/parallel-n64 stageB/parallel-n64 ) > "$S/diffAB.txt" || true
DIFFS=$(sed -e 's#^Files stageA/parallel-n64/\(.*\) and .* differ$#\1#' -e 's#^Only in stageB/parallel-n64/libretro: luaport_sw_slot.h$#libretro/luaport_sw_slot.h (new)#' "$S/diffAB.txt" | sort | tr '\n' ' ')
[ "$DIFFS" = "Makefile.common libretro/libretro.c libretro/luaport_sw_slot.h (new) " ] || fail "the stages differ beyond P1/P2: $DIFFS"
echo "P  public stage = private stage outside the old renderer's directory, except: $DIFFS($(grep -c . "$S/patchB.txt") public edit lines, $(grep -c . "$S/patchA.txt") private)"
fi
# ---- S ---- V1_C10's SoftRDP stage exactly (for B10 / BR1 / BR2); R2F's = that + R2F's 13 insertions
python3 -B "$T5/tools/softrdp_patch.py" --archive "$T5/vendor/softrdp-8444c312.tar.gz" --stage "$S/sr9" > "$OUT/softrdp_patch.log" || { cat "$OUT/softrdp_patch.log"; fail "SoftRDP stage"; }
python3 -B "$V6N/tools/softrdp_rs1_patch.py" --stage "$S/sr9" > "$OUT/softrdp_rs1_patch.log" || { cat "$OUT/softrdp_rs1_patch.log"; fail "RS-1 correction E8"; }
cp -a "$S/sr9" "$S/sr"; SRS9="$S/sr9/softrdp/src"; SRS="$S/sr/softrdp/src"
python3 -B "$V10N/tools/c10_softrdp_edits.py" --stage "$SRS/core" > "$OUT/c10_softrdp_edits.log" || { cat "$OUT/c10_softrdp_edits.log"; fail "V1_C10 SoftRDP edits"; }
grep -q "V1_C10 SoftRDP edits: 18 applied (5 E1, 13 switch / counters)" "$OUT/c10_softrdp_edits.log" || fail "V1_C10 SoftRDP: not the 18 counted edits"
python3 -B "$V10N/tools/c10_softrdp_edits.py" --prove "$SRS9/core" "$SRS/core" > "$OUT/c10_softrdp_insert_only.txt" || { cat "$OUT/c10_softrdp_insert_only.txt"; fail "V1_C10 SoftRDP: not insert-only"; }
grep -q "8 file(s), 18 insertion(s): PASS" "$OUT/c10_softrdp_insert_only.txt" || fail "V1_C10 SoftRDP: the proof does not cover the 8 files / 18 insertions"
cp -a "$S/sr" "$S/srf"; SRSF="$S/srf/softrdp/src"
python3 -B "$R2F/tools/r2f_edits.py" --sr-core "$SRSF/core" > "$OUT/r2f_softrdp_edits.log" || { cat "$OUT/r2f_softrdp_edits.log"; fail "R2F SoftRDP edits"; }
grep -q "R2F SoftRDP edits: 13 applied" "$OUT/r2f_softrdp_edits.log" || fail "R2F SoftRDP: not the 13 counted edits"
python3 -B "$R2F/tools/r2f_edits.py" --prove-sr "$SRS/core" "$SRSF/core" > "$OUT/r2f_softrdp_insert_only.txt" || { cat "$OUT/r2f_softrdp_insert_only.txt"; fail "R2F SoftRDP: not insert-only (vs V1_C10)"; }
echo "S  SoftRDP 8444c312 + RS-1 + V1_C10's 18 insertions (as V1_C10 / R1 / R2); R2F's (FDX's): + 13 insertions, proof vs V1_C10: $(tail -n 1 "$OUT/r2f_softrdp_insert_only.txt")"
# ---- C ---- (as V1_C10 / R1 / R2)
ST2="$S/stageB_o2"; cp -a "$ST" "$ST2"
CPU_REST="-DNDEBUG -fpie -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-stack-protector -fcf-protection=none -mno-red-zone -fomit-frame-pointer -fvisibility=hidden -fno-strict-aliasing -mssse3 -std=gnu17 -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -DLUAPORT_N64 -DARCH_MIN_SSE2 -DN64_AL_MAX_WORKERS=4"
( cd "$ST" && make -k -j8 platform=unix fpic=-fpie HAVE_OPENGL=0 HAVE_RICE=0 HAVE_PARALLEL=0 HAVE_PARALLEL_RSP=0 WITH_DYNAREC= \
    HAVE_THR_AL=1 CPUOPTS="-Os $CPU_REST -I$ST/luaport_gen" ) > "$OUT/build_core.log" 2>&1 || true
( cd "$ST2" && make -k -j8 platform=unix fpic=-fpie HAVE_OPENGL=0 HAVE_RICE=0 HAVE_PARALLEL=0 HAVE_PARALLEL_RSP=0 WITH_DYNAREC= \
    HAVE_THR_AL=1 CPUOPTS="-O2 $CPU_REST -I$ST2/luaport_gen" ) > "$OUT/build_core_o2.log" 2>&1 || true
( cd "$ST" && find . -name '*.o' | LC_ALL=C sort ) > "$S/objs.txt"
NOBJ=$(grep -c . "$S/objs.txt"); [ "$NOBJ" -ge 140 ] || fail "core objects: $NOBJ"
if grep -q "video-angrylion" "$S/objs.txt"; then fail "a core object from the old renderer's directory"; fi
: > "$S/objs_mix.txt"; NHOT=0
while read -r o; do
  if [[ "$o" =~ $HOT_RE ]]; then [ -f "$ST2/$o" ] || fail "no -O2 object $o"; echo "$ST2/$o" >> "$S/objs_mix.txt"; NHOT=$((NHOT + 1))
  else echo "$ST/$o" >> "$S/objs_mix.txt"; fi
done < "$S/objs.txt"
CL="$S/libpn64_sr.a"; xargs ar rcs "$CL" < "$S/objs_mix.txt"
echo "C  core: $NOBJ objects -> libpn64_sr.a ($NHOT hot at -O2); none from the old renderer's directory"
# ---- E ---- the adapter: V1_C6's stage; V1_C10's edits (B10); R1's (BR1); R2's (BR2); R2F's (BR2F); R2F's + FDX's (the image)
python3 -B "$T5/tools/stage_direct_sr.py" --src "$M3/n64_direct" --glue "$T5/softrdp_glue" --out "$S/n64_direct_c6" > "$OUT/stage_direct.log" || { cat "$OUT/stage_direct.log"; fail "adapter stage"; }
python3 -B "$V7/tools/d1_patch.py" --runtime "$S/d1rt" > "$OUT/d1_patch.log" || { cat "$OUT/d1_patch.log"; fail "D1 runtime stage"; }
for v in c10 r1 r2 r2f; do cp -a "$S/n64_direct_c6" "$S/n64_direct_$v"; done; cp -a "$S/n64_direct_c6" "$S/n64_direct"
python3 -B "$V10N/tools/c10_n64_edits.py" --stage "$S/n64_direct_c10" --console > "$OUT/c10_n64_edits.log" || { cat "$OUT/c10_n64_edits.log"; fail "B10: V1_C10's adapter edits"; }
grep -q "V1_C10 N64 edits: 5 applied" "$OUT/c10_n64_edits.log" || fail "B10: not V1_C10's 5 counted edits"
python3 -B "$R1/tools/r1_n64_edits.py" --stage "$S/n64_direct_r1" --console > "$OUT/r1_n64_edits.log" || { cat "$OUT/r1_n64_edits.log"; fail "BR1: R1's adapter edits"; }
grep -q "R1 N64 edits: 27 applied" "$OUT/r1_n64_edits.log" || fail "BR1: not R1's 27 counted adapter insertions"
python3 -B "$R2D/tools/r2_n64_edits.py" --stage "$S/n64_direct_r2" --console > "$OUT/r2_n64_edits.log" || { cat "$OUT/r2_n64_edits.log"; fail "BR2: R2's adapter edits"; }
python3 -B "$R2F/tools/r2f_edits.py" --stage "$S/n64_direct_r2f" --console > "$OUT/r2f_n64_edits.log" || { cat "$OUT/r2f_n64_edits.log"; fail "BR2F: R2F's adapter edits"; }
python3 -B "$X/tools/fdx_edits.py" --stage "$S/n64_direct" --console > "$OUT/fdx_n64_edits.log" || { cat "$OUT/fdx_n64_edits.log"; fail "FDX adapter edits"; }
for lg in r2_n64_edits r2f_n64_edits fdx_n64_edits; do
  grep -q "V1_C9 N64 edits: 20 applied" "$OUT/$lg.log" || fail "$lg: not V1_C9's 20 counted edits"
  grep -q "V1_C10 N64 edits: 5 applied" "$OUT/$lg.log" || fail "$lg: not V1_C10's 5 counted edits"
  grep -q "R1 N64 edits: 27 applied" "$OUT/$lg.log" || fail "$lg: not R1's 27 counted adapter insertions"
  grep -q "R2 N64 edits: 17 applied" "$OUT/$lg.log" || fail "$lg: not R2's 17 counted insertions"; done
for lg in r2f_n64_edits fdx_n64_edits; do grep -q "R2F N64 edits: 29 applied" "$OUT/$lg.log" || fail "$lg: not R2F's 29 counted edits"; done
grep -q "FDX N64 edits: 7 applied" "$OUT/fdx_n64_edits.log" || fail "FDX: not the 7 counted edits"
python3 -B "$X/tools/fdx_edits.py" --prove-r2f "$S/n64_direct_r2f" "$S/n64_direct" > "$OUT/fdx_marked_r2f.txt" || { cat "$OUT/fdx_marked_r2f.txt"; fail "FDX adapter: not R2F's + the marked edits"; }
python3 -B "$R2F/tools/r2f_edits.py" --prove-r2 "$S/n64_direct_r2" "$S/n64_direct_r2f" > "$OUT/r2f_insert_only_r2.txt" || { cat "$OUT/r2f_insert_only_r2.txt"; fail "R2F adapter: not R2's + the marked edits"; }
python3 -B "$R2D/tools/r2_n64_edits.py" --prove-r1 "$S/n64_direct_r1" "$S/n64_direct_r2" > "$OUT/r2_insert_only_r1.txt" || { cat "$OUT/r2_insert_only_r1.txt"; fail "R2 adapter: not insert-only (vs R1)"; }
grep -q "17 R2 insertion(s): PASS" "$OUT/r2_insert_only_r1.txt" || fail "R2 adapter: the R1 proof does not cover 17 insertions"
python3 -B "$R1/tools/r1_n64_edits.py" --prove "$S/n64_direct_c6" "$S/n64_direct_r1" > "$OUT/r1_insert_only_c6.txt" || { cat "$OUT/r1_insert_only_c6.txt"; fail "R1 adapter: not insert-only (vs V1_C6)"; }
python3 -B "$R1/tools/r1_n64_edits.py" --prove-c10 "$S/n64_direct_c10" "$S/n64_direct_r1" > "$OUT/r1_insert_only_c10.txt" || { cat "$OUT/r1_insert_only_c10.txt"; fail "R1 adapter: not insert-only (vs V1_C10)"; }
for f in $(cd "$S/n64_direct_r2" && ls); do
  case "$f" in n64_softrdp.c|sr_threads_luaport.c) ;; *) cmp -s "$S/n64_direct_r2/$f" "$S/n64_direct_r2f/$f" || fail "R2F adapter: $f is not R2's";; esac; done
for f in $(cd "$S/n64_direct_r2f" && ls); do
  [ "$f" = n64_softrdp.c ] || cmp -s "$S/n64_direct_r2f/$f" "$S/n64_direct/$f" || fail "FDX adapter: $f is not R2F's"; done
python3 -B "$R1/tools/r1_static_check.py" --src "$S/n64_direct_r2" > "$OUT/r1_static_src.txt" || { cat "$OUT/r1_static_src.txt"; fail "R1 static check (R2's stage)"; }
python3 -B "$R2D/tools/r2_static_check.py" --src "$S/n64_direct_r2" > "$OUT/r2_static_src.txt" || { cat "$OUT/r2_static_src.txt"; fail "R2 static check (R2's stage)"; }
python3 -B "$R2F/tools/r2f_static_check.py" --src "$S/n64_direct" --sr "$SRSF/core" > "$OUT/r2f_static_src.txt" || { cat "$OUT/r2f_static_src.txt"; fail "R2F static check (FDX's sources)"; }
python3 -B "$X/tools/fdx_static_check.py" --src "$S/n64_direct" --ref "$S/n64_direct_r2f" > "$OUT/fdx_static_src.txt" || { cat "$OUT/fdx_static_src.txt"; fail "FDX static check (sources)"; }
echo "E  adapter: R2's edits unchanged (R2 stage: R1 static $(tail -n 1 "$OUT/r1_static_src.txt" | sed 's/R1 STATIC CHECK: //'), R2 static $(tail -n 1 "$OUT/r2_static_src.txt" | sed 's/R2 STATIC CHECK: //')); R2F (BR2F) proof vs R2: $(tail -n 1 "$OUT/r2f_insert_only_r2.txt"); FDX: n64_softrdp.c (7), every other file R2F's; proof vs R2F: $(tail -n 1 "$OUT/fdx_marked_r2f.txt"); R2F static on FDX: $(tail -n 1 "$OUT/r2f_static_src.txt" | sed 's/R2F STATIC CHECK: //'); FDX static: $(tail -n 1 "$OUT/fdx_static_src.txt" | sed 's/FDX STATIC CHECK: //')"
lnk() {   # $1 = adapter dir, $2 = build dir, $3 = log, $4 = SoftRDP stage, $5 = render lanes, [$6 = one extra define]
  ( make -C "$1" CC="gcc -MD${6:+ $6}" WS="$ROOT" BUILD="$2" CORELIB="$CL" STAGE="$ST" SRSTAGE="$4" SROPT="$SROPT" N64_M3_DEFAULT=1 N64_RDP_LANES="$5" \
      D1AUDIO="$S/d1rt/audio.c" LDS="$LDS" ) > "$3" 2>&1 \
    || { grep -E "undefined reference|error|multiple definition" "$3" | sed 's/.*undefined reference to/  undefined:/' | sort -u | head -40; fail "link ($2)"; }
}
B10="$S/build_c10"; BR1="$S/build_r1"; BR2="$S/build_r2"; BR2F="$S/build_r2f"; B="$S/build"
lnk "$S/n64_direct_c10" "$B10" "$OUT/build_link_c10.log" "$SRS" 3
lnk "$S/n64_direct_r1" "$BR1" "$OUT/build_link_r1.log" "$SRS" 3
lnk "$S/n64_direct_r2" "$BR2" "$OUT/build_link_r2.log" "$SRS" 3
# BR2F exactly as R2F's build made it: linked, then n64_softrdp.o relinked with R2F_LMA_PAD 1 (R2F's pick)
lnk "$S/n64_direct_r2f" "$BR2F" "$OUT/build_link_r2f.log" "$SRSF" 4
rm -f "$BR2F/n64_softrdp.o" "$BR2F/n64_direct.elf" "$BR2F/n64_direct.bin"
lnk "$S/n64_direct_r2f" "$BR2F" "$OUT/build_link_r2f_pad1.log" "$SRSF" 4 "-DR2F_LMA_PAD=1"
lnk "$S/n64_direct" "$B" "$OUT/build_link.log" "$SRSF" 4
# The sealed Phase 0 check wants the data segment's size = __bss_end - __data_start, which ld meets only when __data_load +
# .data is a multiple of .bss's alignment (32): ld sizes the segment from load addresses. R1 / R2 met it by chance. R2F
# (FDX inherits it) meets it by giving its phase-name table 0-3 spare entries (R2F_LMA_PAD; each adds one relocation, moving __data_load by
# 16 or 32 B; only n64_softrdp.o is rebuilt).
PAD=0
while ! python3 -B "$P0/tools/p0_image_check.py" "$B/n64_direct.elf" "$B/n64_direct.bin" --tag fdx > "$S/p0_pad$PAD.txt"; do
  [ "$(grep -c "FAIL" "$S/p0_pad$PAD.txt")" = 2 ] && grep -q "fdx: FAIL data PT_LOAD: vaddr 0xc0000 flags 6" "$S/p0_pad$PAD.txt" \
    || { cat "$S/p0_pad$PAD.txt"; fail "the Phase 0 image check fails for a reason other than the data segment's layout parity"; }
  PAD=$((PAD + 1)); [ $PAD -le 3 ] || fail "the Phase 0 layout parity: no R2F_LMA_PAD 0-3 meets it"
  rm -f "$B/n64_softrdp.o" "$B/n64_direct.elf" "$B/n64_direct.bin"
  lnk "$S/n64_direct" "$B" "$OUT/build_link_pad$PAD.log" "$SRSF" 4 "-DR2F_LMA_PAD=$PAD"
done
echo "B  FDX image linked with N64_RDP_LANES 4 and R2F_LMA_PAD $PAD (the Phase 0 layout parity); BR2F with 1 (R2F's)"
WRE="n64_aq\.[ch]|sr_threads_luaport\.c|main\.c|n64_softrdp\.c|n64_vsched\.c|n64_r1\.h|n64_r2\.h|d1rt/audio\.c|luaport_d1_meter\.h|sr_dispatch\.c|core/kernel\.c|core/raster\.c|stage_back\.h|sr_tls\.h|sr_defs\.h"
if cat "$OUT"/build_link.log "$OUT"/build_link_pad*.log 2>/dev/null | grep -E "warning:" | grep -E "$WRE" | grep -q .; then
  cat "$OUT"/build_link.log "$OUT"/build_link_pad*.log 2>/dev/null | grep -E "warning:" | grep -E "$WRE" | head; fail "a compiler warning in a V1_C9 / V1_C10 / R1 / R2 / R2F file"; fi
# ---- X ---- B10 = V1_C10's image; BR1 = R1's; BR2 = R2's; BR2F = R2F's; the FDX image vs BR2F (and vs BR2)
cmp -s "$B10/n64_direct.bin" "$V10N/out/n64_direct_sr.bin" || fail "X: B10 (V1_C10's sources, linked here) is not V1_C10's image dc722fe5"
cmp -s "$BR1/n64_direct.bin" "$R1/out/n64/n64_direct_sr.bin" || fail "X: BR1 (R1's sources, linked here) is not R1's image 0757a2bb"
cmp -s "$BR2/n64_direct.bin" "$R2D/out/n64/n64_direct_sr.bin" || fail "X: BR2 (R2's sources, linked here) is not R2's image 32059411"
cmp -s "$BR2F/n64_direct.bin" "$R2F/out/n64/n64_direct_sr.bin" || fail "X: BR2F (R2F's sources, linked here) is not R2F's image afd64313"
echo "X  B10 = V1_C10's image dc722fe5, BR1 = R1's 0757a2bb, BR2 = R2's 32059411 and BR2F = R2F's afd64313, byte for byte (linked here from their sources)"
python3 -B "$R2F/tools/r2f_static_check.py" --obj "$B" --ref "$BR2" > "$OUT/r2f_static_obj.txt" || { cat "$OUT/r2f_static_obj.txt"; fail "R2F static check (objects vs R2)"; }
echo "X  the FDX image vs BR2 (R2F's rule): $(grep "adapter objects differing" "$OUT/r2f_static_obj.txt" | sed 's/^ *ok *//'); $(grep "SoftRDP objects differing" "$OUT/r2f_static_obj.txt" | sed 's/^ *ok *//' | cut -d'(' -f1)"
python3 -B "$X/tools/fdx_static_check.py" --obj "$B" --objref "$BR2F" > "$OUT/fdx_static_obj.txt" || { cat "$OUT/fdx_static_obj.txt"; fail "FDX static check (objects vs R2F)"; }
echo "X  the FDX image vs BR2F: $(grep "objects differing from R2F" "$OUT/fdx_static_obj.txt" | sed 's/^ *ok *//')"
# ---- L ---- (V1_C10's / R1's / R2's link checks + R2F's)
E="$B/n64_direct.elf"; NMO="$(nm "$E")"
make -C "$S/n64_direct" WS="$ROOT" BUILD="$B" CORELIB="$CL" STAGE="$ST" SRSTAGE="$SRSF" SROPT="$SROPT" LDS="$LDS" N64_RDP_LANES=4 "$B/sr2_blend_divider.o" >> "$OUT/build_link.log" 2>&1 || fail "the 2x blender table object"
for s in 1 2; do objcopy -O binary --only-section='.rodata*' "$B/sr${s}_blend_divider.o" "$S/bd$s.bin"; done
cmp -s "$S/bd1.bin" "$S/bd2.bin" && [ "$(stat -c %s "$S/bd1.bin")" = 32768 ] || fail "the 1x and 2x blender tables differ"
[ "$(awk '$3=="stage_blend_divider_table_s1"{print $1}' <<< "$NMO")" = "$(awk '$3=="stage_blend_divider_table_s2"{print $1}' <<< "$NMO")" ] || fail "the 2x blender table name is not the 1x table"
sym() { awk -v s="$1" '$3==s{print $1}' <<< "$NMO"; }
DS=$((0x$(sym __data_start))); DL=$((0x$(sym __data_load))); DE=$((0x$(sym __data_end))); BS=$((0x$(sym __bss_start))); BE=$((0x$(sym __bss_end))); BIN=$(stat -c %s "$B/n64_direct.bin")
[ -z "$(nm -u "$E")" ] || fail "undefined symbols: $(nm -u "$E" | xargs)"
NR=$(readelf -rW "$E" | grep -c R_X86_64_ || true); NRR=$(readelf -rW "$E" | grep -c R_X86_64_RELATIVE || true)
[ "$NR" = "$NRR" ] || fail "non-RELATIVE relocations ($NR vs $NRR)"
[ $DS = $((0xC0000)) ] || fail "data region at $(printf 0x%X $DS): not 0xC0000 (the Phase 0 linker script pins it)"
[ $((DL + DE - DS)) = $BIN ] || fail "image is not code + .data image"
[ $BIN -le $DS ] || fail ".data image reaches the RW region"
if readelf -lW "$E" | grep -q " TLS "; then fail "a TLS segment (the console runtime has no TLS)"; fi
if readelf -SW "$E" | grep -qE "\.tbss|\.tdata"; then fail "thread-local sections"; fi
for s in _start n64g_load_mem n64_blit n64_audio_push n64s_persist n64_dmem_init psx_raw_inflate n64_ini_text run_cached_interpreter n64h_init rt_bump_malloc \
         n64t_init n64p_get_stats n64prof_leave __wrap_cxd4DoRspCycles __wrap_angrylionProcessRDPList __wrap_angrylionUpdateScreen n64p_shutdown n64aq_start \
         n64aq_push n64aq_stop n64v_start n64v_present n64v_console_init n64t_stack_alloc n64_audio_set_sink n64g_set_upscaling n64_blit_set_intscale \
         sr_create sr_process_rdp_list sr_update_screen sr_field_output_compose sr_tls_slot sr_async_create sr_threads_run sr_vi_threads_run \
         sr_render_inline n64sr_set_render_inline n64aq_n2_window n64sr_perf_window sr_perf_set_mask sr_perf_get_mask sr_perf_counts sr_perf_note \
         primitive_set_perf_mask_s1 primitive_set_perf_mask_s2 n64sr_r1_window n64sr_r1_place n64sr_r1_init n64sr_r1_snapshot n64sr_r1_reset n64t_set_affinity \
         n64v_r2_set n64v_r2_release n64v_r2_stop n64v_r2_get_stats n64t_set_priority_h n64t_get_priority n64sr_r2f_lanes4 n64sr_r2f_get; do
  grep -q " $s$" <<< "$NMO" || fail "$s is not linked"; done
for s in hle_execute alist_process_audio rdp_emit_hle_init InterpretOpcode dd_ipl_hle_font_data sthread_create retro_eventcount_init \
         parallel_bump_generation cpu_features_get_core_amount_physical n64video_init n64video_process_list rdp_sync_full vdac_write \
         angrylion_share_hidden n64p_m3_sr_begin n64p_m3_sr_place n64p_m3_sr_held n64p_m3_sr_report n64sr_prio_min c10v_check \
         n64sr_r1_try_mask n64sr_r1_vi_thread r1pc_config r1pc_counts vs_submit vs_status r2f_x_verify r2f_x_verify_counts r2f_x_check; do
  if grep -q " $s$" <<< "$NMO"; then fail "must not be linked: $s"; fi; done
for s in malloc free calloc realloc posix_memalign; do
  grep -A1 -E "^ \.text\.$s\b" "$B/n64_direct.map" | grep -q "n64_heap\.o" || fail "$s does not come from n64_heap.o"; done
if awk '/Linker script and memory map/,0' "$B/n64_direct.map" | grep -q "video-angrylion\|parallel_al\.o\|rthreads\.o\|retro_eventcount\.o\|n64video\|interface\.o"; then
  fail "an object of the old renderer (or its thread library) is in the link"; fi
cp -p "$E" "$OUT/n64_direct_sr.elf"; cp -p "$B/n64_direct.bin" "$OUT/n64_direct_sr.bin"; cp -p "$B/n64_direct.map" "$OUT/n64_direct_sr.map"; cp -p "$B/n64_blit.o" "$OUT/n64_blit.o"
python3 -B "$P0/tools/p0_image_check.py" "$OUT/n64_direct_sr.elf" "$OUT/n64_direct_sr.bin" --tag fdx > "$OUT/p0_image_check.txt" || { cat "$OUT/p0_image_check.txt"; fail "the Phase 0 image check"; }
python3 -B "$ROOT/experimental/zoom1/tools/fb_readback_guard.py" --elf "$OUT/n64_direct_sr.elf" --map "$OUT/n64_direct_sr.map" --obj "$OUT/n64_blit.o" \
  --unit n64_blit.o > "$OUT/fb_readback_guard.txt" 2>&1 || { cat "$OUT/fb_readback_guard.txt"; fail "framebuffer read-back guard"; }
python3 -B "$R1/tools/r1_static_check.py" --elf "$BR1/n64_direct.elf" --ref "$B10/n64_direct.elf" > "$OUT/r1_static_elf_br1.txt" || { cat "$OUT/r1_static_elf_br1.txt"; fail "R1 static check (R1's image, relinked here)"; }
ER2="$BR2F/n64_direct.elf"; NM2="$(nm "$ER2")"; s2() { awk -v s="$1" '$3==s{print $1}' <<< "$NM2"; }
DLR=$((0x$(s2 __data_load))); BINR=$(stat -c %s "$BR2F/n64_direct.bin"); BSR=$((0x$(s2 __bss_start))); BER=$((0x$(s2 __bss_end)))
DSR=$((0x$(s2 __data_start))); DER=$((0x$(s2 __data_end)))
echo "L  N64 FDX image: $BIN B (R2F $BINR: $(printf '%+d' $((BIN - BINR))) B); code+tables end $(printf 0x%X $DL) (R2F $(printf 0x%X $DLR): $(printf '%+d' $((DL - DLR))) B); .data $((DE - DS)) B ($(printf '%+d' $((DE - DS - DER + DSR))) B); .bss $((BE - BS)) B ($(printf '%+d' $((BE - BS - BER + BSR))) B)"
echo "   relocations $NR (all RELATIVE); undefined 0; no TLS; data region at $(printf 0x%X $DS); Phase 0 image check: $(tail -n 1 "$OUT/p0_image_check.txt")"
grep -o "[0-9]* B of code room left" "$OUT/p0_image_check.txt" | sed 's/^/   code room: /'
echo "   read-back guard: $(tail -n 1 "$OUT/fb_readback_guard.txt"); R2F static (objects vs R2): $(tail -n 1 "$OUT/r2f_static_obj.txt" | sed 's/R2F STATIC CHECK: //'); FDX static (objects vs R2F): $(tail -n 1 "$OUT/fdx_static_obj.txt" | sed 's/FDX STATIC CHECK: //')"
# ---- M ---- FDX's memory: static from the image (per object vs R2F); at run time as R2F's (lane 3's stack from the N64 heap)
{ echo "# FDX static memory in the console image vs R2F's (size per differing object; nm -S for R2F's own symbols)"
  nm -S --size-sort "$E" | python3 -c '
import re, sys
for l in sys.stdin:
    f = l.split()
    if len(f) == 4 and re.match(r"^(r2f|r2fc|r2f_l3|r2f_lanes4)(\.|$)", f[3]):
        print(f"{f[3]:<14} {f[2]:<3} {int(f[1], 16):6d} B")'
  for o in $(cd "$B" && for x in *.o; do [ -f "$BR2F/$x" ] && ! cmp -s "$x" "$BR2F/$x" && echo "$x"; done); do
    size "$B/$o" "$BR2F/$o" | awk -v o="$o" 'NR==2{t=$1;d=$2;b=$3} NR==3{printf "%-24s text %+6d B, data %+5d B, bss %+7d B (vs R2F)\n", o, t-$1, d-$2, b-$3}'; done
  echo "image $(printf '%+d' $((BIN - BINR))) B; code end $(printf '%+d' $((DL - DLR))) B; .bss $(printf '%+d' $((BE - BS - BER + BSR))) B vs R2F"
  echo "run time: as R2F (lane 3's 262144 B stack from the N64 heap from the pool's start; the present worker's from the first window); FDX allocates nothing"; } > "$OUT/memory_fdx.txt"
sed "s/^/   /" "$OUT/memory_fdx.txt"
if grep -qaF "SR RS-1" "$OUT/n64_direct_sr.bin"; then fail "X: the RS-1 statistics (PC harness only) are in the console image"; fi
if grep -qaF "C10 E1 VERIFY" "$OUT/n64_direct_sr.bin"; then fail "X: the E1 verifier (PC only) is in the console image"; fi
if grep -qaF "R2F X VERIFY" "$OUT/n64_direct_sr.bin"; then fail "X: the X2 verifier (PC only) is in the console image"; fi
if grep -qaF "R1PC" "$OUT/n64_direct_sr.bin"; then fail "X: the PC policy mock is in the console image"; fi
if grep -qaF "N64 HOST R2" "$OUT/n64_direct_sr.bin"; then fail "X: the PC harness text is in the console image"; fi
if grep -qaF "benchmark phases" "$OUT/n64_direct_sr.bin"; then fail "X: a benchmark-cycle text is in the FDX image (the cycle must be compiled out)"; fi
for t in "N64 SCHED: SoftRDP %s: V1_C6 placement (M3 not applied): priority %d" "N64 AUDIO N2: frames %u-%u: port gaps" "N64 AUDIO N2 SESSION:" \
         "AUDIO D1 %s: port submits" "N64 SR PERF: frames %u-%u: phase %s, mask %u (E1 %s), LOD spans %llu, E1 spans %llu" \
         "N64 R1: CPU policy: runtime CPUs 0x%llx" "N64 R1: frames %u-%u: placement %s%s" "N64 R1 LANES: frames" "N64 R1 SYNC: frames" "N64 R1 SESSION:" \
         "N64 R1: after frame %u: placement %s -> %s" "REFUSED (rc %d" "N64 R2: after frame %u: phase %s -- placement %s, display path %s%s" \
         "N64 R2 PHASE: frames %u-%u phase %s (display path %s)" "N64 R2 SESSION: phases A %u s" "N64 R2 DISPLAY: present worker started" \
         "N64 R2 DISPLAY: stopped" "N64 R2: placement refused" "N64 FDX: one fixed phase for the whole session, %s (no benchmark cycle)%s" \
         "N64 R2F: after frame %u: render lanes %u%s; lane 3 priority %d" "N64 R2F: frames %u-%u phase %s: render lanes %u; lane 3 %u us/f" \
         "N64 R2F SESSION: phases D %u s" "(until placement C: lane 3 joins right after it)" "(NOT the phase's: lane 3 not available here)"; do
  grep -qaF "$t" "$OUT/n64_direct_sr.bin" || fail "X: the record text '$t' is not in the image"; done
python3 -B "$V5/licensing/n64_public_closure.py" --map "$OUT/n64_direct_sr.map" --dep-root "$ST:$ST" --dep-root "$B:$S/n64_direct" \
  --roots "parallel-n64=$ST" "softrdp=$S/srf/softrdp" "adapter=$S/n64_direct" "runtime=$ROOT/native" "luapsx=$ROOT/experimental/psx_n64/vendor/luapsx" \
  "d1runtime=$S/d1rt" --out "$OUT/n64_public_closure.txt" > "$OUT/n64_public_closure.log" 2>&1 || { cat "$OUT/n64_public_closure.log"; fail "source closure"; }
sed "s/^/   /" "$OUT/n64_public_closure.log"
( cd "$OUT" && sha256sum n64_direct_sr.bin n64_direct_sr.elf )
echo "FDX N64 BUILD: PASS"
