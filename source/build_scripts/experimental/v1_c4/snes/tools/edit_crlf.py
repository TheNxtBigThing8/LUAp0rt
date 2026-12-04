"""V1_C4 SNES: exact-anchor edits on CRLF (or LF) source files, keeping each file's own line endings.
Usage: edit_crlf.py <spec.py> -- the spec defines EDITS = [(path, [(old, new, count), ...]), ...] with LF text;
anchors are converted to the file's line ending before matching. Every anchor must occur exactly `count` times."""
import sys

spec = {}
exec(open(sys.argv[1], encoding="utf-8").read(), spec)
for path, pairs in spec["EDITS"]:
    raw = open(path, "rb").read().decode("utf-8")
    nl = "\r\n" if "\r\n" in raw else "\n"
    s = raw
    for old, new, cnt in pairs:
        o, n2 = old.replace("\n", nl), new.replace("\n", nl)
        c = s.count(o)
        assert c == cnt, f"{path}: anchor count {c} != {cnt}: {old[:70]!r}"
        s = s.replace(o, n2)
    open(path, "wb").write(s.encode("utf-8"))
    print("edited", path, "(CRLF)" if nl == "\r\n" else "(LF)")
