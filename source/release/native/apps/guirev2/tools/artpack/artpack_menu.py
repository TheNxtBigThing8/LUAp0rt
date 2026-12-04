#!/usr/bin/env python3
"""LUAp0rt Artwork Pack Generator -- the interactive menu behind Generate_Artwork_PAK.bat.

Three ways to make luaport_art_<system>.pak files:
  1. Artwork for MY GAMES only (recommended): point at your LUAp0rt USB drive or a ROM folder; the file NAMES
     are matched with Libretro's catalogue and only that artwork is downloaded. Run it again after adding
     games: only the new artwork is fetched.
  2. A COMPLETE collection for a system (every game, or a region choice).
  3. Packs from YOUR OWN artwork folder (no internet).
Packs are written to a folder on this computer. Copying them to the USB drive (LUAp0rt\\artwork) is offered at the
end for a LUAp0rt drive and happens only after you answer yes; a drive that has LUAp0rt's files directly in its root
(an older installation) is never changed. Nothing is ever sent to a PS5.

Answers can be piped in (one per line) for scripted use; set LUAPORT_NO_DIALOG=1 to type folder paths
instead of using the folder picker. The steps themselves live in artwork_job.py (shared with LUAp0rt Setup)."""
import os, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE); sys.path.insert(0, os.path.dirname(HERE))
import libretro_fetch as LF
import luaport_artpack as AP
import artwork_job as JOB
import rom_scan as RS
import usb_install as USB

CFG = JOB.CFG
DEV = JOB.DEV
INTERACTIVE = sys.stdin.isatty()
default_out, default_cache, pack_upper_bound = JOB.default_out, JOB.default_cache, JOB.pack_upper_bound

def line(c="-"): print(c * 72)
def ask(prompt, default=None):
    sys.stdout.write(prompt + (f" [{default}]" if default is not None else "") + ": "); sys.stdout.flush()
    a = sys.stdin.readline()
    if a == "": return default if default is not None else ""          # end of piped input
    a = a.lstrip("\ufeff").strip()                                     # C5: piped input from PowerShell may start with a BOM
    if not INTERACTIVE: print(a)
    return a or (default if default is not None else "")
def ask_yes(prompt, default="n"):
    return ask(prompt + " (y/n)", default).lower().startswith("y")
def choose(prompt, options, default=None):
    """options: [(key, label)] -> key"""
    for i, (_, label) in enumerate(options, 1): print(f"  {i}) {label}")
    while True:
        a = ask(prompt, default)
        if a.isdigit() and 1 <= int(a) <= len(options): return options[int(a) - 1][0]
        print("  Please type one of the numbers above.")
def pick_folder(title, must_exist=True, allow_empty=False):
    if os.environ.get("LUAPORT_NO_DIALOG") != "1" and INTERACTIVE:
        try:
            import tkinter, tkinter.filedialog
            root = tkinter.Tk(); root.withdraw(); root.attributes("-topmost", True)
            p = tkinter.filedialog.askdirectory(title=title); root.destroy()
            if p: print(f"  {title}: {p}"); return os.path.normpath(p)
            if allow_empty: return ""
        except Exception:                                               # noqa: no Tk -> type it
            pass
    while True:
        p = ask(f"{title} (type or paste the folder path" + (", or press Enter to skip)" if allow_empty else ")"))
        p = p.strip('"')
        if not p and allow_empty: return ""
        if p and (os.path.isdir(p) or not must_exist): return os.path.normpath(p)
        print("  That folder does not exist. Please try again.")

def gb(n): return f"{n / 1e9:,.2f} GB" if n >= 1e9 else f"{n / 1e6:,.0f} MB"
def play_note(S):
    """the honest note beside a system's name: can this LUAp0rt version start its games? (systems.json: status, playable)"""
    if S["status"] == "prepare": return "  (artwork prepared on this PC only -- LUAp0rt has no library for this system yet)"
    if S["status"] != "supported": return "  (artwork only -- LUAp0rt cannot play these games yet)"
    return "" if S.get("playable", True) else "  (covers are shown in the library -- this LUAp0rt version cannot start these games yet)"

def capacity_line(est, n_games):
    return (f"{n_games:,} games -> a pack of at most {est / 1e9:,.2f} GB (a pack can hold {DEV['max_pack_bytes'] / 1e9:.2f} GB); "
            f"the console keeps only the games you have in memory")

def progress_bar(prefix):
    t0 = [time.time()]
    def cb(done, total, res):
        if total == 0: return
        pct = 100 * done // total; bar = "#" * (pct // 4) + "." * (25 - pct // 4)
        el = time.time() - t0[0]; eta = (el / done * (total - done)) if done else 0
        sys.stdout.write(f"\r  {prefix} [{bar}] {done}/{total}  new {res['new']}  failed {len(res['failed'])}  ~{eta:,.0f}s left   ")
        sys.stdout.flush()
        if done == total: sys.stdout.write("\n")
    return cb

def choose_location():
    """the user's LUAp0rt USB drive or ROM folder -> path"""
    drives = RS.removable_drives()
    if drives:
        print("  USB drives found:")
        for i, d in enumerate(drives, 1):
            print(f"  {i}) {d['root']}  {d['label'] or '(no name)'}" + (f"  ({gb(d['free'])} free of {gb(d['total'])})" if d["total"] else ""))
        print(f"  {len(drives) + 1}) Another folder (a ROM folder on this computer, or a drive not listed)")
        while True:
            a = ask("Type a number, or paste a folder path", "1").strip('"')
            if a.isdigit() and 1 <= int(a) <= len(drives): return drives[int(a) - 1]["root"]
            if a.isdigit() and int(a) == len(drives) + 1: break
            if os.path.isdir(a): return os.path.normpath(a)
            print("  Please type one of the numbers above, or a folder that exists.")
    else:
        print("  No USB drive was found. Choose the folder that holds your ROMs (or plug the drive in and start again).")
    return pick_folder("Your LUAp0rt USB drive or ROM folder")

def ask_output(systems, mine=False):
    """-> (out folder, {system: overwrite?}, systems still to do)"""
    out = ask("Output folder", default_out()).strip('"')
    os.makedirs(out, exist_ok=True)
    overwrite, todo = {}, []
    for s in systems:
        p = os.path.join(out, f"luaport_art_{s}.pak")
        overwrite[s] = False
        if os.path.exists(p):
            if mine: overwrite[s] = ask_yes(f"  {p} already exists. Update it with the artwork for your current games?", "y")
            else: overwrite[s] = ask_yes(f"  {p} already exists. Replace it?", "n")
            if not overwrite[s]: print(f"  Keeping the existing {os.path.basename(p)} -- {s} will be skipped."); continue
        todo.append(s)
    return out, overwrite, todo

def show_names(title, names, limit=8):
    if not names: return
    print(f"    {title} ({len(names):,}):")
    for n in names[:limit]: print(f"      {n}")
    if len(names) > limit: print(f"      ... and {len(names) - limit:,} more (all are listed in the report next to the pack)")

def run_downloads(plans, cache, out):
    """download every plan; -> number of failed images, or None if the user cancelled"""
    n_failed = 0
    try:
        for plan in plans:
            s = plan["sys"]
            r = JOB.download(plan, cache, progress=lambda folder, d, t, res, s=s, c={}: c.setdefault(folder, progress_bar(f"{s} {folder}"))(d, t, res))
            per = {}
            for folder, n, why in r["failed"]: per.setdefault(folder, []).append((n, why))
            for k, info in plan["kinds"].items():
                f = per.get(info["folder"], [])
                print(f"  {plan['name']} / {info['folder']}: {len(info['names']) - len(f):,} ready ({r['new']:,} newly downloaded in this run), {len(f)} failed")
                for n, why in f[:10]: print(f"    could not download '{n}': {why}")
            fl = JOB.write_failures(out, s, r["failed"])
            if fl: print(f"    all {len(r['failed'])} failures are listed in {fl}")
            n_failed += len(r["failed"])
    except KeyboardInterrupt:
        print("\n  Cancelled during the download. Partial files were removed; finished images stay in the cache")
        print(f"  ({cache}) and are reused next time. No pack was written and existing packs are unchanged.")
        return None
    return n_failed

def offer_usb_copy(usb_root, packs):
    """the only place that writes to a USB drive -- and only after a yes"""
    line()
    print("STEP 7 -- Copy the pack(s) to your USB drive?")
    packs = [p for p in packs if CFG["sys"].get(os.path.basename(p)[len("luaport_art_"):-len(".pak")], {}).get("status") != "prepare"]   # PC-only packs stay on the PC
    if not packs: print("  These packs are prepared on this PC only; nothing is copied to the drive."); return True
    items = USB.plan(packs, usb_root, CFG)
    for it in items:
        what = {"new": f"new ({gb(it['size'])})", "same": "already on the drive (identical) -- nothing to copy",
                "replace": f"REPLACES the pack on the drive (old {gb(it['old_size'])} -> new {gb(it['size'])})"}[it["state"]]
        print(f"  {it['dst']}: {what}")
    todo = [it for it in items if it["state"] != "same"]
    if not todo: print("  The drive is already up to date."); return True
    need, free = USB.space_needed(todo), USB.free_bytes(usb_root)
    print(f"  Free space on the drive: {gb(free)}; needed: {gb(need)} (the old pack is kept until the new one is checked).")
    if need > free:
        print("  There is not enough free space on the drive. Nothing was copied; copy the pack(s) yourself after making room."); return False
    if not ask_yes("  Copy now?", "n"):
        print("  Nothing was copied. You can copy the pack(s) to  LUAp0rt\\artwork  on the drive yourself at any time."); return False
    ok = True
    for it in todo:
        last = [-1]
        def prog(done, total, phase, name=os.path.basename(it["dst"])):
            pct = 100 * done // max(1, total)
            if pct != last[0]: last[0] = pct; sys.stdout.write(f"\r  {name}: {phase} {pct:3d} %   "); sys.stdout.flush()
        try:
            sha = USB.install(it, prog); print(f"\r  {os.path.basename(it['dst'])}: copied and verified (sha256 {sha[:16]}...)        ")
        except KeyboardInterrupt:
            print("\n  Cancelled -- the partial copy was removed; the pack that was on the drive is unchanged."); return False
        except Exception as e:                                          # noqa
            print(f"\n  Could not copy {os.path.basename(it['dst'])}: {e}. The pack that was on the drive is unchanged."); ok = False
    return ok

def summary(results, out, usb_done=False):
    line("=")
    print("  SUMMARY")
    ok = True
    for s, rc in results:
        msg = {0: "OK", 2: "nothing to pack (no usable artwork)", 3: "NOT written: over a pack limit (see above)",
               4: "skipped: a pack already exists", 5: "FAILED while packing (see above)"}.get(rc, f"error {rc}")
        print(f"  {CFG['sys'][s]['name']}: {msg}")
        ok = ok and rc == 0
    print(f"\n  Output folder: {out}")
    if usb_done: print("  The pack(s) are on your USB drive. Safely eject it, plug it into the PS5 and start LUAp0rt.")
    else:
        print("  NEXT: copy each luaport_art_<system>.pak to  LUAp0rt\\artwork  on your USB drive")
        print("        (for example E:\\LUAp0rt\\artwork\\luaport_art_gba.pak), then start LUAp0rt.")
    print("  Games you add later show their cover automatically if their artwork is in the pack.")
    line("=")
    return 0 if ok else 1

def ask_include():
    kinds = choose("Type a number", [("bx", "Box art only (recommended: smaller, fastest)"),
                                     ("all", "Box art + screenshots + title screens")], "1")
    hero = ask_yes("Also make the large page-background plates? (about 1 MB per game on the USB drive)", "n")
    return kinds, hero

# ---------------------------------------------------------------- 1. only my games ----
def flow_mine():
    print("STEP 2 -- Where are your games?")
    print("  Choose your LUAp0rt USB drive (or any folder with your ROMs). Only file NAMES are read;")
    print("  the games themselves are never opened or changed.")
    loc = choose_location()
    sc = JOB.scan_games(loc)
    if sc["layout"] == "luaport-usb": print(f"  LUAp0rt drive: games are read from {sc['roms_dir']}")
    if sc["root_level"]:
        print("  This drive has LUAp0rt files at its top level (" + ", ".join(x.rstrip("/").replace("/", "\\") for x in sc["root_level"][:3])
              + (", ..." if len(sc["root_level"]) > 3 else "") + "), an older installation.")
        print("  These tools never change it: the packs stay on this computer and nothing is copied to the drive.")
    else: print(f"  ROM folder: {sc['root']} (including sub-folders)")
    for s, names in sc["systems"].items():
        S = CFG["sys"][s]
        print(f"    {S['name']}: {len(names):,} game(s)" + play_note(S))
    if sc["elsewhere"]:
        print(f"    Note: {len(sc['elsewhere']):,} ROM file(s) are in folders LUAp0rt does not read (it reads LUAp0rt\\roms\\<system>\\ only, not sub-folders), e.g.:")
        for sid, rel in sc["elsewhere"][:5]: print(f"      {rel}")
    if sc["unknown"]:
        print(f"    Note: {len(sc['unknown']):,} file(s) could belong to several systems and were left out (put them in a folder named like the system), e.g.:")
        for rel, cands in sc["unknown"][:5]: print(f"      {rel}  ({' / '.join(cands)})")
    if sc["truncated"]: print("    Note: this folder is very large; only the first part was scanned. Choose the ROM folder itself.")
    systems = list(sc["systems"])
    if not systems:
        print("\n  No games were found there. LUAp0rt reads  LUAp0rt\\roms\\gba\\*.gba  and  LUAp0rt\\roms\\snes\\*.sfc / *.smc  on the USB drive.")
        return 1
    line()
    print("STEP 3 -- What to include?")
    kinds, hero = ask_include()
    line()
    print("STEP 4 -- Where should the packs be saved on this computer?")
    out, overwrite, systems = ask_output(systems, mine=True)
    if not systems: print("\n  Nothing to do."); return 0
    line()
    cache = default_cache()
    print("STEP 5 -- Matching your games with Libretro's catalogue (reading the file lists)...")
    plans = []
    for s in systems:
        try:
            plan = JOB.make_plan(s, "mine", kinds, cache, roms=sc["systems"][s], hero=hero)
        except LF.SourcesUnavailable as e:
            print(f"  ERROR: {e}\n  Nothing was downloaded. Try again later, or use option 3 ('my own artwork folder')."); return 1
        for note in plan["notes"]: print(f"  Note: {note}.")
        c = plan["counts"]; n = len(plan["rows"]); have = n - c["none"]
        print(f"  {plan['name']}: artwork found for {have:,} of your {n:,} games"
              + (f" ({c['other']:,} from another region or revision, {c['close']:,} by a close name)" if c["other"] or c["close"] else ""))
        show_names("No artwork in the catalogue for", [r[0] for r in plan["rows"] if r[1] is None])
        show_names("Matched by a close name -- please check", [f"{r[0]}  ->  {r[1]}" for r in plan["rows"] if r[2] == "close"])
        show_names("Several artworks fit equally well", [f"{r[0]}  ->  {r[1]}" for r in plan["rows"] if r[3] and r[2] != "shared key"])
        show_names("Same name for the console (it compares the first 60 characters): one cover for both",
                   [f"{r[0]}  (as {r[3][0]})" for r in plan["rows"] if r[2] == "shared key"])
        if plan["too_large"]:
            print(f"\n  TOO LARGE: {plan['name']} would be {plan['too_large']}.")
            print("  LUAp0rt never cuts a collection down silently, so nothing was downloaded. Run again and choose box art only")
            print("  and no page-background plates."); return 1
        if have == 0: print(f"  {plan['name']}: nothing to download -- no pack will be made for it."); continue
        old = JOB.existing_pack_games(os.path.join(out, f"luaport_art_{s}.pak")) if overwrite.get(s) else None
        if old and old - plan["n_records"] > max(10, plan["n_records"] // 5):   # clearly bigger, e.g. a complete collection made earlier
            print(f"    Note: the existing pack holds {old:,} games; the new one will hold {plan['n_records']:,} (only your games).")
            if not ask_yes("    Replace the bigger pack with the smaller one?", "n"): print(f"    Keeping the existing pack -- {s} is skipped."); continue
        print(f"    {plan['cached']:,} image(s) are already downloaded; {plan['to_download']:,} to download"
              + (f" (about {plan['est_bytes'] / 1e6:,.0f} MB)" if plan["est_bytes"] else "") + f"; the pack will be at most {gb(plan['upper'])}")
        plans.append(plan)
    if not plans: print("\n  Nothing to do: none of your games has artwork in the catalogue."); return 1
    if any(p["to_download"] for p in plans):
        print(f"\n  Downloads are cached in {cache}; files already there are not downloaded again.")
        if not ask_yes("Start the download now?", "y"): print("  Cancelled -- nothing was downloaded."); return 1
    n_failed = run_downloads(plans, cache, out)
    if n_failed is None: return 1
    if n_failed:
        print(f"\n  {n_failed:,} image(s) could not be downloaded. Building now leaves those games without that image.")
        print("  Answer n to stop here (existing packs stay unchanged; run again later -- finished downloads are kept).")
        if not ask_yes("  Build the pack(s) without them?", "n"): print("  Stopped -- no pack was written."); return 1
    line()
    print("STEP 6 -- Generating the pack(s)")
    results = [(p["sys"], JOB.build(p, cache, out, overwrite.get(p["sys"], False))) for p in plans]
    usb_done = False
    if sc["layout"] == "luaport-usb" and not sc["root_level"] and all(rc == 0 for _, rc in results):   # an older installation is never changed
        usb_done = offer_usb_copy(sc["usb_root"], [os.path.join(out, f"luaport_art_{s}.pak") for s, _ in results])
    return summary(results, out, usb_done)

# ---------------------------------------------------------------- 2. complete collection / 3. own folder ----
def flow_collection(src):
    sysopts = [(s["id"], s["name"] + play_note(s))
               for s in CFG["systems"] if s["status"] != "disabled" and (s.get("index") is not None or s["status"] == "prepare")]
    print("STEP 2 -- Which system?")
    sid = choose("Type a number", sysopts + [("__both", "Game Boy Advance + Super Nintendo (both)")], "1")
    systems = ["gba", "snes"] if sid == "__both" else [sid]
    line()
    print("STEP 3 -- What to include?")
    kinds, hero = ask_include()
    if src == "libretro":
        print("\n  Which games? (Libretro has artwork for every known release; all of it fits the console -- a smaller choice just downloads less)")
        sel = choose("Type a number", [(s["id"], s["label"]) for s in CFG["selections"]], "1")
    else:
        print("\n  Which of your images? (everything is the usual choice)")
        sel = choose("Type a number", [("__all", "Everything in my folder")] + [(s["id"], s["label"]) for s in CFG["selections"] if s["id"] != "all"], "1")
        if sel == "__all": sel = None
    line()
    print("STEP 4 -- Where should the packs be saved?")
    out, overwrite, systems = ask_output(systems)
    if not systems: print("\n  Nothing to do."); return 0
    rom_dirs = {}
    if ask_yes("Optional: point at your ROM folder(s) for a coverage report (ROMs are never opened, never required)?", "n"):
        for s in systems: rom_dirs[s] = pick_folder(f"ROM folder for {CFG['sys'][s]['name']}", allow_empty=True)
    line()
    cache = default_cache()
    plans, art_dirs = [], {}
    if src == "libretro":
        print("STEP 5 -- Checking what Libretro has (reading the file lists)...")
        too_big = []
        for s in systems:
            try:
                plan = JOB.make_plan(s, "all", kinds, cache, sel=sel, hero=hero)
            except LF.SourcesUnavailable as e:
                print(f"  ERROR: {e}\n  Nothing was downloaded. Try again later, or use option 3 ('my own artwork folder')."); return 1
            for note in plan["notes"]: print(f"  Note: {note}.")
            for k, info in plan["kinds"].items():
                est = LF.size_estimate(info["entries"])
                print(f"  {plan['name']} / {info['folder']}: {len(info['names']):,} of {info['listed']:,} images selected" + (f", about {est / 1e6:,.0f} MB to download" if est else ""))
            print(f"  {plan['name']}: {capacity_line(plan['upper'], plan['n_games'])}")
            if plan["too_large"]: too_big.append(plan)
            plans.append(plan)
        if too_big:
            for plan in too_big: print(f"\n  TOO LARGE: {plan['name']} would be {plan['too_large']}.")
            print("  LUAp0rt never cuts a collection down silently, so nothing was downloaded. Run again and choose box art only,")
            print("  no page-background plates, or 'USA + World'.")
            return 1
        print(f"\n  Downloads are cached in {cache}; files already there are not downloaded again.")
        if not ask_yes("Start the download now?", "y"): print("  Cancelled -- nothing was downloaded."); return 1
        n_failed = run_downloads(plans, cache, out)
        if n_failed is None: return 1
        if n_failed:
            print(f"\n  {n_failed:,} image(s) could not be downloaded. Building now leaves those games without that image.")
            print("  Answer n to stop here (existing packs stay unchanged; run again later -- finished downloads are kept).")
            if not ask_yes("  Build the pack(s) without them?", "n"): print("  Stopped -- no pack was written."); return 1
    else:
        for s in systems:
            print(f"STEP 5 -- Choose the folder with your {CFG['sys'][s]['name']} artwork")
            print("  (box art in a sub-folder named boxart or Named_Boxarts, screenshots in snaps, title screens in titles,")
            print("   or simply a folder full of box-art images named like the games)")
            art_dirs[s] = pick_folder(f"{CFG['sys'][s]['name']} artwork folder")
            plans.append({"sys": s, "name": CFG["sys"][s]["name"], "mode": "local", "hero": hero, "sel": sel,
                          "no_snaps": kinds == "bx", "no_titles": kinds == "bx"})
    line()
    print("STEP 6 -- Generating the pack(s)")
    results = [(p["sys"], JOB.build(p, cache, out, overwrite.get(p["sys"], False), art_dirs.get(p["sys"]), rom_dirs.get(p["sys"]) or None)) for p in plans]
    return summary(results, out)

def main():
    line("="); print("  LUAp0rt Artwork Pack Generator"); line("=")
    print("  Makes luaport_art_<system>.pak files for LUAp0rt from box art, screenshots and title")
    print("  screens. Nothing is copied to a USB drive unless you say yes at the end (USB:/LUAp0rt/artwork/).")
    print("  LUAp0rt ships no game artwork: use only artwork you are entitled to use; do not share packs.")
    line()
    print("STEP 1 -- What would you like to make?")
    mode = choose("Type a number", [
        ("mine", "Artwork for MY GAMES only (recommended) -- choose your USB drive or ROM folder; only matching artwork is downloaded"),
        ("libretro", "A COMPLETE artwork collection for a system (official Libretro thumbnails; a large download)"),
        ("local", "Packs from MY OWN artwork folder (no internet)")], "1")
    line()
    return flow_mine() if mode == "mine" else flow_collection(mode)

if __name__ == "__main__":
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        print("\n  Cancelled."); sys.exit(1)
