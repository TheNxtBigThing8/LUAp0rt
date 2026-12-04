# Hardware performance

This page records how LUAp0rt 1.0 performs on a real PlayStation 5, how that was measured, and where it still falls short.

- [How the numbers were taken](#how-the-numbers-were-taken)
- [Nintendo 64](#nintendo-64)
- [Six logical CPUs instead of three](#six-logical-cpus-instead-of-three)
- [Audio](#audio)
- [The other systems](#the-other-systems)
- [Memory and switching](#memory-and-switching)
- [What these numbers do not say](#what-these-numbers-do-not-say)

## How the numbers were taken

- **On hardware.** Every figure here comes from a PS5 on system software 7.61. A PC cannot predict how the console schedules threads, and LUAp0rt's own tests showed it: one change that was 1 % faster on a PC was 35 % slower on the console. Scheduling changes were therefore accepted only on console evidence.
- **From the programs' own counters.** Development builds log frame timing, sound-buffer state and renderer time while a game runs. The released launcher sends no log off the console.
- **Speed is game speed.** For the Nintendo 64, the figure is the console's video interrupts per second: 60 means the game runs at full speed, 45 means it runs at three-quarters speed.
- **Sound is judged by ear.** Counters can show that sound was delivered on time. They cannot show that it sounds right. A result was called clean only after listening on the console.
- **"Tested games" are few.** The games named here are the ones used in the test sessions. They are not a compatibility list.

## Nintendo 64

The Nintendo 64 program pairs the parallel-n64 core (mupen64plus) with **SoftRDP**, a software renderer. A software renderer draws every pixel on the CPU, so the heaviest scenes are the ones that fill the screen with layered, textured surfaces: menus, as it turned out, more than open 3D play.

![Nintendo 64 speed on PS5 hardware, before and after LUAp0rt 1.0's scheduling and renderer work](assets/performance-n64.svg)

### One session, five configurations

The table below is one hardware session in which the Nintendo 64 program switched between five configurations while the same scenes stayed on screen. Each cell is *game speed / times the sound buffer ran empty / renderer time per frame*.

| Scene | Baseline: 3 CPUs | + render workers on CPUs 3, 4, 5 | + presentation worker | + fourth render worker | + exact renderer shortcuts |
|---|---|---|---|---|---|
| Ocarina of Time, file select, Native | 50.81 / 2,333 / 7.6 ms | 59.04 / 3,135 / 11.0 ms | 60.06 / 7 / 11.0 ms | 60.02 / 0 / 8.2 ms | **60.02 / 0 / 7.9 ms** |
| Mortal Kombat 4, practice menu, Native | 47.78 / 2,423 / 9.1 ms | 56.16 / 3,600 / 9.6 ms | 59.26 / 4,578 / 9.6 ms | 60.08 / 2 / 7.1 ms | **60.02 / 0 / 5.7 ms** |
| Super Mario 64, castle grounds, Native | 60 | 60 | 60 | 60 | **60** (no empty buffers in any configuration) |
| Super Mario 64, Enhanced 2× | 31.54 / 1,422 / 14.0 ms | 33.61 / 3,370 / 15.6 ms | 35.47 / 2,777 / 15.6 ms | 41.84 / 1,855 / 10.6 ms | **42.73 / 1,842 / 10.1 ms** |

The last column is the configuration LUAp0rt 1.0 ships, fixed from the first frame.

The session a day earlier measured the first two columns on their own and returned to the baseline at the end of each game. It gave 46.5 → 59.1 for Ocarina of Time and 42.7 → 56.2 for Mortal Kombat 4, and the baseline repeated to within 0.1. The second column of the table above reproduced that session to within 0.2. The baseline itself varies from session to session (46.5 to 50.8, and 42.7 to 47.8), which is why this page quotes it as a range.

### The release build

The 1.0 programs were then run in their own session, without any switching:

| Game | Mode | Time measured | Game speed | Sound buffer ran empty | By ear |
|---|---|---|---|---|---|
| Ocarina of Time, file select | Native | 3.5 min | 60.02 | 9 times, all in the first 5 seconds while the game starts, then never | Clean from the start |
| Mortal Kombat 4, practice | Native | 3.5 min | 60.02 | Never | Clean throughout |
| Super Mario 64 | Native | 1.5 min | 59.92 | Never | Clean |
| Super Mario 64 | Enhanced 2× | 1.3 min | 45.5 | 2,397 times | **Crackles** |

### Where it started

For scale, this is the Nintendo 64 program's history on the console, with Super Mario 64 at Native:

| Stage | Game speed |
|---|---|
| First playable build | about 19 |
| Own memory heap, faster signal processor code | about 33 |
| Multi-threaded renderer | about 40 |
| Sound buffer with its own worker, steadier frame presentation | 59.4 |
| LUAp0rt 1.0 | 59.9 |

Part-way through, the renderer was replaced: the original one could not be published under LUAp0rt's licence, and SoftRDP could. SoftRDP matched it on Super Mario 64 but was slower in other games' heavy scenes. That gap is what the scheduling work on this page closed.

## Six logical CPUs instead of three

LUAp0rt runs inside a host application, and every thread it creates inherits that application's CPU set: three logical CPUs, numbered 0 to 2. For three systems that is plenty. For a software-rendered Nintendo 64 it was the ceiling.

The work went in three steps, each one a separate console test:

1. **Look, without changing anything.** A read-only check found that the *process* is allowed more CPUs than its threads inherit. The three-CPU limit was a default, not a rule.
2. **Measure each CPU.** A test thread was placed on each CPU in turn to measure how much of it was actually free and whether pairs of CPUs really run in parallel. CPUs 3, 4 and 5 were usable. CPU 6 was already busy, and the console refused CPU 7. LUAp0rt does not use either.
3. **Place the renderer.** The Nintendo 64 program's three render workers were moved to CPUs 3, 4 and 5, leaving CPUs 0 to 2 to the emulation core, sound and a fourth render worker. The renderer and the core stopped competing for the same CPUs.

Two more things make this safe:

- **It is asked for, not assumed.** Every placement is requested, read back and checked. If the console refuses, the program runs in the three-CPU arrangement, as it did before.
- **Only the Nintendo 64 program does it.** Game Boy Advance, Super Nintendo and PlayStation run at full speed on the inherited three CPUs and were left alone.

The "exact renderer shortcuts" in the last column skip two kinds of work whose result cannot be seen: row spans a worker does not own, and a blending step that would pass its input through unchanged. *Exact* is meant literally: on a PC, the frames were compared with the unoptimised renderer's and are identical.

## Audio

Four separate audio problems were found and dealt with on the way to 1.0. Each result was confirmed by ear on the console.

| Problem | Cause | Fix |
|---|---|---|
| **Nintendo 64: crackle in heavy scenes** | The game ran below full speed, so sound arrived late and the buffer ran empty | The scheduling work above. At full speed the buffer no longer runs empty |
| **Super Nintendo: crackle in Super FX 3D scenes** | The emulated sound chip produces a different number of samples each frame, and the old resampler handled each frame on its own | A continuous resampler that plays every sample exactly once |
| **Game Boy Advance and Super Nintendo: occasional crackle** | The program waited for the screen at a moment that could hold up the next sound buffer | The wait was moved so that it no longer delays sound. Both systems measured 59.7 frames per second with no starved sound buffers |
| **Menu: static after leaving a Nintendo 64 game** | Not fully established. It appeared only after Nintendo 64 games, with the menu's sound mixer at its original priority | The mixer now runs at a different, fixed priority that is set and read back on every visit. All nine menu visits of the release session were clean |

The lesson recorded from this work: better timing is not always the fix. In the Super Nintendo case the timing counters were perfect and the crackle was in the samples themselves.

## The other systems

| System | Result | Notes |
|---|---|---|
| Game Boy Advance | 59.7 frames per second, no starved sound buffers | The save is written when you leave the game |
| Super Nintendo | 59.7 frames per second, no starved sound buffers | A game may pause for under a second when it writes its save |
| PlayStation, Native | About full speed in the tested games | See the save pause below |
| PlayStation, Enhanced 2× | About full speed in the tested games | Draws at twice the resolution in each direction |

## Memory and switching

LUAp0rt has a small, fixed amount of memory to work with on the console, so it keeps only one program loaded at a time.

- When you press Play, the menu hands over to the launcher, the launcher takes back the menu's memory, loads the emulator program into the same place, and checks it byte for byte before running it.
- When you leave the game, the same happens in reverse, and the menu reopens on the game you played.
- Free memory is measured at every hand-over. The release session ended, after eight game launches across the systems, with exactly the free memory it started with.

## What these numbers do not say

- **Nintendo 64 at Enhanced 2× is not full speed.** 45.5 of 60 in Super Mario 64, with crackling sound. It is faster than before (31.5), and it is not solved. Use Native for the best experience.
- **PlayStation games pause when they save.** About 0.8 seconds, with a brief sound dropout, each time a game writes its memory card. Nothing is lost. The cause is the console's save storage, and it is on the roadmap.
- **Other games may behave differently.** Only the named games and scenes were measured. A demanding Nintendo 64 game can run below full speed at Native.
- **One console model and one system software version were tested.** Results on other setups are unknown.
- **Topology is not fully known.** The console does not reveal which logical CPUs share a physical core, so LUAp0rt's placement rests on measurement, not on a map.

See also [KNOWN_LIMITATIONS.md](KNOWN_LIMITATIONS.md) and the [roadmap](ROADMAP.md).
