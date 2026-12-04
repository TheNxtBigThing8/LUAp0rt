#!/bin/bash
# LUAp0rt V1_C4 working candidate -- GBA consumer with fix S3 (Claude Opus 5.5, 2026-11-30). WSL; PC only; no arguments.
# Stages the GBA build EXACTLY as post_rc1/gba_a2/build_a2.sh does (native gba_direct Makefile, the pinned gba_m16c tree
# by symlink, read-only) with v1_c4/gba/main.c (= gba_a2/main.c + S3 in `#if GBA_V1C4_S3` blocks) and gba_a2/platform.c.
#   I    the pinned GBA tree (8d87d652) verifies; the shipped GBA_A2 image 3daa8b6c / ELF e58fb9b3; gba_a2 platform.c
#   OFF  S3 off, the shipped A2 switches -> image AND ELF = the shipped GBA_A2 byte for byte (every S3 block inert)
#   S3   + -DGBA_V1C4_S3=1 -> only m16cmain_direct.o differs from OFF; no undefined symbol; the S3 functions linked
#   S4   + -DGBA_V1C4_S4=1 (the save-id hand-over at launch-block offset 0x340) -> only m16cmain_direct.o differs from S3
#        -> out/gba_direct.V1C4.* (the V1_C4 GBA image)
# Writes only experimental/v1_c4/gba/out and $HOME/luaport_exp/v1_c4_gba. Nothing is sent.
set -euo pipefail
[ $# -eq 0 ] || { echo "refused: this driver takes no arguments"; exit 2; }
X="$(cd "$(dirname "$0")" && pwd)"; ROOT="$(cd "$X/../../.." && pwd)"; N="$ROOT/native"; PR="$ROOT/experimental/post_rc1"
OUT="$X/out"; mkdir -p "$OUT"; S="$HOME/luaport_exp/v1_c4_gba"; ST="$S/st"
fail() { echo "FAIL: $*"; exit 3; }
want() { [ "$(sha256sum "$1" | cut -c1-64)" = "$2" ] || fail "$1 is not the pinned file ($2)"; }
( cd "$N/consumers/gba_m16c" && sha256sum -c --quiet PINNED_SOURCE.sha256 ) || fail "I: the pinned GBA tree does not verify"
want "$N/consumers/gba_m16c/PINNED_SOURCE.sha256" 8d87d6524bd465e4a6bfa310bf5b880aa47a7dfe26aa8a25cd45de3a77df1584
want "$PR/gba_a2/out/gba_direct.GBA_A2.bin" 3daa8b6c8689879d8fc10f4caba3111eb158779f7f3636cba350c256d5c6a168
want "$PR/gba_a2/out/gba_direct.GBA_A2.elf" e58fb9b3ecd0e990713daded66f2eed72aa84a7f21f4b21727e6b5df8e02c9f1
cmp -s "$X/platform.c" "$PR/gba_a2/platform.c" || fail "I: v1_c4/gba/platform.c is not gba_a2's"
python3 -B "$X/tools/make_main.py" "$PR/gba_a2/main.c" "$S.main.regen.c" > /dev/null
cmp -s "$S.main.regen.c" "$X/main.c" || fail "I: v1_c4/gba/main.c is not make_main.py's output"
echo "I    pinned GBA tree 8d87d652 verifies; shipped GBA_A2 3daa8b6c / e58fb9b3; main.c = make_main.py output"
rm -rf "$S"; mkdir -p "$ST/native/consumers/gba_direct"
cp -p "$N/consumers/gba_direct/Makefile" "$ST/native/consumers/gba_direct/"
cp -p "$X/main.c" "$X/platform.c" "$ST/native/consumers/gba_direct/"
cp -rp "$N/include" "$N/runtime_patch" "$ST/native/"
ln -s "$N/consumers/gba_m16c" "$ST/native/consumers/gba_m16c"
D="$ST/native/consumers/gba_direct"
build() { ( make -s -C "$D" BUILD="$S/$1" CC="$2" ) > "$S/$1.log" 2>&1 || { tail -30 "$S/$1.log"; fail "build $1"; }; }
differs() { (cd "$S" && for o in "$1"/pin/*.o "$1"/*.o; do b="$2/${o#$1/}"; if [ ! -f "$b" ]; then echo "+${o#$1/}"; elif ! cmp -s "$o" "$b"; then echo "${o#$1/}"; fi; done | sort | xargs); }
build off "cc -DGBA_A1_DIAG=1 -DGBA_A2_DEFER_FLIP=1"
cmp -s "$S/off/gba_direct.bin" "$PR/gba_a2/out/gba_direct.GBA_A2.bin" && cmp -s "$S/off/gba_direct.elf" "$PR/gba_a2/out/gba_direct.GBA_A2.elf" \
  || fail "OFF: S3 off does not rebuild the shipped GBA_A2 image 3daa8b6c (image+ELF)"
echo "OFF  S3 off: image and ELF = the shipped GBA_A2 (3daa8b6c), byte for byte -- every S3 block is inert"
build s3 "cc -DGBA_A1_DIAG=1 -DGBA_A2_DEFER_FLIP=1 -DGBA_V1C4_S3=1"
DIFF=$(differs s3 off); [ "$DIFF" = "m16cmain_direct.o" ] || fail "S3: objects that differ from OFF: '$DIFF' (want m16cmain_direct.o)"
[ -z "$(nm -u "$S/s3/gba_direct.elf")" ] || fail "S3: undefined symbols: $(nm -u "$S/s3/gba_direct.elf" | xargs)"
MO="$(nm "$S/s3/m16cmain_direct.o")"; MOFF="$(nm "$S/off/m16cmain_direct.o")"   # the S3 helpers are static (inlined)
for f in plat_savedata_begin_write plat_savedata_end_write; do
  grep -q " U $f\$" <<< "$MO" || fail "S3: the main object does not call $f"
  ! grep -q " U $f\$" <<< "$MOFF" || fail "S3: the OFF main object already calls $f (the S3 window would not be the only new one)"; done
for t in "M16C S3: the rejected save was kept as" "COULD NOT BE KEPT AS A RECOVERY COPY"; do grep -qaF "$t" "$S/s3/gba_direct.bin" || fail "S3: '$t' missing"; done
for e in bin elf map; do cp -p "$S/s3/gba_direct.$e" "$OUT/gba_direct.V1C4_S3.$e"; done
cp -p "$S/off.log" "$OUT/build_off.log"; cp -p "$S/s3.log" "$OUT/build_s3.log"
echo "S3   only m16cmain_direct.o differs; undefined 0; S3 linked; $(stat -c %s "$OUT/gba_direct.V1C4_S3.bin") B (A2 $(stat -c %s "$PR/gba_a2/out/gba_direct.GBA_A2.bin") B); sha $(sha256sum "$OUT/gba_direct.V1C4_S3.bin" | cut -c1-8)"
# ---- S4: + the save-id hand-over for the frontend's first-copy USB backup (V1_C4 fix S4) ----
build s4 "cc -DGBA_A1_DIAG=1 -DGBA_A2_DEFER_FLIP=1 -DGBA_V1C4_S3=1 -DGBA_V1C4_S4=1"
DIFF=$(differs s4 s3); [ "$DIFF" = "m16cmain_direct.o" ] || fail "S4: objects that differ from S3: '$DIFF' (want m16cmain_direct.o)"
[ -z "$(nm -u "$S/s4/gba_direct.elf")" ] || fail "S4: undefined symbols: $(nm -u "$S/s4/gba_direct.elf" | xargs)"
grep -q " U gba_save_id_copy\$" <<< "$(nm "$S/s4/m16cmain_direct.o")" || fail "S4: the main object does not call gba_save_id_copy"
for t in "M16C S4: save id" "M16C S3: the rejected save was kept as"; do grep -qaF "$t" "$S/s4/gba_direct.bin" || fail "S4: '$t' missing"; done
for e in bin elf map; do cp -p "$S/s4/gba_direct.$e" "$OUT/gba_direct.V1C4.$e"; done; cp -p "$S/s4.log" "$OUT/build_s4.log"
echo "S4   only m16cmain_direct.o differs from S3; undefined 0; hand-over linked; $(stat -c %s "$OUT/gba_direct.V1C4.bin") B; sha $(sha256sum "$OUT/gba_direct.V1C4.bin" | cut -c1-8)  (the V1_C4 GBA image: S3 + S4)"
echo "GBA V1_C4 BUILD: PASS"
