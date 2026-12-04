#!/bin/bash
# LUAp0rt FDX -- console bundle + development and public launchers (Claude Opus 5.5, 2026-12-04). WSL; PC only; no
# arguments; nothing is sent. R2F's bundle (065c4d24, sealed; build_r2f.sh's steps and checks) with exactly TWO images replaced:
#   n64      -> n64_fdx/out/n64/n64_direct_sr          (R2F's N64 image + FDX: one fixed phase, DX; no benchmark cycle)
#   frontend -> n64_fdx/out/fe/guirev2.LUAP0RT_FDXFE    (V1_C7's frontend + F2: the sound mixer at a fixed 600, read back)
# SNES, GBA, PS1 and PS1 2x stay V1_C10's (= R2F's) byte for byte. The N64 and frontend RW spans must equal R2F's.
# Writes only experimental/n64_fdx/out and $HOME/luaport_exp/fdx_stage.
set -euo pipefail
[ $# -eq 0 ] || { echo "refused: this driver takes no arguments"; exit 2; }
V="$(cd "$(dirname "$0")" && pwd)"; ROOT="$(cd "$V/../.." && pwd)"; P="$ROOT/experimental/post_rc1"; C2="$ROOT/experimental/v1_c2"
C4="$ROOT/experimental/v1_c4"; C9="$ROOT/experimental/v1_c9"; R2D="$ROOT/experimental/n64_r2f"
NF="$ROOT/experimental/n64_frontend"; T=LUAP0RT_FDX; OUT="$V/out"; RSPAN=0x1924000
ST="$HOME/luaport_exp/fdx_stage"; mkdir -p "$ST" "$OUT"
fail() { echo "FAIL: $*"; exit 3; }
want() { [ "$(sha256sum "$1" | cut -c1-64)" = "$2" ] || fail "$1 is not the pinned file ($2)"; }
rec() { grep -q "$1" "$2" || fail "I: $2 does not say '$1'"; grep -q "$(sha256sum "$3" | cut -c1-64)  $(basename "$3")" "$2" || fail "I: $3 is not the image its build record names"; }
export PYTHONDONTWRITEBYTECODE=1
# ---- I: inputs ----
bash "$V/tools/verify_fdx_baseline.sh" > "$ST/baseline.txt" 2>&1 || { tail -8 "$ST/baseline.txt"; fail "I: baseline"; }
FE="$V/out/fe/guirev2.LUAP0RT_FDXFE"; N="$V/out/n64/n64_direct_sr"; SN="$C9/snes/out/snes_direct_v1c9"; G4="$C4/gba/out/gba_direct.V1C4"
IMG="$C2/images"; PN="$IMG/psx_direct_usb1_a2dr"; P2="$IMG/psx_direct_psx2x_a2dr"; BR2="$R2D/out"; TR2=LUAP0RT_R2F
want "$BR2/luaport.$TR2.bundle.bin" 065c4d24eb8a7f8e8f81792d2b3cb47c7b3574934f8f539e9659c59fb9566276
want "$SN.bin" d90f2fb50cedf847b0b6ae76c5b5b1da2d73df14bbd2e75d52db4ff23dba57cb
want "$NF/tools/mkbundle_rc.py" 1dbbf52579958e9ec94a0d2af8d479c5c337cac769f9874d3e8cefca65401082
rec "FDX N64 BUILD: PASS" "$V/out_build_n64_fdx.txt" "$N.bin"
rec "FDX F2 FRONTEND BUILD: PASS" "$V/out_build_fe_fdx.txt" "$FE.bin"
echo "I  inputs: baseline PASS (R2F's seals 24f8a752 / 991ac9cb + R2F's baseline); R2F bundle 065c4d24; frontend $(sha256sum "$FE.bin" | cut -c1-8) (F2); N64 $(sha256sum "$N.bin" | cut -c1-8) (FDX)"
# ---- D ----
python3 -B "$NF/tools/mkbundle_rc.py" --build "$T" --frontend-elf "$FE.elf" --frontend-bin "$FE.bin" \
  --gba-elf "$G4.elf" --gba-bin "$G4.bin" --snes-elf "$SN.elf" --snes-bin "$SN.bin" \
  --psx-elf "$PN.elf" --psx-bin "$PN.bin" --n64-elf "$N.elf" --n64-bin "$N.bin" \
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
# ---- C: only the N64 and frontend images differ from R2F's bundle ----
python3 - "$OUT" "$BR2" "$N.bin" "$FE.bin" "$T" "$TR2" "$RSPAN" <<'PY' || fail "C: comparison with R2F"
import re, sys
o, b2d, n64, feb, t, t2, rspan = sys.argv[1:8]
rd = lambda p: open(p, "rb").read()
br, b2, nb, fb = rd(f"{o}/luaport.{t}.bundle.bin"), rd(f"{b2d}/luaport.{t2}.bundle.bin"), rd(n64), rd(feb)
def truth(p): return {l.split()[0]: l for l in open(p).read().splitlines() if l.split()}
tr, t2r = truth(f"{o}/luaport.{t}.truth.txt"), truth(f"{b2d}/luaport.{t2}.truth.txt")
noff = lambda s: re.sub(r"\boff \d+\s+", "", s)
diff = sorted(k for k in t2r if t2r[k] != tr.get(k))
REPL = ("build", "bundle", "launcher", "n64", "frontend", "pristine")
same_but_off = [k for k in diff if k not in REPL and noff(t2r[k]) == noff(tr[k])]
real = [k for k in diff if k not in same_but_off]
assert set(real) <= set(REPL), f"truth records that changed beyond their offset: {real}"
sl = lambda tt, b, k: b[int(re.search(r"off (\d+)", tt[k]).group(1)):][:int(re.search(r"len (\d+)", tt[k]).group(1))]
for k in ("gba", "psx", "psx2x", "snes"):
    assert sl(tr, br, k) == sl(t2r, b2, k), f"{k}: the image bytes differ from R2F's"
assert sl(tr, br, "frontend") == fb and sl(t2r, b2, "frontend") != fb, "the frontend slice is not the F2 frontend (or did not change)"
assert sl(tr, br, "n64") == nb and sl(t2r, b2, "n64") != nb, "the n64 slice is not the FDX image (or did not change)"
fr, f2 = (re.search(r"place (0x[0-9a-f]+)  data_start (0x[0-9a-f]+)", tt["n64"]).groups() for tt in (tr, t2r))
assert fr == f2, f"n64: placement / data region changed ({f2} -> {fr})"
sr_, s2 = (re.search(r"rw_span (0x[0-9a-f]+)", tt["n64"]).group(1) for tt in (tr, t2r))
assert int(s2, 16) == int(rspan, 16) and sr_ == s2, f"n64: the RW span is {sr_} (R2F {s2}); FDX expects R2F's {rspan}"
assert re.search(r"memcmp_size (\d+)", tr["n64"]).group(1) == "36", "n64: the memcmp size changed"
for k in ("frontend", "gba", "snes", "psx", "psx2x"):
    a, b = (re.search(r"rw_span (0x[0-9a-f]+)", tt[k]).group(1) for tt in (tr, t2r))
    assert a == b, f"{k}: the RW span changed"
assert b"<user>" not in br and b"/mnt/c" not in br and b"/home/" not in br, "the bundle carries a private string"
lr, l2, lp = (open(p, encoding="utf-8").read().splitlines() for p in (f"{o}/luaport.{t}.lua", f"{b2d}/luaport.{t2}.lua", f"{o}/luaport.{t}.public.lua"))
rec = re.compile(r'\s*(\[\d+\]|FE) = \{ id = "(\w+)"')
def ok_pair(a, b):
    if t2 in a or "BUNDLE_SHA256" in a: return True
    m = rec.match(a)
    if not m: return False
    if m.group(2) in ("n64", "frontend"): return True
    return re.sub(r"\boff = \d+, ", "", a) == re.sub(r"\boff = \d+, ", "", b)
ch = [i for i, (a, b) in enumerate(zip(l2, lr)) if a != b]
bad = [(l2[i][:100], lr[i][:100]) for i in ch if not ok_pair(l2[i], lr[i])]
assert len(l2) == len(lr) and not bad, f"development launcher lines changed outside the build name / bundle / N64 and frontend records: {bad}"
cp = [i for i, (a, b) in enumerate(zip(lr, lp)) if a != b]
assert len(lp) == len(lr) and len(cp) == 1 and lp[cp[0]].strip() == 'local LOG_DEST = "127.0.0.1"', "the public launcher differs in more than the log address line"
assert not re.search(r"10\.0\.0\.\d+", "\n".join(lp)), "the public launcher still carries a 10.0.0.x address"
print(f"   bundle {len(br)} B (R2F {len(b2)}); SNES, GBA, PS1 and PS1 2x identical to R2F's byte for byte; offset-only truth changes: {same_but_off}")
print(f"   {'frontend record:':<17}{re.sub(r'  w32fnv.*', '', tr['frontend'])[:150]}")
print(f"   {'n64 record:':<17}{re.sub(r'  w32fnv.*', '', tr['n64'])[:150]}")
print(f"   N64 placement, data region and RW span ({sr_}) = R2F's; every other image's RW span unchanged")
print(f"   development launcher: {len(ch)} of {len(lr)} lines differ from R2F's (build name, bundle hash, N64 and frontend records); public: 1 line (LOG_DEST)")
PY
echo "C  only the N64 and frontend images differ from R2F's bundle; privacy checks pass"
( cd "$OUT" && sha256sum luaport.$T.bundle.bin luaport.$T.lua luaport.$T.public.lua luaport.$T.truth.txt )
echo "FDX BUILD: PASS"
