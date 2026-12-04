# Credits

LUAp0rt stands on the work of many people. Thank you.

## LUAp0rt

- **NBT — Creator and Lead Developer of LUAp0rt.**
- Development assistance from Anthropic's Claude models: Claude for the runtime, emulator integration and test tools;
  Fable for the menu, Setup, sounds and music.

## Emulators and their authors

| System | Project | Authors | Licence |
|---|---|---|---|
| Game Boy Advance | **gpSP** (libretro fork) | Exophase, notaz, davidgfnet and contributors | GPL-2.0-or-later |
| Super Nintendo | **LakeSnes** | angelo_wf and contributors | MIT |
| Super Nintendo chips | Super FX and Cx4 from **FBNeo**'s SNES driver, derived from **ares** | elzo_d, dink (FBNeo); the ares team, Near et al. | MIT; ares: ISC |
| PlayStation | **PCSX-ReARMed** (through LuaPSX), with the **dfxvideo** renderer | notaz and the PCSX-ReARMed team; the PCSX team; Pete Bernert (P.E.Op.S. dfxvideo) | GPL-2.0-or-later |
| PlayStation, Enhanced 2× | **psx_gpu** renderer from PCSX-ReARMed | Gilead Kutnick "Exophase" | GPL-2.0-or-later |
| Nintendo 64 | **parallel-n64** (libretro) with **mupen64plus-core** | the libretro team; Richard Goedeken (Richard42), John Chadwick (NMN), James Hood (Ebenblues), Scott Gorman (okaygo), Scott Knauert (Tillin9), Jesse Dean (DarkJezter), Louai Al-Khanji (slougi), Bob Forder (orbitaldecay), Jason Espinosa (hasone), HyperHacker and others | GPL-2.0 |
| Nintendo 64 RSP | **cxd4** RSP | cxd4 | CC0 1.0 |
| Nintendo 64 renderer | **SoftRDP** | PixelMechanic0 | MIT |
| Nintendo 64 renderer, RDP code | **CEN64 RDP** (in SoftRDP) | Ville Linde, Ryan Holtz, Vas Crabb, Aaron Giles; Rupert Carmichael | BSD-3-Clause |
| Nintendo 64 renderer, span-buffer model | **cen64** | Tyler J. Stachecki; Rupert Carmichael | BSD-3-Clause |
| Nintendo 64 renderer, material | **paraLLEl-RDP** (in SoftRDP) | Themaister | MIT |

## The PS5 side

- **LuaPSX** by soniciso1 — the PS5 runtime that every LUAp0rt program uses, parts of the launcher, and the sender.
  GPL-2.0-or-later.
- **EmuC0re** by egycnq — the pattern LuaPSX's runtime follows.
- **SnesC0re** — the source of LakeSnes's files used here.
- **GhostLdr** by asylumexp — the technical reference for how LUAp0rt reaches USB drives (MIT licence).

## Fonts

- **Ubuntu Sans** by Canonical — the letters in LUAp0rt's interface. Ubuntu Font Licence 1.0.

## Artwork

- Cover art that LUAp0rt Setup downloads comes from the **Libretro thumbnails** project and belongs to its owners. It is
  fetched for your own use and is not part of LUAp0rt.

## Music and sounds

- LUAp0rt's menu music, its piano part and its menu sounds are original, made for LUAp0rt in code (synthesized; no
  samples or recordings).

The full licence of each component is listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
