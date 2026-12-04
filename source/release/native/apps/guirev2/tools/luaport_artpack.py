#!/usr/bin/env python3
"""luaport_artpack.py -- build LUAp0rt artwork packs OFFLINE from artwork you have.

    python luaport_artpack.py --system gba --art <artwork folder> [--out <dir>] [options]

Writes <out>/luaport_art_<system>.pak and a report. Copy the pack to the USB drive as
artwork/luaport_art_<system>.pak -- LUAp0rt opens it at start-up. (Most people use
Generate_Artwork_PAK.bat, which drives this tool and can download from Libretro first.)

INPUT (images are only read, never modified; nothing is downloaded by this tool):
  <art>/boxart/ (or Named_Boxarts/, boxarts/, covers/)   box art
  <art>/snaps/  (or Named_Snaps/, screenshots/)          in-game screenshots
  <art>/titles/ (or Named_Titles/)                       title screens
  A folder with none of those sub-folders is read as box art. Any image Pillow opens
  (PNG, JPEG, WebP, BMP, GIF, TGA, TIFF). Name each image like the game, e.g.
  "Metroid Fusion (USA).png" (No-Intro / libretro-thumbnails naming).

WHAT GOES IN THE PACK: every usable image you supplied (optionally narrowed by --select,
a region/release choice you make -- never by which ROMs you have). Each game is stored
under its own name, so a ROM you add LATER whose file name matches shows its cover
without regenerating the pack.

--rom-names <folder or .txt> (optional): your ROM file names (a folder listing is read,
  ROM files are never opened). Used for a coverage report and to ADD alias entries for
  ROMs whose names differ from the artwork (same title, another region / revision /
  punctuation): those point at the same image data (no extra image bytes). Nothing is
  ever left out because you do not have that ROM.

CAPACITY (C6): every pack carries a game index ("gameidx1", its first entry), so the
console keeps the catalogue on the USB drive and only looks up the games you have --
a complete collection of any system fits. Before writing anything the tool checks the
limits that remain -- the pack format's 4 GiB (32-bit offsets; also the largest FAT32
file), the entry limit and 262,144 games per pack -- and refuses, with the numbers and
what to change, rather than writing a pack the console would reject. After writing it
reports how the console will load every pack in the output folder.

Format: LPAK v1 as luaport_sync.py writes it (whose key function, image fitting and hero
plates are reused) plus the "gameidx1" entry, which older frontends ignore; identical
inputs give a byte-identical pack.
"""
import argparse, hashlib, json, os, re, struct, sys
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE); sys.path.insert(0, os.path.join(HERE, "artpack"))
import imgsafe                     # browser-tolerant image opening (damaged optional PNG chunks)
import luaport_sync as LS          # gui_key, fit, make_hero, CATALOG2_FMT, write_pack (format reference)

CONFIG_PATH = os.path.join(HERE, "artpack", "systems.json")
IMG_EXTS = (".png", ".jpg", ".jpeg", ".webp", ".bmp", ".gif", ".tga", ".tif", ".tiff")
PRE = {"beta", "proto", "prototype", "demo", "sample", "kiosk", "preview", "debug"}
R_USA, R_EUR, R_JPN, R_OTH = 1, 2, 4, 8
EUR = {"europe", "eu", "e", "uk", "germany", "france", "spain", "italy", "netherlands", "sweden", "scandinavia"}
OTH = {"australia", "korea", "brazil", "china", "asia"}
HERO_W, HERO_H = 665, 380

def load_config(path=CONFIG_PATH):
    cfg = json.load(open(path, encoding="utf-8"))
    cfg["sys"] = {s["id"]: s for s in cfg["systems"]}
    cfg["kind"] = {k["id"]: k for k in cfg["kinds"]}
    cfg["sel"] = {s["id"]: s for s in cfg["selections"]}
    return cfg

# ------------------------------------------------------------ names ----
def stem(name):
    m = re.match(r"^(.*)\.([A-Za-z0-9]{1,4})$", name)
    return m.group(1) if m else name

def parse_tags(name):
    reg, dev = 0, set()
    for m in re.finditer(r"\(([^)]*)\)", name):
        for tok in (t.strip().lower() for t in m.group(1).split(",")):
            if not tok: continue
            first = tok.split(" ")[0]
            if first in PRE: dev.add("pre"); continue
            if first == "hack": dev.add("hack"); continue
            if tok in ("usa", "us", "u", "canada"): reg |= R_USA
            elif tok in EUR: reg |= R_EUR
            elif tok in ("japan", "jp", "j"): reg |= R_JPN
            elif tok in ("world", "w"): reg |= R_USA | R_EUR | R_JPN | R_OTH
            elif tok in OTH: reg |= R_OTH
            elif 2 <= len(tok) <= 3 and set(tok) <= set("uej"):
                reg |= (R_USA if "u" in tok else 0) | (R_EUR if "e" in tok else 0) | (R_JPN if "j" in tok else 0)
    for m in re.finditer(r"\[([^\]]*)\]", name):
        t = m.group(1).lower()
        if t == "hack" or re.match(r"^h(\d|$)", t): dev.add("hack")
    return reg, frozenset(dev)

def title_key(name):
    s = re.sub(r"[\(\[][^\)\]]*[\)\]]?", " ", stem(name))
    words = [w for w in re.split(r"[^a-z0-9]+", s.lower()) if w and w not in ("the", "and")]
    return "".join(words)

def full_key(name):
    return re.sub(r"[^a-z0-9]", "", stem(name).lower())

def display_title(name):
    return re.sub(r"\s*[\(\[].*$", "", stem(name)).strip() or stem(name)

def region_label(name):
    m = re.search(r"\(([^)]*)\)", name)
    return m.group(1) if m else ""

def selected(name, sel):
    """True if this artwork belongs to the user's region/release choice (never ROM-based)."""
    if not sel: return True
    reg, dev = parse_tags(name)
    if sel.get("exclude_prerelease") and "pre" in dev: return False
    if sel.get("exclude_hacks") and ("hack" in dev or re.search(r"\((pirate|aftermarket)", name, re.I)): return False
    regions = sel.get("regions") or []
    if not regions: return True
    ALL = R_USA | R_EUR | R_JPN | R_OTH
    if reg == ALL: return "world" in regions                       # "(World)"
    want = 0
    for r in regions: want |= {"usa": R_USA, "europe": R_EUR, "japan": R_JPN, "other": R_OTH, "world": 0}[r]
    return bool(reg & want)                                        # e.g. "(USA, Europe)" is in a USA choice; untagged art is not

# ------------------------------------------------------------ inputs ----
def scan_art(root, cfg, kinds):
    """{kind: {stem: path}} (first folder name wins for a duplicate stem); unsupported files reported."""
    found, unsupported = {k: {} for k in kinds}, []
    subdirs = {k: [os.path.join(root, d) for d in cfg["kind"][k]["local"] if os.path.isdir(os.path.join(root, d))] for k in kinds}
    if not any(subdirs.values()): subdirs = {k: ([root] if k == "bx" else []) for k in kinds}
    for k, dirs in subdirs.items():
        for d in dirs:
            for fn in sorted(os.listdir(d)):
                p = os.path.join(d, fn)
                if fn.startswith(".") or not os.path.isfile(p) or fn.lower().endswith((".part", ".tmp")): continue
                if not fn.lower().endswith(IMG_EXTS): unsupported.append((k, p, "not an image file type")); continue
                found[k].setdefault(stem(fn), p)
    return found, unsupported

def read_rom_names(src, exts):
    if os.path.isdir(src):
        names = [fn for fn in os.listdir(src) if os.path.isfile(os.path.join(src, fn)) and fn.lower().endswith(tuple(exts))]
    else:
        names = [l.strip() for l in open(src, encoding="utf-8-sig") if l.strip() and not l.startswith("#")]
    return sorted(set(names), key=lambda n: (n.lower(), n))

def close_key(name):
    """a looser title key for near-miss names: word ORDER ignored ("Civilization - Sid Meier's" = "Sid Meier's
    Civilization") and digit 0 read as letter o ("Ninja Five-0" = "Ninja Five-O"). Matches made with it are
    always reported as 'close name' so the user can check them."""
    s = re.sub(r"[\(\[][^\)\]]*[\)\]]?", " ", stem(name))
    words = [w for w in re.split(r"[^a-z0-9]+", s.lower()) if w and w not in ("the", "and")]
    return " ".join(sorted(w.replace("0", "o") for w in words))

REGION_WORDS = {"usa": "USA", "europe": "Europe", "eur": "Europe", "japan": "Japan", "jpn": "Japan", "world": "World"}
def loose_name(rom):
    """'metroid_fusion_usa.gba' -> 'metroid fusion (USA)': a name without brackets whose last word(s) are a region.
    None if the name is not of that kind."""
    st = stem(rom)
    if "(" in st or "[" in st: return None
    words = [w for w in re.split(r"[\s_.\-]+", st) if w]; regs = []
    while len(words) > 1 and words[-1].lower() in REGION_WORDS: regs.insert(0, REGION_WORDS[words.pop().lower()])
    return (" ".join(words) + " (" + ", ".join(regs) + ")") if regs else None

def rank_stems(rom, stems):
    """rank artwork stems of the SAME game for one ROM name -> (best, score, [others with the same score]);
    (None, -1, []) if none may stand in. Same name first, then region overlap; beta / proto / hack art never
    stands in for a retail ROM."""
    fk = full_key(rom); rreg, rdev = parse_tags(rom)
    scored = []
    for st in stems:
        areg, adev = parse_tags(st)
        if adev - rdev: continue
        if full_key(st) == fk: sc = 1000
        elif rreg and areg: sc = (60 if rreg == areg else 50) if (rreg & areg) else 10 + (2 if areg & R_USA else 0) + (1 if areg & R_EUR else 0)
        elif not areg: sc = 40
        else: sc = 30 + (2 if areg & R_USA else 0) + (1 if areg & R_EUR else 0)
        if adev == rdev: sc += 3
        scored.append((-sc, st, (areg, adev)))
    if not scored: return None, -1, []
    scored.sort(key=lambda t: (t[0], t[1]))
    top, best, sig = scored[0]
    # equally good AND a different release (other regions / kind): worth telling the user; revisions of the same release are not
    return best, -top, [st for sc, st, g in scored[1:] if sc == top and g != sig]

def best_stem(rom, stems):
    """the artwork stem a ROM name matches: same name, else same title ranked by region (None if none)."""
    tk = title_key(rom)
    best, bs, _ = rank_stems(rom, [st for st in stems if title_key(st) == tk])
    return best, ("exact" if bs >= 1000 else "title")

class MatchIndex:
    """artwork stems indexed for ROM-name matching: same title first, then the looser close_key."""
    def __init__(self, stems):
        self.by_title, self.by_close = {}, {}
        for st in stems:
            self.by_title.setdefault(title_key(st), []).append(st)
            self.by_close.setdefault(close_key(st), []).append(st)
    def match(self, rom):
        """-> (stem or None, 'exact' | 'title' | 'close' | None, [equally good alternatives])"""
        for how, cands in (("title", self.by_title.get(title_key(rom), [])), ("close", self.by_close.get(close_key(rom), []))):
            st, sc, alts = rank_stems(rom, cands)
            if st: return st, ("exact" if sc >= 1000 else how), alts
        ln = loose_name(rom)                           # region written as a plain word: flagged as a close name
        if ln:
            for cands in (self.by_title.get(title_key(ln), []), self.by_close.get(close_key(ln), [])):
                st, sc, alts = rank_stems(ln + ".rom", cands)
                if st: return st, "close", alts
        return None, None, []

K48 = 0xFFFFFFFFFFFF
def plan_for_roms(rom_names, art_names, primary_ext):
    """'Only my games': which artwork each ROM file name gets, by the console's key rule and the packer's own
    matching. -> (rows, wanted): rows = [(rom, artwork or None, how, [alternatives])] with how one of
    'own name' (the console finds it by itself), 'exact' / 'title' / 'close' (packed with an alias for this ROM),
    'shared key' (another ROM of yours has the same console key: the console shows one cover for both) or None
    (no artwork in the catalogue); wanted = the artwork names to fetch (sorted)."""
    names = sorted(set(art_names), key=lambda t: (t.lower(), t))
    bykey = {}
    for st in names: bykey.setdefault(LS.gui_key(st + primary_ext) & K48, []).append(st)
    idx = MatchIndex(names); rows = []; taken = {}; wanted = set()
    for rom in sorted(set(rom_names), key=lambda n: (n.lower(), n)):
        rkey = LS.gui_key(rom) & K48
        if rkey in taken:
            rows.append((rom, taken[rkey][0], "shared key", [taken[rkey][1]])); continue
        cands = bykey.get(rkey)
        if cands:                                     # the console's own key: of several names with that key, the one named like the ROM
            st, _, _ = rank_stems(rom, cands)
            st = st or cands[0]; how, alts = "own name", []
        else:
            st, how, alts = idx.match(rom)
        if st: wanted.add(st); taken[rkey] = (st, rom)
        rows.append((rom, st, how, alts))
    return rows, sorted(wanted, key=lambda t: (t.lower(), t))

# ------------------------------------------------------------ capacity ----
def index_bytes(n_images, n_records, dev):
    """console table memory of a LEGACY pack (C4R1..C5, no game index): every image entry + catalog record"""
    a = dev["pack_align"]
    return ((n_images * dev["image_entry_bytes"] + a - 1) // a) * a + n_records * dev["catalog_record_bytes"] + a

# C6: the scalable game index ("gameidx1", LGIX v1) -- the format art_cache.c open_indexed() reads.
LGIX_MAGIC, LGIX_REC, LGIX_BLOCK_MAX, LGIX_FENCE_MAX = 0x5849474C, 320, 64, 4096
LGIX_MAX_GAMES = LGIX_BLOCK_MAX * LGIX_FENCE_MAX
KIND_BIT = {"bx": 0, "sn": 1, "tt": 2, "hr": 3}

def lgix_block_recs(n):
    """records per block: the smallest of 16/32/64 whose fence stays within the console's 4,096 blocks (None: too many games)"""
    for b in (16, 32, 64):
        if (n + b - 1) // b <= LGIX_FENCE_MAX: return b
    return None

def lgix_layout(n):
    br = lgix_block_recs(n); nb = (n + br - 1) // br
    recs_off = (64 + nb * 8 + 63) // 64 * 64
    return br, nb, recs_off, recs_off + n * LGIX_REC

def build_lgix(recs, system_index, n_images):
    """recs: [(key48, catalog record 256 B, {kind: (offset, size, w, h)})] sorted by key, keys unique"""
    n = len(recs); br, nb, recs_off, size = lgix_layout(n)
    kinds = 0
    body = []
    for k, meta, refs in recs:
        flags = 0; r = b""
        for kind in ("bx", "sn", "tt", "hr"):
            if kind in refs: o, s, w, h = refs[kind]; flags |= 1 << KIND_BIT[kind]; r += struct.pack("<IIHH", o, s, w, h)
            else: r += b"\0" * 12
        kinds |= flags
        body.append(meta + r + struct.pack("<I", flags) + b"\0" * 12)
    hdr = struct.pack("<16I", LGIX_MAGIC, 1, n, LGIX_REC, br, nb, 64, recs_off, system_index, kinds, n_images, 0, 0, 0, 0, 0)
    fence = b"".join(struct.pack("<Q", recs[i * br][0]) for i in range(nb))
    blob = hdr + fence + b"\0" * (recs_off - 64 - len(fence)) + b"".join(body)
    assert len(blob) == size
    return blob

def lgix_fence_bytes(n_games):
    return lgix_layout(n_games)[1] * 8

def resident_capacity(table_left, dev):
    """games of the user's libraries the console can keep at once (art_cache.c store_init(), same arithmetic)"""
    hs, rs = dev["resident_slot_bytes"], dev["resident_record_bytes"]
    n, t = 0, 64
    while t <= (1 << 20) and t * hs + (t // 4 * 3) * rs + 64 <= table_left: n, t = t, t * 2
    if not n: return 0
    rb = (n * hs + 63) // 64 * 64
    return min(n // 4 * 3, (table_left - rb) // rs)

def pack_index_usage(path, dev):
    """how the console will load an existing pack: ("indexed", games, fence bytes) for a C6 pack,
    ("legacy", images, records) for an older one; None if it is not a pack"""
    with open(path, "rb") as f:
        hdr = f.read(16)
        if len(hdr) < 16 or hdr[:4] != b"LPAK": return None
        count = struct.unpack_from("<I", hdr, 8)[0]
        imgs, recs = 0, 0
        for i in range(count):
            e = f.read(48)
            if len(e) < 48: return None
            name = e[:16].split(b"\0")[0]
            typ, w = struct.unpack_from("<II", e, 16)
            if i == 0 and typ == 7 and name == b"gameidx1": return ("indexed", w, lgix_fence_bytes(w) if w else 0)
            if typ == 1 and re.match(rb"^(bx|sn|tt|hr):[0-9a-f]{12}$", name): imgs += 1
            elif typ == 6 and name == b"catalog2": recs = w
        return ("legacy", imgs, recs)

def console_table_plan(usages, dev):
    """[(sid, kind, table bytes, fits)] in the console's load order + the resident capacity left (art_cache.c arithmetic)"""
    used, out, blk = 0, [], False
    a = dev["pack_align"]
    for sid, u in usages:
        if u[0] == "indexed":
            need = u[2] + (0 if blk else 64 + dev["index_block_buffer_bytes"])
            base = (used + a - 1) // a * a
            fits = base + need <= dev["index_budget_bytes"]
            if fits: used = base + need; blk = True
        else:
            need = index_bytes(u[1], u[2], dev)
            base = (used + a - 1) // a * a
            fits = base + need <= dev["index_budget_bytes"]
            if fits: used = base + need
        out.append((sid, u[0], need, fits))
    left = dev["index_budget_bytes"] - (used + a - 1) // a * a
    return out, (resident_capacity(left, dev) if blk else 0)

def fit_dims(w, h, box):
    bw, bh = box; s = min(bw / w, bh / h)
    return max(1, round(w * s)), max(1, round(h * s))

# ------------------------------------------------------------ writer ----
def write_pack_streaming(path, entries, render, progress=None, on_layout=None, workers=1):
    """LPAK v1, the layout of luaport_sync.write_pack (16-byte aligned data in entry order), streamed.
    entries: [(name, type, w, h, param, res, blob_id)]; render(blob_id) -> bytes (exactly w*h*4, or param bytes
    for the catalog / game index). Entries sharing a blob_id share one copy of the data (aliases).
    on_layout(where) is called with {blob_id: (offset, size)} before any data is rendered. Returns (sha256, size)."""
    off = 16 + 48 * len(entries); where = {}; table = []; order = []
    for name, typ, w, h, param, res, blob in entries:
        if blob not in where:
            off = (off + 15) & ~15
            n = w * h * 4 if typ == 1 else param           # catalog / game index: param carries its byte length
            where[blob] = (off, n); order.append(blob); off += n
            if off > 0xFFFFFFFF: raise RuntimeError(f"pack would pass {off:,} bytes; LPAK v1 offsets are 32-bit (4 GiB - 1 at most)")
        o, n = where[blob]
        table.append(struct.pack("<16sIIIIIIII", name.encode()[:15].ljust(16, b"\0"), typ, w, h, o, n, param if typ not in (6, 7) else 0, res, 0))
    total = off
    if on_layout: on_layout(where)
    h = hashlib.sha256()
    with open(path, "wb") as f:
        head = struct.pack("<4sIII", b"LPAK", 1, len(entries), total) + b"".join(table)
        f.write(head); h.update(head); pos = len(head)
        ex, pending, feed = None, None, iter(order)
        if workers > 1 and len(order) > 8:                 # P2: fit images on several cores; written strictly in order
            from concurrent.futures import ThreadPoolExecutor
            from collections import deque
            ex, pending = ThreadPoolExecutor(max_workers=workers), deque()
        try:
          for i, blob in enumerate(order):
            o, n = where[blob]
            if o > pos: pad = b"\0" * (o - pos); f.write(pad); h.update(pad); pos = o
            if ex:
                while len(pending) < workers * 3:
                    nb = next(feed, None)
                    if nb is None: break
                    pending.append(ex.submit(render, nb))
                data = pending.popleft().result()
            else: data = render(blob)
            if len(data) != n: raise RuntimeError(f"image size changed while packing ({blob})")
            f.write(data); h.update(data); pos += n
            if progress and (i % 100 == 0 or i == len(order) - 1): progress(i + 1, len(order))
        finally:
            if ex:
                try: ex.shutdown(wait=False, cancel_futures=True)
                except TypeError: ex.shutdown(wait=False)       # Python 3.8
        if pos < total: pad = b"\0" * (total - pos); f.write(pad); h.update(pad)
    return h.hexdigest(), total

# ------------------------------------------------------------ main ----
def main(argv=None, cfg=None):
    cfg = cfg or load_config()
    buildable = sorted(s for s, v in cfg["sys"].items() if v.get("status") != "disabled" and (v.get("index") is not None or v.get("status") == "prepare"))
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--system", required=True, choices=buildable)
    ap.add_argument("--art", required=True, help="your artwork folder (boxart/ snaps/ titles/ inside, or a flat folder of box art)")
    ap.add_argument("--rom-names", help="optional: folder of ROMs (names only) or a .txt of ROM file names -- coverage report + alias entries")
    ap.add_argument("--select", default=None, choices=sorted(cfg["sel"]), help="region/release choice (default: everything you supplied)")
    ap.add_argument("--only-names", help="optional: a .txt of artwork names (one per line, no extension) -- pack exactly these (the 'only my games' "
                                         "choice); a listed name without an image is reported, never dropped silently")
    ap.add_argument("--out", default=".", help="output folder (default: current folder)")
    ap.add_argument("--no-hero", action="store_true", help="skip the large page-background plates (much smaller pack)")
    ap.add_argument("--no-snaps", action="store_true"); ap.add_argument("--no-titles", action="store_true")
    ap.add_argument("--overwrite", action="store_true", help="replace an existing luaport_art_<system>.pak in --out")
    ap.add_argument("--workers", type=int, default=0, help="threads for fitting images (default: up to 8, by the number of CPU cores; 1 = one at a time)")
    ap.add_argument("--quiet", action="store_true")
    a = ap.parse_args(argv)
    say = (lambda *x: None) if a.quiet else (lambda *x: print(*x, flush=True))
    S, dev = cfg["sys"][a.system], cfg["device"]
    sys_index = S["index"] if S.get("index") is not None else int(S.get("prep_index", 255))   # 'prepare': no frontend slot yet
    kinds = [k for k in ("bx", "sn", "tt") if not (a.no_snaps and k == "sn") and not (a.no_titles and k == "tt")]
    sel = cfg["sel"].get(a.select) if a.select else None
    out_path = os.path.join(a.out, f"luaport_art_{a.system}.pak")
    if os.path.exists(out_path) and not a.overwrite:
        say(f"  {out_path} already exists -- not overwritten (use --overwrite, or choose another output folder)"); return 4

    art, unsupported = scan_art(os.path.abspath(a.art), cfg, kinds)
    say(f"[{a.system}] {S['name']}: found box art {len(art.get('bx', {}))}, snaps {len(art.get('sn', {}))}, titles {len(art.get('tt', {}))}; not an image: {len(unsupported)}")
    skipped_sel = 0
    if sel:
        for k in kinds:
            keep = {st: p for st, p in art[k].items() if selected(st, sel)}
            skipped_sel += len(art[k]) - len(keep); art[k] = keep
        say(f"  selection '{sel['id']}': {skipped_sel} image(s) outside your choice left out")

    only_missing = []
    if a.only_names:
        only = {l.strip() for l in open(a.only_names, encoding="utf-8-sig") if l.strip() and not l.startswith("#")}
        left = 0
        for k in kinds:
            keep = {st: p for st, p in art[k].items() if st in only}
            left += len(art[k]) - len(keep); art[k] = keep
        only_missing = sorted(only - set().union(*[set(art[k]) for k in kinds]), key=lambda t: (t.lower(), t))
        say(f"  your list: {len(only):,} artwork name(s); {left:,} other image(s) in the folder are not part of this pack"
            + (f"; {len(only_missing):,} listed name(s) have NO image here (see the report)" if only_missing else ""))
    # games = every artwork stem (its own name is its key on the console)
    stems = sorted(set().union(*[set(art[k]) for k in kinds]), key=lambda t: (t.lower(), t))
    primary = S["rom_exts"][0]
    box = S["box"]
    problems, games, keys = [(n, "in your list, but no image for it was found (not downloaded?)") for n in only_missing], [], {}
    repaired, same_game, same_title, bykey = [], [], [], {}
    rom_list = read_rom_names(a.rom_names, S["rom_exts"]) if a.rom_names else []
    rom_full = {full_key(r) for r in rom_list}                # P2: of two artworks with one console key, the one named like an installed ROM wins
    def same_bytes(p, q):
        try: return os.path.getsize(p) == os.path.getsize(q) and hashlib.sha256(open(p, "rb").read()).digest() == hashlib.sha256(open(q, "rb").read()).digest()
        except OSError: return False
    for i, st in enumerate(stems):
        imgs = {}
        for k in kinds:
            p = art[k].get(st)
            if not p: continue
            try:
                w, h, note = imgsafe.probe(p)
                if note: repaired.append((p, note))
                fb = box if cfg["kind"][k]["fit"] == "box" else cfg["kind"][k]["fit"]
                imgs[k] = (p, fit_dims(w, h, fb))
            except Exception as e:                            # noqa: corrupt / unsupported image
                problems.append((p, f"cannot read image: {e.__class__.__name__}: {e}"))
        if not imgs: continue
        key = LS.gui_key(st + primary) & 0xFFFFFFFFFFFF
        if key in bykey:                                      # two artwork names, one console key
            other, _, oimgs = bykey[key]
            if all(k in oimgs and same_bytes(imgs[k][0], oimgs[k][0]) for k in imgs): same_game.append((st, other, "the same image under a second name")); continue
            if full_key(st) == full_key(other): same_game.append((st, other, "another spelling of the same name")); continue
            lose, win = st, other
            if full_key(st) in rom_full and full_key(other) not in rom_full: bykey[key] = (st, key, imgs); lose, win = other, st
            if title_key(st) == title_key(other): same_title.append((lose, win)); continue
            problems.append((lose, f"same console key as '{win}' (the console compares the first 60 characters) -- skipped; "
                                   f"the console cannot tell these two games apart")); continue
        bykey[key] = (st, key, imgs)
        if not a.quiet and (i + 1) % 500 == 0: say(f"  checked {i + 1}/{len(stems)} games")
    games = sorted(bykey.values(), key=lambda g: (g[0].lower(), g[0]))
    keys = {key: st for st, key, _ in games}
    if repaired: say(f"  {len(repaired):,} image(s) had damaged optional data (e.g. a colour profile); the picture is intact and was used")
    if same_game or same_title:
        say(f"  {len(same_game) + len(same_title):,} artwork name(s) are a second name or release of a game already in the pack (nothing is lost; see the report)")

    # optional ROM names: coverage + aliases (never a filter)
    aliases, covered, uncovered, ambiguous, shared = [], [], [], [], []
    if a.rom_names:
        idx = MatchIndex([st for st, _, _ in games]); owner = {}
        for rom in rom_list:
            rkey = LS.gui_key(rom) & 0xFFFFFFFFFFFF
            if rkey in owner: shared.append((rom, owner[rkey])); covered.append((rom, keys.get(rkey, "?"), "same console key as " + owner[rkey])); continue
            if rkey in keys: owner[rkey] = rom; covered.append((rom, keys[rkey], "own name")); continue
            st, how, alts = idx.match(rom)
            if not st: uncovered.append(rom); continue
            if alts: ambiguous.append((rom, st, alts))
            aliases.append((rom, rkey, st)); keys[rkey] = st; owner[rkey] = rom
            covered.append((rom, st, {"exact": "same name", "title": "same title", "close": "close name -- please check"}[how]))
        say(f"  your ROMs: {len(covered) + len(uncovered)}; with artwork {len(covered)} ({len(aliases)} via an alias); without {len(uncovered)}"
            + (f"; {len(ambiguous)} with several fitting artworks" if ambiguous else "")
            + (f"; {len(shared)} share a console key with another ROM" if shared else ""))

    if not games:
        say("  nothing to pack: no readable artwork (LUAp0rt ignores a pack without catalog records)"); return 2

    # ---- the entry list (deterministic) and capacity check BEFORE writing ----
    entries, cat = [], []
    def add_game(st, key, imgs, alias_of=None):
        flags = 0
        for k in kinds:
            if k in imgs:
                p, (w, h) = imgs[k]
                entries.append(("%s:%012x" % (k, key), 1, w, h, 0, 0, ("img", k, p)))
                flags |= {"bx": 1, "sn": 2, "tt": 4}[k]
        if not a.no_hero:
            src = next((imgs[k][0] for k in ("sn", "tt", "bx") if k in imgs), None)
            entries.append(("hr:%012x" % key, 1, HERO_W, HERO_H, 0, 0, ("hero", src))); flags |= 8
        name_src = alias_of or st
        cat.append((key, struct.pack(LS.CATALOG2_FMT, key, display_title(name_src).encode("utf-8")[:95], region_label(name_src).encode("utf-8")[:15],
                                     b"", b"", b"", b"", flags, sys_index)))
    for st, key, imgs in games: add_game(st, key, imgs)
    gi = {st: imgs for st, _, imgs in games}
    for rom, rkey, st in sorted(aliases): add_game(st, rkey, gi[st], alias_of=st)
    cat.sort(key=lambda t: t[0])
    n_img = sum(1 for e in entries if e[1] == 1)
    blobs = {}
    for e in entries: blobs.setdefault(e[6], e[2] * e[3] * 4)
    # C6: a game index ("gameidx1", first entry) lets the console keep the catalogue on the drive; the limits that
    # remain are the pack format's (32-bit offsets: 4 GiB - 1), its entry count, and the index's game count.
    idx_bytes = lgix_layout(len(cat))[3] if len(cat) <= LGIX_MAX_GAMES else 0
    n_ent = len(entries) + 2
    pack_bytes = 16 + 48 * n_ent + 16 + idx_bytes + sum(((b + 15) // 16) * 16 for b in blobs.values()) + len(cat) * 256 + 16
    say(f"  pack plan: {len(games)} games + {len(aliases)} alias(es), {n_img} image entries, {len(blobs)} stored images, ~{pack_bytes / 1e9:.2f} GB on the USB drive")
    refuse = []
    if len(cat) > LGIX_MAX_GAMES:
        refuse.append(f"{len(cat):,} games exceed the game index's {LGIX_MAX_GAMES:,} games per pack. Narrow the selection (e.g. --select usa-world).")
    if pack_bytes > dev["max_pack_bytes"]:
        refuse.append(f"the pack would be {pack_bytes / 2**30:.2f} GiB; a pack can be at most 4 GiB (32-bit offsets in the pack format, and the largest "
                      f"file a FAT32 drive holds). Leave out hero plates (--no-hero) or snaps/titles, or narrow the selection.")
    if n_ent > dev["max_pack_entries"]:
        refuse.append(f"{n_ent:,} entries exceed the console's {dev['max_pack_entries']:,}-entry limit.")
    if refuse:
        for r in refuse: say("  NOT WRITTEN: " + r)
        return 3
    say(f"  console memory for this pack's index: {lgix_fence_bytes(len(cat)):,} bytes (the catalogue of {len(cat):,} games stays on the USB drive; "
        f"only the games in your libraries are looked up)")

    lgix = {}
    def on_layout(where):                                    # the index needs every image's final offset
        refs = {}
        for name, typ, w, h, _, _, blob in entries:
            if typ != 1: continue
            k, hexkey = name.split(":"); o, n = where[blob]
            refs.setdefault(int(hexkey, 16), {})[k] = (o, n, w, h)
        lgix["blob"] = build_lgix([(k, c, refs.get(k, {})) for k, c in cat], sys_index, n_img)
    def render(blob):
        if blob == "gameidx": return lgix["blob"]
        if blob == "catalog": return b"".join(c for _, c in cat)
        if blob[0] == "img":
            _, k, p = blob
            fb = box if cfg["kind"][k]["fit"] == "box" else cfg["kind"][k]["fit"]
            im, _ = imgsafe.open_image(p)
            try: return LS.fit(im, fb).tobytes("raw", "BGRA")
            finally: im.close()
        hero = LS.make_hero(imgsafe.source(blob[1])); return hero.tobytes("raw", "BGRA")
    cat_bytes = len(cat) * 256
    entries_w = ([("gameidx1", 7, len(cat), 0, idx_bytes, LGIX_REC, "gameidx")]
                 + [(n, t, w, h, 0, 0, b) for n, t, w, h, _, _, b in entries] + [("catalog2", 6, len(cat), 0, cat_bytes, 256, "catalog")])
    os.makedirs(a.out, exist_ok=True)
    tmp = out_path + ".tmp"
    try:
        nw = a.workers if a.workers > 0 else int(os.environ.get("LUAPORT_PACK_WORKERS", "0")) or min(8, os.cpu_count() or 1)
        sha, size = write_pack_streaming(tmp, entries_w, render, None if a.quiet else (lambda i, n: say(f"  packing images {i}/{n}")), on_layout=on_layout, workers=nw)
    except KeyboardInterrupt:                                 # C5: Ctrl+C never leaves a multi-GB .tmp behind
        if os.path.exists(tmp): os.remove(tmp)
        say("  cancelled while packing -- the partial file was removed" + ("; the existing pack is unchanged" if os.path.exists(out_path) else ""))
        raise
    except Exception as e:                                    # noqa
        if os.path.exists(tmp): os.remove(tmp)
        say(f"  FAILED while packing: {e}" + ("; the existing pack is unchanged" if os.path.exists(out_path) else "")); return 5
    os.replace(tmp, out_path)

    # ---- every pack in the output folder, the way the console will load them (load order, one table memory) ----
    found = []
    for sid in dev["load_order"]:
        p = os.path.join(a.out, f"luaport_art_{sid}.pak")
        if not os.path.exists(p): continue
        u = pack_index_usage(p, dev)
        if u: found.append((sid, u))
    usage, resident = console_table_plan(found, dev)
    rep = os.path.join(a.out, f"luaport_art_{a.system}.report.txt")
    with open(rep, "w", encoding="utf-8", newline="\n") as f:
        f.write(f"pack {os.path.basename(out_path)}  {size} bytes  sha256 {sha}\n")
        f.write(f"system {a.system} ({S['name']}, {S['status']})  games {len(games)}  aliases {len(aliases)}  image entries {n_img}  "
                f"game index gameidx1 ({lgix_fence_bytes(len(cat))} bytes in console memory; catalogue on the drive)\n")
        f.write(f"left out by your selection {skipped_sel}  problems {len(problems)}  not an image {len(unsupported)}\n\n")
        for st, key, imgs in games: f.write("PACKED     %s  [%s]\n" % (st, ",".join(k for k in kinds if k in imgs)))
        for rom, rkey, st in sorted(aliases): f.write("ALIAS      %s  -> %s\n" % (rom, st))
        for rom, st, how in covered: f.write("ROM OK     %s  (%s)\n" % (rom, how))
        for rom in uncovered: f.write("ROM NO ART %s\n" % rom)
        for rom, st, alts in ambiguous: f.write("ROM AMBIGUOUS %s  -> used '%s' (equally good: %s)\n" % (rom, st, "; ".join(alts)))
        for rom, other in shared: f.write("ROM SHARED KEY %s  (the console compares the first 60 characters of the name: it shows the same cover as '%s')\n" % (rom, other))
        for p, why in problems: f.write("PROBLEM    %s  (%s)\n" % (p, why))
        for st, other, why in same_game: f.write("SAME GAME  %s  (%s: '%s')\n" % (st, why, other))
        for st, other in same_title: f.write("SAME TITLE %s  (another release of '%s'; the console compares the first 60 characters, so both show that cover)\n" % (st, other))
        for p, why in repaired: f.write("REPAIRED   %s  (%s)\n" % (p, why))
        for k, p, why in unsupported: f.write("SKIPPED    %s  (%s)\n" % (p, why))
    say(f"  wrote {out_path}: {size:,} bytes, {len(games)} games, sha256 {sha}")
    say(f"  report: {rep}  (problems {len(problems)}, skipped {len(unsupported)})")
    if usage:
        say("  all packs in this folder on one USB drive (console memory): "
            + ", ".join(f"{sid} {b:,} B{'' if kind == 'indexed' else ' (older pack format, whole index in memory)'}{'' if ok else ' (WOULD BE REFUSED)'}"
                        for sid, kind, b, ok in usage))
        if resident: say(f"  the console can show artwork for up to {resident:,} of your installed games at a time (all systems together)")
        if not all(ok for _, _, _, ok in usage):
            say("  WARNING: these packs exceed the console's artwork memory; the console loads them in the order "
                + ", ".join(dev["load_order"]) + " and refuses each pack that no longer fits (its games show placeholder covers). "
                "Regenerate older-format packs with this generator: their catalogue then stays on the drive.")
    if S["status"] == "artwork_only":
        say(f"  note: LUAp0rt shows {S['name']} artwork but cannot play these games yet.")
    if S["status"] == "prepare":
        say(f"  note: PREPARED ON THIS PC ONLY. LUAp0rt has no {S['name']} library yet, so this pack is not for the drive; "
            f"when it has one, the pack is rebuilt from the same downloads with its real system number.")
        return 0
    say(f"  copy it to the USB drive as: LUAp0rt/artwork/luaport_art_{a.system}.pak")
    return 0

if __name__ == "__main__":
    sys.exit(main())
