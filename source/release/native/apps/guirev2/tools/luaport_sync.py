#!/usr/bin/env python3
"""luaport_sync.py -- automatic artwork + metadata for the operator's ROM library.

    python3 -I luaport_sync.py --roms <folder> [--out <dir>] [--cache <dir>] [--upload --ps5 <PS5 address>]

One command. No filenames to type. It:
  1. INVENTORIES every ROM under --roms (system from the folder name or the
     extension), hashing each file once (CRC32 / MD5 / SHA-1, cached by
     path+size+mtime in cache/inventory.json; SNES copier headers skipped).
  2. IDENTIFIES each ROM against the No-Intro DAT of its system from
     libretro-database (checksum first; then normalised file name; then
     title + region preference; then fuzzy title), and reads verified
     metadata (release year, developer, publisher, genre) from the
     libretro-database metadat DATs. Nothing is invented: a game with no
     database identity keeps its file name and empty metadata.
  3. ACQUIRES box art / in-game snap / title screen from the system's
     libretro-thumbnails repository for matched games only, into a
     PERSISTENT cache (cache/art/<system>/<kind>/<name>.png); re-runs reuse
     it and download nothing already present.
  4. BUILDS one pack per system (out/luaport_art_<sys>.pak, LPAK v1 with a
     256-byte-record "catalog2") and records their hashes in out/manifest.json,
     so re-runs tell you which packs changed.
  5. With --upload, sends the CHANGED packs to /temp0 with the frozen
     tools/upload.py (and with --upload-roms, ROMs not uploaded before).
     Without it, prints the exact commands. This script never touches the
     PS5 on its own.

The PS5 GUI streams covers from these packs on demand (art_cache.c), so a
pack may hold a whole library without loading it all into memory.

Licensing: libretro-thumbnails states no licence (art belongs to the games'
publishers) and libretro-database DATs are community data. Everything this
tool fetches is a private cache for the operator's own console; do not
redistribute the packs or the cache.
"""
import argparse, difflib, hashlib, json, os, re, struct, subprocess, sys, time, urllib.parse, urllib.request, zlib
from PIL import Image, ImageFilter, ImageEnhance

HERE = os.path.dirname(os.path.abspath(__file__))
UA = "LUAp0rt-sync/1.0 (operator-local artwork cache)"
SYSTEMS = {
    "gba":  dict(exts=[".gba"],                      db="Nintendo - Game Boy Advance",                    thumbs="Nintendo_-_Game_Boy_Advance",                    front=(330, 330), aliases=["gba", "gameboyadvance", "game boy advance"]),
    "snes": dict(exts=[".sfc", ".smc"],              db="Nintendo - Super Nintendo Entertainment System", thumbs="Nintendo_-_Super_Nintendo_Entertainment_System", front=(380, 270), aliases=["snes", "sfc", "supernintendo", "super nintendo", "super famicom"]),
    "ps1":  dict(exts=[".cue", ".chd", ".pbp", ".m3u"], db="Sony - PlayStation",                          thumbs="Sony_-_PlayStation",                               front=(300, 300), aliases=["ps1", "psx", "playstation"]),
    "ps2":  dict(exts=[".iso", ".chd", ".cso"],      db="Sony - PlayStation 2",                           thumbs="Sony_-_PlayStation_2",                             front=(280, 400), aliases=["ps2", "playstation 2", "playstation2"]),
    "dc":   dict(exts=[".gdi", ".cdi", ".chd"],      db="Sega - Dreamcast",                               thumbs="Sega_-_Dreamcast",                                 front=(300, 300), aliases=["dc", "dreamcast"]),
    "gc":   dict(exts=[".gcm", ".rvz", ".iso"],      db="Nintendo - GameCube",                            thumbs="Nintendo_-_GameCube",                              front=(280, 400), aliases=["gc", "gamecube", "ngc"]),
}
SYS_INDEX = {"gba": 0, "snes": 1, "ps1": 2, "ps2": 3, "dc": 4, "gc": 5}
KINDS = [("bx", "Named_Boxarts"), ("sn", "Named_Snaps"), ("tt", "Named_Titles")]
SNAP_BOX = (400, 300)
HERO_W, HERO_H = 665, 380      # x2 on the PS5 = 1330x760, the area behind the header and cover-flow
HERO_TINT = (14, 20, 56)

def make_hero(path):
    """Cinematic plate from a screenshot/title/box: cover-crop to 7:4, soften,
    darken, tint toward the LUAp0rt navy, and fade out to the right and bottom
    so it melts into the animated backdrop. All of this is done here so the
    PS5 only blits it."""
    im = Image.open(path).convert("RGB"); w, h = im.size
    tw, th = HERO_W, HERO_H
    s = max(tw / w, th / h); im = im.resize((max(tw, round(w * s)), max(th, round(h * s))), Image.LANCZOS)
    w, h = im.size; im = im.crop(((w - tw) // 2, (h - th) // 2, (w - tw) // 2 + tw, (h - th) // 2 + th))
    im = im.filter(ImageFilter.GaussianBlur(3.5))
    im = ImageEnhance.Brightness(im).enhance(0.55)
    tint = Image.new("RGB", (tw, th), HERO_TINT); im = Image.blend(im, tint, 0.35)
    alpha = Image.new("L", (tw, th), 0); px = alpha.load()
    for y in range(th):
        fy = 1.0 if y < th * 0.55 else max(0.0, 1.0 - (y - th * 0.55) / (th * 0.45))
        for x in range(tw):
            fx = 1.0 if x < tw * 0.62 else max(0.0, 1.0 - (x - tw * 0.62) / (tw * 0.38))
            px[x, y] = int(255 * fx * fy)
    im = im.convert("RGBA"); im.putalpha(alpha)
    return im
REGION_PREF = ["(usa", "(world", "(usa, europe", "(europe", "(japan"]
BAD = '&*/:`<>?\\|"'
CATALOG2_FMT = "<Q96s16s8s48s48s24sII"       # 256 bytes
assert struct.calcsize(CATALOG2_FMT) == 256
GAME_NAME_MAX = 60                            # library.c truncation


# ------------------------------------------------------------ helpers -----
def log(*a): print(*a, flush=True)

def norm(s):
    return re.sub(r"[^a-z0-9]", "", s.lower())

def gui_key(filename):
    """The exact key the PS5 computes: library.c keeps the first 60 chars
    (upper-cased); assets_art_key strips from the last '.' and keeps
    lower-case alphanumerics; FNV-1a-64."""
    n = filename[:GAME_NAME_MAX]
    dot = n.rfind(".")
    if dot > 0: n = n[:dot]
    s = re.sub(r"[^a-z0-9]", "", n.lower())
    h = 0xcbf29ce484222325
    for b in s.encode():
        h ^= b; h = (h * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
    return h

def title_of(name):
    base = os.path.splitext(os.path.basename(name))[0]
    return re.sub(r"\s*[\(\[].*$", "", base).strip()

def region_of(name):
    m = re.search(r"\(([^)]*)\)", os.path.basename(name))
    return (m.group(1) if m else "")

def thumb_name(dbname):
    return "".join("_" if c in BAD else c for c in dbname)

def fetch(url, timeout=60):
    req = urllib.request.Request(url, headers={"User-Agent": UA})
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return r.read()

def cached_fetch(url, path, max_age_days=None):
    if os.path.exists(path) and (max_age_days is None or time.time() - os.path.getmtime(path) < max_age_days * 86400):
        return open(path, "rb").read()
    os.makedirs(os.path.dirname(path), exist_ok=True)
    data = fetch(url); open(path, "wb").write(data); return data


# -------------------------------------------------------- DAT parsing -----
def tokenize(text):
    for m in re.finditer(r'"((?:[^"\\]|\\.)*)"|(\(|\))|(\S+)', text):
        if m.group(1) is not None: yield ("str", m.group(1))
        elif m.group(2): yield ("paren", m.group(2))
        else: yield ("word", m.group(3))

def parse_dat(text):
    """Returns list of dicts: {name, roms:[{name,size,crc,md5,sha1}], <field>: value...}"""
    toks = list(tokenize(text)); i = 0; games = []
    def block(i):
        d = {}; roms = []
        while i < len(toks):
            k, v = toks[i]
            if k == "paren" and v == ")": return d, roms, i + 1
            if k == "word" and i + 1 < len(toks):
                nk, nv = toks[i + 1]
                if nk == "paren" and nv == "(":
                    sub, subroms, i = block(i + 2)
                    if v == "rom": roms.append(sub)
                    continue
                d[v] = nv; i += 2; continue
            i += 1
        return d, roms, i
    while i < len(toks):
        k, v = toks[i]
        if k == "word" and v == "game" and i + 1 < len(toks) and toks[i + 1] == ("paren", "("):
            d, roms, i = block(i + 2); d["roms"] = roms; games.append(d)
        else: i += 1
    return games

class Database:
    def __init__(self, sysname, cache):
        cfg = SYSTEMS[sysname]; q = urllib.parse.quote(cfg["db"])
        base = "https://raw.githubusercontent.com/libretro/libretro-database/master/"
        self.by_sha1 = {}; self.by_md5 = {}; self.by_crc = {}; self.by_norm = {}; self.names = []
        self.region = {}
        try:
            # No-Intro (cartridge) / Redump (disc) checksum DATs live under metadat/; dat/ only holds small lists
            text = None
            for sub in ("metadat/no-intro", "metadat/redump", "dat"):
                try:
                    text = cached_fetch(base + f"{sub}/{q}.dat", os.path.join(cache, "db", f"{sysname}.dat"), 30).decode("utf-8", "replace"); break
                except Exception:    # noqa
                    continue
            if text is None: raise RuntimeError("no DAT found under metadat/no-intro, metadat/redump or dat")
            for g in parse_dat(text):
                name = g.get("name") or g.get("description")
                if not name: continue
                self.names.append(name); self.by_norm[norm(name)] = name
                if g.get("region"): self.region[name] = g["region"]
                for r in g["roms"]:
                    if r.get("sha1"): self.by_sha1[r["sha1"].lower()] = name
                    if r.get("md5"):  self.by_md5[r["md5"].lower()] = name
                    if r.get("crc"):  self.by_crc[r["crc"].lower().zfill(8)] = name
        except Exception as e:                                   # noqa
            log(f"  [{sysname}] No-Intro DAT unavailable ({e}); checksum identity disabled")
        self.meta = {}
        for field in ("releaseyear", "developer", "publisher", "genre"):
            try:
                text = cached_fetch(base + f"metadat/{field}/{q}.dat", os.path.join(cache, "db", f"{sysname}_{field}.dat"), 30).decode("utf-8", "replace")
                for g in parse_dat(text):
                    name = g.get("name") or g.get("comment"); val = g.get(field)      # metadat DATs carry the name as "comment"
                    if name and val: self.meta.setdefault(name, {})[field] = val
            except Exception:                                     # noqa
                pass
        log(f"  [{sysname}] database: {len(self.names)} games, {len(self.by_sha1)} sha1, metadata for {len(self.meta)}")

    def identify(self, rom):
        """-> (canonical name or None, how)"""
        for h, table in (("sha1", self.by_sha1), ("md5", self.by_md5), ("crc", self.by_crc)):
            for v in rom.get(h + "s", []):
                if v in table: return table[v], "checksum:" + h
        n = norm(os.path.splitext(rom["file"])[0])
        if n in self.by_norm: return self.by_norm[n], "name"
        t = norm(title_of(rom["file"]))
        cands = [nm for nm in self.names if norm(title_of(nm)) == t]
        if cands:
            def rank(c):
                low = c.lower()
                for i, r in enumerate(REGION_PREF):
                    if r in low: return i
                return len(REGION_PREF)
            cands.sort(key=rank); return cands[0], "title"
        titles = {}
        for nm in self.names: titles.setdefault(norm(title_of(nm)), nm)
        close = difflib.get_close_matches(t, list(titles.keys()), n=1, cutoff=0.9)
        if close: return titles[close[0]], "fuzzy"
        return None, "none"


# ----------------------------------------------------------- inventory ----
def hashes_for(path, sysname):
    """CRC32/MD5/SHA-1 of the file; for SNES also of the file minus a
    512-byte copier header when the size suggests one."""
    out = {"crcs": [], "md5s": [], "sha1s": []}
    data = open(path, "rb").read()
    variants = [data]
    if sysname == "snes" and len(data) % 1024 == 512: variants.append(data[512:])
    for d in variants:
        out["crcs"].append("%08x" % (zlib.crc32(d) & 0xFFFFFFFF))
        out["md5s"].append(hashlib.md5(d).hexdigest())
        out["sha1s"].append(hashlib.sha1(d).hexdigest())
    return out

def system_for(path, root):
    parts = [p.lower() for p in os.path.relpath(os.path.dirname(path), root).split(os.sep)]
    ext = os.path.splitext(path)[1].lower()
    for s, cfg in SYSTEMS.items():
        if any(p in cfg["aliases"] for p in parts) and ext in cfg["exts"]: return s
    hits = [s for s, cfg in SYSTEMS.items() if ext in cfg["exts"]]
    return hits[0] if len(hits) == 1 else None

def inventory_prune(cache, keep):
    inv_path = os.path.join(cache, "inventory.json")
    inv = json.load(open(inv_path, encoding="utf-8")) if os.path.exists(inv_path) else {}
    for p in list(inv):
        if p not in keep: del inv[p]
    json.dump(inv, open(inv_path, "w", encoding="utf-8"), indent=1)

def inventory(root, cache, prune=True):
    inv_path = os.path.join(cache, "inventory.json")
    inv = json.load(open(inv_path, encoding="utf-8")) if os.path.exists(inv_path) else {}
    roms = []; seen = set()
    for dp, _, fns in os.walk(root):
        for fn in sorted(fns):
            path = os.path.join(dp, fn); s = system_for(path, root)
            if not s: continue
            st = os.stat(path); sig = f"{st.st_size}:{int(st.st_mtime)}"
            rec = inv.get(path)
            if not rec or rec.get("sig") != sig:
                rec = {"sig": sig, "size": st.st_size, **hashes_for(path, s)}; inv[path] = rec
            seen.add(path)
            roms.append({"path": path, "file": fn, "system": s, "size": st.st_size, **{k: rec[k] for k in ("crcs", "md5s", "sha1s")}})
    if prune:
        for p in list(inv):
            if p not in seen: del inv[p]
    os.makedirs(cache, exist_ok=True); json.dump(inv, open(inv_path, "w", encoding="utf-8"), indent=1)
    return roms


# ----------------------------------------------------------- thumbnails ----
class Thumbs:
    def __init__(self, sysname, cache, refresh=False):
        cfg = SYSTEMS[sysname]; self.sysname = sysname; self.repo = cfg["thumbs"]; self.cache = cache
        path = os.path.join(cache, "thumbs", f"{sysname}_index.json")
        self.branch = "master"; self.idx = {k: {} for k, _ in KINDS}
        try:
            data = None
            for branch in ("master", "main"):
                try:
                    data = cached_fetch(f"https://api.github.com/repos/libretro-thumbnails/{self.repo}/git/trees/{branch}?recursive=1", path, None if not refresh else 0)
                    self.branch = branch; break
                except Exception: continue   # noqa
            tree = json.loads(data)
            for ent in tree.get("tree", []):
                p = ent.get("path", "")
                for k, d in KINDS:
                    if p.startswith(d + "/") and p.lower().endswith(".png"):
                        fn = p[len(d) + 1:-4]; self.idx[k][fn] = fn; self.idx[k].setdefault("~" + norm(fn), fn)
        except Exception as e:                                    # noqa
            log(f"  [{sysname}] thumbnails index unavailable ({e}); artwork disabled for this run")
        log(f"  [{sysname}] thumbnails: " + ", ".join(f"{d}={sum(1 for x in self.idx[k] if not x.startswith('~'))}" for k, d in KINDS))

    def find(self, kind, canonical, rom_file):
        tbl = self.idx[kind]
        if canonical:
            tn = thumb_name(canonical)
            if tn in tbl: return tn, "exact"
            if "~" + norm(tn) in tbl: return tbl["~" + norm(tn)], "norm"
        t = norm(title_of(canonical or rom_file))
        names = [v for k, v in tbl.items() if not k.startswith("~")]
        cands = [fn for fn in names if norm(title_of(fn)) == t]
        if cands:
            def rank(c):
                low = c.lower()
                for i, r in enumerate(REGION_PREF):
                    if r in low: return i
                return len(REGION_PREF)
            cands.sort(key=rank); return cands[0], "title"
        titles = {}
        for fn in names: titles.setdefault(norm(title_of(fn)), fn)
        close = difflib.get_close_matches(t, list(titles.keys()), n=1, cutoff=0.9)
        if close: return titles[close[0]], "fuzzy"
        return None, "none"

    def get(self, kind, fn):
        d = dict(KINDS)[kind]
        path = os.path.join(self.cache, "art", self.sysname, kind, fn + ".png")
        url = f"https://raw.githubusercontent.com/libretro-thumbnails/{self.repo}/{self.branch}/{d}/{urllib.parse.quote(fn)}.png"
        new = False
        for attempt in range(2):
            if not os.path.exists(path):
                os.makedirs(os.path.dirname(path), exist_ok=True)
                open(path, "wb").write(fetch(url)); new = True
            try:
                Image.open(path).verify(); return path, new        # valid image in the cache
            except Exception:                                      # noqa: corrupt/partial download -> refetch once
                os.remove(path)
        raise RuntimeError(f"invalid image for {fn}")


# ---------------------------------------------------------------- pack ----
def fit(img, box):
    img = img.convert("RGBA"); w, h = img.size; bw, bh = box
    s = min(bw / w, bh / h); return img.resize((max(1, round(w * s)), max(1, round(h * s))), Image.LANCZOS)

def write_pack(path, entries):
    off = 16 + 48 * len(entries); blobs = []; table = []
    for name, typ, w, h, param, res, data in entries:
        off = (off + 15) & ~15
        table.append(struct.pack("<16sIIIIIIII", name.encode()[:15].ljust(16, b"\0"), typ, w, h, off, len(data), param, res, 0))
        blobs.append((off, data)); off += len(data)
    out = bytearray(off); struct.pack_into("<4sIII", out, 0, b"LPAK", 1, len(entries), off)
    for i, t in enumerate(table): out[16 + 48 * i:16 + 48 * i + 48] = t
    for o, d in blobs: out[o:o + len(d)] = d
    open(path, "wb").write(out); return hashlib.sha256(out).hexdigest(), len(out)


# ---------------------------------------------------------------- main ----
def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--roms", action="append", required=True, help="folder with your ROMs (subfolders gba/, snes/, ... or flat); repeatable")
    ap.add_argument("--out", default=os.path.join(HERE, "..", "..", "..", "..", "assets", "artpacks"))
    ap.add_argument("--cache", default=os.path.join(HERE, "..", "..", "..", "..", "artcache"))
    ap.add_argument("--ps5", default=None, help="the PS5's network address; needed only with --upload / --upload-roms (for example 192.168.1.100)")
    ap.add_argument("--upload", action="store_true", help="send CHANGED packs to /temp0 with the frozen upload.py")
    ap.add_argument("--upload-roms", action="store_true", help="also send ROMs not uploaded before")
    ap.add_argument("--upload-tool", default=os.path.join(HERE, "..", "..", "..", "..", "..", "LUAp0rtRuntimePOC", "LUAport_Reusable_Runtime_layer", "tools", "upload.py"))
    ap.add_argument("--refresh", action="store_true", help="refresh the thumbnail indexes now")
    ap.add_argument("--no-snaps", action="store_true"); ap.add_argument("--no-titles", action="store_true")
    a = ap.parse_args()
    if (a.upload or a.upload_roms) and not a.ps5: ap.error("--upload and --upload-roms need --ps5 <the PS5's network address>")
    a.out, a.cache = os.path.abspath(a.out), os.path.abspath(a.cache)
    os.makedirs(a.out, exist_ok=True); os.makedirs(a.cache, exist_ok=True)

    log("inventory: " + ", ".join(a.roms))
    roms = []
    for root in a.roms: roms += inventory(root, a.cache, prune=False)
    inventory_prune(a.cache, {r["path"] for r in roms})
    by_sys = {}
    for r in roms: by_sys.setdefault(r["system"], []).append(r)
    log("  " + ", ".join(f"{s}={len(v)}" for s, v in by_sys.items()) if by_sys else "  no ROMs found")

    man_path = os.path.join(a.out, "manifest.json")
    manifest = json.load(open(man_path, encoding="utf-8")) if os.path.exists(man_path) else {"packs": {}, "roms": {}}
    kinds = [k for k, _ in KINDS if not (a.no_snaps and k == "sn") and not (a.no_titles and k == "tt")]
    changed = []; report = []
    for sysname, rlist in sorted(by_sys.items()):
        log(f"[{sysname}] {len(rlist)} ROM(s)")
        db = Database(sysname, a.cache); th = Thumbs(sysname, a.cache, a.refresh)
        entries = []; catalog = []; downloaded = 0; matched_bx = 0
        for rom in sorted(rlist, key=lambda r: r["file"].lower()):
            canon, how = db.identify(rom)
            meta = db.meta.get(canon, {}) if canon else {}
            key = gui_key(rom["file"]); flags = 0; arts = {}
            for k in kinds:
                fn, ahow = th.find(k, canon, rom["file"])
                if not fn: continue
                try:
                    p, new = th.get(k, fn); downloaded += new
                    img = fit(Image.open(p), SYSTEMS[sysname]["front"] if k == "bx" else SNAP_BOX)
                except Exception as e:                            # noqa
                    report.append((sysname, rom["file"], k, f"fetch fail: {e}")); continue
                entries.append((f"{k}:{key:012x}"[:15] if False else "%s:%012x" % (k, key & 0xFFFFFFFFFFFF), 1, img.width, img.height, 0, 0, img.tobytes("raw", "BGRA")))
                flags |= {"bx": 1, "sn": 2, "tt": 4}[k]; arts[k] = ahow
            # hero plate: snap > title > box art
            hero_src = None
            for k in ("sn", "tt", "bx"):
                fn, _ = th.find(k, canon, rom["file"])
                if fn:
                    try: hero_src, _ = th.get(k, fn); break
                    except Exception: continue   # noqa
            if hero_src:
                try:
                    hero = make_hero(hero_src)
                    entries.append(("%s:%012x" % ("hr", key & 0xFFFFFFFFFFFF), 1, hero.width, hero.height, 0, 0, hero.tobytes("raw", "BGRA"))); flags |= 8
                except Exception as e:                            # noqa
                    report.append((sysname, rom["file"], "hr", f"hero fail: {e}"))
            if flags & 1: matched_bx += 1
            disp = title_of(canon) if canon else title_of(rom["file"])
            region = (db.region.get(canon) or region_of(canon)) if canon else region_of(rom["file"])
            catalog.append(struct.pack(CATALOG2_FMT, key, disp.encode("utf-8")[:95], region.encode("utf-8")[:15],
                                       meta.get("releaseyear", "").encode()[:7], meta.get("developer", "").encode("utf-8")[:47],
                                       meta.get("publisher", "").encode("utf-8")[:47], meta.get("genre", "").encode("utf-8")[:23], flags, SYS_INDEX[sysname]))
            log(f"   {rom['file'][:52]:52s} -> {('[' + how + '] ' + canon) if canon else 'NO DATABASE IDENTITY (file name kept)'}  art={','.join(f'{k}:{v}' for k, v in arts.items()) or 'none'}  {meta.get('releaseyear', '')}")
        entries.append(("catalog2", 6, len(catalog), 0, 0, 256, b"".join(catalog)))
        path = os.path.join(a.out, f"luaport_art_{sysname}.pak")
        sha, size = write_pack(path, entries)
        prev = manifest["packs"].get(sysname, {}).get("sha256")
        state = "unchanged" if prev == sha else ("updated" if prev else "new")
        manifest["packs"][sysname] = {"sha256": sha, "bytes": size, "games": len(catalog), "boxart": matched_bx, "built": time.strftime("%Y-%m-%d %H:%M:%S")}
        if state != "unchanged": changed.append((sysname, path))
        log(f"  pack {os.path.basename(path)}: {size} bytes, {len(catalog)} games, {matched_bx} with box art, {downloaded} new downloads -> {state} (sha256 {sha[:16]}...)")
    for r in report: log("  warn: %s %s %s %s" % r)

    # ---- upload (operator-run) ----
    tool = os.path.abspath(a.upload_tool)
    cmds = [[sys.executable, tool, a.ps5 or "<PS5-address>", p, f"/temp0/{os.path.basename(p)}"] for _, p in changed]
    new_roms = [r for r in roms if manifest["roms"].get(r["path"]) != r["sha1s"][0]]
    rom_cmds = [[sys.executable, tool, a.ps5 or "<PS5-address>", r["path"], f"/temp0/{r['file']}"] for r in new_roms]
    if a.upload or a.upload_roms:
        todo = (cmds if a.upload else []) + (rom_cmds if a.upload_roms else [])
        for c in todo:
            log("upload: " + " ".join(c[1:]))
            rc = subprocess.call(c)
            if rc != 0: log(f"  upload FAILED rc={rc}: {c[3]}"); continue
            for r in new_roms:
                if c[3] == r["path"]: manifest["roms"][r["path"]] = r["sha1s"][0]
    else:
        if cmds:
            log("packs to upload (run these, or re-run with --upload):")
            for c in cmds: log("  python " + " ".join(c[1:]))
        if rom_cmds:
            log(f"{len(rom_cmds)} ROM(s) not yet uploaded (re-run with --upload-roms, or):")
            for c in rom_cmds[:10]: log("  python " + " ".join(c[1:]))
        if not cmds and not rom_cmds: log("nothing to upload: packs unchanged, all ROMs already uploaded")
    json.dump(manifest, open(man_path, "w", encoding="utf-8"), indent=1)

if __name__ == "__main__":
    main()
