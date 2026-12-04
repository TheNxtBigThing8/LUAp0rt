# Using LUAp0rt 1.0

The bar at the bottom of the screen shows which buttons do something on the current screen.

## The dashboard

| Button | Does |
|---|---|
| D-pad left / right | Move along the system tiles. The row scrolls when there are more tiles than fit; arrows at the edges show that more tiles are that way. |
| Cross | Open the selected system |
| D-pad down | Move to Recent Games / the game library row, then Favorites |
| R1 | The LUAp0rt menu (Audio, Exit LUAp0rt) |

The PlayStation 2, Dreamcast and GameCube tiles say **COMING SOON**: they cannot be played in 1.0.

## A system page

| Button | Does |
|---|---|
| D-pad left / right | Browse the games (hold to move faster) |
| L2 / R2 | Jump to the previous / next letter group |
| Cross or D-pad up | Move to the actions on the right: Play, Resume, Favorite, Settings |
| R1 | The system menu |
| Circle | Back to the dashboard |

## Graphics settings (PlayStation and Nintendo 64)

On a PlayStation or Nintendo 64 game page, a **GRAPHICS** line shows two settings for that game:

| Setting | Choices | What it does |
|---|---|---|
| Internal Resolution | **Native** (default) / Enhanced 2× | Native draws the game at the console's own resolution, at full speed. Enhanced 2× draws it at twice the resolution in each direction: finer detail, more work, and it can run slower. |
| Integer Scaling | **On** (default) / Off | On: every source pixel becomes the same whole number of screen pixels (sharp). Off: a larger picture. On the Nintendo 64, Off fills the screen height. On the PlayStation, Off is the larger "zoom" picture (the same as the in-game zoom), which crops a few lines at the top and bottom. |

To change them: on the game page, go to **Play**, press **D-pad up** to reach the GRAPHICS line, move with left / right, and press **Cross** to change the selected setting. Press **D-pad down** to go back to Play. The system menu's **Display / Graphics** row opens the same line.

- The choice is kept for that game only, on the USB drive. Other games keep theirs.
- A setting marked **NOT TESTED** has not been fully tested on a console yet, and Play shows a note while it is selected. Nintendo 64 at Enhanced 2× runs below full speed with crackling sound (see `KNOWN_LIMITATIONS.md`).
- If you change a setting and press Play straight away, LUAp0rt may say "saving settings - press Play again": press Play once more.

## Playing

**Leave a game: hold L1 + R1 + L2 + R2 together for a moment.** LUAp0rt reopens the library on the game you played.

| Controller | Game Boy Advance | Super Nintendo | PlayStation | Nintendo 64 |
|---|---|---|---|---|
| D-pad | D-pad | D-pad | D-pad | D-pad |
| Cross | A | B | Cross | A |
| Circle | A | A | Circle | — (C button while R2 is held) |
| Square | B | Y | Square | B (C button while R2 is held) |
| Triangle | B | X | Triangle | — (C button while R2 is held) |
| L1 / R1 | L / R | L / R | L1 / R1 | L / R |
| L2 | — | — | L2 | Z |
| R2 | — | — | R2 | held: Cross / Circle / Square / Triangle become the C buttons |
| Left stick | — | — | Left stick | Control stick |
| Right stick | — | — | Right stick | C buttons |
| OPTIONS | Start | Start | Start | Start |
| Touch pad | Select | Select | Select | — |
| **L3 + R3 + OPTIONS** | — | Zoom (larger picture) | Zoom (larger picture) | — |
| **L3 + R3, held one second** | — | — | ANALOG on / off | — |

The zoom combination changes the picture for the rest of that game only; the GRAPHICS setting decides how the next start begins. **Zoom (L3 + R3 + OPTIONS) and the exit hold (L1 + R1 + L2 + R2) are different combinations.**

## Saves and backups

- **Saves are on the console**, written by each emulator: GBA and SNES battery saves, PlayStation memory cards, Nintendo 64 saves (EEPROM, SRAM, Flash and controller pak in one file). Super Mario 64 keeps the save it already had.
- **Backups:** with backups turned on (Setup does it), LUAp0rt copies a game's save to the USB drive right after you leave a game whose save changed. It keeps the newest and the previous copy, checks each copy after writing it, and never writes a blank or damaged save over a good backup. Without the drive, games still play and save on the console.
- **Restoring a backup to the console is not automatic** in this version. Keep the drive's `saves` folder safe; see `KNOWN_LIMITATIONS.md`.
- **Always leave a game with the four-button hold before you exit LUAp0rt** or close the host application.

## Favourites and recent games

Favourites are stored on the USB drive. Recent Games shows the games you looked at most recently in this session.
