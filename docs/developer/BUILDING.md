# Building LUAp0rt from source

LUAp0rt 1.0 builds from this repository alone, with one command, and checks its own result against the release.

- [What you need](#what-you-need)
- [Build](#build)
- [What the build does](#what-the-build-does)
- [Reproducibility, and its limits](#reproducibility-and-its-limits)
- [Getting an exact copy of the source](#getting-an-exact-copy-of-the-source)
- [Changing something](#changing-something)
- [The interface pack](#the-interface-pack)

The archive's own, fuller guide is [`source/BUILDING.md`](../../source/BUILDING.md).

## What you need

An x86-64 computer running **Ubuntu**, or **Windows with WSL (Ubuntu)**, and these packages:

```bash
sudo apt install build-essential python3 lua5.4
```

`lua5.4` is optional. For a byte-for-byte result you need the tested toolchain:

| Tool | Tested version |
|---|---|
| gcc | 15.2.0 |
| GNU binutils (`ld`, `objcopy`) | 2.46 |
| GNU Make | 4.4.1 |
| Python | 3 |

The script tells you if your gcc or binutils differ. Other versions should still build working programs, but their bytes will differ, so the final comparison will report FAIL. That case has not been tested.

## Build

```bash
git clone https://github.com/TheNxtBigThing8/LUAp0rt.git
cd LUAp0rt/source
bash build/build_all.sh
```

Two things to know:

- **No spaces in the path.** The script stops if the folder's path contains a space.
- **On WSL, clone inside Linux** (for example under `~`), not under `/mnt/c`. It is much faster.

It takes about half a minute on a 16-thread PC. The output looks like this:

```text
toolchain: gcc (Ubuntu 15.2.0-16ubuntu1) 15.2.0; GNU ld (GNU Binutils for Ubuntu) 2.46
== layout
== gba
== snes
== ps1
== ps1_2x
== frontend
== n64_core
== n64_core_o2
== n64_adapter
== image checks: P0 IMAGE CHECK fdx: PASS; FB READBACK GUARD: PASS (G1-G4); ...
== bundle and launcher
== the released files, byte for byte
   out/gba_direct.bin: OK
   out/snes_direct.bin: OK
   out/psx_direct_native.bin: OK
   out/psx_direct_2x.bin: OK
   out/guirev2.bin: OK
   out/n64_direct.bin: OK
   out/lp_w32fnv.bin: OK
   out/luaport.LUAP0RT_FDX.bundle.bin: OK
   out/luaport.LUAP0RT_FDX.lua: OK
LUAP0RT 1.0 PORTABLE BUILD: PASS -- all 9 files are the released ones
```

Results are written to `source/out/`, and each step's log to `source/build_work/`. Both folders are ignored by git.

## What the build does

1. **Compiles the six console programs** with the exact compiler and linker commands of the builds that made the release: the frontend, Game Boy Advance, Super Nintendo, PlayStation, PlayStation Enhanced 2× and Nintendo 64.
2. **Runs the image checks** that need nothing outside the source: `check_image.sh` and `sizereport.py` for Game Boy Advance and Super Nintendo, and the Nintendo 64 image check with its framebuffer read-back guard.
3. **Builds the launcher's native routine, the bundle and the public launcher** with the same tools the release used. Every tool this step runs is pinned by SHA-256 in `build/tools.sha256`.
4. **Compares nine files with the release**, byte for byte, against `build/expected.sha256`:

| Result | What it is |
|---|---|
| `guirev2.bin` | The frontend |
| `gba_direct.bin` | Game Boy Advance |
| `snes_direct.bin` | Super Nintendo |
| `psx_direct_native.bin` | PlayStation |
| `psx_direct_2x.bin` | PlayStation, Enhanced 2× |
| `n64_direct.bin` | Nintendo 64 |
| `lp_w32fnv.bin` | The launcher's small native routine |
| `luaport.LUAP0RT_FDX.bundle.bin` | The bundle: the six programs in one file |
| `luaport.LUAP0RT_FDX.lua` | The public launcher |

The last two are the files in the release package's `payload` folder.

The build steps in `build/steps/` were generated once from the real release builds, with every developer folder replaced by a placeholder for wherever you put the source. Compiles run in parallel; everything else runs in order. The Nintendo 64 core is built from the 75 objects its link actually used, nine of them a second time at `-O2`. (`source/BUILDING.md` gives other numbers for this; that sentence is wrong and is corrected in [ERRATA.md](../ERRATA.md).)

## Reproducibility, and its limits

**What is verified:** the final source archive was extracted into a new, empty folder, and `bash build/build_all.sh` was run unmodified. All nine files came out identical to the release.

**What that does and does not prove:**

| Status | What it means |
|---|---|
| ✅ Verified | A fresh copy of the source, with no private files and no hand-made folder layout, rebuilds the released programs, bundle and launcher byte for byte |
| ⚠️ Same toolchain needed | Identical bytes need gcc 15.2.0 and binutils 2.46 |
| ⚠️ One machine | The test ran in a fresh folder on the developer's PC under WSL, not on a second computer |
| ⚠️ Other compilers | Not tested. Expect working programs and a FAIL from the comparison |
| ℹ️ Upstream tarballs | Not included. The source holds the files that were compiled from parallel-n64 (commit `0b38167`) and SoftRDP (`8444c312`), with LUAp0rt's edits applied, their Makefiles and the edit scripts |
| ℹ️ Interface pack | Not rebuilt by `build_all.sh`. Its generators and steps are included: see below |
| ℹ️ Original build drivers | Kept unchanged in `source/build_scripts/` as a record. They compare against private reference builds and cannot run elsewhere; `build/` is the portable path |

Three small things differ from the original release builds, and the final comparison covers each of them: the PlayStation programs get a neutral source path from the compiler instead of from an edit after linking; the launcher's log address is set in its template before building; and the launcher tool runs through a wrapper that pins the archive's copies of two edit scripts. `source/BUILDING.md` explains each.

## Getting an exact copy of the source

`source/` is the archive `LUAp0rt_v1.0_source.zip`, file for file. Two ways to be sure of that:

- **Check the clone.** Every file in the archive is listed in `source/MANIFEST.sha256`:
  ```bash
  cd source
  sha256sum -c --quiet MANIFEST.sha256 && echo "the source tree is the archive"
  ```
- **Use the archive.** Download `LUAp0rt_v1.0_source.zip` from the [release page](../../../../releases/latest), check its SHA-256 against the release notes, and build from the extracted folder.

The repository's `.gitattributes` turns off line-ending conversion for `source/`, so a clone on Windows or Linux gets the same bytes. If the check above fails on a Windows clone, your git has converted line endings: clone again inside WSL.

## Changing something

- Edit the source, run `bash build/build_all.sh`, and read the last lines. The comparison is now expected to fail **for the program you changed**, and for the bundle that contains it. Any other FAIL means your change reached further than you meant.
- Each step's full log is in `source/build_work/<step>.log`.
- `source/records/<program>_compile_commands.txt` lists every compiler command, and `<program>_inputs.txt` every file the compiler read.
- A changed program cannot be sent with `Start_LUAp0rt.bat`: the start script refuses files that are not the released ones. That is deliberate.
- Test on hardware. A PC cannot tell you how the console will schedule your threads or how your sound will arrive. See [PERFORMANCE.md](../PERFORMANCE.md#how-the-numbers-were-taken).

## The interface pack

`assets/luaport_assets.pak` in the release holds the menu's letters, tiles, backdrop, music and sounds. It is data, not a program, and all of it is made by LUAp0rt's own generators, which are in the source:

| Part | Made by |
|---|---|
| Letters | `mkassets.py`, which draws **Ubuntu Sans** into bitmaps with Pillow |
| System tiles and the backdrop | `mkassets.py` and `mkassets_n64.py`: drawn in code, no image file is read |
| The eight menu sounds | `fv1_sfx.c`: synthesized from sine waves |
| The music | `mkassets.py`'s pad with the piano from `fv1_music.c`: synthesized, no samples or recordings |
| The pack itself | `make_pack_v1.py`, run by `fv1_audio_test.sh` |

Regenerating the pack byte for byte depends on the Pillow and font versions and was not attempted. The exact steps are in [`source/BUILDING.md`](../../source/BUILDING.md).
