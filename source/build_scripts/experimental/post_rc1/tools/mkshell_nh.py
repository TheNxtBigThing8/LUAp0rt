#!/usr/bin/env python3
"""LUAp0rt post-RC1 -- the hardware-passed native-hash launcher transform (RC1 F1 + F2), for any launcher written by
experimental/n64_frontend/tools/mkbundle_rc.py. PC only.

It does not retype the edits: it reads every rep(old, new, what) call of the sealed f1/mkshell_f1.py and f2/mkshell_f2.py
(SHA-256 checked) with Python's ast, evaluates the old/new strings with the same routine bytes (out/f1/lp_w32fnv.bin,
e38fcae9), and applies them in order -- except the two rename edits (banner, G1.BUILD), so the launcher keeps the build name
mkbundle_rc.py gave it. --rename NAME renames it afterwards (banner + G1.BUILD).
    python3 mkshell_nh.py <launcher from mkbundle_rc.py> <out> [--rename NAME]
    python3 mkshell_nh.py --selftest      the sealed RC1 launcher + --rename LUAP0RT_RC1_F2 must give the F2 launcher as sent
                                          (548f23e3), byte for byte"""
import ast, hashlib, os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__)); P = os.path.normpath(os.path.join(HERE, ".."))
NF = os.path.normpath(os.path.join(P, "..", "n64_frontend"))
F1S = (os.path.join(NF, "f1", "mkshell_f1.py"), "9104bdd357babc5a7358e6a30fdbe6eb1918abe20c1e744f666ee7bd633fd66e")
F2S = (os.path.join(NF, "f2", "mkshell_f2.py"), None)            # pinned through the F2 manifest below
F2M = os.path.join(NF, "out", "f2", "rc1_f2_files.sha256")
CODE = (os.path.join(NF, "out", "f1", "lp_w32fnv.bin"), "e38fcae9130a071bbf256032fd0b8f6907f67ec8eb1b21185b7f3c900b3be75c")
RC1L = (os.path.join(NF, "out", "luaport.LUAP0RT_RC1.lua"), "e7d53e9d079d677b4b0ee9f31b55a5fce3e1eba87525f453bd75948bbbaa2e56")
F2L = (os.path.join(NF, "out", "f2", "luaport.LUAP0RT_RC1_F2.lua"), "548f23e34fc1cc8ef04d9d9972c7baa9f2df2d420466629e32ac2f26a1a83a2f")
RENAMES = {"banner", "G1.BUILD"}


def sha(p): return hashlib.sha256(open(p, "rb").read()).hexdigest()


def pinned(pair):
    if pair[1] and sha(pair[0]) != pair[1]: sys.exit(f"refused: {pair[0]} is not the sealed file ({pair[1][:8]})")
    return pair[0]


def f2_script_pin():
    for ln in open(F2M, encoding="utf-8"):
        h, name = ln.split(None, 1)
        if name.strip() == "f2/mkshell_f2.py": return h
    sys.exit("refused: f2/mkshell_f2.py is not in the F2 manifest")


def w32fnv(b):
    h, Pr, M = 0xCBF29CE484222325, 0x100000001B3, (1 << 64) - 1
    full = len(b) // 4
    for i in range(full): h = ((h ^ int.from_bytes(b[4 * i:4 * i + 4], "little")) * Pr) & M
    rem = b[4 * full:]
    if rem: h = ((h ^ int.from_bytes(rem, "little")) * Pr) & M
    return h >> 32, h & 0xFFFFFFFF


def edits():
    code = open(pinned(CODE), "rb").read()
    fh, fl = w32fnv(code); kh, kl = w32fnv(code[:-1])
    rows = ",\n".join("    " + ", ".join(f"0x{c:02X}" for c in code[i:i + 16]) for i in range(0, len(code), 16))
    ns = {"code": code, "fh": fh, "fl": fl, "kh": kh, "kl": kl, "rows": rows, "len": len}
    out = []
    for path, want in ((F1S[0], F1S[1]), (F2S[0], f2_script_pin())):
        if sha(path) != want: sys.exit(f"refused: {path} is not the sealed script ({want[:8]})")
        tree = ast.parse(open(path, encoding="utf-8").read())
        for node in ast.walk(tree):
            if isinstance(node, ast.Assign) and len(node.targets) == 1 and isinstance(node.targets[0], ast.Name) and node.targets[0].id in ("NF", "head_old"):
                if node.targets[0].id == "NF": ns["NF"] = eval(compile(ast.Expression(node.value), path, "eval"), dict(ns))
        calls = [n for n in ast.walk(tree) if isinstance(n, ast.Call) and isinstance(n.func, ast.Name) and n.func.id == "rep"]
        calls.sort(key=lambda n: n.lineno)
        for c in calls:
            old, new, what = (eval(compile(ast.Expression(a), path, "eval"), dict(ns)) for a in c.args)
            out.append((os.path.basename(path), what, old, new))
    return out


def transform(s, rename=None):
    m = re.search(r'\n  BUILD = "([^"]+)", BUNDLE_LEN', s)
    if not m: sys.exit("refused: no G1.BUILD in the launcher")
    name = m.group(1)
    if "local NF_CODE" in s: sys.exit("refused: the launcher already has the native hash")
    applied = 0
    for script, what, old, new in edits():
        if what in RENAMES: continue
        n = s.count(old)
        if n != 1: sys.exit(f"anchor '{script}:{what}': expected exactly 1, found {n}")
        s = s.replace(old, new); applied += 1
    if "w32fnv(SHELLCODE_SCRATCH" in s or "malloc(NF_SIZE" in s: sys.exit("refused: a Lua bundle hash or a main-process routine source remains")
    if rename:
        for old, new in ((f'ulog("=== LUAp0rt launch shell {name} -- frontend + consumer handoff")', f'ulog("=== LUAp0rt launch shell {rename} -- frontend + consumer handoff")'),
                         (f'  BUILD = "{name}", BUNDLE_LEN', f'  BUILD = "{rename}", BUNDLE_LEN')):
            if s.count(old) != 1: sys.exit(f"rename anchor not found exactly once: {old[:60]}")
            s = s.replace(old, new)
    return s, applied, rename or name


def main():
    if "--selftest" in sys.argv:
        src = open(pinned(RC1L), encoding="utf-8").read()
        s, n, name = transform(src, "LUAP0RT_RC1_F2")
        got = hashlib.sha256(s.encode("utf-8")).hexdigest()
        ok = got == sha(pinned(F2L))
        print(f"{'ok  ' if ok else 'FAIL'} RC1 launcher e7d53e9d + {n} sealed F1/F2 edits + rename {name} -> {got[:8]} (F2 as sent 548f23e3)")
        print(f"MKSHELL_NH SELFTEST: {'PASS' if ok else 'FAIL'}")
        return 0 if ok else 1
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    rename = sys.argv[sys.argv.index("--rename") + 1] if "--rename" in sys.argv else None
    if rename: args.remove(rename)
    if len(args) != 2: sys.exit(__doc__)
    s, n, name = transform(open(args[0], encoding="utf-8").read(), rename)
    open(args[1], "w", encoding="utf-8", newline="\n").write(s)
    print(f"native-hash launcher {name}: {args[1]} ({len(s.encode())} B, {n} sealed F1/F2 edits)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
