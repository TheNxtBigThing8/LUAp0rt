#!/usr/bin/env python3
"""artwork_job.py -- the artwork generator's steps as plain functions (no prompts, no printing).

One implementation for every front end: the console menu (artpack_menu.py, behind Generate_Artwork_PAK.bat)
and the LUAp0rt Setup window both call these. Each function does one step and returns plain data; the caller
shows it and asks the user. Nothing here writes to a USB drive (usb_install.py does, after a yes)."""
import os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE); sys.path.insert(0, os.path.dirname(HERE))
import libretro_fetch as LF
import luaport_artpack as AP
import rom_scan as RS

CFG = AP.load_config()
DEV = CFG["device"]

def default_out():
    docs = os.path.join(os.path.expanduser("~"), "Documents")
    return os.path.join(docs if os.path.isdir(docs) else os.path.expanduser("~"), "LUAp0rt Artwork Packs")

def default_cache():
    if os.environ.get("LUAPORT_ART_CACHE"): return os.environ["LUAPORT_ART_CACHE"]      # optional: a different download cache
    base = os.environ.get("LOCALAPPDATA") or os.path.join(os.path.expanduser("~"), ".cache")
    return os.path.join(base, "LUAp0rt", "artwork_cache")

def kinds_for(choice):
    """'bx' -> box art only; 'all' -> box art + screenshots + title screens"""
    return ["bx"] if choice == "bx" else ["bx", "sn", "tt"]

def pack_upper_bound(S, counts, n_games, hero):
    """the most bytes the pack can take (every image fitted at its full box size) -- the generator's exact
    check runs again before writing. counts: {kind: images}."""
    img = 0
    for k, n in counts.items():
        fw, fh = S["box"] if CFG["kind"][k]["fit"] == "box" else CFG["kind"][k]["fit"]
        img += n * (fw * fh * 4 + 15)
    n_ent = sum(counts.values()) + (n_games if hero else 0) + 2
    if hero: img += n_games * (AP.HERO_W * AP.HERO_H * 4 + 15)
    idx = AP.lgix_layout(n_games)[3] if 0 < n_games <= AP.LGIX_MAX_GAMES else 0
    return 16 + 48 * n_ent + 16 + idx + img + n_games * 256 + 16

def scan_games(path):
    """the games under a USB drive or ROM folder (names only) -- see rom_scan.scan"""
    return RS.scan(path, CFG)

def make_plan(sid, mode, kind_choice, cache, roms=None, sel=None, hero=False):
    """Read the catalogue lists (Libretro server, GitHub automatically if it is down) and decide what to fetch.
    mode 'mine': artwork for the ROM file names in `roms` only; mode 'all': the region/release choice `sel`.
    Raises LF.SourcesUnavailable. Returns a dict the other steps take:
      sys, name, mode, kinds {kind: {"names", "src", "entries", "listed"}}, notes [str], n_games, upper (bytes),
      too_large (None or text), cached / to_download (image counts), est_bytes (download estimate or None),
      and for 'mine': rows (see AP.plan_for_roms), roms, counts {own, other, close, none, shared, ambiguous}."""
    S = CFG["sys"][sid]
    plan = {"sys": sid, "name": S["name"], "mode": mode, "kinds": {}, "notes": [], "hero": hero, "roms": sorted(roms or [])}
    listed = {}
    for k in kinds_for(kind_choice):
        folder = CFG["kind"][k]["libretro"]
        ents, src, note = LF.list_kind_auto(S, folder, cache)
        if note and note not in plan["notes"]: plan["notes"].append(note)
        listed[k] = (ents, src)
    if mode == "mine":
        union = sorted({n for k in listed for n, _ in listed[k][0]})
        rows, wanted = AP.plan_for_roms(plan["roms"], union, S["rom_exts"][0])
        plan["rows"] = rows; w = set(wanted)
        c = {"own": 0, "other": 0, "close": 0, "none": 0, "shared": 0, "ambiguous": 0}
        for rom, art, how, alts in rows:
            if art is None: c["none"] += 1
            elif how == "shared key": c["shared"] += 1
            elif how == "close": c["close"] += 1
            elif how == "title": c["other"] += 1
            else: c["own"] += 1
            if alts and how != "shared key": c["ambiguous"] += 1
        plan["counts"] = c
        chosen = {k: [(n, sz) for n, sz in listed[k][0] if n in w] for k in listed}
        plan["n_games"] = len(w)
    else:
        chosen = {k: [(n, sz) for n, sz in listed[k][0] if AP.selected(n, CFG["sel"][sel])] for k in listed}
        plan["n_games"] = len({n for k in chosen for n, _ in chosen[k]}); plan["sel"] = sel
    cached = todo = 0; est = 0; est_known = True
    for k in listed:
        folder = CFG["kind"][k]["libretro"]
        fdir = os.path.join(cache, sid, folder)
        miss = [(n, sz) for n, sz in chosen[k] if not os.path.exists(os.path.join(fdir, LF.safe_name(n) + ".png"))]
        cached += len(chosen[k]) - len(miss); todo += len(miss)
        e = LF.size_estimate(miss) if miss else 0
        if e is None: est_known = False
        else: est += e
        plan["kinds"][k] = {"names": [n for n, _ in chosen[k]], "src": listed[k][1], "entries": chosen[k], "listed": len(listed[k][0]), "folder": folder}
    plan["cached"], plan["to_download"], plan["est_bytes"] = cached, todo, (est if est_known else None)
    n_aliases = sum(1 for r in plan.get("rows", []) if r[2] in ("exact", "title", "close"))
    plan["n_records"] = plan["n_games"] + n_aliases          # what the pack will hold (artwork + alias records)
    plan["upper"] = pack_upper_bound(S, {k: len(plan["kinds"][k]["names"]) for k in plan["kinds"]}, plan["n_games"] + n_aliases, hero)
    plan["too_large"] = None
    if plan["upper"] > DEV["max_pack_bytes"]:
        plan["too_large"] = (f"up to {plan['upper'] / 2**30:,.1f} GiB, but a pack can be at most 4 GiB (the pack format's 32-bit offsets; "
                             f"also the largest FAT32 file)")
    elif plan["n_games"] + n_aliases > AP.LGIX_MAX_GAMES:
        plan["too_large"] = f"{plan['n_games']:,} games, more than the {AP.LGIX_MAX_GAMES:,} a pack's game index holds"
    return plan

def download(plan, cache, progress=None, stop=None):
    """fetch what the plan lists and the cache lacks. progress(kind folder, done, total, res).
    -> {"new", "cached", "failed": [(kind folder, name, reason)]}; KeyboardInterrupt passes through (partials removed)."""
    S = CFG["sys"][plan["sys"]]; out = {"new": 0, "cached": 0, "failed": []}
    for k, info in plan["kinds"].items():
        folder = info["folder"]
        cb = (lambda d, t, r, f=folder: progress(f, d, t, r)) if progress else None
        r = LF.download(plan["sys"], S["libretro"], folder, info["names"], cache, progress=cb, stop=stop, src=info["src"])
        out["new"] += r["new"]; out["cached"] += r["cached"]
        if stop is not None and stop.is_set():                      # the caller's Cancel: finished images stay cached, nothing partial is kept
            out["cancelled"] = True; break
        out["failed"] += [(folder, n, why) for n, why in r["failed"]]
    return out

def write_failures(out_dir, sid, failed):
    fl = os.path.join(out_dir, f"luaport_art_{sid}.download_failures.txt")
    if not failed:
        return None
    os.makedirs(out_dir, exist_ok=True)
    with open(fl, "w", encoding="utf-8", newline="\n") as f:
        for folder, n, why in failed: f.write(f"{folder}\t{n}\t{why}\n")
    return fl

def build_args(plan, cache, out, overwrite=False, art_dir=None, rom_names=None):
    """the luaport_artpack.py arguments for a plan (the pack is built by the same tool the command line uses)"""
    sid = plan["sys"]
    argv = ["--system", sid, "--art", art_dir or os.path.join(cache, sid), "--out", out]
    kinds = plan.get("kinds") or {}
    if plan["mode"] != "local":
        if "sn" not in kinds: argv += ["--no-snaps"]
        if "tt" not in kinds: argv += ["--no-titles"]
    else:
        if plan.get("no_snaps"): argv += ["--no-snaps"]
        if plan.get("no_titles"): argv += ["--no-titles"]
    if not plan.get("hero"): argv += ["--no-hero"]
    if overwrite: argv += ["--overwrite"]
    if plan["mode"] == "mine":
        ld = os.path.join(cache, "_lists"); os.makedirs(ld, exist_ok=True)
        only = os.path.join(ld, f"{sid}.only_names.txt"); roms = os.path.join(ld, f"{sid}.rom_names.txt")
        wanted = sorted({n for k in kinds for n in kinds[k]["names"]})
        with open(only, "w", encoding="utf-8", newline="\n") as f: f.write("\n".join(wanted) + ("\n" if wanted else ""))
        with open(roms, "w", encoding="utf-8", newline="\n") as f: f.write("\n".join(plan["roms"]) + ("\n" if plan["roms"] else ""))
        argv += ["--only-names", only, "--rom-names", roms]
    else:
        if plan.get("sel"): argv += ["--select", plan["sel"]]
        if rom_names: argv += ["--rom-names", rom_names]
    return argv

def build(plan, cache, out, overwrite=False, art_dir=None, rom_names=None):
    """generate the pack; returns luaport_artpack's exit code (0 OK, 2 nothing to pack, 3 over a limit, 4 exists, 5 failed)"""
    return AP.main(build_args(plan, cache, out, overwrite, art_dir, rom_names))

def existing_pack_games(path):
    """games in an existing pack (None if absent / not a pack) -- to warn before a smaller pack replaces a bigger one"""
    if not os.path.exists(path): return None
    u = AP.pack_index_usage(path, DEV)
    if not u: return None
    return u[1] if u[0] == "indexed" else u[2]
