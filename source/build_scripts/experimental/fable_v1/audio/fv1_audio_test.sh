#!/bin/bash
# LUAp0rt v1.0 frontend polish (Fable) -- sounds and interface pack: render, pack, and run the pack through the frontend's real
# loader and real mixer on the PC. WSL; PC only; no arguments; nothing is sent. Not a hardware result; the sounds still
# have to be judged by ear (the WAV files are for that).
#   audio/out/sfx/*.wav            each sound alone
#   audio/out/console_mix_demo.wav a scripted session at the default volumes, as the mixer hands it to the audio port
set -uo pipefail
A="$(cd "$(dirname "$0")" && pwd)"; P="$(cd "$A/.." && pwd)"; ROOT="$(cd "$P/../.." && pwd)"; NF="$ROOT/experimental/n64_frontend"
S="$HOME/luaport_exp/fable_v1_audio"; rm -rf "$S"; mkdir -p "$S" "$A/out/sfx"; SHIM="$HOME/.luaport_rtshim"
export PYTHONDONTWRITEBYTECODE=1
{
  gcc -O2 -Wall -o "$S/fv1_sfx" "$A/fv1_sfx.c" -lm || { echo "FV1 AUDIO TEST: FAIL (build fv1_sfx)"; exit 3; }
  "$S/fv1_sfx" "$A/out/sfx" > "$A/out/sfx_report.txt" || { echo "FV1 AUDIO TEST: FAIL (render)"; exit 3; }
  cat "$A/out/sfx_report.txt"
  if [ -f "$A/fv1_music.c" ]; then
    mkdir -p "$A/out/music"
    gcc -O2 -Wall -o "$S/fv1_music" "$A/fv1_music.c" -lm || { echo "FV1 AUDIO TEST: FAIL (build fv1_music)"; exit 3; }
    "$S/fv1_music" "$NF/ui/out/luaport_assets.n64.pak" "$A/out/music" > "$A/out/music_report.txt" || { cat "$A/out/music_report.txt"; echo "FV1 AUDIO TEST: FAIL (music)"; exit 3; }
    cat "$A/out/music_report.txt"
  fi
  python3 -B "$A/make_pack_v1.py" > "$A/out/make_pack_v1.txt" || { cat "$A/out/make_pack_v1.txt"; echo "FV1 AUDIO TEST: FAIL (pack)"; exit 3; }
  cat "$A/out/make_pack_v1.txt"
  python3 -B - "$P/overlay/native/apps/guirev2/main.c" "$S/mh_f2.inc" <<'PY' || exit 3
import sys
L = open(sys.argv[1], encoding="utf-8").read().split("\n")
a = [i for i, l in enumerate(L) if l == "/* FABLE V1 BEGIN F2 sounds: the four new sounds, each falling back to the sound its action had */"]
assert len(a) == 1; b = next(i for i in range(a[0], len(L)) if L[i] == "/* FABLE V1 END */")
open(sys.argv[2], "w").write("\n".join(L[a[0]:b + 1]) + "\n")
PY
  # the work area's audio_mix.h (eight IDs) first; the real loader and the real (controlled-copy) mixer
  gcc -O2 -fno-strict-aliasing -Wall -Wno-unused-function -Wno-unused-variable -Wno-comment -DGUIREV2_FABLE_V1=1 \
      -DAMIX_C="\"$ROOT/native/runtime_patch/audio_mix.c\"" \
      -I"$S" -I"$P/overlay/native/apps/guirev2" -I"$ROOT/native/apps/guirev2" -I"$ROOT/native/include" -I"$SHIM/a/b/c/d" \
      -I$RESEARCH/LUAp0rtRuntimePOC/LUAport_Reusable_Runtime_layer/runtime \
      -o "$S/mix" "$A/fv1_mix_harness.c" 2> "$S/mix_build.log" || { head -30 "$S/mix_build.log"; echo "FV1 AUDIO TEST: FAIL (build harness)"; exit 3; }
  r=0
  "$S/mix" "$A/out/luaport_assets.v1.pak" "$A/out/console_mix_demo.wav" || r=1
  "$S/mix" "$NF/ui/out/luaport_assets.n64.pak" "$S/unused.wav" --old || r=1
  [ $r = 0 ] && echo "FV1 AUDIO TEST: PASS (PC; the real loader and mixer; not a hardware result; to be judged by ear)" || echo "FV1 AUDIO TEST: FAIL"
} > "$A/out/fv1_audio_test.txt" 2>&1
grep -E "^  (ok|FAIL)|FV1|HARNESS|written|error" "$A/out/fv1_audio_test.txt" | cut -c1-250
grep -q "FV1 AUDIO TEST: PASS" "$A/out/fv1_audio_test.txt"
