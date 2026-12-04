#!/usr/bin/env python3
"""N64 CONSOLE (EXPERIMENTAL, Claude 2026-11-27) -- staged, counted source edits to a pristine parallel-n64 copy
(libretro/parallel-n64 0b38167). The vendored sources are never edited; this runs on a stage at build time.
Every edit is an exact text replacement that must match exactly once, and every one is behaviour-neutral for
cartridge games under LUAPORT_N64 (the stage is compiled with -DLUAPORT_N64):

  E1 r4300_core.h   extra_memory[33554432] (32 MiB scratch for the ari64 JIT, "always reserved") only #ifdef NEW_DYNAREC.
                    No dynarec is built; the only other references are the dynarec's asm offset tables.
  E2 libretro_memory.h  64DD disk image (0x435B0C0 B = 70.6 MB) -> 1 byte under LUAPORT_N64. retro_get_memory_size()
                    already subtracts sizeof(disk) for cartridges, so the save block is unchanged (0x48800 B).
  E3 libretro.c     format_saved_memory(): skip format_disk() under LUAPORT_N64 (it would format 70.6 MB into E2's byte).
  E4 parallel_al.h  angrylion PARALLEL_MAX_WORKERS 64 -> 1 under LUAPORT_N64 (per-worker state is ~573 KB; 64 = 36.7 MB
                    of .bss). LUAp0rt runs angrylion synchronous ("off": no worker pool); parallel_init() already clamps
                    any requested count to this maximum.
  E5 libretro_core_options.h  option_defs_us (the frontend's option menus: 195,672 B + 1,283 relocations) -> an empty,
                    terminated table under LUAPORT_N64. LUAp0rt answers RETRO_ENVIRONMENT_GET_VARIABLE itself.
  E6 rom.c          the ROM database is read through n64_ini_text() (inflated once from n64_ini_z.h, raw deflate,
                    LuaPSX psx_raw_inflate) instead of the 446,990-byte inifile[] text in .data. Same bytes, same parser.
  E7 mupen64plus.ini.h  replaced (under LUAPORT_N64) by an include of the generated n64_ini_z.h.
  E8 recomp_types.h (R1) struct precomp_instr: local_addr and reg_cache_infos (the x86 recompiler's per-instruction
                    register cache, ~160 B) only with DYNAREC. The cached interpreter allocates 1,281 records per 4 KiB
                    page of code it runs (cached_interp.c); at 208 B each that was 266 KB per page -- 96 MB after 3,600
                    frames of Super Mario 64 and still growing as levels load. At 48 B it is 61 KB per page. recomp.c
                    and the dynarecs (the only users) are not built; any other user would fail to compile.

  n64_patch.py --stage <dir> --gen <dir>      (gen: where n64_ini_z.h is written; the original text is verified)
"""
import argparse, os, sys, zlib, hashlib


def edit(path, old, new, what):
    src = open(path, newline="").read()
    crlf = "\r\n" in src
    text = src.replace("\r\n", "\n")
    n = text.count(old)
    if n != 1:
        sys.exit(f"refused: {what}: {os.path.basename(path)} has the anchor {n} times (want exactly 1)")
    text = text.replace(old, new)
    open(path, "w", newline="").write(text.replace("\n", "\r\n") if crlf else text)
    print(f"  {what}: {os.path.relpath(path)}")


def ini_text(stage):
    """Evaluate the C string literal of mupen64plus.ini.h exactly (the bytes the parser sees)."""
    import ast, re
    p = os.path.join(stage, "mupen64plus-core/src/main/mupen64plus.ini.h")
    s = open(p, encoding="latin-1").read()
    body = s.split("char inifile[] =", 1)[1].rsplit(";", 1)[0]
    parts = re.findall(r'"((?:[^"\\]|\\.)*)"', body, re.S)
    out = bytearray()
    for lit in parts:
        out += ast.literal_eval('b"' + lit + '"')
    return bytes(out)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--stage", required=True); ap.add_argument("--gen", required=True)
    a = ap.parse_args()
    S = a.stage
    J = lambda *p: os.path.join(S, *p)
    print("n64_patch: staged edits")
    edit(J("mupen64plus-core/src/device/r4300/r4300_core.h"),
         "    ALIGN(4096, char extra_memory[33554432]);\n",
         "#ifdef NEW_DYNAREC   /* LUAp0rt: the 32 MiB JIT scratch exists only with the ari64 dynarec */\n"
         "    ALIGN(4096, char extra_memory[33554432]);\n#endif\n", "E1 extra_memory only with NEW_DYNAREC")
    edit(J("libretro/libretro_memory.h"),
         "   uint8_t disk[0x0435B0C0];\n",
         "#ifdef LUAPORT_N64\n   uint8_t disk[1];            /* LUAp0rt: no 64DD (cartridges only) */\n#else\n"
         "   uint8_t disk[0x0435B0C0];\n#endif\n", "E2 no 64DD disk image")
    edit(J("libretro/libretro.c"),
         "   format_disk(saved_memory.disk);\n}\n",
         "#ifndef LUAPORT_N64\n   format_disk(saved_memory.disk);\n#endif\n}\n", "E3 no 64DD disk format")
    edit(J("mupen64plus-video-angrylion/parallel_al.h"),
         "#define PARALLEL_MAX_WORKERS 64u\n",
         "#ifdef LUAPORT_N64\n#ifndef N64_AL_MAX_WORKERS\n#define N64_AL_MAX_WORKERS 1u\n#endif\n"
         "#define PARALLEL_MAX_WORKERS N64_AL_MAX_WORKERS   /* LUAp0rt: ~573 KB of state per worker; R2 sets the count per build */\n#else\n"
         "#define PARALLEL_MAX_WORKERS 64u\n#endif\n", "E4 angrylion max workers = N64_AL_MAX_WORKERS (default 1)")
    co = J("libretro/libretro_core_options.h")
    t = open(co, newline="").read().replace("\r\n", "\n")
    head = "struct retro_core_option_v2_definition option_defs_us[] = {\n"
    if t.count(head) != 1:
        sys.exit("refused: E5 option_defs_us definition not found exactly once")
    edit(co, head,
         "#ifdef LUAPORT_N64   /* LUAp0rt: no option menus; GET_VARIABLE is answered by the LUAp0rt frontend glue */\n"
         "struct retro_core_option_v2_definition option_defs_us[] = { { 0 } };\n"
         "struct retro_core_option_v2_definition option_defs_us_unused_by_luaport[] = {\n#else\n" + head + "#endif\n",
         "E5 empty option table")
    # E6/E7: ROM database, compressed
    text = ini_text(S)
    z = zlib.compressobj(9, zlib.DEFLATED, -15, 9)
    raw = z.compress(text) + z.flush()
    assert zlib.decompress(raw, -15) == text
    os.makedirs(a.gen, exist_ok=True)
    h = hashlib.sha256(text).hexdigest()
    rows = [", ".join(f"0x{b:02x}" for b in raw[i:i + 24]) for i in range(0, len(raw), 24)]
    hdr = ("/* GENERATED by experimental/n64_console/tools/n64_patch.py from mupen64plus-core/src/main/mupen64plus.ini.h\n"
           f" * (parallel-n64 0b38167). Raw deflate of the {len(text):,}-byte ROM database text, sha256 {h}.\n"
           " * Inflated once, on first use, by n64_ini_text() (LuaPSX psx_raw_inflate). DO NOT EDIT. */\n"
           f"#define N64_INI_TEXT_BYTES {len(text)}u\n#define N64_INI_Z_BYTES {len(raw)}u\n"
           "const char *n64_ini_text(void);   /* defined at the end of rom.c (LUAPORT_N64) */\n"
           "static const unsigned char n64_ini_z[] = {\n  " + ",\n  ".join(rows) + "\n};\n")
    open(os.path.join(a.gen, "n64_ini_z.h"), "w", newline="\n").write(hdr)
    ini_h = J("mupen64plus-core/src/main/mupen64plus.ini.h")
    orig = open(ini_h, encoding="latin-1", newline="").read()
    open(ini_h, "w", encoding="latin-1", newline="").write(
        "#ifdef LUAPORT_N64\n#include \"n64_ini_z.h\"   /* LUAp0rt: compressed, inflated at first use */\n#else\n" + orig + "\n#endif\n")
    print(f"  E7 mupen64plus.ini.h: {len(text):,} B text -> {len(raw):,} B raw deflate (sha256 {h[:16]})")
    edit(J("mupen64plus-core/src/main/rom.c"),
         "    const char *cursor = inifile;\n",
         "#ifdef LUAPORT_N64\n    const char *cursor = n64_ini_text();   /* LUAp0rt: inflated once from n64_ini_z */\n#else\n"
         "    const char *cursor = inifile;\n#endif\n", "E6 database through n64_ini_text()")
    # the accessor, appended to rom.c (it sees n64_ini_z through the header rom.c already includes)
    rc = J("mupen64plus-core/src/main/rom.c")
    s = open(rc, newline="").read()
    nl = "\r\n" if "\r\n" in s else "\n"
    acc = ("\n#ifdef LUAPORT_N64\n/* LUAp0rt: the ROM database, inflated once into the heap (N64_INI_TEXT_BYTES + NUL). NULL on failure:\n"
           " * the parser then sees an empty database, as if the text had no entry for the game. */\n"
           "int psx_raw_inflate(void *out, unsigned long *out_size, const void *in, unsigned long in_size);\n"
           "const char *n64_ini_text(void)\n{\n    static char *text; static int tried;\n"
           "    if (!tried) {\n        unsigned long n = N64_INI_TEXT_BYTES;\n        tried = 1;\n"
           "        text = (char *)malloc(N64_INI_TEXT_BYTES + 1u);\n"
           "        if (text && (psx_raw_inflate(text, &n, n64_ini_z, N64_INI_Z_BYTES) != 0 || n != N64_INI_TEXT_BYTES)) { free(text); text = NULL; }\n"
           "        if (text) text[N64_INI_TEXT_BYTES] = 0;\n    }\n    return text ? text : \"\";\n}\n#endif\n")
    open(rc, "w", newline="").write(s + acc.replace("\n", nl))
    print("  E6 n64_ini_text() appended to rom.c")
    # E8 (R1): the cached interpreter's per-instruction record without the x86 recompiler's fields
    edit(J("mupen64plus-core/src/device/r4300/recomp_types.h"),
         "    /* these fields are recomp specific */\n"
         "    unsigned int local_addr; /* byte offset to start of corresponding x86_64 instructions, from start of code block */\n"
         "    struct reg_cache reg_cache_infos;\n};\n",
         "#if !defined(LUAPORT_N64) || defined(DYNAREC)   /* LUAp0rt R1: recompiler-only; no dynarec is built */\n"
         "    /* these fields are recomp specific */\n"
         "    unsigned int local_addr; /* byte offset to start of corresponding x86_64 instructions, from start of code block */\n"
         "    struct reg_cache reg_cache_infos;\n#endif\n};\n",
         "E8 precomp_instr without recompiler fields")
    # E9 (R2): the r4300 state accessors inlined. The cached interpreter reaches every operand through
    # r4300_pc_struct() (several calls per emulated instruction, each across a translation-unit boundary); with no
    # dynarec built, every accessor returns the base struct field, so the inline versions are exactly equivalent.
    acc = ("int64_t* r4300_regs(struct r4300_core* r4300);\n"
           "int64_t* r4300_mult_hi(struct r4300_core* r4300);\n"
           "int64_t* r4300_mult_lo(struct r4300_core* r4300);\n"
           "unsigned int* r4300_llbit(struct r4300_core* r4300);\n"
           "uint32_t* r4300_pc(struct r4300_core* r4300);\n"
           "struct precomp_instr** r4300_pc_struct(struct r4300_core* r4300);\n"
           "int* r4300_stop(struct r4300_core* r4300);\n")
    edit(J("mupen64plus-core/src/device/r4300/r4300_core.h"), acc,
         "#if defined(LUAPORT_N64) && !defined(DYNAREC)\n"
         "/* LUAp0rt R2 (E9): no dynarec in this build -- every accessor is the base struct field, inlined */\n"
         "static inline int64_t* r4300_regs(struct r4300_core* r4300) { return r4300->regs; }\n"
         "static inline int64_t* r4300_mult_hi(struct r4300_core* r4300) { return &r4300->hi; }\n"
         "static inline int64_t* r4300_mult_lo(struct r4300_core* r4300) { return &r4300->lo; }\n"
         "static inline unsigned int* r4300_llbit(struct r4300_core* r4300) { return &r4300->llbit; }\n"
         "static inline struct precomp_instr** r4300_pc_struct(struct r4300_core* r4300) { return &r4300->pc; }\n"
         "static inline uint32_t* r4300_pc(struct r4300_core* r4300) { return &r4300->pc->addr; }\n"
         "static inline int* r4300_stop(struct r4300_core* r4300) { return &r4300->stop; }\n"
         "#else\n" + acc + "#endif\n", "E9 r4300 accessors inline (header)")
    c = J("mupen64plus-core/src/device/r4300/r4300_core.c")
    edit(c, "static int r4300_uses_ari64_hot_state(struct r4300_core* r4300)\n{\n",
         "#if !(defined(LUAPORT_N64) && !defined(DYNAREC))   /* LUAp0rt R2 (E9): inline in r4300_core.h */\n"
         "static int r4300_uses_ari64_hot_state(struct r4300_core* r4300)\n{\n", "E9 r4300 accessors inline (open)")
    edit(c, "int* r4300_stop(struct r4300_core* r4300)\n{\n    return r4300_uses_ari64_hot_state(r4300)\n"
            "        ? &r4300->new_dynarec_hot_state.stop\n        : &r4300->stop;\n}\n",
         "int* r4300_stop(struct r4300_core* r4300)\n{\n    return r4300_uses_ari64_hot_state(r4300)\n"
         "        ? &r4300->new_dynarec_hot_state.stop\n        : &r4300->stop;\n}\n#endif\n", "E9 r4300 accessors inline (close)")
    # E10 (R2): angrylion's per-worker RDP states (one per renderer lane, ~573 KB each) on the N64 heap instead of the
    # image's .bss, so more lanes do not grow the boot RW region the shell maps above the slot. Allocated (zeroed, as
    # .bss is) at the top of n64video_init(), before anything reads them; kept for the session (the heap goes with it).
    edit(J("mupen64plus-video-angrylion/n64video/rdp.c"),
         "struct rdp_state state[PARALLEL_MAX_WORKERS];\n",
         "#ifdef LUAPORT_N64\nstruct rdp_state *state;   /* LUAp0rt R2 (E10): on the N64 heap, allocated by n64video_init() */\n#else\n"
         "struct rdp_state state[PARALLEL_MAX_WORKERS];\n#endif\n", "E10 rdp states on the heap (definition)")
    edit(J("mupen64plus-video-angrylion/n64video.c"),
         "void n64video_init(struct n64video_config* _config)\n{\n    if (_config)\n        config = *_config;\n",
         "void n64video_init(struct n64video_config* _config)\n{\n#ifdef LUAPORT_N64\n"
         "    if (!state) {\n        state = (struct rdp_state*)calloc(PARALLEL_MAX_WORKERS, sizeof(struct rdp_state));\n"
         "        if (!state) { printf(\"N64 RDP: state allocation FAILED (%u x %u B)\\n\", (unsigned)PARALLEL_MAX_WORKERS, (unsigned)sizeof(struct rdp_state)); return; }\n"
         "        printf(\"N64 RDP: %u renderer lane state(s) of %u B on the heap\\n\", (unsigned)PARALLEL_MAX_WORKERS, (unsigned)sizeof(struct rdp_state));\n"
         "    }\n#endif\n    if (_config)\n        config = *_config;\n", "E10 rdp states on the heap (allocation)")


if __name__ == "__main__":
    main()
