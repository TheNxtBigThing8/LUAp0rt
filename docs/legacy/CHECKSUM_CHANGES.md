# Re-issued downloads and rewritten history

With LUAp0rt 1.0, the three LUAp0rt GBA packages were **re-issued** and this repository's **history was rewritten**. This page says exactly what changed, so that an old checksum or an old link can still be understood.

## Why

The early releases contained personal details that were published by mistake:

- a local folder path, in two lines of one documentation file;
- network addresses and local folder paths, visible in the launcher's dashboard screenshot.

They were removed everywhere they appeared: in the repository's history, in the three packages, and on the release pages.

## What changed

Three files, and nothing else:

| File | Change |
|---|---|
| `THIRD_PARTY_NOTICES.md` | In a two-line example, a folder path is now a placeholder (`C:\path\to\LUAport`) |
| `docs/launcher-dashboard.png` | The address field and the two folder fields now show placeholder values. The rest of the picture is untouched |
| `SHA256SUMS` | The two lines for the files above now give the SHA-256 of their new content, so each package's own list still describes its files |

## What did not change

- **Every program.** The emulator binary is the same frozen v0.0.1 binary in all three packages:
  `16580c9060a9b172732c5781f467a6006963620813ef0588ad04dc7e801efaf2`.
- The launcher, the source snapshot, the evidence files and every other file: byte for byte the same.
- The release pages, their dates, the tag names, and the commit messages, authors and dates.

## The downloads

| Download | SHA-256 before | SHA-256 now | Files changed inside |
|---|---|---|---|
| `LUAp0rt-GBA-v0.0.1.zip` | `8549ce0b81f39969682ad7d9818a52894da96fa90e41d95c53eb311bc4f26265` | `4b21406be46df43317656c989a07f498718ccba569d99862fc04cb66329e79f5` | `SHA256SUMS`, `THIRD_PARTY_NOTICES.md` |
| `LUAp0rt-GBA-v0.1.0.zip` | `5142f2dc76bd1774f673a9f7d7eb06e59afcc7096889e586bee4318dcf70441a` | `1224da557306a9781621fb06a55a7a1de597913ffdb5e2f4ac42c42fdc937467` | `SHA256SUMS`, `THIRD_PARTY_NOTICES.md`, `docs/launcher-dashboard.png` |
| `LUAp0rt-GBA-v0.2.0.zip` | `bd819eec3a1b32d99ddaef05046827a27942a2ea66d56e7e713524bf1fdc7511` | `e85ee67e318b8a81e26a70ee57d30edc5277c1d31c4167fffa4de3d4b537b1a5` | `SHA256SUMS`, `THIRD_PARTY_NOTICES.md`, `docs/launcher-dashboard.png` |

Not re-issued, because they contained nothing to remove:

| Download | SHA-256 (unchanged) |
|---|---|
| `LUAp0rt-Launcher-2.0.0-win64.zip` | `5a971728086c4dc2d4d47b217768bccc9bdf2b486bfe2a01bae90dda15fefefc` |
| `LUAp0rt-Launcher.exe` | `179f9b9f315b132bcda3973ee7b67f461d44a52202a50c7e995a75bc014bd3da` |

The sizes of the re-issued zips differ slightly from the originals because they were packed again. The v0.0.1 zip carries a comment naming the commit it was made from; that comment now names the same commit's new identifier, `1178985dde7d7c059a35378e0f9f79e2f33c176b`.

**If you have an older copy:** it is the same software. Only the three files above differ, and its checksum is the one in the "before" column.

## Commit identifiers

Rewriting a file in history changes the identifier of every commit from that point on. Nothing else about the commits changed.

| Commit | Before | Now |
|---|---|---|
| LUAp0rt GBA v0.0.1 | `3155fb5c03b3` | `1178985dde7d` |
| LUAp0rt GBA v0.1.0 — desktop launcher | `ba79946253ca` | `a6e499169766` |
| Refresh repository statistics after history rewrite (no file changes) | `fbb6f6709557` | `48f4a2b4c4f2` |
| Launcher source: reword a comment that referred to an internal notes file | `5602df31cab6` | `4539dfc920f5` |
| LUAp0rt GBA v0.2.0 — launcher 2.0 | `63304db35f1f` | `41c6e179036a` |
| Docs: dashboard screenshot for launcher 2.0 | `8b9817d155cd` | `04ee17cf3083` |

| Tag | Pointed to | Points to |
|---|---|---|
| `v0.0.1` | `3155fb5c03b3` | `1178985dde7d` |
| `v0.1.0` | `6a77c6265ac1` | `46a34127e525` |
| `v0.2.0` | `a6f07470fbd8` | `539c9effcc6a` |

A link that names one of the old identifiers no longer opens. The same content is at the new identifier or at the tag.
