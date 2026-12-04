#!/usr/bin/env python3
"""LUAp0rt Setup -- importing games: planning and the copy batch (Fable, v1.0 polish, 2026-11-29). PC only; no GUI.

The window (luaport_setup.py) calls this from a worker thread, so the window stays responsive. Nothing here talks to a
console. The copy itself is the existing safe routine, usb_install.copy_verified: write "<name>.part", read it back,
compare SHA-256, then rename. A cancelled or failed copy removes its partial file; a file already on the drive is never
changed unless the user said yes to replacing it.

  plan_files(usb, paths)                 the chosen files, sorted by system (setup_core.plan_add: a .cue brings its tracks)
  plan_folder(usb, folder, work, ...)    every game under a folder AND its subfolders, sorted by system:
      - cartridge systems: by file type; the drive stays flat (the console reads <drive>/LUAp0rt/roms/<system> and does
        not enter subfolders), so files from any depth go directly into that one folder;
      - duplicates inside the folder: the same file name with the same content is taken once; the same name with
        DIFFERENT content is kept too, under "<name> (<its folder>)<ext>" -- nothing is silently dropped;
      - PlayStation: setup_folders.plan_add_folder (a .cue with its tracks; generic track names made unique);
      - already on the drive (same name and size): left as it is; same name, different size: asked before replacing.
  run_import(items, replace, state, stop, usb)   copies the plan; reports through `state` (the window polls it);
      stops the whole batch, safely, when the drive is full or was disconnected.
The user's own files are only ever read.

Setup S6 (F-2, 2026-11-30): Add Folder found none of the user's games when the chosen folder was the PARENT of the game
folders (reproduced with a real Desktop: the scan went depth first, in name order, and gave up after 50,000 files inside
unrelated folders before it reached the game folders). Now:
  - the scan goes LEVEL BY LEVEL: the chosen folder, then its subfolders, then theirs. Game folders near the top are
    always reached before a deep unrelated tree beside them; it looks at up to 2,000,000 files and says so if it stops;
  - PlayStation games are found by the same scan (the folder backend's own walk stopped after 4,000 files / 4 levels);
  - links and junctions are never followed; program and system folders are skipped;
  - the report says where the games were found, how much was looked at, and why files were left out (compressed
    archives, disc images without a .cue sheet, other systems), so "nothing found" is never a bare sentence."""
import errno, hashlib, os, time

import setup_core as SC
import setup_folders as SF

USB = SC.USB
SKIP_DIRS = {"system volume information", "$recycle.bin", "$recycle", ".trash", ".trashes", ".spotlight-v100", "__macosx",
             "windows", "program files", "program files (x86)", "programdata", "appdata", "node_modules", "__pycache__", "site-packages"}
MAX_DEPTH, MAX_FILES, MAX_GAMES = 8, 2000000, 20000
# files a folder may hold that LUAp0rt cannot use as they are: counted, and explained to the user
HINT_TYPES = {"archive": (".zip", ".7z", ".rar", ".gz"),
              "disc": (".iso", ".img", ".mdf", ".ecm", ".cso"),
              "other": (".gb", ".gbc", ".nes", ".fds", ".smd", ".sms", ".gg", ".pce", ".nds", ".3ds", ".gcm", ".rvz", ".wbfs", ".xci", ".nsp", ".a26", ".ngp")}       # (.md is not listed: far more often a text file than a Mega Drive game)
BIG_BIN = 8 << 20              # a .bin file at least this large is counted as disc data (a PlayStation game without its .cue sheet)
AUDIO_EXTS = (".flac", ".ape", ".wv", ".mp3", ".ogg", ".m4a", ".wav", ".tta", ".aiff")
JUNCTION = 0xA0000003          # Windows: the reparse tag of a folder junction / mount point
BROAD = 100                    # a chosen folder with at least this many files that have nothing to do with games is a "broad" one (Desktop, Documents, a whole drive)


class Stopped(Exception):
    """the user cancelled while the plan was being made"""


def play_exts():
    """{file type: system id} for the game files the console lists (play_exts when a system narrows them)"""
    return {e.lower(): s["id"] for s in SC.supported() for e in s.get("play_exts", s["rom_exts"])}


def names():
    return {s["id"]: s["name"] for s in SC.supported()}


def _roms():
    return SC.DEV.get("usb", {}).get("roms", "roms")


def _sha(path, stop=None):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while True:
            if stop is not None and stop.is_set(): raise Stopped()
            b = f.read(1 << 20)
            if not b: break
            h.update(b)
    return h.digest()


def _state(src, dst):
    if os.path.normcase(os.path.abspath(src)) == os.path.normcase(os.path.abspath(dst)): return "same"
    if not os.path.exists(dst): return "new"
    return "same" if os.path.getsize(dst) == os.path.getsize(src) else "different"


def _report():
    return {"found": 0, "by_system": {}, "unknown": [], "dup_in_selection": [], "renamed": [], "missing_tracks": [], "not_startable": [],
            "truncated": False, "already": 0, "different": 0, "new": 0, "bytes_new": 0, "bytes_different": 0, "folder": None,
            "looked": 0, "folders": 0, "unreadable": 0, "unrelated": 0, "hints": {}, "where": {}}        # S6: what the folder scan saw


def _finish(items, rep):
    """count the plan for the window's questions and messages"""
    for i in items:
        if i["state"] == "unknown": continue
        rep["by_system"][i["sid"]] = rep["by_system"].get(i["sid"], 0) + (1 if i.get("game", True) else 0)
        if i["state"] == "new": rep["new"] += 1; rep["bytes_new"] += i["size"]
        elif i["state"] == "different": rep["different"] += 1; rep["bytes_different"] += i["size"]
        else: rep["already"] += 1
    rep["found"] = sum(rep["by_system"].values())
    return {"items": items, "report": rep}


def plan_files(usb, paths, stop=None):
    """the files the user chose -> {"items": [...], "report": {...}} (items are setup_core.plan_add's, plus "game":
    False for a .cue's track files so they are not counted as games)"""
    rep = _report(); ext = play_exts()
    plan = SC.plan_add(usb, [os.path.normpath(p) for p in paths])
    for i in plan:
        if stop is not None and stop.is_set(): raise Stopped()
        if i["state"] == "unknown": rep["unknown"].append(os.path.basename(i["src"])); continue
        i["game"] = os.path.splitext(i["src"])[1].lower() in ext
    return _finish(plan, rep)


def _junction(e):
    """True for a folder junction (a folder that is really another place). A OneDrive folder is not one, and is entered."""
    try: return getattr(e.stat(follow_symlinks=False), "st_reparse_tag", 0) == JUNCTION       # no disk access on Windows: os.scandir already has it
    except OSError: return True


def scan_folder(folder, stop=None, state=None):
    """the game files under a folder and its subfolders, found LEVEL BY LEVEL (the folder itself, then its subfolders,
    then theirs, each level in name order):
        {"files": {sid: [paths]}   cartridge games by system
         "ps1": [paths]            PlayStation main files (.cue / .pbp, and .chd / .m3u, which are reported, not copied)
         "others": n, "hints": {"archive" | "disc" | "other": n}    files LUAp0rt cannot use, and why
         "seen": files looked at, "folders": folders opened, "unreadable": folders Windows would not open,
         "truncated": True when it stopped at MAX_FILES files or MAX_GAMES games}
    Links and junctions are not followed; SKIP_DIRS and hidden folders are not entered. Reads names only."""
    ext = play_exts(); hint_of = {e: k for k, es in HINT_TYPES.items() for e in es}
    files, ps1, hints = {}, [], {}
    seen = others = folders = unreadable = games = 0; truncated = False
    level, depth = [os.path.abspath(folder)], 0
    while level and not truncated:
        nxt = []
        for d in level:
            if stop is not None and stop.is_set(): raise Stopped()
            try:
                with os.scandir(d) as it: entries = sorted(it, key=lambda e: e.name.casefold())
            except OSError:
                unreadable += 1; continue
            folders += 1
            for e in entries:
                try:
                    if e.is_symlink(): continue                      # never follow a link: no loops, no leaving the folder
                    isdir = e.is_dir(follow_symlinks=False)
                    if isdir and _junction(e): continue
                except OSError: continue
                if isdir:
                    if depth < MAX_DEPTH and e.name.lower() not in SKIP_DIRS and not e.name.startswith((".", "$")): nxt.append(e.path)
                    continue
                seen += 1
                x = os.path.splitext(e.name)[1].lower(); sid = ext.get(x)
                if x in SF.PS1_EXTS: ps1.append(e.path)
                elif sid and sid != "ps1": files.setdefault(sid, []).append(e.path); games += 1
                elif not sid:
                    others += 1; k = hint_of.get(x)
                    if x == ".bin":
                        try: k = "bin" if e.stat(follow_symlinks=False).st_size >= BIG_BIN else None
                        except OSError: k = None
                    if k: hints[k] = hints.get(k, 0) + 1
                if state is not None and seen % 256 == 0: state["scan_seen"] = seen; state["scan_found"] = games + len(ps1)
                if seen >= MAX_FILES or games >= MAX_GAMES: truncated = True; break
            if truncated: break
        level, depth = nxt, depth + 1
    if state is not None: state["scan_seen"] = seen; state["scan_found"] = games + len(ps1)
    return {"files": files, "ps1": ps1, "others": others, "hints": hints, "seen": seen, "folders": folders, "unreadable": unreadable, "truncated": truncated}


def _music_cue(cue):
    """True for the .cue sheet of a music album (every file it names is an audio file): not a game, never copied"""
    refs = SF._cue_files(cue)[0]
    return bool(refs) and all(name.lower().endswith(AUDIO_EXTS) for _, name, _ in refs)


def _ps1_games(mains):
    """setup_folders.find_ps1_games' answer for the main files THIS module's scan found: a .cue brings the track files it
    names, an .m3u the discs it lists (the backend's own readers, _cue_files and _m3u_discs; its own walk is not used).
    A music album's .cue and a music playlist (.m3u that lists no disc) are not games and are left alone."""
    in_m3u = {os.path.normcase(p) for m in mains if m.lower().endswith(".m3u") for p in SF._m3u_discs(m)}
    games = []
    for m in mains:
        e = os.path.splitext(m)[1].lower()
        if (e == ".cue" and _music_cue(m)) or (e == ".m3u" and not SF._m3u_discs(m)): continue
        g = {"game": os.path.splitext(os.path.basename(m))[0], "main": m, "files": [m], "missing": [], "listed_by_m3u": os.path.normcase(m) in in_m3u}
        if e == ".cue":
            for _, name, p in SF._cue_files(m)[0]:
                if p is None: g["missing"].append(name)
                elif p not in g["files"]: g["files"].append(p)
        elif e == ".m3u":
            for p in SF._m3u_discs(m):
                if p not in g["files"]: g["files"].append(p)
        games.append(g)
    return games


def _ps1_plan(usb, folder, work, mains):
    """setup_folders.plan_add_folder for the game types this LUAp0rt version can start (.cue, .pbp); a .chd or .m3u is
    reported, not copied. The backend plans exactly the games handed to it here (its finder is replaced for this one
    call), so its collision handling and .cue rewriting are used unchanged."""
    startable = tuple(e for e, sid in play_exts().items() if sid == "ps1")
    keep, left_out = [], []
    for g in _ps1_games(mains):
        if g["main"].lower().endswith(startable): keep.append(g)
        else: left_out.append(os.path.basename(g["main"]))
    orig = SF.find_ps1_games
    SF.find_ps1_games = lambda f: {"games": keep, "skipped": 0, "truncated": False}
    try: p = SF.plan_add_folder(usb, folder, work, roms=_roms())
    finally: SF.find_ps1_games = orig
    return p, left_out, [g["main"] for g in keep]


def plan_folder(usb, folder, work, stop=None, state=None):
    """every game under `folder` and its subfolders -> {"items": [...], "report": {...}}. Reads only; a rewritten .cue
    (PlayStation, when a track had to be renamed) is written into `work`, never into the user's folder."""
    folder = os.path.normpath(folder); rep = _report(); rep["folder"] = folder
    sc = scan_folder(folder, stop, state); rep["truncated"] = sc["truncated"]; items = []
    rep.update(looked=sc["seen"], folders=sc["folders"], unreadable=sc["unreadable"], hints=dict(sc["hints"]))
    def place(p):                                                    # which part of the chosen folder a game was found in
        r = os.path.relpath(p, folder).split(os.sep)
        k = r[0] if len(r) > 1 else ""
        rep["where"][k] = rep["where"].get(k, 0) + 1
    drive_dir = os.path.normcase(os.path.abspath(SC.rel(usb, _roms())))
    for sid, paths in sc["files"].items():
        groups = {}                                                  # destination name (case-insensitive) -> [source paths]
        for p in paths:
            if os.path.normcase(os.path.abspath(p)).startswith(drive_dir + os.sep): continue      # the folder IS the drive's own games folder
            groups.setdefault(os.path.basename(p).casefold(), []).append(p)
        taken = set(groups)
        for key in sorted(groups):
            srcs = groups[key]; kept = [srcs[0]]
            for p in srcs[1:]:                                       # the same file name more than once in the folder
                if stop is not None and stop.is_set(): raise Stopped()
                same = None
                for k in kept:
                    if os.path.getsize(k) == os.path.getsize(p) and _sha(k, stop) == _sha(p, stop): same = k; break
                if same is not None: rep["dup_in_selection"].append(os.path.relpath(p, folder))
                else: kept.append(p)
            for n, p in enumerate(kept):
                name = os.path.basename(p)
                if n:                                                # same name, different content: both are kept
                    stem, e = os.path.splitext(name); tag = os.path.basename(os.path.dirname(p)) or "copy"
                    new = f"{stem} ({tag}){e}"; k = 2
                    while new.casefold() in taken: new = f"{stem} ({tag} {k}){e}"; k += 1
                    taken.add(new.casefold()); rep["renamed"].append((names().get(sid, sid), name, new)); name = new
                dst = SC.rel(usb, f"{_roms()}/{sid}/{name}")
                items.append({"src": p, "dst": dst, "sid": sid, "state": _state(p, dst), "size": os.path.getsize(p), "game": True}); place(p)
    if stop is not None and stop.is_set(): raise Stopped()
    if "ps1" in set(play_exts().values()):
        mains = [m for m in sc["ps1"] if not os.path.normcase(os.path.abspath(m)).startswith(drive_dir + os.sep)]
        p, left_out, kept_mains = _ps1_plan(usb, folder, work, mains)
        for m in kept_mains: place(m)
        ext = play_exts()
        for i in p["items"]:
            if os.path.normcase(os.path.abspath(i["src"])).startswith(drive_dir + os.sep): continue
            i["game"] = os.path.splitext(i["dst"])[1].lower() in ext
            items.append(i)
        rep["renamed"] += [("PlayStation", old, new) for _, old, new in p["renamed"]]
        rep["missing_tracks"] = [f"{g}: {t}" for g, t in p["missing"]]
        rep["not_startable"] = left_out
        rep["truncated"] = rep["truncated"] or p["truncated"]
    rep["unrelated"] = max(0, sc["others"] - sum(1 for i in items if not i.get("game", True)))      # files that are no part of any game (a .cue's tracks are)
    order = {s["id"]: n for n, s in enumerate(SC.supported())}       # copy system by system, in the order the Games page shows them
    items.sort(key=lambda i: order.get(i["sid"], 99))                # (stable: a .cue stays with its tracks)
    return _finish(items, rep)


def todo(items, replace):
    return [i for i in items if i["state"] == "new" or (i["state"] == "different" and replace)]


# ---- S6: what the window says about a folder scan, in plain words (kept here so that it is tested without a window)
def _n(n, word, plural=None):
    return f"{n:,} {word if n == 1 else (plural or word + 's')}"


def folder_name(rep):
    f = rep.get("folder") or ""
    return os.path.basename(f.rstrip("\\/")) or f                    # a whole drive ("D:\") has no last part: shown as it is


def where_lines(rep, most=6):
    """["<subfolder>:  n games", ...], the folder with the most games first; games lying directly in the chosen folder
    are listed as such"""
    w = sorted(rep["where"].items(), key=lambda kv: (-kv[1], kv[0].casefold()))
    out = [f"{k or '(directly in this folder)'}:  {_n(v, 'game')}" for k, v in w[:most]]
    if len(w) > most: out.append(f"... and {_n(len(w) - most, 'more folder')} with {_n(sum(v for _, v in w[most:]), 'game')}")
    return out


def broad(rep):
    """True when the chosen folder is a broad one (Desktop, Documents, a whole drive): games were found in more than one
    of its folders, among many files that have nothing to do with games. A folder of games -- however many, in however
    many subfolders -- is not broad."""
    return len(rep["where"]) >= 2 and rep["unrelated"] >= BROAD


def where_question(rep):
    """the ONE question before an import from a broad folder: where Setup found games, how many, for which systems -- so
    nothing unexpected is copied. None when no question is needed (a folder of games, or nothing to copy)."""
    if not broad(rep) or not (rep["new"] or rep["different"]): return None
    nm = names()
    lines = [f"Setup found {_n(rep['found'], 'game')} in \"{folder_name(rep)}\" and the folders inside it:", ""]
    lines += ["      " + s for s in where_lines(rep)]
    lines += ["", ",  ".join(f"{nm.get(k, k)}: {v:,}" for k, v in rep["by_system"].items() if v) + "."]
    if rep["already"]: lines.append(f"{_n(rep['already'], 'file')} of these {'is' if rep['already'] == 1 else 'are'} already on the drive and {'stays as it is' if rep['already'] == 1 else 'stay as they are'}.")
    lines += ["", "Copy these games to the drive?", "", "Choose No to copy nothing. You can then choose just one of these folders."]
    return "\n".join(lines)


def scan_line(rep):
    """how much a folder scan looked at (one short sentence)"""
    return f"Looked at {_n(rep['looked'], 'file')} in {_n(rep['folders'], 'folder')}."


def hint_lines(rep):
    """[(level, sentence)]: files that were left out, and what to do about them"""
    h = rep.get("hints") or {}; out = []
    if h.get("archive"):
        out.append(("warn", f"{_n(h['archive'], 'compressed file')} (.zip, .7z, .rar) left out. LUAp0rt cannot read a game inside a compressed file: "
                            "unpack it first (right-click it in Windows, then Extract All) and add the unpacked folder."))
    if h.get("disc"):
        out.append(("info", f"{_n(h['disc'], 'disc image')} (.iso, .img or similar) left out. A PlayStation game needs its .cue file with the .bin files beside it, or a .pbp file."))
    if h.get("bin") and not rep["by_system"].get("ps1"):
        out.append(("info", f"{_n(h['bin'], 'large .bin file')} found, but no .cue file. A PlayStation game needs its .cue file in the same folder as its .bin files."))
    if h.get("other"):
        out.append(("info", f"{_n(h['other'], 'game')} for systems LUAp0rt does not play yet (for example Game Boy, NES or Mega Drive) left out."))
    return out


def scan_notes(rep):
    """[(level, sentence)] for the result of a folder import: where the games were, what was left out and why, and
    whether the scan had to stop early. [] for an import of chosen files."""
    if not rep.get("folder"): return []
    out = []
    if rep["found"]:
        w = where_lines(rep, 4)
        out.append(("info", scan_line(rep) + (" Games found in:  " + ";  ".join(w) + "." if broad(rep) else "")))
    out += hint_lines(rep)
    if rep["unreadable"]:
        out.append(("info", f"{_n(rep['unreadable'], 'folder')} could not be opened (Windows did not allow it) and {'was' if rep['unreadable'] == 1 else 'were'} skipped."))
    if rep["truncated"]:
        out.append(("warn", f"Setup stopped looking after {rep['looked']:,} files, because this folder is very large. "
                            "What it found up to there is listed above. For the rest, choose a folder closer to your games."))
    return out


def _why(e):
    """a short, plain reason for a copy that failed"""
    if isinstance(e, FileNotFoundError): return "the file could not be found any more"
    if isinstance(e, PermissionError): return "Windows did not allow reading or writing it (is it open in another program, or the drive write-protected?)"
    return str(e) or type(e).__name__


def _full(e):
    return isinstance(e, OSError) and (e.errno == errno.ENOSPC or getattr(e, "winerror", None) in (39, 112))


def run_import(items, replace, state, stop, usb):
    """copy the plan's new files (and the different ones only if replace=True). `state` is updated as it goes:
         phase 'copy' | 'check'; file_i, file_n, name, sid; done, total (bytes over the whole batch); t0
       -> {"copied": [names], "copied_by_system": {sid: n games}, "failed": [(name, why)], "left": [items not copied],
           "cancelled": bool, "stopped": None | 'full' | 'drive', "bytes": n, "seconds": s}
       A drive that fills up or disappears stops the batch at once: the remaining files are returned in "left" for
       "Try again". No partial file is ever left on the drive (copy_verified removes its .part)."""
    work = todo(items, replace)
    res = {"copied": [], "copied_by_system": {}, "failed": [], "left": [], "cancelled": False, "stopped": None, "bytes": 0, "seconds": 0.0}
    total = sum(i["size"] for i in work); base = 0; t0 = time.time()
    state.update(phase="copy", file_i=0, file_n=len(work), name="", sid="", done=0, total=total, t0=t0)
    for n, i in enumerate(work):
        if stop.is_set(): res["cancelled"] = True; res["left"] += work[n:]; break
        name = os.path.basename(i["dst"])
        state.update(file_i=n + 1, name=name, sid=i["sid"], phase="copy")
        def prog(d, t, phase, b=base):
            # copying and checking each read the file once: the bar moves through both halves of this file's share
            state["phase"] = "copy" if phase == "copying" else "check"
            state["done"] = b + (d // 2 if phase == "copying" else t // 2 + d // 2)
        try:
            USB.copy_verified(i["src"], i["dst"], prog, stop)
            res["copied"].append(name); res["bytes"] += i["size"]
            if i.get("game", True): res["copied_by_system"][i["sid"]] = res["copied_by_system"].get(i["sid"], 0) + 1
        except KeyboardInterrupt:
            res["cancelled"] = True; res["left"] += work[n:]; break
        except Exception as e:                                       # noqa: each failure is reported to the user
            if _full(e): res["stopped"] = "full"; res["left"] += work[n:]; break
            if not os.path.isdir(usb) or not os.path.isdir(os.path.dirname(i["dst"])):
                res["stopped"] = "drive"; res["left"] += work[n:]; break
            res["failed"].append((name, _why(e))); res["left"].append(i)
        base += i["size"]; state["done"] = base
    res["seconds"] = time.time() - t0
    state["phase"] = "done"
    return res
