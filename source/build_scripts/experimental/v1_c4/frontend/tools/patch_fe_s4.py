"""V1_C4 fix S4 (Claude Opus 5.5, 2026-11-30): wire save_first_copy.c into a COMPOSED frontend tree (the staging copy
build_fe_v1c4.sh makes; the sealed FE3 sources are never edited). Every addition is a `V1_C4 BEGIN (S4)` block:
  main.c    the switch GUIREV2_V1C4_S4 (default 0), the include, and ONE call site on the return path, after the U1
            (GBA) and S1 (SNES) backup blocks and before the page-plate bake -- the PS1 / N64 blocks are untouched
  Makefile  V1C4_S4 ?= 0; with V1C4_S4=1: -DGUIREV2_V1C4_S4=1 and save_first_copy.c in APP_SRCS
Every anchor must occur exactly once. Usage: patch_fe_s4.py <composed apps/guirev2 dir>"""
import hashlib, os, sys

d = sys.argv[1]
B, E = "/* V1_C4 BEGIN (S4) */\n", "/* V1_C4 END */\n"


def patch(name, edits):
    p = os.path.join(d, name)
    s = open(p, encoding="utf-8", newline="").read()
    assert "\r\n" not in s, f"{name}: CRLF not expected"
    for old, new in edits:
        assert s.count(old) == 1, f"{name}: anchor not unique ({s.count(old)}): {old[:70]!r}"
        s = s.replace(old, new)
    open(p, "w", encoding="utf-8", newline="").write(s)
    print(f"{name}: {len(edits)} edits, {len(s)} B, sha256 {hashlib.sha256(s.encode()).hexdigest()[:16]}")


INC_OLD = '#  include "snes_save_mirror_adapter.h"\n#endif\n/* S1 MIRROR_SNES END */\n'
INC_NEW = INC_OLD + B + r'''#ifndef GUIREV2_V1C4_S4
#  define GUIREV2_V1C4_S4 0
#endif
#if GUIREV2_V1C4_S4
#  if !GUIREV2_MIRROR_CORE || !GUIREV2_MIRROR_SNES || !GUIREV2_N64_FRONTEND
#    error "V1C4_S4=1 requires MIRROR_CORE=1, MIRROR_SNES=1 and N64_FRONTEND=1 (lpl_handoff.h)"
#  endif
#  include "save_first_copy.h"   /* V1_C4 S4: first-copy USB backup of an existing GBA / SNES save */
#endif
''' + E

CALL_OLD = "        if (resume_page >= 0 && page_plate) {  /* REV3.15g3a: bake the page plate HERE"
CALL_NEW = B + r'''#if GUIREV2_V1C4_S4
        /* V1_C4 S4: the first USB copy of the GBA / SNES save the consumer handed over at launch-block offset 0x340
         * (save_first_copy.c: it acts only on a GBA / SNES return, with the clean-return test of the U1 / S1 / PS1 / N64
         * blocks). Runs AFTER the U1 and S1 blocks, so a save they just backed up is a SKIP_UNCHANGED. Off (no USB
         * access at all) without the operator policy. */
        _Static_assert(LPL_SYS_GBA == LPGMA_SYSTEM_ID && LPL_SYS_SNES == LPSNA_SYSTEM_ID, "S4: system ids");
        luaport_first_copy_run(G, D, g_lpl, &g_mirror_policy, (u64)plat_time_us(), g_mirror_src_sav,
                               sizeof(g_mirror_src_sav), g_mirror_src_hdr, sizeof(g_mirror_src_hdr), g_mirror_scratch,
                               sizeof(g_mirror_scratch), &g_mirror_res);
#endif
''' + E + CALL_OLD

MK_OLD = "AMIX_SRC  = ../../runtime_patch/audio_mix.c\n"
MK_NEW = """# V1_C4 BEGIN (S4) first-copy USB backup switch
# V1C4_S4=1 (default 0: byte-identical): after a clean GBA or SNES return, the first USB copy of the save the consumer
# handed over at launch-block offset 0x340 (save_first_copy.c). Requires MIRROR_CORE=1, MIRROR_SNES=1, N64_FRONTEND=1.
V1C4_S4 ?= 0
ifeq ($(V1C4_S4),1)
SRCFLAGS += -DGUIREV2_V1C4_S4=1
APP_SRCS += save_first_copy.c
endif
# V1_C4 END
""" + MK_OLD

patch("main.c", [(INC_OLD, INC_NEW), (CALL_OLD, CALL_NEW)])
patch("Makefile", [(MK_OLD, MK_NEW)])
