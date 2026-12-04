#!/usr/bin/env python3
"""LUAp0rt GUI V2 asset generator -> luaport_assets.pak

Everything produced here is ORIGINAL (procedural artwork, synthesized audio)
except the typeface, which is rasterized from an open-licensed font found on
the build machine (Ubuntu Sans, Ubuntu Font Licence 1.0; DejaVu Sans fallback,
Bitstream Vera licence). No third-party artwork, no console manufacturer
assets, no copyrighted audio.

The pack is uploaded to the console with the frozen, hardware-proven
tools/upload.py into /temp0 and read by the GUI at startup. It is NOT part of
the native .bin (the two-stage carrier maps a single 256 KB JIT slot).

PAK layout (little-endian, all offsets from file start, 16-byte aligned):
  header  : "LPAK" u32 version=1  u32 count  u32 total_size
  entries : count * 48 bytes
            char name[16] (NUL padded)
            u32 type      1=ARGB8888 image  2=ALPHA8 atlas  3=glyph table
                          4=PCM S16 stereo 48000 Hz
            u32 w, h      image/atlas size (0 otherwise)
            u32 offset, size
            u32 param     type3: glyph count; type4: 1 = loop
            u32 reserved
  glyph table record (24 bytes): u32 codepoint; u16 x,y,w,h (atlas px);
            s16 xoff, yoff (pen-relative, y down); u16 advance; u16 pad;
            u32 line_height (same in every record; first record also carries
            ascent in xoff? no -- ascent is stored in 'reserved' of the
            atlas entry: see write_font()).

Usage:  python3 mkassets.py --out ../../../build/guirev2/luaport_assets.pak
"""
import argparse, math, os, struct, array, random, wave
from PIL import Image, ImageDraw, ImageFilter, ImageFont, ImageChops

FONT_CANDIDATES = [
    ("/usr/share/fonts/truetype/ubuntu/UbuntuSans[wdth,wght].ttf", "Ubuntu Sans", True),
    ("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", "DejaVu Sans Bold", False),
]

# ----------------------------------------------------------------- helpers --
def load_font(px, weight):
    for path, name, variable in FONT_CANDIDATES:
        if not os.path.exists(path):
            continue
        f = ImageFont.truetype(path, px)
        if variable:
            try:
                f.set_variation_by_axes([100, weight])   # wdth, wght
            except Exception:
                try:
                    f.set_variation_by_name("Bold" if weight >= 600 else "Regular")
                except Exception:
                    pass
        return f, path
    raise SystemExit("no usable font found")

def lerp(a, b, t): return a + (b - a) * t
def clamp(v, lo, hi): return lo if v < lo else hi if v > hi else v

def vgrad(w, h, top, bot):
    img = Image.new("RGBA", (w, h))
    px = img.load()
    for y in range(h):
        t = y / max(1, h - 1)
        c = tuple(int(lerp(top[i], bot[i], t)) for i in range(4))
        for x in range(w):
            px[x, y] = c
    return img

def radial(w, h, cx, cy, r, inner, outer=(0, 0, 0, 0)):
    img = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    px = img.load()
    for y in range(max(0, cy - r), min(h, cy + r)):
        for x in range(max(0, cx - r), min(w, cx + r)):
            d = math.hypot(x - cx, y - cy) / r
            if d >= 1: continue
            t = (1 - d) ** 2
            px[x, y] = tuple(int(lerp(outer[i], inner[i], t)) for i in range(4))
    return img

def over(dst, src, pos=(0, 0)):
    dst.alpha_composite(src, dest=pos)

def rrect(draw, box, r, fill=None, outline=None, width=1):
    draw.rounded_rectangle(box, radius=r, fill=fill, outline=outline, width=width)

def shadowed(img, blur=14, offset=(0, 12), alpha=160):
    """Return img composited over its own soft drop shadow (larger canvas)."""
    pad = blur * 3
    w, h = img.size
    out = Image.new("RGBA", (w + pad * 2, h + pad * 2), (0, 0, 0, 0))
    a = img.split()[3].point(lambda v: v * alpha // 255)
    sh = Image.new("RGBA", img.size, (4, 6, 20, 0))
    sh.putalpha(a)
    sh = sh.filter(ImageFilter.GaussianBlur(blur))
    out.alpha_composite(sh, dest=(pad + offset[0], pad + offset[1]))
    out.alpha_composite(img, dest=(pad, pad))
    return out

def glossy_body(w, h, r, base, hi, lo):
    """Rounded body with vertical gradient + top gloss + bottom shade."""
    body = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    mask = Image.new("L", (w, h), 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, w - 1, h - 1), radius=r, fill=255)
    g = vgrad(w, h, hi, lo)
    body.paste(g, (0, 0), mask)
    gloss = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    gd = ImageDraw.Draw(gloss)
    gd.rounded_rectangle((6, 4, w - 7, h // 2), radius=r, fill=(255, 255, 255, 46))
    gloss = gloss.filter(ImageFilter.GaussianBlur(3))
    body.alpha_composite(gloss)
    edge = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    ImageDraw.Draw(edge).rounded_rectangle((0, 0, w - 1, h - 1), radius=r, outline=(255, 255, 255, 60), width=2)
    body.alpha_composite(edge)
    return body

def disc(img, cx, cy, r, color, hi=(255, 255, 255, 90)):
    d = ImageDraw.Draw(img)
    d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=color)
    d.ellipse((cx - r * 0.6, cy - r * 0.9, cx + r * 0.2, cy - r * 0.2), fill=hi)

def dpad(img, cx, cy, s, color):
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((cx - s // 6, cy - s // 2, cx + s // 6, cy + s // 2), radius=4, fill=color)
    d.rounded_rectangle((cx - s // 2, cy - s // 6, cx + s // 2, cy + s // 6), radius=4, fill=color)

# ------------------------------------------------------------ console art --
# REV3.12i addendum: the system-picker artwork is painted here as ORIGINAL
# procedural illustrations of generic controller / handheld silhouettes (no
# manufacturer assets, logos or scans). Everything is drawn at SS x the final
# size on a 260x150 design canvas and downsampled, so edges are anti-aliased;
# bodies get a vertical gradient, a top-left bevel, inner ambient occlusion, a
# soft gloss, and every control casts a small shadow. Colours are generic
# (purple handheld, grey/lavender pad, grey and black twin-grip pads, white
# pad with a window, indigo pad) and are not claimed to reproduce any product.
ART_W, ART_H = 240, 165   # == tile art box in the GUI: unfocused tiles blit 1:1 (fast path)
SS = 3                    # supersampling factor for the console art
DW, DH = 260, 150         # design canvas (pre-downsample), in design px

def S(v): return int(round(v * SS))
def sbox(b): return tuple(S(v) for v in b)
def dsize(): return (S(DW), S(DH))

def m_new(size=None): return Image.new("L", size or dsize(), 0)
def m_rr(box, r, size=None):
    m = m_new(size); ImageDraw.Draw(m).rounded_rectangle(sbox(box), radius=S(r), fill=255); return m
def m_ell(box, size=None):
    m = m_new(size); ImageDraw.Draw(m).ellipse(sbox(box), fill=255); return m
def m_poly(pts, size=None):
    m = m_new(size); ImageDraw.Draw(m).polygon([(S(x), S(y)) for x, y in pts], fill=255); return m
def m_rot_rr(cx, cy, w, h, r, angle, size=None):
    """rounded rect of w x h centred at (cx, cy), rotated by angle degrees (CCW)"""
    pad = S(max(w, h)) + 8
    t = Image.new("L", (pad, pad), 0)
    ImageDraw.Draw(t).rounded_rectangle((pad // 2 - S(w) / 2, pad // 2 - S(h) / 2, pad // 2 + S(w) / 2, pad // 2 + S(h) / 2), radius=S(r), fill=255)
    t = t.rotate(angle, resample=Image.BICUBIC, expand=False)
    m = m_new(size); m.paste(t, (S(cx) - pad // 2, S(cy) - pad // 2)); return m
def m_union(*ms):
    out = ms[0]
    for m in ms[1:]: out = ImageChops.lighter(out, m)
    return out
def m_sub(a, b): return ImageChops.subtract(a, b)
def m_inter(a, b): return ImageChops.darker(a, b)
def m_scale(m, k): return m.point(lambda v: min(255, int(v * k)))
def m_shift(m, dx, dy): return ImageChops.offset(m, S(dx), S(dy))

def grad_img(size, top, bot):
    g = Image.linear_gradient("L").resize(size)
    return Image.composite(Image.new("RGBA", size, bot), Image.new("RGBA", size, top), g)
def grad_box(size, box, top, bot):
    """vertical gradient spanning only the box's rows (used so a part's gradient covers the part, not the canvas)"""
    y0, y1 = S(box[1]), S(box[3]); h = max(1, y1 - y0)
    g = Image.new("L", size, 0); strip = Image.linear_gradient("L").resize((size[0], h)); g.paste(strip, (0, y0))
    g.paste(255, (0, y1, size[0], size[1]))
    return Image.composite(Image.new("RGBA", size, bot), Image.new("RGBA", size, top), g)
def solid(size, rgba, mask):
    """rgba colour through a mask: the mask is SCALED by the colour's alpha (putalpha would replace it)"""
    im = Image.new("RGBA", size, rgba[:3] + (255,)); a = rgba[3] if len(rgba) > 3 else 255
    im.putalpha(mask if a >= 255 else mask.point(lambda v: v * a // 255)); return im

def shade(mask, top, bot, box=None, bevel=4.0, bevel_hi=150, bevel_lo=130, side=70, ao=7.0, ao_str=0.5, gloss=None, gloss_a=56, rim=0):
    """Material pass on a silhouette: gradient fill, top-left bevel (light), bottom-right bevel (dark),
    inner ambient occlusion toward the edge, optional gloss region (a mask), optional light rim."""
    size = mask.size
    body = grad_box(size, box, top, bot) if box else grad_img(size, top, bot)
    body.putalpha(mask)
    blur = ImageFilter.GaussianBlur(S(1.2))
    hi = m_sub(mask, m_shift(mask, 0, bevel)).filter(blur); body.alpha_composite(solid(size, (255, 255, 255, bevel_hi), m_inter(hi, mask)))
    lo = m_sub(mask, m_shift(mask, 0, -bevel)).filter(blur); body.alpha_composite(solid(size, (0, 0, 20, bevel_lo), m_inter(lo, mask)))
    if side:
        l = m_sub(mask, m_shift(mask, bevel * 0.7, 0)).filter(blur); body.alpha_composite(solid(size, (255, 255, 255, side), m_inter(l, mask)))
        r = m_sub(mask, m_shift(mask, -bevel * 0.7, 0)).filter(blur); body.alpha_composite(solid(size, (0, 0, 20, side), m_inter(r, mask)))
    if ao:
        inner = mask.filter(ImageFilter.GaussianBlur(S(ao)))
        aom = m_inter(mask, ImageChops.invert(inner)); aom = m_scale(aom, ao_str)
        body.alpha_composite(solid(size, (0, 0, 24, 255), aom))
    if gloss is not None:
        gm = m_inter(mask, gloss).filter(ImageFilter.GaussianBlur(S(2.5)))
        body.alpha_composite(solid(size, (255, 255, 255, gloss_a), gm))
    if rim:
        edge = m_sub(mask, ImageChops.offset(mask, 0, 0).filter(ImageFilter.MinFilter(3)))
        body.alpha_composite(solid(size, (255, 255, 255, rim), edge))
    body.putalpha(mask)
    return body

def drop(dst, mask, dy=1.5, blur=2.0, a=120, dx=0.0):
    sh = solid(mask.size, (4, 6, 20, a), m_shift(mask, dx, dy).filter(ImageFilter.GaussianBlur(S(blur))))
    dst.alpha_composite(sh)

def part(dst, mask, top, bot, box=None, shadow=True, **kw):
    if shadow: drop(dst, mask, 1.2, 1.6, 110)
    dst.alpha_composite(shade(mask, top, bot, box=box, **kw))

def gloss_top(box, frac=0.48, inset=4):
    """gloss region: the upper part of a box, as a rounded shape"""
    x0, y0, x1, y1 = box; h = (y1 - y0) * frac
    return m_rr((x0 + inset, y0 + inset * 0.6, x1 - inset, y0 + h), min(h / 2, (x1 - x0) / 2) * 0.9)

def button(dst, cx, cy, r, rgb, hi=None, spec=True, concave=False):
    """round button: shaded disc (convex) or concave dish, specular dot, soft shadow"""
    box = (cx - r, cy - r, cx + r, cy + r); m = m_ell(box)
    top = tuple(min(255, int(c * 1.18 + 18)) for c in rgb[:3]) + (255,)
    bot = tuple(int(c * 0.66) for c in rgb[:3]) + (255,)
    if concave: top, bot = bot, top
    part(dst, m, top, bot, box=box, bevel=max(0.8, r * 0.16), bevel_hi=120, bevel_lo=110, side=40, ao=max(0.8, r * 0.25), ao_str=0.35)
    if spec and not concave:
        sm = m_ell((cx - r * 0.55, cy - r * 0.78, cx + r * 0.05, cy - r * 0.2)).filter(ImageFilter.GaussianBlur(S(0.6)))
        dst.alpha_composite(solid(dst.size, (255, 255, 255, 150), sm))

def stick(dst, cx, cy, r, rgb, ring=None, cap=None):
    """analog stick: dark well ring, shaded cap with a concave top dish"""
    ring = ring or tuple(int(c * 0.55) for c in rgb[:3]) + (255,)
    cap = cap or rgb
    m = m_ell((cx - r - 2.2, cy - r - 2.2, cx + r + 2.2, cy + r + 2.2))
    part(dst, m, ring, tuple(int(c * 0.8) for c in ring[:3]) + (255,), box=(cx - r - 2.2, cy - r - 2.2, cx + r + 2.2, cy + r + 2.2), bevel=1.0, side=30, ao=1.2, ao_str=0.5)
    button(dst, cx, cy, r, cap, spec=False)
    button(dst, cx, cy, r * 0.62, tuple(int(c * 0.9) for c in cap[:3]) + (255,), spec=False, concave=True)

def dpad(dst, cx, cy, s, rgb, notch=True):
    arm = s / 3.2
    m = m_union(m_rr((cx - arm / 2, cy - s / 2, cx + arm / 2, cy + s / 2), 1.6), m_rr((cx - s / 2, cy - arm / 2, cx + s / 2, cy + arm / 2), 1.6))
    top = tuple(min(255, int(c * 1.25 + 10)) for c in rgb[:3]) + (255,)
    bot = tuple(int(c * 0.72) for c in rgb[:3]) + (255,)
    part(dst, m, top, bot, box=(cx - s / 2, cy - s / 2, cx + s / 2, cy + s / 2), bevel=1.3, bevel_hi=130, bevel_lo=120, side=50, ao=1.4, ao_str=0.45)
    # centre dimple
    d = m_ell((cx - arm * 0.36, cy - arm * 0.36, cx + arm * 0.36, cy + arm * 0.36))
    dst.alpha_composite(solid(dst.size, (0, 0, 16, 70), d.filter(ImageFilter.GaussianBlur(S(0.5)))))
    if notch:   # pressed arrow marks
        k = s / 2 - arm * 0.55; t = arm * 0.22
        for (px, py, pts) in ((cx, cy - k, [(cx, cy - k - t), (cx - t, cy - k + t * 0.6), (cx + t, cy - k + t * 0.6)]),
                              (cx, cy + k, [(cx, cy + k + t), (cx - t, cy + k - t * 0.6), (cx + t, cy + k - t * 0.6)]),
                              (cx - k, cy, [(cx - k - t, cy), (cx - k + t * 0.6, cy - t), (cx - k + t * 0.6, cy + t)]),
                              (cx + k, cy, [(cx + k + t, cy), (cx + k - t * 0.6, cy - t), (cx + k - t * 0.6, cy + t)])):
            dst.alpha_composite(solid(dst.size, (0, 0, 16, 60), m_poly(pts)))

def pill(dst, box, rgb, angle=0.0):
    x0, y0, x1, y1 = box
    m = m_rot_rr((x0 + x1) / 2, (y0 + y1) / 2, x1 - x0, y1 - y0, (y1 - y0) / 2, angle) if angle else m_rr(box, (y1 - y0) / 2)
    top = tuple(min(255, int(c * 1.2 + 8)) for c in rgb[:3]) + (255,)
    bot = tuple(int(c * 0.72) for c in rgb[:3]) + (255,)
    part(dst, m, top, bot, box=box, bevel=0.9, side=30, ao=0.8, ao_str=0.4)

def screen(dst, bezel_box, bezel_rgb, scr_box, scr_top, scr_bot, r=6, glint=True):
    bm = m_rr(bezel_box, r)
    part(dst, bm, bezel_rgb, tuple(int(c * 0.75) for c in bezel_rgb[:3]) + (255,), box=bezel_box, bevel=1.6, bevel_hi=60, bevel_lo=160, side=30, ao=2.0, ao_str=0.5)
    sm = m_rr(scr_box, max(1.5, r * 0.4))
    scr = grad_box(dst.size, scr_box, scr_top, scr_bot); scr.putalpha(sm)
    # inner shadow from the bezel lip
    lip = m_sub(sm, m_shift(sm, 0, 1.4)).filter(ImageFilter.GaussianBlur(S(0.8)))
    scr.alpha_composite(solid(dst.size, (0, 0, 10, 150), m_inter(lip, sm)))
    dst.alpha_composite(scr)
    if glint:
        x0, y0, x1, y1 = scr_box; w, h = x1 - x0, y1 - y0
        g = m_inter(sm, m_poly([(x0, y0), (x0 + w * 0.62, y0), (x0 + w * 0.3, y0 + h), (x0, y0 + h)]))
        dst.alpha_composite(solid(dst.size, (255, 255, 255, 38), g))
        g2 = m_inter(sm, m_poly([(x0 + w * 0.66, y0), (x0 + w * 0.74, y0), (x0 + w * 0.42, y0 + h), (x0 + w * 0.34, y0 + h)]))
        dst.alpha_composite(solid(dst.size, (255, 255, 255, 26), g2))

def symbol(dst, cx, cy, r, kind, rgb, w=1.5):
    """PlayStation-style symbol glyph on a button: triangle / circle / cross / square outlines"""
    d = ImageDraw.Draw(dst); c = rgb[:3] + (255,); lw = S(w)
    if kind == "tri":
        pts = [(cx, cy - r), (cx - r * 0.9, cy + r * 0.62), (cx + r * 0.9, cy + r * 0.62)]
        d.line([(S(x), S(y)) for x, y in pts + [pts[0]]], fill=c, width=lw, joint="curve")
    elif kind == "circ":
        d.ellipse(sbox((cx - r, cy - r, cx + r, cy + r)), outline=c, width=lw)
    elif kind == "cross":
        d.line([S(cx - r), S(cy - r), S(cx + r), S(cy + r)], fill=c, width=lw); d.line([S(cx - r), S(cy + r), S(cx + r), S(cy - r)], fill=c, width=lw)
    elif kind == "square":
        d.rectangle(sbox((cx - r, cy - r, cx + r, cy + r)), outline=c, width=lw)

def body_canvas(): return Image.new("RGBA", dsize(), (0, 0, 0, 0))

def shoulders(dst, boxes, rgb):
    """shoulder buttons peeking above the top edge (drawn before the body)"""
    for b in boxes:
        m = m_rr(b, (b[3] - b[1]) / 2)
        part(dst, m, tuple(min(255, int(c * 1.15 + 6)) for c in rgb[:3]) + (255,), tuple(int(c * 0.7) for c in rgb[:3]) + (255,), box=b, bevel=1.2, side=30, ao=1.0, ao_str=0.4, shadow=False)

def grille(dst, pts, r, rgb):
    for (x, y) in pts:
        m = m_ell((x - r, y - r, x + r, y + r))
        dst.alpha_composite(solid(dst.size, rgb[:3] + (255,), m))
        hi = m_sub(m, m_shift(m, 0, -0.5)).filter(ImageFilter.GaussianBlur(S(0.3)))
        dst.alpha_composite(solid(dst.size, (255, 255, 255, 90), hi))

def outline(dst, mask, a=96, rgb=(8, 10, 28)):
    """thin dark silhouette edge: separates the body from the tile surface"""
    edge = m_sub(mask, mask.filter(ImageFilter.MinFilter(5)))
    dst.alpha_composite(solid(dst.size, rgb + (a,), edge))

def seam(dst, mask, inset=3.2, a=54):
    """moulded face inset: a thin darker contour just inside the silhouette, with a lighter line beneath it"""
    k = 2 * S(inset) + 1
    er = mask.filter(ImageFilter.MinFilter(k if k % 2 else k + 1))
    line = m_sub(er, er.filter(ImageFilter.MinFilter(3)))
    dst.alpha_composite(solid(dst.size, (6, 8, 24, a), line))
    dst.alpha_composite(solid(dst.size, (255, 255, 255, a // 2), m_shift(line, 0, 0.7)))

def top_spec(dst, mask, a=70):
    """specular line along the top of a body (hard plastic)"""
    band = m_sub(mask, m_shift(mask, 0, 1.4)).filter(ImageFilter.GaussianBlur(S(0.5)))
    dst.alpha_composite(solid(dst.size, (255, 255, 255, a), m_inter(band, mask)))

def slot_grille(dst, cx, cy, n, length, angle, step, rgb):
    """angled speaker slots"""
    for i in range(n):
        x = cx + i * step; m = m_rot_rr(x, cy, 2.4, length, 1.2, angle)
        dst.alpha_composite(solid(dst.size, rgb + (255,), m))
        hi = m_sub(m, m_shift(m, 0.6, 0.6)).filter(ImageFilter.GaussianBlur(S(0.3)))
        dst.alpha_composite(solid(dst.size, (255, 255, 255, 70), hi))

def art_gba(accent):
    """landscape handheld with the two tall rounded grip lobes and the lower middle section, central
    3:2 screen in a dark bezel, cross pad left, two diagonal round buttons right, two angled pills under
    the screen, shoulder buttons on the top corners, angled speaker slots bottom right, power light"""
    c = body_canvas()
    shoulders(c, ((20, 4, 90, 18), (170, 4, 240, 18)), (70, 48, 164))
    body_box = (10, 10, 250, 142)
    bm = m_union(m_ell((10, 10, 108, 142)), m_ell((152, 10, 250, 142)), m_rr((60, 16, 200, 132), 26))
    part(c, bm, (142, 118, 240, 255), (82, 60, 176, 255), box=body_box, bevel=4.5, bevel_hi=150, bevel_lo=140, side=80, ao=8, ao_str=0.55,
         gloss=gloss_top(body_box, 0.44, 8), gloss_a=46, shadow=False)
    outline(c, bm, 110); seam(c, bm, 3.4, 60); top_spec(c, bm, 80)
    low = m_inter(bm, m_rr((0, 96, 260, 150), 2)); c.alpha_composite(solid(c.size, (30, 18, 90, 70), low.filter(ImageFilter.GaussianBlur(S(3)))))
    # bezel with a slightly raised lip, 3:2 display (wider: the screen dominates the real unit)
    screen(c, (70, 24, 190, 110), (22, 22, 36, 255), (80, 36, 180, 100), (70, 116, 212, 255), (18, 34, 92, 255), r=6)
    dpad(c, 40, 70, 34, (38, 38, 58))
    button(c, 218, 56, 9.5, (46, 46, 70)); button(c, 198, 74, 9.5, (46, 46, 70))
    pill(c, (104, 112, 124, 118), (44, 44, 66), angle=-25); pill(c, (132, 112, 152, 118), (44, 44, 66), angle=-25)
    slot_grille(c, 212, 110, 6, 14, -55, 5, (52, 36, 126))
    button(c, 60, 38, 1.7, (120, 240, 140), spec=False)
    return c

def art_snes(accent):
    """two round ends joined by a lower middle (concave top edge), light grey face with the darker grey lower
    section, cross pad left, two concave lavender and two convex purple buttons right, two angled pills centre,
    shoulder buttons on the ends"""
    c = body_canvas()
    shoulders(c, ((34, 22, 100, 36), (160, 22, 226, 36)), (170, 172, 192))
    body_box = (12, 30, 248, 126)
    bm = m_union(m_ell((12, 30, 108, 126)), m_ell((152, 30, 248, 126)), m_rr((58, 40, 202, 120), 16))
    part(c, bm, (232, 234, 242, 255), (190, 194, 210, 255), box=body_box, bevel=4.2, bevel_hi=150, bevel_lo=130, side=70, ao=8, ao_str=0.5,
         gloss=gloss_top(body_box, 0.42, 8), gloss_a=44, shadow=False)
    low = m_inter(bm, m_rr((0, 84, 260, 150), 2))
    c.alpha_composite(shade(low, (182, 184, 202, 255), (146, 148, 168, 255), box=(12, 84, 248, 126), bevel=2.0, bevel_hi=100, bevel_lo=120, side=40, ao=6, ao_str=0.45))
    outline(c, bm, 90); seam(c, bm, 3.0, 50); top_spec(c, bm, 70)
    dpad(c, 62, 76, 38, (64, 66, 86))
    cx, cy, dd = 198, 76, 20
    button(c, cx, cy - dd, 9.5, (184, 176, 228), concave=True); button(c, cx - dd, cy, 9.5, (184, 176, 228), concave=True)
    button(c, cx + dd, cy, 9.5, (104, 80, 196)); button(c, cx, cy + dd, 9.5, (104, 80, 196))
    pill(c, (112, 84, 134, 92), (88, 88, 110), angle=-28); pill(c, (140, 84, 162, 92), (88, 88, 110), angle=-28)
    return c

def art_pad(accent, dark=False):
    """twin-grip pad: round cross-pad lobe left and button lobe right joined by a lower centre, two long grips
    angled outward, two analog sticks low centre, select/start pills, mode light, shoulder buttons"""
    c = body_canvas()
    if dark: top, bot, gtop, gbot, ink, btn, shb, ocol = (62, 64, 80, 255), (22, 22, 32, 255), (56, 58, 74, 255), (18, 18, 26, 255), (30, 30, 42), (42, 42, 56), (36, 36, 50), (0, 0, 0)
    else:    top, bot, gtop, gbot, ink, btn, shb, ocol = (206, 210, 222, 255), (150, 154, 172, 255), (196, 200, 212, 255), (134, 138, 158, 255), (60, 62, 82), (86, 88, 106), (150, 154, 170), (8, 10, 28)
    shoulders(c, ((34, 20, 92, 32), (168, 20, 226, 32)), shb)
    gl = m_rot_rr(56, 108, 48, 114, 24, 19); gr = m_rot_rr(204, 108, 48, 114, 24, -19)
    grips = m_union(gl, gr)
    part(c, grips, gtop, gbot, box=(10, 52, 250, 150), bevel=3.4, bevel_hi=120, bevel_lo=130, side=60, ao=6, ao_str=0.5, shadow=False)
    outline(c, grips, 90, ocol); seam(c, grips, 3.0, 46)
    body_box = (16, 26, 244, 104)
    bm = m_union(m_ell((16, 26, 112, 104)), m_ell((148, 26, 244, 104)), m_rr((64, 32, 196, 96), 22))
    part(c, bm, top, bot, box=body_box, bevel=4.0, bevel_hi=150, bevel_lo=130, side=70, ao=7, ao_str=0.5, gloss=gloss_top(body_box, 0.44, 8), gloss_a=44 if not dark else 32, shadow=False)
    outline(c, bm, 90, ocol); seam(c, bm, 3.0, 50 if not dark else 70); top_spec(c, bm, 70 if not dark else 90)
    # raised round pads under the cross pad and the buttons
    for (px, py) in ((64, 62), (196, 62)):
        m = m_ell((px - 30, py - 30, px + 30, py + 30))
        c.alpha_composite(shade(m, tuple(min(255, int(v * 1.04)) for v in top[:3]) + (255,), tuple(int(v * 0.96) for v in bot[:3]) + (255,), box=(px - 30, py - 30, px + 30, py + 30), bevel=1.4, bevel_hi=70, bevel_lo=90, side=30, ao=3, ao_str=0.35))
    dpad(c, 64, 62, 36, ink)
    cx, cy, dd = 196, 62, 19
    for (bx, by, kind, col) in ((cx, cy - dd, "tri", (74, 211, 160)), (cx + dd, cy, "circ", (232, 72, 76)), (cx, cy + dd, "cross", (74, 108, 240)), (cx - dd, cy, "square", (232, 96, 206))):
        button(c, bx, by, 9, btn, spec=not dark); symbol(c, bx, by, 4.2, kind, col, 1.6)
    stick(c, 104, 100, 13, (92, 94, 114, 255) if not dark else (44, 44, 58, 255))
    stick(c, 156, 100, 13, (92, 94, 114, 255) if not dark else (44, 44, 58, 255))
    pill(c, (108, 54, 124, 60), ink); pill(c, (136, 54, 152, 60), ink)
    button(c, 130, 76, 3.6, (120, 122, 140) if not dark else (70, 70, 86), spec=False)
    button(c, 130, 67, 1.6, (230, 60, 70), spec=False)
    return c

def art_dreamcast(accent):
    """white pad: wide flat top with the memory-unit window module at the centre, stick above the cross pad on the
    left, four coloured buttons right, start button, short outward grips, cable boot at the bottom centre"""
    c = body_canvas()
    gl = m_rot_rr(62, 108, 54, 82, 27, 12); gr = m_rot_rr(198, 108, 54, 82, 27, -12)
    grips = m_union(gl, gr)
    part(c, grips, (222, 226, 236, 255), (168, 174, 194, 255), box=(16, 62, 244, 150), bevel=3.4, bevel_hi=120, bevel_lo=130, side=60, ao=6, ao_str=0.5, shadow=False)
    outline(c, grips, 80)
    body_box = (14, 18, 246, 110)
    bm = m_union(m_rr(body_box, 36), m_ell((14, 22, 112, 110)), m_ell((148, 22, 246, 110)))
    part(c, bm, (242, 244, 250, 255), (192, 196, 212, 255), box=body_box, bevel=4.2, bevel_hi=150, bevel_lo=130, side=70, ao=7, ao_str=0.5, gloss=gloss_top(body_box, 0.42, 8), gloss_a=44, shadow=False)
    outline(c, bm, 80); seam(c, bm, 3.0, 44); top_spec(c, bm, 70)
    pill(c, (122, 108, 138, 124), (74, 76, 94))                                     # cable boot
    screen(c, (104, 10, 156, 56), (138, 142, 160, 255), (112, 18, 148, 48), (168, 206, 222, 255), (104, 150, 184, 255), r=8)
    stick(c, 60, 50, 13, (200, 204, 218, 255), ring=(152, 156, 174, 255))
    dpad(c, 64, 90, 30, (64, 66, 86))
    cx, cy, dd = 198, 68, 17
    button(c, cx, cy - dd, 8.5, (74, 211, 160)); button(c, cx + dd, cy, 8.5, (74, 108, 240))
    button(c, cx, cy + dd, 8.5, (232, 72, 76)); button(c, cx - dd, cy, 8.5, (242, 200, 74))
    button(c, 130, 84, 5.2, (180, 184, 202))
    return c

def art_gamecube(accent):
    """indigo pad: large round left lobe with the grey stick in an octagonal gate and the small cross pad, a narrow
    waist, right lobe with the big green button, small red button, two grey bean buttons and the yellow sub-stick,
    long grips, grey shoulders and the purple trigger on the top right"""
    c = body_canvas()
    shoulders(c, ((28, 22, 92, 34), (168, 22, 232, 34)), (190, 190, 214))
    zb = m_rr((180, 12, 224, 24), 5); part(c, zb, (122, 106, 232, 255), (72, 60, 172, 255), box=(180, 12, 224, 24), bevel=1.0, side=20, ao=0.8, shadow=False)
    gl = m_rot_rr(56, 106, 46, 94, 23, 16); gr = m_rot_rr(204, 106, 46, 94, 23, -16)
    grips = m_union(gl, gr)
    part(c, grips, (98, 88, 224, 255), (52, 44, 158, 255), box=(10, 58, 250, 150), bevel=3.2, bevel_hi=120, bevel_lo=130, side=60, ao=6, ao_str=0.5, shadow=False)
    outline(c, grips, 90)
    body_box = (12, 24, 248, 108)
    bm = m_union(m_ell((12, 24, 112, 108)), m_ell((148, 24, 248, 108)), m_rr((66, 44, 194, 100), 20))
    part(c, bm, (114, 104, 242, 255), (62, 54, 174, 255), box=body_box, bevel=4.0, bevel_hi=150, bevel_lo=130, side=70, ao=7, ao_str=0.5, gloss=gloss_top(body_box, 0.44, 8), gloss_a=42, shadow=False)
    outline(c, bm, 90); seam(c, bm, 3.0, 56); top_spec(c, bm, 76)
    oct_pts = [(58 + 18 * math.cos(a), 56 + 18 * math.sin(a)) for a in [math.pi / 8 + i * math.pi / 4 for i in range(8)]]
    gate = m_poly(oct_pts); gate_in = m_ell((58 - 15, 56 - 15, 58 + 15, 56 + 15))
    c.alpha_composite(solid(c.size, (34, 30, 80, 255), m_sub(gate, gate_in)))
    stick(c, 58, 56, 12.5, (204, 206, 226, 255), ring=(60, 56, 110, 255))
    dpad(c, 76, 94, 22, (46, 44, 86))
    button(c, 196, 64, 16, (74, 211, 160)); button(c, 176, 80, 8, (232, 72, 76))
    for (bx, by, w, h, ang) in ((222, 62, 10, 24, 12), (196, 38, 24, 10, -12)):
        m = m_rot_rr(bx, by, w, h, min(w, h) / 2, ang)
        part(c, m, (228, 230, 242, 255), (170, 174, 198, 255), box=(bx - 12, by - 12, bx + 12, by + 12), bevel=1.0, side=30, ao=1.2, ao_str=0.4)
    stick(c, 180, 102, 8.5, (244, 204, 80, 255), ring=(60, 56, 110, 255), cap=(244, 204, 80, 255))
    button(c, 130, 62, 5.5, (196, 198, 220))
    return c

def art_settings(accent):
    """bevelled gear: eight teeth, satin ring, dark hub with an accent ring"""
    size = (S(200), S(200)); cx = cy = 100
    def ell(r): return m_ell((cx - r, cy - r, cx + r, cy + r), size)
    teeth = m_new(size)
    for i in range(8):
        a = i * 45
        teeth = m_union(teeth, m_rot_rr(cx + 68 * math.cos(math.radians(a)), cy + 68 * math.sin(math.radians(a)), 30, 30, 7, a, size))
    gear = m_sub(m_union(ell(66), teeth), ell(34))
    c = Image.new("RGBA", size, (0, 0, 0, 0))
    drop(c, gear, 2.0, 2.4, 120)
    c.alpha_composite(shade(gear, (240, 242, 250, 255), (168, 174, 200, 255), bevel=4.0, bevel_hi=150, bevel_lo=130, side=70, ao=6, ao_str=0.5,
                            gloss=m_inter(gear, m_rr((cx - 80, cy - 84, cx + 80, cy - 10), 40, size)), gloss_a=40))
    hub = m_sub(ell(34), ell(30)); c.alpha_composite(solid(size, (14, 18, 44, 255), ell(34)))
    c.alpha_composite(solid(size, (0, 0, 20, 160), m_sub(ell(34), ell(28)).filter(ImageFilter.GaussianBlur(S(1.2)))))
    ring = m_sub(ell(24), ell(19)); c.alpha_composite(solid(size, accent[:3] + (255,), ring))
    c.alpha_composite(solid(size, (255, 255, 255, 60), m_sub(ring, m_shift(ring, 0, 1.2))))
    return c

def finish_art(body, accent):
    """Downsample the supersampled body, centre it on the ART canvas with accent under-glow + drop shadow."""
    body = body.resize((body.width // SS, body.height // SS), Image.LANCZOS)
    canvas = Image.new("RGBA", (ART_W, ART_H), (0, 0, 0, 0))
    glow = radial(ART_W, ART_H, ART_W // 2, ART_H // 2 + 8, 112, accent[:3] + (110,))
    canvas.alpha_composite(glow)
    # bodies are drawn ~250 px wide; fit them into the art box at ~0.78x
    sh = shadowed(body, blur=10, offset=(0, 10), alpha=150)
    scale = min((ART_W - 8) / sh.width, (ART_H - 8) / sh.height, 1.0)
    if scale < 1.0:
        sh = sh.resize((max(1, int(sh.width * scale)), max(1, int(sh.height * scale))), Image.LANCZOS)
    canvas.alpha_composite(sh, dest=((ART_W - sh.width) // 2, (ART_H - sh.height) // 2 - 2))
    return canvas

CONSUMERS = [  # name, accent (matches g_consumers), builder
    ("art_gba",  (138, 107, 255, 255), art_gba),
    ("art_snes", (160, 112, 255, 255), art_snes),
    ("art_ps1",  (154, 164, 200, 255), lambda a: art_pad(a, dark=False)),
    ("art_ps2",  (89, 197, 255, 255),  lambda a: art_pad(a, dark=True)),
    ("art_dc",   (242, 180, 90, 255),  art_dreamcast),
    ("art_gc",   (122, 124, 255, 255), art_gamecube),
    ("art_sys",  (144, 153, 201, 255), art_settings),
]

# --------------------------------------------------------------- backdrop --
def backdrop(w=960, h=540, seed=7):
    img = vgrad(w, h, (6, 8, 24, 255), (12, 21, 56, 255))
    rnd = random.Random(seed)
    for _ in range(7):   # soft nebula blobs
        cx, cy = rnd.randint(0, w), rnd.randint(0, h)
        r = rnd.randint(140, 320)
        col = rnd.choice([(106, 60, 255), (60, 58, 150), (160, 112, 255), (74, 140, 255)])
        img.alpha_composite(radial(w, h, cx, cy, r, col + (70,)))
    streak = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    sd = ImageDraw.Draw(streak)
    pts = [(int(430 + k * 12.5), int(18 + (k * k * 150) / (43 * 43))) for k in range(44)]
    sd.line(pts, fill=(176, 160, 255, 120), width=6)
    streak = streak.filter(ImageFilter.GaussianBlur(5))
    img.alpha_composite(streak)
    stars = Image.new("RGBA", (w, h), (0, 0, 0, 0)); st = ImageDraw.Draw(stars)
    for _ in range(140):
        x, y, r = rnd.randint(0, w - 1), rnd.randint(0, h // 2 + 100), rnd.choice([0, 0, 1, 1, 2])
        st.ellipse((x - r, y - r, x + r, y + r), fill=(240, 244, 255, rnd.randint(70, 170)))
    img.alpha_composite(stars)
    return img

# ------------------------------------------------------------------ fonts --
ASCII = [chr(c) for c in range(32, 127)]

def build_font(px, weight, name):
    font, path = load_font(px, weight)
    ascent, descent = font.getmetrics()
    line_h = ascent + descent
    cells = []
    for ch in ASCII:
        bbox = font.getbbox(ch)           # (x0, y0, x1, y1) relative to pen origin
        adv = font.getlength(ch)
        cells.append((ch, bbox, adv))
    # pack rows
    atlas_w = 1024
    x = y = 0; row_h = 0; placed = []
    for ch, (x0, y0, x1, y1), adv in cells:
        gw, gh = max(1, x1 - x0 + 2), max(1, y1 - y0 + 2)
        if x + gw > atlas_w:
            x = 0; y += row_h + 1; row_h = 0
        placed.append((ch, x, y, gw, gh, x0 - 1, y0 - 1, adv))
        x += gw + 1; row_h = max(row_h, gh)
    atlas_h = y + row_h + 2
    atlas = Image.new("L", (atlas_w, atlas_h), 0)
    d = ImageDraw.Draw(atlas)
    glyphs = []
    for ch, ax, ay, gw, gh, xoff, yoff, adv in placed:
        d.text((ax - xoff, ay - yoff), ch, font=font, fill=255)
        glyphs.append((ord(ch), ax, ay, gw, gh, xoff, yoff, int(round(adv))))
    return atlas, glyphs, line_h, ascent, path

# ------------------------------------------------------------------ audio --
SR = 48000

def synth(seconds, fn):
    n = int(SR * seconds)
    out = array.array("h")
    for i in range(n):
        t = i / SR
        l, r = fn(t, i, n)
        out.append(int(clamp(l, -1, 1) * 32000)); out.append(int(clamp(r, -1, 1) * 32000))
    return out

def env_ad(t, a, d):
    if t < a: return t / a
    return max(0.0, 1 - (t - a) / d)

def sfx_tick():
    def f(t, i, n):
        e = env_ad(t, 0.002, 0.06)
        s = math.sin(2 * math.pi * 1760 * t) * 0.35 + math.sin(2 * math.pi * 2640 * t) * 0.15
        return s * e * 0.5, s * e * 0.5
    return synth(0.07, f)

def sfx_confirm():
    def f(t, i, n):
        e = env_ad(t, 0.004, 0.22)
        fr = 660 if t < 0.09 else 990
        s = math.sin(2 * math.pi * fr * t) * 0.5 + math.sin(2 * math.pi * fr * 2 * t) * 0.12
        return s * e * 0.55, s * e * 0.55
    return synth(0.26, f)

def sfx_back():
    def f(t, i, n):
        e = env_ad(t, 0.004, 0.2)
        fr = 760 - 420 * (t / 0.22)
        s = math.sin(2 * math.pi * fr * t) * 0.5
        return s * e * 0.5, s * e * 0.5
    return synth(0.24, f)

def sfx_whoosh():
    rnd = random.Random(3); state = [0.0, 0.0]
    def f(t, i, n):
        e = env_ad(t, 0.08, 0.3)
        w = rnd.uniform(-1, 1)
        k = 0.12 + 0.7 * (t / 0.4)          # opening low-pass
        state[0] += k * (w - state[0]); state[1] += k * (state[0] - state[1])
        pan = 0.5 + 0.5 * math.sin(t * 8)
        return state[1] * e * 0.9 * (1 - pan), state[1] * e * 0.9 * pan
    return synth(0.42, f)

def music_ambient(seconds=24.0):
    """Original ambient pad: slow detuned sines on a I-V-vi-IV drift with a
    gentle LFO and stereo width. Loops seamlessly (phase-aligned to length)."""
    n = int(SR * seconds)
    chords = [(130.81, 196.00, 329.63), (98.00, 146.83, 246.94), (110.00, 164.81, 261.63), (87.31, 130.81, 220.00)]
    seg = n // len(chords)
    out = array.array("h")
    two_pi = 2 * math.pi
    for i in range(n):
        t = i / SR
        ci = min(len(chords) - 1, i // seg)
        pos = (i - ci * seg) / seg
        fade = min(1.0, pos * 6, (1 - pos) * 6)         # cross-fade at chord edges
        l = r = 0.0
        for k, f0 in enumerate(chords[ci]):
            det = 1.0 + 0.0015 * (k - 1)
            lfo = 0.5 + 0.5 * math.sin(two_pi * 0.11 * t + k)
            a = (0.16 - 0.03 * k) * (0.6 + 0.4 * lfo)
            l += math.sin(two_pi * f0 * det * t) * a
            r += math.sin(two_pi * f0 / det * t + 0.7) * a
        shimmer = math.sin(two_pi * 523.25 * t) * 0.02 * (0.5 + 0.5 * math.sin(two_pi * 0.07 * t))
        l += shimmer; r += shimmer
        g = fade * (1 - 0.5 * min(t / 2.0, 1.0) * 0)
        out.append(int(clamp(l * g, -1, 1) * 22000)); out.append(int(clamp(r * g, -1, 1) * 22000))
    return out

# ---------------------------------------------------- operator music (WAV) --
def load_music_wav(path, loop_xfade_s=1.5):
    """Reads a PCM WAV (16-bit, mono or stereo, any rate), converts to 48 kHz
    stereo S16 (linear resample), and bakes a seamless loop: the last
    `loop_xfade_s` seconds are cross-faded into the first, and the first
    `loop_xfade_s` seconds are dropped, so frame 0 is exactly where the tail
    lands. Returns an array('h') of interleaved frames."""
    with wave.open(path, "rb") as w:
        ch, sw, sr, n = w.getnchannels(), w.getsampwidth(), w.getframerate(), w.getnframes()
        raw = w.readframes(n)
    if sw != 2:
        raise SystemExit(f"music WAV must be 16-bit PCM (got {sw*8}-bit)")
    src = array.array("h"); src.frombytes(raw)
    if ch == 1:
        st = array.array("h")
        for v in src: st.append(v); st.append(v)
        src = st
    elif ch != 2:
        raise SystemExit(f"music WAV must be mono or stereo (got {ch} ch)")
    nin = len(src) // 2
    if sr != SR:
        nout = int(nin * SR / sr)
        out = array.array("h")
        step = sr / SR
        for i in range(nout):
            p = i * step; j = int(p); t = p - j
            if j + 1 >= nin: j = nin - 2; t = 1.0
            l = src[2*j] + (src[2*j+2] - src[2*j]) * t
            r = src[2*j+1] + (src[2*j+3] - src[2*j+1]) * t
            out.append(int(l)); out.append(int(r))
        src = out; nin = nout
    K = min(int(loop_xfade_s * SR), nin // 4)
    y = array.array("h", src[2*K:])            # drop the head K frames
    ny = len(y) // 2
    for i in range(K):                          # tail of y <- blend(tail, original head)
        t = (i + 1) / K
        ti = ny - K + i
        for c in range(2):
            a = y[2*ti + c]; b = src[2*i + c]
            y[2*ti + c] = int(clamp((a * (1 - t) + b * t) / 32768.0, -1, 1) * 32767)
    return y, sr, ch, nin

# ------------------------------------------------------------------- pack --
def align16(n): return (n + 15) & ~15

MUSIC_WAV = None   # set from --music

def build_pack(out_path):
    entries = []   # (name, type, w, h, param, reserved, bytes)
    # fonts
    for px, weight, name in ((56, 700, "font_title"), (34, 700, "font_tile"),
                             (26, 500, "font_ui"), (20, 400, "font_small")):
        atlas, glyphs, line_h, ascent, path = build_font(px, weight, name)
        entries.append((name, 2, atlas.width, atlas.height, line_h, ascent, atlas.tobytes()))
        gt = b"".join(struct.pack("<IHHHHhhHHI", cp, x, y, w, h, xo, yo, adv, 0, line_h)
                      for cp, x, y, w, h, xo, yo, adv in glyphs)
        entries.append((name + "_g", 3, 0, 0, len(glyphs), 0, gt))
        print(f"font {name}: {os.path.basename(path)} {px}px wght{weight} atlas {atlas.width}x{atlas.height} glyphs {len(glyphs)} line_h {line_h}")
    # console art
    for name, accent, builder in CONSUMERS:
        img = finish_art(builder(accent), accent)
        entries.append((name, 1, img.width, img.height, 0, 0, img.tobytes("raw", "BGRA")))
        print(f"art  {name}: {img.width}x{img.height}")
    # backdrop
    bd = backdrop()
    entries.append(("backdrop", 1, bd.width, bd.height, 0, 0, bd.tobytes("raw", "BGRA")))
    print(f"art  backdrop: {bd.width}x{bd.height}")
    # audio
    for name, fn, loop in (("sfx_tick", sfx_tick, 0), ("sfx_confirm", sfx_confirm, 0),
                           ("sfx_back", sfx_back, 0), ("sfx_whoosh", sfx_whoosh, 0)):
        pcm = fn()
        entries.append((name, 4, 0, 0, loop, 0, pcm.tobytes()))
        print(f"pcm  {name}: {len(pcm)//2} frames ({len(pcm)//2/SR:.2f} s)")
    if MUSIC_WAV:
        pcm, sr, ch, nin = load_music_wav(MUSIC_WAV)
        entries.append(("music_ambient", 4, 0, 0, 1, 0, pcm.tobytes()))
        print(f"pcm  music_ambient: OPERATOR TRACK {os.path.basename(MUSIC_WAV)} "
              f"({sr} Hz {ch}ch {nin} frames) -> 48 kHz stereo {len(pcm)//2} frames "
              f"({len(pcm)//2/SR:.2f} s), 1.5 s loop cross-fade baked")
    else:
        pcm = music_ambient()
        entries.append(("music_ambient", 4, 0, 0, 1, 0, pcm.tobytes()))
        print(f"pcm  music_ambient: synthesized {len(pcm)//2} frames ({len(pcm)//2/SR:.2f} s)")
    # layout
    hdr = 16; tbl = 48 * len(entries)
    off = align16(hdr + tbl)
    blobs = []; table = b""
    for name, typ, w, h, param, reserved, data in entries:
        table += struct.pack("<16sIIIIIIII", name.encode("ascii"), typ, w, h, off, len(data), param, reserved, 0)
        blobs.append((off, data)); off = align16(off + len(data))
    total = off
    with open(out_path, "wb") as f:
        f.write(struct.pack("<4sIII", b"LPAK", 1, len(entries), total))
        f.write(table)
        f.write(b"\0" * (align16(hdr + tbl) - (hdr + tbl)))
        for o, data in blobs:
            assert f.tell() == o, (f.tell(), o)
            f.write(data); f.write(b"\0" * (align16(o + len(data)) - (o + len(data))))
    print(f"wrote {out_path}: {total} bytes, {len(entries)} entries")

if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True)
    ap.add_argument("--music", help="operator-supplied 16-bit PCM WAV used as music_ambient "
                                    "(licence must be verified before distribution)")
    a = ap.parse_args()
    if a.music:
        if not os.path.exists(a.music): raise SystemExit(f"--music not found: {a.music}")
        MUSIC_WAV = a.music
    os.makedirs(os.path.dirname(a.out) or ".", exist_ok=True)
    build_pack(a.out)
