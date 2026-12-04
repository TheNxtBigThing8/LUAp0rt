# LUAp0rt

**Play your own Game Boy Advance, Super Nintendo, PlayStation and Nintendo 64 games on a PS5, from a USB drive, with a console-style menu.**

Version 1.0. Created by **NBT**, Creator and Lead Developer of LUAp0rt.

LUAp0rt is a free, open-source game menu and emulator collection for the PS5. You keep your games on a USB drive. A Windows PC starts LUAp0rt on the console over your home network.

> LUAp0rt does not include any games or console BIOS files. You provide your own, legitimately obtained copies.

---

## Quick Start

You need: a PS5 that can run the supported Lua loader (see [What you need](#what-you-need)), a Windows 10 or 11 PC on the same home network, a USB drive, and your own games.

**1. Download LUAp0rt** (`LUAp0rt_v1.0.zip` from the project's release page) and unzip it into a folder on your PC.

**2. Prepare your USB drive.** Plug it into the PC and double-click **`LUAp0rt_Setup.bat`**. Setup walks you through every step:
   - choose your USB drive;
   - press **Prepare the drive**;
   - press **Add Files** or **Add Folder** to copy your games (Setup puts each one in the right place);
   - pick the menu music, and let Setup find cover art for your games.

   When Setup says the drive is ready, eject it safely and plug it into your PS5. Setup's own guide: [docs/LUAPORT_SETUP_GUIDE.md](docs/LUAPORT_SETUP_GUIDE.md).

**3. Get your PS5 ready.** On the PS5, start the supported game and its Lua loader, and leave it waiting.

**4. Find your PS5's network address.** On the PS5: **Settings > Network > View Connection Status**. Look for "IP address": four numbers with dots, for example `192.168.1.100` (that one is only an example; yours will be different).

**5. Start LUAp0rt.** On the PC, double-click **`Start_LUAp0rt.bat`**, type your PS5's network address, then type `SEND`. After a few seconds LUAp0rt's menu appears on your TV.

**6. Play.** Pick a system, pick a game, press **Play**. To leave a game, hold **L1 + R1 + L2 + R2** for a moment.

That's it. Next time, you only need steps 3 to 6.

> **Coming later: LUAp0rt Payload Launcher**, a separate Windows app that replaces step 5 with a simple window, without needing Python. It is not part of version 1.0.

---

## What you need

| | |
|---|---|
| **A PS5 that can run the Lua loader** | LUAp0rt runs inside a PS4 game on your PS5, through a homebrew tool called a Lua loader that lets the console run LUAp0rt from your PC. **LUAp0rt does not include the game or the loader, and this guide does not explain how to set them up.** Tested with: the Luac0re loader in *Star Wars: Racer Revenge* (CUSA03474), PS5 system software 7.61. Other setups are untested. |
| **A Windows PC** | Windows 11 (tested) or Windows 10 (not yet tested), on the same home network as the PS5. **Python 3.8 or newer** from python.org: when installing it, tick **"Add python.exe to PATH"**. Setup offers to install the one extra package it needs (Pillow) and asks first. |
| **A USB drive** | Formatted as **exFAT** (recommended) or FAT32. Not NTFS. PlayStation games over 4 GB need exFAT. |
| **Your own games** | Game Boy Advance `.gba` · Super Nintendo `.sfc` `.smc` · PlayStation `.cue` with its `.bin` files, or `.pbp` · Nintendo 64 `.z64` `.n64` `.v64`. Unzipped. |
| **Your own BIOS files** | Game Boy Advance: `gba_bios.bin` (**required** for GBA games). PlayStation: a PlayStation BIOS (recommended; without one, fewer games run). Nintendo 64: none. Setup's **Add BIOS file** button puts them in the right place. |

---

## Using LUAp0rt

**Moving around.** The **D-pad** moves; **Cross (X)** chooses; **Circle (O)** goes back. **R1** opens the menu. On a system page, **L2 / R2** jump through the alphabet. The full button table, including how each console's buttons map to the PS5 controller, is in [docs/USER_GUIDE.md](docs/USER_GUIDE.md).

**Favourites.** On a game's card, choose **Favorite**: the game appears on the dashboard.

**Graphics.** On a PlayStation or Nintendo 64 game's card, the **GRAPHICS** row lets you choose how the game is drawn (for example *Native* or *Enhanced 2×*, *Integer On / Off*). LUAp0rt remembers the choice for that game.

**Sound.** Menu > **Audio** sets the music and menu-sound volumes. LUAp0rt remembers them, also after playing a game and after restarting.

**Your own menu music.** Run Setup again and choose **My own music (a WAV file)** on the Music page. Your track plays instead of LUAp0rt's music; nothing is mixed into it. Tracks longer than 1 min 52 s are shortened, with the end faded out. When you update LUAp0rt, your music stays, and Setup asks before replacing it. To go back, choose **Default LUAp0rt music**. Only use music you have the right to use.

**Cover art.** Setup's Artwork page finds covers for the games on your drive automatically. They are downloaded from the Libretro thumbnails project for your own use; please don't share artwork packs.

**Saves.** Games save the way they always do. With **automatic save backups** on (Setup turns them on), LUAp0rt copies a game's save to the USB drive after you leave the game, and keeps the newest and the previous copy.

**Adding more games later.** Run Setup again, choose the same drive, and use **Add Files** or **Add Folder**. Nothing already on the drive is changed. Then choose **Only my games** on the Artwork page to fetch the new covers.

**Stopping LUAp0rt.** Leave the game first, then Menu > **Exit LUAp0rt**. You are back in the PS4 game; close it from the PS button menu if you like.

---

## If something goes wrong

| What you see | What to do |
|---|---|
| The start window says a file is `DIFFERENT` or `MISSING` | Your LUAp0rt download is damaged. Download and unzip it again. |
| "connection refused" or a time-out | The loader is not waiting yet, the network address is wrong, or the PC and PS5 are on different networks. Check step 3 and step 4. |
| `blob: no live receiver` | Close the PS4 game completely (PS button > Close Application), start it and its loader again, then start LUAp0rt again. Don't send several times into the same game session. |
| Nothing appears on the TV | Close the PS4 game completely, start it again and try once more. Some consoles cannot give LUAp0rt the memory it needs on the first try. |
| Plain block letters and no sound | LUAp0rt's interface files are not on the drive. Run Setup and press **Prepare the drive**. |
| No games in a system | The games are not in that system's folder on the drive. Run Setup and add them with **Add Files** or **Add Folder**. |
| Setup doesn't list my drive | Press **Look again**. If it is still not listed, choose **Use a folder instead...** and pick the drive. |

---

## Questions

**Is LUAp0rt installed on my PS5?** No. Nothing stays on the console except your game saves. You start LUAp0rt from the PC each time.

**Does LUAp0rt come with games?** No. You use your own legitimately obtained games and BIOS files.

**Do I need to keep the PC on while I play?** Only to start LUAp0rt. Once the menu appears, LUAp0rt runs from the console's memory and your USB drive, and does not use the PC.

**Will an update delete my games, saves or music?** No. Setup never deletes your files, and it asks before replacing anything you chose.

**Can I use a USB hub or an external hard drive?** Use one USB drive plugged directly into the PS5: USB flash drives and USB SSDs formatted as exFAT have been used. Hubs and spinning external hard drives have not been tested.

**Why does the game pause briefly when it saves?** On Super Nintendo and PlayStation, the console's save storage causes a short pause when a game writes its save: under a second on Super Nintendo, about 0.8 seconds with a brief sound dropout on PlayStation. Nothing is lost. It is known and will be improved later.

**Is it legal?** LUAp0rt itself is free software. Using it with games and BIOS files you do not own may not be legal where you live.

---

## Known limitations

- Starting LUAp0rt needs a Windows PC with Python (until the Payload Launcher arrives).
- **Nintendo 64 at *Enhanced 2×* is not full speed** (Super Mario 64 runs at about 45 of 60 frames per second) and **its sound crackles**. Native runs the tested games at full speed with clean sound.
- **PlayStation games pause for about 0.8 seconds when they save** (with a brief sound dropout); Super Nintendo games for under a second.
- Super Nintendo games that need the DSP-1 chip (for example Super Mario Kart) are not supported. SA-1, Super FX and Cx4 games are.
- PlayStation 2, Dreamcast and GameCube are shown as *coming soon*; they cannot be played in 1.0.
- LUAp0rt cannot return you straight to the PS5 home screen; it returns to the PS4 game.
- Own menu music: up to 1 min 52 s.
- Windows 10 has not been tested yet.

The full list is in [docs/KNOWN_LIMITATIONS.md](docs/KNOWN_LIMITATIONS.md).

---

## Credits and licences

LUAp0rt was created by **NBT**, Creator and Lead Developer of LUAp0rt. It is built on the work of the authors of gpSP, LakeSnes, FBNeo and ares, PCSX-ReARMed, parallel-n64 and mupen64plus, SoftRDP, LuaPSX and others. See **[CREDITS.md](CREDITS.md)**.

- LUAp0rt is free software, released under the **GNU General Public License, version 2 or (at your option) any later version**: see [LICENSE](LICENSE).

- The complete source code of this release is published next to it as `LUAp0rt_v1.0_source.zip`.
- Every third-party component and its licence: **[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)** and the `licenses` folder.
- LUAp0rt's menu music, piano and menu sounds are original works made for LUAp0rt.
- LUAp0rt is not affiliated with or endorsed by Sony Interactive Entertainment, Nintendo, Sega or any game publisher. PlayStation, PlayStation 2 and PS5 are trademarks of Sony Interactive Entertainment; Game Boy Advance, Super Nintendo, Nintendo 64 and Nintendo GameCube are trademarks of Nintendo; Dreamcast is a trademark of Sega. These names are used only to say which systems LUAp0rt's menu shows; they belong to their owners.

---

## For developers

Building LUAp0rt from source is described in [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) and, in full, in `BUILDING.md` inside the source archive. The source archive builds all six console programs, the bundle and the launcher with one command (`bash build/build_all.sh`, in WSL or Ubuntu) and checks the results against this release byte for byte.
