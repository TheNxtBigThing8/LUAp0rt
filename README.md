<p align="center">
  <img src="docs/assets/banner.svg" width="100%" alt="LUAp0rt: One Runtime. Multiple Systems. An Extensible Foundation. A reusable runtime and multi-system emulation platform for PlayStation 5.">
</p>

<p align="center">
  <a href="../../releases/latest"><img src="docs/assets/download-button.svg" width="300" alt="Download LUAp0rt 1.0"></a>
</p>

<p align="center">
  <a href="#quick-start"><b>Quick Start</b></a> &nbsp;·&nbsp;
  <a href="#the-platform">The platform</a> &nbsp;·&nbsp;
  <a href="#how-it-works">How it works</a> &nbsp;·&nbsp;
  <a href="#measured-on-real-hardware">Performance</a> &nbsp;·&nbsp;
  <a href="#roadmap">Roadmap</a> &nbsp;·&nbsp;
  <a href="#for-developers">Developers</a> &nbsp;·&nbsp;
  <a href="#credits">Credits</a>
</p>

<br>

**LUAp0rt** brings your own **Game Boy Advance (GBA), Super Nintendo (SNES), PlayStation (PS1) and Nintendo 64 (N64)** games to the **PlayStation 5 (PS5)**: one console-style menu, straight from a USB drive.

It is built on one idea. Video, sound, controllers, saves, USB files and memory are solved **once**, in a reusable runtime, and every emulator is a small, independent adapter on top of it. LUAp0rt began as a single Game Boy Advance emulator. Version 1.0 is that runtime grown into a platform.

<p align="center">
  <img src="docs/assets/at-a-glance.svg" width="100%" alt="LUAp0rt 1.0 at a glance: 1 reusable runtime. 4 integrated emulator systems: GBA, SNES, PS1, N64. 6 logical CPUs in the validated scheduling configuration. Free and open source. Native emulation inside the retail PS5 sandbox.">
</p>

> [!IMPORTANT]
> LUAp0rt contains **no games, no BIOS files and no console firmware**. You use your own, legitimately obtained copies. LUAp0rt is an independent homebrew project. It is not affiliated with or endorsed by Sony Interactive Entertainment, Nintendo or Sega.

<br>

## Quick Start

<p align="center">
  <img src="docs/assets/install-steps.svg" width="100%" alt="Step 1: connect a USB drive to your PC. Step 2: run LUAp0rt Setup and add your games. Step 3: plug the drive into your PS5 and start LUAp0rt.">
</p>

> [!NOTE]
> **LUAp0rt is started on the PS5 through [Luac0re](https://github.com/Gezine/Luac0re), created by Gezine.** Luac0re is what makes running LUAp0rt possible. Thank you, Gezine.

### Before you begin (one time)

| Where | You need | Get it here |
|---|---|---|
| **PS5** | **Luac0re 2.4b by Gezine**, working in *Star Wars Racer Revenge* | Official release: **[Luac0re 2.4b](https://github.com/Gezine/Luac0re/releases/tag/2.4b)**. It needs its own save preparation first: [the PS5 side](#the-ps5-side-luac0re-by-gezine) |
| **PC** | **Python 3.8 or newer** | Official download: **<https://www.python.org/downloads/>**. Tick **"Add python.exe to PATH"** in the installer: [details](#installing-python-on-windows) |
| **PC** | **LUAp0rt 1.0** | Download [`LUAp0rt_v1.0.zip`](../../releases/latest) and unzip it into a folder |
| **Yours** | A USB drive, your own games, and BIOS files for some systems | [What you need](#what-you-need) |

### 1. Connect a USB drive to your PC

Any USB flash drive or USB SSD formatted as **exFAT** (recommended) or FAT32. Nothing on it is deleted or formatted.

### 2. Run LUAp0rt Setup and add your games

Double-click **`LUAp0rt_Setup.bat`**. Setup walks you through every step in a window:

1. **Choose your drive**, then press **Prepare the drive**. Setup creates one folder, `LUAp0rt`, and puts everything inside it.
2. **Add your games** with *Add Folder* (or *Add games* on a system's row). You do not need to sort anything: Setup recognises each game's system by its file type.
3. **Pick the menu music** and let Setup **find cover artwork** for your games.

When Setup says **"Your drive is ready"**, eject the drive safely.

### 3. Connect the drive to your PS5 and start LUAp0rt

1. Plug the drive into your PS5.
2. Start *Star Wars Racer Revenge* and start Luac0re the way its instructions describe (**OPTIONS > HALL OF FAME**). Leave its listener waiting.
3. On the PC, double-click **`Start_LUAp0rt.bat`**: this is LUAp0rt's official launcher. Type your PS5's network address (PS5: *Settings > Network > View Connection Status*), then type `SEND`.
4. A few seconds later the LUAp0rt menu appears on your TV. Pick a system, pick a game, press **Play**.

To leave a game, hold **L1 + R1 + L2 + R2** for a moment. Next time, you only need step 3.

**The full walkthrough, with troubleshooting: [docs/GETTING_STARTED.md](docs/GETTING_STARTED.md).**

### The PS5 side: Luac0re by Gezine

LUAp0rt is a program that **Luac0re** runs. Luac0re is the Lua loader created by **Gezine**, and its listener is what receives LUAp0rt from your PC.

- **Official source:** <https://github.com/Gezine/Luac0re>
- **Official release:** [Luac0re 2.4b](https://github.com/Gezine/Luac0re/releases/tag/2.4b)

Luac0re has to be working on your PS5 before LUAp0rt can start. Luac0re's own instructions list what that takes:

| Prerequisite | What Luac0re's instructions say |
|---|---|
| **The game** | *Star Wars Racer Revenge*, disc or digital, USA (CUSA03474) or EU (CUSA03492) |
| **Luac0re's save data** | Luac0re comes with its own save for the game. It is larger than the game's normal save, so a save you already have cannot be used: **re-signing the included save for your account is mandatory** |
| **A way to re-sign and import the save** | Luac0re points to the [remote_lua_loader setup guide](https://github.com/shahrilnet/remote_lua_loader/blob/main/SETUP.md). For a PS5, that guide asks for a PSN-activated PS5 and a jailbroken PS4 on a firmware no newer than the PS5's, and it brings the save to the PS5 on a USB drive through the PS5's own settings |
| **Starting it** | Run the game and open **OPTIONS > HALL OF FAME** |

Gezine's instructions are the authority on all of this, and they can change: follow them, not this summary. LUAp0rt does not include Luac0re, the game or any save data.

LUAp0rt 1.0 was tested on PS5 system software 7.61 with the USA version of the game (CUSA03474). Other setups are untested.

### Installing Python on Windows

LUAp0rt Setup and the launcher are small Python programs, so your PC needs Python 3.8 or newer. It is free.

1. Open the official download page: **<https://www.python.org/downloads/>** and press the yellow **Download Python** button.
2. Run the installer. On its first screen, tick **"Add python.exe to PATH"**, then choose **Install Now**.
3. That's all. If Setup needs one extra package (Pillow, for cover artwork), it asks you before installing it.

### What you need

| You need | Details |
|---|---|
| **A PS5 with Luac0re working** | [Luac0re by Gezine](https://github.com/Gezine/Luac0re), in *Star Wars Racer Revenge*: see [the PS5 side](#the-ps5-side-luac0re-by-gezine). **LUAp0rt does not include Luac0re, the game or any save data.** |
| **A Windows PC** | Windows 11 (tested) or Windows 10 (not yet tested), on the same home network as the PS5, with [Python 3.8 or newer](#installing-python-on-windows) |
| **A USB drive** | exFAT (recommended) or FAT32, plugged directly into the PS5. Not NTFS |
| **Your own games** | See [supported systems](#supported-systems). Unzipped |
| **Your own BIOS files** | **Game Boy Advance:** `gba_bios.bin` is **required** for GBA games. **PlayStation:** a PlayStation BIOS is recommended; without one, a built-in replacement runs fewer games. **Super Nintendo and Nintendo 64:** none needed. Setup's *Add BIOS file* button puts them in the right place |

<br>

## The platform

<p align="center">
  <img src="docs/assets/experience.svg" width="100%" alt="A polished frontend: one menu for every system. USB loading: your games live on a USB drive and are found automatically. Cover artwork, matched to your games by LUAp0rt Setup. Save mirroring: saves backed up to the drive, with a previous copy kept.">
</p>

| | In LUAp0rt 1.0 |
|---|---|
| **One reusable runtime** | One platform layer provides video, audio, input, timing, saves, USB files, memory and threads. Every program is built on it |
| **Independent adapters** | Each system is an emulator core plus a LUAp0rt adapter. One can be improved, replaced or added without touching the others |
| **Seamless switching** | Only one program is in memory at a time. It is checked byte for byte before it runs, and its memory is taken back when it returns. Menu to game to another system, with no restart |
| **Native, inside the sandbox** | The emulators are native PS5 programs that run inside the sandbox of a retail console. Nothing is installed, and nothing stays on the console except your game saves |
| **Six logical CPUs** | Programs inherit three logical CPUs. The Nintendo 64 program places its render workers on three more, chosen by measuring the console, and falls back to three if the console refuses |
| **Saves you can trust** | Saves stay on the console and are mirrored to the USB drive: the newest and the previous copy, each checked after writing. A blank or damaged save never replaces a good backup |
| **Picture and sound** | Native and Enhanced 2× rendering on PlayStation and Nintendo 64. Super Nintendo SA-1, Super FX and Cx4 chips. Sound fixed system by system, and passed by ear |
| **Free and open source** | GNU GPL version 2 or later, with the complete source. One command rebuilds every program, and with the tested toolchain the result matches the release byte for byte |

### Supported systems

| System | Emulator core | Game files | Graphics | On the tested games |
|---|---|---|---|---|
| **Game Boy Advance** (GBA) | gpSP | `.gba` | Native | Full speed, clean sound |
| **Super Nintendo** (SNES) | LakeSnes, with SA-1, Super FX and Cx4 chips | `.sfc` `.smc` | Native | Full speed, clean sound |
| **PlayStation** (PS1) | PCSX-ReARMed | `.cue` with its `.bin` files, or `.pbp` | Native or Enhanced 2× | About full speed in both modes |
| **Nintendo 64** (N64) | parallel-n64 (mupen64plus) with the SoftRDP renderer | `.z64` `.n64` `.v64` | Native or Enhanced 2× | Native: full speed, clean sound. Enhanced 2×: [below full speed](#known-limitations) |

> [!NOTE]
> **PlayStation discs:** LUAp0rt 1.0 starts `.cue` (with its `.bin` tracks) and `.pbp` games. `.chd` and `.m3u` files are **not** supported in 1.0, and Setup leaves them out when it copies your games.

No list of working games is promised. "Tested games" means the games used in LUAp0rt's hardware test sessions: see [docs/PERFORMANCE.md](docs/PERFORMANCE.md).

<br>

## How it works

<p align="center">
  <img src="docs/assets/architecture.svg" width="100%" alt="Architecture: on the PC, LUAp0rt Setup prepares the USB drive and Start_LUAp0rt sends LUAp0rt to the console. On the PS5, Luac0re runs the LUAp0rt launcher, which loads one program at a time: the frontend or an emulator program. Every program is an emulator core plus a LUAp0rt adapter, and all of them share the LUAp0rt runtime.">
</p>

- **On your PC**, *LUAp0rt Setup* prepares the USB drive, and *Start_LUAp0rt* checks LUAp0rt's files and sends them to the console once. After the menu appears, the PC is no longer used.
- **On the PS5**, the *LUAp0rt launcher* receives one bundle that holds six programs: the frontend and five emulator programs. It loads one at a time.
- **Every program** stands on the same **LUAp0rt runtime**. That is why a new system needs an adapter, not a new platform.

More detail: [docs/developer/ARCHITECTURE.md](docs/developer/ARCHITECTURE.md).

<br>

## Measured on real hardware

Everything below was measured on a real PS5, not estimated on a PC.

<p align="center">
  <img src="docs/assets/performance-n64.svg" width="100%" alt="Nintendo 64 speed on PS5 hardware, where 60 is full speed. Ocarina of Time file select, Native: 50.8 before, 60.0 in LUAp0rt 1.0. Mortal Kombat 4 practice menu, Native: 47.8 before, 60.0. Super Mario 64, Native: full speed before and after. Super Mario 64 at Enhanced 2x: 31.5 before, 45.5, still below full speed.">
</p>

| System | Result on the tested games |
|---|---|
| **Game Boy Advance** | Full speed (59.7 frames per second), no audio starvation |
| **Super Nintendo** | Full speed (59.7 frames per second), no audio starvation; Super FX 3D scenes without crackle |
| **PlayStation** | About full speed at Native and at Enhanced 2× |
| **Nintendo 64, Native** | 60.0: full speed with clean sound, in heavy scenes that ran at 43 to 51 before the scheduling work |
| **Nintendo 64, Enhanced 2×** | 45.5 of 60 in Super Mario 64 (from about 31): faster, but not full speed, and the sound crackles |

The Nintendo 64 gains come from spreading the renderer's workers over **six logical CPUs instead of three**, and from exact renderer shortcuts that skip work whose result cannot be seen. The method, every number and its limits: **[docs/PERFORMANCE.md](docs/PERFORMANCE.md)**.

### Known limitations

LUAp0rt says plainly what does not work yet.

- **Nintendo 64 at Enhanced 2× is not full speed.** Super Mario 64 runs at about 45 of 60 frames per second, and **the sound crackles**. Native runs the tested games at full speed with clean sound.
- **PlayStation games pause for about 0.8 seconds when they save**, with a brief sound dropout. Nothing is lost. Super Nintendo games pause for under a second.
- **Super Nintendo games that need the DSP-1 chip** (for example *Super Mario Kart*) are not supported. SA-1, Super FX and Cx4 games are.
- **PlayStation `.chd` and `.m3u` files** are not supported. Use `.cue` or `.pbp`.
- **Starting LUAp0rt needs a Windows PC with Python**, every time. LUAp0rt returns to the game it was started from, not to the PS5 home screen.
- **Restoring a save backup to the console is not automatic** in 1.0.
- PlayStation 2, Dreamcast and GameCube tiles are shown as *coming soon*. They cannot be played.

The full list: [docs/KNOWN_LIMITATIONS.md](docs/KNOWN_LIMITATIONS.md). Three sentences in the 1.0 release files are worded wrongly; they are corrected in [docs/ERRATA.md](docs/ERRATA.md).

<br>

## Roadmap

| Work | Status |
|---|---|
| Runtime, four systems, unified frontend, USB libraries, artwork, save backups, reproducible source build | ✅ **In LUAp0rt 1.0** |
| **LUAp0rt-to-LUAp0rt netplay** | 🎯 **Major objective.** Not started |
| Further scaling and rendering improvements, including full-speed Nintendo 64 at 2× | 🔭 Planned |
| Additional emulator adapters | 🔭 Planned |
| Wider compatibility and better save handling, including shorter save pauses | 🔭 Planned |
| **LAMS**, the LUAp0rt Adaptive Memory System | 📐 Proposed |
| GPU rendering (RADV) | ⏸️ Paused research |

**The biggest goal ahead is netplay between two consoles that both run LUAp0rt.** The plan follows the platform's own shape: the generic parts (transport, sessions and synchronization) belong in the reusable runtime, and each system's own multiplayer behaviour belongs in its adapter. Running identical programs on both consoles helps, but it does not by itself guarantee that two emulators stay in step. Netplay has not been started, and 1.0 contains no network play of any kind.

**LAMS** is a proposal for intelligent SSD-backed caching, streaming and working-set management: keeping in memory only what is needed right now, and letting a fast drive hold the rest. It does not turn storage into memory or give the console more RAM.

**GPU rendering** was explored early and is paused. It is not an implemented feature and not a promised one: everything LUAp0rt draws is drawn on the CPU.

Only the first row is part of 1.0. Details: [docs/ROADMAP.md](docs/ROADMAP.md).

<br>

## Project evolution

<p align="center">
  <img src="docs/assets/evolution.svg" width="100%" alt="Timeline: September 2026, LUAp0rt GBA v0.0.1, then v0.1.0 with a desktop launcher and v0.2.0 with launcher 2.0. December 2026: LUAp0rt 1.0, the platform.">
</p>

LUAp0rt began in September 2026 as **LUAp0rt GBA**: one emulator, on a runtime designed from the first day to be separable from it. Version 1.0 is that design carried through: four systems, a frontend in place of the ROM picker, and USB libraries in place of sending games over the network.

**Nothing from the earlier releases has been removed.** Versions 0.0.1, 0.1.0 and 0.2.0 stay on the [Releases](../../releases) page, and their documents are kept in [docs/legacy](docs/legacy/README.md). The v0.2.0 desktop launcher belongs to LUAp0rt GBA and does not start LUAp0rt 1.0. The story in more detail: [docs/EVOLUTION.md](docs/EVOLUTION.md).

<br>

## For developers

```bash
# In WSL or Ubuntu (x86-64), from a clone of this repository:
cd source
bash build/build_all.sh
```

That builds the six console programs, the bundle and the launcher, then compares all nine results with the released files, byte for byte. The last line reads `LUAP0RT 1.0 PORTABLE BUILD: PASS` only if every one is identical.

| Document | What it covers |
|---|---|
| [Developer guide](docs/developer/README.md) | Where to start, and a map of the source |
| [Architecture](docs/developer/ARCHITECTURE.md) | The runtime, the launcher, the launch contract, adapters |
| [Building](docs/developer/BUILDING.md) | Toolchain, the portable build, reproducibility and its limits |
| [Performance](docs/PERFORMANCE.md) | Hardware measurements and how they were taken |
| [Contributing](CONTRIBUTING.md) | Reporting problems and proposing changes |

The [`source/`](source) folder is the published source archive `LUAp0rt_v1.0_source.zip`, file for file.

<br>

## Questions

<details>
<summary><b>Is LUAp0rt installed on my PS5?</b></summary>

No. Nothing stays on the console except your game saves. You start LUAp0rt from the PC each time.
</details>

<details>
<summary><b>Do I need to keep the PC on while I play?</b></summary>

Only to start LUAp0rt. Once the menu appears, LUAp0rt runs from the console's memory and your USB drive.
</details>

<details>
<summary><b>Does LUAp0rt send anything from my console to the internet or my PC?</b></summary>

No. The released launcher sends no diagnostic log off the console. Setup uses the internet only when you ask it to download cover artwork (or to install Pillow, after asking).
</details>

<details>
<summary><b>Will Setup delete anything on my USB drive?</b></summary>

No. Setup never formats the drive and never deletes your files. It writes only inside the `LUAp0rt` folder, and asks before replacing anything you chose.
</details>

<details>
<summary><b>The start window says a file is DIFFERENT or MISSING.</b></summary>

Your download is damaged or incomplete. Download `LUAp0rt_v1.0.zip` again and unzip it into a new folder. The launcher refuses to send files that are not the released ones.
</details>

<details>
<summary><b>Nothing appears on the TV.</b></summary>

Close the game completely (PS button > Close Application), start it and Luac0re again, and run `Start_LUAp0rt.bat` once more. Do not send several times into the same session. More help: <a href="docs/GETTING_STARTED.md#if-something-goes-wrong">docs/GETTING_STARTED.md</a>.
</details>

<details>
<summary><b>Is it legal?</b></summary>

LUAp0rt itself is free software. Using it with games and BIOS files you do not own may not be legal where you live. You are responsible for what you run.
</details>

<br>

## Credits

**NBT — Creator and Lead Developer of LUAp0rt**

**Special thanks to Gezine**, creator of [Luac0re](https://github.com/Gezine/Luac0re), the Lua loader that LUAp0rt is started through. Without Luac0re there would be no LUAp0rt on a PS5.

**Sword** — Technical discussions, exploratory GPU/RADV research and community support.

LUAp0rt also stands on the work of many other people: the authors of **gpSP**, **LakeSnes**, **FBNeo** and **ares**, **PCSX-ReARMed**, **parallel-n64** and **mupen64plus**, **cxd4**, **SoftRDP**, **CEN64** and **paraLLEl-RDP**, **LuaPSX**, **EmuC0re**, **GhostLdr**, and the projects Luac0re itself builds on. Who made what: **[CREDITS.md](CREDITS.md)**.

### Licence

- LUAp0rt is free software under the **GNU General Public License, version 2 or (at your option) any later version**: [LICENSE](LICENSE).
- Every third-party component and its licence: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) and the [licenses](licenses) folder.
- LUAp0rt's menu music, sounds and artwork are original works made for LUAp0rt. Cover art is never included: Setup downloads it from the Libretro thumbnails project for your own use.

### Disclaimer

LUAp0rt is an independent, non-commercial homebrew project, provided for educational and research purposes, **as is and without warranty of any kind** (see [LICENSE](LICENSE), sections 11 and 12). You use it at your own risk. Running homebrew may void warranties or breach terms of service, and you are responsible for following the law where you live.

LUAp0rt is not affiliated with or endorsed by Sony Interactive Entertainment, Nintendo, Sega or any game publisher. PlayStation, PlayStation 2, PS1 and PS5 are trademarks of Sony Interactive Entertainment; Game Boy Advance, GBA, Super Nintendo, SNES, Nintendo 64, N64 and Nintendo GameCube are trademarks of Nintendo; Dreamcast is a trademark of Sega. These names and their short forms are used only to say which systems LUAp0rt works with; they belong to their owners.
