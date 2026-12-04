#!/usr/bin/env python3
"""LUAp0rt v1.0 frontend polish (Fable) -- the v1.0 interface pack: the RC1 pack with the new UI sounds (F2) and, when it
has been rendered, the music with the piano accompaniment (F3). PC only; nothing is sent; no console file is touched.

  base   experimental/n64_frontend/ui/out/luaport_assets.n64.pak  (the RC1 default pack; read only)
  in     audio/out/sfx/<name>.pcm        the eight sounds (audio/fv1_sfx.c)
         audio/out/music/music_ambient.pcm   the music, if present (audio/fv1_music.c); otherwise the base pack's music stays
  out    audio/out/luaport_assets.v1.pak

Every entry that is not replaced is copied byte for byte (fonts, tile art, backdrop). The four sounds the frontend already
plays keep their names; the four new ones are added after them; the music stays the last entry. Layout as mkassets.py:
16-byte header, 48-byte table entries, every blob on a 16-byte boundary.
    python3 -B make_pack_v1.py                  the v1.0 pack; also writes out/v1_pack_facts.json (the values Setup's
                                                systems.json needs when this pack becomes the standard one)
    python3 -B make_pack_v1.py --sounds-only    out/luaport_assets.v1_sounds_only.pak: the new sounds with the base pack's
                                                music (the rollback pack for the piano)"""
import hashlib, math, os, struct, sys

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__)); ROOT = os.path.normpath(os.path.join(HERE, "..", "..", ".."))
BASE = os.path.join(ROOT, "experimental", "n64_frontend", "ui", "out", "luaport_assets.n64.pak")
BASE_SHA = "d2e1ec0a"
SFX = os.path.join(HERE, "out", "sfx"); MUSIC = os.path.join(HERE, "out", "music", "music_ambient.pcm")
OUT = os.path.join(HERE, "out", "luaport_assets.v1.pak")
SOUNDS_ONLY = "--sounds-only" in sys.argv     # the F2 rollback pack: the new sounds, the base pack's music
if SOUNDS_ONLY: OUT = os.path.join(HERE, "out", "luaport_assets.v1_sounds_only.pak"); MUSIC = os.path.join(HERE, "out", "(not used)")
FACTS = os.path.join(HERE, "out", "v1_pack_facts.json")
HDR, ENT = struct.Struct("<4sIII"), struct.Struct("<16sIIIIIIII")
REPLACE = ["sfx_tick", "sfx_confirm", "sfx_back", "sfx_whoosh"]; NEW = ["sfx_enter", "sfx_home", "sfx_toggle", "sfx_exit"]
MAX_PACK = 25969152          # the largest pack size proven on hardware (the custom-music cap; systems.json ui_assets.music.max_pack_bytes)
DIRECT_FREE_NOW = 17912368   # direct memory free after all buffers with the 8,579,184 B pack (B_U1S2 hardware log, 2026-11-29)


def align16(n): return (n + 15) & ~15


def table(b):
    magic, ver, count, total = HDR.unpack_from(b, 0)
    assert magic == b"LPAK" and ver == 1 and total == len(b), "not a whole LUAp0rt pack"
    out = []
    for i in range(count):
        name, typ, w, h, off, size, param, res, pad = ENT.unpack_from(b, 16 + 48 * i)
        out.append({"name": name.split(b"\0")[0].decode("ascii"), "raw": name, "type": typ, "w": w, "h": h, "param": param, "res": res, "pad": pad, "data": b[off:off + size]})
    return out


def rest_signature(ents):
    """music_pack.rest_signature: a hash of everything except the music (how Setup recognises a standard pack)"""
    h = hashlib.sha256()
    for e in ents:
        if e["name"] == "music_ambient" and e["type"] == 4: continue
        h.update(e["raw"]); h.update(struct.pack("<IIIIII", e["type"], e["w"], e["h"], len(e["data"]), e["param"], e["res"])); h.update(e["data"])
    return h.hexdigest()


def measure(pcm):
    """frames, peak, rms (of full scale) and the share of energy above 4 kHz (one-pole high-pass), on the mono sum"""
    n = len(pcm) // 4; s = struct.unpack("<%dh" % (n * 2), pcm[:n * 4])
    a = math.exp(-2 * math.pi * 4000.0 / 48000.0); e = eh = 0.0; h = p = 0.0; pk = 0
    for i in range(n):
        l, r = s[2 * i], s[2 * i + 1]; pk = max(pk, abs(l), abs(r)); x = (l + r) / 65534.0
        h = a * (h + x - p); p = x; e += x * x; eh += h * h
    return n, pk / 32767.0, math.sqrt(e / max(n, 1)), 100.0 * eh / e if e else 0.0


def pcm_entry(name, data, loop):
    return {"name": name, "raw": name.encode("ascii").ljust(16, b"\0"), "type": 4, "w": 0, "h": 0, "param": loop, "res": 0, "pad": 0, "data": data}


def main():
    b = open(BASE, "rb").read()
    if not hashlib.sha256(b).hexdigest().startswith(BASE_SHA): sys.exit(f"the base pack is not {BASE_SHA}")
    ents = table(b); names = [e["name"] for e in ents]
    assert all(n in names for n in REPLACE) and names[-1] == "music_ambient" and not any(n in names for n in NEW), "the base pack is not laid out as expected"
    print(f"base pack {os.path.relpath(BASE, ROOT)}: {len(b):,} B, {len(ents)} entries, sha {hashlib.sha256(b).hexdigest()[:8]}, rest signature {rest_signature(ents)[:8]}")
    print(f"{'sound':12} {'':>4} {'frames':>7} {'ms':>5} {'peak':>6} {'rms':>7} {'>4 kHz':>7}")
    out = []
    for e in ents:
        if e["name"] in REPLACE:
            new = open(os.path.join(SFX, e["name"] + ".pcm"), "rb").read()
            for tag, d in (("old", e["data"]), ("new", new)):
                n, pk, rms, hf = measure(d); print(f"{e['name']:12} {tag:>4} {n:7} {1000 * n / 48000:5.0f} {pk:6.3f} {rms:7.4f} {hf:6.2f}%")
            out.append(pcm_entry(e["name"], new, 0))
            if e["name"] == REPLACE[-1]:
                for nm in NEW:
                    d = open(os.path.join(SFX, nm + ".pcm"), "rb").read(); n, pk, rms, hf = measure(d)
                    print(f"{nm:12} {'new':>4} {n:7} {1000 * n / 48000:5.0f} {pk:6.3f} {rms:7.4f} {hf:6.2f}%   (added)")
                    out.append(pcm_entry(nm, d, 0))
        elif e["name"] == "music_ambient" and os.path.isfile(MUSIC):
            m = open(MUSIC, "rb").read(); assert len(m) % 4 == 0 and len(m) >= 4
            print(f"music_ambient: {len(e['data']) // 4:,} frames ({len(e['data']) / 4 / 48000:.1f} s) -> {len(m) // 4:,} frames ({len(m) / 4 / 48000:.1f} s), from {os.path.relpath(MUSIC, ROOT)}")
            out.append(pcm_entry("music_ambient", m, 1))
        else:
            if e["name"] == "music_ambient": print(f"music_ambient: kept from the base pack ({len(e['data']) // 4:,} frames, {len(e['data']) / 4 / 48000:.1f} s)")
            out.append(e)
    off = align16(16 + 48 * len(out)); place = []
    for e in out: place.append(off); off = align16(off + len(e["data"]))
    total = off
    if total > MAX_PACK: sys.exit(f"the pack would be {total:,} B, above the {MAX_PACK:,} B proven on hardware")
    buf = bytearray(total); HDR.pack_into(buf, 0, b"LPAK", 1, len(out), total)
    for i, (e, o) in enumerate(zip(out, place)):
        ENT.pack_into(buf, 16 + 48 * i, e["raw"], e["type"], e["w"], e["h"], o, len(e["data"]), e["param"], e["res"], e["pad"]); buf[o:o + len(e["data"])] = e["data"]
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT + ".part", "wb") as f: f.write(buf)
    os.replace(OUT + ".part", OUT)
    back = table(bytes(buf)); same = [e["name"] for e, o in zip(back, out) if e["data"] == o["data"]]
    kept = [e["name"] for e in ents if e["name"] not in REPLACE and e["name"] != "music_ambient"]
    old = {e["name"]: e["data"] for e in ents}
    assert len(same) == len(out) and all(next(x for x in back if x["name"] == k)["data"] == old[k] for k in kept), "read-back mismatch"
    grow = total - len(b)
    print(f"wrote {os.path.relpath(OUT, ROOT)}: {total:,} B ({grow:+,} B), {len(out)} entries, sha {hashlib.sha256(buf).hexdigest()[:8]}, rest signature {rest_signature(back)[:8]}")
    print(f"  copied byte for byte: {len(kept)} entries ({', '.join(kept[:4])}, ...); read back: every entry as written")
    print(f"  size limit proven on hardware {MAX_PACK:,} B: {'within it' if total <= MAX_PACK else 'OVER'} ({100 * total / MAX_PACK:.0f} %); "
          f"direct memory left on the console (estimate from the hardware log): {(DIRECT_FREE_NOW - grow) / 1024:,.0f} KB of {DIRECT_FREE_NOW / 1024:,.0f} KB free today")
    if not SOUNDS_ONLY:
        import json
        def msha(es): return hashlib.sha256(next(e["data"] for e in es if e["name"] == "music_ambient")).hexdigest()
        def mrms(es):                                               # the level as LUAp0rt Setup measures a track: plain RMS over both channels, of 32767
            import array
            a = array.array("h"); a.frombytes(next(e["data"] for e in es if e["name"] == "music_ambient")); return math.sqrt(sum(x * x for x in a) / max(1, len(a)))
        facts = {"pack_file": os.path.basename(OUT), "pack_bytes": total, "pack_sha256": hashlib.sha256(buf).hexdigest(), "entries": len(out),
                 "rest_signature": rest_signature(back), "music_sha256": msha(back), "music_frames": len(next(e["data"] for e in back if e["name"] == "music_ambient")) // 4,
                 "base_pack_sha256": hashlib.sha256(b).hexdigest(), "base_pack_bytes": len(b), "base_rest_signature": rest_signature(ents), "base_music_sha256": msha(ents),
                 "music_rms": round(mrms(back), 1), "base_music_rms": round(mrms(ents), 1),
                 "console_direct_free_now": DIRECT_FREE_NOW, "console_direct_free_with_this_pack": DIRECT_FREE_NOW - grow, "proven_pack_limit": MAX_PACK}
        with open(FACTS, "wb") as f: f.write((json.dumps(facts, indent=1) + chr(10)).encode("utf-8"))
        print(f"  facts for Setup's systems.json: {os.path.relpath(FACTS, ROOT)}")


if __name__ == "__main__":
    main()
