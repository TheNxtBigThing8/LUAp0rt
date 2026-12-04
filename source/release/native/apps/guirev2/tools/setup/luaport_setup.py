#!/usr/bin/env python3
"""LUAp0rt Setup -- the window that prepares a USB drive for LUAp0rt (started by LUAp0rt_Setup.bat).

USB / local only: it never contacts a console and uses no network transfer to one. The only internet use is
downloading artwork from Libretro when the user chooses that. All work is done by setup_core.py (which
uses the artwork generator's own code); this file is only the window.

Steps: Welcome -> USB drive -> Prepare folders -> Games and BIOS -> Music -> Artwork -> Make and install -> Check -> Done.
Everything goes into one folder at the top of the drive, <drive>\\LUAp0rt\\ (setup_core.resolve); a drive that already
has LUAp0rt's files directly in its root is refused, never changed. None of the user's files is deleted and nothing is formatted (turning backups off removes Setup's own two policy files); a file
is replaced only after a yes."""
import json, os, queue, sys, threading, time, traceback
import tkinter as tk
from tkinter import filedialog, messagebox

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import setup_core as SC
import setup_import as SI

# LUAp0rt's palette (design/tokens.md, main.c)
BG, BG2, PANEL, PANEL_HI, EDGE = "#050816", "#0b1430", "#121c44", "#1a2658", "#2c3a78"
TEXT, SOFT, DIM = "#eef1ff", "#9aa3cc", "#5e6690"
ACCENT, GLOW, CORE, INK = "#6a8bff", "#4ac8ff", "#bfe8ff", "#0a0f2a"
GOOD, WARN, BAD, VIOLET = "#4ad3a0", "#f2b45a", "#ff6b7a", "#a070ff"
FONT = "Segoe UI"
STEPS = ["Welcome", "USB drive", "Prepare", "Games", "Music", "Artwork", "Install", "Check", "Done"]
S_PREPARE, S_GAMES, S_MUSIC, S_ARTWORK, S_INSTALL, S_CHECK = (STEPS.index(n) for n in ("Prepare", "Games", "Music", "Artwork", "Install", "Check"))
AUTOTEST = os.environ.get("LUAPORT_SETUP_AUTOTEST")

def gb(n): return f"{n / 1e9:,.1f} GB" if n >= 1e9 else f"{n / 1e6:,.0f} MB"

SCALE = 1.0                    # Windows display scaling (1.0 = 100 %); set in main() before the window is built
def px(n): return int(round(n * SCALE))
def clip(s, n=64): return s if len(s) <= n else s[:n // 2 - 2] + " ... " + s[-(n // 2 - 3):]
def eta(sec): return "less than a minute" if sec < 50 else f"about {int(round(sec / 60.0)) or 1} min"
def n_of(n, word): return f"{n:,} {word}" + ("" if n == 1 else "s")

class Pill(tk.Canvas):
    """a rounded button drawn on a canvas (primary = filled accent, otherwise outlined)"""
    def __init__(self, master, text, command, primary=False, width=170, height=40, bg=BG):
        width, height = px(width), px(height)
        super().__init__(master, width=width, height=height, bg=bg, highlightthickness=0, cursor="hand2")
        self.text, self.command, self.primary, self.w, self.h, self.enabled, self.hover = text, command, primary, width, height, True, False
        self.bind("<Button-1>", lambda e: self.enabled and self.command())
        self.bind("<Enter>", lambda e: self._set_hover(True)); self.bind("<Leave>", lambda e: self._set_hover(False))
        self.draw()
    def _set_hover(self, h): self.hover = h; self.draw()
    def set(self, text=None, enabled=None):
        if text is not None: self.text = text
        if enabled is not None: self.enabled = enabled; self.configure(cursor="hand2" if enabled else "arrow")
        self.draw()
    def draw(self):
        self.delete("all"); w, h, r = self.w, self.h, self.h // 2
        if not self.enabled: fill, edge, fg = PANEL, EDGE, DIM
        elif self.primary: fill, edge, fg = (CORE if self.hover else GLOW), GLOW, INK
        else: fill, edge, fg = (PANEL_HI if self.hover else PANEL), ACCENT, TEXT
        for x0, x1 in ((1, 2 * r), (w - 2 * r - 1, w - 2)): self.create_oval(x0, 1, x1, h - 2, fill=fill, outline=edge)
        self.create_rectangle(r, 1, w - r, h - 2, fill=fill, outline=fill)
        self.create_line(r, 1, w - r, 1, fill=edge); self.create_line(r, h - 2, w - r, h - 2, fill=edge)
        self.create_text(w // 2, h // 2, text=self.text, fill=fg, font=(FONT, 10, "bold"))

class Choice(tk.Frame):
    """a selectable card: title, description, optional badge"""
    def __init__(self, master, key, title, desc, on_pick, badge=None):
        super().__init__(master, bg=PANEL, highlightthickness=2, highlightbackground=EDGE, cursor="hand2")
        self.key, self.on_pick = key, on_pick
        top = tk.Frame(self, bg=PANEL); top.pack(fill="x", padx=14, pady=(10, 0))
        self.t = tk.Label(top, text=title, bg=PANEL, fg=TEXT, font=(FONT, 11, "bold")); self.t.pack(side="left")
        if badge: tk.Label(top, text=f" {badge} ", bg=GOOD, fg=INK, font=(FONT, 8, "bold")).pack(side="left", padx=10)
        self.d = tk.Label(self, text=desc, bg=PANEL, fg=SOFT, font=(FONT, 9), justify="left", wraplength=px(600), anchor="w"); self.d.pack(fill="x", padx=14, pady=(2, 10))
        for w in (self, top, self.t, self.d): w.bind("<Button-1>", lambda e: self.on_pick(self.key))
    def select(self, on):
        self.configure(highlightbackground=GLOW if on else EDGE, bg=PANEL_HI if on else PANEL)
        for w in (self.t, self.d, self.t.master): w.configure(bg=PANEL_HI if on else PANEL)

class Bar(tk.Canvas):
    """the progress bar: a rounded track, a bright fill and the percentage. busy() shows a moving band while the amount
    is not known yet (the files are still being looked at)"""
    def __init__(self, master, bg=BG, height=26):
        self.h = px(height); super().__init__(master, height=self.h, bg=bg, highlightthickness=0)
        self.frac, self.t, self.mode = 0.0, 0, "set"; self.bind("<Configure>", lambda e: self.draw())
    def set(self, frac): self.mode = "set"; self.frac = max(0.0, min(1.0, frac)); self.draw()
    def busy(self): self.mode = "busy"; self.t += 1; self.draw()
    def _round(self, x0, x1, fill, outline=""):
        h, r = self.h, self.h // 2
        if x1 - x0 < 2 * r: x1 = x0 + 2 * r
        self.create_oval(x0, 0, x0 + 2 * r, h - 1, fill=fill, outline=outline or fill); self.create_oval(x1 - 2 * r, 0, x1, h - 1, fill=fill, outline=outline or fill)
        self.create_rectangle(x0 + r, 0, x1 - r, h - 1, fill=fill, outline=fill)
        if outline: self.create_line(x0 + r, 0, x1 - r, 0, fill=outline); self.create_line(x0 + r, h - 1, x1 - r, h - 1, fill=outline)
    def draw(self):
        self.delete("all"); w = max(self.winfo_width(), 2 * self.h)
        self._round(0, w - 1, INK, EDGE)
        if self.mode == "busy":
            band = w // 4; x = (self.t * px(16)) % (w + band) - band; a, b = max(0, x), min(w - 1, x + band)
            if b - a >= self.h: self._round(a, b, ACCENT)
            return
        fw = int((w - 1) * self.frac)
        if fw >= self.h: self._round(0, fw, GLOW)
        elif self.frac > 0: self.create_oval(0, 0, self.h, self.h - 1, fill=GLOW, outline=GLOW)
        if self.h >= px(20): self.create_text(w // 2, self.h // 2, text=f"{int(self.frac * 100)}%", fill=INK if fw > w // 2 + px(20) else TEXT, font=(FONT, 9, "bold"))

class Scroll(tk.Canvas):
    """a slim scrollbar in LUAp0rt's colours; it draws nothing while the whole page fits in the window"""
    def __init__(self, master, command):
        super().__init__(master, width=px(10), bg=BG, highlightthickness=0)
        self.command, self.lo, self.hi, self.grab = command, 0.0, 1.0, None
        self.bind("<Configure>", lambda e: self.draw()); self.bind("<Button-1>", self.press); self.bind("<B1-Motion>", self.drag)
    def set(self, lo, hi): self.lo, self.hi = float(lo), float(hi); self.draw()
    def needed(self): return self.lo > 0.001 or self.hi < 0.999
    def draw(self):
        self.delete("all"); h, w = self.winfo_height(), self.winfo_width()
        if not self.needed(): return
        self.create_rectangle(w // 2 - 1, 0, w // 2 + 1, h, fill=PANEL, outline="")
        y0 = int(h * self.lo); y1 = max(int(h * self.hi), y0 + px(24))
        self.create_rectangle(1, y0, w - 1, y1, fill=EDGE, outline=ACCENT)
    def press(self, e):
        h = max(1, self.winfo_height())
        self.grab = e.y / h - self.lo if h * self.lo <= e.y <= h * self.hi else (self.hi - self.lo) / 2
        self.drag(e)
    def drag(self, e):
        if self.grab is not None: self.command("moveto", max(0.0, min(1.0, e.y / max(1, self.winfo_height()) - self.grab)))

class App:
    def __init__(self, root):
        self.root = root; root.title("LUAp0rt Setup"); root.configure(bg=BG)
        root.geometry(f"{px(1000)}x{px(660)}"); root.minsize(px(1000), px(660))       # the earlier fixed page, at the display's scaling
        self.drive = None      # what was chosen (a drive or a folder); self.usb is LUAp0rt's folder on it (<drive>\LUAp0rt)
        self.usb = None; self.step = 0; self.q = queue.Queue(); self.worker = None; self.stop = threading.Event()
        self.art_mode = "mine"; self.art_dirs = {}; self.result = None; self.plans = []; self.asked = []; self.busy = False; self.last_result = None
        self.music_mode = "keep"; self.music_file = None; self.music_lines = []; self.music_err = ""; self.music_done = False; self.music_result = None; self.music_now = {}
        self.imp = None; self.import_result = None; self.last_import = None; self.game_btns = []; self.import_lines = []     # adding games: the running job, its result, the request (for Try again)
        self.kind_all = tk.BooleanVar(value=False); self.sel_all = tk.BooleanVar(value=False)
        self.art_sys = {}; self.hero = tk.BooleanVar(value=False)       # artwork page: one tick box per system; page backgrounds
        # ---- sidebar
        side = tk.Frame(root, bg=BG2, width=px(230)); side.pack(side="left", fill="y"); side.pack_propagate(False)
        logo = tk.Frame(side, bg=BG2); logo.pack(anchor="w", padx=26, pady=(30, 2))
        for txt, col in (("LUAp", TEXT), ("0", GLOW), ("rt", TEXT)): tk.Label(logo, text=txt, bg=BG2, fg=col, font=(FONT, 24, "bold"), padx=0, bd=0).pack(side="left")
        tk.Label(side, text="USB SETUP", bg=BG2, fg=ACCENT, font=(FONT, 9, "bold")).pack(anchor="w", padx=28)
        tk.Frame(side, bg=EDGE, height=1).pack(fill="x", padx=26, pady=18)
        self.step_rows = []
        for i, name in enumerate(STEPS):
            row = tk.Frame(side, bg=BG2); row.pack(fill="x", padx=26, pady=5)
            dot = tk.Canvas(row, width=px(22), height=px(22), bg=BG2, highlightthickness=0); dot.pack(side="left")
            lab = tk.Label(row, text=name, bg=BG2, fg=DIM, font=(FONT, 10)); lab.pack(side="left", padx=10)
            self.step_rows.append((dot, lab))
        tk.Label(side, text="None of your files are deleted.\nNothing is sent to a console.", bg=BG2, fg=DIM, font=(FONT, 8), justify="left").pack(side="bottom", anchor="w", padx=26, pady=22)
        # ---- main area
        main = tk.Frame(root, bg=BG); main.pack(side="left", fill="both", expand=True)
        trow = tk.Frame(main, bg=BG); trow.pack(fill="x", padx=40, pady=(34, 0))                    # the title, and at its right a place for a page's own buttons
        self.title = tk.Label(trow, text="", bg=BG, fg=TEXT, font=(FONT, 20, "bold"), anchor="w"); self.title.pack(side="left")
        self.tools = tk.Frame(trow, bg=BG); self.tools.pack(side="right")
        self.sub = tk.Label(main, text="", bg=BG, fg=SOFT, font=(FONT, 10), anchor="w", justify="left", wraplength=px(680)); self.sub.pack(fill="x", padx=40, pady=(4, 14))
        bar = tk.Frame(main, bg=BG); bar.pack(side="bottom", fill="x", padx=40, pady=22)
        self.back = Pill(bar, "Back", self.go_back, width=110); self.back.pack(side="left")
        self.next = Pill(bar, "Next", self.go_next, primary=True, width=190); self.next.pack(side="right")
        self.hint = tk.Label(bar, text="", bg=BG, fg=WARN, font=(FONT, 9), anchor="e"); self.hint.pack(side="right", padx=16)
        self.strip = tk.Frame(main, bg=BG); self.strip.pack(side="bottom", fill="x", padx=40)       # above Back / Next: progress while copying, the result afterwards
        wrap = tk.Frame(main, bg=BG); wrap.pack(fill="both", expand=True, padx=(40, 0))               # S5: the earlier page area, exactly as wide (the bar lives in the right margin)
        self.canvas = tk.Canvas(wrap, bg=BG, highlightthickness=0, yscrollincrement=px(40))
        self.vbar = Scroll(wrap, self.canvas.yview); self.vbar.pack(side="right", fill="y", padx=(15, 15))
        self.canvas.pack(side="left", fill="both", expand=True); self.canvas.configure(yscrollcommand=self.vbar.set)
        self.body = tk.Frame(self.canvas, bg=BG); self.body_id = self.canvas.create_window(0, 0, window=self.body, anchor="nw")
        self.body.bind("<Configure>", lambda e: self._fit()); self.canvas.bind("<Configure>", lambda e: self._fit())
        root.bind_all("<MouseWheel>", self._wheel)
        self.show(0)
        root.after(80, self.pump)
        root.protocol("WM_DELETE_WINDOW", self.on_close)
        root.bind("<Return>", lambda e: self.next.enabled and not self.busy and self.go_next())      # Enter = the bright button, Esc = Back
        root.bind("<Escape>", lambda e: self.back.enabled and not self.busy and self.go_back())
        root.after(200, self._watch)

    # ---------------------------------------------------------------- S5: the earlier pages, the newer functions
    def choose_drive(self):
        """the Games page's Choose USB Drive button: to the drive step (never while something is being copied)"""
        if self.busy or (self.worker and self.worker.is_alive()): return
        self.result = None; self.import_result = None; self.show(1)
    def fits(self):
        """True when the page's content fits its area as in the earlier window: no scrollbar is shown"""
        self.root.update_idletasks(); self._fit(); self.root.update(); return self.body.winfo_reqheight() <= self.canvas.winfo_height() + 2 and not self.vbar.needed()
    def _fit(self):
        """the page is as wide as its area and at least as tall; only a page that cannot fit (a long check list, a very
        long folder path) scrolls, and then a slim bar appears in the right margin -- nothing is ever cut off"""
        cw, ch, need = self.canvas.winfo_width(), self.canvas.winfo_height(), self.body.winfo_reqheight()
        self.canvas.itemconfigure(self.body_id, width=cw, height=max(ch, need))
        self.canvas.configure(scrollregion=(0, 0, cw, max(ch, need)))
    def _wheel(self, e):
        if isinstance(e.widget, tk.Text) or not self.vbar.needed(): return
        self.canvas.yview_scroll(-1 if e.delta > 0 else 1, "units")
    def _watch(self):
        """a page's content can change without its area changing (the next page, a note, a list): keep the scroll area
        in step, so the bar is there exactly when the page cannot fit and never otherwise"""
        need = (self.body.winfo_reqheight(), self.canvas.winfo_height())
        if need != getattr(self, "_seen", None): self._seen = need; self._fit()
        self.root.after(120, self._watch)
    def is_update(self):
        """True when the chosen drive is already set up and this LUAp0rt version has newer interface files for it"""
        try:
            return all(ok for _, _, ok in SC.inspect(self.usb)["dirs"]) and SC.plan_assets(self.usb)["state"] == "upgrade"
        except Exception:                                           # noqa: a drive that cannot be read is dealt with by the pages themselves
            return False
    def update_note(self):
        return ("This drive is already set up. Choose Next to update it for this LUAp0rt version (new menu sounds and music). "
                "Your games, artwork, favourites, settings, saves and backups stay exactly as they are.") if self.is_update() else ""

    def rename_bios(self, s, path):
        """a BIOS file that is on the drive under another name: renamed only after a yes; its content is not touched"""
        if self.busy: return
        spec = s["bios"][0]
        if not self.confirm(f"Rename this file on the drive?\n\n{os.path.basename(path)}\n\nto\n\n{spec['file']}\n\nLUAp0rt only finds the {spec['label']} under that name. The file itself is not changed."): return
        r = SC.bios_rename(self.usb, s["id"], path)
        if r["status"] != "ok": self.info(f"The file could not be renamed: {r['message']}.\n\nNothing was changed.")
        self.show(S_GAMES)

    # ---------------------------------------------------------------- frame helpers
    def clear(self):
        for w in self.body.winfo_children() + self.tools.winfo_children() + ([] if self.busy else self.strip.winfo_children()): w.destroy()
    def card(self, parent=None, pady=6):
        f = tk.Frame(parent or self.body, bg=PANEL, highlightthickness=1, highlightbackground=EDGE); f.pack(fill="x", pady=pady); return f
    def text(self, parent, s, fg=SOFT, size=10, bold=False, pad=(14, 6), wrap=640):
        l = tk.Label(parent, text=s, bg=parent["bg"], fg=fg, font=(FONT, size, "bold" if bold else "normal"), justify="left", anchor="w", wraplength=wrap)
        l.pack(fill="x", padx=pad[0], pady=pad[1]); return l
    def bullet(self, parent, level, s):
        row = tk.Frame(parent, bg=parent["bg"]); row.pack(fill="x", padx=12, pady=2)
        sym, col = {"ok": ("✓", GOOD), "warn": ("!", WARN), "error": ("✕", BAD), "info": ("•", SOFT), "todo": ("+", GLOW)}[level]
        tk.Label(row, text=sym, bg=parent["bg"], fg=col, font=(FONT, 11, "bold"), width=2).pack(side="left", anchor="n")
        tk.Label(row, text=s, bg=parent["bg"], fg=TEXT if level != "info" else SOFT, font=(FONT, 10), justify="left", anchor="w", wraplength=px(610)).pack(side="left", fill="x")
    def set_steps(self):
        for i, (dot, lab) in enumerate(self.step_rows):
            dot.delete("all")
            if i < self.step: dot.create_oval(3, 3, 19, 19, fill=GOOD, outline=GOOD); dot.create_text(11, 11, text="✓", fill=INK, font=(FONT, 9, "bold")); lab.configure(fg=SOFT, font=(FONT, 10))
            elif i == self.step: dot.create_oval(2, 2, 20, 20, fill=GLOW, outline=CORE, width=2); dot.create_text(11, 11, text=str(i + 1), fill=INK, font=(FONT, 9, "bold")); lab.configure(fg=TEXT, font=(FONT, 10, "bold"))
            else: dot.create_oval(4, 4, 18, 18, fill=BG2, outline=DIM); dot.create_text(11, 11, text=str(i + 1), fill=DIM, font=(FONT, 8)); lab.configure(fg=DIM, font=(FONT, 10))
            dot.scale("all", 0, 0, SCALE, SCALE)
    def head(self, title, sub, next_text="Next", next_ok=True, back=True, hint=""):
        self.title.configure(text=title); self.sub.configure(text=sub)
        self.next.set(next_text, next_ok); self.back.set(enabled=back); self.hint.configure(text=hint)
    def show(self, step):
        if step != S_GAMES and not self.busy: self.import_result = None      # a result belongs to the Games page
        self.step = step; self.clear(); self.set_steps(); self.canvas.yview_moveto(0)
        [self.p_welcome, self.p_drive, self.p_prepare, self.p_games, self.p_music, self.p_artwork, self.p_install, self.p_check, self.p_done][step]()
    def go_next(self):
        if self.busy: return
        if self.step == S_PREPARE and getattr(self, "prepare_todo", False): return self.do_prepare()    # S5: Prepare / Update the drive
        if self.step == S_MUSIC and self.music_wanted(): return self.start_music()
        if self.step == S_INSTALL and self.result is None: return self.start_install()
        if self.step == len(STEPS) - 1: return self.on_close()
        self.show(self.step + 1)
    def go_back(self):
        if self.worker and self.worker.is_alive(): return
        if self.step > 0:
            if self.step == S_INSTALL: self.result = None
            self.show(self.step - 1)
    def on_close(self):
        if self.worker and self.worker.is_alive():
            if not self.confirm("LUAp0rt Setup is still working. Stop and close?\n\nA copy that is under way is cancelled safely: nothing half-copied is left on the drive, and what was already on it stays as it was."): return
            self.stop.set()
            try:
                while True:
                    it = self.q.get_nowait()
                    if it[0] == "ask": it[2]["ans"] = False; it[2]["ev"].set()
            except queue.Empty:
                pass
            if self.busy: self.worker.join(timeout=10)             # the interface-pack copy removes its partial file when stopped
        self.root.destroy()
    def confirm(self, text, title="LUAp0rt Setup"):
        if AUTOTEST:
            mode = os.environ.get("LUAPORT_SETUP_AUTOTEST_ANSWER", "yes")        # scripted run: yes | no | no-replace (no to every "Replace ...?" question only)
            ans = not (mode == "no" or (mode == "no-replace" and "replace" in text.lower()))
            self.asked.append((" ".join(text.split())[:150], "yes" if ans else "no")); return ans
        return messagebox.askyesno(title, text, parent=self.root)
    def info(self, text):
        if not AUTOTEST: messagebox.showinfo("LUAp0rt Setup", text, parent=self.root)

    # ---------------------------------------------------------------- 1. welcome
    def p_welcome(self):
        self.head("Welcome to LUAp0rt", "This sets up a USB drive for LUAp0rt on your PS5. It takes a few minutes.", "Get started", back=False)
        c = self.card()
        self.text(c, "What happens", TEXT, 11, True, (14, (12, 2)))
        for s in ("You choose your USB drive.", f"A folder named {SC.parent_name()} is created on the drive. Everything LUAp0rt needs goes inside it, starting with its interface files (fonts, images, sounds, music).",
                  "You add your games and your Game Boy Advance BIOS file. LUAp0rt does not include a BIOS; games need it to start.",
                  "Automatic backups of your game saves to this drive are turned on.",
                  "You choose the background music, and cover artwork for your games is downloaded and installed.", "Everything is checked, and you are told what to do next."):
            self.bullet(c, "info", s)
        tk.Frame(c, bg=PANEL, height=8).pack()
        c2 = self.card()
        self.text(c2, "Good to know", TEXT, 11, True, (14, (12, 2)))
        self.bullet(c2, "ok", f"None of your files are deleted and nothing is formatted. Files are only added, all inside the {SC.parent_name()} folder.")
        self.bullet(c2, "ok", "A file is replaced only if you say yes. Your saves and their backups are never touched.")
        self.bullet(c2, "ok", "Everything happens on this PC and the USB drive. Nothing is sent to your console.")
        self.bullet(c2, "info", "The drive holds your games and LUAp0rt's files. It does not start LUAp0rt: you start it from your PC.")
        self.bullet(c2, "info", "You can also set up the drive by hand: see LUAPORT_USB_SETUP_README.md.")
        tk.Frame(c2, bg=PANEL, height=8).pack()

    # ---------------------------------------------------------------- 2. drive
    def p_drive(self):
        self.head("Choose your USB drive", "Plug in the USB drive you use with your PS5. The PS5 reads drives formatted as exFAT or FAT32.",
                  next_ok=self.usb is not None)
        self.drive_box = tk.Frame(self.body, bg=BG); self.drive_box.pack(fill="x")
        row = tk.Frame(self.body, bg=BG); row.pack(fill="x", pady=10)
        Pill(row, "Look again", self.fill_drives, width=120).pack(side="left")
        Pill(row, "Use a folder instead...", self.pick_folder, width=190).pack(side="left", padx=12)
        self.drive_note = tk.Label(self.body, text="", bg=BG, fg=WARN, font=(FONT, 9), justify="left", anchor="w", wraplength=px(680)); self.drive_note.pack(fill="x")
        self.fill_drives()
    def fill_drives(self):
        for w in self.drive_box.winfo_children(): w.destroy()
        self.drive_cards = {}
        ds = SC.drives()
        if not ds:
            c = self.card(self.drive_box); self.text(c, "No USB drive was found.", TEXT, 11, True, (14, (12, 0)))
            self.text(c, "Plug the drive in and choose 'Look again'. If it still does not appear, open it in File Explorer once, or choose 'Use a folder instead'.", pad=(14, (2, 12)))
        for d in ds:
            fs = d.get("fs", ""); size = f"{gb(d['free'])} free of {gb(d['total'])}" if d["total"] else ""
            ch = Choice(self.drive_box, d["root"], f"{d['root']}   {d['label'] or 'USB drive'}", "   ".join(x for x in (size, fs) if x), self.pick_drive)
            ch.pack(fill="x", pady=5); self.drive_cards[d["root"]] = (ch, d)
        if self.drive and self.drive in self.drive_cards: self.pick_drive(self.drive)
        elif self.drive: self.pick_folder(self.drive)
    def use_choice(self, path, listed):
        """check a chosen drive or folder (setup_core.resolve) -> True if Setup may work there; shows why not"""
        r = self.choice = SC.resolve(path, listed=listed)
        if r["problems"]:
            self.usb = self.drive = None; self.next.set(enabled=False); self.hint.configure(text="Setup cannot use this choice (see why above)")
            self.drive_note.configure(text="\n\n".join(r["problems"]), fg=BAD); return False
        self.drive, self.usb = path, r["root"]; self.next.set(enabled=True); self.hint.configure(text="")
        self.upd_note = self.update_note()                          # S5: said under the choice when this drive only needs this version's update
        return True
    def pick_drive(self, root_path):
        for k, (ch, d) in self.drive_cards.items(): ch.select(k == root_path)
        if not self.use_choice(root_path, listed=root_path in self.drive_cards): return
        d = self.drive_cards.get(root_path, (None, {}))[1]
        note, col = f"Selected: {root_path}     LUAp0rt's folder: {self.usb}", SOFT
        if d.get("fs", "").upper() == "NTFS": note, col = f"Selected: {root_path}. This drive is formatted as NTFS, which the PS5 does not read. Use an exFAT or FAT32 drive.", WARN
        self.drive_note.configure(text="\n".join([note] + self.choice["notes"] + ([self.upd_note] if self.upd_note else [])), fg=WARN if self.choice["notes"] else col)
    def pick_folder(self, path=None):
        p = path or filedialog.askdirectory(title="Choose the USB drive or a folder to set up", parent=self.root)
        if not p: return
        p = os.path.normpath(p)
        for k, (ch, d) in self.drive_cards.items(): ch.select(False)
        if not self.use_choice(p, listed=False): return
        self.drive_note.configure(text="\n".join([f"Chosen folder: {p}     LUAp0rt's folder: {self.usb}"] + self.choice["notes"] + ([self.upd_note] if self.upd_note else [])), fg=WARN if self.choice["notes"] else SOFT)

    # ---------------------------------------------------------------- 3. prepare
    def p_prepare(self):
        info = SC.inspect(self.usb); missing = [r for r, _, ok in info["dirs"] if not ok]
        ap = SC.plan_assets(self.usb); a_state = ap["state"]; other_music = False
        todo = bool(missing) or a_state in ("new", "upgrade") or SC.backup_state(self.usb)["state"] == "older"   # RC1: two automatic updates
        bk = SC.backup_state(self.usb); bk_src = SC.backup_source_state()[0]
        if not hasattr(self, "want_backup"): self.want_backup = tk.BooleanVar(value=True)       # on by default: the intended v0.1 Beta setting
        upd = todo and not missing                                  # S5: the drive is set up already; this version has something newer for it
        self.prepare_todo = todo                                    # S5: the bright button at the bottom right does it, so it is always in view
        self.head("Prepare the drive", ("This drive is already set up. This LUAp0rt version has newer files for it. Your games, artwork, favourites, settings, saves and backups are not changed."
                                        if upd else f"Everything LUAp0rt uses goes in one folder, {self.usb}. What is missing can be added now; nothing else on the drive changes."),
                  next_text=("Update the drive" if upd else "Prepare the drive") if todo else "Next", next_ok=True, hint="")
        c = self.card()
        for r, what, ok in info["dirs"]:
            self.bullet(c, "ok" if ok else "todo", f"{SC.show(r)}   —   {what}" + ("" if ok else "   (will be created)"))
        tk.Frame(c, bg=PANEL, height=8).pack()
        c2 = self.card(); name = "LUAp0rt's interface pack (fonts, images, sounds and music)"
        if a_state == "same": self.bullet(c2, "ok", f"LUAp0rt's interface pack: installed. Music: {SC.music_state(self.usb)['text']}.")
        elif a_state == "new": self.bullet(c2, "todo", f"{name}: will be copied to the drive ({gb(ap['size'])}).")
        elif a_state == "upgrade": self.bullet(c2, "todo", f"{name}: will be updated for this LUAp0rt version ({SC.UI.get('upgrade_note', 'new interface images')}; {ap['music_note']}).")
        elif a_state == "different":
            m = SC.music_state(self.usb); other_music = m.get("standard_rest", False)
            if ap.get("kept_why"): self.bullet(c2, "info", f"{name}: kept as it is. {ap['kept_why']}")
            elif other_music: self.bullet(c2, "ok", f"{name}: installed. Its music: {m['text']}. You can change the music two steps on.")
            else: self.bullet(c2, "ok", f"{name}: a different pack is already on the drive. It is kept.")
        elif a_state == "damaged": self.bullet(c2, "error", f"{name}: the file on the drive is damaged ({ap['detail']}). With it LUAp0rt shows a basic interface without sound. It is not replaced unless you choose so.")
        else: self.bullet(c2, "warn", f"{name}: the LUAp0rt program folder has no usable pack to install ({'file not found' if a_state == 'no_source' else ap['detail']}). "
                                      f"Until {SC.show('assets/luaport_assets.pak')} is on the drive, LUAp0rt shows a basic interface without sound.")
        tk.Frame(c2, bg=PANEL, height=8).pack()
        c3 = self.card(); bname = "Automatic save backups"
        where = SC.show("saves/" + SC.BK.get("folder", "_mpolicy/0000000000000000"))
        if bk["state"] == "on":
            self.bullet(c3, "ok", f"{bname}: on. After you leave a game whose save changed, LUAp0rt copies that save to this drive and keeps the newest and the previous copy."
                                  + ("" if bk["complete"] else " One of the two policy files is missing; it is added when you prepare the drive."))
        elif bk["state"] == "older": self.bullet(c3, "todo", f"{bname}: {bk['text']}. It will be updated to cover every system of this version; backups already on the drive are kept.")
        elif bk["state"] == "other": self.bullet(c3, "info", f"{bname}: {bk['text']}. It is kept unless you choose LUAp0rt's own.")
        elif bk["state"] == "damaged": self.bullet(c3, "warn", f"{bname}: {bk['text']}. It is not replaced unless you choose so.")
        elif bk_src != "ok": self.bullet(c3, "warn", f"{bname}: off. The LUAp0rt program folder has no backup policy to install (the 'backup' folder is missing or changed).")
        elif todo: self.bullet(c3, "todo", f"{bname}: will be turned on (two small files in {where}). Your saves stay on the console; LUAp0rt keeps copies on this drive.")
        else: self.bullet(c3, "warn", f"{bname}: off. LUAp0rt will not copy your game saves to this drive.")
        if todo and bk["state"] == "off" and bk_src == "ok":
            tk.Checkbutton(c3, text="Turn on automatic save backups (recommended)", variable=self.want_backup, bg=PANEL, fg=TEXT, selectcolor=PANEL, activebackground=PANEL,
                           activeforeground=TEXT, font=(FONT, 10), anchor="w").pack(fill="x", padx=38, pady=(0, 4))
        tk.Frame(c3, bg=PANEL, height=8).pack()
        row = tk.Frame(self.body, bg=BG); row.pack(fill="x", pady=10)
        if todo: tk.Label(row, text=f"Choose {'Update' if upd else 'Prepare'} the drive, at the bottom right.", bg=BG, fg=SOFT, font=(FONT, 10)).pack(side="left")
        else:
            open_point = a_state in ("damaged", "no_source", "bad_source")
            tk.Label(row, text="The folders are in place." if open_point else "The drive is prepared.", bg=BG, fg=WARN if open_point else GOOD, font=(FONT, 10, "bold")).pack(side="left")
        if a_state == "damaged" or (a_state == "different" and not other_music):
            Pill(row, "Use the pack that came with LUAp0rt...", self.replace_assets, width=340).pack(side="left", padx=14)
        if not todo and bk_src == "ok":
            row2 = tk.Frame(self.body, bg=BG); row2.pack(fill="x", pady=(0, 10))
            if bk["state"] == "on" and bk["complete"]: Pill(row2, "Turn backups off...", self.backup_off, width=200, height=34).pack(side="left")
            elif bk["state"] in ("off", "on"): Pill(row2, "Turn backups on", self.backup_on, primary=bk["state"] == "off", width=200, height=34).pack(side="left")
            else: Pill(row2, "Use LUAp0rt's own backup policy...", self.backup_replace, width=320, height=34).pack(side="left")
    def backup_on(self): self.backup_job(lambda: SC.backup_enable(self.usb))
    def backup_replace(self):
        if self.confirm("Replace the backup policy that is on the drive with LUAp0rt's own (every game of every system: Game Boy Advance, Super Nintendo, PlayStation, Nintendo 64)?\n\n"
                        "Backups already on the drive are kept. Choose No to keep the policy that is on the drive."):
            self.backup_job(lambda: SC.backup_enable(self.usb, replace=True))
    def backup_off(self):
        if self.confirm("Turn automatic save backups off?\n\nLUAp0rt will stop copying your game saves to this drive. "
                        "Backups already on the drive are kept, and you can turn backups on again here."):
            self.backup_job(lambda: SC.backup_disable(self.usb))
    def backup_job(self, fn):
        """two files of 144 bytes in all: done in the window's thread; any problem is said, and the page shows the result"""
        if self.busy: return
        try: self.backup_result = fn()
        except Exception as e:                                       # noqa: reported to the user
            self.backup_result = "error"; self.info(f"The backup setting could not be changed:\n{e}\n\nIs the drive write-protected or full?")
        self.show(S_PREPARE)
    def do_prepare(self): self.prepare_job(False)
    def replace_assets(self):
        if self.busy: return
        if not self.confirm("Replace the interface pack that is on the drive with the one that came with LUAp0rt?\n\nChoose No to keep the pack that is on the drive."): return
        self.prepare_job(True)
    def prepare_job(self, replace):
        """the folders and the interface pack, off the window's thread (26 MB to a slow drive takes a few seconds).
        A pack that is already on the drive is replaced only with replace=True, i.e. after the user's yes."""
        if self.busy: return
        self.busy = True; self.stop.clear(); self.next.set(enabled=False); self.back.set(enabled=False); self.hint.configure(text="Preparing the drive...")
        box = {}; want_backup = bool(getattr(self, "want_backup", None) and self.want_backup.get())   # read in the window's thread
        def run():
            try:
                if not replace: SC.prepare(self.usb)
                box["r"] = SC.install_assets(self.usb, replace=replace, progress=lambda d, t, what: box.__setitem__("p", (d, t, what)), stop=self.stop)
                if not replace and want_backup: box["b"] = SC.backup_enable(self.usb)        # on by default; another policy on the drive is kept
            except BaseException as e:                              # noqa: reported in the window's thread, below
                box["e"] = e
        self.worker = threading.Thread(target=run, daemon=True); self.worker.start()
        def poll():
            if self.worker.is_alive():
                if "p" in box:
                    d, t, what = box["p"]; self.hint.configure(text=f"{'Copying' if what == 'copying' else 'Checking'} LUAp0rt's interface pack... {100 * d // max(t, 1)}%")
                self.root.after(60, poll); return
            self.busy = False; e = box.get("e"); kept = "\n\nThe pack that was on the drive is unchanged." if replace else ""
            if e is not None and not isinstance(e, KeyboardInterrupt):
                self.info((f"The pack could not be copied:\n{e}" if replace else f"The drive could not be prepared:\n{e}\n\nIs the drive write-protected or full?") + kept)
            elif box.get("r") == "no_space":
                self.info("There is not enough free space on the drive for LUAp0rt's interface pack (about 26 MB)." + (kept if replace else " The folders were created; the pack was not copied."))
            self.show(S_PREPARE)
        poll()

    # ---------------------------------------------------------------- 4. games + BIOS
    # Adding games runs on a worker thread (setup_import): the window stays responsive, shows what is being copied and
    # can cancel. Every copy is verified; a cancelled or failed copy leaves nothing half-copied; a file that is already on
    # the drive is replaced only after a yes.
    def p_games(self):
        info = SC.inspect(self.usb); n = sum(len(v) for v in info["systems"].values())
        need_bios = [s["name"] for s in SC.supported() if SC.playable(s) and info["systems"][s["id"]] and any(sp.get("required") and st != "ok" for sp, st, _ in info["bios"][s["id"]])]
        self.head("Add your games", "Add game files from this PC, or copy them into the folders yourself.",
                  hint=(f"{need_bios[0]} games will not start without the BIOS file" if need_bios else "" if n else "You can continue without games and add them later"))
        Pill(self.tools, "Choose USB Drive", self.choose_drive, width=160, height=34).pack(side="right")
        self.add_folder_btn = Pill(self.tools, "Add Folder...", self.add_folder_dialog, width=130, height=34); self.add_folder_btn.pack(side="right", padx=8)
        self.game_btns = [self.add_folder_btn]
        if self.import_result is not None: self.draw_import_result()
        for s in SC.supported():
            c = self.card(); row = tk.Frame(c, bg=PANEL); row.pack(fill="x", padx=14, pady=10)
            left = tk.Frame(row, bg=PANEL); left.pack(side="left", fill="x", expand=True)
            cnt = len(info["systems"][s["id"]])
            tk.Label(left, text=s["name"], bg=PANEL, fg=TEXT, font=(FONT, 11, "bold"), anchor="w").pack(fill="x")
            tk.Label(left, text=f"{cnt:,} game(s) on the drive   •   {', '.join('*' + e for e in s.get('play_exts', s['rom_exts']))}   •   {SC.show('roms/' + s['id'])}", bg=PANEL, fg=GOOD if cnt else SOFT, font=(FONT, 9), anchor="w").pack(fill="x")
            if not SC.playable(s):
                tk.Label(left, text="Shown in the library with their covers. This LUAp0rt version cannot start these games yet.", bg=PANEL, fg=WARN, font=(FONT, 9), anchor="w", justify="left", wraplength=px(400)).pack(fill="x")
            Pill(row, "Open folder", lambda s=s: self.open_path(SC.rel(self.usb, f"roms/{s['id']}")), width=120, height=34, bg=PANEL).pack(side="right")
            b = Pill(row, "Add games...", lambda s=s: self.add_games(s), width=130, height=34, bg=PANEL); b.pack(side="right", padx=8); self.game_btns.append(b)
            for spec, state, detail in info["bios"][s["id"]]:
                b = tk.Frame(c, bg=PANEL); b.pack(fill="x", padx=14, pady=(0, 10))
                req = spec.get("required") and SC.playable(s)
                txt, col = {"ok": (f"{spec['label']}: on the drive", GOOD),
                            "missing": ((f"{spec['label']}: not on the drive. {s['name']} games need it to start. LUAp0rt does not include one: add your own.", WARN) if req
                                        else (f"{spec['label']}: not on the drive (optional)", SOFT)),
                            "invalid": (f"{spec['label']}: the file on the drive is not valid ({detail})", BAD if req else WARN)}[state]
                cand = SC.bios_candidates(self.usb, s, spec) if state == "missing" else []        # a BIOS that is on the drive under another name
                if len(cand) == 1: txt, col = f"{spec['label']}: found on the drive as {clip(os.path.basename(cand[0]), 28)}. LUAp0rt looks for it under the name {spec['file']}.", WARN
                elif cand: txt, col = f"{spec['label']}: {len(cand)} files in {SC.show('bios/' + s['id'])} look like one. Choose Add BIOS file... and pick the one LUAp0rt should use.", WARN
                wl = 330 if len(cand) == 1 else 470
                tk.Label(b, text=txt, bg=PANEL, fg=col, font=(FONT, 9), anchor="w", justify="left", wraplength=px(wl)).pack(side="left", fill="x", expand=True)
                Pill(b, "Add BIOS file...", lambda s=s: self.add_bios(s), width=140, height=30, bg=PANEL).pack(side="right")
                if len(cand) == 1: Pill(b, "Rename it...", lambda s=s, p=cand[0]: self.rename_bios(s, p), primary=True, width=120, height=30, bg=PANEL).pack(side="right", padx=8)
        if info["elsewhere"]:
            self.text(self.body, f"Note: {len(info['elsewhere']):,} game file(s) are in folders LUAp0rt does not read (for example {info['elsewhere'][0][1]}). Move them into {SC.show('roms')}\\<system>\\.", WARN, 9, False, (2, 6))
    def open_path(self, p):
        try: os.startfile(p)                                         # noqa: Windows only
        except Exception as e: self.info(f"Could not open the folder:\n{e}")
    def add_games(self, s=None, paths=None):
        """a system's own "Add games..." button (a file dialog for that system's game types), or these files"""
        if self.busy: return
        if not paths and s is not None:
            types = [(s["name"], " ".join("*" + e for e in s.get("play_exts", s["rom_exts"]))), ("All files", "*.*")]
            paths = filedialog.askopenfilenames(title=f"Choose {s['name']} games", filetypes=types, parent=self.root)
        if paths: self.start_import("files", paths=list(paths))
    def add_files_dialog(self):
        if self.busy: return
        types = ([("Games LUAp0rt plays", " ".join("*" + e for e in sorted(SI.play_exts())))]
                 + [(s["name"], " ".join("*" + e for e in s.get("play_exts", s["rom_exts"]))) for s in SC.supported()] + [("All files", "*.*")])
        paths = filedialog.askopenfilenames(title="Choose your game files", filetypes=types, parent=self.root)
        if paths: self.start_import("files", paths=list(paths))
    def add_folder_dialog(self, folder=None):
        if self.busy: return
        p = folder or filedialog.askdirectory(title="Choose the folder with your games (only folders are listed here; that is normal)", parent=self.root)
        if p: self.start_import("folder", folder=os.path.normpath(p))
    def retry_import(self):
        """Try again: the same request once more. What was copied is now on the drive and is skipped; the earlier answer
        to "Replace?" is kept, so it is not asked twice"""
        if self.last_import and not self.busy:
            self.start_import(answer=bool((self.import_result or {}).get("replace")), **self.last_import)
    def cancel_import(self):
        if self.busy and self.imp is not None: self.stop.set()
    def start_import(self, mode, paths=None, folder=None, answer=None):
        """look at the request, ask what has to be asked, copy -- all off the window's thread. The window polls the job's
        state 20 times a second; the job's questions come through the window's queue (pump)"""
        if self.busy: return
        if not self.usb:                                            # S6: say what is missing instead of doing nothing
            self.info("Choose your USB drive first.\n\nUse the Choose USB Drive button, pick your drive, then add your games."); return
        if self.step != S_GAMES: self.show(S_GAMES)
        self.busy = True; self.stop.clear(); self.import_result = None; self.last_import = {"mode": mode, "paths": paths, "folder": folder}
        self.next.set(enabled=False); self.back.set(enabled=False); self.hint.configure(text="")
        for b in self.game_btns: b.set(enabled=False)
        st = self.imp = {"phase": "scan", "scan_seen": 0, "scan_found": 0}; usb = self.usb
        work = os.path.join(SC.default_work(), "import")
        self.draw_import_progress()
        def ask(text):
            holder = {"ev": threading.Event(), "ans": False}; self.q.put(("ask", text, holder)); holder["ev"].wait(); return holder["ans"]
        def run():
            try:
                plan = SI.plan_files(usb, paths, self.stop) if mode == "files" else SI.plan_folder(usb, folder, work, self.stop, st)
                rep = plan["report"]; replace = bool(answer)
                q = SI.where_question(rep) if mode == "folder" and answer is None else None       # S6: where the games were found, asked once
                declined = bool(q) and not ask(q)
                if rep["different"] and answer is None and not declined:
                    ex = next(os.path.basename(i["dst"]) for i in plan["items"] if i["state"] == "different")
                    replace = ask(f"{rep['different']:,} file(s) are already on the drive under the same name but with different content, for example:\n\n{ex}\n\n"
                                  "Replace them with the files from this PC?\n\nChoose No to keep what is on the drive.")
                need = rep["bytes_new"] + (rep["bytes_different"] if replace else 0); free = SC.USB.free_bytes(usb)
                if declined: res = {"status": "declined"}
                elif not SI.todo(plan["items"], replace): res = {"status": "nothing"}
                elif need > free: res = {"status": "no_space", "need": need, "free": free}
                else: res = SI.run_import(plan["items"], replace, st, self.stop, usb); res["status"] = "done"
                res["report"] = rep; res["replace"] = replace
            except SI.Stopped:
                res = {"status": "cancelled_scan"}
            except BaseException as e:                              # noqa: reported in the window's thread, below
                res = {"status": "error", "message": str(e) or type(e).__name__, "trace": traceback.format_exc()}
            st["result"] = res
        self.worker = threading.Thread(target=run, daemon=True); self.worker.start()
        def poll():
            if self.worker.is_alive():
                self.update_import_progress(); self.root.after(50, poll); return
            self.busy = False; self.imp = None
            self.import_result = st.get("result") or {"status": "error", "message": "the copy stopped unexpectedly"}
            self.show(S_GAMES)
        poll()
    def draw_import_progress(self):
        """one slim strip above Back / Next: what is being copied, a bar, Cancel"""
        for w in self.strip.winfo_children(): w.destroy()
        row = tk.Frame(self.strip, bg=BG); row.pack(fill="x")
        self.imp_cancel = Pill(row, "Cancel", self.cancel_import, width=100, height=26); self.imp_cancel.pack(side="right")
        self.imp_line = tk.Label(row, text="Looking at your files...", bg=BG, fg=TEXT, font=(FONT, 9), anchor="w"); self.imp_line.pack(side="left", fill="x", expand=True)
        self.imp_bar = Bar(self.strip, bg=BG, height=10); self.imp_bar.pack(fill="x", pady=(3, 5))        # 44 px in all: the four system cards stay whole above it
    def update_import_progress(self):
        st = self.imp or {}; stopping = self.stop.is_set()
        if stopping and self.imp_cancel.enabled: self.imp_cancel.set("Cancelling...", False)
        if st.get("phase") == "scan":
            self.imp_bar.busy()
            self.imp_line.configure(text="Cancelling..." if stopping else "Looking at your files..." + (f"   {n_of(st.get('scan_seen', 0), 'file')} looked at   •   {n_of(st.get('scan_found', 0), 'game')} found so far" if st.get("scan_seen") else ""))
            return
        total = max(1, st.get("total", 1)); done = min(st.get("done", 0), total); frac = done / total
        self.imp_bar.set(frac)
        el = time.time() - st.get("t0", time.time()); left = f"   •   {eta(el * (1 - frac) / frac)} left" if el > 1.5 and 0.02 < frac < 0.995 else ""
        self.imp_line.configure(text=("Cancelling...   " if stopping else "") + f"{int(100 * frac)}%   •   {'checking' if st.get('phase') == 'check' else 'copying'} file {st.get('file_i', 0):,} of {st.get('file_n', 0):,}:  "
                                     f"{clip(st.get('name', ''), 36)}   •   {gb(done)} of {gb(total)}{left}")
    def draw_import_result(self):
        """what the last Add Files / Add Folder did, in plain words; Try again when something is left to copy"""
        r = self.import_result; st = r["status"]; rep = r.get("report") or {}; nm = SI.names()
        level, title, lines, again = "ok", "", [], False
        nothing_left = "Nothing half-copied was left on the drive"
        if st == "done":
            games = sum(r["copied_by_system"].values()); per = ",  ".join(f"{nm.get(k, k)}: {v:,}" for k, v in r["copied_by_system"].items())
            again = bool(r["left"])
            if r["stopped"] == "full": level, title = "error", "The drive is full."
            elif r["stopped"] == "drive": level, title = "error", "The USB drive was disconnected."
            elif r["cancelled"]: level, title = "warn", f"Stopped. {n_of(games, 'game')} added before you cancelled."
            elif r["failed"]: level, title = "warn", f"{n_of(games, 'game')} added. {n_of(len(r['failed']), 'file')} could not be copied."
            else: title = f"{n_of(games, 'game')} added to your drive."
            if r["copied"]: lines.append(("ok", f"Copied and checked:  {per or 'game data'}   ({n_of(len(r['copied']), 'file')}, {gb(r['bytes'])})"))
            if r["stopped"] == "full": lines.append(("error", f"There is no space left on the drive. Free some space or use a larger drive, then choose Try again. {nothing_left}."))
            if r["stopped"] == "drive": lines.append(("error", f"Plug the drive in again, then choose Try again. {nothing_left}; the games copied before it happened are complete."))
            if r["cancelled"]: lines.append(("info", f"{nothing_left}. Choose Try again to copy the rest."))
            for name, why in r["failed"][:4]: lines.append(("error", f"{clip(name, 48)}: {why}"))
            if len(r["failed"]) > 4: lines.append(("error", f"... and {len(r['failed']) - 4:,} more."))
        elif st == "nothing":
            level = "ok" if rep.get("found") else "warn"
            title = "Those games are already on the drive." if rep.get("found") else "No games were found there."
            if not rep.get("found"):
                if rep.get("folder"): lines.append(("info", SI.scan_line(rep)))                     # S6: how much was looked at
                lines.append(("info", "LUAp0rt plays these file types: " + ", ".join("*" + e for e in sorted(SI.play_exts())) + "."))
        elif st == "declined":                                      # S6: "No" to the question that lists where games were found
            title = "Nothing was copied."
            lines.append(("info", "To add games from just one of those folders, choose Add Folder again and pick that folder."))
        elif st == "no_space":
            level, title, again = "error", "There is not enough free space on the drive.", True
            lines.append(("error", f"{gb(r['need'])} are needed and {gb(r['free'])} are free. Nothing was copied. Free some space or use a larger drive, then choose Try again."))
        elif st == "cancelled_scan": level, title = "warn", "Stopped. Nothing was copied."
        else:
            level, title, again = "error", "The games could not be added.", True
            lines.append(("error", f"{r.get('message', '')}. {nothing_left}. Is the drive still plugged in and not write-protected?"))
        if rep and st != "declined":                                # S6: after a No nothing happened, so nothing is listed
            if rep["already"]: lines.append(("info", f"Already on the drive, left as they are: {n_of(rep['already'], 'file')}."))
            if rep["different"] and not r.get("replace"): lines.append(("info", f"Same name but different content on the drive, kept as you chose: {n_of(rep['different'], 'file')}."))
            if rep["dup_in_selection"]: lines.append(("info", f"In the folder more than once, copied once: {n_of(len(rep['dup_in_selection']), 'file')}."))
            if rep["renamed"]: lines.append(("info", f"Copied under their own name, because a different game uses the same file name: {n_of(len(rep['renamed']), 'file')}, for example {clip(rep['renamed'][0][2], 44)}."))
            if rep["unknown"]: lines.append(("info", f"Not a game type LUAp0rt reads, left out: {n_of(len(rep['unknown']), 'file')}, for example {clip(rep['unknown'][0], 40)}."))
            if rep["not_startable"]: lines.append(("warn", f"Disc files of a type this LUAp0rt version cannot start (.chd, .m3u), left out: {n_of(len(rep['not_startable']), 'file')}, for example {clip(rep['not_startable'][0], 36)}. For a PlayStation game, use its .cue or .pbp version."))
            if rep["missing_tracks"]: lines.append(("warn", f"Track files that a .cue sheet names but that were not found: {n_of(len(rep['missing_tracks']), 'file')}, for example {clip(rep['missing_tracks'][0], 44)}. That game may not start."))
            lines += SI.scan_notes(rep)                             # S6
        col = {"ok": GOOD, "warn": WARN, "error": BAD}[level]
        self.import_lines = [title] + [s for _, s in lines]
        for w in self.strip.winfo_children(): w.destroy()
        row = tk.Frame(self.strip, bg=BG); row.pack(fill="x", pady=(0, 10))
        tk.Label(row, text={"ok": "✓", "warn": "!", "error": "✕"}[level], bg=BG, fg=col, font=(FONT, 12, "bold")).pack(side="left")
        if again and self.last_import: Pill(row, "Try again", self.retry_import, primary=True, width=110, height=30).pack(side="right", padx=(8, 0))
        if lines:
            detail = title + "\n\n" + "\n\n".join(s for _, s in lines)
            Pill(row, "Details...", lambda: messagebox.showinfo("LUAp0rt Setup", detail, parent=self.root), width=100, height=30).pack(side="right")
        short = lines[0][1] if lines and len(title) + len(lines[0][1]) < 84 else ""
        tk.Label(row, text=title + ("   " + short if short else ""), bg=BG, fg=TEXT if level == "ok" else col, font=(FONT, 10, "bold"), anchor="w").pack(side="left", fill="x", expand=True, padx=8)
    def dismiss_import(self):
        if not self.busy: self.import_result = None; self.show(S_GAMES)
    def add_bios(self, s, path=None):
        p = path or filedialog.askopenfilename(title=f"Choose the {s['bios'][0]['label']} file", parent=self.root)
        if not p: return
        pb = SC.plan_bios(self.usb, s["id"], p)
        if not pb["ok"]: self.info(f"That file is not a {pb['label']}: {pb['why']}.\n\nNothing was copied."); return
        if pb["state"] == "same": self.info("That BIOS file is already on the drive."); return
        if pb["state"] == "different" and not self.confirm("A different BIOS file is already on the drive. Replace it?"): return
        try: SC.USB.copy_verified(pb["src"], pb["dst"])
        except Exception as e: self.info(f"The BIOS file could not be copied:\n{e}"); return
        self.show(S_GAMES)

    # ---------------------------------------------------------------- 5. background music
    # The console plays its menu music from the interface pack; it reads no separate music file. So the choice made here
    # is carried out on this PC: the pack on the drive is exchanged for one with the chosen music (setup_core.music_apply).
    def p_music(self):
        st = self.music_now = SC.music_state(self.usb)
        self.head("Background music", "LUAp0rt plays music in its menus. Keep what is on the drive, or choose something else. Your choice stays on the drive when LUAp0rt is updated, and you can run Setup again later to change it.")
        c = self.card(pady=4)
        self.bullet(c, "warn" if st["kind"] in ("no_pack", "damaged") else "ok" if self.music_done else "info",
                    f"Installed. On the drive now: {st['text']}." if self.music_done else f"On the drive now: {st['text']}.")
        tk.Frame(c, bg=PANEL, height=4).pack()
        on = {"default": "default", "custom": "own", "silent": "none"}.get(st["kind"]) if (st.get("standard_rest") or st["kind"] == "custom") else None
        limit = SC.MP.mmss(SC.music_limit_seconds())
        self.music_cards = {}
        for key, title, desc in (("default", "Default LUAp0rt music", "Calm menu music with a soft piano, made for LUAp0rt. The best choice if you are not sure."),
                                 ("own", "My own music (a WAV file)", f"Your music plays instead of LUAp0rt's; nothing is mixed into it. Up to {limit} long: a longer track is shortened and its end is faded out."),
                                 ("none", "No music", "The menus stay silent. Menu sounds still play.")):
            ch = Choice(self.body, key, title, desc, self.pick_music, "ON THE DRIVE" if key == on else None); ch.pack(fill="x", pady=3); self.music_cards[key] = ch
        self.music_extra = tk.Frame(self.body, bg=BG); self.music_extra.pack(fill="x", pady=4)
        self.pick_music(self.music_mode)
    def pick_music(self, key):
        if self.busy: return
        self.music_mode = key; st = self.music_now
        for k, ch in self.music_cards.items(): ch.select(k == key)
        for w in self.music_extra.winfo_children(): w.destroy()
        ok, hint, nxt = True, "", "Next"
        if key == "own":
            row = tk.Frame(self.music_extra, bg=BG); row.pack(fill="x", pady=2)
            Pill(row, "Choose a WAV file...", self.pick_music_file, width=210, height=32).pack(side="left")
            if self.music_err:
                tk.Label(self.music_extra, text=self.music_err, bg=BG, fg=BAD, font=(FONT, 9), justify="left", anchor="w", wraplength=px(680)).pack(fill="x", pady=(4, 0))
            for line in self.music_lines:
                tk.Label(self.music_extra, text=line, bg=BG, fg=TEXT, font=(FONT, 9), justify="left", anchor="w", wraplength=px(680)).pack(fill="x")
            tk.Label(self.music_extra, text="Use only music you have the right to use. LUAp0rt cannot check this for you, and some music draws automatic copyright claims when it is heard in a video or a stream.",
                     bg=BG, fg=SOFT, font=(FONT, 9), justify="left", anchor="w", wraplength=px(680)).pack(fill="x", pady=(4, 0))
            if self.music_file and not self.music_err: nxt = "Install this music"
            elif st["kind"] == "custom": hint = "Choose a WAV file, or press Next to keep your music"
            else: ok, hint = False, "Choose a WAV file"
        elif key in ("default", "none") and not SC.music_same(st, key): nxt = "Install this music"
        self.next.set(nxt, ok); self.hint.configure(text=hint)
    def pick_music_file(self, path=None):
        if self.busy: return
        p = path or filedialog.askopenfilename(title="Choose your music (a WAV file)", filetypes=[("WAV music", "*.wav"), ("All files", "*.*")], parent=self.root)
        if not p: return
        self.music_file = os.path.normpath(p); self.music_err = ""; self.music_lines = []; self.music_done = False
        try: _, self.music_lines = SC.music_probe(self.music_file)
        except SC.MP.MusicError as e: self.music_err = str(e)
        self.pick_music("own")
    def music_wanted(self):
        """True when pressing Next should change the music on the drive"""
        if self.music_mode == "own": return bool(self.music_file) and not self.music_err
        return self.music_mode in ("default", "none") and not SC.music_same(self.music_now, self.music_mode)
    def start_music(self):
        """convert, build and install the chosen music off the window's thread; its questions come through the window's queue"""
        if self.busy: return
        self.busy = True; self.stop.clear(); self.next.set("Working...", False); self.back.set(enabled=False); self.hint.configure(text="Preparing the music...")
        box = {}; mode, wav = self.music_mode, self.music_file
        def ask(key, text):
            holder = {"ev": threading.Event(), "ans": False}; self.q.put(("ask", text, holder)); holder["ev"].wait(); return holder["ans"]
        def run():
            try: box["r"] = SC.music_apply(self.usb, mode, wav, ask=ask, progress=lambda fr, label: box.__setitem__("p", (fr, label)), stop=self.stop)
            except BaseException as e:                              # noqa: reported in the window's thread, below
                box["r"] = {"status": "error", "message": f"Something went wrong: {e}"}
        self.worker = threading.Thread(target=run, daemon=True); self.worker.start()
        def poll():
            if self.worker.is_alive():
                if "p" in box: self.hint.configure(text=f"{box['p'][1]}... {int(100 * box['p'][0])}%")
                self.root.after(60, poll); return
            self.busy = False; r = self.music_result = box["r"]; st = r["status"]
            if st in ("installed", "same"):
                self.music_done = st == "installed"; self.music_mode = "keep"; self.music_file = None; self.music_lines = []; self.music_err = ""
            elif st == "error" and mode == "own": self.music_err = r["message"]
            elif r.get("message"): self.info(r["message"])
            self.show(S_MUSIC)
        poll()

    # ---------------------------------------------------------------- 6. artwork choice
    def p_artwork(self):
        self.head("Choose your artwork", "Cover artwork makes your library look like a shelf of game boxes. Artwork comes from Libretro's free thumbnail collection.")
        n = sum(len(v) for v in SC.art_games(self.usb).values())
        opts = [("mine", "Only my games", f"Downloads covers for the {n:,} game(s) on the drive. The smallest download. Run Setup again after adding games.", "RECOMMENDED"),
                ("all", "Complete collection", "Downloads covers for every game of each system (several GB). Games you add later already have their cover.", None),
                ("local", "My own images", "Uses a folder of images on this PC, named like the games. No internet needed.", None),
                ("skip", "No artwork for now", "LUAp0rt shows plain covers with the game's name. You can add artwork later.", None)]
        self.art_cards = {}
        for key, title, desc, badge in opts:
            ch = Choice(self.body, key, title, desc, self.pick_art, badge); ch.pack(fill="x", pady=4); self.art_cards[key] = ch
        self.art_extra = tk.Frame(self.body, bg=BG); self.art_extra.pack(fill="x", pady=6)
        self.pick_art(self.art_mode if (n or self.art_mode != "mine") else "all")
    def pick_art(self, key):
        self.art_mode = key
        for k, ch in self.art_cards.items(): ch.select(k == key)
        for w in self.art_extra.winfo_children(): w.destroy()
        ok, hint = True, ""
        if key == "mine":                                         # one tick box per system that has games on the drive
            games = SC.art_games(self.usb); row = tk.Frame(self.art_extra, bg=BG); row.pack(fill="x", pady=(0, 4))
            tk.Label(row, text="Systems:", bg=BG, fg=SOFT, font=(FONT, 9)).pack(side="left", padx=(0, 8))
            for s in SC.art_systems():
                k = len(games.get(s["id"], []))
                if not k: continue
                v = self.art_sys.setdefault(s["id"], tk.BooleanVar(value=True))
                note = " - PC only" if s.get("status") == "prepare" else ""
                tk.Checkbutton(row, text=f"{s['name']} ({k:,}){note}", variable=v, command=lambda: self.pick_art("mine"), bg=BG, fg=SOFT, selectcolor=PANEL,
                               activebackground=BG, activeforeground=TEXT, font=(FONT, 9), highlightthickness=0, bd=0).pack(side="left", padx=(0, 12))
        if key in ("mine", "all"):
            tk.Checkbutton(self.art_extra, text="Also include screenshots and title screens (a bigger download)", variable=self.kind_all, bg=BG, fg=SOFT, selectcolor=PANEL,
                           activebackground=BG, activeforeground=TEXT, font=(FONT, 9), highlightthickness=0, bd=0).pack(anchor="w")
            tk.Checkbutton(self.art_extra, text="Also make the large page backgrounds (about 1 MB per game on the drive)", variable=self.hero, bg=BG, fg=SOFT, selectcolor=PANEL,
                           activebackground=BG, activeforeground=TEXT, font=(FONT, 9), highlightthickness=0, bd=0).pack(anchor="w")
        if key == "all":
            tk.Checkbutton(self.art_extra, text="Every region, including Japan, betas and prototypes (default: USA + World retail games)", variable=self.sel_all, bg=BG, fg=SOFT,
                           selectcolor=PANEL, activebackground=BG, activeforeground=TEXT, font=(FONT, 9), highlightthickness=0, bd=0).pack(anchor="w")
        if key == "local":
            for s in SC.supported():
                row = tk.Frame(self.art_extra, bg=BG); row.pack(fill="x", pady=2)
                Pill(row, f"{s['name']} images...", lambda s=s: self.pick_art_dir(s), width=250, height=32).pack(side="left")
                tk.Label(row, text=self.art_dirs.get(s["id"], "no folder chosen"), bg=BG, fg=SOFT if s["id"] in self.art_dirs else DIM, font=(FONT, 9)).pack(side="left", padx=10)
            ok = bool(self.art_dirs); hint = "" if ok else "Choose at least one image folder"
        if key == "mine":
            games = SC.art_games(self.usb)
            if not sum(len(v) for v in games.values()): ok, hint = False, "There are no games on the drive yet"
            elif not self.chosen_systems(): ok, hint = False, "Tick at least one system"
        self.next.set("Skip artwork" if key == "skip" else "Next", ok); self.hint.configure(text=hint)
    def chosen_systems(self):
        """the ticked systems that have games on the drive (a system never shown counts as ticked)"""
        games = SC.art_games(self.usb)
        return [s["id"] for s in SC.art_systems() if games.get(s["id"]) and self.art_sys.get(s["id"], tk.BooleanVar(value=True)).get()]
    def pick_art_dir(self, s, path=None):
        p = path or filedialog.askdirectory(title=f"Choose the folder with your {s['name']} images", parent=self.root)
        if p: self.art_dirs[s["id"]] = os.path.normpath(p); self.pick_art("local")

    # ---------------------------------------------------------------- 7. make + install
    def p_install(self):
        if self.art_mode == "skip": self.result = {"status": "skipped", "message": "", "installed": [], "plans": []}
        what = {"mine": "artwork for the games on the drive", "all": "the complete artwork collection", "local": "artwork from your own images", "skip": ""}[self.art_mode]
        if self.result is None:
            self.head("Make and install the artwork", f"Setup will make {what} and copy the pack(s) to {self.usb}. You are asked before anything is downloaded or replaced.", "Start")
        self.status = self.text(self.body, "Ready." if self.result is None else "", TEXT, 11, True, (2, (6, 2)))
        self.pbar = tk.Canvas(self.body, height=14, bg=PANEL, highlightthickness=1, highlightbackground=EDGE); self.pbar.pack(fill="x", pady=(4, 2))
        self.plabel = self.text(self.body, "", SOFT, 9, False, (2, (0, 6)))
        box = tk.Frame(self.body, bg=PANEL, highlightthickness=1, highlightbackground=EDGE); box.pack(fill="both", expand=True, pady=4)
        self.log = tk.Text(box, bg=PANEL, fg=SOFT, font=("Consolas", 9), bd=0, highlightthickness=0, wrap="word", height=10, state="disabled", padx=10, pady=8)
        self.log.pack(fill="both", expand=True)
        self.cancel_btn = Pill(self.body, "Cancel", self.cancel, width=110, height=34); self.cancel_btn.pack(anchor="e", pady=6); self.cancel_btn.set(enabled=False)
        if self.result is not None: self.finish(self.result)
    def log_line(self, s):
        self.log.configure(state="normal"); self.log.insert("end", s + "\n"); self.log.see("end"); self.log.configure(state="disabled")
    def progress(self, done, total, label):
        self.pbar.delete("all"); w = max(1, self.pbar.winfo_width())
        self.pbar.create_rectangle(0, 0, int(w * done / max(1, total)), 16, fill=GLOW, outline="")
        self.plabel.configure(text=f"{label}   {done:,} of {total:,}" if total > 1 else label)
    def start_install(self):
        self.stop.clear(); self.next.set("Working...", False); self.back.set(enabled=False); self.cancel_btn.set(enabled=True); self.plans = []; self.last_result = None
        kind = "all" if self.kind_all.get() else "bx"; mode, usb, dirs, sel = self.art_mode, self.usb, dict(self.art_dirs), ("all" if self.sel_all.get() else "usa-world")
        chosen = self.chosen_systems() if mode == "mine" else None; hero = bool(self.hero.get()) and mode in ("mine", "all")
        def ask(key, text):
            holder = {"ev": threading.Event(), "ans": False}; self.q.put(("ask", text, holder)); holder["ev"].wait(); return holder["ans"]
        def run():
            try: r = SC.artwork(usb, mode, kind, ev=lambda k, **d: self.q.put((k, d)), ask=ask, stop=self.stop, sel=sel, art_dirs=dirs, systems=chosen, hero=hero)
            except Exception as e:                                  # noqa
                r = {"status": "error", "message": f"Something went wrong: {e}", "installed": [], "plans": [], "trace": traceback.format_exc()}
            self.q.put(("done", r))
        self.worker = threading.Thread(target=run, daemon=True); self.worker.start()
    def cancel(self):
        self.stop.set(); self.status.configure(text="Cancelling..."); self.cancel_btn.set(enabled=False)
    def pump(self):
        try:
            while True:
                item = self.q.get_nowait(); kind = item[0]
                if kind == "ask": item[2]["ans"] = self.confirm(item[1]); item[2]["ev"].set()
                elif kind == "done": self.result = item[1]; self.finish(item[1])
                elif self.step == S_INSTALL:
                    d = item[1]
                    if kind == "status": self.status.configure(text=d["text"]); self.log_line(d["text"])
                    elif kind == "log": self.log_line("  " + d["text"])
                    elif kind == "progress": self.progress(d["done"], d["total"], d["label"])
                    elif kind == "plan": self.plans.append(d["plan"]); self.plan_line(d["plan"])
                    elif kind == "installed": self.log_line(f"  On the drive: {d['path']}")
        except queue.Empty:
            pass
        self.root.after(80, self.pump)
    def plan_line(self, p):
        if p["mode"] != "mine": self.log_line(f"  {p['name']}: {p['n_games']:,} games in the collection; {p['to_download']:,} image(s) to download"); return
        c = p["counts"]; n = len(p["rows"])
        self.log_line(f"  {p['name']}: artwork found for {n - c['none']:,} of your {n:,} games" + (f" ({c['close']:,} by a close name -- worth a look)" if c["close"] else ""))
        for rom, art, how, alts in p["rows"]:
            if art is None: self.log_line(f"      no artwork: {rom}")
            elif how == "close": self.log_line(f"      close name: {rom}  ->  {art}")
    def finish(self, r):
        if self.step != S_INSTALL: return
        self.cancel_btn.set(enabled=False); self.back.set(enabled=True)
        st = r["status"]; self.last_result = r
        if st == "ok":
            prep = r.get("prepared") or []
            self.head("Artwork installed", f"{len(r['installed'])} artwork pack(s) are on {self.usb}." + (f" {len(prep)} more prepared on this PC only." if prep else ""), "Next"); self.status.configure(text="Done.", fg=GOOD); self.progress(1, 1, "")
            self.log_line(""); self.log_line("SUMMARY")
            for sm in r.get("summary", []):
                self.log_line(f"  {sm['name']}: covers for {sm['with_art']:,} of your {sm['games']:,} games")
                if sm["none"]: self.log_line("      no artwork in the catalogue (plain covers): " + "; ".join(sm["none"][:6]) + (f"; and {len(sm['none']) - 6} more" if len(sm["none"]) > 6 else ""))
                if sm["close"]: self.log_line("      matched by a close name: " + "; ".join(f"{a} -> {b}" for a, b in sm["close"][:4]) + (f"; and {len(sm['close']) - 4} more" if len(sm["close"]) > 4 else ""))
                if sm["shared"]: self.log_line("      share a cover with another game (same first 60 characters): " + "; ".join(sm["shared"][:4]))
            if r.get("log_file"): self.log_line(f"  Full details: {r['log_file']}")
        elif st == "skipped":
            self.head("No artwork for now", "You chose to continue without artwork. You can run Setup again at any time to add it.", "Next"); self.status.configure(text="Skipped.", fg=SOFT)
        elif st == "nothing":
            self.head("Nothing to install", r["message"], "Next"); self.status.configure(text=r["message"], fg=WARN)
        else:
            self.head("Artwork was not installed" if st == "error" else "Stopped", r["message"], "Try again")
            self.status.configure(text="Not installed." if st == "error" else "Stopped.", fg=BAD if st == "error" else WARN); self.result = None
            self.skip_btn = Pill(self.body, "Continue without artwork", lambda: self.show(S_CHECK), width=230, height=34); self.skip_btn.pack(anchor="w")
        if r.get("trace"): self.log_line(r["trace"])

    # ---------------------------------------------------------------- 8. check
    def p_check(self):
        ready, items = SC.verify(self.usb)
        self.head("Check the drive", f"This is what LUAp0rt will find on {self.usb}.", "Finish" if ready else "Finish anyway",
                  hint="" if ready else "Something needs attention (marked ✕)")
        c = self.card()
        tk.Frame(c, bg=PANEL, height=6).pack()
        for level, text in items: self.bullet(c, level, text)
        tk.Frame(c, bg=PANEL, height=8).pack()
        Pill(self.body, "Check again", lambda: self.show(S_CHECK), width=140, height=34).pack(anchor="w", pady=8)
        self.ready = ready

    # ---------------------------------------------------------------- 9. done
    def p_done(self):
        ready, items = SC.verify(self.usb)
        self.head("Your drive is ready" if ready else "Setup finished with open points",
                  "" if ready else "Something still needs attention: go Back to the Check page to see what (marked \u2715).", "Close", back=True)
        c = self.card()
        self.text(c, "What to do next", TEXT, 12, True, (14, (14, 4)))
        for i, s in enumerate(("Safely eject the USB drive from this PC (the 'Safely Remove Hardware' icon in the taskbar).",
                               "Plug the drive into a USB port of your PS5.",
                               "Start LUAp0rt from your PC (Start_LUAp0rt.bat). The drive holds your games and LUAp0rt's files; it does not start LUAp0rt by itself.",
                               "Your games appear in the library with their covers."), 1):
            self.bullet(c, "info", f"{i}.  {s}")
        tk.Frame(c, bg=PANEL, height=8).pack()
        c2 = self.card()
        self.text(c2, "Later", TEXT, 11, True, (14, (12, 2)))
        self.bullet(c2, "info", "Added more games? Run LUAp0rt Setup again and choose 'Only my games': only the new covers are downloaded.")
        self.bullet(c2, "info", "Your game saves are on the console. With automatic backups on, LUAp0rt keeps copies on this drive. Setup never changes saves or backups.")
        self.bullet(c2, "info", "To turn automatic backups off or on again, run LUAp0rt Setup and go to the Prepare step.")
        tk.Frame(c2, bg=PANEL, height=8).pack()
        Pill(self.body, f"Open the {SC.parent_name()} folder", lambda: self.open_path(self.usb), width=200, height=34).pack(anchor="w", pady=8)

# ---------------------------------------------------------------- scripted run (testing the real window)
def autotest(app, root, work):
    """drives the real window through every step against the stand-in drive in <work>; saves a screenshot per page"""
    shots = os.path.join(work, "shots"); os.makedirs(shots, exist_ok=True); log = {"steps": []}
    def shot(name):
        root.update_idletasks(); root.update(); time.sleep(0.25); root.update()
        try:
            from PIL import ImageGrab
            x, y, w, h = root.winfo_rootx(), root.winfo_rooty(), root.winfo_width(), root.winfo_height()
            try: im = ImageGrab.grab(bbox=(x, y, x + w, y + h))
            except OSError:                                          # S6: a locked screen gives no screen picture; the window draws itself into one
                import ctypes
                im = ImageGrab.grab(window=ctypes.windll.user32.GetParent(root.winfo_id()) or root.winfo_id())
            im.save(os.path.join(shots, name + ".png"))
        except Exception as e: log.setdefault("shot_errors", []).append(str(e))      # noqa
        log["steps"].append(name)
    def wait(cond, secs=180):
        t0 = time.time()
        while not cond() and time.time() - t0 < secs: root.update(); time.sleep(0.05)
        return cond()
    scenario = os.environ.get("LUAPORT_SETUP_AUTOTEST_SCENARIO", "full")
    try:
        root.lift(); root.attributes("-topmost", True); root.update()
        if scenario == "nodrive":                                  # no USB drive; the PC's own drive is refused; a folder is accepted
            app.go_next(); shot("n1_no_drive"); log["next_disabled_without_drive"] = not app.next.enabled
            app.pick_folder(os.path.join(work, "fakeC")); shot("n2_system_drive_refused"); log["system_drive_refused"] = app.usb is None and not app.next.enabled
            app.pick_folder(os.path.join(work, "USB_STANDIN")); shot("n3_folder_chosen"); log["folder_accepted"] = app.usb is not None and app.next.enabled
            json.dump(log, open(os.path.join(work, "result_nodrive.json"), "w"), indent=1); root.destroy(); return
        if scenario == "pick":                                      # the drive page alone: each choice -> where Setup would work, or why not
            app.go_next(); log["picks"] = []
            for i, item in enumerate(x for x in os.environ.get("LUAPORT_SETUP_AUTOTEST_PICKS", "").split(";") if x):
                kind, path = item.split(":", 1)
                if kind == "drive": app.pick_drive(path)
                else: app.pick_folder(path)
                shot(f"p{i + 1}_{kind}"); log["picks"].append({"kind": kind, "path": path, "usb": app.usb, "next": app.next.enabled, "note": app.drive_note.cget("text"), "hint": app.hint.cget("text")})
            if os.environ.get("LUAPORT_SETUP_AUTOTEST_PICK_PREPARE") == "1" and app.usb:   # then the Prepare page for the last good choice
                app.go_next(); log["backup_before"] = SC.backup_state(app.usb)["state"]
                if os.environ.get("LUAPORT_SETUP_AUTOTEST_BACKUP") == "untick": app.want_backup.set(False)
                shot("p_prepare_before"); app.do_prepare(); wait(lambda: not app.busy, 120); shot("p_prepare_after")
                log["prepared"] = app.usb; log["prepare_title"] = app.title.cget("text"); log["backup_after_prepare"] = SC.backup_state(app.usb)["state"]
                log["next_enabled_after_prepare"] = app.next.enabled
                if os.environ.get("LUAPORT_SETUP_AUTOTEST_BACKUP") == "toggle":
                    app.backup_off(); shot("p_backup_off"); log["backup_after_off"] = SC.backup_state(app.usb)["state"]; log["next_enabled_when_off"] = app.next.enabled
                    app.backup_on(); shot("p_backup_on"); log["backup_after_on"] = SC.backup_state(app.usb)["state"]
                app.show(S_CHECK); shot("p_check"); log["check_ready"] = getattr(app, "ready", None)
            json.dump(log, open(os.path.join(work, "result_pick.json"), "w"), indent=1); root.destroy(); return
        if scenario == "artpage":                                   # EXPERIMENTAL: the artwork page's system tick boxes and page-background box
            app.go_next(); app.pick_folder(os.environ["LUAPORT_SETUP_AUTOTEST_FOLDER"]); log["usb"] = app.usb
            app.show(S_ARTWORK); app.pick_art("mine"); shot("a1_artwork_all_systems")
            log["games"] = {k: len(v) for k, v in SC.art_games(app.usb).items()}; log["chosen_default"] = app.chosen_systems(); log["next_default"] = app.next.enabled
            app.art_sys["gba"].set(False); app.art_sys["snes"].set(False); app.hero.set(True); app.pick_art("mine"); shot("a2_playstation_and_n64_with_backgrounds")
            log["chosen_ps1_n64"] = app.chosen_systems(); log["hero"] = bool(app.hero.get())
            for v in app.art_sys.values(): v.set(False)
            app.pick_art("mine"); shot("a3_nothing_ticked"); log["next_none"] = app.next.enabled; log["hint_none"] = app.hint.cget("text")
            json.dump(log, open(os.path.join(work, "result_artpage.json"), "w"), indent=1); root.destroy(); return
        if scenario == "offline":                                   # the catalogue cannot be reached: a clear message, the drive unchanged, a way on
            app.go_next(); app.pick_drive(SC.drives()[0]["root"]); app.go_next(); app.go_next(); app.go_next(); app.go_next(); app.pick_art("mine"); app.go_next(); app.go_next()
            wait(lambda: not (app.worker and app.worker.is_alive()) and app.title.cget("text") != "Make and install the artwork", 120); shot("o1_offline_error")
            log["title"] = app.title.cget("text"); log["message"] = app.sub.cget("text"); log["can_retry"] = app.next.text == "Try again" and app.next.enabled
            json.dump(log, open(os.path.join(work, "result_offline.json"), "w"), indent=1); root.destroy(); return
        if scenario == "tour":                                      # v1.0: every page of a prepared stand-in drive, one screenshot each (nothing is installed or downloaded)
            shot("t1_welcome"); app.go_next(); app.pick_folder(os.environ["LUAPORT_SETUP_AUTOTEST_FOLDER"]); shot("t2_drive")
            if not all(os.path.isdir(SC.rel(app.usb, r)) for r, _ in SC.layout()):
                app.go_next(); shot("t3_prepare_before"); app.do_prepare(); wait(lambda: not app.busy, 120)
            pages = {}
            for name, step in (("t3_prepare", S_PREPARE), ("t4_games", S_GAMES), ("t5_music", S_MUSIC), ("t6_artwork", S_ARTWORK), ("t8_check", S_CHECK), ("t9_done", len(STEPS) - 1)):
                app.show(step); shot(name)
                pages[name] = {"title": app.title.cget("text"), "hint": app.hint.cget("text"), "hint_colour": app.hint.cget("fg"), "next": app.next.text, "next_enabled": app.next.enabled,
                               "scrolls": app.vbar.needed(), "fits": app.fits(), "bar_visible": app.next.winfo_rooty() + app.next.winfo_height() <= root.winfo_rooty() + root.winfo_height()}
            app.show(S_GAMES); root.update(); root.focus_force(); root.event_generate("<Return>"); root.update(); pages["enter_from_games"] = app.step
            root.event_generate("<Escape>"); root.update(); pages["escape_back"] = app.step
            log["pages"] = pages; log["usb"] = app.usb
            json.dump(log, open(os.path.join(work, "result_tour.json"), "w"), indent=1); root.destroy(); return
        if scenario == "import":                                    # v1.0: Add Files / Add Folder against a stand-in drive, with a responsiveness probe
            app.go_next(); app.pick_folder(os.environ["LUAPORT_SETUP_AUTOTEST_FOLDER"]); log["usb"] = app.usb; shot("i0_drive_chosen")
            log["add_more_offered"] = False
            if not all(os.path.isdir(SC.rel(app.usb, r)) for r, _ in SC.layout()):
                app.go_next(); app.do_prepare(); wait(lambda: not app.busy, 120)
            app.show(S_GAMES); shot("i1_games_before"); runs = []
            for k, item in enumerate(x for x in os.environ.get("LUAPORT_SETUP_AUTOTEST_IMPORTS", "").split(";") if x):
                kind, arg = item.split(":", 1); cancel_at = None; real_free = None
                if kind.startswith("cancel"): cancel_at = float(kind[6:] or 0.3); kind = "folder"
                if kind == "nospace": real_free = SC.USB.free_bytes; SC.USB.free_bytes = lambda u: 4096; kind = "folder"     # a drive with 4 KB free
                if kind == "files": app.add_games(None, arg.split("|"))
                elif kind == "retry": app.retry_import()
                else: app.add_folder_dialog(arg)
                seen = {"mid": False, "frac": 0.0, "scan": False}; gap = 0.0; last = time.time(); t_end = last + 900; loops = 0
                while app.busy and time.time() < t_end:            # one pass = one round of the window's event loop: its longest pass is the longest "freeze"
                    root.update(); now = time.time(); gap = max(gap, now - last); last = now; loops += 1
                    st = app.imp or {}
                    if st.get("phase") == "scan": seen["scan"] = True
                    if st.get("total"):
                        fr = st.get("done", 0) / max(1, st["total"]); seen["frac"] = max(seen["frac"], fr)
                        if not seen["mid"] and fr >= 0.25: seen["mid"] = True; seen["line"] = app.imp_line.cget("text"); seen["sub"] = app.imp_line.cget("text"); shot(f"i{k + 2}_progress"); last = time.time()
                        if cancel_at is not None and fr >= cancel_at and not app.stop.is_set(): app.cancel_import()
                    time.sleep(0.004)
                if real_free is not None: SC.USB.free_bytes = real_free
                shot(f"i{k + 2}_result"); r = app.import_result or {}
                runs.append({"request": item, "status": r.get("status"), "copied": len(r.get("copied", [])), "by_system": r.get("copied_by_system"), "failed": r.get("failed"),
                             "left": len(r.get("left", [])), "cancelled": r.get("cancelled"), "stopped": r.get("stopped"), "message": r.get("message"),
                             "report": {a: (len(b) if isinstance(b, list) else b) for a, b in (r.get("report") or {}).items()},
                             "longest_pause_ms": round(gap * 1000), "loop_passes": loops, "saw_progress": seen["mid"], "progress_line": seen.get("line"), "progress_sub": seen.get("sub"),
                             "next_enabled_after": app.next.enabled, "busy_after": app.busy})
            log["runs"] = runs; log["asked"] = app.asked; log["scale"] = SCALE; log["window"] = [root.winfo_width(), root.winfo_height()]
            log["screen"] = [root.winfo_screenwidth(), root.winfo_screenheight()]
            log["bar_visible"] = app.next.winfo_rooty() + app.next.winfo_height() <= root.winfo_rooty() + root.winfo_height() and app.next.winfo_rootx() + app.next.winfo_width() <= root.winfo_rootx() + root.winfo_width()
            log["page_scrolls"] = app.vbar.needed(); log["drive_box"] = ""; log["fits"] = app.fits()
            log["sidebar_visible"] = True; log["result_title"] = list(app.import_lines[:1])
            json.dump(log, open(os.path.join(work, "result_import.json"), "w"), indent=1); root.destroy(); return
        shot("1_welcome"); app.go_next()
        shot("2_drive_list")
        folder = os.environ.get("LUAPORT_SETUP_AUTOTEST_FOLDER")                   # "Use a folder instead" with this folder
        if folder: app.pick_folder(folder)
        else: app.pick_drive(SC.drives()[0]["root"])
        shot("2_drive_chosen"); log["usb"] = app.usb; log["drive_note"] = app.drive_note.cget("text")
        if app.usb is None: raise RuntimeError("the drive was refused: " + log["drive_note"])
        app.go_next()
        log["backup_before"] = SC.backup_state(app.usb)["state"]
        if os.environ.get("LUAPORT_SETUP_AUTOTEST_BACKUP") == "untick": app.want_backup.set(False)
        shot("3_prepare_before"); app.do_prepare(); wait(lambda: not app.busy, 120); shot("3_prepare_after")
        log["backup_after_prepare"] = SC.backup_state(app.usb)["state"]
        if os.environ.get("LUAPORT_SETUP_AUTOTEST_BACKUP") == "toggle":
            app.backup_off(); shot("3_backup_off"); log["backup_after_off"] = SC.backup_state(app.usb)["state"]
            app.backup_on(); shot("3_backup_on"); log["backup_after_on"] = SC.backup_state(app.usb)["state"]
        if os.environ.get("LUAPORT_SETUP_AUTOTEST_REPLACE_ASSETS") == "1": app.replace_assets(); wait(lambda: not app.busy, 120); shot("3_prepare_replace_asked")
        app.go_next()
        shot("4_games_empty")
        for s in SC.supported():
            d = os.path.join(work, "pc_roms", s["id"])
            if os.path.isdir(d): app.add_games(s, [os.path.join(d, f) for f in sorted(os.listdir(d))]); wait(lambda: not app.busy, 600)
        bios = os.path.join(work, "pc_roms", "gba_bios.bin")
        if os.path.exists(bios): app.add_bios(SC.CFG["sys"]["gba"], bios)
        shot("4_games_added"); app.go_next()
        shot("5_music"); music = os.environ.get("LUAPORT_SETUP_AUTOTEST_MUSIC", "")
        if music:
            if music in ("default", "none"): app.pick_music(music)
            else: app.pick_music("own"); app.pick_music_file(music)
            shot("5_music_chosen"); log["music_wanted"] = app.music_wanted(); log["music_error"] = app.music_err
            if app.music_wanted(): app.go_next(); wait(lambda: not app.busy, 300); shot("5_music_done")
            log["music"] = {k: v for k, v in (app.music_result or {}).items() if k in ("status", "message")}
            if app.music_wanted() or app.music_mode == "own": app.pick_music("keep")       # declined or not usable: go on with what is on the drive
        app.go_next()
        shot("6_artwork_choice"); app.pick_art("mine"); app.go_next()
        shot("7_install_ready"); app.go_next()
        wait(lambda: app.plans != [] or app.result is not None, 60); shot("7_install_working")
        log["finished"] = wait(lambda: app.last_result is not None and not (app.worker and app.worker.is_alive()))
        shot("7_install_done"); log["result"] = {k: v for k, v in (app.last_result or {}).items() if k in ("status", "message", "installed", "built")}
        if app.result is None: app.show(S_CHECK)                          # declined or failed: the "Continue without artwork" button
        else: app.go_next()
        shot("8_check"); log["ready"] = getattr(app, "ready", None); log["asked"] = app.asked
        app.go_next(); shot("9_done")
    except Exception:
        log["error"] = traceback.format_exc()
    json.dump(log, open(os.path.join(work, "result.json"), "w"), indent=1)
    root.destroy()

def main():
    global SCALE
    try:
        import ctypes
        ctypes.windll.shcore.SetProcessDpiAwareness(1)                # crisp text on high-DPI screens
    except Exception:                                               # noqa
        pass
    root = tk.Tk()
    try:                                                            # the whole window follows the display scaling and always fits the screen: nothing scrolls
        forced = os.environ.get("LUAPORT_SETUP_SCALE")               # tests: lay the window out as at this display scaling
        SCALE = float(forced) if forced else min(3.0, max(1.0, root.winfo_fpixels("1i") / 96.0))
        SCALE = max(0.75, min(SCALE, (root.winfo_screenheight() - 90) / 660.0, (root.winfo_screenwidth() - 40) / 1000.0))
        root.tk.call("tk", "scaling", SCALE * 96.0 / 72.0)
    except Exception:                                               # noqa
        SCALE = 1.0
    app = App(root)
    if AUTOTEST: root.after(400, lambda: autotest(app, root, AUTOTEST))
    root.mainloop()

if __name__ == "__main__":
    try:
        main()
    except Exception:
        err = traceback.format_exc()
        try:
            d = os.path.join(os.environ.get("LOCALAPPDATA") or os.path.expanduser("~"), "LUAp0rt"); os.makedirs(d, exist_ok=True)
            open(os.path.join(d, "setup_error.log"), "w", encoding="utf-8").write(err)
            messagebox.showerror("LUAp0rt Setup", "LUAp0rt Setup could not start.\n\n" + err.splitlines()[-1] + f"\n\nDetails were saved in {d}\\setup_error.log")
        except Exception:                                           # noqa
            pass
        sys.exit(1)
