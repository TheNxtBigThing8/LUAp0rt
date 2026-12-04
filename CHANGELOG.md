# Changelog

Every LUAp0rt release, newest first. Downloads are on the [Releases](../../releases) page.

## 1.0 (December 2026)

LUAp0rt becomes a platform: one runtime, four systems, one menu. Release notes: [docs/releases/v1.0.md](docs/releases/v1.0.md).

**Added**

- Super Nintendo (LakeSnes), with SA-1, Super FX and Cx4 enhancement chips.
- PlayStation (PCSX-ReARMed), at Native and Enhanced 2×.
- Nintendo 64 (parallel-n64 with the SoftRDP renderer), at Native and Enhanced 2×.
- The unified frontend: system tiles, game pages with cover art, favourites, recent games, per-game graphics settings, original menu music and sounds, volume controls.
- USB game libraries with automatic discovery.
- LUAp0rt Setup: prepares a USB drive, sorts games by system, places BIOS files, installs music, finds cover artwork.
- Automatic save backups to the USB drive: the newest and the previous copy, each checked after writing; blank or damaged saves never replace a good backup.
- The launcher that loads one program at a time and takes its memory back when it returns.
- Nintendo 64 render workers on six logical CPUs instead of three.
- The complete source archive, with a one-command build that reproduces the released files byte for byte under the tested toolchain.

**Changed**

- Games are read from a USB drive. They are no longer sent to the console over the network.
- LUAp0rt is started with `Start_LUAp0rt.bat`, which needs Python. The v0.2.0 desktop launcher is not part of 1.0.
- The ROM picker is replaced by the frontend.
- The repository is renamed from LUAp0rt-GBA to LUAp0rt.

**Known limitations**

- Nintendo 64 at Enhanced 2× is below full speed, with crackling sound.
- PlayStation games pause for about 0.8 seconds when they save.
- See [docs/KNOWN_LIMITATIONS.md](docs/KNOWN_LIMITATIONS.md).

**Documentation corrections**

- Three sentences in the release files are worded wrongly. The archives are unchanged; the corrections are in [docs/ERRATA.md](docs/ERRATA.md).

## 0.2.0 (23 September 2026): LUAp0rt GBA, launcher 2.0

- Rescan lists what is on the console, without launching.
- One receiver per batch, so long batches of games transfer reliably.
- Clear selected ROMs and Send selected ROMs.
- A folder build of the launcher for a faster start.
- The emulator itself is unchanged from 0.0.1.

## 0.1.0 (23 September 2026): LUAp0rt GBA, desktop launcher

- A Windows desktop launcher: guided setup, a checklist library, one-button send and launch, drag-and-drop import, a live console log.
- The emulator itself is unchanged from 0.0.1.

## 0.0.1 (22 September 2026): LUAp0rt GBA

- The first release: Game Boy Advance on the PlayStation 5, with the gpSP core on the LUAp0rt runtime.
- A ROM picker for up to 64 games, controls, sound, and demand paging for large cartridges.
- Persistent saves, validated on hardware for SRAM, FLASH64, FLASH128, EEPROM512 and EEPROM8K.

The documents of the 0.x releases are kept in [docs/legacy](docs/legacy/README.md).

**Re-issued with 1.0:** the three 0.x packages were re-issued, and the repository's history rewritten, to remove personal details from their documentation. No program changed. Old and new checksums: [docs/legacy/CHECKSUM_CHANGES.md](docs/legacy/CHECKSUM_CHANGES.md).
