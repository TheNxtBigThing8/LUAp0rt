# Earlier releases: LUAp0rt GBA

Before LUAp0rt 1.0, this repository was **LUAp0rt GBA**: a Game Boy Advance emulator for the PlayStation 5, built on the first version of the LUAp0rt runtime. Its three releases are preserved in full.

| Version | Date | What it was | Where to get it |
|---|---|---|---|
| v0.2.0 | 23 September 2026 | Launcher 2.0 (emulator unchanged) | [Release](../../../../releases/tag/v0.2.0) · [files at this version](../../../../tree/v0.2.0) |
| v0.1.0 | 23 September 2026 | The desktop launcher (emulator unchanged) | [Release](../../../../releases/tag/v0.1.0) · [files at this version](../../../../tree/v0.1.0) |
| v0.0.1 | 22 September 2026 | The first release: Game Boy Advance with persistent saves | [Release](../../../../releases/tag/v0.0.1) · [files at this version](../../../../tree/v0.0.1) |

## What is kept in this folder

[`gba-v0.2.0/`](gba-v0.2.0) holds the documents of the last LUAp0rt GBA release. All are unchanged except the front page, which says at its top what differs:

| File | What it is |
|---|---|
| [`README.md`](gba-v0.2.0/README.md) | The v0.2.0 front page, without its screenshot |
| [`RELEASE.md`](gba-v0.2.0/RELEASE.md) | The release and freeze record of v0.0.1, with the v0.1.0 and v0.2.0 addenda |
| [`CREDITS.md`](gba-v0.2.0/CREDITS.md) | Who made what in LUAp0rt GBA |
| [`COPYRIGHT`](gba-v0.2.0/COPYRIGHT) | Its copyright and licence notice |
| [`docs/`](gba-v0.2.0/docs) | Controls, deployment, limitations and build reproduction |

Those documents mention folders that were part of the v0.2.0 tree (`launcher/`, `binary/`, `source-snapshot/`, `evidence/`, `licenses/`). The folders are not on the main branch any more. To see everything as it was, open the [files at v0.2.0](../../../../tree/v0.2.0).

## Using LUAp0rt GBA today

LUAp0rt 1.0 includes Game Boy Advance, with the same gpSP core, so most people should use 1.0. The older releases still download and run as they did.

- The v0.2.0 **desktop launcher** works only with LUAp0rt GBA. It does not start LUAp0rt 1.0.
- LUAp0rt GBA sends games to the console over the network. LUAp0rt 1.0 reads them from a USB drive.
- Saves made with LUAp0rt GBA are on the console. Whether LUAp0rt 1.0 picks them up has not been tested.

## Re-issued downloads

With LUAp0rt 1.0, the three LUAp0rt GBA packages were re-issued and the repository's history was rewritten, to remove personal details from their documentation. No program changed. The old and new checksums, and the old and new commit identifiers, are listed in [CHECKSUM_CHANGES.md](CHECKSUM_CHANGES.md).

How the project grew from one to the other: [EVOLUTION.md](../EVOLUTION.md).
