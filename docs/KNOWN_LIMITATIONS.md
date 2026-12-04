# LUAp0rt 1.0: compatibility and known limitations

This page says plainly what works, what was tested, and what does not work yet.

## Tested environment

| | |
|---|---|
| Console | PS5, system software 7.61. LUAp0rt 1.0's programs were tested on a PS5 in several sessions; earlier test builds also ran on a second PS5. |
| Host application | Star Wars: Racer Revenge (CUSA03474), through its Lua loader |
| Lua loader | Luac0re |
| PC | Windows 11 with Python 3 |
| USB drive | exFAT, plugged directly into the PS5: a USB flash drive and a USB SSD have been used |

Other setups are untested. Windows 10 has not been tested yet.

## Two known limitations in 1.0

1. **Nintendo 64 at Enhanced 2× is not full speed.** In Native resolution, the tested Nintendo 64 games run at full speed
   (Ocarina of Time, Mortal Kombat 4 and Super Mario 64: 60 frames per second, clean sound). At **Enhanced 2×** the console
   cannot keep up: Super Mario 64 runs at about 45 of 60 frames per second, and **the sound crackles**. Use Native for the
   best experience; Enhanced 2× is there for a sharper picture where you accept the slowdown.
2. **PlayStation games pause for about a second when they save.** When a PlayStation game writes its memory card, the
   game stops for about 0.8 seconds and the sound drops out briefly. It happens at each save (some games save
   automatically, for example right after starting). Nothing is lost; play continues normally.

## Game Boy Advance (gpSP)

- `.gba`, unzipped. Your own `gba_bios.bin` is **required**.
- Full speed (about 59.7 frames per second) with clean sound in the tested games.
- The save is written when you leave the game with the four-button hold (L1 + R1 + L2 + R2).

## Super Nintendo (LakeSnes)

- `.sfc` / `.smc`.
- **Enhancement chips:** SA-1 (for example Super Mario RPG), Super FX (for example Star Fox) and Cx4 (for example Mega
  Man X2) are supported. **DSP-1 games (for example Super Mario Kart, Pilotwings) and other chips are not supported**;
  LUAp0rt refuses to start them (`code -723`).
- A game may pause for under a second right after it starts, and when it writes its save.
- PAL games run with NTSC timing. A save file of the wrong size blocks the game (`code -725`).

## PlayStation (PCSX-ReARMed through LuaPSX)

- `.cue` (with its `.bin` tracks) or `.pbp`. `.chd` and `.m3u` are not played. Multi-disc games are listed one entry per
  disc.
- BIOS: `bios\ps1\ps1_bios.bin` (512 KiB) recommended; without it a built-in replacement BIOS runs fewer games.
- Native and Enhanced 2× both run at about full speed in the tested games.
- See limitation 2 above: a pause of about 0.8 seconds at each memory-card save.

## Nintendo 64 (parallel-n64 / mupen64plus, SoftRDP renderer)

- `.z64`, `.n64`, `.v64` (any byte order). One save file per game.
- Native: full speed in the tested games (see above). Other games are not tested; demanding games may run below full
  speed.
- See limitation 1 above: Enhanced 2× is below full speed, with crackling sound.
- LUAp0rt's Nintendo 64 program uses several of the console's processor cores. If the console refuses that, the game
  still runs, in LUAp0rt's earlier, slower arrangement.

## Saves and backups

- Saves stay on the console. With backups turned on (Setup does it), LUAp0rt copies a game's save to the USB drive after
  you leave a game whose save changed, and keeps the newest and the previous copy.
- **Restoring a backup to the console is not automatic** and has no menu entry in this version. Keep the drive's
  `saves` folder safe.
- Always leave a game with the four-button hold before you exit LUAp0rt or close the host application.

## Starting and stopping

- Starting LUAp0rt needs a Windows PC with Python, every time. After the menu appears, LUAp0rt does not use the PC.
- If nothing appears on the TV, close the host application completely and try once more: some consoles cannot give
  LUAp0rt the memory it needs on the first try.
- LUAp0rt cannot return you straight to the PS5 home screen; Exit LUAp0rt returns to the host application.

## Not available in this version

Save states, fast-forward, cheats, link play, controller remapping, an on-screen version number. The PlayStation 2,
Dreamcast and GameCube tiles are shown as **COMING SOON**: they cannot be played in 1.0.

## Diagnostic log

The released launcher sends no diagnostic log off the console. (Development builds send one to a PC on the local
network.)
