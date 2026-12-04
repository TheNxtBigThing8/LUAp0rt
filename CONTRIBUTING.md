# Contributing to LUAp0rt

Thank you for wanting to help. Reports from real consoles are the most useful thing you can give this project.

## Before anything else

- **Never share games, BIOS files or console firmware**, and never link to them. Issues and pull requests that do will be closed.
- **Do not post personal information.** Remove your network addresses, user names and folder paths from anything you paste.
- LUAp0rt does not explain how to set up the host application or the Lua loader, and issues about obtaining them are out of scope.

## Reporting a problem

Open an issue with the **Bug report** form. The more of this you can give, the faster it can be understood:

- What you did, step by step, and what you expected.
- What happened instead: what was on the TV, and any message or code number.
- Which system and which game, and whether Native or Enhanced 2× was selected.
- Your setup: PS5 system software version, host application, Lua loader, how the USB drive is formatted.
- Whether it happens every time.

Check [docs/KNOWN_LIMITATIONS.md](docs/KNOWN_LIMITATIONS.md) first. If your problem is listed there, it is known.

## Reporting how a game runs

Use the **Game report** form. A short, honest report helps more than a long one: did it start, was it full speed, was the sound clean, did it save.

## Suggesting something

Read the [roadmap](docs/ROADMAP.md) first, then open an issue and describe what you would like and why. Things that are wrong are fixed before things that are missing.

## Changing the code

1. Read [docs/developer/README.md](docs/developer/README.md) and [docs/developer/ARCHITECTURE.md](docs/developer/ARCHITECTURE.md).
2. Build the unchanged source first, and see it pass: [docs/developer/BUILDING.md](docs/developer/BUILDING.md).
3. Open an issue before a large change, so the work is not wasted.
4. Keep a change to one thing. Say which programs it alters; the build's final comparison should fail for those, and only those.
5. Say how you tested it, and on what. A scheduling or sound change needs a hardware test: a PC cannot stand in for the console.

**Licences.** LUAp0rt is under the GNU GPL, version 2 or later. By contributing, you agree that your contribution is released under the same licence. Do not add code whose licence cannot be combined with it, and keep every upstream copyright header. If you bring in third-party code, add it to `THIRD_PARTY_NOTICES.md` and include its licence text.

## Credits

**NBT — Creator and Lead Developer of LUAp0rt.** Contributors are credited in [CREDITS.md](CREDITS.md).
