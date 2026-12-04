#!/bin/bash
# LUAp0rt RC1 F1 (Claude 2026-11-28) -- build and validate the F1 launcher candidate. WSL; PC only; sends nothing.
#   0 sealed inputs: the RC1 manifest (seal 1f816ccd) verifies file by file; the RC1 launcher, bundle and block 00 by SHA-256
#   1 the native routine: assemble f1/native_w32fnv.S, no relocations, 89 bytes, the exact pinned bytes
#   2 run those bytes on the PC against every slice of the real bundle (NF TEST)
#   3 derive the F1 launcher from the RC1 launcher (f1/mkshell_f1.py) and syntax-check it
#   4 hosted shell: base + PS1 + RC + F1 scenarios on the F1 launcher, with the memory gate run on F1 and on sealed RC1
#   5 the F1 hardware checker's self-test (includes the sealed RC1 checker's self-test)
#   6 the send block 03 and its pins; 7 the F1 manifest
set -uo pipefail
F="$(cd "$(dirname "$0")" && pwd)"; X="$(cd "$F/.." && pwd)"; ROOT="$(cd "$X/../.." && pwd)"; O="$X/out/f1"; mkdir -p "$O"
export PYTHONDONTWRITEBYTECODE=1
bad=0; res() { if [ "$2" = 0 ]; then echo "PASS  $1"; else echo "FAIL  $1"; bad=$((bad + 1)); fi; }
pin() { [ "$(sha256sum "$1" | cut -c1-64)" = "$2" ]; }

( cd "$X" && sha256sum -c --quiet out/rc1_files.sha256 ) > "$O/seal_check.txt" 2>&1; r=$?
S1=$(sha256sum "$X/out/rc1_files.sha256" | cut -c1-8)
pin "$X/out/luaport.LUAP0RT_RC1.lua" e7d53e9d079d677b4b0ee9f31b55a5fce3e1eba87525f453bd75948bbbaa2e56 && pin "$X/out/luaport.LUAP0RT_RC1.bundle.bin" 2bca5e97ebe53468edeb63852a75d70d1c9fb5d08e01011a82445a46cfa9e142 \
  && pin "$X/send/00_send_LUAP0RT_RC1_FIRST_PS5.ps1.txt" 4c1944e12c912fc00020df222987ccba2ca9c2b2934e5a8d3f21286490600e28; r2=$?
res "0 sealed RC1: manifest $S1 ($(grep -c . "$X/out/rc1_files.sha256") files, sha256sum -c rc $r), launcher e7d53e9d, bundle 2bca5e97, block 00 4c1944e1" $([ $r = 0 ] && [ $r2 = 0 ] && [ "$S1" = 1f816ccd ] && echo 0 || echo 1)

as --64 -o "$O/lp_w32fnv.o" "$F/native_w32fnv.S" && objcopy -O binary -j .text "$O/lp_w32fnv.o" "$O/lp_w32fnv.bin"; r=$?
NR=$(objdump -r "$O/lp_w32fnv.o" | grep -c R_X86_64); SZ=$(stat -c %s "$O/lp_w32fnv.bin"); NS=$(sha256sum "$O/lp_w32fnv.bin" | cut -c1-64)
echo "$NS" > "$O/lp_w32fnv.sha256"
res "1 native routine: $SZ B, $NR relocations, sha256 ${NS:0:16}" $([ $r = 0 ] && [ "$NR" = 0 ] && [ "$SZ" = 89 ] && echo 0 || echo 1)

gcc -O1 -Wall -Wextra -Werror -o "$O/nf_test" "$F/nf_test.c"; r=$?
ARGS=$(python3 -I - "$X/out/luaport.LUAP0RT_RC1.lua" <<'EOF'
import re, sys
s = open(sys.argv[1]).read()
for b in re.findall(r"(?:FE|\[\d\]) = (\{[^}]*\})", s):
    g = lambda k: re.search(k + r" = (0x[0-9A-Fa-f]+|\d+)", b).group(1)
    print(g("off"), g("len"), g("fnv_hi")[2:], g("fnv_lo")[2:], end=" ")
EOF
)
[ $r = 0 ] && "$O/nf_test" "$O/lp_w32fnv.bin" "$X/out/luaport.LUAP0RT_RC1.bundle.bin" $ARGS > "$O/nf_test.txt" 2>&1; r=$?
res "2 routine on the PC vs the real bundle: $(tail -n 1 "$O/nf_test.txt")" $r

python3 -B "$F/mkshell_f1.py" "$X/out/luaport.LUAP0RT_RC1.lua" "$O/lp_w32fnv.bin" "$O/luaport.LUAP0RT_RC1_F1.lua" > "$O/mkshell.txt" 2>&1 \
  && lua5.4 -e "assert(loadfile('$O/luaport.LUAP0RT_RC1_F1.lua'))"; r=$?
res "3 F1 launcher: $(tail -n 1 "$O/mkshell.txt" | cut -c1-140)" $r

S="$HOME/luaport_exp/rc_f1_host"; rm -rf "$S"; mkdir -p "$S"
( cd "$ROOT" && python3 -I tools/shell_l1_host_patch.py tools/u1_shell_host.lua "$S/host0.lua" >/dev/null && python3 -I experimental/usb1/ps1_shell_host_patch.py "$S/host0.lua" "$S/host_ps1.lua" >/dev/null \
  && python3 -I "$X/tools/rc_shell_host_patch.py" "$S/host_ps1.lua" "$S/host_rc.lua" "$O/luaport.LUAP0RT_RC1_F1.lua" >/dev/null \
  && python3 -I "$F/f1_shell_host_patch.py" "$S/host_rc.lua" "$S/host_f1.lua" >/dev/null \
  && lua5.4 "$S/host_f1.lua" "$O/luaport.LUAP0RT_RC1_F1.lua" "$X/out/luaport.LUAP0RT_RC1.bundle.bin" "$X/out/luaport.LUAP0RT_RC1.lua" ) > "$O/shell_host_F1.txt" 2>&1; r=$?
res "4 hosted shell: $(grep -E '^(BASE|PS1|RC|F1) SCENARIOS|SHELL HOST|^MEM GATE' "$O/shell_host_F1.txt" | sed 's/ so far in all//' | tr '\n' ';')" \
  $([ $r = 0 ] && grep -q "SHELL HOST: [0-9]* passed, 0 failed" "$O/shell_host_F1.txt" && grep -q "MEM GATE F1: .* -> PASS" "$O/shell_host_F1.txt" && grep -q "MEM GATE RC1 .* -> FAIL" "$O/shell_host_F1.txt" && echo 0 || echo 1)

python3 -B "$X/rc1_f1_check.py" --selftest > "$O/check_selftest.txt" 2>&1; r=$?
res "5 checker self-test: $(grep -E 'SELFTEST' "$O/check_selftest.txt" | tr '\n' ';')" $r

python3 -B "$F/make_send_f1.py" > "$O/send_f1.txt" 2>&1; r=$?
res "6 send block: $(tail -n 1 "$O/send_f1.txt" | sed 's#.*/send/##')" $r

( cd "$X" && sha256sum f1/native_w32fnv.S f1/nf_test.c f1/mkshell_f1.py f1/f1_shell_host_patch.py f1/make_send_f1.py f1/build_f1.sh rc1_f1_check.py \
    out/f1/lp_w32fnv.bin out/f1/luaport.LUAP0RT_RC1_F1.lua out/luaport.LUAP0RT_RC1.bundle.bin send/03_send_LUAP0RT_RC1_F1_FIRST_PS5.ps1.txt ) > "$O/rc1_f1_files.sha256"; r=$?
res "7 F1 manifest: $(grep -c . "$O/rc1_f1_files.sha256") files, seal $(sha256sum "$O/rc1_f1_files.sha256" | cut -c1-8)" $r
[ $bad = 0 ] && echo "RC1 F1 ALL: PASS (PC only; not a hardware result)" || echo "RC1 F1 ALL: FAIL ($bad)"
exit $bad
