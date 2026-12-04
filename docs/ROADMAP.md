# Roadmap

This page keeps apart things that are easy to blur: what LUAp0rt **does today**, what it is **aiming for**, what has only been **proposed**, and what was **explored and then paused**.

| Mark | Meaning |
|---|---|
| ✅ **Implemented** | In LUAp0rt 1.0 and tested on hardware. |
| 🎯 **Major objective** | The main goal of future development. Not started. No date is promised. |
| 🔭 **Planned** | Intended future work. Not started, or not finished. No date is promised. |
| 📐 **Proposed** | A design idea. Nothing is built, and it may change or never ship. |
| ⏸️ **Paused research** | An exploration that is not being worked on. It may never resume, and it may turn out to be impossible. |

**Only items marked ✅ are part of LUAp0rt 1.0.** Everything else on this page describes intentions, not features.

## ✅ Implemented in LUAp0rt 1.0

- The reusable runtime, with independent adapters for Game Boy Advance, Super Nintendo, PlayStation and Nintendo 64.
- The unified frontend: system tiles, game pages, favourites, recent games, per-game graphics settings, music and sounds.
- USB game libraries with automatic discovery, and LUAp0rt Setup to prepare the drive.
- Automatic cover artwork matching.
- Persistent saves, save backups to the USB drive, and the protections around them.
- Native and Enhanced 2× rendering on PlayStation and Nintendo 64.
- Super Nintendo SA-1, Super FX and Cx4 chips.
- Nintendo 64 render workers on six logical CPUs instead of three.
- A source build that reproduces the released files byte for byte with the tested toolchain.

What 1.0 does *not* do well yet is listed in [KNOWN_LIMITATIONS.md](KNOWN_LIMITATIONS.md).

## 🎯 Major objective: LUAp0rt-to-LUAp0rt netplay

**The biggest goal ahead is netplay between two consoles that are both running LUAp0rt.** Two people, each on their own PS5 with LUAp0rt, playing the same game together over a network.

### How it is meant to be built

Netplay follows the same division as everything else in LUAp0rt: what is generic lives in the reusable runtime, and what belongs to one system lives in that system's adapter.

| Layer | Owns | Which means |
|---|---|---|
| **The reusable runtime** | **Transport** | The connection between two consoles: finding the other side, sending and receiving, coping with delay and loss |
| | **Session** | Agreeing on the game and its settings, starting together, pausing, leaving, and what happens when a connection drops |
| | **Synchronization** | Exchanging inputs, keeping both sides in step, noticing when they drift apart, and recovering |
| **Each adapter** | **Emulator-specific multiplayer** | Which controls a second player has, how that system's link cable or second controller port behaves, what must match before play starts (saves, BIOS, settings), and how that emulator's state is captured and restored |

Built this way, the hard generic work is done once, and a new system joins netplay by teaching its adapter the parts that only it knows.

### Identical programs are not enough

Every LUAp0rt console runs the same programs, and the launcher checks them byte for byte before they run. That removes one reason for two consoles to disagree. **It does not make them stay in step.** Identical binaries alone do not guarantee deterministic synchronization.

Two copies of the same emulator can still drift apart: from a different starting state (a save, a clock, a BIOS file), from threads that finish in a different order, from memory that was never initialised, or from anything that depends on the host's own timing. Determinism has to be designed and tested for each emulator, and some will need changes before they can hold a session together.

**Status: not started.** LUAp0rt 1.0 contains no netplay and no network play of any kind, and link-cable features are not emulated. Which systems come first is an open question. No date is promised.

## 🔭 Planned

### Further scaling and rendering improvements

- Full-speed Nintendo 64 at Enhanced 2×. Today it reaches about 45 of 60 frames per second in Super Mario 64, with crackling sound.
- More choices for how the picture is scaled to the screen.

### Additional emulator adapters

The runtime was built so that a new system needs a new adapter, not a new platform. The menu already shows PlayStation 2, Dreamcast and GameCube tiles marked **coming soon**. Those tiles are placeholders: no adapter for them exists in 1.0, and none is promised by a date.

### Wider compatibility and better save handling

- Shorter save pauses, above all the 0.8-second pause when a PlayStation game writes its memory card.
- Restoring a save backup from the USB drive through the menu. In 1.0 backups are made automatically, but putting one back is not.
- PlayStation `.chd` and `.m3u` support.
- More Super Nintendo enhancement chips, where an implementation with a compatible licence exists.
- Testing on more setups, including Windows 10.

### A launcher without Python

A small Windows app that starts LUAp0rt with a button, so that Python is no longer needed to launch it. Not built yet.

## 📐 Proposed: LAMS, the LUAp0rt Adaptive Memory System

**LAMS is a proposal for intelligent SSD-backed caching, streaming and working-set management.**

LUAp0rt works inside a small, fixed amount of memory on the console. That is why it loads one program at a time. Much of what a program holds in memory, though, is not needed at this very moment: artwork for games that are off screen, parts of a large game that are not being played, data that was prepared once and could be kept for next time. A fast SSD is a good place for all of that.

LAMS would manage this deliberately:

- **Caching:** keep prepared or frequently used data on the SSD, so it does not have to be rebuilt or held in memory.
- **Streaming:** bring data into memory shortly before it is needed, and let it go afterwards.
- **Working-set management:** decide, as conditions change, what must be in memory right now and what can wait on the drive.

**What LAMS is not.** It does not turn SSD storage into physical RAM, and it does not give the console more memory. Storage is far slower than memory, and nothing changes that. LAMS is about using the memory that exists more intelligently, by keeping only what is needed in it.

LUAp0rt 1.0 already does two simple versions of this by hand: cover artwork is streamed from the drive as you browse, and large Game Boy Advance cartridges are paged in on demand. LAMS would turn those one-off solutions into one adaptive system in the runtime.

**Status: proposed.** No LAMS code exists in 1.0. The design may change, and it may never ship.

## ⏸️ Paused research: GPU rendering (RADV)

Everything LUAp0rt draws today is drawn on the CPU, including the whole Nintendo 64 picture.

An early exploration asked whether the console's graphics processor could be reached from LUAp0rt's environment, with the open-source RADV Vulkan driver as the reference point. **That exploration is paused.** Nothing from it is in LUAp0rt, nobody is working on it now, and there is no assurance that it is possible or that it will resume.

It is listed here so that the record is honest, not because it is coming. GPU rendering is **not an implemented feature and not a promised one**.

Thanks to Sword for the exploratory research and the technical discussions around it.

## How priorities are set

1. Things that are wrong come before things that are missing: a limitation in [KNOWN_LIMITATIONS.md](KNOWN_LIMITATIONS.md) outranks a new feature.
2. A change is accepted on hardware evidence, not on PC results. See [PERFORMANCE.md](PERFORMANCE.md).
3. Sound is passed by ear, on the console.

Ideas and reports are welcome: see [CONTRIBUTING.md](../CONTRIBUTING.md).
