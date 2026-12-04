#!/usr/bin/env python3
"""LUAp0rt V1_C5: stage the N64 adapter for the SoftRDP image (Claude Opus 5.5, 2026-11-30).

Copies the hardware-validated LUAp0rt N64 adapter (post_rc1/n64_m3/n64_direct, read only, never changed) into a build
stage, adds the V1_C5 glue, and applies counted, asserted edits:

  G1  Makefile: no include path into the old renderer's directory; n64_cut_lle.o -> n64_cut_lle_sr.o; the SoftRDP
      objects (staged by softrdp_patch.py, both scales) and the glue (n64_softrdp.c, sr_threads_luaport.c) are built
      with the adapter's own HOSTFLAGS at $(SROPT), plus -DSR_ALWAYS_INLINE=inline (staged edit E1), and linked
      before the core archive.
  G2  main.c: the start-up log line names the renderer (SoftRDP).
Every other adapter file is byte-identical to the private image's.

Usage: stage_direct_sr.py --src N64_DIRECT_DIR --glue SOFTRDP_GLUE_DIR --out STAGE_DIR
"""
import argparse, os, shutil, sys

SCALED = "sr rdp_commands rdp_memory framebuffer raster tmem primitive kernel blend_divider vi".split()
G1 = [
    ("COREINC   = -I$(STAGE)/mupen64plus-core/src -I$(STAGE)/mupen64plus-core/src/api -I$(STAGE)/mupen64plus-video-angrylion \\\n",
     "COREINC   = -I$(STAGE)/mupen64plus-core/src -I$(STAGE)/mupen64plus-core/src/api \\\n"),
    ("$(B)/n64_cut.o $(B)/n64_cut_lle.o", "$(B)/n64_cut.o $(B)/n64_cut_lle_sr.o"),
    # the heap behind one lock: n64_heap_mt.c compiles n64_heap.c unchanged inside a lock (SoftRDP frees and reallocates
    # on its executor while the emulation thread allocates); the object keeps its name, n64_heap.o
    ("$(B)/n64_heap.o: n64_heap.c n64_heap.h | $(B)\n\t$(CC) $(LIBCFLAGS) -DN64H_CONSOLE -c $< -o $@\n",
     "$(B)/n64_heap.o: n64_heap_mt.c n64_heap.c n64_heap.h | $(B)\n\t$(CC) $(LIBCFLAGS) -DN64H_CONSOLE -c $< -o $@\n"),
    ("$(B)/n64_cut_lle.o: n64_cut_lle.c | $(B)\n\t$(CC) $(HOSTFLAGS) $(COREINC) -c $< -o $@\n",
     "$(B)/n64_cut_lle_sr.o: n64_cut_lle_sr.c | $(B)\n\t$(CC) $(HOSTFLAGS) $(COREINC) -c $< -o $@\n"
     "# ---- LUAp0rt V1_C5: SoftRDP (staged by tools/softrdp_patch.py at $(SRSTAGE)) and its glue ----\n"
     "SROPT    ?= -O2\n"
     "# -fwrapv: SoftRDP's fixed-point code overflows signed integers by design (UBSan, raster.c interpolate_attribute);\n"
     "# wrapping is the intended (hardware) behaviour, so it is made defined. Output identical on the PC (same run hashes).\n"
     "# V1_C5P: the four hottest pixel-path helpers stay forced inline (staged edit E7; +5.4 KB of code)\n"
     "SRFLAGS   = $(HOSTFLAGS) $(SROPT) -fwrapv -DSR_ALWAYS_INLINE=inline '-DSR_HOT_INLINE=__attribute__((always_inline))inline' -I$(SRSTAGE)\n"
     "# The blender divider table (32 KiB, const, independent of the scale) is linked once: the 2x core's name is an alias\n"
     "# of the 1x table (build_n64_sr.sh proves the two compiled tables byte-identical). Saves 32 KiB of the 768 KiB slot.\n"
     "SRO       = $(B)/n64_softrdp.o $(B)/sr_threads_luaport.o $(B)/sr_dispatch.o $(B)/sr_field_output.o \\\n"
     "            $(foreach f," + " ".join(SCALED) + ",$(B)/sr1_$(f).o) \\\n"
     "            $(foreach f," + " ".join(f for f in SCALED if f != "blend_divider") + ",$(B)/sr2_$(f).o)\n"
     "SRLD      = -Wl,--defsym=stage_blend_divider_table_s2=stage_blend_divider_table_s1\n"
     "$(B)/n64_softrdp.o: n64_softrdp.c | $(B)\n\t$(CC) $(SRFLAGS) $(COREINC) -c $< -o $@\n"
     "$(B)/sr_threads_luaport.o: sr_threads_luaport.c n64_thr.h | $(B)\n\t$(CC) $(SRFLAGS) $(WMAX) -I. -c $< -o $@\n"
     "$(B)/sr_dispatch.o: $(SRSTAGE)/core/sr_dispatch.c | $(B)\n\t$(CC) $(SRFLAGS) -c $< -o $@\n"
     "$(B)/sr_field_output.o: $(SRSTAGE)/present/sr_field_output.c | $(B)\n\t$(CC) $(SRFLAGS) -c $< -o $@\n"
     "$(B)/sr1_%.o: $(SRSTAGE)/core/%.c | $(B)\n"
     "\t$(CC) $(SRFLAGS) -DSOFTRDP_SCALE=1 -DSR_SCALE_SUFFIX=_s1 -include $(SRSTAGE)/core/sr_namespace.h -c $< -o $@\n"
     "$(B)/sr2_%.o: $(SRSTAGE)/core/%.c | $(B)\n"
     "\t$(CC) $(SRFLAGS) -DSOFTRDP_SCALE=2 -DSR_SCALE_SUFFIX=_s2 -include $(SRSTAGE)/core/sr_namespace.h -c $< -o $@\n"),
    ("$(B)/n64_direct.elf: $(OWN) $(RTO) $(GLUE) $(CORELIB)\n"
     "\t$(CC) $(BASEFLAGS) $(LDFLAGS) $(PROFWRAP) -Wl,-Map=$(B)/n64_direct.map -o $@ $(OWN) $(RTO) $(GLUE) $(CORELIB) -lgcc\n",
     "$(B)/n64_direct.elf: $(OWN) $(SRO) $(RTO) $(GLUE) $(CORELIB)\n"
     "\t$(CC) $(BASEFLAGS) $(LDFLAGS) $(PROFWRAP) $(SRLD) -Wl,-Map=$(B)/n64_direct.map -o $@ $(OWN) $(SRO) $(RTO) $(GLUE) $(CORELIB) -lgcc\n"),
]
G2 = [("parallel-n64 (LLE: cxd4 RSP + angrylion RDP) on the generic runtime",
       "parallel-n64 (LLE: cxd4 RSP + SoftRDP RDP) on the generic runtime")]


def apply(path, edits, tag):
    s = open(path, encoding="utf-8").read()
    for old, new in edits:
        n = s.count(old)
        if n != 1:
            sys.exit(f"FAIL: {tag} {os.path.basename(path)}: expected 1 match, found {n}: {old[:70]!r}")
        s = s.replace(old, new)
    open(path, "w", encoding="utf-8", newline="\n").write(s)
    print(f"  {tag} {os.path.basename(path)}: {len(edits)} edit(s)")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", required=True); ap.add_argument("--glue", required=True); ap.add_argument("--out", required=True)
    a = ap.parse_args()
    if os.path.exists(a.out):
        shutil.rmtree(a.out)
    shutil.copytree(a.src, a.out)
    os.remove(os.path.join(a.out, "n64_cut_lle.c"))           # the private image's cut (includes the old emitter header)
    for f in ("n64_softrdp.c", "sr_threads_luaport.c", "n64_cut_lle_sr.c", "n64_heap_mt.c"):
        shutil.copy2(os.path.join(a.glue, f), os.path.join(a.out, f))
    apply(os.path.join(a.out, "Makefile"), G1, "G1")
    apply(os.path.join(a.out, "main.c"), G2, "G2")
    print(f"staged the N64 adapter for SoftRDP at {a.out}")


if __name__ == "__main__":
    main()
