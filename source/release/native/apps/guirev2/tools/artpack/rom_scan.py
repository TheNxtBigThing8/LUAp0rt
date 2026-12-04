#!/usr/bin/env python3
"""rom_scan.py -- find the games on a LUAp0rt USB drive or in a ROM folder (file NAMES only).

    scan(root, cfg) -> what is there, per system
    removable_drives() -> the USB drives Windows shows (for the menu / the setup app)

Nothing is opened, read, written or renamed: the scan only lists directory entries. A ROM is recognised by
its file extension (systems.json "rom_exts"); on a LUAp0rt USB drive the console reads ROMs from
LUAp0rt/roms/<system>/ only (not from sub-folders), so files elsewhere are reported, not counted.

One drive layout: everything of LUAp0rt lives in ONE folder at the top of the drive, <drive>/LUAp0rt/ (systems.json
device.usb.parent; the console maps exactly that folder). content_root() finds it for any choice; root_install() finds
an older installation that kept LUAp0rt's files in the drive's root, which the tools report and never change."""
import os

SKIP_DIRS = {"system volume information", "$recycle.bin", "found.000", ".trashes", ".spotlight-v100", ".fseventsd",
             "artwork", "saves", "bios"}
MAX_DEPTH, MAX_FILES = 6, 300000

def _systems(cfg):
    """systems whose games are looked for: every system with a frontend slot, plus 'prepare' systems (their artwork is
    made on the PC before LUAp0rt has a page for them)"""
    return [s for s in cfg["systems"] if s.get("status") != "disabled" and (s.get("index") is not None or s.get("status") == "prepare")]

def rom_dirs(s):
    """the folder names inside roms/ that hold this system's games, first = preferred (systems.json "rom_dirs";
    default: the system id)"""
    return list(s.get("rom_dirs") or [s["id"]])

def _entry(path, name, want_dir=True):
    """the entry of `path` called `name`, compared without case (FAT / exFAT are case-insensitive), with its real
    spelling; want_dir: folders only (False: files only; None: any kind). None if absent."""
    try:
        for e in os.scandir(path):
            if e.name.lower() == name.lower() and (want_dir is None or e.is_dir(follow_symlinks=False) == want_dir): return e.path
    except OSError:
        pass
    return None

def _child(path, name):
    """the FOLDER of `path` called `name` (any case), or None"""
    return _entry(path, name)

def usb_parent(cfg):
    """the ONE folder at the top of a USB drive that holds everything of LUAp0rt (the console maps exactly this folder:
    rom_storage.h LUAPORT_USB_PARENT_DIR)"""
    return cfg["device"].get("usb", {}).get("parent") or "LUAp0rt"

def content_root(chosen, cfg):
    """LUAp0rt's folder for a chosen drive or folder: the one place the tools put LUAp0rt's files.
    The OUTERMOST folder named LUAp0rt (any case) at or above the choice -- so choosing the LUAp0rt folder, a folder
    inside it, or a LUAp0rt folder inside it never leads to a LUAp0rt folder inside another one; else the chosen
    folder's own LUAp0rt folder (any case); else <chosen>/LUAp0rt, which does not exist yet. The real spelling is kept
    (setup_core.resolve refuses a folder not spelled exactly). Nothing is created here."""
    par = usb_parent(cfg)
    p = os.path.abspath(chosen); q = p; hit = None
    while True:
        if os.path.basename(q).lower() == par.lower(): hit = q
        up = os.path.dirname(q)
        if up == q: break
        q = up
    if hit: return _entry(os.path.dirname(hit), os.path.basename(hit)) or hit
    return _child(p, par) or os.path.join(p, par)

# LUAp0rt's own save folders (main.c FAV_LABEL; save_storage.c and its callers). No other program makes these.
SAVE_LABELS = ("_fefavs", "_romfnv", "_sessobs", "_real_mirror_ack", "_mirror_selftest", "_selftest")

def root_install(drive, cfg):
    """LUAp0rt's own files at the TOP of a drive -- an installation made for the older layout, which kept everything in
    the drive's root. -> relative paths ([] = none). Only LUAp0rt's own names count: its interface pack and the pack's
    notice, its artwork packs (luaport_art_*.pak), its BIOS files at bios/<system>/<file>, its save folders, its
    write-test file, and its folder set (assets + artwork + roms/<system> together). A lone roms or bios folder of another
    program does not. Directory entries only: nothing is opened, read or changed."""
    u, ui = cfg["device"].get("usb", {}), cfg["device"].get("ui_assets", {})
    def files(d):
        try: return [e for e in os.scandir(d) if e.is_file(follow_symlinks=False)]
        except OSError: return []
    out = []
    a = _child(drive, u.get("assets", "assets"))
    names = {ui.get("file", "luaport_assets.pak").lower(), os.path.basename(ui.get("notice", "assets/LUAPORT_ASSETS_NOTICE.txt")).lower()}
    if a: out += [f"{os.path.basename(a)}/{e.name}" for e in files(a) if e.name.lower() in names or e.name.lower() in {n + ".part" for n in names}]
    art = _child(drive, u.get("artwork", "artwork"))
    if art: out += [f"{os.path.basename(art)}/{e.name}" for e in files(art) if e.name.lower().startswith("luaport_art_") and e.name.lower().endswith((".pak", ".pak.part"))]
    b = _child(drive, u.get("bios", "bios"))
    if b:
        for s in cfg["systems"]:
            d = _child(b, s["id"]); want = {x["file"].lower() for x in s.get("bios", [])}
            if d and want: out += [f"{os.path.basename(b)}/{os.path.basename(d)}/{e.name}" for e in files(d) if e.name.lower() in want]
    sv = _child(drive, u.get("saves", "saves"))
    if sv: out += [f"{os.path.basename(sv)}/{os.path.basename(x)}" for x in (_child(sv, l) for l in SAVE_LABELS) if x]
    out += [e.name for e in files(drive) if e.name.lower().startswith(".luaport_write_probe_")]
    r = _child(drive, u.get("roms", "roms"))
    if a and art and r and any(_child(r, n) for s in _systems(cfg) for n in rom_dirs(s)):
        out += [os.path.basename(a) + "/", os.path.basename(art) + "/", os.path.basename(r) + "/"]
    return sorted(set(out), key=str.lower)

def find_usb_roms_dir(root, cfg):
    """the roms/ folder in LUAp0rt's folder for a chosen location (content_root), if it holds a system folder; else None.
    Only LUAp0rt's folder counts: games at the top of a drive are not where the console reads them."""
    roms = cfg["device"].get("usb", {}).get("roms", "roms")
    base = content_root(root, cfg)
    d = _child(base, roms) if os.path.isdir(base) else None
    return d if d and any(_child(d, n) for s in _systems(cfg) for n in rom_dirs(s)) else None

def usb_root_of(roms_dir, cfg):
    """LUAp0rt's folder for its roms folder (artwork/ lives next to roms/)"""
    return os.path.dirname(os.path.normpath(roms_dir))

def scan(root, cfg, luaport_root=False):
    """-> {"root", "layout": "luaport-usb" | "folder", "roms_dir" and "usb_root" (LUAp0rt's folder) for usb layout,
           "systems": {id: [file names]}  (sorted, without duplicates),
           "elsewhere": [(id, relative path)]   ROMs the console will NOT read where they are (usb layout only),
           "unknown": [(relative path, [ids])]  extension shared by several systems and no folder name to decide,
           "root_level": [relative paths]       an older installation at the top of the drive (root_install),
           "truncated": bool}
    luaport_root=True: `root` IS LUAp0rt's folder (Setup's own calls): exactly root/roms/<system> counts -- also before
    that folder exists -- and any other ROM under root is reported as one the console will not read."""
    root = os.path.abspath(root)
    syss = _systems(cfg)
    ext_map = {}
    for s in syss:
        for e in s["rom_exts"]: ext_map.setdefault(e.lower(), []).append(s["id"])
    ids = {s["id"] for s in syss}; byid = {s["id"]: s for s in syss}
    found = {s["id"]: set() for s in syss}
    out = {"root": root, "layout": "folder", "systems": {}, "elsewhere": [], "unknown": [], "truncated": False}
    roms = cfg["device"].get("usb", {}).get("roms", "roms")
    roms_dir = (_child(root, roms) or os.path.join(root, roms)) if luaport_root else find_usb_roms_dir(root, cfg)
    out["root_level"] = root_install(os.path.dirname(usb_root_of(roms_dir, cfg)) if roms_dir else root, cfg)
    seen = 0; sys_dirs = {}
    if roms_dir:                                       # LUAp0rt's folder: exactly what the console reads
        out["layout"], out["roms_dir"], out["usb_root"] = "luaport-usb", roms_dir, usb_root_of(roms_dir, cfg)
        for s in syss:
            exts = tuple(e.lower() for e in s["rom_exts"])
            for dn in rom_dirs(s):                         # every folder the console reads for this system
                d = _child(roms_dir, dn)
                if not d: continue
                sys_dirs.setdefault(s["id"], set()).add(os.path.normcase(d))
                try: entries = list(os.scandir(d))
                except OSError: continue
                for e in entries:
                    seen += 1
                    if e.is_file(follow_symlinks=False) and e.name.lower().endswith(exts) and not e.name.startswith("."): found[s["id"]].add(e.name)
    # everything else under root: counted for a plain folder, reported as "elsewhere" on a LUAp0rt drive
    stack = [(root, 0)]
    while stack:
        d, depth = stack.pop()
        try: entries = sorted(os.scandir(d), key=lambda e: e.name.lower())
        except OSError: continue
        for e in entries:
            if seen >= MAX_FILES: out["truncated"] = True; stack = []; break
            if e.name.startswith(".") or e.is_symlink(): continue
            if e.is_dir(follow_symlinks=False):
                if e.name.lower() in SKIP_DIRS or depth + 1 > MAX_DEPTH: continue
                stack.append((e.path, depth + 1)); continue
            seen += 1
            ext = os.path.splitext(e.name)[1].lower()
            cands = ext_map.get(ext)
            if not cands: continue
            rel = os.path.relpath(e.path, root)
            parts = {p.lower() for p in rel.split(os.sep)[:-1]}
            sid = cands[0] if len(cands) == 1 else next((c for c in cands if parts & ({c} | {n.lower() for n in rom_dirs(byid[c])})), None)
            if roms_dir:
                if sid and os.path.normcase(os.path.dirname(e.path)) in sys_dirs.get(sid, ()): continue                    # already counted
                out["elsewhere"].append((sid or "/".join(cands), rel))
            elif sid: found[sid].add(e.name)
            else: out["unknown"].append((rel, cands))
    out["systems"] = {sid: sorted(v, key=lambda n: (n.lower(), n)) for sid, v in found.items() if v}
    return out

def _kernel32():
    """Windows' kernel32 for this module. The three calls that ask how a drive is attached are fully typed (a handle is as
    wide as a pointer); the other calls are used exactly as before."""
    import ctypes
    from ctypes import wintypes as W
    k = ctypes.WinDLL("kernel32")
    k.CreateFileW.restype = ctypes.c_void_p
    k.CreateFileW.argtypes = [W.LPCWSTR, W.DWORD, W.DWORD, ctypes.c_void_p, W.DWORD, W.DWORD, ctypes.c_void_p]
    k.DeviceIoControl.restype = W.BOOL
    k.DeviceIoControl.argtypes = [ctypes.c_void_p, W.DWORD, ctypes.c_void_p, W.DWORD, ctypes.c_void_p, W.DWORD, ctypes.POINTER(W.DWORD), ctypes.c_void_p]
    k.CloseHandle.restype = W.BOOL
    k.CloseHandle.argtypes = [ctypes.c_void_p]
    return k

def _bus_type(k, device):
    """Windows' number for how a drive is attached (STORAGE_BUS_TYPE: 7 = USB, 11 = SATA, 17 = NVMe, ...), or None when
    Windows gives no answer. `device` is the drive's device name. It is opened with NO access rights -- neither reading
    nor writing, which needs no administrator -- only to ask Windows about the drive: nothing on the drive is read or
    changed."""
    import ctypes
    h = k.CreateFileW(device, 0, 3, None, 3, 0, None)                 # access: none; shared for reading and writing; OPEN_EXISTING
    if h is None or h == ctypes.c_void_p(-1).value: return None       # INVALID_HANDLE_VALUE
    try:
        ask = (ctypes.c_ubyte * 12)()                                 # STORAGE_PROPERTY_QUERY, all zero: StorageDeviceProperty, PropertyStandardQuery
        ans = (ctypes.c_ubyte * 1024)(); got = ctypes.c_ulong(0)      # the answer: a STORAGE_DEVICE_DESCRIPTOR
        if not k.DeviceIoControl(h, 0x002D1400, ask, 12, ans, 1024, ctypes.byref(got), None) or got.value < 32: return None   # IOCTL_STORAGE_QUERY_PROPERTY
        return int.from_bytes(bytes(ans[28:32]), "little")            # its BusType field
    finally:
        k.CloseHandle(h)

def _on_usb(k, letter):
    """True when Windows says the drive with this letter is attached over USB. False when it says anything else, or
    nothing: a drive is never listed on a guess."""
    try: return _bus_type(k, f"\\\\.\\{letter}:") == 7               # BusTypeUsb
    except Exception: return False                                    # noqa

def _own_drives(k):
    """the drive letters that are never offered, however they are attached: this computer's system drive, the drive that
    holds Windows and the drive that holds the user's own folder (these can be USB drives too, when Windows itself was
    started from one)"""
    import ctypes
    own = [os.environ.get("SystemDrive") or "C:", os.environ.get("SystemRoot"), os.environ.get("windir"), os.environ.get("USERPROFILE"), os.path.expanduser("~")]
    try:
        buf = ctypes.create_unicode_buffer(261)
        if k.GetWindowsDirectoryW(buf, 261): own.append(buf.value)
    except Exception: pass                               # noqa
    return {d[0].upper() for d in (os.path.splitdrive(p or "")[0] for p in own) if len(d) == 2 and d[1] == ":"}

def removable_drives():
    """[{"root": "E:\\", "label", "total", "free", "fs", "kind"}] for the USB drives Windows shows:
      kind "removable"  a drive Windows calls removable (a USB stick, a card in a reader) -- listed as before;
      kind "usb-disk"   a drive Windows calls fixed that is attached over USB (a USB hard drive or SSD) -- new in v1.0.
    A drive inside the computer is not listed. This computer's own drives (_own_drives) are never listed.
    LUAPORT_FAKE_DRIVES="a;b" replaces the list (tests); "-" = none."""
    fake = os.environ.get("LUAPORT_FAKE_DRIVES")
    if fake is not None:
        return [{"root": p, "label": "TEST", "total": 0, "free": 0, "fs": ""} for p in fake.split(";") if p and p != "-" and os.path.isdir(p)]
    if os.name != "nt": return []
    import ctypes, shutil, string
    k = _kernel32()
    try: k.SetErrorMode(1)                               # no "insert a disk" pop-ups for empty card readers
    except Exception: pass                               # noqa
    out = []; own = _own_drives(k)
    mask = k.GetLogicalDrives()
    for i, letter in enumerate(string.ascii_uppercase):
        if not (mask >> i) & 1: continue
        root = f"{letter}:\\"
        kind = k.GetDriveTypeW(ctypes.c_wchar_p(root))
        if kind not in (2, 3) or letter in own: continue               # DRIVE_REMOVABLE, DRIVE_FIXED; never this computer's own drive
        if kind == 3 and not _on_usb(k, letter): continue              # a fixed drive: only a USB hard drive or SSD, not a drive inside the computer
        label = ctypes.create_unicode_buffer(261); fs = ctypes.create_unicode_buffer(261)
        if not k.GetVolumeInformationW(ctypes.c_wchar_p(root), label, 261, None, None, None, fs, 261): continue   # no medium
        try: du = shutil.disk_usage(root)
        except OSError: continue
        out.append({"root": root, "label": label.value, "total": du.total, "free": du.free, "fs": fs.value, "kind": "removable" if kind == 2 else "usb-disk"})
    return out
