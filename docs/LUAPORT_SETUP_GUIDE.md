# LUAp0rt Setup: getting your USB drive ready

> This is the Setup guide from the LUAp0rt 1.0 package, with one button name corrected: the package's copy calls the per-system button "Add Files..."; in Setup it is labelled **Add games...**. See [ERRATA.md](ERRATA.md).

LUAp0rt Setup prepares a USB drive for LUAp0rt on your PS5 and copies your games onto it. It works only on your PC and the USB drive. Nothing is sent to your console, nothing on the drive is deleted, and nothing is formatted.

## What you need

- A Windows PC with **Python 3.8 or newer**. If Python is missing, the launcher tells you where to get it. If the Pillow image library is missing, the launcher asks before installing it.
- A USB drive formatted as **exFAT or FAT32** (the PS5 does not read NTFS).
- Your own game files, and your own Game Boy Advance BIOS file if you want to play Game Boy Advance games. LUAp0rt comes with neither.

## First-time setup

Double-click **LUAp0rt_Setup.bat**. The steps are listed on the left of the window; **Next** moves on and **Back** goes back. Enter and Esc do the same.

1. **Welcome.** Choose *Get started*.
2. **USB drive.** Plug in the drive and click it in the list.
   - USB sticks, USB hard drives and USB SSDs are all listed, each with its letter, name, free space and file system. Drives inside your PC are not listed.
   - Not listed? Choose **Look again**. If it still does not appear, choose **Use a folder instead...** and pick the drive itself.
3. **Prepare.** Choose **Prepare the drive**. Setup creates one folder, `LUAp0rt`, at the top of the drive with everything LUAp0rt needs inside it, copies LUAp0rt's interface files, and turns on automatic backups of your game saves.
4. **Games.** Add your games (see below), then your BIOS file with **Add BIOS file...**. The BIOS file can have any name: Setup copies it to the drive under the name LUAp0rt needs. If you already put a BIOS on the drive yourself under another name, Setup shows a **Rename it...** button and asks before it renames anything.
5. **Music.** Three choices, and you can change your mind later by running Setup again:
   - **Default LUAp0rt music**: calm menu music with a soft piano. The best choice if you are not sure.
   - **My own music (a WAV file)**: your track plays instead of LUAp0rt's. Nothing is mixed into it. It can be up to 1 min 52 s long; a longer track is shortened and its end is faded out.
   - **No music**: the menus stay silent. Menu sounds still play.

   Your choice stays on the drive. When you update LUAp0rt and run Setup again, your own music is kept, and Setup asks before it replaces it with anything else. The music volume is set on the PS5, in LUAp0rt's Audio menu, and LUAp0rt remembers it.
6. **Artwork** and **Install.** Choose which covers to get. Setup asks before it downloads or replaces anything.
7. **Check** and **Done.** Setup lists what LUAp0rt will find on the drive and what to do next.

Then eject the drive safely, plug it into your PS5 and start LUAp0rt from your PC.

## Adding games

On the **Games** step:

- **Add games...** (on each system's row) — pick one or more game files for that system.
- **Add Folder...** — pick the folder that holds your games. Setup looks through it and every folder inside it, and finds the games for each system.
  - The window where you pick the folder lists folders only. Your game files are not shown there; that is normal.
  - If you pick a big folder, such as your Desktop or a whole drive, Setup first shows where it found games and asks before it copies anything. *No* copies nothing.
  - A folder that holds only games is copied straight away.
- **Choose USB Drive** — switch to another drive.

You do not need to sort anything. Each file's type decides where it goes:

| System | File types |
|---|---|
| Game Boy Advance | `.gba` |
| Super Nintendo | `.sfc`, `.smc` |
| PlayStation | `.cue` (with the track files it names), `.pbp` |
| Nintendo 64 | `.z64`, `.n64`, `.v64` |

While games are being copied you see the percentage, the file being copied, how many files are done and roughly how long is left. The window stays usable, and **Cancel** stops safely.

When it finishes, Setup tells you what was added and what was skipped:

- **Already on the drive:** left as it is.
- **Same name, different content on the drive:** you are asked once. *No* keeps what is on the drive.
- **The same game twice in your folder:** copied once.
- **Two different games with the same file name:** both are copied; one gets its folder's name added, for example `Quest (Europe).gba`.
- **PlayStation `.chd` or `.m3u` files:** left out, because this LUAp0rt version cannot start them. Use the `.cue` or `.pbp` version.
- **Compressed files (`.zip`, `.7z`, `.rar`):** left out. Unpack them first (right-click the file in Windows, then *Extract All*) and add the unpacked folder.
- **Music albums and playlists:** left alone. They are not games.

If Setup says **No games were found there**, choose **Details...**: it tells you how many files it looked at and why the files in that folder were left out.

Every copy is checked after it is written. If something goes wrong, nothing half-copied stays on the drive.

## Adding more games later

Run LUAp0rt Setup again and choose the same drive. A drive that is already set up shows **Add more games**: it takes you straight to the Games step. Nothing that is already on the drive is changed: not your games, artwork, settings, saves or save backups.

To get covers for the new games, go on to the Artwork step and choose *Only my games*. Only the new covers are downloaded.

## If something goes wrong

| What you see | What to do |
|---|---|
| "Python 3 was not found" | Install Python from python.org, tick *Add python.exe to PATH*, and start Setup again |
| The drive is not in the list | Choose **Look again**. If it still does not appear, choose **Use a folder instead...** and pick the drive itself |
| "This drive is formatted as NTFS" | Use an exFAT or FAT32 drive |
| "There is not enough free space" | Nothing was copied. Free some space or use a larger drive, then **Try again** |
| "The drive is full" during a copy | The games copied before are complete. Free some space, then **Try again** |
| "The USB drive was disconnected" | Plug it in again, then **Try again**. The games copied before are complete |
| A file "could not be copied" | The reason is shown beside its name. The other files were still copied |
| A Game Boy Advance game does not start on the PS5 | Add your BIOS file on the Games step |

## Where things go on the drive

Everything is inside the `LUAp0rt` folder at the top of the drive:

| Folder | What is in it |
|---|---|
| `LUAp0rt\roms\gba`, `snes`, `ps1`, `n64` | Your games |
| `LUAp0rt\bios` | Your BIOS files |
| `LUAp0rt\assets` | LUAp0rt's interface files (fonts, images, sounds, music) |
| `LUAp0rt\artwork` | Cover artwork packs |
| `LUAp0rt\saves` | Favorites, settings and save backups, kept by the console. Setup never changes them |

Your game saves themselves are on the console. With automatic backups on, LUAp0rt keeps copies on the drive.
