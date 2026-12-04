#!/usr/bin/env python3
"""LUAp0rt background music -- the one place that turns a music file into LUAp0rt's interface pack.

LUAp0rt's frontend plays its menu music from ONE entry of the interface pack (assets/luaport_assets.pak,
entry "music_ambient": PCM, 16-bit, stereo, 48 kHz, looped). The console has no reader for a separate music
file, so custom music is made on the PC: this module reads a WAV file, converts it to that format and writes
a pack that is the standard pack with the music entry exchanged. Fonts, images and sounds are copied byte
for byte.

Used by LUAp0rt Setup, by Set_Background_Music.bat (music_menu.py) and by the tests. PC only.
No audio libraries: WAV in; the resampling arithmetic uses Pillow, which LUAp0rt's tools need anyway.

    python music_pack.py info  <pack> [<pack> ...]
    python music_pack.py make  --base <standard pack> --out <new pack> (--music track.wav | --silence)
    python music_pack.py default --base <standard pack> --out <new pack>     (developers: mkassets.py's synthesized track)
"""
import array, hashlib, json, math, operator, os, struct, sys

HERE = os.path.dirname(os.path.abspath(__file__))
with open(os.path.join(HERE, "..", "artpack", "systems.json"), encoding="utf-8") as _f:
    UI = json.load(_f)["device"]["ui_assets"]
MUSIC = UI["music"]
ENTRY = MUSIC["entry"]
SR = 48000                                   # the frontend's audio port: 48 kHz, 16-bit, stereo (audio_mix.c)
TYPE_PCM = 4
LOADER_MAX = UI.get("max_bytes", 64 << 20)   # assets.c load_pack refuses a pack above this
HDR = struct.Struct("<4sIII")
ENT = struct.Struct("<16sIIIIIIII")          # asset_entry_t, 48 bytes

class MusicError(Exception):
    """a problem with the chosen file or a pack, worded for the person at the PC"""

def align16(n): return (n + 15) & ~15

def mmss(seconds):
    s = int(round(seconds)); m, s = divmod(s, 60)
    return f"{m} min {s} s" if m and s else f"{m} min" if m else f"{s} s"

# ------------------------------------------------------------------ the pack
def read_table(path):
    """-> (entries in table order, total bytes). The same plausibility rules as the frontend's loader (assets.c)."""
    try:
        size = os.path.getsize(path)
        with open(path, "rb") as f: b = f.read(16 + 48 * 256)
    except OSError as e:
        raise MusicError(f"the pack could not be read ({e})")
    if len(b) < 16: raise MusicError("it is not a LUAp0rt pack")
    magic, ver, count, total = HDR.unpack_from(b, 0)
    if magic != b"LPAK" or ver != 1: raise MusicError("it is not a LUAp0rt pack")
    if not (0 < count <= 256) or total < 16 + 48 * count or total > LOADER_MAX: raise MusicError("its header is not plausible")
    if size < total: raise MusicError(f"it is incomplete ({size:,} of {total:,} bytes)")
    ents = []
    for i in range(count):
        name, typ, w, h, off, sz, param, res, pad = ENT.unpack_from(b, 16 + 48 * i)
        if off + sz > total: raise MusicError("an entry points outside the pack")
        ents.append({"raw_name": name, "name": name.split(b"\0")[0].decode("latin1"), "type": typ, "w": w, "h": h, "off": off, "size": sz,
                     "param": param, "reserved": res, "pad": pad})
    return ents, total

def _music_entry(ents):
    return next((e for e in ents if e["name"] == ENTRY and e["type"] == TYPE_PCM), None)

def _chunks(f, off, size, step=1 << 22):
    f.seek(off); left = size
    while left > 0:
        b = f.read(min(step, left))
        if not b: raise MusicError("the pack could not be read to its end")
        left -= len(b); yield b

def classify(path):
    """what music a pack holds -> {"kind", "seconds", "frames", "sha256", "label"}
    kind: 'default' (LUAp0rt's synthesized track) | 'custom' | 'earlier' (a recording older default packs carried) |
          'silent' (only zeros) | 'none' (no music entry)"""
    ents, _ = read_table(path); e = _music_entry(ents)
    if e is None or e["size"] < 4: return {"kind": "none", "seconds": 0.0, "frames": 0, "sha256": "", "label": ""}
    h = hashlib.sha256(); zero = True
    with open(path, "rb") as f:
        for b in _chunks(f, e["off"], e["size"]):
            h.update(b)
            if zero and b.count(0) != len(b): zero = False
    sha = h.hexdigest(); earlier = {x["sha256"]: x["label"] for x in MUSIC.get("earlier", [])}
    previous = {x["sha256"] for x in MUSIC.get("previous_defaults", [])}          # v1.0: LUAp0rt's own earlier default music (not the user's)
    kind = "silent" if zero else "default" if sha == MUSIC["default_sha256"] else "previous" if sha in previous else "earlier" if sha in earlier else "custom"
    return {"kind": kind, "seconds": e["size"] // 4 / SR, "frames": e["size"] // 4, "sha256": sha, "label": earlier.get(sha, ""), "loop": e["param"]}

def rest_signature(path):
    """a hash of everything in a pack EXCEPT the music: two packs with the same value differ in their music only"""
    ents, _ = read_table(path); h = hashlib.sha256()
    with open(path, "rb") as f:
        for e in ents:
            if e["name"] == ENTRY and e["type"] == TYPE_PCM: continue
            h.update(e["raw_name"]); h.update(struct.pack("<IIIIII", e["type"], e["w"], e["h"], e["size"], e["param"], e["reserved"]))
            for b in _chunks(f, e["off"], e["size"]): h.update(b)
    return h.hexdigest()

def _layout(ents, music_size):
    """offsets as mkassets.py lays a pack out: 16-byte header, the table, every blob on a 16-byte boundary"""
    off = align16(16 + 48 * len(ents)); out = []
    for e in ents:
        size = music_size if e.get("is_music") else e["size"]
        out.append((off, size)); off = align16(off + size)
    return out, off

def _with_music(ents):
    ents = [dict(e) for e in ents]; m = _music_entry(ents)
    if m is None:
        m = {"raw_name": ENTRY.encode("ascii").ljust(16, b"\0"), "name": ENTRY, "type": TYPE_PCM, "w": 0, "h": 0, "off": 0, "size": 0, "param": 1, "reserved": 0, "pad": 0}
        ents.append(m)
    m["is_music"] = True
    return ents

def max_music_bytes(base):
    """the longest music (bytes of 48 kHz stereo 16-bit) that keeps the pack within the size proven on hardware"""
    ents = _with_music(read_table(base)[0])
    _, fixed = _layout(ents, 0)
    return max(0, (MUSIC["max_pack_bytes"] - fixed) & ~15)

def max_music_seconds(base): return max_music_bytes(base) // 4 / SR

def build_pack(base, music, out, progress=None):
    """write <out> = the pack <base> with its music exchanged for <music> (bytes: 16-bit stereo 48 kHz frames).
    Everything else is copied byte for byte. Written as <out>.part and renamed, so a failure leaves no half pack.
    -> {"bytes", "sha256", "frames"}"""
    if len(music) < 4 or len(music) % 4: raise MusicError("the music data is not whole 16-bit stereo frames")
    ents = _with_music(read_table(base)[0])
    place, total = _layout(ents, len(music))
    if total > MUSIC["max_pack_bytes"]:
        raise MusicError(f"the track is too long for LUAp0rt ({mmss(len(music) // 4 / SR)}; the limit is {mmss(max_music_seconds(base))})")
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    part = out + ".part"; h = hashlib.sha256(); pos = 0
    try:
        with open(base, "rb") as fi, open(part, "wb") as fo:
            def put(b):
                nonlocal pos
                fo.write(b); h.update(b); pos += len(b)
            put(HDR.pack(b"LPAK", 1, len(ents), total))
            for e, (off, size) in zip(ents, place):
                put(ENT.pack(e["raw_name"], e["type"], e["w"], e["h"], off, size, 1 if e.get("is_music") else e["param"], e["reserved"], e["pad"]))
            for e, (off, size) in zip(ents, place):
                put(b"\0" * (off - pos))
                if e.get("is_music"): put(music)
                else:
                    for b in _chunks(fi, e["off"], e["size"]): put(b)
                if progress: progress(pos / total, "Writing the pack")
            put(b"\0" * (total - pos))
            fo.flush(); os.fsync(fo.fileno())
        if pos != total: raise MusicError("the pack was not written completely")
        os.replace(part, out)
    except BaseException:
        try:
            if os.path.exists(part): os.remove(part)
        except OSError:
            pass
        raise
    return {"bytes": total, "sha256": h.hexdigest(), "frames": len(music) // 4}

def silence():
    """music that is silent: one second of zeros, played by the same code path as any other track"""
    return bytes(4 * int(SR * MUSIC.get("silence_seconds", 1.0)))

# ------------------------------------------------------------------ reading a WAV file
_CODECS = {2: "ADPCM", 6: "A-law", 7: "mu-law", 17: "IMA ADPCM", 49: "GSM", 80: "MPEG", 85: "MP3", 255: "AAC", 353: "WMA", 354: "WMA", 0x674F: "Ogg Vorbis", 0xF1AC: "FLAC"}
_HOW = ("LUAp0rt reads WAV files. Convert the track to WAV first, for example with the free program Audacity "
        "(File > Export Audio > WAV, 16-bit), then choose the WAV file.")

def _sniff(head):
    if head[:3] == b"ID3" or (len(head) > 1 and head[0] == 0xFF and head[1] & 0xE0 == 0xE0): return "an MP3 file"
    if head[:4] == b"fLaC": return "a FLAC file"
    if head[:4] == b"OggS": return "an Ogg file"
    if head[4:8] == b"ftyp": return "an M4A, AAC or MP4 file"
    if head[:4] == b"FORM": return "an AIFF file"
    if head[:4] == b"RF64": return "an RF64 file (a WAV larger than 4 GB)"
    if head[:4] == b"\x30\x26\xb2\x75": return "a WMA file"
    return ""

def probe_wav(path, base=None):
    """look at a file without converting it -> a dict describing it, or MusicError saying in plain words why it cannot be used.
    base = the standard pack (sets the length limit); without it no limit is applied."""
    name = os.path.basename(path)
    try:
        size = os.path.getsize(path)
        with open(path, "rb") as f:
            head = f.read(12)
            if len(head) < 12: raise MusicError(f"{name} is empty or too short to be a music file.")
            if head[:4] != b"RIFF" or head[8:12] != b"WAVE":
                kind = _sniff(head)
                raise MusicError(f"{name} is {kind}. {_HOW}" if kind else f"{name} is not a WAV file, or it is damaged. {_HOW}")
            pos = 12; fmt = None; data = None
            while pos + 8 <= size:
                f.seek(pos); h = f.read(8)
                if len(h) < 8: break
                cid, csz = h[:4], struct.unpack("<I", h[4:])[0]
                if cid == b"fmt ": fmt = f.read(min(csz, 40))
                elif cid == b"data": data = (pos + 8, csz); break
                pos += 8 + csz + (csz & 1)
    except OSError as e:
        raise MusicError(f"{name} could not be read ({e}).")
    if fmt is None or len(fmt) < 16 or data is None: raise MusicError(f"{name} is damaged: it has no usable sound data. Export it again as a WAV file.")
    tag, ch, rate, _, block, bits = struct.unpack_from("<HHIIHH", fmt, 0)
    if tag == 0xFFFE and len(fmt) >= 26: tag = struct.unpack_from("<H", fmt, 24)[0]            # WAVE_FORMAT_EXTENSIBLE: the real format is in the sub-format
    if tag not in (1, 3):
        raise MusicError(f"{name} holds compressed sound ({_CODECS.get(tag, 'format ' + str(tag))}), not plain WAV sound. Export it as an uncompressed (PCM) WAV file, 16-bit.")
    is_float = tag == 3
    if (is_float and bits not in (32, 64)) or (not is_float and bits not in (8, 16, 24, 32)):
        raise MusicError(f"{name} uses {bits}-bit {'float' if is_float else 'PCM'} samples, which LUAp0rt Setup does not read. Export it as a 16-bit WAV file.")
    if ch not in (1, 2): raise MusicError(f"{name} has {ch} channels. LUAp0rt plays stereo: export the track as a stereo (2-channel) WAV file.")
    if not (4000 <= rate <= 384000) or block != ch * bits // 8: raise MusicError(f"{name} is damaged: its sound format is not plausible. Export it again as a WAV file.")
    off, declared = data; avail = max(0, size - off)
    if declared in (0, 0xFFFFFFFF): declared = avail                                             # written by a streaming tool: the sound runs to the end of the file
    if declared > avail:
        raise MusicError(f"{name} is incomplete: it should hold {declared:,} bytes of sound but only {avail:,} are there. Copy or export the file again.")
    frames = declared // block
    if frames < rate * MUSIC.get("min_seconds", 1.0):
        raise MusicError(f"{name} is too short ({frames / rate:.1f} s). Choose a track of at least {MUSIC.get('min_seconds', 1.0):g} second.")
    out_frames = frames * SR // rate
    limit = max_music_bytes(base) // 4 if base else out_frames
    if limit < SR: raise MusicError("this LUAp0rt folder's interface pack leaves no room for music.")
    p = {"path": path, "name": name, "rate": rate, "channels": ch, "bits": bits, "float": is_float, "block": block, "data_off": off, "frames": frames,
         "seconds": frames / rate, "out_frames": min(out_frames, limit), "limit_seconds": limit / SR, "trimmed": out_frames > limit}
    p["used_seconds"] = p["out_frames"] / SR
    return p

def describe(p):
    """plain sentences about a probed file, for the window and the menu"""
    khz = f"{p['rate'] / 1000:g} kHz"
    lines = [f"{p['name']}: {mmss(p['seconds'])}, {khz}, {'stereo' if p['channels'] == 2 else 'mono'}, {p['bits']}-bit{' float' if p['float'] else ''}."]
    if p["trimmed"]:
        lines.append(f"LUAp0rt's music can be up to {mmss(p['limit_seconds'])} long. The first {mmss(p['used_seconds'])} of your track are used and the end is faded out.")
    else:
        lines.append("The whole track is used. It repeats when it ends.")
    return lines

# ------------------------------------------------------------------ converting
def _lanczos():
    from PIL import Image
    return getattr(Image, "Resampling", Image).LANCZOS

def _fimage(a):
    from PIL import Image
    return Image.frombuffer("F", (len(a), 1), a.tobytes(), "raw", "F", 0, 1)

def _farray(im):
    a = array.array("f"); a.frombytes(im.tobytes()); return a

def _decode(raw, ch, bps, is_float):
    """interleaved little-endian samples -> one array('f') per channel, scaled to the 16-bit range"""
    fs = ch * bps; n = len(raw) // fs; out = []
    scale, offset = {1: (256.0, -32768.0), 2: (1.0, 0.0), 3: (1 / 65536.0, 0.0), 4: (32768.0, 0.0) if is_float else (1 / 65536.0, 0.0), 8: (32768.0, 0.0)}[bps]
    for c in range(ch):
        if bps == 3:                                              # 24-bit: place the three bytes above a zero byte -> 32-bit
            cb = bytearray(4 * n)
            for k in range(3): cb[k + 1::4] = raw[c * 3 + k::fs]
            code = "i"
        else:
            cb = bytearray(bps * n)
            for k in range(bps): cb[k::bps] = raw[c * bps + k::fs]
            code = {1: "B", 2: "h", 4: "f" if is_float else "i", 8: "d"}[bps]
        a = array.array(code); a.frombytes(bytes(cb))
        if sys.byteorder != "little" and a.itemsize > 1: a.byteswap()
        if code != "f": a = array.array("f", a)
        if (scale, offset) != (1.0, 0.0): a = _farray(_fimage(a).point(lambda v: v * scale + offset))
        out.append(a)
    return out

def _resample(a, x0, x1, n_out, rate):
    """one channel of one block to 48 kHz: Pillow's Lanczos filter along a 1-pixel-high float image (C speed).
    When the rate goes down the filter widens by itself, which removes what 48 kHz cannot carry.
    A source below 96 kHz is first raised by a whole factor; the second pass then removes most of the mirror
    frequencies the first one leaves (measured: 44.1 kHz music comes out about 30 dB cleaner than in one pass)."""
    im = _fimage(a); up = max(1, -(-96000 // rate))
    if up > 1: im = im.resize((len(a) * up, 1), _lanczos())
    return _farray(im.resize((n_out, 1), _lanczos(), box=(x0 * up, 0, x1 * up, 1)))

_sumsq = (lambda a: math.sumprod(a, a)) if hasattr(math, "sumprod") else (lambda a: sum(map(operator.mul, a, a)))

def _fade(a, k, at_end):
    """raised-cosine fade over k samples at the start (to full) or the end (to silence) of a channel"""
    n = len(a); k = min(k, n)
    for i in range(k):
        w = 0.5 - 0.5 * math.cos(math.pi * (i + 0.5) / k)
        j = n - 1 - i if at_end else i
        a[j] *= w

def _loop_jump(a):
    """(the step from the last sample back to the first, the largest ordinary step near both ends)"""
    k = min(64, len(a) // 2)
    local = max([abs(a[i + 1] - a[i]) for i in range(k - 1)] + [abs(a[i + 1] - a[i]) for i in range(len(a) - k, len(a) - 1)] or [0.0])
    return abs(a[0] - a[-1]), local

def _to_s16(left, right, gain):
    """two float channels -> interleaved 16-bit stereo bytes (uniform rounding, never beyond the 16-bit range)"""
    flip = bytes(i ^ 0x80 for i in range(256)); n = len(left); out = bytearray(4 * n)
    for c, a in enumerate((left, right)):
        ii = array.array("i"); ii.frombytes(_fimage(a).point(lambda v: v * gain + 32768.0).convert("I").tobytes())     # 0..65535 as 32-bit integers
        if sys.byteorder != "little": ii.byteswap()
        b = ii.tobytes()
        out[2 * c::4] = b[0::4]; out[2 * c + 1::4] = b[1::4].translate(flip)
    return bytes(out)

def convert(path, base=None, progress=None, stop=None, level=None):
    """a WAV file -> LUAp0rt's music format. Reads only as much of the file as LUAp0rt can use.
    -> {"pcm": bytes (16-bit stereo 48 kHz), "frames", "seconds", "trimmed", "gain_db", "fades", "probe"}"""
    p = probe_wav(path, base)
    level = MUSIC.get("level_match", True) if level is None else level
    rate, ch, bps, fs = p["rate"], p["channels"], p["bits"] // 8, p["block"]
    n_out, n_in = p["out_frames"], p["frames"]
    g = math.gcd(rate, SR); num, den = rate // g, SR // g                # input frames per output frame = num / den
    block = den * max(1, 8192 // den)                                    # whole ratio periods: block edges fall on whole input frames
    pad = 16 + 4 * max(1, -(-rate // SR))                                # more than the filter reaches
    left, right = array.array("f"), array.array("f")
    try:
        with open(path, "rb") as f:
            for o0 in range(0, n_out, block):
                if stop is not None and stop.is_set(): raise KeyboardInterrupt
                o1 = min(n_out, o0 + block)
                if rate == SR: i0, i1 = o0, o1
                else: i0, i1 = max(0, o0 * num // den - pad), min(n_in, -(-o1 * num // den) + pad)
                f.seek(p["data_off"] + i0 * fs); raw = f.read((i1 - i0) * fs)
                if len(raw) != (i1 - i0) * fs: raise MusicError(f"{p['name']} could not be read to its end. Copy or export the file again.")
                chans = _decode(raw, ch, bps, p["float"])
                if rate != SR: chans = [_resample(a, o0 * num / den - i0, o1 * num / den - i0, o1 - o0, rate) for a in chans]
                left.extend(chans[0]); right.extend(chans[-1])
                if progress: progress(0.8 * o1 / n_out, "Converting your music")
    except (OverflowError, ValueError, MemoryError) as e:
        raise MusicError(f"{p['name']} could not be converted ({e}). Export it again as a 16-bit WAV file.")
    peak = max(max(left), -min(left), max(right), -min(right)); ss = _sumsq(left) + _sumsq(right)
    if not (math.isfinite(peak) and math.isfinite(ss)): raise MusicError(f"{p['name']} is damaged: its sound data is not valid. Export it again as a 16-bit WAV file.")
    rms = math.sqrt(ss / (2 * len(left)))
    if peak < 4.0: raise MusicError(f"{p['name']} contains no sound. To have no music, choose 'No music' instead.")
    if progress: progress(0.85, "Setting the volume")
    # ---- the loop: a faded end if the track was shortened; no click where the end meets the start
    fades = "none"
    if p["trimmed"]:
        k = min(int(MUSIC.get("trim_fade_seconds", 3.0) * SR), len(left) // 4)
        _fade(left, k, True); _fade(right, k, True); fades = "fade-out"
    if any(j > 2 * loc + 2.0 for j, loc in (_loop_jump(left), _loop_jump(right))):
        k = SR // 100                                                    # 10 ms
        _fade(left, k, False); _fade(right, k, False)
        if not p["trimmed"]: _fade(left, k, True); _fade(right, k, True)
        fades = "fade-out + soft start" if p["trimmed"] else "soft ends"
    gain = min(4.0, max(0.25, MUSIC["reference_rms"] / rms)) if level and rms > 0 else 1.0
    gain = min(gain, 32766.0 / peak)
    pcm = _to_s16(left, right, gain)
    if progress: progress(0.95, "Setting the volume")
    return {"pcm": pcm, "frames": len(pcm) // 4, "seconds": len(pcm) // 4 / SR, "trimmed": p["trimmed"], "gain_db": 20 * math.log10(gain),
            "fades": fades, "probe": p, "peak": peak * gain, "rms": rms * gain}

def make_pack(base, out, kind, wav=None, progress=None, stop=None):
    """kind 'own' (wav = the user's file) or 'none' (silence) -> the new pack at <out>; returns what was made"""
    if kind == "own":
        c = convert(wav, base, progress, stop); music = c["pcm"]
        info = {"kind": "custom", "seconds": c["seconds"], "trimmed": c["trimmed"], "gain_db": c["gain_db"], "fades": c["fades"], "source": os.path.basename(wav)}
    elif kind == "none":
        music = silence(); info = {"kind": "silent", "seconds": len(music) // 4 / SR, "trimmed": False}
    else:
        raise ValueError(kind)
    if stop is not None and stop.is_set(): raise KeyboardInterrupt
    info.update(build_pack(base, music, out, (lambda fr, label: progress(0.95 + 0.05 * fr, label)) if progress else None)); info["path"] = out
    return info

# ------------------------------------------------------------------ command line
def main(argv=None):
    import argparse
    ap = argparse.ArgumentParser(description="LUAp0rt background music: inspect or make interface packs")
    sub = ap.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("info"); s.add_argument("packs", nargs="+")
    s = sub.add_parser("make"); s.add_argument("--base", required=True); s.add_argument("--out", required=True)
    s.add_argument("--music"); s.add_argument("--silence", action="store_true")
    s = sub.add_parser("default"); s.add_argument("--base", required=True); s.add_argument("--out", required=True)
    a = ap.parse_args(argv)
    try:
        if a.cmd == "info":
            for p in a.packs:
                c = classify(p)
                print(f"{p}\n  music: {c['kind']}" + (f" ({c['label']})" if c["label"] else "") + f", {mmss(c['seconds'])}, {c['frames']:,} frames, sha256 {c['sha256'] or '-'}\n"
                      f"  everything except the music: {rest_signature(p)[:32]}")
        elif a.cmd == "make":
            if bool(a.music) == bool(a.silence): raise MusicError("give either --music <file.wav> or --silence")
            r = make_pack(a.base, a.out, "own" if a.music else "none", a.music)
            print(f"wrote {r['path']}: {r['bytes']:,} bytes, music {mmss(r['seconds'])}" + (" (shortened)" if r.get("trimmed") else "") + f", sha256 {r['sha256']}")
        else:                                                           # the default pack's own track, straight from the asset generator
            if classify(a.base)["kind"] != "default":                   # v1.0: the default music is the standard pack's own track; it is not synthesized here
                raise MusicError("the default music is in LUAp0rt's standard pack: give that pack as --base")
            import shutil
            shutil.copyfile(a.base, a.out + ".part"); os.replace(a.out + ".part", a.out)
            print(f"wrote {a.out}: a copy of the standard pack (the default LUAp0rt music)")
    except MusicError as e:
        print(f"ERROR: {e}"); return 1
    return 0

if __name__ == "__main__":
    sys.exit(main())
