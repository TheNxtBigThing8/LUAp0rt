#!/usr/bin/env python3
"""LUAp0rt Setup -- PS1 folder import, backend (post-RC1 stage S5, Claude 2026-11-28). PC only; pure Python, no GUI.
The GUI (Fable) calls these; the copy itself stays setup_core.add_files (verified copies, progress, stop).

Why flat: the console's PS1 library reads ONE folder (<USB>/LUAp0rt/roms/ps1; native/apps/guirev2/library.c lists a root,
it does not enter subfolders). A game copied into its own subfolder would be invisible on the PS5. So a folder import keeps
the drive's layout exactly as today (every game file directly in roms/ps1) and makes that safe:
  - find_ps1_games(folder): one entry per playable disc under a folder (a single game's folder, or a parent folder that
    holds many game folders), bounded depth; a .cue brings the track files it names (as setup_core.cue_tracks); an .m3u
    brings the discs it lists; .chd / .pbp stand alone
  - plan_add_folder(usb, folder, work): the setup_core.plan_add shape for every file, plus collision safety: when a track
    file's name would collide on the drive with ANOTHER game's file (generic names such as "Track 01.bin"), that track is
    copied under "<game name> - <track name>" and its .cue is rewritten to name it (the rewritten .cue is written into
    `work`, never into the user's folder, and copied from there); a .cue that needs no rename is copied byte for byte
The user's own files are only ever read."""
import os

PS1_EXTS = (".cue", ".chd", ".pbp", ".m3u")
MAX_DEPTH, MAX_FILES = 4, 4000


def _cue_files(cue):
    """[(line_index, name_as_written, resolved_path or None)] for every FILE line of a .cue (bounded read)"""
    out = []
    try:
        with open(cue, "rb") as f: text = f.read(1 << 16).decode("latin-1")
    except OSError: return out, ""
    for i, line in enumerate(text.splitlines()):
        s = line.strip()
        if not s.upper().startswith("FILE"): continue
        r = s[4:].strip()
        name = r[1:r.find('"', 1)] if r.startswith('"') and r.find('"', 1) > 0 else r.rsplit(" ", 1)[0]
        base = os.path.basename(name.replace("\\", "/"))
        p = os.path.join(os.path.dirname(cue), base)
        out.append((i, name, p if base and os.path.isfile(p) else None))
    return out, text


def _m3u_discs(m3u):
    out = []
    try:
        with open(m3u, "rb") as f: lines = f.read(1 << 16).decode("utf-8", "replace").splitlines()
    except OSError: return out
    for ln in lines:
        s = ln.strip()
        if not s or s.startswith("#"): continue
        p = os.path.normpath(os.path.join(os.path.dirname(m3u), s.replace("\\", "/")))
        if os.path.isfile(p) and os.path.splitext(p)[1].lower() in (".cue", ".chd", ".pbp"): out.append(p)
    return out


def find_ps1_games(folder):
    """-> {"games": [{"game", "main", "files": [paths], "missing": [names]}], "skipped": n, "truncated": bool}"""
    mains, seen, n = [], 0, 0
    root_depth = folder.rstrip("\\/").count(os.sep)
    truncated = False
    for d, dirs, files in os.walk(folder):
        if d.count(os.sep) - root_depth >= MAX_DEPTH: dirs[:] = []
        dirs.sort(); files.sort()
        for f in files:
            n += 1
            if n > MAX_FILES: truncated = True; break
            if os.path.splitext(f)[1].lower() in PS1_EXTS: mains.append(os.path.join(d, f))
        if truncated: break
    in_m3u = {os.path.normcase(p) for m in mains if m.lower().endswith(".m3u") for p in _m3u_discs(m)}
    games = []
    for m in mains:
        ext = os.path.splitext(m)[1].lower()
        g = {"game": os.path.splitext(os.path.basename(m))[0], "main": m, "files": [m], "missing": [], "listed_by_m3u": os.path.normcase(m) in in_m3u}
        if ext == ".cue":
            refs, _ = _cue_files(m)
            for _, name, p in refs:
                if p is None: g["missing"].append(name)
                elif p not in g["files"]: g["files"].append(p)
        elif ext == ".m3u":
            for p in _m3u_discs(m):
                if p not in g["files"]: g["files"].append(p)
        games.append(g)
    return {"games": games, "skipped": 0, "truncated": truncated}


def _dst(usb, roms, name): return os.path.join(usb, *roms.split("/"), "ps1", name)


def plan_add_folder(usb, folder, work, roms="roms"):
    """-> {"items": [setup_core.plan_add-shaped {"src","dst","sid","state","size"}], "games": n, "renamed": [(game, old, new)],
           "missing": [(game, track)], "truncated": bool}. Writes rewritten .cue files into `work` only."""
    found = find_ps1_games(folder)
    os.makedirs(work, exist_ok=True)
    taken = {}                                              # drive name (casefold) -> source path that claims it
    items, renamed, missing = [], [], []
    def claim(name, src):
        k = name.casefold(); cur = taken.get(k)
        if cur is None: taken[k] = src; return True
        return os.path.normcase(cur) == os.path.normcase(src)
    def state_of(src, dst):
        if not os.path.exists(dst): return "new"
        return "same" if os.path.getsize(dst) == os.path.getsize(src) else "different"
    for g in found["games"]:
        for t in g["missing"]: missing.append((g["game"], t))
        if g["main"].lower().endswith(".cue"):
            refs, text = _cue_files(g["main"])
            lines = text.splitlines(True) if text else []
            changed = False
            for i, name, p in refs:
                if p is None: continue
                base = os.path.basename(p)
                d = _dst(usb, roms, base)
                clash = not claim(base, p) or (os.path.exists(d) and os.path.getsize(d) != os.path.getsize(p) and state_of(p, d) == "different"
                                                and not base.casefold().startswith(g["game"].casefold()))
                if clash:
                    new = f"{g['game']} - {base}"
                    if not claim(new, p): continue
                    renamed.append((g["game"], base, new))
                    old_line = lines[i]
                    lines[i] = old_line.replace(name, new) if name in old_line else old_line
                    changed = True
                    d = _dst(usb, roms, new)
                items.append({"src": p, "dst": d, "sid": "ps1", "state": state_of(p, d), "size": os.path.getsize(p)})
            cue_name = os.path.basename(g["main"])
            claim(cue_name, g["main"])
            src = g["main"]
            if changed:
                src = os.path.join(work, cue_name)
                with open(src, "w", encoding="latin-1", newline="") as f: f.write("".join(lines))
            dc = _dst(usb, roms, cue_name)
            items.append({"src": src, "dst": dc, "sid": "ps1", "state": state_of(src, dc), "size": os.path.getsize(src)})
        else:
            for p in g["files"]:
                if any(os.path.normcase(i["src"]) == os.path.normcase(p) for i in items): continue
                base = os.path.basename(p); claim(base, p)
                d = _dst(usb, roms, base)
                items.append({"src": p, "dst": d, "sid": "ps1", "state": state_of(p, d), "size": os.path.getsize(p)})
    # a disc an .m3u lists that is also its own entry is planned once
    uniq, seen = [], set()
    for i in items:
        k = os.path.normcase(i["dst"])
        if k in seen: continue
        seen.add(k); uniq.append(i)
    return {"items": uniq, "games": len(found["games"]), "renamed": renamed, "missing": missing, "truncated": found["truncated"]}
