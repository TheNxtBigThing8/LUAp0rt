#!/bin/bash
# LUAp0rt V1_C9 -- SNES console image: V1_C7's (V1_C4 release + SNES-A1 timing + D1 meter; hardware-tested 2026-12-01)
# + C9 (continuous sound resampling, tools/c9_snes_edits.py). V1_C8's N4 (Super FX hand-over timing) is NOT carried
# over: it gave no audible benefit on hardware and the crackle was in the samples. (Claude Opus 5.5, 2026-12-02.)
# WSL; PC only; no arguments; nothing is sent.
#   I   pins: V1_C4's release image 557e2463, V1_C4 main.c = make_main.py's output, the canonical pinned tree, platform,
#       V1_C7's SNES image ae143380
#   Z9  V1_C7's SNES image rebuilt from a staged copy of V1_C4's tree: = ae143380 byte for byte
#   C9  the same staged tree + C9's marked insertions in snes_audio.c / snes_audio.h (--prove: minus them = V1_C4's files):
#       - exactly snes_audio.o differs from Z9 (the core, main, runtime, platform, chips and every other adapter object are
#         byte-identical: emulation and pictures unchanged)
#       - the 8 SNES-A1 wraps still linked, each real call only through its wrapper; the A2 deferred submit only from
#         session_run; no N4 text or symbol; same data region, RW span not larger; within the 512 KiB JIT budget
#   -> out/snes_direct_v1c9.{bin,elf,map}; also out/snes_direct_v1c9_off.bin (SNES_C9_CONTINUOUS=0: must equal Z9's
#      snes_audio.o code path -- proves the #else branch is the old pull)
# Writes only experimental/v1_c9/snes/out and $HOME/luaport_exp/v1c9_snes.
set -euo pipefail
[ $# -eq 0 ] || { echo "refused: this driver takes no arguments"; exit 2; }
X="$(cd "$(dirname "$0")" && pwd)"; ROOT="$(cd "$X/../../.." && pwd)"; Z="$ROOT/experimental/zoom1"; PR="$ROOT/experimental/post_rc1"
V7="$ROOT/experimental/v1_c7"; C4S="$ROOT/experimental/v1_c4/snes"; OUT="$X/out"; mkdir -p "$OUT"; S="$HOME/luaport_exp/v1c9_snes"; rm -rf "$S"; mkdir -p "$S"
PLAT="$PR/gba_a2/platform.c"; T4="$C4S/tree/LUAp0rt_SNES_LakeSnes"; CANON="$ROOT/native/consumers/snes_lakesnes/LUAp0rt_SNES_LakeSnes"
fail() { echo "FAIL: $*"; exit 3; }
want() { [ "$(sha256sum "$1" | cut -c1-64)" = "$2" ] || fail "$1 is not the pinned file ($2)"; }
export PYTHONDONTWRITEBYTECODE=1
# ---- I ----
want "$C4S/out/snes_direct_v1c4_release.bin" 557e2463b21e9e3e71bcc25c5b2508b51e618a355c425bc9c86264e253102e48
want "$V7/snes/out/snes_direct_v1c7_d1.bin" ae143380a446e542f2b4cda85b35fb9cf1e14390d6ea46c91cc0d93eb509c974
[ "$(sha256sum "$PLAT" | cut -c1-8)" = 69311d55 ] || fail "I: gba_a2/platform.c is not 69311d55"
( cd "$CANON" && sha256sum -c --quiet "$C4S/out/canonical_tree.sha256" ) || fail "I: the canonical pinned tree changed"
python3 -B "$C4S/tools/make_main.py" "$PR/snes_a2/main.c" "$S/main.regen.c" > /dev/null
cmp -s "$S/main.regen.c" "$C4S/main.c" || fail "I: v1_c4/snes/main.c is not make_main.py's output"
echo "I  V1_C4 release SNES image 557e2463; V1_C7 SNES image ae143380; V1_C4 main.c = make_main.py's output; platform 69311d55; canonical tree"
mkdir -p "$S/t"; cp -a "$T4" "$S/t/"; TS="$S/t/LUAp0rt_SNES_LakeSnes"; cp -a "$T4" "$S/orig_tree"
A2="-DSNES_A2_DEFER=1 -DGBA_A2_DEFER_FLIP=1"; REL="-DLUAPORT_SNES_SA1_ACTIVE -DLUAPORT_SNES_CHIPS_ACTIVE -DSNES_V1C4_CHIPS=1 -DSNES_V1C4_S4=1"
CORE_BASE="apu cart cpu dma dsp input ppu snes snes_other spc statehandler chip_detect"; REL_UNITS="$(cat "$C4S/chip_units_release.txt" | xargs)"
WRAPS="snes_core_run_frame snes_audio_pull snes_audio_drain plat_video_present snes_save_observe snes_core_battery_save plat_savedata_begin_write plat_savedata_end_write"
WR=""; for w in $WRAPS; do WR="$WR -Wl,--wrap=$w"; done
python3 -B "$V7/tools/d1_patch.py" --runtime "$S/d1rt" > "$S/d1_patch.log" || { cat "$S/d1_patch.log"; fail "the D1 runtime stage"; }
bs() { local n=$1 x=$2; shift 2; rm -rf "$S/$n"; make -s -C "$Z/snes_direct" BUILD="$S/$n" SPLASH_HELD=1 ZOOM1=1 SRC="$C4S/main.c" G3A_SRC="$PLAT" PIN="$TS" \
        CORE_SRCS="$CORE_BASE $REL_UNITS" CC="gcc $A2 $REL -DSNES_A1_DIAG=1$WR $x" AUDIO_SRC="$S/d1rt/audio.c" "$@" > "$S/$n.log" 2>&1 || { tail -25 "$S/$n.log"; fail "build $n"; }; }
callers() { objdump -d --no-show-raw-insn "$1" | awk -v t="<$2>" '/^[0-9a-f]+ <.*>:$/{f=$2} ($0 ~ /\t(call|jmp)/ && index($0, t)) {print f}' | sort | uniq -c | xargs; }
# ---- Z9 ----
bs z ""
cmp -s "$S/z/snes_direct.bin" "$V7/snes/out/snes_direct_v1c7_d1.bin" || fail "Z9: V1_C7's SNES image does not rebuild here"
echo "Z9 V1_C7's SNES image (A1 + D1 over V1_C4's release) rebuilt from the staged tree: ae143380 byte for byte"
# ---- C9 ----
python3 -B "$X/tools/c9_snes_edits.py" --tree "$TS" > "$OUT/c9_edits.log" || { cat "$OUT/c9_edits.log"; fail "C9: the edits"; }
grep -q "V1_C9 C9 edits: 5 applied" "$OUT/c9_edits.log" || { cat "$OUT/c9_edits.log"; fail "C9: not the 5 counted insertions"; }
python3 -B "$X/tools/c9_snes_edits.py" --prove "$S/orig_tree" "$TS" > "$OUT/c9_insert_only.txt" || { cat "$OUT/c9_insert_only.txt"; fail "C9: not insert-only"; }
bs off "-DSNES_C9_CONTINUOUS=0"
DOFF=$(cd "$S/off" && for o in $(find . -name '*.o' | sort); do cmp -s "$o" "$S/z/$o" || echo "${o#./}"; done | xargs)
[ -z "$DOFF" ] && cmp -s "$S/off/snes_direct.bin" "$S/z/snes_direct.bin" || fail "C9: with SNES_C9_CONTINUOUS=0 the image is not V1_C7's ('$DOFF'): the #else branch must be the old pull"
echo "C9 SNES_C9_CONTINUOUS=0 builds V1_C7's image byte for byte: the old pull is kept verbatim in the #else branch"
bs n ""
if grep -E "warning:" "$S/n.log" | grep -q "snes_audio"; then grep -E "warning:" "$S/n.log" | grep "snes_audio" | head; fail "C9: a compiler warning in snes_audio.c"; fi
EL="$S/n/snes_direct.elf"; BIN="$S/n/snes_direct.bin"; ELZ="$S/z/snes_direct.elf"
[ -z "$(nm -u "$EL")" ] || fail "C9: undefined symbols: $(nm -u "$EL" | xargs)"
DO=$(cd "$S/n" && for o in $(find . -name '*.o' | sort); do if [ ! -f "$S/z/$o" ]; then echo "+${o#./}"; elif ! cmp -s "$o" "$S/z/$o"; then echo "${o#./}"; fi; done | xargs)
[ "$(sed 's#[^ ]*/##g' <<< "$DO")" = "snes_audio.o" ] || fail "C9: objects that differ from Z9: '$DO' (want snes_audio.o only)"
NMO="$(nm "$EL")"
for w in $WRAPS; do
  grep -q " __wrap_$w$" <<< "$NMO" || fail "C9: __wrap_$w is not linked"
  CR=$(callers "$EL" "$w"); grep -q "<__wrap_$w>:" <<< "$CR" || fail "C9: the real $w is not called by its wrapper ('$CR')"
  [ "$(sed 's/[0-9]* <__wrap_[a-z_]*>://' <<< "$CR" | xargs)" = "" ] || fail "C9: $w is called outside its wrapper ('$CR')"
done
CS=$(callers "$EL" plat_video_submit_deferred); [ "$CS" = "1 <session_run>:" ] || fail "C9: callers of the deferred submit: '$CS'"
for t in "SNES A1: diagnostics ON" "AUDIO D1 %s: port submits" "AUDIO D1: port deadline meter ON" "FBNeo/ares core" \
         "SNES C9: continuous sound resampling ON" "SNES C9: 600 frames: sound-chip samples in"; do
  grep -qaF "$t" "$BIN" || fail "C9: the text '$t' is not in the image"; done
if grep -qaF "SNES N4" "$BIN" || grep -q "snes_runFrameLines\|snes_audio_n4" <<< "$NMO"; then fail "C9: an N4 text or symbol is in the image"; fi
! grep -qE " (S9x[A-Za-z0-9_]*|FxReset|FxEmulate|C4GetMemPointer|DSP1_[A-Za-z0-9_]*)$" <<< "$NMO" || fail "C9: snes9x2010 symbols are linked"
sy() { awk -v s="$1" '$3==s{print $1}' <<< "$2"; }
NMZ="$(nm "$ELZ")"
DS=$((0x$(sy __data_start "$NMO"))); DL=$((0x$(sy __data_load "$NMO"))); BE=$((0x$(sy __bss_end "$NMO"))); SZ=$(stat -c %s "$BIN")
DSZ=$((0x$(sy __data_start "$NMZ"))); BEZ=$((0x$(sy __bss_end "$NMZ")))
[ $DS = $(( ((DL + 0xFFFF) & ~0xFFFF) + 0x10000 )) ] && [ $SZ -le $DS ] && [ $SZ -le 524288 ] || fail "C9: layout / JIT budget"
[ $DS = $DSZ ] || fail "C9: the data region moved"
SPAN=$(( (BE - DS + 0x3FFF) & ~0x3FFF )); SPANZ=$(( (BEZ - DSZ + 0x3FFF) & ~0x3FFF ))
[ $SPAN -le $SPANZ ] || fail "C9: the RW span grew ($(printf 0x%X $SPAN) vs $(printf 0x%X $SPANZ))"   # smaller is safe: the linker drops the unused old pull buffer
for e in bin elf map; do cp -p "$S/n/snes_direct.$e" "$OUT/snes_direct_v1c9.$e"; done; cp -p "$S/n.log" "$OUT/build_n.log"
printf "C9 + continuous resampling: only '%s' differs from Z9; %u B (%+d), code end 0x%X (%u B below 0x%X), data 0x%X (unchanged), rw_span 0x%X (V1_C7 0x%X: not larger)\n" \
  "$DO" $SZ $((SZ - $(stat -c %s "$S/z/snes_direct.bin"))) $DL $(( ((DS - 0x10000) & ~0xFFFF) - DL )) $(( (DS - 0x10000) & ~0xFFFF )) $DS $SPAN $SPANZ
echo "   insert-only: $(tail -n 1 "$OUT/c9_insert_only.txt" | sed 's/^V1_C9 C9 INSERT-ONLY PROOF: //'); 8 wraps, each real call only through its wrapper; deferred submit by [$CS]; no N4"
( cd "$OUT" && sha256sum snes_direct_v1c9.bin snes_direct_v1c9.elf )
echo "V1_C9 SNES BUILD: PASS"
