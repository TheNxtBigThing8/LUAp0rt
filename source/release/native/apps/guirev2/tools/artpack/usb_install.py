#!/usr/bin/env python3
"""usb_install.py -- put finished artwork packs on a LUAp0rt USB drive, safely.

Only ever called after the user said yes. A pack is copied to <drive>/artwork/<name>.part, read back and
compared (SHA-256) and only then renamed over the old pack, so an interrupted or failed copy leaves the
drive's existing pack exactly as it was. Nothing else on the drive is touched; nothing is deleted."""
import hashlib, os, shutil

CHUNK = 4 << 20

def artwork_dir(usb_root, cfg):
    return os.path.join(usb_root, cfg["device"].get("usb", {}).get("artwork", "artwork"))

def _quick_sig(path):
    """size + SHA-256 of the first and last MiB (the header, entry table and game index live at the front)"""
    n = os.path.getsize(path); h = hashlib.sha256()
    with open(path, "rb") as f:
        h.update(f.read(1 << 20))
        if n > (2 << 20): f.seek(n - (1 << 20)); h.update(f.read(1 << 20))
    return n, h.hexdigest()

def plan(packs, usb_root, cfg):
    """-> [{"src", "dst", "state": "new" | "same" | "replace", "size", "old_size"}] without changing anything"""
    out = []
    ad = artwork_dir(usb_root, cfg)
    for src in packs:
        dst = os.path.join(ad, os.path.basename(src)); size = os.path.getsize(src)
        if not os.path.exists(dst): state, old = "new", 0
        else:
            old = os.path.getsize(dst)
            state = "same" if _quick_sig(src) == _quick_sig(dst) else "replace"
        out.append({"src": src, "dst": dst, "state": state, "size": size, "old_size": old})
    return out

def space_needed(items):
    """bytes that must be free on the drive (the old pack stays until the new one is verified)"""
    return sum(i["size"] for i in items if i["state"] != "same") + (8 << 20)

def install(item, progress=None, stop=None):
    """copy one planned item; returns the SHA-256 of the installed pack. Raises on any problem (the drive's
    existing pack is then unchanged and the partial copy removed)."""
    return copy_verified(item["src"], item["dst"], progress, stop)

def copy_verified(src, dst, progress=None, stop=None):
    """copy any file to the drive the safe way (dst + ".part", read back, SHA-256 compared, then renamed).
    Returns the SHA-256. On any problem the partial copy is removed and an existing dst is unchanged."""
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    part = dst + ".part"
    total = os.path.getsize(src); done = 0; h = hashlib.sha256()
    try:
        with open(src, "rb") as fi, open(part, "wb") as fo:
            while True:
                if stop is not None and stop.is_set(): raise KeyboardInterrupt
                b = fi.read(CHUNK)
                if not b: break
                fo.write(b); h.update(b); done += len(b)
                if progress: progress(done, total, "copying")
            fo.flush(); os.fsync(fo.fileno())
        v = hashlib.sha256(); done = 0
        with open(part, "rb") as f:
            while True:
                if stop is not None and stop.is_set(): raise KeyboardInterrupt
                b = f.read(CHUNK)
                if not b: break
                v.update(b); done += len(b)
                if progress: progress(done, total, "checking")
        if v.digest() != h.digest() or done != total:
            raise OSError("the copy on the drive does not match the pack (the drive may be faulty or was removed)")
        os.replace(part, dst)
    except BaseException:
        try:
            if os.path.exists(part): os.remove(part)
        except OSError:
            pass
        raise
    return h.hexdigest()

def existing(path):
    """`path`, or the nearest folder above it that exists. USB_DIR_V1: on a new drive the LUAp0rt folder is not there
    until Setup creates it; the space it will have is the space of the drive it will be created on."""
    p = os.path.abspath(path)
    while not os.path.isdir(p) and os.path.dirname(p) != p: p = os.path.dirname(p)
    return p

def free_bytes(usb_root):
    return shutil.disk_usage(existing(usb_root)).free
