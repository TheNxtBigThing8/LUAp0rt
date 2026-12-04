#!/bin/bash
# LUAp0rt V1_C4 working candidate -- SNES chip tree setup (Claude Opus 5.5, 2026-11-30). WSL; PC only; nothing is sent.
# Builds experimental/v1_c4/snes/tree/LUAp0rt_SNES_LakeSnes ONCE:
#   1  a copy of the canonical pinned SNES tree (native/consumers/snes_lakesnes/LUAp0rt_SNES_LakeSnes, the C0 pin that
#      rebuilds snes.bin 6ba82b3d...; it is only read)
#   2  overlaid with the SNES-C1 SA-1 generation A6 (the read-only research copy of LUAp0rt_SNESC1_SA1, frozen 2026-11-02:
#      hardware evidence C1-P2 SMRPG, T2-P1 Kirby Super Star, A4/A5/A6-HW1) -- exactly the 9 files that generation changed
#      or added in core/ and adapters/ (its apps/snes/main.c is NOT used: its -724 changes are carried into v1_c4/snes/main.c)
# and copies the C1 host tests and fixture tools into c1/ (unchanged) for the PC regression.
# Refuses to run if the tree already exists (it never overwrites). Writes only under experimental/v1_c4/snes.
set -euo pipefail
X="$(cd "$(dirname "$0")/.." && pwd)"; ROOT="$(cd "$X/../../.." && pwd)"
CANON="$ROOT/native/consumers/snes_lakesnes/LUAp0rt_SNES_LakeSnes"
C1="$RESEARCH/LUAp0rtRuntimePOC/LUAp0rt_SNESC1_SA1"
T="$X/tree/LUAp0rt_SNES_LakeSnes"
[ -e "$T" ] && { echo "refused: $T already exists"; exit 2; }
[ -f "$C1/core/lakesnes-luap0rt/sa1.c" ] || { echo "refused: the C1 research copy is missing"; exit 2; }
[ "$(sha256sum "$C1/core/lakesnes-luap0rt/sa1.c" | cut -c1-8)" = 680a2a41 ] || { echo "FAIL: C1 sa1.c is not the A6 file 680a2a41"; exit 3; }
mkdir -p "$X/tree" "$X/c1" "$X/out"
cp -a "$CANON" "$T"
( cd "$CANON" && find . -type f | LC_ALL=C sort | xargs -d '\n' sha256sum ) > "$X/out/canonical_tree.sha256"
OV="core/lakesnes-luap0rt/cart.c core/lakesnes-luap0rt/cart.h core/lakesnes-luap0rt/sa1.c core/lakesnes-luap0rt/sa1.h \
    core/lakesnes-luap0rt/snes.c core/lakesnes-luap0rt/snes_other.c adapters/snes/snes_chip.c adapters/snes/snes_core.c adapters/snes/snes_core.h"
: > "$X/out/c1_overlay.sha256"
for f in $OV; do cp -p "$C1/$f" "$T/$f"; ( cd "$C1" && sha256sum "$f" ) >> "$X/out/c1_overlay.sha256"; done
for d in tests tools; do cp -a "$C1/$d" "$X/c1/$d"; done
mkdir -p "$X/c1/evidence"; cp -a "$C1/evidence/a5/fixtures" "$X/c1/evidence/a5_fixtures" 2>/dev/null || true
cp -p "$C1/Makefile" "$X/c1/Makefile.c1_reference"
echo "tree: $(find "$T" -type f | wc -l) files (canonical copy + 9 C1 files); c1/: $(find "$X/c1" -type f | wc -l) files"
cat "$X/out/c1_overlay.sha256"
