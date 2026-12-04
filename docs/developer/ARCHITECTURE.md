# LUAp0rt architecture

LUAp0rt is built on one claim: **the platform layer can be separated from the emulator.** Solve the console once, in a runtime, and each emulator becomes a small adapter on top of it. This page describes the pieces and the contract between them.

![LUAp0rt runtime architecture](../assets/architecture.svg)

- [The pieces](#the-pieces)
- [The runtime](#the-runtime)
- [The launcher and the session loop](#the-launcher-and-the-session-loop)
- [The launch block](#the-launch-block)
- [Adapters](#adapters)
- [Memory](#memory)
- [Threads and CPUs](#threads-and-cpus)
- [Storage](#storage)
- [Adding a system](#adding-a-system)

## The pieces

| Piece | Runs on | Role |
|---|---|---|
| **LUAp0rt Setup** | PC | Prepares the USB drive: folders, games, BIOS files, artwork, music |
| **Start script** | PC | Checks the three release files against their SHA-256, then sends them once |
| **Launcher** (Lua) | PS5, in Luac0re (Gezine's Lua loader) | Receives the bundle, loads one program at a time, carries the hand-over |
| **Bundle** | PS5 memory | One file holding six programs: the frontend and five emulator programs |
| **Frontend** | PS5 | The menu |
| **Emulator programs** | PS5 | An upstream core plus a LUAp0rt adapter, one per system (two for PlayStation) |
| **Runtime** | linked into every program | Video, audio, input, timing, saves, a small C library |

LUAp0rt does not include the game or the Lua loader. The loader is [Luac0re](https://github.com/Gezine/Luac0re) by Gezine, and LUAp0rt is started through its listener. Everything LUAp0rt runs is freestanding x86-64 code with no system C library.

## The runtime

The runtime is the platform layer. It lives in `source/LUAp0rtRuntimePOC/LUAport_Reusable_Runtime_layer/runtime/` and was adapted from LuaPSX, which follows the pattern set by EmuC0re. Its header records that it had by then "survived three emulator cores unchanged in its essentials", which is the evidence behind LUAp0rt's central claim.

| Service | Interface | What it gives a program |
|---|---|---|
| Video | `plat_video_init`, `plat_video_get_framebuffer`, `plat_video_present`, `plat_video_shutdown` | Two 1920×1080 ARGB framebuffers and a paced flip |
| Audio | `plat_audio_init`, `plat_audio_submit`, `plat_audio_shutdown` | One 48 kHz stereo 16-bit output port, fed in 256-frame grains |
| Input | `plat_pad_init`, `plat_pad_read`, `plat_pad_shutdown` | The controller's buttons and sticks |
| Timing | `plat_time_init`, `plat_time_us` | A microsecond clock |
| Saves | `plat_savedata_init`, `plat_savedata_begin_write`, `plat_savedata_end_write` | Access to the console's save storage |
| C library | `shim.c`, `libc/` | The small set of C library functions the cores need |
| Start-up | `boot.inc`, `linker.ld` | The entry sequence and the memory layout of a program image |

An adapter calls these. It never calls the console directly for anything the runtime already covers. That is what lets a fix in one place, such as the audio port hand-over, reach every system.

## The launcher and the session loop

The PC sends two files: the launcher (Lua) and the bundle. From then on the launcher runs a simple loop.

```mermaid
flowchart TD
    S([LUAp0rt starts]) --> V[Check every program in the bundle]
    V --> F[Load the frontend into the program slot]
    F --> M{The frontend returns}
    M -- "EXIT" --> X([Session ends: back in the host application])
    M -- "LAUNCH: a request is in the launch block" --> R1[Take back the frontend's memory]
    R1 --> C[Load the requested emulator program into the same slot]
    C --> G[The game runs until the four-button hold]
    G --> R2[Take back the emulator's memory]
    R2 --> F
```

Three properties matter:

- **One slot.** There is one place in memory for a program, and every program is loaded into it in turn. Nothing accumulates from one game to the next.
- **Checked before entry.** Each program is hashed once in the received bundle. Every time a program is copied into the slot, the copy is compared with the bundle byte for byte before the launcher jumps to it.
- **Stuck means stop.** If a program reports that one of its worker threads did not stop, the launcher does not reuse that memory and ends the session instead. It never runs new code over a thread that may still be alive.

The launcher's template is `source/build_scripts/native/launcher/luaport_shell.lua.in`.

## The launch block

The frontend, the launcher and the adapters share exactly one piece of state: the **launch block**, a fixed 1,024-byte structure owned by the launcher. Every program receives its address on entry. Its layout is `source/workspace/native/include/luaport_launch.h`, and the offsets in that file are the contract: the launcher reads and writes fields by offset, and the C struct is checked against them at compile time.

| Direction | Fields | Meaning |
|---|---|---|
| Frontend → adapter | `action`, `system`, `path`, `title`, `req_check`, `req_flags` | Which system, which game file, its title, and a checksum of the path |
| Frontend → frontend | `ctx[]` | Where to reopen the menu afterwards |
| Adapter → frontend | `res_session`, `res_frames`, `res_flags` | Whether the game ran, how many frames, and whether sound was available |
| Launcher → frontend | `shell_flags`, `res_ext_status`, `launches` | That a game just returned, the status the launcher saw, how many launches so far |

The block also carries small records that must survive from one program to the next:

- **The audio port.** One output port is opened once per session and handed from program to program, with a ledger of opens, adoptions and closes. It is opened once because opening and closing a port for every game proved unreliable on the console.
- **The firmware record.** The BIOS file the frontend found on the USB drive, for the adapter that needs it.
- **The launch animation.** The state of the splash drawn while a game loads, so the adapter can continue it until its first real frame.

A frontend return code tells the launcher what happened: `0` for exit, `-840` for "a launch request is in the block", `-841` for "a worker thread did not stop".

## Adapters

An adapter is the code between one emulator core and the runtime. It is the only part that knows both.

| System | Core | Adapter source | Notes |
|---|---|---|---|
| Game Boy Advance | gpSP | `source/workspace/native/consumers/gba_m16c/`, `gba_direct/` | Demand paging for large cartridges; five save types |
| Super Nintendo | LakeSnes | `source/workspace/native/consumers/snes_lakesnes/`, `source/workspace/experimental/` | SA-1 written for LUAp0rt; Super FX and Cx4 from FBNeo's SNES driver; continuous audio resampling |
| PlayStation | PCSX-ReARMed through LuaPSX | `source/stage/ps1_a2/stage_usb1/psx_direct/` | The dfxvideo renderer |
| PlayStation, Enhanced 2× | the same | `source/stage/ps1_a2/stage_psx2x/psx_direct/` | The psx_gpu renderer at twice the resolution; a separate program |
| Nintendo 64 | parallel-n64 (mupen64plus-core, cxd4) with SoftRDP | `source/stage/n64c/fdx/n64_direct/` | Its own heap, a sound ring with an output worker, render workers |

Every adapter does the same job in the same order:

1. Read the launch block. Refuse to start without a valid request.
2. Start the runtime services it needs, adopting the session's audio port instead of opening a new one.
3. Load the game from the path in the block, and its save from the console's save storage.
4. Run the loop: read the controller, run one frame of emulation, submit sound, present the picture.
5. On the four-button hold, stop: make sure the save is written, stop and join every thread it created, free its memory.
6. Write the result into the launch block and return to the launcher.

Step 5 is the one that makes switching systems safe. A program that leaves a thread or a mapping behind breaks the next one.

## Memory

LUAp0rt has a small, fixed budget of memory on the console. Three decisions follow from that.

- **One program at a time.** The frontend is not kept in memory while a game runs. It is reloaded, and reopens where you left it, using the context it stored in the launch block.
- **Give everything back.** The launcher logs free memory after every return, every reclaim and every load. A session should end with the free memory it started with, and the release session did.
- **Stream, do not load.** Artwork is read from the USB drive as it is needed. Large Game Boy Advance cartridges are paged in on demand.

The Nintendo 64 program brings its own heap, because that core allocates far more than the others, and returns all of it when the game ends.

## Threads and CPUs

A program's threads inherit the host application's CPU set: logical CPUs 0 to 2. For most of LUAp0rt that is enough, and those programs do not touch placement at all.

The Nintendo 64 program is the exception. SoftRDP draws on the CPU, and its work is split across render workers:

- three render workers placed on logical CPUs 3, 4 and 5;
- a fourth render worker, the emulation core, the sound output worker and the presentation worker on CPUs 0 to 2.

Each placement is requested, read back and checked. A refusal or a mismatch restores the inherited arrangement for the rest of that game. CPUs 6 and 7 are never requested: one was measured busy, and the console refuses the other. How this was established, and what it bought, is in [PERFORMANCE.md](../PERFORMANCE.md#six-logical-cpus-instead-of-three).

## Storage

| Where | What |
|---|---|
| USB drive, `LUAp0rt/roms/<system>/` | Your games. The frontend scans these folders when it starts |
| USB drive, `LUAp0rt/bios/` | Your BIOS files |
| USB drive, `LUAp0rt/assets/` | The interface pack: letters, tiles, backdrop, music, menu sounds |
| USB drive, `LUAp0rt/artwork/` | Cover artwork packs, one per system |
| USB drive, `LUAp0rt/saves/` | Favourites, per-game settings and save backups |
| Console save storage | The saves themselves, written by each emulator |

Save backups are written after you leave a game whose save changed. The newest and the previous copy are kept, each copy is read back and checked after writing, and a blank or damaged save never replaces a good backup.

LUAp0rt's way of reaching USB drives was written for LUAp0rt, using the documented mechanism of GhostLdr as its technical reference. It contains no GhostLdr code.

## Adding a system

No new platform work should be needed. In outline:

1. **Choose a core whose licence can be combined with the GPL.** This is the first question, not the last. LUAp0rt has already had to replace a renderer and decline a chip implementation for this reason.
2. **Build the core freestanding** against the runtime's C library shim. Expect to supply a few missing functions.
3. **Write the adapter**: the six steps under [Adapters](#adapters). The PlayStation adapter (`psx_direct/`) is a compact one to read first.
4. **Give it a system number and an exit code**, and add its program to the bundle.
5. **Teach the frontend** its file types, its folder and its tile.
6. **Test the hand-over, not just the game**: launch, leave, launch something else, and compare free memory before and after.

The frontend already shows tiles for systems that have no adapter yet. They are placeholders: see the [roadmap](../ROADMAP.md).

## Planned: netplay

Netplay is the major objective after 1.0 and is not started. It is meant to follow the division this page describes: **transport, session and synchronization in the runtime**, and **emulator-specific multiplayer behaviour in each adapter**. Running identical programs on both consoles does not by itself make two emulators deterministic, so synchronization has to be designed and tested per emulator. See the [roadmap](../ROADMAP.md#-major-objective-luap0rt-to-luap0rt-netplay).
