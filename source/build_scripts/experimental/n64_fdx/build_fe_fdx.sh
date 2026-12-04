#!/bin/bash
# LUAp0rt FDX F2 -- FRONTEND IMAGE = V1_C7's (FE4 + S1 + S4 + D1; ceac9c66, the frontend of V1_C10 and R1) + F2, the mixer
# thread at a fixed priority 600 (tools/f2_patch.py), and nothing else (Claude Opus 5.5, 2026-12-04). Derived from R2's
# sealed n64_r2dc/build_fe_r2.sh (its I / R7 steps verbatim). WSL; PC only; no arguments; nothing is sent.
#   I   pins: the FE3 and FE4 milestones verify; the five FE4 overlay files; V1_C7's frontend ceac9c66 / feee8a9f
#   R7  FE4 + S1 + S4 + D1, V1_C7's flags -> image and ELF = V1_C7's ceac9c66 / feee8a9f byte for byte (the rollback)
#   RF1 the same + R2's F1 (n64_r2dc/tools/f1_patch.py, sealed) -> image and ELF = R2's / R2F's frontend c6bae779 byte for
#       byte (the frontend R2F's hardware session ran)
#   F2  V1_C7's + F2: exactly audio_mix.o changes; no undefined symbol; memcmp = V1_C7's (the shell's pristine verifier);
#       no new compiler warning; __data_start 0x60000, code end below 0x50000; the RW span (16 KiB pages) unchanged; the
#       F2 texts are in the image, F1's are not                         -> out/fe/guirev2.LUAP0RT_FDXFE.*
# Writes only experimental/n64_fdx/out/fe and $HOME/luaport_exp/fdx_fe_stage.
set -euo pipefail
[ $# -eq 0 ] || { echo "refused: this driver takes no arguments"; exit 2; }
X="$(cd "$(dirname "$0")" && pwd)"; ROOT="$(cd "$X/../.." && pwd)"; V7="$ROOT/experimental/v1_c7"; NF="$ROOT/experimental/n64_frontend"; PR="$ROOT/experimental/post_rc1"
FV="$ROOT/experimental/fable_v1"; FE3M="$FV/milestones/FE3"; FE4M="$ROOT/experimental/fe4/milestones/FE4"; C4="$ROOT/experimental/v1_c4/frontend"
OUT="$X/out/fe"; mkdir -p "$OUT"; OV1="$C4/overlay/native/apps/guirev2"; OV4="$C4/overlay_s4/native/apps/guirev2"
OVF4="$FE4M/overlay/native/apps/guirev2"; C7FE="$V7/frontend/out/guirev2.LUAP0RT_V1_C7FE"
RT_SRC=$RESEARCH/LUAp0rtRuntimePOC
SHIM="$HOME/.luaport_rtshim"; [ -L "$SHIM/LUAp0rtRuntimePOC" ] || { echo "refused: the runtime shim link is missing"; exit 2; }
ST="$HOME/luaport_exp/fdx_fe_stage"; K="$ST/keep"; R2D="$ROOT/experimental/n64_r2dc"; R2FE="$R2D/out/fe/guirev2.LUAP0RT_R2FE"
fail() { echo "FAIL: $*"; exit 3; }
want() { [ "$(sha256sum "$1" | cut -c1-${#2})" = "$2" ] || fail "$1 is not the pinned file ($2)"; }
export PYTHONDONTWRITEBYTECODE=1
# ---- I ----
( cd "$FE3M" && sha256sum -c --quiet milestone.sha256 ) || fail "I: the FE3 milestone does not verify"
( cd "$FE4M" && sha256sum -c --quiet milestone.sha256 ) || fail "I: the FE4 milestone does not verify"
want "$FE4M/milestone.sha256" 5c6dd364
want "$OVF4/main.c" c66cf4bb35af9f033e663403f400ec32402ffbdabe0f62557c8bf22abbb8cf7d
want "$OVF4/fe_ui_draw.inc" 2609ed0975384596b9ee6b1bb586367dca4828bd44e826a00d6986dd3a966cf7
want "$OVF4/flow3d.c" 3250cb2cbe0b4fa4fd9399becf02dd2605821fc67ee49033650d7e8d3503c4ea
want "$OVF4/assets.c" 56aef1d9632ffcbf0d5bae41e01c77a4be9cf887fd3a487062cb90082f4198fd
want "$OVF4/audio_mix.h" 8128744ec74c1e03b831ab7e2a9f76e08f00d43901a0a6a4b292d45653b0d058
[ "$(ls "$OVF4" | xargs)" = "assets.c audio_mix.h fe_ui_draw.inc flow3d.c main.c" ] || fail "I: the FE4 overlay folder is not the five sealed files"
want "$C7FE.bin" ceac9c66fe950941218269eae47784d1de0ca299941deedc817ec5053dc83f01
want "$C7FE.elf" feee8a9f0096bfb0f576698d63355ca0c878a595e5018dafa37dd4205c15a406
want "$ROOT/native/runtime_patch/audio.c" 0e21b169585fb2058b592a51a060e27a0361f9ddf79b83923ce5216d9da89b5a
want "$ROOT/native/runtime_patch/audio_mix.c" cc179461cbd0d971bf785115c56d6eda8521f9dd5987f0616f99ec3bc9ca10c8
echo "I  pins: FE3 and FE4 (5c6dd364) milestones verify; FE4 overlay = its five sealed files; V1_C7 frontend ceac9c66; runtime audio.c 0e21b169, audio_mix.c cc179461"
rm -rf "${ST:?}"; mkdir -p "$K"
compose() {   # build_fe_v1c7.sh's compose (= build_fe_v1c6.sh's), verbatim
  rm -rf "$ST/native" "$ST/build"; mkdir -p "$ST/native/apps/guirev2" "$ST/build"
  find "$ROOT/native/apps/guirev2" -maxdepth 1 -type f -exec cp -p {} "$ST/native/apps/guirev2/" \;
  cp -rp "$ROOT/native/include" "$ROOT/native/runtime_patch" "$ROOT/native/src" "$ST/native/"
  G2="$ST/native/apps/guirev2"; OVW="$NF/overlay/native/apps/guirev2"; OVP="$PR/overlay/native/apps/guirev2"
  cp -p "$OVW/main.c" "$OVW/Makefile" "$OVW/library.c" "$OVW/library.h" "$OVW/psx_save_mirror_adapter.c" "$OVW/psx_save_mirror_adapter.h" "$G2/"
  cp -p "$NF/backend/fe_gfx_settings.c" "$NF/backend/fe_gfx_settings.h" "$NF/backend/lpl_handoff.h" "$NF/backend/n64_settings.h" \
        "$NF/backend/n64_save_mirror_adapter.c" "$NF/backend/n64_save_mirror_adapter.h" "$G2/"
  cp -p "$NF/ui/fe_n64_card.h" "$NF/ui/fe_picker_scroll.c" "$NF/ui/fe_picker_scroll.h" "$NF/ui/fe_gfx_ui.c" "$NF/ui/fe_gfx_ui.h" "$NF/ui/fe_ui_draw.inc" "$G2/"
  cp -p "$OVP/main.c" "$OVP/Makefile" "$OVP/save_mirror_eligibility.c" "$OVP/fe_gfx_settings.c" "$OVP/fe_gfx_settings.h" "$G2/"
  for f in "$OVF4"/*; do cp -p "$f" "$G2/"; done
  for f in "$OV1"/* "$OV4"/*; do cp -p "$f" "$G2/"; done
  python3 -B "$C4/tools/patch_fe_s4.py" "$G2" > "$ST/s4_patch.log" 2>&1 || { cat "$ST/s4_patch.log"; fail "patch_fe_s4.py does not apply"; }
}
build() {   # $1 build dir, then extra make variables; build_fe_v1c7.sh's flags verbatim
  local d=$1; shift
  ( cd "$G2" && make -s BUILD="../../../build/$d" RT="$RT_SRC/LUAport_Reusable_Runtime_layer" EXTRA_INC="-I$SHIM/a/b/c/d -DGUIREV2_FABLE_V1=1 -DGUIREV2_FE4=1" UI_BUILD_TAG="LUAP0RT_V1_FE4" \
      USB_ROM_MOUNT=1 GBA_SAVE_INVENTORY=1 GBA_SAVE_SESSION_LIVE=1 GBA_SAVE_SESSION_PERSIST=1 GBA_SAVE_MIRROR_ELIGIBILITY=1 \
      GBA_SAVE_MIRROR_ROM_FNV_PROBE=1 REAL_MIRROR_WRITER=0 REAL_MIRROR_WRITER_AUTHORITY=0 REAL_MIRROR_WRITER_OPERATOR_ACK=0 \
      STRIP_INACTIVE_SELFTESTS=1 SPACE_R2=1 MIRROR_CORE=1 MIRROR_SNES=1 S1_FE_INVENTORY=1 LOADBAR=1 RESUME_ANY=1 UX2_LOADING_IDENTITY=1 \
      PS1_FRONTEND=1 MIRROR_PS1=1 N64_FRONTEND=1 G1_GBA_FIRST_SAVE=1 G2_SNES_GFX=1 V1C4_S4=1 "$@" all ) > "$ST/$d.log" 2>&1 || { tail -30 "$ST/$d.log"; fail "build $d"; }
  rm -rf "${K:?}/$d"; cp -rp "$ST/build/$d" "$K/$d"; cp -p "$ST/$d.log" "$K/$d.log"
}
sy() { nm "$1" | awk -v s="$2" '$3==s{print $1}'; }
memcmp_hash() {
  python3 - "$1" <<'PY'
import subprocess, sys, struct, hashlib
r = open(sys.argv[1], "rb").read()
for ln in subprocess.run(["nm", "-S", sys.argv[1]], capture_output=True, text=True).stdout.splitlines():
    f = ln.split()
    if len(f) == 4 and f[3] == "memcmp": a, n = int(f[0], 16), int(f[1], 16)
phoff, phn = struct.unpack_from("<Q", r, 0x20)[0], struct.unpack_from("<H", r, 0x38)[0]
for i in range(phn):
    t, fl, off, va, pa, fs, ms = struct.unpack_from("<IIQQQQQ", r, phoff + i * 56)
    if t == 1 and va <= a < va + fs: print(hashlib.sha256(r[off + a - va: off + a - va + n]).hexdigest())
PY
}
# ---- R7: V1_C7's frontend, rebuilt ----
compose
python3 -B "$V7/tools/d1_patch.py" --runtime "$ST/d1" --mixer "$ST/d1" --fe-main "$G2/main.c" > "$ST/d1_patch.log" || { cat "$ST/d1_patch.log"; fail "R7: the D1 edits"; }
grep -q "V1_C7 D1 edits: 8 applied" "$ST/d1_patch.log" || fail "R7: not the 8 counted D1 edits"
build c7 AUDIO_SRC="$ST/d1/audio.c" AMIX_SRC="$ST/d1/audio_mix.c"
cmp -s "$K/c7/guirev2.bin" "$C7FE.bin" && cmp -s "$K/c7/guirev2.elf" "$C7FE.elf" || fail "R7: FE4 + S1 + S4 + D1 does not rebuild V1_C7's frontend ceac9c66 (image + ELF)"
echo "R7 FE4 + S1 + S4 + D1, V1_C7's flags: image and ELF = V1_C7's frontend ceac9c66 / feee8a9f byte for byte (the rollback)"
# ---- RF1: + R2's F1 (sealed tool) = R2's / R2F's frontend c6bae779 ----
compose
rm -rf "$ST/f1"
python3 -B "$V7/tools/d1_patch.py" --runtime "$ST/f1" --mixer "$ST/f1" --fe-main "$G2/main.c" > "$ST/d1_patch_f1.log" || { cat "$ST/d1_patch_f1.log"; fail "RF1: the D1 edits"; }
grep -q "V1_C7 D1 edits: 8 applied" "$ST/d1_patch_f1.log" || fail "RF1: not the 8 counted D1 edits"
python3 -B "$R2D/tools/f1_patch.py" --mixer "$ST/f1/audio_mix.c" --fe-main "$G2/main.c" > "$ST/f1_patch.log" || { cat "$ST/f1_patch.log"; fail "RF1: the F1 edits"; }
grep -q "R2 F1 edits: 3 applied" "$ST/f1_patch.log" || fail "RF1: not the 3 counted F1 edits (mixer 2, main 1)"
build r2fe AUDIO_SRC="$ST/f1/audio.c" AMIX_SRC="$ST/f1/audio_mix.c"
want "$R2FE.bin" c6bae77960c3f59cc4786f251a35aaad9f376178bb5b438e40ac7b1d8960773e
cmp -s "$K/r2fe/guirev2.bin" "$R2FE.bin" && cmp -s "$K/r2fe/guirev2.elf" "$R2FE.elf" || fail "RF1: V1_C7 + F1 does not rebuild R2's frontend c6bae779 (image + ELF)"
echo "RF1 + R2's F1: image and ELF = R2's / R2F's frontend c6bae779 byte for byte (the frontend of R2F's hardware session)"
# ---- F2: V1_C7's + the mixer at a fixed 600 ----
compose
rm -rf "$ST/f2"
python3 -B "$V7/tools/d1_patch.py" --runtime "$ST/f2" --mixer "$ST/f2" --fe-main "$G2/main.c" > "$ST/d1_patch_f2.log" || { cat "$ST/d1_patch_f2.log"; fail "F2: the D1 edits"; }
grep -q "V1_C7 D1 edits: 8 applied" "$ST/d1_patch_f2.log" || fail "F2: not the 8 counted D1 edits"
python3 -B "$X/tools/f2_patch.py" --mixer "$ST/f2/audio_mix.c" > "$ST/f2_patch.log" || { cat "$ST/f2_patch.log"; fail "F2: the F2 edits"; }
grep -q "FDX F2 edits: 2 applied" "$ST/f2_patch.log" || fail "F2: not the 2 counted F2 edits (mixer only)"
cmp -s "$ST/f2/audio.c" "$ST/d1/audio.c" || fail "F2: the runtime audio.c differs from V1_C7's D1 copy"
build fdx AUDIO_SRC="$ST/f2/audio.c" AMIX_SRC="$ST/f2/audio_mix.c"
EL="$K/fdx/guirev2.elf"; BI="$K/fdx/guirev2.bin"; EA="$K/c7/guirev2.elf"
[ -z "$(nm -u "$EL" | sort -u)" ] || fail "F2: undefined symbols: $(nm -u "$EL" | sort -u | xargs)"
[ "$(memcmp_hash "$EL")" = "$(memcmp_hash "$EA")" ] || fail "F2: memcmp bytes differ from V1_C7's (the shell's pristine verifier)"
grep "warning:" "$K/c7.log" | sed -E 's/:[0-9]+:[0-9]+: /: /' | sort -u > "$ST/w0.txt" || true
grep "warning:" "$K/fdx.log" | sed -E 's/:[0-9]+:[0-9]+: /: /' | sort -u > "$ST/w1.txt" || true
NEWW=$(comm -13 "$ST/w0.txt" "$ST/w1.txt" | wc -l); [ "$NEWW" = 0 ] || { comm -13 "$ST/w0.txt" "$ST/w1.txt" | head; fail "F2: $NEWW new warnings"; }
DIFFOBJ=$(cd "$K" && for o in fdx/*.o; do b="c7/$(basename "$o")"; if [ ! -f "$b" ]; then echo "+$(basename "$o")"; elif ! cmp -s "$o" "$b"; then basename "$o"; fi; done | sort | xargs)
[ "$DIFFOBJ" = "audio_mix.o" ] || fail "F2: objects that changed vs V1_C7: '$DIFFOBJ' (want audio_mix.o)"
for t in "AUDIO F2: mixer priority %d (fixed; created %d; set rc 0x0, read back %d rc 0x0)" "AUDIO F2: mixer priority %d NOT taken" \
         "-- the mixer stays as created" "scePthreadSetprio" "scePthreadGetprio" \
         "AUDIO D1 %s: port submits" "AUDIO D1: %s thread priority" "FRONTEND" "COMING SOON" "S4 FIRST COPY:"; do
  grep -qaF -e "$t" "$BI" || fail "F2: the text '$t' is not in the image"; done
if grep -qaF "AUDIO F1:" "$BI"; then fail "F2: F1's A/B text is in the image"; fi
[ -z "$(sy "$EL" amix_f1_tick)" ] && [ -n "$(sy "$EL" plat_audio_d1_tick)" ] || fail "F2: amix_f1_tick linked or plat_audio_d1_tick missing"
DL=$((0x$(sy "$EL" __data_load))); DL0=$((0x$(sy "$EA" __data_load))); DS=$((0x$(sy "$EL" __data_start)))
[ $DS = $((0x60000)) ] && [ $DL -lt $((0x50000)) ] || fail "F2: __data_start $(printf 0x%X $DS) / code end $(printf 0x%X $DL)"
RW=$(( 0x$(sy "$EL" __bss_end) - DS )); RW0=$(( 0x$(sy "$EA" __bss_end) - 0x$(sy "$EA" __data_start) ))
[ $(( (RW + 0x3FFF) & ~0x3FFF )) = $(( (RW0 + 0x3FFF) & ~0x3FFF )) ] || fail "F2: the RW span changes the shell's page count ($RW vs $RW0)"
cp -p "$BI" "$OUT/guirev2.LUAP0RT_FDXFE.bin"; cp -p "$EL" "$OUT/guirev2.LUAP0RT_FDXFE.elf"; cp -p "$K/fdx.log" "$OUT/guirev2.LUAP0RT_FDXFE.build.log"
cp -p "$ST/f2_patch.log" "$OUT/f2_patch.log"; cp -p "$ST/f2/audio_mix.c" "$OUT/audio_mix.f2.c"
diff -u "$ST/d1/audio_mix.c" "$ST/f2/audio_mix.c" > "$OUT/audio_mix.d1_to_f2.diff" || true
echo "F2 + the mixer at a fixed 600: $(stat -c %s "$BI") B; objects changed vs V1_C7: $DIFFOBJ; code end $(printf 0x%X $DL) ($(printf '%+d' $((DL - DL0))) B), $((0x50000 - DL)) B left below 0x50000"
echo "   data_start 0x60000; RW span $(printf 0x%X $RW) ($(printf '%+d' $((RW - RW0))) B; $(printf 0x%X $(( (RW + 0x3FFF) & ~0x3FFF ))) in 16 KiB pages, unchanged); memcmp = V1_C7's; undefined 0; new warnings 0; F1's text absent"
( cd "$OUT" && sha256sum guirev2.LUAP0RT_FDXFE.bin guirev2.LUAP0RT_FDXFE.elf )
echo "FDX F2 FRONTEND BUILD: PASS"
