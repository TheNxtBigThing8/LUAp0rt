#!/usr/bin/env python3
"""setup_core.py -- everything LUAp0rt Setup does, without a window (so it can be tested without one).

USB / local only: no network transfer to a console, no FTP. The artwork steps are the generator's own
(artpack/artwork_job.py); the drive layout comes from artpack/systems.json, so a future system needs a
configuration entry, not new code here.

One drive layout: everything of LUAp0rt goes into ONE folder at the top of the drive, <drive>\\LUAp0rt\\.
resolve() turns the user's choice into that folder (never a LUAp0rt folder inside another one) and refuses a drive
that already has LUAp0rt's files directly in its root: such an installation is never changed, moved or migrated.
Every other function takes THAT folder -- LUAp0rt's folder -- as `usb`.

Rules kept by every function:
  - nothing is deleted, formatted, renamed or moved on the drive;
  - a file on the drive is replaced only when the caller passes the user's explicit yes;
  - copies go to <name>.part, are read back and compared (SHA-256) and only then renamed;
  - ROM files are only listed and copied, never opened for change; saves are never touched (Setup only creates
    the empty saves folder)."""
import contextlib, io, os, struct, sys, threading, time

HERE = os.path.dirname(os.path.abspath(__file__))
ART = os.path.join(os.path.dirname(HERE), "artpack")
sys.path.insert(0, ART); sys.path.insert(0, os.path.dirname(HERE))
import artwork_job as JOB
import libretro_fetch as LF
import luaport_artpack as AP
import rom_scan as RS
import usb_install as USB
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "music"))
import music_pack as MP

CFG = JOB.CFG
DEV = CFG["device"]

# ------------------------------------------------------------------ layout
def supported():
    return [s for s in CFG["systems"] if s.get("status") == "supported"]

def art_systems():
    """the systems Setup makes artwork for: every supported system, plus those systems.json marks setup_artwork
    (PlayStation: covers for the experimental PS1 library; Nintendo 64: prepared on the PC only)"""
    return [s for s in CFG["systems"] if s.get("status") == "supported" or (s.get("setup_artwork") and s.get("status") != "disabled")]

def art_games(usb):
    """{system id: [game file names on the drive]} for art_systems(), in catalogue order (read-only)"""
    sc = RS.scan(os.path.abspath(usb), CFG, luaport_root=True)
    return {s["id"]: sc["systems"].get(s["id"], []) for s in art_systems()}

def playable(s):
    """True if the current LUAp0rt build can START this system's games (not only list them)"""
    return s.get("status") == "supported" and s.get("playable", True)

def layout():
    """[(folder relative to LUAp0rt's folder, what it is for)] -- the folders LUAp0rt uses inside <drive>/LUAp0rt"""
    u = DEV.get("usb", {}); roms, art, bios = u.get("roms", "roms"), u.get("artwork", "artwork"), u.get("bios", "bios")
    out = [(u.get("assets", "assets"), "LUAp0rt's own interface pack (fonts, images, sounds, music)")]
    out += [(f"{roms}/{s['id']}", f"{s['name']} games ({', '.join('*' + e for e in s['rom_exts'])})" + ("" if playable(s) else " -- listed only for now"))
            for s in supported()]
    out.append((art, "artwork packs (luaport_art_<system>.pak)"))
    out += [(f"{bios}/{s['id']}", f"{s['name']} BIOS" + (" (needed to play)" if any(b.get("required") for b in s["bios"]) else " (optional)"))
            for s in supported() if s.get("bios")]
    out.append((u.get("saves", "saves"), "favorites and save backups (kept by the console)"))
    return out

def parent_name():
    """the name of LUAp0rt's folder at the top of the drive: LUAp0rt"""
    return RS.usb_parent(CFG)

def show(r):
    """a folder inside LUAp0rt's folder as the user sees it on the drive: LUAp0rt\\roms\\gba"""
    return "\\".join([parent_name()] + [x for x in r.split("/") if x])

# ------------------------------------------------------------------ the interface pack (fonts, images, sounds, music)
UI = DEV.get("ui_assets", {})
LUAPORT_ROOT = os.environ.get("LUAPORT_SETUP_ROOT") or os.path.abspath(os.path.join(HERE, "..", "..", "..", "..", ".."))   # EXPERIMENTAL copy: its launcher names the LUAp0rt program folder whose interface pack and backup files it uses

def assets_source():
    """the interface pack that came with the LUAp0rt program folder (LUAPORT_SETUP_ASSETS_SOURCE overrides it for tests)"""
    return os.environ.get("LUAPORT_SETUP_ASSETS_SOURCE") or os.path.join(LUAPORT_ROOT, *UI.get("source", "assets/luaport_assets.pak").split("/"))

def assets_dest(usb):
    return rel(usb, f"{DEV.get('usb', {}).get('assets', 'assets')}/{UI.get('file', 'luaport_assets.pak')}")

def asset_pack_state(path):
    """('missing' | 'ok' | 'invalid', detail) by the frontend loader's own rules (assets.c load_pack): "LPAK", version 1,
    1..256 entries, table inside the pack, total <= 64 MiB, the file at least as long as the pack says, every entry inside
    it -- and every entry the frontend asks for by name present."""
    if not os.path.exists(path): return "missing", ""
    try:
        size = os.path.getsize(path)
        with open(path, "rb") as f: b = f.read(16 + 48 * 256)
        if len(b) < 16 or b[:4] != b"LPAK" or struct.unpack_from("<I", b, 4)[0] != 1: return "invalid", "it is not a LUAp0rt pack"
        count, total = struct.unpack_from("<II", b, 8)
        if not (0 < count <= 256) or total < 16 + 48 * count or total > UI.get("max_bytes", 64 << 20): return "invalid", "its header is not plausible"
        if size < total: return "invalid", f"it is incomplete ({size:,} of {total:,} bytes)"
        names = set()
        for i in range(count):
            name, typ, w, h, off, sz = struct.unpack_from("<16sIIIII", b, 16 + 48 * i)
            if off + sz > total: return "invalid", "an entry points outside the pack"
            names.add(name.split(b"\0")[0].decode("latin1"))
        miss = [n for n in UI.get("entries", []) if n not in names]
        if miss: return "invalid", "it lacks " + ", ".join(miss)
        return "ok", f"{size / 1e6:,.0f} MB, {count} entries"
    except OSError as e:
        return "invalid", str(e)

def plan_assets(usb):
    """-> {"src", "dst", "state", "detail", "size"} with state: 'new' (not on the drive) | 'same' (the drive has this pack) |
    'different' (the drive has another VALID pack -- kept unless the user says replace) | 'damaged' (the file on the drive is
    not a usable pack -- still the user's file: replaced only after a yes) | 'no_source' / 'bad_source' (this LUAp0rt folder
    has no usable pack to install)"""
    src, dst = assets_source(), assets_dest(usb)
    out = {"src": src, "dst": dst, "detail": "", "size": os.path.getsize(src) if os.path.exists(src) else 0, "on_drive": asset_pack_state(dst)}
    s_state, s_detail = asset_pack_state(src)
    if s_state == "missing": out["state"] = "no_source"; out["detail"] = src; return out
    if s_state != "ok": out["state"] = "bad_source"; out["detail"] = s_detail; return out
    d_state, d_detail = out["on_drive"]
    if d_state == "missing": out["state"] = "new"
    elif d_state == "invalid": out["state"] = "damaged"; out["detail"] = d_detail
    else:
        out["state"] = "same" if USB._quick_sig(src) == USB._quick_sig(dst) and _sha(src) == _sha(dst) else "different"
        if out["state"] == "different":                             # RC1: LUAp0rt's earlier standard pack (any music) is updated, music kept
            try: rest = MP.rest_signature(dst)
            except Exception: rest = ""                             # noqa: not readable as a pack -> stays 'different'
            if rest and rest in UI.get("upgrade_from_rest", []):
                c = MP.classify(dst)
                keep = c["kind"] in ("custom", "earlier", "silent")             # v1.0: what the user chose is kept; LUAp0rt's own earlier music becomes this version's default
                if keep and c["frames"] * 4 > MP.max_music_bytes(src):          # v1.0: it does not fit beside the new sounds -> nothing is changed, and the page says why
                    mine = c["kind"] == "custom"                               # (an earlier LUAp0rt recording can be this long too: it was never the user's own file)
                    out["kept_why"] = (f"{'Your music' if mine else 'The music on the drive'} ({MP.mmss(c['seconds'])}) is longer than this LUAp0rt version allows ({MP.mmss(MP.max_music_seconds(src))}), so the pack was not updated. "
                                       "LUAp0rt works with it as it is, with the earlier menu sounds. To get the new sounds, "
                                       + ("choose your music again two steps on: Setup shortens it and fades its end." if mine else "choose the music two steps on: Setup asks before it replaces this recording."))
                else:
                    out["state"] = "upgrade"; out["keep_music"] = keep
                    out["music_note"] = ({"custom": "your own music is kept", "earlier": "the music on the drive is kept", "silent": "your choice of no music is kept"}.get(c["kind"])
                                         or MP.MUSIC.get("new_default_note", "with LUAp0rt's own music"))
    return out

def _sha(path):
    import hashlib
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 22), b""): h.update(b)
    return h.hexdigest()

def install_assets(usb, replace=False, progress=None, stop=None):
    """put the interface pack on the drive. A pack that is already there is NEVER replaced unless replace=True (the user's
    yes). -> 'installed' | 'replaced' | 'same' | 'kept' (another file is there and was left alone) | 'no_source' |
    'bad_source' | 'no_space'. The copy is verified (usb_install.copy_verified); the notice file is added if absent."""
    p = plan_assets(usb)
    if p["state"] in ("no_source", "bad_source", "same"): return p["state"]
    if p["state"] in ("different", "damaged") and not replace: return "kept"
    if p["state"] == "upgrade" and not replace:                     # RC1: the new pack, the drive's own music kept
        if p["size"] + (16 << 20) > USB.free_bytes(usb): return "no_space"
        if not p.get("keep_music"):                                 # v1.0: LUAp0rt's own earlier music -> this version's default music (the pack as it came)
            USB.copy_verified(p["src"], p["dst"], progress, stop); _copy_notice(p["dst"]); return "upgraded"
        ents, _ = MP.read_table(p["dst"]); e = MP._music_entry(ents)
        with open(p["dst"], "rb") as f: f.seek(e["off"]); music = f.read(e["size"])
        if len(music) != e["size"]: raise OSError("the music of the pack on the drive could not be read")
        work = os.path.join(music_work(), "upgrade_" + UI.get("file", "luaport_assets.pak"))
        MP.build_pack(p["src"], music, work)
        USB.copy_verified(work, p["dst"], progress, stop)
        try: os.remove(work)
        except OSError: pass
        _copy_notice(p["dst"])
        return "upgraded"
    if p["size"] + (8 << 20) > USB.free_bytes(usb): return "no_space"
    USB.copy_verified(p["src"], p["dst"], progress, stop)
    _copy_notice(p["dst"])
    return "installed" if p["state"] == "new" else "replaced"

def _own_old_notice(nd, notice):
    """v1.0: True when the file on the drive is LUAp0rt's own notice from an earlier pack (it describes the pack it came with)"""
    try:
        with open(nd, "rb") as f: cur = f.read()
        return cur.startswith(b"LUAp0rt interface pack -- luaport_assets.pak") and cur != open(notice, "rb").read()
    except OSError:
        return False

def _copy_notice(dst):
    """put the pack's notice (origin, credits, the note about your own music) beside it, unless a file of that name is there"""
    notice = os.path.join(LUAPORT_ROOT, *UI.get("notice", "").split("/")) if UI.get("notice") else ""
    nd = os.path.join(os.path.dirname(dst), os.path.basename(notice)) if notice else ""
    if notice and os.path.exists(notice) and (not os.path.exists(nd) or _own_old_notice(nd, notice)):
        try: USB.copy_verified(notice, nd)
        except Exception: pass                                      # noqa: the credits file is a courtesy, never a reason to fail

# ------------------------------------------------------------------ automatic save backups (the backup policy on the drive)
# The console copies a changed game save to the drive after a game ONLY while a valid policy file is on the drive
# (saves/_mpolicy/0000000000000000/policy.bin; the console reads that one file, and absent or invalid means off). The
# policy is DATA made and verified on the backend side and shipped with LUAp0rt; Setup copies those exact bytes or removes
# them, and never makes or edits a policy. Nothing else under saves/ is ever read, changed or removed here.
BK = DEV.get("backup_policy", {})

def backup_dir(usb):
    return rel(usb, f"{DEV.get('usb', {}).get('saves', 'saves')}/{BK.get('folder', '_mpolicy/0000000000000000')}")

def backup_source():
    """the folder of the LUAp0rt program folder that holds the shipped policy files (LUAPORT_SETUP_BACKUP_SOURCE overrides it for tests)"""
    return os.environ.get("LUAPORT_SETUP_BACKUP_SOURCE") or os.path.join(LUAPORT_ROOT, *BK.get("source", "backup").split("/"))

def _bk_files():
    return [(f["name"], int(f["bytes"]), f["sha256"]) for f in BK.get("files", [])]

def _bk_main():
    """the file the console reads (the last one in the install order): policy.bin"""
    return _bk_files()[-1]

def _fnv32(b):
    h = 0x811C9DC5
    for x in b: h = ((h ^ x) * 0x01000193) & 0xFFFFFFFF
    return h

def policy_describe(b):
    """('ok', what it allows in words) | ('invalid', why) for the bytes of a policy.bin, by the console's own rules
    (save_mirror_policy.c lpmp_parse): 128 bytes, 'LPMP' v1, 'LPMQ' footer, FNV-1a of the first 120 bytes, a mode of
    first backups and/or updates, epoch >= 1, at most 4 named games (0 = every game)."""
    if len(b) != 128: return "invalid", f"it is {len(b):,} bytes, not 128"
    u32 = lambda o: struct.unpack_from("<I", b, o)[0]
    if b[:4] != b"LPMP" or (u32(4) & 0xFFFF) != 1 or b[124:128] != b"LPMQ": return "invalid", "it is not a LUAp0rt backup policy"
    if u32(120) != _fnv32(b[:120]) or (u32(4) >> 16) or any(b[88:120]): return "invalid", "its checksum does not match"
    mode, systems, epoch, cnt = u32(8), u32(12), u32(16), u32(20)
    if not mode or mode & ~3 or not epoch or cnt > 4: return "invalid", "a field is out of range"
    names = [s["name"] for s in supported() if systems >> int(BK.get("system_bits", {}).get(s["id"], 31)) & 1]
    what = {1: "first backups only", 2: "updates of existing backups only", 3: "first backups and updates"}[mode]
    who = "every game" if cnt == 0 else f"{cnt} named game(s) only"
    return "ok", f"{who} of {', '.join(names) if names else 'no system this LUAp0rt version knows'}; {what}"

def backup_source_state():
    """('ok', '') | ('no_source', path) | ('bad_source', which file) -- are the shipped policy files in the program folder, and exact?"""
    src = backup_source()
    for name, size, sha in _bk_files():
        p = os.path.join(src, name)
        if not os.path.isfile(p): return "no_source", p
        if os.path.getsize(p) != size or _sha(p) != sha: return "bad_source", name
    return ("ok", "") if _bk_files() else ("no_source", src)

def backup_state(usb):
    """what the drive says about automatic save backups, judged the way the console judges it (by policy.bin alone)
    -> {"state", "text", "complete"}; state: 'on' (the drive has LUAp0rt's own policy) | 'off' (no policy.bin) |
    'other' (another VALID policy: the console follows it) | 'damaged' (a policy.bin the console rejects, so backups are
    off). complete = every shipped file is there and exact (only meaningful for 'on')."""
    d = backup_dir(usb); name, size, sha = _bk_main(); main = os.path.join(d, name)
    if not os.path.isfile(main):
        return {"state": "off", "complete": False, "text": "off (no backup policy on the drive)"}
    try: b = open(main, "rb").read(4096)
    except OSError as e: return {"state": "damaged", "complete": False, "text": f"off (the policy file on the drive cannot be read: {e})"}
    if len(b) == size and _sha(main) == sha:
        complete = all(os.path.isfile(os.path.join(d, n)) and os.path.getsize(os.path.join(d, n)) == s and _sha(os.path.join(d, n)) == h for n, s, h in _bk_files())
        return {"state": "on", "complete": complete, "text": "on (" + policy_describe(b)[1] + ")"}
    st, what = policy_describe(b)
    earlier = {x["sha256"]: x["label"] for x in BK.get("earlier", [])}
    if st == "ok" and _sha(main) in earlier:                         # RC1: an earlier LUAp0rt policy -> updated without asking
        return {"state": "older", "complete": False, "text": f"on, with an earlier LUAp0rt policy ({earlier[_sha(main)]})"}
    if st == "ok": return {"state": "other", "complete": False, "text": f"on, with another policy than LUAp0rt's own ({what})"}
    return {"state": "damaged", "complete": False, "text": f"off (the policy file on the drive is not valid: {what})"}

def backup_enable(usb, replace=False):
    """turn automatic save backups on: copy LUAp0rt's own policy files into saves/_mpolicy/0000000000000000 (the
    sentinel first, policy.bin last; each copy is read back and compared). -> 'installed' | 'same' | 'repaired' (policy.bin
    was right, a missing sentinel was added) | 'kept' (another or a damaged policy is there and was left alone) |
    'replaced' | 'no_source' | 'bad_source'. Another policy is replaced only with replace=True (the user's yes), and then
    it is removed in the removal order first. Nothing else on the drive is read, changed or removed."""
    s_state, _ = backup_source_state()
    if s_state != "ok": return s_state
    st = backup_state(usb); src = backup_source(); d = backup_dir(usb)
    if st["state"] == "on" and st["complete"]: return "same"
    if st["state"] == "older":                                     # RC1: LUAp0rt's own earlier policy: replaced in the removal order first
        backup_disable(usb)
    if st["state"] in ("other", "damaged"):
        if not replace: return "kept"
        backup_disable(usb)
    os.makedirs(d, exist_ok=True)
    for name, size, sha in _bk_files():
        dst = os.path.join(d, name)
        if os.path.isfile(dst) and os.path.getsize(dst) == size and _sha(dst) == sha: continue
        if os.path.exists(dst): os.remove(dst)                      # a wrong sentinel beside the right (or no) policy.bin
        if USB.copy_verified(os.path.join(src, name), dst) != sha: raise OSError(f"{name} on the drive does not match after copying")
    return "repaired" if st["state"] == "on" else "updated" if st["state"] == "older" else "replaced" if st["state"] in ("other", "damaged") else "installed"

def backup_disable(usb):
    """turn automatic save backups off: remove policy.bin first (the file the console reads), then its sentinel. Only
    these two files; the folder, every backup already on the drive and everything else stay. -> 'disabled' | 'already_off'"""
    d = backup_dir(usb); gone = False
    for name, _, _ in reversed(_bk_files()):
        p = os.path.join(d, name)
        if os.path.isfile(p): os.remove(p); gone = True
    return "disabled" if gone else "already_off"

# ------------------------------------------------------------------ background music (one entry of the interface pack)
# The console plays its menu music from the pack (audio_mix.c) and has no reader for a separate music file, so the music
# is chosen HERE: the standard pack (LUAp0rt's original track), a pack built around the user's WAV file, or a silent one.
_music_cache = {}

def music_state(usb):
    """what background music the drive has -> {"kind": 'default' | 'custom' | 'earlier' | 'silent' | 'none' | 'no_pack' |
    'damaged', "seconds", "label", "standard_rest" (everything except the music equals this LUAp0rt folder's pack), "text"}"""
    dst, src = assets_dest(usb), assets_source()
    st, _ = asset_pack_state(dst)
    if st != "ok":
        k = "no_pack" if st == "missing" else "damaged"
        return {"kind": k, "seconds": 0.0, "label": "", "standard_rest": False,
                "text": "nothing yet (the interface pack is not on the drive)" if k == "no_pack" else "unknown (the interface pack on the drive is damaged)"}
    def sig(path): st_ = os.stat(path); return (path, st_.st_size, st_.st_mtime_ns)
    key = (sig(dst), sig(src) if os.path.exists(src) else None)
    if key not in _music_cache:
        try:
            c = MP.classify(dst)
            c["standard_rest"] = asset_pack_state(src)[0] == "ok" and MP.rest_signature(dst) == MP.rest_signature(src)
        except MP.MusicError:
            c = {"kind": "damaged", "seconds": 0.0, "label": "", "standard_rest": False}
        _music_cache.clear(); _music_cache[key] = c
    c = dict(_music_cache[key]); c["text"] = music_text(c)
    return c

def music_text(c):
    k = c["kind"]
    if k == "default": return f"the default LUAp0rt music ({MP.mmss(c['seconds'])}, with piano)"
    if k == "previous": return f"LUAp0rt's earlier music ({MP.mmss(c['seconds'])}, without the piano)"
    if k == "custom": return f"your own music ({MP.mmss(c['seconds'])})"
    if k == "earlier": return f"an earlier LUAp0rt recording, {c['label']} ({MP.mmss(c['seconds'])})"
    if k == "silent": return "no music (silence)"
    if k == "damaged": return "unknown (the interface pack on the drive is damaged)"
    return "no music"

def music_limit_seconds():
    """the longest custom track, in seconds (the pack must not grow beyond the size proven on hardware)"""
    try: return MP.max_music_seconds(assets_source())
    except MP.MusicError: return 0.0

def music_probe(wav):
    """look at a file the user chose -> (facts, [plain sentences]); raises MP.MusicError with a plain reason if it cannot be used"""
    p = MP.probe_wav(wav, assets_source())
    return p, MP.describe(p)

def music_same(state, choice):
    """True when the drive already has what <choice> would install"""
    return state.get("standard_rest", False) and {"default": "default", "none": "silent"}.get(choice) == state["kind"]

def music_question(state):
    """the question to ask before the pack on the drive is replaced, or None when nothing would be lost"""
    k = state["kind"]
    if k == "custom": return "Your own music is on the drive now. Replace it?\n\nChoose No to keep it."
    if k == "earlier":
        return (f"The drive has an earlier LUAp0rt music recording ({state['label']}). This version of LUAp0rt no longer includes it, "
                "so Setup cannot put it back later. Replace it?\n\nChoose No to keep it.")
    if k == "damaged": return "The interface pack on the drive is damaged. Replace it with a new one?\n\nChoose No to leave the file as it is."
    if k != "no_pack" and not state.get("standard_rest"):
        return ("The interface pack on the drive is not the pack that came with this LUAp0rt (it may be customised, or from another version). "
                "Changing the music replaces the whole pack. Replace it?\n\nChoose No to keep it.")
    return None

def music_work():
    """where a pack with the user's music is built before it is copied to the drive (the user's own folder, never the LUAp0rt folder)"""
    return os.path.join(default_work(), "music")

def music_apply(usb, choice, wav=None, ask=None, progress=None, stop=None, work=None):
    """set the drive's background music. choice: 'keep' | 'default' | 'own' (wav = the user's file) | 'none'.
    The pack on the drive is exchanged for a verified copy. If that would lose custom music, an earlier recording, or a
    pack that is not this folder's, ask('replace_music', question) must return True first.
    -> {"status": 'kept' | 'same' | 'installed' | 'declined' | 'error' | 'no_space' | 'no_source' | 'cancelled',
        "message", "music": the drive's music afterwards, "made": facts about a pack that was built}"""
    res = {"status": "kept", "message": "", "made": None}
    def done(status, message=""):
        res["status"], res["message"] = status, message; res["music"] = music_state(usb); return res
    if choice == "keep": return done("kept")
    src, dst = assets_source(), assets_dest(usb)
    if asset_pack_state(src)[0] != "ok":
        return done("no_source", "The LUAp0rt program folder has no usable interface pack (assets\\luaport_assets.pak), so the music cannot be set.")
    state = music_state(usb)
    if music_same(state, choice): return done("same")
    try:
        if choice == "own": MP.probe_wav(wav, src)                    # a file that cannot be used is refused before anything is asked or changed
        q = music_question(state)
        if q and not (ask and ask("replace_music", q)): return done("declined", "The music on the drive was not changed.")
        if choice == "default": new = src
        else:
            new = os.path.join(work or music_work(), UI.get("file", "luaport_assets.pak"))
            res["made"] = MP.make_pack(src, new, choice, wav, (lambda fr, label: progress(0.7 * fr, label)) if progress else None, stop)
        if os.path.getsize(new) + (8 << 20) > USB.free_bytes(usb):
            return done("no_space", f"There is not enough free space on the drive ({os.path.getsize(new) / 1e6:,.0f} MB needed). The music on the drive was not changed.")
        USB.copy_verified(new, dst, (lambda d, t, what: progress(0.7 + 0.3 * d / max(t, 1) * (0.5 if what == "copying" else 1.0), "Copying to the drive" if what == "copying" else "Checking the copy")) if progress else None, stop)
        _copy_notice(dst)
    except KeyboardInterrupt:
        return done("cancelled", "Stopped. The music on the drive was not changed.")
    except MP.MusicError as e:
        return done("error", str(e))
    except OSError as e:
        return done("error", f"The music could not be installed ({e}). The music on the drive was not changed.")
    return done("installed")

def rel(usb, r): return os.path.join(usb, *r.split("/"))
def default_work():
    """Setup's own working folder for the packs it builds before copying them to the drive (never the folder the
    generator's menu uses, so a pack made there is not overwritten from here)"""
    return os.environ.get("LUAPORT_SETUP_WORK") or os.path.join(JOB.default_out(), "LUAp0rt Setup")
def drives(): return RS.removable_drives()

def looks_like_system_drive(path):
    """True for a Windows system drive root or the user's profile -- never a place to set up"""
    p = os.path.normcase(os.path.abspath(path)).rstrip("\\/")
    sysdrive = os.path.normcase(os.environ.get("SystemDrive", "C:")).rstrip("\\/")
    return p == sysdrive or p == os.path.normcase(os.path.expanduser("~")).rstrip("\\/") or os.path.isdir(os.path.join(path, "Windows", "System32"))

def _inside(path, folder):
    a, b = os.path.normcase(os.path.abspath(path)), os.path.normcase(os.path.abspath(folder))
    return a == b or a.startswith(b.rstrip("\\/") + os.sep)

def resolve(chosen, listed=False):
    """Where Setup works for a chosen drive or folder, and whether it may work there at all. Read-only.
    -> {"chosen", "root": LUAp0rt's folder (every other function's `usb`; it may not exist yet), "drive": the folder
        that holds it, "problems": [sentences] -- any problem means Setup must not work there --, "notes": [sentences],
        "root_level": [LUAp0rt files found at the top of the drive]}
    listed: the choice is a drive from the drive list (so it is the top of a drive)."""
    chosen = os.path.abspath(chosen); par = parent_name()
    root = RS.content_root(chosen, CFG); drive = os.path.dirname(root)
    out = {"chosen": chosen, "root": root, "drive": drive, "problems": [], "notes": [], "root_level": []}
    bad = out["problems"].append
    if looks_like_system_drive(chosen) or looks_like_system_drive(drive):
        bad("That is this computer's own drive or your user folder, not a USB drive. Please choose the USB drive.")
        return out
    if _inside(chosen, LUAPORT_ROOT) or _inside(root, LUAPORT_ROOT):
        bad("That is the LUAp0rt program folder (or a folder inside it), not a USB drive. Please choose the USB drive.")
        return out
    if os.path.exists(root) and not os.path.isdir(root):
        bad(f"There is a file named {os.path.basename(root)} in {drive}, where LUAp0rt's folder goes. Rename or move that file, then choose the drive again.")
    elif os.path.isdir(root) and os.path.basename(root) != par:
        bad(f"The folder {root} must be named exactly {par} (the PS5 looks for that name). Rename it to {par}, then choose the drive again.")
    rl = out["root_level"] = RS.root_install(drive, CFG)
    if rl:
        named = [x for x in rl if not x.endswith("/")] + [x for x in rl if x.endswith("/")]     # files first: they say most
        shown = ", ".join(x.rstrip("/").replace("/", "\\") for x in named[:3]) + (", ..." if len(named) > 3 else "")
        bad(f"This drive already has LUAp0rt files at its top level ({shown}). Setup keeps everything in one folder, {par}, "
            f"and does not change, move or delete an existing installation. Use another drive, or first move those files into "
            f"{par}\\ yourself (see LUAPORT_USB_SETUP_README.md).")
    if not listed and not out["problems"] and not os.path.ismount(drive):
        out["notes"].append(f"{drive} is not the top of a drive. The PS5 finds LUAp0rt only in a {par} folder at the top of the USB drive, "
                            f"so copy {root} there before you use it.")
    return out

# ------------------------------------------------------------------ look (read-only)
def bios_state(usb, s):
    """[(spec, state, detail)] with state 'ok' | 'missing' | 'invalid'"""
    out = []
    for spec in s.get("bios", []):
        p = rel(usb, f"{DEV.get('usb', {}).get('bios', 'bios')}/{s['id']}/{spec['file']}")
        if not os.path.exists(p): out.append((spec, "missing", p)); continue
        ok, why = check_bios(p, spec)
        out.append((spec, "ok" if ok else "invalid", p if ok else why))
    return out

def check_bios(path, spec):
    """(True, '') if the file has the size and first byte the console checks, else (False, reason)"""
    try:
        size = os.path.getsize(path)
        if spec.get("size") and size != spec["size"]: return False, f"it is {size:,} bytes; a {spec['label']} is {spec['size']:,} bytes"
        if "first_byte" in spec:
            with open(path, "rb") as f: b = f.read(1)
            if not b or b[0] != spec["first_byte"]: return False, f"it does not start like a {spec['label']}"
        return True, ""
    except OSError as e:
        return False, str(e)

def pack_state(path):
    """('missing' | 'ok' | 'damaged', games, bytes, note) for an artwork pack"""
    if not os.path.exists(path): return "missing", 0, 0, ""
    size = os.path.getsize(path)
    try:
        with open(path, "rb") as f: hdr = f.read(16)
        if len(hdr) < 16 or hdr[:4] != b"LPAK": return "damaged", 0, size, "not an artwork pack"
        total = int.from_bytes(hdr[12:16], "little")
        if total != size: return "damaged", 0, size, f"incomplete: {size:,} of {total:,} bytes (copy it again)"
        u = AP.pack_index_usage(path, DEV)
        if not u: return "damaged", 0, size, "unreadable entry table"
        return "ok", (u[1] if u[0] == "indexed" else u[2]), size, ("" if u[0] == "indexed" else "older pack format")
    except OSError as e:
        return "damaged", 0, size, str(e)

def pack_cover_keys(path):
    """the console keys (48-bit) that have box art in a pack -- from its game index, or its entry table for an older pack"""
    keys = set()
    with open(path, "rb") as f:
        hdr = f.read(16); count = struct.unpack_from("<I", hdr, 8)[0]
        e0 = f.read(48); typ, w, h, off, size = struct.unpack_from("<IIIII", e0, 16)
        if typ == 7 and e0[:16].split(b"\0")[0] == b"gameidx1":
            f.seek(off); H = struct.unpack("<16I", f.read(64)); n, rec, recs_off = H[2], H[3], H[7]
            f.seek(off + recs_off); data = f.read(n * rec)
            for i in range(n):
                if struct.unpack_from("<I", data, i * rec + 304)[0] & 1: keys.add(struct.unpack_from("<Q", data, i * rec)[0] & 0xFFFFFFFFFFFF)
        else:
            f.seek(16)
            for _ in range(count):
                e = f.read(48); nm = e[:16].split(b"\0")[0]
                if nm.startswith(b"bx:") and struct.unpack_from("<I", e, 16)[0] == 1: keys.add(int(nm[3:], 16))
    return keys

def coverage(path, rom_names):
    """how many of these ROM file names find a cover in the pack, by the console's own key rule"""
    try: keys = pack_cover_keys(path)
    except (OSError, ValueError, struct.error): return 0
    return sum(1 for r in rom_names if (AP.LS.gui_key(r) & 0xFFFFFFFFFFFF) in keys)

def inspect(usb):
    """what is on the drive now (read-only): folders, games per system, BIOS, packs, free space"""
    usb = os.path.abspath(usb)
    info = {"root": usb, "dirs": [(r, what, os.path.isdir(rel(usb, r))) for r, what in layout()], "systems": {}, "elsewhere": [], "bios": {}, "packs": {},
            "assets": asset_pack_state(assets_dest(usb))}
    try:
        import shutil
        du = shutil.disk_usage(USB.existing(usb)); info["free"], info["total"] = du.free, du.total
    except OSError:
        info["free"] = info["total"] = 0
    sc = RS.scan(usb, CFG, luaport_root=True)                       # exactly LUAp0rt/roms/<system>, as the console reads it
    info["layout_ok"] = os.path.isdir(sc["roms_dir"])
    info["elsewhere"] = sc.get("elsewhere", [])
    art = DEV.get("usb", {}).get("artwork", "artwork")
    for s in supported():
        info["systems"][s["id"]] = sc["systems"].get(s["id"], [])
        info["bios"][s["id"]] = bios_state(usb, s)
        info["packs"][s["id"]] = pack_state(rel(usb, f"{art}/luaport_art_{s['id']}.pak"))
    return info

# ------------------------------------------------------------------ prepare
def prepare(usb):
    """create LUAp0rt's folder and the folders inside it that are missing; returns the ones created (relative to it).
    Existing folders and files are untouched; nothing is made outside LUAp0rt's folder except that folder itself."""
    made = []
    for r, _ in layout():
        p = rel(usb, r)
        if not os.path.isdir(p): os.makedirs(p, exist_ok=True); made.append(r)
    return made

# ------------------------------------------------------------------ add games / BIOS
def plan_add(usb, paths):
    """where each chosen file would go: [{"src", "dst", "sid", "state"}] with state 'new' | 'same' (already there,
    same size) | 'different' (a file with that name exists and differs) | 'unknown' (not a game type LUAp0rt plays)"""
    ext = {e.lower(): s["id"] for s in supported() for e in s.get("play_exts", s["rom_exts"])}   # RC1: the files the console lists
    roms = DEV.get("usb", {}).get("roms", "roms"); out = []
    paths = list(paths)
    for src in list(paths):                                         # RC1: a .cue brings the track files it names
        if os.path.splitext(src)[1].lower() == ".cue" and os.path.isfile(src):
            for t in cue_tracks(src):
                if t not in paths: paths.append(t)
    track = {os.path.normcase(os.path.abspath(t)) for p in paths if os.path.splitext(p)[1].lower() == ".cue" and os.path.isfile(p) for t in cue_tracks(p)}
    for src in paths:
        sid = ext.get(os.path.splitext(src)[1].lower()) or ("ps1" if os.path.normcase(os.path.abspath(src)) in track else None)
        if not sid or not os.path.isfile(src): out.append({"src": src, "dst": None, "sid": None, "state": "unknown"}); continue
        dst = rel(usb, f"{roms}/{sid}/{os.path.basename(src)}")
        if os.path.normcase(os.path.abspath(src)) == os.path.normcase(os.path.abspath(dst)): state = "same"
        elif not os.path.exists(dst): state = "new"
        else: state = "same" if os.path.getsize(dst) == os.path.getsize(src) else "different"
        out.append({"src": src, "dst": dst, "sid": sid, "state": state, "size": os.path.getsize(src)})
    return out

def cue_tracks(cue):
    """the track files a .cue sheet names (FILE "<name>" <type>), as paths beside the .cue that exist; bounded and read-only"""
    out = []
    try:
        with open(cue, "rb") as f: text = f.read(1 << 16).decode("latin-1")
    except OSError: return out
    for line in text.splitlines():
        s = line.strip()
        if not s.upper().startswith("FILE"): continue
        s = s[4:].strip()
        name = s[1:s.find('"', 1)] if s.startswith('"') and s.find('"', 1) > 0 else s.rsplit(" ", 1)[0]
        name = os.path.basename(name.replace("\\", "/"))
        p = os.path.join(os.path.dirname(cue), name)
        if name and os.path.isfile(p) and p not in out: out.append(p)
    return out

def add_files(items, replace=False, progress=None, stop=None):
    """copy the planned 'new' files (and the 'different' ones only if replace=True, the user's yes).
    -> {"copied": n, "skipped": n, "failed": [(src, reason)]}"""
    res = {"copied": 0, "skipped": 0, "failed": []}
    todo = [i for i in items if i["state"] == "new" or (i["state"] == "different" and replace)]
    res["skipped"] = len(items) - len(todo)
    total = sum(i["size"] for i in todo) or 1; base = 0
    for i in todo:
        if stop is not None and stop.is_set(): res["cancelled"] = True; break
        def prog(d, t, phase, b=base, name=os.path.basename(i["src"])):
            if progress: progress(b + (d // 2 if phase == "copying" else t // 2 + d // 2), total, name)
        try:
            USB.copy_verified(i["src"], i["dst"], prog, stop)
            res["copied"] += 1
        except KeyboardInterrupt:
            res["cancelled"] = True; break
        except Exception as e:                                      # noqa
            res["failed"].append((i["src"], str(e)))
        base += i["size"]
    return res

def plan_bios(usb, sid, src):
    """-> {"ok", "why", "dst", "state": 'new' | 'same' | 'different'} for putting a BIOS file on the drive"""
    s = CFG["sys"][sid]; spec = s["bios"][0]
    ok, why = check_bios(src, spec)
    dst = rel(usb, f"{DEV.get('usb', {}).get('bios', 'bios')}/{sid}/{spec['file']}")
    state = "new" if not os.path.exists(dst) else ("same" if USB._quick_sig(src) == USB._quick_sig(dst) else "different")
    return {"ok": ok, "why": why, "dst": dst, "src": src, "state": state, "label": spec["label"]}

def bios_candidates(usb, s, spec=None):
    """v1.0: files in the system's BIOS folder that pass the console's own check but do not have the name LUAp0rt reads.
    They are OFFERED for renaming (the Games page), never renamed without a yes. [] when the BIOS has its proper name."""
    spec = spec or s["bios"][0]; d = rel(usb, f"{DEV.get('usb', {}).get('bios', 'bios')}/{s['id']}")
    if not os.path.isdir(d) or os.path.exists(os.path.join(d, spec["file"])): return []
    return [os.path.join(d, f) for f in sorted(os.listdir(d))
            if os.path.isfile(os.path.join(d, f)) and not f.lower().endswith(".part") and check_bios(os.path.join(d, f), spec)[0]]

def bios_rename(usb, sid, path):
    """v1.0: give a BIOS file that is on the drive the name LUAp0rt reads. Never overwrites: refused when a file of that
    name is there. The file's content is not touched. -> {"status": 'ok' | 'refused' | 'error', "message", "dst"}"""
    spec = CFG["sys"][sid]["bios"][0]; d = rel(usb, f"{DEV.get('usb', {}).get('bios', 'bios')}/{sid}"); dst = os.path.join(d, spec["file"])
    if os.path.normcase(os.path.dirname(os.path.abspath(path))) != os.path.normcase(os.path.abspath(d)):
        return {"status": "refused", "message": "the file is not in LUAp0rt's BIOS folder", "dst": dst}
    if os.path.exists(dst): return {"status": "refused", "message": f"a file named {spec['file']} is already there", "dst": dst}
    ok, why = check_bios(path, spec)
    if not ok: return {"status": "refused", "message": why, "dst": dst}
    try: os.rename(path, dst)
    except OSError as e: return {"status": "error", "message": str(e), "dst": dst}
    return {"status": "ok", "message": "", "dst": dst}

# ------------------------------------------------------------------ artwork (the generator's own steps)
class _Lines(io.TextIOBase):
    """forwards the pack builder's printed lines to the caller"""
    def __init__(self, cb): self.cb, self.buf = cb, ""
    def write(self, s):
        self.buf += s
        while "\n" in self.buf:
            line, self.buf = self.buf.split("\n", 1)
            if line.strip(): self.cb(line.rstrip())
        return len(s)

def artwork(usb, mode, kind_choice="bx", out=None, cache=None, ev=None, ask=None, stop=None, sel="usa-world", art_dirs=None, systems=None, hero=False):
    """Make artwork packs and put them on the drive. mode: 'mine' (the games on the drive), 'all' (complete
    collection, region choice `sel`), 'local' (art_dirs = {system: folder}).
    ev(kind, **data): 'status' (text), 'log' (text), 'progress' (label, done, total), 'plan' (plan), 'installed' (path).
    ask(key, text) -> bool for: 'download' (start it?), 'failed' (build without the failed images?), 'replace' (replace the
    pack on the drive / the PC?). Every question defaults to no when ask is None.
    -> {"status": 'ok' | 'cancelled' | 'nothing' | 'error', "message", "built": {sid: rc}, "installed": [paths], "plans": [...]}"""
    ev = ev or (lambda kind, **d: None); ask = ask or (lambda key, text: False)
    out = out or default_work(); cache = cache or JOB.default_cache()
    res = {"status": "ok", "message": "", "built": {}, "installed": [], "plans": [], "summary": [], "log_file": os.path.join(out, "setup_log.txt")}
    os.makedirs(out, exist_ok=True)
    logf = open(res["log_file"], "a", encoding="utf-8", newline="\n")
    logf.write(f"\n==== LUAp0rt Setup artwork run {time.strftime('%Y-%m-%d %H:%M:%S')}  mode={mode}  drive={usb}\n")
    user_ev = ev
    def ev(kind, **d):                                 # everything also goes to the log file, with the builder's full output
        if kind in ("status", "log"): logf.write(d["text"] + "\n"); logf.flush()
        user_ev(kind, **d)
    try:
        return _artwork(usb, mode, kind_choice, out, cache, ev, ask, stop, sel, art_dirs, systems, res, logf, hero)
    finally:
        logf.write(f"result: {res['status']} {res['message']}\n"); logf.close()

def _artwork(usb, mode, kind_choice, out, cache, ev, ask, stop, sel, art_dirs, systems, res, logf, hero=False):
    def cancelled(): return stop is not None and stop.is_set()
    def done(status, message): res["status"], res["message"] = status, message; return res
    sc = RS.scan(usb, CFG, luaport_root=True)
    if mode == "mine":
        ok_ids = {s["id"] for s in art_systems()}                   # 'mine': the chosen systems (systems=None: all) that have games on the drive
        todo = [s for s in sc["systems"] if s in ok_ids and (not systems or s in systems)]
        if not todo: return done("nothing", "There are no games on the drive yet. Add games first, then make their artwork." if not systems
                                 else "None of the chosen systems has games on the drive.")
    else:
        todo = systems or [s["id"] for s in supported()]
    plans = []
    try:
        for s in todo:
            if cancelled(): return done("cancelled", "Cancelled. Nothing was changed.")
            S = CFG["sys"][s]
            if mode == "local":
                d = (art_dirs or {}).get(s)
                if not d: continue
                plans.append({"sys": s, "name": S["name"], "mode": "local", "hero": False, "sel": None, "no_snaps": kind_choice == "bx", "no_titles": kind_choice == "bx", "art_dir": d})
                continue
            ev("status", text=f"Reading the artwork catalogue for {S['name']}...")
            plan = JOB.make_plan(s, mode, kind_choice, cache, roms=sc["systems"].get(s), sel=sel, hero=hero)
            for note in plan["notes"]: ev("log", text=note)
            if plan["too_large"]: return done("error", f"{S['name']}: the pack would be {plan['too_large']}. Choose box art only.")
            ev("plan", plan=plan)
            if mode == "mine":
                res["summary"].append({"name": S["name"], "games": len(plan["rows"]), "with_art": len(plan["rows"]) - plan["counts"]["none"],
                                       "none": [r[0] for r in plan["rows"] if r[1] is None], "close": [(r[0], r[1]) for r in plan["rows"] if r[2] == "close"],
                                       "shared": [r[0] for r in plan["rows"] if r[2] == "shared key"]})
            if mode == "mine" and plan["n_games"] == 0: ev("log", text=f"{S['name']}: none of your games has artwork in the catalogue."); continue
            plans.append(plan)
    except LF.SourcesUnavailable as e:
        logf.write(f"catalogue error: {e}\n")                # the technical reason: log file only
        return done("error", "The artwork catalogue could not be reached. Check your internet connection and try again. Nothing on the drive was changed.")
    res["plans"] = plans
    if not plans: return done("nothing", "There is no artwork to make: none of your games is in the catalogue.")
    net = [p for p in plans if p["mode"] != "local"]
    n_dl = sum(p["to_download"] for p in net)
    if n_dl:
        est = sum(p["est_bytes"] or 0 for p in net)
        if not ask("download", f"Download {n_dl:,} image(s)" + (f" (about {est / 1e6:,.0f} MB)" if est else "") + " now?"):
            return done("cancelled", "Nothing was downloaded.")
    failed = []
    for p in net:
        if cancelled(): return done("cancelled", "Cancelled. Finished downloads are kept for next time; no pack was changed.")
        ev("status", text=f"Downloading {p['name']} artwork...")
        r = JOB.download(p, cache, progress=lambda folder, d, t, rr, p=p: ev("progress", label=f"{p['name']}: downloading", done=d, total=t), stop=stop)
        if r.get("cancelled"): return done("cancelled", "Cancelled. Finished downloads are kept for next time; no pack was changed.")
        JOB.write_failures(out, p["sys"], r["failed"]); failed += r["failed"]
    if failed and not ask("failed", f"{len(failed):,} image(s) could not be downloaded. Make the pack(s) without them?"):
        return done("cancelled", "Stopped. No pack was changed; try again later -- finished downloads are kept.")
    for p in plans:
        if cancelled(): return done("cancelled", "Cancelled. No further pack was changed.")
        s = p["sys"]; pk = os.path.join(out, f"luaport_art_{s}.pak")
        ev("status", text=f"Building the {p['name']} pack...")
        def line(t, p=p):
            t = t.strip()
            if t.startswith("packing images "):
                a, b = t[len("packing images "):].split("/"); ev("progress", label=f"{p['name']}: building the pack", done=int(a), total=int(b)); return
            logf.write("    " + t + "\n")                # the builder's full output: for the log file only
            if t.startswith(("NOT WRITTEN", "FAILED")) or "damaged optional data" in t: ev("log", text=t)
        with contextlib.redirect_stdout(_Lines(line)):
            rc = JOB.build(p, cache, out, overwrite=True, art_dir=p.get("art_dir"))      # the PC copy in the output folder is this tool's own working file
        res["built"][s] = rc
        if rc != 0:
            ev("log", text=f"{p['name']}: the pack was not made (code {rc})."); continue
        if cancelled(): return done("cancelled", "Cancelled before copying to the drive. The drive was not changed.")
        if CFG["sys"][s].get("status") == "prepare":                # no library for this system yet: the pack stays on the PC
            res.setdefault("prepared", []).append(pk)
            ev("log", text=f"{p['name']}: prepared on this PC ({pk}). Not copied to the drive: this LUAp0rt version has no {p['name']} library yet."); continue
        item = USB.plan([pk], usb, CFG)[0]
        if item["state"] == "same": ev("log", text=f"{p['name']}: the drive already has this pack."); res["installed"].append(item["dst"]); continue
        if USB.space_needed([item]) > USB.free_bytes(usb):
            return done("error", f"There is not enough free space on the drive for the {p['name']} pack ({item['size'] / 1e9:.2f} GB needed). Nothing was replaced.")
        if item["state"] == "replace" and not ask("replace", f"Replace the {p['name']} artwork pack that is on the drive ({item['old_size'] / 1e6:,.0f} MB) with the new one ({item['size'] / 1e6:,.0f} MB)?"):
            ev("log", text=f"{p['name']}: the pack on the drive was kept."); continue
        ev("status", text=f"Copying the {p['name']} pack to the drive...")
        try:
            USB.install(item, lambda d, t, ph, p=p: ev("progress", label=f"{p['name']}: {'copying to the drive' if ph == 'copying' else 'checking the copy'}", done=d, total=t), stop)
        except KeyboardInterrupt:
            return done("cancelled", "Cancelled while copying. The pack that was on the drive is unchanged.")
        except Exception as e:                                      # noqa
            return done("error", f"The {p['name']} pack could not be copied: {e}. The pack that was on the drive is unchanged.")
        res["installed"].append(item["dst"]); ev("installed", path=item["dst"])
    if not res["installed"] and not res.get("prepared"): return done("nothing", "No pack was put on the drive.")
    return res

# ------------------------------------------------------------------ verify
def verify(usb):
    """-> (ready, [(level, text)]) with level 'ok' | 'warn' | 'error' | 'info'. ready = LUAp0rt can use this drive."""
    info = inspect(usb); items = []; ready = True; u = DEV.get("usb", {})
    missing = [r for r, _, ok in info["dirs"] if not ok and not r.startswith((u.get("bios", "bios"), u.get("saves", "saves")))]
    if missing: ready = False; items.append(("error", "Missing folder(s): " + ", ".join(show(r) for r in missing) + ". Use 'Prepare the drive'."))
    else: items.append(("ok", f"The {parent_name()} folder and the folders inside it are in place."))
    nested = RS._child(usb, parent_name())
    if nested: items.append(("warn", f"There is a {parent_name()} folder inside the {parent_name()} folder ({nested}). LUAp0rt does not read it; its contents are not used."))
    a_state, a_detail = info["assets"]
    if a_state == "ok":
        items.append(("ok", f"LUAp0rt's interface pack (fonts, images, sounds, music): installed ({a_detail})."))
        m = music_state(usb); k = m["kind"]
        if k == "default": items.append(("ok", f"Background music: {m['text']}."))
        elif k == "previous": items.append(("info", f"Background music: {m['text']}. For the new music with piano, choose 'Default LUAp0rt music' on the Music step."))
        elif k == "custom": items.append(("ok", f"Background music: {m['text']}. You are responsible for having the right to use it."))
        elif k == "earlier": items.append(("info", f"Background music: {m['text']}. It keeps working. New LUAp0rt packs use original music instead; this recording can draw automatic copyright claims in videos or streams."))
        elif k == "silent": items.append(("info", "Background music: none (silence). Menu sounds still play."))
        else: items.append(("info", "Background music: none."))
    else:
        ready = False
        why = "is not on the drive" if a_state == "missing" else f"on the drive is damaged ({a_detail})"
        items.append(("error", f"LUAp0rt's interface pack {why}. Without it LUAp0rt shows a basic interface with block letters and plays no sound or music. "
                               + ("Use 'Prepare the drive'" if a_state == "missing" else "On the Prepare step choose 'Use the pack that came with LUAp0rt'")
                               + f", or copy {UI.get('source', 'assets/luaport_assets.pak').replace('/', chr(92))} from the LUAp0rt program folder to "
                               f"{show(u.get('assets', 'assets'))}{chr(92)} on the drive."))
    n_total = 0
    for s in supported():
        n = len(info["systems"][s["id"]]); n_total += n
        if playable(s): items.append(("ok" if n else "info", f"{s['name']}: {n:,} game(s)" + ("" if n else " -- none yet")))
        else: items.append(("info", f"{s['name']}: {n:,} game(s) -- shown in the library with their covers; this LUAp0rt version cannot start them yet."))
    if not n_total: items.append(("warn", "There are no games on the drive. LUAp0rt will start, but its library will be empty."))
    if BK:
        bk = backup_state(usb)
        if bk["state"] == "on":
            items.append(("ok", "Automatic save backups: on. After you leave a game whose save changed, LUAp0rt copies that save to this drive and keeps the newest and the previous copy."
                                + ("" if bk["complete"] else " (One of the two policy files is missing; the Prepare step adds it.)")))
        elif bk["state"] == "other":
            items.append(("info", f"Automatic save backups: {bk['text']}. It is kept as it is."))
        elif bk["state"] == "damaged":
            items.append(("warn", f"Automatic save backups: {bk['text']}. Turn them on again in the Prepare step."))
        else:
            items.append(("warn", "Automatic save backups: off. LUAp0rt will not copy your game saves to this drive. You can turn them on in the Prepare step."))
    if info["elsewhere"]:
        items.append(("warn", f"{len(info['elsewhere']):,} game file(s) are in folders LUAp0rt does not read (it reads {show(u.get('roms', 'roms'))}\\<system>\\ only), for example: {info['elsewhere'][0][1]}"))
    for s in supported():
        state, games, size, note = info["packs"][s["id"]]; n = len(info["systems"][s["id"]])
        if state == "ok":
            p = rel(usb, f"{DEV.get('usb', {}).get('artwork', 'artwork')}/luaport_art_{s['id']}.pak")
            cov = coverage(p, info["systems"][s["id"]]) if n else 0
            items.append(("ok", (f"{s['name']} artwork: covers for {cov:,} of your {n:,} games" if n else f"{s['name']} artwork pack: {games:,} covers") + f" ({size / 1e6:,.0f} MB)" + (f" ({note})" if note else "")))
        elif state == "damaged": ready = False; items.append(("error", f"{s['name']} artwork pack is damaged: {note}."))
        elif n: items.append(("info", f"{s['name']}: no artwork pack -- games will show plain covers."))
        for spec, bstate, detail in info["bios"][s["id"]]:
            need = spec.get("required") and playable(s)
            where = show(f"{u.get('bios', 'bios')}/{s['id']}/{spec['file']}")
            cand = bios_candidates(usb, s, spec) if bstate == "missing" else []       # v1.0: it may be there under another name
            if cand: items.append(("warn", f"{spec['label']}: a file that looks like it is on the drive under another name ({os.path.basename(cand[0])}"
                                           + (f" and {len(cand) - 1} more" if len(cand) > 1 else "") + f"). LUAp0rt only reads {spec['file']}: go back to Games to rename it."))
            if bstate == "ok": items.append(("ok", f"{spec['label']}: found."))
            elif not need: items.append(("info" if bstate == "missing" else "warn", f"{spec['label']}: " + ("not on the drive (optional)." if bstate == "missing" else f"the file on the drive is not valid ({detail}).")))
            else:
                what = "is not on the drive" if bstate == "missing" else f"on the drive is not valid ({detail})"
                if n: ready = False
                items.append(("error" if n else "warn", f"{spec['label']} {what}. {s['name']} games will not start without it. LUAp0rt does not include one: "
                                                        f"add your own {spec['file']} ({spec['size']:,} bytes) as {where}."))
    art = rel(usb, DEV.get("usb", {}).get("artwork", "artwork"))
    for folder, label in ((art, "artwork"), (os.path.dirname(assets_dest(usb)), "assets")):
        parts = [f for f in os.listdir(folder) if f.endswith(".part")] if os.path.isdir(folder) else []
        if parts: items.append(("warn", f"An unfinished copy was left in the {label} folder: " + ", ".join(parts) + ". It is ignored by LUAp0rt; you can delete it."))
    if info["total"]: items.append(("info", f"Free space on the drive: {info['free'] / 1e9:,.1f} GB of {info['total'] / 1e9:,.1f} GB."))
    return ready, items
