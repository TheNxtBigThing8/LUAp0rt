# LUAp0rt 1.0: source code and how to build it

This archive is the complete corresponding source code of **LUAp0rt 1.0**: the six console programs in
`payload\luaport.LUAP0RT_FDX.bundle.bin` (bundle `8c9cc2e3`), the launcher, the start scripts, the PC tools and the
generators of the interface pack. LUAp0rt is free software under the GNU General Public License, version 2 or (at your
option) any later version: see `LICENSE`, `THIRD_PARTY_NOTICES.md`, `CREDITS.md` and `licenses/`.

The files are LUAp0rt's own files together with the upstream projects' files exactly as they were compiled (gpSP,
LakeSnes, FBNeo's SNES chips, PCSX-ReARMed through LuaPSX, parallel-n64 / mupen64plus, cxd4, SoftRDP). Every upstream
file keeps its copyright header. The upstream licence and notice files found beside them are included too.

## Build it

You need an x86-64 computer with **WSL (Ubuntu) or Ubuntu**, and: `gcc`, GNU `binutils`, GNU `make`, `python3`, and
optionally `luac5.4` (Ubuntu packages `build-essential`, `python3`, `lua5.4`). Then:

```
unzip LUAp0rt_v1.0_source.zip            # into a folder whose path has no spaces
cd LUAp0rt_v1.0_source
bash build/build_all.sh
```

It takes about half a minute on a 16-thread PC (longer on smaller computers). It builds, from this archive alone:

1. the six console programs (frontend, Game Boy Advance, Super Nintendo, PlayStation, PlayStation Enhanced 2×,
   Nintendo 64), with the exact compiler and linker commands of the builds that made the released programs;
2. the image checks those builds ran that need nothing outside this archive: `check_image.sh` and `sizereport.py`
   (GBA, SNES), the Nintendo 64 Phase 0 image check and its framebuffer read-back guard;
3. the launcher's small native routine (`native_w32fnv.S`), the console bundle and the public launcher, with the same
   tools the release used.

It ends by comparing all nine results (six programs, the native routine, the bundle, the launcher) with the released
files, byte for byte (`build/expected.sha256`). The last line is **`LUAP0RT 1.0 PORTABLE BUILD: PASS`** only if every
one is identical. The results are in `out/`; each step's log is in `build_work/`.

**Identical bytes need the same toolchain**: gcc 15.2.0 and GNU binutils 2.46 (`records/toolchain.txt`). The script
says so if yours differs. With other versions the programs build, but their bytes differ, so the final comparison
reports FAIL even though the programs may work.

### How the build scripts were made

The original build drivers (in `build_scripts/`, kept unchanged) first compare each build with earlier private reference
builds, milestone seals and pinned trees (between 9 and 43 such checks per driver), so they cannot run anywhere else.
`build/steps/*.sh` were therefore generated once from those builds themselves (`make -n -B` with each driver's own
variables; the two PlayStation builds from their build logs; the Nintendo 64 core restricted to the 143 objects its
link used, 11 of them at `-O2`), with every folder replaced by this archive's folder. They are those builds' exact
commands, in order. Compiles run in parallel; everything else runs in order.

What the portable build does instead of the drivers' private checks: it compares its results with the released files,
byte for byte. That is a stronger check: an identical program passes every check the original build applied to it.

Three things differ from the original runs, and the final comparison covers each:

- **The PlayStation path.** The PlayStation programs contain one source path (`__FILE__` in a diagnostic message). The
  original build compiled the developer's folder into it, and `v1_c2/tools/ps1_path_sanitize.py` then replaced it with a
  neutral string of the same length (`/./././…/luapsx/…`): `d09cfe6d` → `1d73b857` and `dab851db` → `2179bf0c`. The
  portable build gives the compiler that neutral string directly (`-fmacro-prefix-map`), so no edit after the link is
  needed and the result is the released image.
- **The launcher.** The development launcher sent its diagnostic log to the developer's PC. The released launcher
  differs from it in that one line only: `local LOG_DEST = "127.0.0.1"`, so nothing leaves the console. The portable
  build sets that line in the template before building (the template in this archive has `<LAN-address>` there).
- **The launcher tool's pins.** `post_rc1/tools/mkshell_nh.py` reads two edit scripts and checks their SHA-256. This
  archive's copies differ from them only in a docstring (the PS5's LAN address replaced by `<LAN-address>`). So
  `build/tools/mkshell_nh_public.py` runs `mkshell_nh.py` unchanged with those copies' own SHA-256 as the pins. The ten
  edits it applies were proven identical to the original scripts' when the build was generated. `mkshell_nh.py`'s
  `--selftest` is not run: its reference files are development launchers that contain a LAN address.

## What is where

| Folder | What it holds |
|---|---|
| `build/` | the portable build: `build_all.sh`, the generated steps, the tool pins and the released files' SHA-256 |
| `workspace/` | LUAp0rt's source workspace: `native/` (runtime, consumers, includes), `experimental/` (each program's adapter and its later fixes) |
| `LUAp0rtRuntimePOC/` | LUAp0rt's PS5 runtime layer (adapted from LuaPSX), used by the frontend and the Super Nintendo program |
| `stage/` | the composed build trees: copies of workspace and upstream files, with LUAp0rt's edits applied, exactly as compiled |
| `build_scripts/` | the original build drivers and edit scripts, and the bundle, launcher and interface-pack tools (see "Placeholders") |
| `records/` | for each program: the exact compiler commands, the list of input files, the compiler's own headers it used; the toolchain; symbolic links |
| `release/` | the released PC-side files: start scripts, LUAp0rt Setup, the artwork and music tools, the launcher, the sender `payload/send.py` |
| `MANIFEST.sha256` | the SHA-256 of every file in this archive |

Only the files the compiler read are included from the build trees, plus the Makefiles, linker scripts, the tools the
build commands run, and the build scripts. The build trees themselves held more (other platforms' code, tests, earlier
variants). Those were not part of the released programs and are not included.

The Nintendo 64 program was compiled from parallel-n64 at commit `0b38167` and SoftRDP at `8444c312`, with LUAp0rt's
edits already applied in `stage/n64c/fdx/`. The edit scripts are in `build_scripts/`. The upstream tarballs themselves are
not included: the archive holds the files compiled from them, with their Makefiles.

## The six programs

| Program | Image in the bundle | Original driver | Source files | Recompiled objects identical |
|---|---|---|---|---|
| Frontend (the menu) | `f77ec1c2` | `build_scripts/experimental/n64_fdx/build_fe_fdx.sh`, step F2 | `records/frontend_inputs.txt` | 45 of 45 |
| Game Boy Advance | `4cf7eaba` | `build_scripts/experimental/v1_c4/gba/build_gba_v1c4.sh`, step S4 | `records/gba_inputs.txt` | 43 of 43 |
| Super Nintendo | `d90f2fb5` | `build_scripts/experimental/v1_c9/snes/build_snes_v1c9.sh`, build `n` | `records/snes_inputs.txt` | 30 of 30 |
| PlayStation | `1d73b857` | `build_scripts/experimental/post_rc1/ps1_a2/build_p2a2.sh` (`ndr`), then `v1_c2/build_v1c2.sh` step S | `records/ps1_inputs.txt` | 52 of 52 |
| PlayStation, Enhanced 2× | `2179bf0c` | the same (`xdr`) | `records/ps1_2x_inputs.txt` | 54 of 54 |
| Nintendo 64 | `b8fa9cf1` | `build_scripts/experimental/n64_fdx/build_n64_fdx.sh` | `records/n64_inputs.txt` | 322 of 322 input files match the build's record |

`records/<program>_compile_commands.txt` lists every compiler command with its folder. A line starting with `then:` is a
Makefile edit of the object just compiled (it removes marked sections and unused functions).

## The interface pack

`assets\luaport_assets.pak` in the release is data, not a program, and `build_all.sh` does not rebuild it. All of it is
made by LUAp0rt's own generators, included here:

| Part of the pack | Made by |
|---|---|
| the letters (`font_title`, `font_tile`, `font_ui`, `font_small` and their glyph tables) | `release/native/apps/guirev2/tools/mkassets.py` (the same file is in `build_scripts/native/apps/guirev2/tools/`): renders **Ubuntu Sans** (version 1.006, Ubuntu Font Licence 1.0; `licenses/UbuntuSans_NOTICE.txt`) into bitmaps with Pillow. DejaVu Sans is only its fallback; the released pack uses Ubuntu Sans. |
| the tiles `art_gba`, `art_snes`, `art_ps1`, `art_ps2`, `art_dc`, `art_gc`, `art_sys` and the `backdrop` | `mkassets.py`: drawn in code (shapes, gradients, shading); no image file is read |
| the tile `art_n64` | `build_scripts/experimental/n64_frontend/ui/tools/mkassets_n64.py`: drawn in code with `mkassets.py`'s helpers, then added to the pack (`--add <in.pak> <out.pak>`) |
| the eight menu sounds | `build_scripts/experimental/fable_v1/audio/fv1_sfx.c`: synthesized from sine waves |
| the music (96 s) | `mkassets.py`'s pad (`music_ambient`), with the piano from `fv1_music.c` (synthesized; no samples or recordings) |

The steps, as they were run (Pillow and the `fonts-ubuntu` package installed):

1. `python3 mkassets.py --out luaport_assets.pak`: the base pack (letters, seven tiles, backdrop, first sounds, pad).
2. `python3 mkassets_n64.py --add luaport_assets.pak luaport_assets.n64.pak`: adds the Nintendo 64 tile (the RC1 pack).
3. `build_scripts/experimental/fable_v1/audio/fv1_audio_test.sh` compiles `fv1_sfx.c` and `fv1_music.c`
   (`gcc -O2 -Wall ... -lm`), renders the eight sounds and the music, and runs `make_pack_v1.py`, which replaces the
   sounds and the music in the RC1 pack and adds the four new sounds: the v1.0 pack `b7b284c0`, 26 entries.

## Toolchain

Windows 11 with WSL (Ubuntu): gcc 15.2.0, GNU binutils 2.46, GNU Make 4.4.1, Python 3. The programs are freestanding
x86-64 code for LUAp0rt's PS5 runtime: no system C library is linked. The compiler's own headers (such as `stddef.h`)
are part of gcc and are listed, not included, in `records/*_toolchain_headers.txt`.

## Placeholders

The original build scripts were written for one developer's computer. In the copies in `build_scripts/` and
`records/`, the developer's folders are replaced by `$WS` (the LUAp0rt workspace), `$RESEARCH` (the folder that holds
`LUAp0rtRuntimePOC`) and `$HOME`, and local network addresses by `<LAN-address>`. In `build/`, every folder is written
`@A@`, which `build_all.sh` replaces with the folder you extracted this archive into. The source files themselves are
unchanged.

## Not included

- No games, BIOS files, console firmware or system files, host application or Lua loader.
- No snes9x code: it was not compiled into LUAp0rt. That includes the DSP-1 chip and its data, so DSP-1 games are not
  supported. No angrylion renderer code.
- No version-control metadata, build logs, object files, test evidence or console test tools.
