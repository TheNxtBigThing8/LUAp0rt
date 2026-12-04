#!/usr/bin/env python3
"""LUAp0rt V1_C5: the source closure of the public (SoftRDP) N64 image (Claude Opus 5.5, 2026-11-30).

Every object of the public image is compiled with -MD (build_n64_sr.sh), so each .d file names every source and header
the compiler actually read. This tool:
  1. collects the union of those files for the objects that are IN THE LINK (the link map's object list);
  2. classifies each by origin (parallel-n64 0b38167 public stage, SoftRDP 8444c312 stage, the LUAp0rt N64 adapter, the
     LUAp0rt runtime, LuaPSX vendor files, the compiler's own headers);
  3. fails if any file lies in the old renderer's directory or is one of the private-only files;
  4. writes the closure manifest (origin, sha256, path relative to its origin root) for the public source archive.

Usage: n64_public_closure.py --map MAP --dep-root DIR [--dep-root DIR ...] --roots name=path ... --out MANIFEST
"""
import argparse, hashlib, os, re, sys

FORBIDDEN = ("mupen64plus-video-angrylion", "n64_cut_lle.c", "angrylion_ref", "pn64_ref")


def deps(path):
    s = open(path, encoding="utf-8", errors="replace").read().replace("\\\n", " ")
    out = []
    for line in s.splitlines():
        if ":" not in line:
            continue
        rhs = line.split(":", 1)[1]
        out += [t for t in rhs.split() if t]
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--map", required=True); ap.add_argument("--dep-root", action="append", required=True)
    ap.add_argument("--roots", nargs="+", required=True); ap.add_argument("--out", required=True)
    a = ap.parse_args()
    roots = [(n, os.path.realpath(p)) for n, p in (r.split("=", 1) for r in a.roots)]
    # objects in the link: plain objects and archive members from the map's "LOAD"/section lines
    mp = open(a.map, encoding="utf-8", errors="replace").read()
    linked = set(os.path.basename(m) for m in re.findall(r"(\S+\.o)\b", mp))
    linked |= set(re.findall(r"\(([^()\s]+\.o)\)", mp))
    files, used_d = set(), 0
    for spec in a.dep_root:                         # DIR or DIR:BASE (BASE = the compiler's working directory)
        dr, base = (spec.split(":", 1) + [None])[:2]
        base = base or dr
        for root, _, fs in os.walk(dr):
            for f in fs:
                if not f.endswith(".d"):
                    continue
                if os.path.basename(f[:-2] + ".o") not in linked:
                    continue
                used_d += 1
                for t in deps(os.path.join(root, f)):
                    p = t if os.path.isabs(t) else os.path.join(base, t)
                    files.add(os.path.realpath(p))
    rows, bad, system = [], [], 0
    for p in sorted(files):
        if any(x in p for x in FORBIDDEN):
            bad.append(p); continue
        origin = next((n for n, r in roots if p.startswith(r + os.sep)), None)
        if origin is None:
            if p.startswith(("/usr/lib/gcc/", "/usr/include/")):
                system += 1; continue
            bad.append("UNCLASSIFIED " + p); continue
        rel = os.path.relpath(p, dict(roots)[origin])
        rows.append((origin, hashlib.sha256(open(p, "rb").read()).hexdigest(), rel))
    with open(a.out, "w", encoding="utf-8", newline="\n") as o:
        o.write("# LUAp0rt V1_C5 public N64 image: source closure (every file the compiler read for a linked object)\n")
        o.write("# origin  sha256  path-relative-to-origin\n")
        for r in rows:
            o.write(f"{r[0]}  {r[1]}  {r[2]}\n")
    by = {}
    for r in rows:
        by[r[0]] = by.get(r[0], 0) + 1
    print(f"closure: {len(rows)} files from {used_d} dependency files of linked objects ({system} compiler/system headers not listed)")
    for n, c in sorted(by.items()):
        print(f"   {n:12s} {c:4d}")
    if bad:
        print("FAIL: files outside the public lineage:")
        for b in bad[:40]:
            print("   " + b)
        sys.exit(1)
    print("closure: no file from the old renderer's directory, no private-only file")


if __name__ == "__main__":
    main()
