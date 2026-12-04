#!/usr/bin/env python3
"""LUAp0rt Background Music -- the text menu behind Set_Background_Music.bat.

Sets the music LUAp0rt plays in its menus: a track of your own (a WAV file), LUAp0rt's original music, or none.
The music is part of LUAp0rt's interface pack (LUAp0rt\\assets\\luaport_assets.pak on the USB drive), so this makes a pack
with the chosen music and either puts it on your LUAp0rt USB drive (only after you say yes) or leaves it in a
folder on this computer for you to copy yourself. Nothing is ever sent to a PS5.

The same steps as LUAp0rt Setup's Music page (setup_core.music_apply, music_pack.py). Answers can be piped in
(one per line) for scripted use; set LUAPORT_NO_DIALOG=1 to type paths instead of using the file picker."""
import os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(TOOLS, "setup")); sys.path.insert(0, os.path.join(TOOLS, "artpack"))
import setup_core as SC
import artpack_menu as AM
MP = SC.MP
ask, ask_yes, choose, line = AM.ask, AM.ask_yes, AM.choose, AM.line

def default_out():
    """where a pack is written when it is not put on a drive: the user's own folder, never the LUAp0rt program folder"""
    if os.environ.get("LUAPORT_MUSIC_OUT"): return os.environ["LUAPORT_MUSIC_OUT"]
    docs = os.path.join(os.path.expanduser("~"), "Documents")
    return os.path.join(docs if os.path.isdir(docs) else os.path.expanduser("~"), "LUAp0rt Music")

def pick_wav():
    if os.environ.get("LUAPORT_NO_DIALOG") != "1" and AM.INTERACTIVE:
        try:
            import tkinter, tkinter.filedialog
            root = tkinter.Tk(); root.withdraw(); root.attributes("-topmost", True)
            p = tkinter.filedialog.askopenfilename(title="Choose your music (a WAV file)", filetypes=[("WAV music", "*.wav"), ("All files", "*.*")]); root.destroy()
            if p: print(f"  Your music: {p}"); return os.path.normpath(p)
        except Exception:                                               # noqa: no Tk -> type it
            pass
    return os.path.normpath(ask("Your music file (type or paste the path of a WAV file)").strip('"'))

def pick_drive():
    """the LUAp0rt USB drive -> LUAp0rt's folder on it (<drive>\\LUAp0rt), or '' to stop"""
    drives = SC.drives()
    if drives:
        print("  USB drives found:")
        for i, d in enumerate(drives, 1):
            print(f"  {i}) {d['root']}  {d['label'] or '(no name)'}" + (f"  ({AM.gb(d['free'])} free)" if d["total"] else ""))
    else:
        print("  No USB drive was found. Plug it in and start again, or paste the drive's path.")
    while True:
        a = ask("Type a number, or paste the drive's path (Enter to stop)", "1" if drives else "").strip('"')
        if not a: return ""
        if a.isdigit() and 1 <= int(a) <= len(drives): r = SC.resolve(drives[int(a) - 1]["root"], listed=True)
        elif os.path.isdir(a): r = SC.resolve(os.path.normpath(a))
        else: print("  Please type one of the numbers above, or a folder that exists."); continue
        for s in r["problems"] + r["notes"]: print(f"  {s}")
        return "" if r["problems"] else r["root"]                    # a drive that cannot be used is never changed

def main():
    line("="); print("  LUAp0rt Background Music"); line("=")
    print("  Sets the music LUAp0rt plays in its menus. The music is part of LUAp0rt's interface pack")
    print("  (LUAp0rt\\assets\\luaport_assets.pak on the USB drive). Nothing is sent to a console.")
    print("  Use only music you have the right to use. LUAp0rt cannot check this for you, and some music")
    print("  draws automatic copyright claims when it is heard in a video or a stream.")
    line()
    src = SC.assets_source()
    if SC.asset_pack_state(src)[0] != "ok":
        print(f"  The LUAp0rt program folder has no usable interface pack:\n    {src}\n  Keep this launcher in the LUAp0rt program folder it came with."); return 1
    limit = MP.mmss(SC.music_limit_seconds())
    print("STEP 1 -- Which music?")
    choice = choose("Type a number", [("own", f"My own music (a WAV file, up to {limit}; a longer track is shortened and faded out)"),
                                      ("default", "LUAp0rt's original music (a calm synthesized loop)"),
                                      ("none", "No music (menu sounds still play)")], "1")
    wav = None
    if choice == "own":
        line(); print("STEP 2 -- Choose your music")
        while True:
            wav = pick_wav()
            try:
                _, lines = SC.music_probe(wav)
                for s in lines: print(f"  {s}")
                break
            except MP.MusicError as e:
                print(f"  {e}")
                if not ask_yes("  Choose another file?", "y"): print("  Nothing was changed."); return 1
    line(); print("STEP 3 -- Where should it go?")
    where = choose("Type a number", [("usb", "Onto my LUAp0rt USB drive (asked before anything on it is replaced)"),
                                     ("file", "Only make the pack on this computer; I copy it to the drive myself")], "1")
    def progress(fr, label): sys.stdout.write(f"\r  {label}... {int(100 * fr):3d}%   "); sys.stdout.flush()
    if where == "file":
        if choice == "default":
            print(f"  LUAp0rt's original music is in the standard pack, which is already in the LUAp0rt program folder:\n    {src}")
            print("  Copy that file into  LUAp0rt\\assets  on your USB drive, replacing the one there."); return 0
        out = os.path.join(default_out(), SC.UI.get("file", "luaport_assets.pak"))
        if os.path.exists(out) and not ask_yes(f"  {out} exists. Replace it?", "n"): print("  Nothing was changed."); return 1
        try: r = MP.make_pack(src, out, choice, wav, progress)
        except MP.MusicError as e: print(f"\n  {e}"); return 1
        print(f"\n  Made: {out}\n        {r['bytes']:,} bytes, music {MP.mmss(r['seconds'])}" + (" (shortened, end faded out)" if r.get("trimmed") else ""))
        print("  Copy this file into  LUAp0rt\\assets  on your USB drive, replacing the luaport_assets.pak there.")
        if choice == "own": print("  This pack holds your music: do not pass it on to other people unless you have the right to.")
        return 0
    usb = pick_drive()
    if not usb: print("  Nothing was changed."); return 1
    st = SC.music_state(usb); print(f"  On the drive now: {st['text']}.")
    if SC.music_same(st, choice): print("  The drive already has this music. Nothing to do."); return 0
    if not ask_yes(f"  Put the new music on {usb}?", "n"): print("  Nothing was changed."); return 1
    r = SC.music_apply(usb, choice, wav, ask=lambda key, text: ask_yes("  " + text.split("\n")[0], "n"), progress=progress, work=os.path.join(default_out(), "work"))
    print()
    if r["status"] in ("installed", "same"):
        print(f"  Done. On the drive now: {r['music']['text']}.")
        if choice == "own": print("  You are responsible for having the right to use this music.")
        return 0
    print(f"  {r['message'] or 'The music on the drive was not changed.'}")
    return 1

if __name__ == "__main__":
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        print("\n  Cancelled. Nothing more was changed."); sys.exit(1)
