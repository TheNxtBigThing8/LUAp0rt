# Project evolution

How one Game Boy Advance emulator became a platform.

![Timeline: LUAp0rt GBA v0.0.1, v0.1.0 and v0.2.0 in September 2026, then LUAp0rt 1.0 in December 2026](assets/evolution.svg)

## The idea was there from the start

LUAp0rt GBA v0.0.1 described itself as two things joined together: **LUAp0rt**, "a reusable runtime and platform architecture", and **gpSP**, a Game Boy Advance emulator core. The runtime handled the console: memory, video, sound, controllers, files and the life of a session. gpSP handled the Game Boy Advance. A thin layer between them, the adapter, was the only part that knew about both.

That split is the whole project. If the runtime really is separate from the emulator, then a second emulator should need only a second adapter. Version 1.0 is that claim put to the test four times.

## September 2026: LUAp0rt GBA

| Version | What it brought |
|---|---|
| **v0.0.1** | Game Boy Advance on the PS5: a ROM picker, controls, sound, persistent saves for the five common save types, and demand paging for large cartridges. Validated on hardware and frozen. |
| **v0.1.0** | A Windows desktop launcher: guided setup, a game checklist, and one button to send games and start the emulator. The emulator itself was unchanged. |
| **v0.2.0** | Launcher 2.0: console listings, batch transfers, and a faster start. The emulator itself was unchanged. |

In these versions, games were sent from the PC to the console's temporary storage over the network, up to 64 at a time.

## October to December 2026: becoming a platform

The work between v0.2.0 and 1.0 happened in the order a platform needs it:

1. **A real menu.** The ROM picker gave way to a frontend with system tiles, game pages and cover artwork. Getting it from 3 frames per second to a steady 60 meant learning how the console's display memory wants to be used.
2. **USB drives.** Reading games straight from a USB drive lifted the old 64-game ceiling and ended the wait for network transfers. It also made room for artwork, music and save backups.
3. **A launcher that swaps programs.** One program is loaded at a time: the frontend hands over to an emulator and gets control back when you leave the game. The hand-over is a small, fixed block of data, the *launch block*, that every program reads the same way.
4. **A second system, then a third and a fourth.** Super Nintendo (LakeSnes), PlayStation (PCSX-ReARMed, with a second program for Enhanced 2×) and Nintendo 64 (parallel-n64). Each arrived as an adapter. The runtime underneath stayed the same in its essentials.
5. **Saves worth trusting.** Backups to the USB drive, with a previous copy kept, every copy checked, and blank or damaged saves refused.
6. **Sound, system by system.** Each system had its own audio problem, and each was fixed by measuring on the console and then listening. See [PERFORMANCE.md](PERFORMANCE.md#audio).
7. **Nintendo 64 at full speed.** From about 19 frames per second in the first playable build to 60, ending with the move from three logical CPUs to six.
8. **A release anyone can check.** Licences audited, a renderer replaced so the whole Nintendo 64 program could be published, the complete source archived, and a build that reproduces the released files byte for byte.

Before 1.0 was called finished, it was tested the way a newcomer would meet it: the public package, a brand-new USB drive, Setup from the first screen, the public launcher, a game, and a clean exit.

## What changed for people using it

| What | LUAp0rt GBA v0.2.0 | LUAp0rt 1.0 |
|---|---|---|
| Systems | Game Boy Advance | Game Boy Advance, Super Nintendo, PlayStation, Nintendo 64 |
| Where games live | Sent to the console over the network, up to 64 | On your USB drive |
| Preparing games | The desktop launcher's checklist | LUAp0rt Setup |
| Starting | `LUAp0rt-Launcher.exe` | `Start_LUAp0rt.bat` (needs Python) |
| On the console | A ROM picker | The unified frontend, with artwork, favourites and settings |
| Saves | On the console | On the console, with automatic backups to the USB drive |
| Graphics | Native | Native, and Enhanced 2× on PlayStation and Nintendo 64 |

The v0.2.0 desktop launcher is not part of 1.0 and does not start it. A new launcher that needs no Python is [planned](ROADMAP.md#a-launcher-without-python).

## What comes next

The platform's next major objective is **LUAp0rt-to-LUAp0rt netplay**, built the way the platform is: the generic transport, session and synchronization work in the runtime, and each system's own multiplayer behaviour in its adapter. It has not been started. The [roadmap](ROADMAP.md) says what is implemented, planned, proposed and paused.

## Nothing was removed

- Versions 0.0.1, 0.1.0 and 0.2.0 remain on the [Releases](../../../releases) page with their downloads.
- Their tags and the full commit history are unchanged. The v0.2.0 tree can be browsed at any time through its tag.
- Their documents and credits are kept in [docs/legacy](legacy/README.md).

## What stayed the same

- **Created by NBT.** NBT — Creator and Lead Developer of LUAp0rt.
- **Free software**, under the GNU GPL version 2 or later, with every upstream project credited and its licence included.
- **No games, no BIOS files, no console firmware.** Not included, not linked, and not going to be.
- **Say only what was tested.** No game is promised to work. What was measured is written down, with its limits.
