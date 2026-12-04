#!/usr/bin/env python3
"""N64 frontend UI (Fable) -- the Nintendo 64 tile art (asset "art_n64") and the pack that carries it. PC only.

ORIGINAL procedural artwork, drawn with the adopted generator's own helpers (native/apps/guirev2/tools/mkassets.py,
imported read-only): a generic three-grip pad -- cross pad on the left lobe, a stick on the centre grip, two large
and four small buttons on the right lobe. No manufacturer asset, logo, scan or photograph; same canvas, supersampling,
materials, under-glow and drop shadow as the seven existing tile arts, so it sits in the row as one of them.

  --add <in.pak> <out.pak>   copy a luaport_assets.pak and add (or replace) the art_n64 entry. Every other entry --
                             fonts, the other tile arts, backdrop, sounds and the music, default or custom -- is
                             carried over byte for byte; the script verifies that before it reports success.
  --png <dir>                write art_n64.png and a contact sheet of all eight tile arts (review pictures).
The adopted mkassets.py and assets/luaport_assets.pak are only read."""
import argparse, hashlib, os, struct, sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", "..", "..", ".."))
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(ROOT, "native", "apps", "guirev2", "tools"))
import mkassets as M                                    # noqa: E402  (the adopted generator: helpers only)
from PIL import Image, ImageFilter                      # noqa: E402

ACCENT = (255, 107, 92, 255)                            # == FE_N64_ACCENT (ui/fe_n64_card.h), as R, G, B


def art_n64(accent):
    """three-grip pad: a wide top joining two round lobes, an outer grip under each lobe and a longer centre grip
    carrying the stick; cross pad left, start button centre, two large buttons and a diamond of four small ones right"""
    c = M.body_canvas()
    top, bot = (198, 200, 208, 255), (128, 131, 144, 255)
    gtop, gbot = (188, 190, 199, 255), (112, 115, 128, 255)
    ink = (52, 54, 66)
    M.shoulders(c, ((30, 12, 98, 25), (162, 12, 230, 25)), (150, 153, 166))
    gl = M.m_rot_rr(44, 96, 40, 96, 20, 10); gr = M.m_rot_rr(216, 96, 40, 96, 20, -10); gc = M.m_rr((109, 48, 151, 147), 21)
    grips = M.m_union(gl, gr, gc)
    M.part(c, grips, gtop, gbot, box=(20, 46, 240, 148), bevel=3.4, bevel_hi=120, bevel_lo=130, side=60, ao=6, ao_str=0.5, shadow=False)
    M.outline(c, grips, 90); M.seam(c, grips, 3.0, 46)
    body_box = (12, 16, 248, 92)
    bm = M.m_union(M.m_ell((12, 16, 104, 92)), M.m_ell((156, 16, 248, 92)), M.m_rr((58, 22, 202, 82), 24))
    M.part(c, bm, top, bot, box=body_box, bevel=4.0, bevel_hi=150, bevel_lo=130, side=70, ao=7, ao_str=0.5,
           gloss=M.gloss_top(body_box, 0.44, 8), gloss_a=42, shadow=False)
    M.outline(c, bm, 90); M.seam(c, bm, 3.0, 50); M.top_spec(c, bm, 72)
    # the centre grip rises into the body as a raised spine
    sp = M.m_rr((112, 40, 148, 110), 18)
    c.alpha_composite(M.shade(sp, tuple(min(255, int(v * 1.03)) for v in top[:3]) + (255,), gbot, box=(112, 40, 148, 110),
                              bevel=1.6, bevel_hi=70, bevel_lo=90, side=36, ao=3, ao_str=0.35))
    M.dpad(c, 56, 54, 36, ink)
    M.button(c, 130, 36, 5.2, (226, 60, 66))                                               # start
    M.stick(c, 130, 78, 12.5, (176, 178, 190, 255), ring=(70, 72, 86, 255), cap=(206, 208, 218, 255))
    M.button(c, 184, 68, 9.6, (62, 110, 232)); M.button(c, 167, 50, 9.6, (60, 190, 120))    # two large buttons
    cx, cy, dd = 214, 44, 11.5
    for (bx, by) in ((cx, cy - dd), (cx + dd, cy), (cx, cy + dd), (cx - dd, cy)):          # four small ones
        M.button(c, bx, by, 6.0, (242, 200, 64))
    return c


def render():
    return M.finish_art(art_n64(ACCENT), ACCENT)


def read_pak(path):
    b = open(path, "rb").read()
    magic, ver, count, total = struct.unpack_from("<4sIII", b, 0)
    if magic != b"LPAK" or ver != 1 or total != len(b): raise SystemExit("not a version-1 LPAK of the stated size: " + path)
    ents = []
    for i in range(count):
        name, typ, w, h, off, size, param, res, _ = struct.unpack_from("<16sIIIIIIII", b, 16 + 48 * i)
        ents.append((name.rstrip(b"\0").decode("ascii"), typ, w, h, param, res, b[off:off + size]))
    return ents


def write_pak(path, ents):
    a16 = M.align16
    off = a16(16 + 48 * len(ents)); table = b""; blobs = []
    for name, typ, w, h, param, res, data in ents:
        table += struct.pack("<16sIIIIIIII", name.encode("ascii"), typ, w, h, off, len(data), param, res, 0)
        blobs.append((off, data)); off = a16(off + len(data))
    with open(path, "wb") as f:
        f.write(struct.pack("<4sIII", b"LPAK", 1, len(ents), off)); f.write(table)
        f.write(b"\0" * (a16(16 + 48 * len(ents)) - (16 + 48 * len(ents))))
        for o, data in blobs:
            assert f.tell() == o
            f.write(data); f.write(b"\0" * (a16(o + len(data)) - (o + len(data))))
    return off


def add(src, dst):
    if os.path.abspath(src) == os.path.abspath(dst): raise SystemExit("refused: the output must be a different file")
    ents = read_pak(src); img = render()
    new = ("art_n64", 1, img.width, img.height, 0, 0, img.tobytes("raw", "BGRA"))
    had = any(e[0] == "art_n64" for e in ents)
    if had: out = [new if e[0] == "art_n64" else e for e in ents]
    else:
        at = max(i for i, e in enumerate(ents) if e[0].startswith("art_")) + 1     # after the last tile art
        out = ents[:at] + [new] + ents[at:]
    total = write_pak(dst, out)
    back = {e[0]: e for e in read_pak(dst)}
    same = all(back[e[0]] == e for e in ents if e[0] != "art_n64") and back["art_n64"] == new and len(back) == len(out)
    if not same: raise SystemExit("FAIL: the written pack does not carry every other entry unchanged")
    h = lambda p: hashlib.sha256(open(p, "rb").read()).hexdigest()
    print("pack in : %s  %d B  sha256 %s  (%d entries)" % (os.path.basename(src), os.path.getsize(src), h(src), len(ents)))
    print("pack out: %s  %d B  sha256 %s  (%d entries; art_n64 %s, %dx%d, %d B)" % (os.path.basename(dst), total, h(dst), len(out), "replaced" if had else "added", img.width, img.height, len(new[6])))
    print("verified: the other %d entries are byte-identical (fonts, tile arts, backdrop, sounds, music)" % (len(out) - 1))


def png(d):
    os.makedirs(d, exist_ok=True)
    img = render(); img.save(os.path.join(d, "art_n64.png"))
    arts = [(n, M.finish_art(b(a), a)) for n, a, b in M.CONSUMERS]
    arts.insert(3, ("art_n64", img))
    sheet = Image.new("RGBA", (len(arts) * 250 + 10, 185), (16, 24, 60, 255))
    for i, (n, im) in enumerate(arts): sheet.alpha_composite(im, (10 + i * 250, 10))
    sheet.convert("RGB").save(os.path.join(d, "tile_art_sheet.png"))
    print("wrote art_n64.png (%dx%d) and tile_art_sheet.png (%d arts) in %s" % (img.width, img.height, len(arts), d))


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--add", nargs=2, metavar=("IN", "OUT")); ap.add_argument("--png")
    a = ap.parse_args()
    if not a.add and not a.png: ap.print_help(); sys.exit(2)
    if a.png: png(a.png)
    if a.add: add(a.add[0], a.add[1])
