#!/usr/bin/env python3
"""LUAp0rt V1_C5: the PUBLIC parallel-n64 stage for the SoftRDP image (Claude Opus 5.5, 2026-11-30).

Extracts the pinned parallel-n64 archive (0b38167, the same file the private build uses) WITHOUT the
mupen64plus-video-angrylion/ directory (it is never written to disk), then applies the public core edits:

  P1  Makefile.common: the renderer slot keeps HAVE_THR_AL (libretro.c's software-renderer paths), but the three
      angrylion sources and HAVE_RDP_EMIT (the HLE emitter, built from the angrylion directory) are not added.
  P2  libretro/libretro.c: `#include "../mupen64plus-video-angrylion/vdac.h"` becomes `#include "luaport_sw_slot.h"`,
      a LUAp0rt header (written here) that declares the one thing libretro.c uses from it: the XRGB8888 pixel
      `struct rgba` of the `prescale` frame.

It also writes PUBLIC_ARCHIVE.txt (the list of archive members carried) so the public corresponding-source archive can be
regenerated from the pinned upstream archive minus that directory.

Usage: core_stage_pub.py --archive parallel-n64-0b38167.tar.gz --stage STAGE
"""
import argparse, gzip, hashlib, io, os, shutil, sys, tarfile

VSHA = "4648f566f3dfe6d89ef3f282d1d26d496975bc44ea0b73da3d7cdc62842722dc"
TSHA = "d5e9740d4b51ff73229729f57aad7834be3f02ec26c00974f42aa7d0dd57502f"
EXCLUDE = "parallel-n64/mupen64plus-video-angrylion"
SLOT_H = """/* LUAp0rt V1_C5 -- the software-renderer slot's pixel type for libretro.c (replaces the include of the old renderer's
 * vdac.h). libretro.c declares `extern struct rgba prescale[...]`, the slot's fallback XRGB8888 frame; the frame itself
 * is defined by the slot's renderer glue (v1_c5/n64/softrdp_glue/n64_softrdp.c). GPL-2.0-or-later (LUAp0rt). */
#ifndef LUAPORT_SW_SLOT_H
#define LUAPORT_SW_SLOT_H
#include <stdint.h>
#include <stdbool.h>
struct rgba { uint8_t b, g, r, a; };   /* XRGB8888, little-endian */
#endif
"""
EDITS = [
    ("P1", "Makefile.common",
     "### Angrylion's renderer ###\n"
     "SOURCES_C   += $(VIDEODIR_ANGRYLION)/parallel_al.c \\\n"
     "\t\t\t\t   $(VIDEODIR_ANGRYLION)/interface.c \\\n"
     "\t\t\t\t   $(VIDEODIR_ANGRYLION)/n64video.c\n"
     "HAVE_RDP_EMIT := 1\n",
     "### LUAp0rt V1_C5 (public): the software-renderer slot is served by SoftRDP, built outside this Makefile ###\n"),
    ("P2", "libretro/libretro.c",
     '#include "../mupen64plus-video-angrylion/vdac.h"\n',
     '#include "luaport_sw_slot.h"   /* LUAp0rt V1_C5: the slot\'s pixel type (SoftRDP) */\n'),
]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--archive", required=True); ap.add_argument("--stage", required=True)
    a = ap.parse_args()
    raw = open(a.archive, "rb").read()
    if hashlib.sha256(raw).hexdigest() != VSHA: sys.exit("FAIL: not the pinned parallel-n64 archive")
    tar = gzip.decompress(raw)
    if hashlib.sha256(tar).hexdigest() != TSHA: sys.exit("FAIL: archive content is not git archive 0b38167")
    if os.path.exists(a.stage): shutil.rmtree(a.stage)
    os.makedirs(a.stage)
    kept, dropped = [], 0
    with tarfile.open(fileobj=io.BytesIO(tar)) as t:
        members = []
        for m in t.getmembers():
            if m.name == EXCLUDE or m.name.startswith(EXCLUDE + "/"):
                dropped += 1; continue
            if not (m.name == "parallel-n64" or m.name.startswith("parallel-n64/")) or ".." in m.name.split("/"):
                sys.exit(f"FAIL: unexpected member {m.name}")
            members.append(m); kept.append(m.name)
        t.extractall(a.stage, members=members, filter="data")
    root = os.path.join(a.stage, "parallel-n64")
    if os.path.exists(os.path.join(root, "mupen64plus-video-angrylion")): sys.exit("FAIL: the angrylion directory was extracted")
    for tag, rel, old, new in EDITS:
        p = os.path.join(root, rel)
        s = open(p, encoding="latin-1").read()
        if s.count(old) != 1: sys.exit(f"FAIL: {tag} {rel}: expected 1 match, found {s.count(old)}")
        open(p, "w", encoding="latin-1", newline="").write(s.replace(old, new))
        print(f"  {tag} {rel}: applied")
    open(os.path.join(root, "libretro", "luaport_sw_slot.h"), "w", encoding="utf-8", newline="\n").write(SLOT_H)
    open(os.path.join(a.stage, "PUBLIC_ARCHIVE.txt"), "w").write(
        f"parallel-n64 0b3816798b9c37a99310fe812c4fbfd436269c71, git archive tar sha256 {TSHA}\n"
        f"carried: {len(kept)} members; not carried: {dropped} members under {EXCLUDE}/\n" + "\n".join(kept) + "\n")
    print(f"public stage: {len(kept)} archive members, {dropped} angrylion members not extracted; P1, P2; luaport_sw_slot.h")


if __name__ == "__main__":
    main()
