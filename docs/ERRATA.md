# LUAp0rt 1.0: documentation corrections

Three sentences in the LUAp0rt 1.0 release files are worded wrongly. **None of them changes how anything works.** They are recorded here because the release files themselves are not being changed.

## Why the files are not simply fixed

`LUAp0rt_v1.0.zip` and `LUAp0rt_v1.0_source.zip` were tested on hardware and then sealed, with their SHA-256 values published. Editing a document inside them would change those values and break the link between what was tested and what you download. So the archives stay exactly as tested, and the corrections live on this page until the next release carries them.

| Archive | SHA-256 |
|---|---|
| `LUAp0rt_v1.0.zip` | `c352e2d7abbb0c82a4d0ec9ff9dd4aa0fcd79b252024a7ea5dbcccc83d90b88b` |
| `LUAp0rt_v1.0_source.zip` | `4f9601f1e5aadc774af599005b5778e69a34fbdb22059a38ba5be808c98f0974` |

## Correction 1: the "Add Files..." button is called "Add games..."

**Where.** In `LUAp0rt_v1.0.zip`:
- `README.md`: Quick Start step 2, "Adding more games later", and the troubleshooting table;
- `docs/LUAPORT_SETUP_GUIDE.md`: the "Adding games" section.

**What it says.** Press **Add Files** or **Add Folder** to copy your games.

**What is correct.** LUAp0rt Setup has no button labelled "Add Files". On its Games page, each system's row has an **Add games...** button for picking single files, and the top of the page has **Add Folder...** for a whole folder.

**Effect.** None on function. Use **Add games...** where a guide says "Add Files".

## Correction 2: `.chd` and `.m3u` are not PlayStation game types in 1.0

**Where.** In `LUAp0rt_v1.0.zip`: one line on LUAp0rt Setup's **Prepare** page, which describes the PlayStation folder as "PlayStation games (\*.cue, \*.chd, \*.pbp, \*.m3u)".

**What it says.** That `.chd` and `.m3u` files are PlayStation games LUAp0rt uses.

**What is correct.** LUAp0rt 1.0 starts PlayStation games from **`.cue`** (with its `.bin` tracks) and **`.pbp`** only. `.chd` and `.m3u` files are not supported. Setup's own Games page and its importer are right: they list `.cue` and `.pbp`, and leave `.chd` and `.m3u` files out when copying.

**Effect.** None on function. Only the wording of that one line is too wide.

## Correction 3: the Nintendo 64 core is built from 75 objects, not 143

**Where.** In `LUAp0rt_v1.0_source.zip`: `BUILDING.md`, under "How the build scripts were made". The same file is in this repository as [`source/BUILDING.md`](../source/BUILDING.md), unchanged.

**What it says.** "the Nintendo 64 core restricted to the 143 objects its link used, 11 of them at `-O2`".

**What is correct.** The portable build compiles the **75** objects that the Nintendo 64 program's link actually pulled from the core, out of the 143 in the original core archive, and compiles **9** of them a second time at `-O2`. The build steps themselves are right: `build/steps/n64_core.sh` has 75 compile commands and `build/steps/n64_core_o2.sh` has 9.

**Effect.** None on the build. It produces the released files byte for byte, as described in [developer/BUILDING.md](developer/BUILDING.md).

## Where the corrected wording is

The documents written for this repository already use the correct wording: the [README](../README.md), [GETTING_STARTED.md](GETTING_STARTED.md), [developer/BUILDING.md](developer/BUILDING.md), and this repository's copy of the [Setup guide](LUAPORT_SETUP_GUIDE.md), which carries a note about its one changed line.

Found something else that reads wrongly? Please open an issue: see [CONTRIBUTING.md](../CONTRIBUTING.md).
