# Third-party notices for LUAp0rt 1.0

LUAp0rt is free software, released under the **GNU General Public License, version 2 or (at your option) any later
version** (see `LICENSE`). It is built on the work of the projects below. This file records what each part is made of and
under which licence. It is not legal advice.

## The programs inside the LUAp0rt bundle

The bundle (`payload\luaport.LUAP0RT_FDX.bundle.bin`) holds six separate programs: LUAp0rt's menu (the frontend) and
five emulator programs. The launcher loads one at a time.

| Program | Built from | Licence |
|---|---|---|
| Frontend (the menu) | LUAp0rt's own code; the PS5 runtime adapted from LuaPSX | GPL-2.0-or-later |
| Game Boy Advance | **gpSP** (libretro fork; Exophase, notaz, davidgfnet and contributors) + LUAp0rt adapter | GPL-2.0-or-later |
| Super Nintendo | **LakeSnes** (angelo_wf and contributors) + LUAp0rt adapter; SA-1 chip: LUAp0rt's own code, written from public hardware documentation; Super FX and Cx4 chips: from **FBNeo**'s SNES driver (elzo_d, dink), which derives from **ares** (ares team, Near et al.) | LakeSnes: MIT (`licenses/LakeSnes_LICENSE.txt`); FBNeo SNES driver: MIT (`licenses/FBNeo_SNES_LICENSE.txt`), carrying ares's ISC notice (`licenses/ares_LICENSE.txt`); the combined program: GPL-2.0-or-later |
| PlayStation | **PCSX-ReARMed** through LuaPSX, with the **dfxvideo** renderer (Pete Bernert, P.E.Op.S.) + LUAp0rt adapter | GPL-2.0-or-later |
| PlayStation, Enhanced 2× | the same, with PCSX-ReARMed's **psx_gpu** renderer (Gilead Kutnick "Exophase") | GPL-2.0-or-later |
| Nintendo 64 | **parallel-n64** (libretro) at commit 0b38167: **mupen64plus-core** (GPL-2.0), **cxd4** RSP (its `COPYING`: CC0 1.0); the **SoftRDP** renderer (PixelMechanic0, MIT), which contains RDP code from **CEN64 RDP** (BSD-3-Clause: Ville Linde, Ryan Holtz, Vas Crabb, Aaron Giles; Rupert Carmichael) and material from **paraLLEl-RDP** (MIT); a span-buffer model from **cen64** (Tyler J. Stachecki, Rupert Carmichael; BSD-3-Clause) + LUAp0rt adapter | GPL-2.0 as a whole; SoftRDP and paraLLEl-RDP: MIT (`licenses/SoftRDP_MIT.txt`, `licenses/SoftRDP_parallel-rdp_MIT.txt`); CEN64 code: BSD-3-Clause (`licenses/SoftRDP_cen64-rdp_BSD-3-Clause.txt`, `licenses/cen64_BSD-3-Clause.txt`); SoftRDP's own notices: `licenses/SoftRDP_THIRD_PARTY_NOTICES.md` |

All six programs share LUAp0rt's PS5 runtime, adapted from **LuaPSX** by soniciso1 (GPL-2.0-or-later). The launcher
contains code from LuaPSX's `psx.lua.in`. The sender `payload\send.py` is LuaPSX's `send2.py` with an edited description
(GPL-2.0-or-later).

The Nintendo 64 program does not contain the angrylion renderer. The Super Nintendo program does not contain snes9x
code and does not include the DSP-1 chip (games that need it are not supported). No Nintendo or Sony data is included:
the Cx4 chip's data table is computed in code.

The GNU GPL version 2 is in `LICENSE` and `licenses/GPL-2.0.txt`.

### Source code

The complete corresponding source code of LUAp0rt 1.0 (all six programs, the launcher, the runtime, the build scripts
and the PC tools) is published as a separate archive next to this release: `LUAp0rt_v1.0_source.zip`.

## USB access

LUAp0rt's way of reaching USB drives on the PS5 was written for LUAp0rt, using the documented mechanism of **GhostLdr**
by asylumexp as its technical reference. GhostLdr is under the MIT licence; its notice is in `licenses/GhostLdr_MIT.txt`.
LUAp0rt contains no GhostLdr code or binaries.

## The interface pack (`assets\luaport_assets.pak`)

Made entirely by LUAp0rt's own generators: the system tiles and backdrop are drawn in code and reproduce no product's
logo or artwork. The menu music, its piano part and the eight menu sounds are original, synthesized in code with no
samples or recordings. The letters are drawn as bitmaps from the **Ubuntu Sans** font, version 1.006: Copyright 2011,
2022, 2023 Canonical Ltd., designed by Dalton Maag Ltd, licensed under the **Ubuntu Font Licence 1.0**. The font file
itself is not included. Notice: `licenses/UbuntuSans_NOTICE.txt`; licence: `licenses/UFL-1.0.txt`. "Ubuntu" and
"Canonical" are registered trademarks of Canonical Ltd.; LUAp0rt is not endorsed by Canonical.

The generators are in the source archive: `mkassets.py` (letters, tiles, backdrop, the first sounds and the music's
pad), `mkassets_n64.py` (the Nintendo 64 tile), `fv1_sfx.c` (the eight menu sounds), `fv1_music.c` (the piano) and
`make_pack_v1.py` (which assembles the pack). See `BUILDING.md` there.

## The PC tools

LUAp0rt Setup, the artwork and music tools, the batch files and the start script are LUAp0rt's own (GPL-2.0-or-later).
They need Python and, for artwork and music, Pillow, which you install yourself.

## Cover artwork

No artwork is included. If you ask it to, Setup downloads covers from the Libretro thumbnails project for your own use.
Those images belong to their owners: do not pass artwork packs on.

## Trademarks

LUAp0rt is not affiliated with or endorsed by Sony Interactive Entertainment, Nintendo, Sega or any game publisher. PlayStation, PlayStation 2 and PS5 are trademarks of Sony Interactive Entertainment; Game Boy Advance, Super Nintendo, Nintendo 64 and Nintendo GameCube are trademarks of Nintendo; Dreamcast is a trademark of Sega. These names are used only to say which systems LUAp0rt's menu shows; they belong to their owners.

## Not included

LUAp0rt contains and distributes **no games, no BIOS files, no console firmware or system files, no host application and
no Lua loader.** You provide your own legitimately obtained games and any system files they need.
