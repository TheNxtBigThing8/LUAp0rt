"""V1_C4 SNES consumer main.c = post_rc1/snes_a2/main.c (the V1_C2/V1_C3 SNES image's main, read only) + the SNES-C1-A4
-724 fail-closed handling, every addition inside `#if SNES_V1C4_CHIPS` (default 0). With the switch off the preprocessed
source is the A2 source, so the build must reproduce the shipped image 0e546c34 byte for byte (build_snes_v1c4.sh, step Z).

Differences from the C1 consumer (apps/snes/main.c of LUAp0rt_SNESC1_SA1): the loop exit goes through `break`, not `goto done`,
so the SNES-A2 deferred-flip drain after the loop always consumes the last outstanding flip before the summary touches video;
the boundary commit is still skipped. Usage: make_main.py <snes_a2/main.c> <out main.c>"""
import hashlib, sys

src, dst = sys.argv[1], sys.argv[2]
s = open(src, encoding="utf-8", newline="").read()
assert hashlib.sha256(s.encode()).hexdigest().startswith("e3e6b2ec"), "snes_a2/main.c is not the shipped e3e6b2ec"


def once(old, new):
    global s
    assert s.count(old) == 1, f"anchor not unique ({s.count(old)}): {old[:70]!r}"
    s = s.replace(old, new)


B, E = "/* V1_C4 BEGIN (SNES chips) */\n", "/* V1_C4 END */\n"

once("#define SNES_CHIP_UNSUPPORTED -723   /* session-local; R3: not in status tables */\n",
     "#define SNES_CHIP_UNSUPPORTED -723   /* session-local; R3: not in status tables */\n" + B +
     "#ifndef SNES_V1C4_CHIPS\n#define SNES_V1C4_CHIPS 0\n#endif\n"
     "#if SNES_V1C4_CHIPS\n"
     "/* SNES-C1-A4: the running chip cartridge made a known-unsupported OPERATIONAL access (the core latched it and kept\n"
     " * the access harmless). The session ends at once WITHOUT the step-516 boundary commit (settle commits already made\n"
     " * stand), the summary names the feature, the frontend returns. Session-local like -723; not in the status tables. */\n"
     "#define SNES_SA1_FEATURE_UNSUPPORTED -724\n#endif\n" + E)

once("static unsigned snes_audio_shared;   /* SNES DIRECT (G4): the port belongs to the session; handed back open */\n",
     "static unsigned snes_audio_shared;   /* SNES DIRECT (G4): the port belongs to the session; handed back open */\n" + B +
     "#if SNES_V1C4_CHIPS\n"
     "static void fc_adr_text(char *dst, unsigned cap, unsigned adr)   /* \"$xxxx\" register, \"$xxxxxx\" bus address */\n"
     "{\n    snprintf(dst, cap, adr > 0xFFFFu ? \"$%06X\" : \"$%04X\", adr);\n}\n"
     "static void sa1_failclosed_report(const struct snes_core_failclosed *fc, unsigned frames_emu)\n"
     "{\n    char at[12];\n    fc_adr_text(at, sizeof at, fc->adr);\n"
     "    printf(\"SNES: SA-1 FEATURE NOT SUPPORTED: %s %s by %s f=%u (triggers %u, emulated %u) -- status %d, boundary commit SKIPPED\\n\",\n"
     "           fc->group, at, fc->side, fc->frame, fc->count, frames_emu, SNES_SA1_FEATURE_UNSUPPORTED);\n}\n"
     "#endif\n" + E)

once("    unsigned clear_pending = 0;\n\n    sessions_started++;\n",
     "    unsigned clear_pending = 0;\n" + B +
     "#if SNES_V1C4_CHIPS\n    struct snes_core_failclosed fc = { 0u, 0u, 0u, \"NONE\", \"-\" };\n    unsigned fc_hit = 0u;\n#endif\n" + E +
     "\n    sessions_started++;\n")

once("    ext->step = STEP_FIRSTFRAME;\n    snes_core_run_frame(core);\n    frames_emu++;\n",
     "    ext->step = STEP_FIRSTFRAME;\n    snes_core_run_frame(core);\n    frames_emu++;\n" + B +
     "#if SNES_V1C4_CHIPS\n    if (snes_core_failclosed(core, &fc)) {             /* -724 at the first frame: nothing deferred is outstanding yet */\n"
     "        end_status = SNES_SA1_FEATURE_UNSUPPORTED;\n        sa1_failclosed_report(&fc, frames_emu);\n        goto done;\n    }\n#endif\n" + E)

once("        snes_core_run_frame(core);\n        frames_emu++;\n        PF_LAP(PF_CORE);\n",
     "        snes_core_run_frame(core);\n        frames_emu++;\n" + B +
     "#if SNES_V1C4_CHIPS\n        if (snes_core_failclosed(core, &fc)) { fc_hit = 1u; break; }   /* -724: out through the A2 drain below; no commit */\n#endif\n" + E +
     "        PF_LAP(PF_CORE);\n")

once("    if (!chord) end_status = SNES_WATCHDOG;\n",
     B + "#if SNES_V1C4_CHIPS\n    if (fc_hit) {                                      /* -724: the step-516 boundary commit is SKIPPED */\n"
     "        end_status = SNES_SA1_FEATURE_UNSUPPORTED;\n        sa1_failclosed_report(&fc, frames_emu);\n        goto done;\n    }\n#endif\n" + E +
     "    if (!chord) end_status = SNES_WATCHDOG;\n")

once("            } else if (end_status == SNES_SAVE_HELD) {   /* SNES DIRECT: say which save and why */\n",
     "            } else\n" + B +
     "#if SNES_V1C4_CHIPS\n            if (end_status == SNES_SA1_FEATURE_UNSUPPORTED) {   /* the game ran until that access; no boundary commit */\n"
     "                char at[12];\n                fc_adr_text(at, sizeof at, fc.adr);\n"
     "                snprintf(l1, sizeof l1, \"SA-1 FEATURE NOT SUPPORTED: %s %s\", fc.group, at);\n"
     "                snprintf(l2, sizeof l2, \"BY %s AT FRAME %u  FRAMES %u  NO SAVE COMMIT\", fc.side, fc.frame, frames_emu);\n"
     "            } else\n#endif\n" + E +
     "            if (end_status == SNES_SAVE_HELD) {   /* SNES DIRECT: say which save and why */\n")

# ---- V1_C4 fix S4 (Claude Opus 5.5, 2026-11-30): the save-id hand-over for the frontend's first-copy USB backup ----
# Every addition inside `#if SNES_V1C4_S4` (default 0), so step Z still rebuilds the shipped image byte for byte.
# The contract is N64 R4's (n64_frontend/backend/lpl_handoff.h): 16 bytes at launch-block offset 0x340 (the tracer
# record's unused trc_reserved -- asserted below), byte 0 cleared at entry, the id written once the save on disk is one
# this consumer vouches for; the frontend reads it only after a CLEAN return and checks the file itself
# (save_first_copy.c). The id is the file name stem of /savedata0/snes/<8hex>.srm (snes_save.c put_hex8: lower case).
# Handed over ONLY when the session ended OK (no watchdog, no -724), the cartridge has battery RAM and a save service,
# the LAST commit (the step-516 boundary commit, which retries any failed settle commit: `pending` is cleared only on
# success) left the file whole (OK or NOTPENDING), and the file is one this consumer restored (validated: size =
# battery size) or wrote in this session. A first run that never saved, a failed or torn commit: no id, no backup.
B4 = "/* V1_C4 BEGIN (S4) */\n"
once("static unsigned snes_audio_shared;   /* SNES DIRECT (G4): the port belongs to the session; handed back open */\n",
     "static unsigned snes_audio_shared;   /* SNES DIRECT (G4): the port belongs to the session; handed back open */\n" + B4 +
     "#ifndef SNES_V1C4_S4\n#define SNES_V1C4_S4 0\n#endif\n"
     "#if SNES_V1C4_S4\n"
     "#define S4_LPL_SAVE_ID 0x340u   /* lpl_handoff.h LPL_OFF_CONS_SAVE_ID: the frontend's first-copy backup reads it */\n"
     "_Static_assert(__builtin_offsetof(struct lpl_block, trc_reserved) == S4_LPL_SAVE_ID &&\n"
     "               sizeof(((struct lpl_block *)0)->trc_reserved) == 16u, \"S4: the save-id slot is the tracer record's trc_reserved\");\n"
     "static void s4_handover(unsigned identity)   /* \"<8 lower hex>\" + NUL; byte 0 last, so a partial id never reads as valid */\n"
     "{\n"
     "    static const char hx[] = \"0123456789abcdef\";\n"
     "    unsigned char *d = (unsigned char *)snes_lpl + S4_LPL_SAVE_ID;\n"
     "    int i;\n"
     "    for (i = 7; i >= 1; i--) d[i] = (unsigned char)hx[(identity >> (4 * (7 - i))) & 0xFu];\n"
     "    d[8] = 0u;\n"
     "    d[0] = (unsigned char)hx[(identity >> 28) & 0xFu];\n"
     "    printf(\"SNES S4: save id %s handed to the frontend (launch block 0x340) for its USB backup\\n\", (const char *)d);\n"
     "}\n"
     "#endif\n" + E)

once("        snes_lpl->res_session = 0;\n        snes_lpl->res_frames  = 0u;\n        snes_lpl->res_flags   = 0u;\n",
     "        snes_lpl->res_session = 0;\n        snes_lpl->res_frames  = 0u;\n        snes_lpl->res_flags   = 0u;\n" + B4 +
     "#if SNES_V1C4_S4\n        ((unsigned char *)snes_lpl)[S4_LPL_SAVE_ID] = 0u;   /* no save id until this session vouches for one */\n#endif\n" + E)

once("done:\n    /* ---- step 517: summary ---------------------------------------------- */\n",
     B4 + "#if SNES_V1C4_S4\n"
     "    if (snes_lpl && end_status == SNES_ST_OK && save_up && sv.ram_size &&\n"
     "        (sv.commit_rc == SNES_SAVE_OK || sv.commit_rc == SNES_SAVE_NOTPENDING) &&\n"
     "        (sv.restore_rc == SNES_SAVE_OK || sv.commits > 0u))\n"
     "        s4_handover(sv.identity);\n"
     "#endif\n" + E +
     "done:\n    /* ---- step 517: summary ---------------------------------------------- */\n")

open(dst, "w", encoding="utf-8", newline="").write(s)
print(f"main.c written: {len(s)} B, sha256 {hashlib.sha256(s.encode()).hexdigest()}, {s.count(B)} V1_C4 blocks, {s.count(B4)} S4 blocks")
