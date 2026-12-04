# Getting started with LUAp0rt

This page takes you from nothing to playing, one small step at a time. You do not need to know anything about programming.

**The short version:**

1. Connect a USB drive to your PC.
2. Run LUAp0rt Setup and add your games.
3. Connect the drive to your PS5 and start LUAp0rt.

The first time takes about 15 minutes, plus the time to copy your games. After that, starting LUAp0rt takes under a minute.

- [Before you begin](#before-you-begin)
- [Part 1: install Python on your PC](#part-1-install-python-on-your-pc)
- [Part 2: download LUAp0rt](#part-2-download-luap0rt)
- [Part 3: prepare your USB drive](#part-3-prepare-your-usb-drive)
- [Part 4: start LUAp0rt on your PS5](#part-4-start-luap0rt-on-your-ps5)
- [Part 5: play](#part-5-play)
- [If something goes wrong](#if-something-goes-wrong)

## Before you begin

Check that you have these five things.

### 1. A PS5 with Luac0re working

LUAp0rt does not run on a PS5 by itself. It is a program that **Luac0re** runs. Luac0re is the Lua loader created by **Gezine**: it runs inside the game *Star Wars Racer Revenge*, and its listener is what receives LUAp0rt from your PC.

- **Official source:** <https://github.com/Gezine/Luac0re>
- **Official release:** [Luac0re 2.4b](https://github.com/Gezine/Luac0re/releases/tag/2.4b)

Luac0re must be working on your PS5 before you go on. Its own instructions list what that takes:

| Prerequisite | What Luac0re's instructions say |
|---|---|
| The game | *Star Wars Racer Revenge*, disc or digital, USA (CUSA03474) or EU (CUSA03492) |
| Luac0re's save data | Luac0re comes with its own save for the game. A save you already have cannot be used: re-signing the included save for your account is mandatory |
| Re-signing and importing the save | Luac0re points to the [remote_lua_loader setup guide](https://github.com/shahrilnet/remote_lua_loader/blob/main/SETUP.md). For a PS5, that guide asks for a PSN-activated PS5 and a jailbroken PS4 on a firmware no newer than the PS5's, and it brings the save to the PS5 on a USB drive through the PS5's own settings |
| Starting it | Run the game and open **OPTIONS > HALL OF FAME** |

| Part | LUAp0rt 1.0 was tested with |
|---|---|
| Console software | PS5 system software 7.61 |
| Game | *Star Wars Racer Revenge* (CUSA03474) |
| Lua loader | Luac0re, by Gezine |

> [!IMPORTANT]
> Follow Gezine's instructions for Luac0re: they are the authority, and they can change. LUAp0rt does **not** include Luac0re, the game or any save data. Other console versions and games have not been tested with LUAp0rt.

### 2. A Windows PC

Windows 11 has been tested. Windows 10 should work but has not been tested yet. The PC and the PS5 must be on the same home network (the same router).

### 3. A USB drive

A USB flash drive or a USB SSD, formatted as **exFAT** (recommended) or **FAT32**. The PS5 does not read NTFS drives. PlayStation games larger than 4 GB need exFAT.

Plug the drive directly into the PS5 later. USB hubs and spinning hard drives have not been tested.

### 4. Your own games

LUAp0rt contains no games. Use your own, legitimately obtained copies, **unzipped**:

| System | File types |
|---|---|
| Game Boy Advance | `.gba` |
| Super Nintendo | `.sfc`, `.smc` |
| PlayStation | `.cue` together with the `.bin` files it names, or `.pbp` |
| Nintendo 64 | `.z64`, `.n64`, `.v64` |

PlayStation `.chd` and `.m3u` files are **not** supported in LUAp0rt 1.0. Setup leaves them out when it copies your games; use the `.cue` or `.pbp` version of the game. Compressed files (`.zip`, `.7z`, `.rar`) must be unpacked first.

### 5. BIOS files, for some systems

A BIOS is a small system file from the original console. LUAp0rt contains none.

| System | BIOS |
|---|---|
| Game Boy Advance | **Required.** A file of exactly 16,384 bytes, usually called `gba_bios.bin`. GBA games do not start without it. |
| PlayStation | **Recommended.** A 512 KB PlayStation BIOS. Without one, LUAp0rt uses a built-in replacement that runs fewer games. |
| Super Nintendo | None needed. |
| Nintendo 64 | None needed. |

You do not need to rename or place BIOS files yourself: Setup has an **Add BIOS file** button that does it.

## Part 1: install Python on your PC

LUAp0rt Setup and the launcher are small programs written in Python, so Python must be on your PC. It is free, and you only do this once. If you already have Python 3.8 or newer, skip to Part 2.

1. Open the official Python download page: **<https://www.python.org/downloads/>**
2. Press the yellow **Download Python** button and run the file it downloads.
3. On the installer's first screen, tick the box **"Add python.exe to PATH"** at the bottom. This is the one step people miss.
4. Choose **Install Now** and wait for "Setup was successful".

**To check it worked** (optional): press the Windows key, type `cmd`, press Enter, then type `py --version` and press Enter. You should see something like `Python 3.13.1`.

Setup also uses one extra Python package called Pillow, for cover artwork. If it is missing, Setup asks you before installing it. You do not need to do anything in advance.

## Part 2: download LUAp0rt

1. Go to the [Releases page](../../../releases/latest) and download **`LUAp0rt_v1.0.zip`**.
2. Right-click the zip, choose **Extract All...**, and extract it to a folder you will find again, for example your Desktop.
3. Open the extracted `LUAp0rt_v1.0` folder. You will use two files in it:
   - **`LUAp0rt_Setup.bat`** prepares your USB drive.
   - **`Start_LUAp0rt.bat`** starts LUAp0rt on your PS5.

Keep all the files together in that folder. The two `.bat` files need the folders next to them.

<details>
<summary>Optional: check that your download is genuine</summary>

The release page lists the SHA-256 of `LUAp0rt_v1.0.zip`. To compare, open PowerShell in the folder that holds the zip and run:

```powershell
(Get-FileHash -Algorithm SHA256 LUAp0rt_v1.0.zip).Hash
```

It must match the value on the release page. The launcher also checks its own files every time before it sends anything.
</details>

## Part 3: prepare your USB drive

Plug the USB drive into your PC and double-click **`LUAp0rt_Setup.bat`**. A window opens with the steps listed on the left. **Next** moves on, **Back** goes back.

Setup works only on your PC and the USB drive. It sends nothing to your console, never formats the drive, and never deletes your files.

| Step | What you do |
|---|---|
| **Welcome** | Choose *Get started*. |
| **USB drive** | Click your drive in the list. Not listed? Press *Look again*, or *Use a folder instead...* and pick the drive. |
| **Prepare** | Press **Prepare the drive**. Setup creates one folder called `LUAp0rt` on the drive, copies LUAp0rt's menu files into it, and turns on automatic save backups. |
| **Games** | Press **Add Folder...** and choose the folder that holds your games, or press **Add games...** on a system's row to pick single files. Setup recognises each game's system and puts it in the right place. Then add your BIOS files with **Add BIOS file...**. |
| **Music** | Keep **Default LUAp0rt music**, choose your own WAV file, or choose no music. |
| **Artwork** | Choose **Only my games** to download covers for the games on your drive. You can also skip artwork: the menu then shows plain covers with each game's name. |
| **Check** | Setup lists what LUAp0rt will find on the drive: your games per system, the music, the artwork. |
| **Done** | "Your drive is ready." |

Now **eject the drive safely** (right-click it in File Explorer and choose *Eject*) and unplug it.

More about Setup, including what happens with duplicate files and how to add games later: [LUAPORT_SETUP_GUIDE.md](LUAPORT_SETUP_GUIDE.md).

## Part 4: start LUAp0rt on your PS5

1. **Plug the USB drive into your PS5.**
2. **Start *Star Wars Racer Revenge* and start Luac0re** the way its instructions describe (**OPTIONS > HALL OF FAME**). Leave its listener waiting.
3. **Find your PS5's network address.** On the PS5, open *Settings > Network > View Connection Status* and read the line "IP address". It is four numbers separated by dots.
4. **On the PC, double-click `Start_LUAp0rt.bat`.** This is LUAp0rt's official launcher. It:
   - checks that its three files are exactly the released LUAp0rt 1.0 files, and refuses to continue if one is different or missing;
   - asks for your PS5's network address: type it and press Enter;
   - asks you to type `SEND` in capital letters: type it and press Enter.
5. The window says **"Sent. LUAp0rt should appear on the TV within a few seconds."**

The launcher sends once and never retries by itself. After the menu appears on your TV, the PC is no longer needed: LUAp0rt runs from the console's memory and your USB drive.

> [!NOTE]
> The LUAp0rt Launcher app from LUAp0rt GBA v0.2.0 is a different program for the older release. It does not start LUAp0rt 1.0.

## Part 5: play

- **Move** with the D-pad. **Cross** chooses, **Circle** goes back, **R1** opens the menu.
- Open a system, pick a game, press **Play**.
- **To leave a game, hold L1 + R1 + L2 + R2 together for a moment.** You come back to the menu, on the game you played.
- **To stop LUAp0rt**, leave the game first, then open the menu with R1 and choose **Exit LUAp0rt**. You are back in *Star Wars Racer Revenge*.

Everything else, including how each console's buttons map to the controller and how to choose Native or Enhanced 2× graphics: [USER_GUIDE.md](USER_GUIDE.md).

**Next time** you only need Part 4 and Part 5.

## If something goes wrong

| What you see | What to do |
|---|---|
| "Python 3 was not found" | Do [Part 1](#part-1-install-python-on-your-pc), and make sure you tick *Add python.exe to PATH*. Then try again. |
| Setup does not list my drive | Press **Look again**. If it still is not listed, choose **Use a folder instead...** and pick the drive itself. |
| "This drive is formatted as NTFS" | Use a drive formatted as exFAT or FAT32. |
| The start window says a file is `DIFFERENT` or `MISSING` | Your download is damaged or incomplete. Download `LUAp0rt_v1.0.zip` again and extract it into a new folder. |
| "connection refused" or a time-out | The loader is not waiting yet, the network address is wrong, or the PC and PS5 are on different networks. Check steps 2 and 3 of Part 4. |
| `blob: no live receiver` | Close the game completely (PS button > Close Application), start it and Luac0re again, then run `Start_LUAp0rt.bat` again. Do not send several times into the same session. |
| Nothing appears on the TV | Close the game completely, start it and Luac0re again, and try once more. Some consoles cannot give LUAp0rt the memory it needs on the first try. |
| The menu shows plain block letters and has no sound | LUAp0rt's menu files are not on the drive. Run Setup again and press **Prepare the drive**. |
| A system shows no games | The games are not in that system's folder on the drive. Run Setup and add them with **Add Folder...** or **Add games...**. |
| A Game Boy Advance game does not start | Add your GBA BIOS file in Setup, on the Games step. |
| A PlayStation game is missing from the list | `.chd` and `.m3u` files are not supported. Use the `.cue` (with its `.bin` files) or `.pbp` version. |
| A Super Nintendo game shows `code -723` | The game needs an enhancement chip LUAp0rt does not support (for example DSP-1). |

Still stuck? See [KNOWN_LIMITATIONS.md](KNOWN_LIMITATIONS.md), or open an issue and describe what you did and what you saw.

> [!NOTE]
> The guides inside the 1.0 package say **Add Files** where Setup's button says **Add games...**, and one line on Setup's Prepare page lists `.chd` and `.m3u`. Both are wording slips: see [ERRATA.md](ERRATA.md).
