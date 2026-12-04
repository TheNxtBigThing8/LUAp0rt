# LUAp0rt for developers

Start here if you want to build LUAp0rt, understand how it is put together, or write an adapter for another system.

| Read this | To learn |
|---|---|
| [ARCHITECTURE.md](ARCHITECTURE.md) | How the runtime, the launcher, the frontend and the adapters fit together, and the contract between them |
| [BUILDING.md](BUILDING.md) | How to build everything from source and check it against the release, byte for byte |
| [../PERFORMANCE.md](../PERFORMANCE.md) | What was measured on hardware, and how |
| [../ROADMAP.md](../ROADMAP.md) | What is implemented, what is the major objective (netplay), and what is planned, proposed or paused |
| [../ERRATA.md](../ERRATA.md) | Three wording corrections to the 1.0 release files |
| [../../CONTRIBUTING.md](../../CONTRIBUTING.md) | How to report problems and propose changes |

## Build in one command

In WSL or Ubuntu (x86-64), from a clone of this repository:

```bash
cd source
bash build/build_all.sh
```

About half a minute later the last line reads `LUAP0RT 1.0 PORTABLE BUILD: PASS -- all 9 files are the released ones`, provided your toolchain is the tested one. Details and limits: [BUILDING.md](BUILDING.md).

## What LUAp0rt is made of

LUAp0rt 1.0 is **six programs in one bundle**, a **launcher** that runs them one at a time, and a set of **PC tools**.

| Part | Language | What it is |
|---|---|---|
| The runtime | C | The platform layer every program stands on: video, audio, input, timing, saves, a small C library |
| The frontend | C | The menu: libraries, artwork, favourites, settings, music |
| Four adapters, five programs | C | Game Boy Advance, Super Nintendo, PlayStation (Native and Enhanced 2×), Nintendo 64: each an upstream emulator core plus a LUAp0rt adapter |
| The launcher | Lua | Receives the bundle, checks and loads one program at a time, carries the hand-over between them |
| LUAp0rt Setup and the start script | Python, batch | Prepare the USB drive, check the release files and send them |

All console code is freestanding x86-64: no system C library is linked.

## A map of `source/`

The [`source/`](../../source) folder is the published archive `LUAp0rt_v1.0_source.zip`, file for file. Its own guide is [`source/BUILDING.md`](../../source/BUILDING.md).

| Folder | What it holds |
|---|---|
| `source/build/` | The portable build: `build_all.sh`, the generated build steps, tool pins and the released files' SHA-256 |
| `source/LUAp0rtRuntimePOC/LUAport_Reusable_Runtime_layer/runtime/` | The runtime layer: `platform.c/.h`, `audio.h`, `gfx.c/.h`, `savedata.c/.h`, `shim.c/.h`, `linker.ld`, `boot.inc` |
| `source/workspace/native/include/luaport_launch.h` | The launch block: the contract between launcher, frontend and adapters |
| `source/build_scripts/native/launcher/luaport_shell.lua.in` | The launcher's template |
| `source/stage/fdx_fe_stage/native/apps/guirev2/` | The frontend |
| `source/workspace/native/consumers/` | The Game Boy Advance and Super Nintendo adapters |
| `source/stage/ps1_a2/` | The two PlayStation programs' build trees |
| `source/stage/n64c/fdx/n64_direct/` | The Nintendo 64 adapter, including the render-worker placement (`n64_softrdp.c`, `n64_thr.c`) |
| `source/release/` | The released PC-side files: Setup, the start script, the artwork and music tools |
| `source/build_scripts/` | The original build drivers and edit scripts, kept unchanged as a record |
| `source/records/` | For each program: the exact compiler commands, the input file list, and the toolchain |
| `source/MANIFEST.sha256` | The SHA-256 of every file in the archive |

Folder names such as `stage/`, `fdx` and `guirev2` are working names from development. They are kept as they were so that the tree matches the archive exactly.

## Ground rules

- **Hardware decides.** A scheduling or audio change is accepted on console evidence, not on PC results. See [PERFORMANCE.md](../PERFORMANCE.md#how-the-numbers-were-taken).
- **Released bytes do not change quietly.** The build ends by comparing its results with the release. If your change is meant to alter a program, the comparison is expected to fail for that program, and only for that one.
- **Licences are part of the work.** Every upstream file keeps its header. Read [THIRD_PARTY_NOTICES.md](../../THIRD_PARTY_NOTICES.md) before adding code from elsewhere: some well-known emulator code cannot be combined with the GPL.
- **No games, BIOS files or firmware** in the repository, in issues or in pull requests.
