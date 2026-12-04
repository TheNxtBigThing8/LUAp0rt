#!/usr/bin/env python3
"""imgsafe.py -- open artwork images the way a browser does, without accepting damaged pictures.

Some thumbnails in Libretro's repositories are good PNGs whose optional metadata is damaged -- for example a
wrong checksum in the colour-profile chunk (iCCP) of several Mega Man Battle Network and Yu-Gi-Oh! box arts.
Browsers and libpng ignore that; Pillow refuses the whole file. open_image() first opens the file strictly; if
that fails for a PNG it drops ONLY ancillary (optional) chunks whose checksum is wrong and opens the result
strictly again. A PNG whose picture data (IHDR / PLTE / IDAT / IEND) is damaged or cut off is still rejected.
The file on disk is never changed."""
import io, struct, zlib

PNG_SIG = b"\x89PNG\r\n\x1a\n"

def png_repair(data):
    """-> (bytes without the damaged ancillary chunks, [their types]). ([] = nothing to repair.)
    Raises ValueError if the structure or a critical chunk is damaged."""
    if data[:8] != PNG_SIG: raise ValueError("not a PNG")
    out = [PNG_SIG]; dropped = []; o = 8; n = len(data); seen_end = False
    while o < n:
        if o + 12 > n: raise ValueError("PNG cut off inside a chunk header")
        ln, typ = struct.unpack(">I4s", data[o:o + 8])
        end = o + 12 + ln
        if end > n: raise ValueError("PNG cut off inside a chunk")
        ok = (zlib.crc32(data[o + 4:o + 8 + ln]) & 0xFFFFFFFF) == struct.unpack(">I", data[end - 4:end])[0]
        critical = not (typ[0] & 0x20)
        if ok: out.append(data[o:end])
        elif critical: raise ValueError(f"damaged {typ.decode('latin1')} chunk (picture data)")
        else: dropped.append(typ.decode("latin1"))
        if typ == b"IEND": seen_end = True; break
        o = end
    if not seen_end: raise ValueError("PNG has no end chunk (cut off)")
    return b"".join(out), dropped

def open_image(path):
    """-> (fully decoded PIL image, note). note is None, or says which damaged metadata was ignored.
    Raises (the original error) if the picture itself cannot be decoded."""
    from PIL import Image
    try:
        im = Image.open(path); im.load()
        return im, None
    except Exception as first:                                      # noqa
        try:
            with open(path, "rb") as f: data = f.read()
            fixed, dropped = png_repair(data)
            if not dropped: raise first
            im = Image.open(io.BytesIO(fixed)); im.load()
        except Exception:                                           # noqa
            raise first
        return im, "ignored damaged optional data (" + ", ".join(sorted(set(dropped))) + "); the picture itself is intact"

def check_image(path):
    """-> (True, note) if the picture decodes (strictly, or after ignoring damaged optional chunks), else (False, reason)"""
    try:
        im, note = open_image(path)
        im.close()
        return True, note
    except Exception as e:                                          # noqa
        return False, f"{e.__class__.__name__}: {e}"

def quick_ok(path):
    """cheap test for a file that was verified when it was downloaded: it exists, is not empty and starts like an image"""
    try:
        with open(path, "rb") as f: head = f.read(12)
    except OSError:
        return False
    return head[:8] == PNG_SIG or head[:3] == b"\xff\xd8\xff" or head[:4] in (b"GIF8", b"RIFF") or head[:2] == b"BM"

def probe(path):
    """-> (width, height, note) after checking the file's structure and checksums (no pixel decode); note as in
    open_image. Raises if the picture is damaged."""
    from PIL import Image
    try:
        with Image.open(path) as im:
            size = im.size; im.verify()
        return size[0], size[1], None
    except Exception as first:                                      # noqa
        try:
            with open(path, "rb") as f: data = f.read()
            fixed, dropped = png_repair(data)
            if not dropped: raise first
            with Image.open(io.BytesIO(fixed)) as im:
                size = im.size; im.verify()
        except Exception:                                           # noqa
            raise first
        return size[0], size[1], "ignored damaged optional data (" + ", ".join(sorted(set(dropped))) + "); the picture itself is intact"

def source(path):
    """what to hand to code that calls Image.open itself: the path, or the repaired bytes for a PNG whose only
    fault is damaged optional data"""
    try:
        with open(path, "rb") as f: data = f.read()
        if data[:8] == PNG_SIG:
            fixed, dropped = png_repair(data)
            if dropped: return io.BytesIO(fixed)
    except (OSError, ValueError):
        pass
    return path
