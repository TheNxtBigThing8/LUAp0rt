# Building LUAp0rt from source

LUAp0rt 1.0's complete source code is published next to the release as **`LUAp0rt_v1.0_source.zip`**. Its
`BUILDING.md` lists, for each of the six console programs, the source folders, the build script and the order in which
the steps were run, and the SHA-256 of every file the released programs were built from.

To build: extract the source archive in WSL or Ubuntu (x86-64) into a folder whose path has no spaces, and run
`bash build/build_all.sh`. It builds the six console programs, the bundle and the launcher from the archive alone, then
compares each result with this release byte for byte. Identical bytes need the same compiler (gcc 15.2.0, binutils
2.46); other versions build working programs whose bytes differ.

## What is in the release

| File | What it is |
|---|---|
| `payload\luaport.LUAP0RT_FDX.bundle.bin` | the six console programs: frontend, Game Boy Advance, Super Nintendo, PlayStation, PlayStation Enhanced 2×, Nintendo 64 |
| `payload\luaport.LUAP0RT_FDX.lua` | the launcher the Lua loader runs; it loads the bundle's programs |
| `payload\send.py` | the sender (LuaPSX's `send2.py`), which sends the launcher and the bundle to the loader |
| `payload\start_luaport.py`, `Start_LUAp0rt.bat` | check the three files above, then run the sender once |
| `native\apps\guirev2\tools\` | LUAp0rt Setup and the artwork and music tools (Python) |
| `assets\luaport_assets.pak` | the interface pack: tiles, backdrop, music, menu sounds, letters |

## Toolchain

The console programs were built on Windows 11 with WSL (Ubuntu), gcc and binutils for x86-64, as freestanding programs
for LUAp0rt's PS5 runtime (adapted from LuaPSX). The source archive's `BUILDING.md` records the exact versions.

## Licence

LUAp0rt is free software under the GNU General Public License, version 2 or (at your option) any later version. See
`LICENSE`, `THIRD_PARTY_NOTICES.md` and the `licenses` folder.
