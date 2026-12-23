# Ironmon 3DS: IronMON on a physical Nintendo 3DS

> **For real 3DS hardware.** This is a homebrew app you install on your own (modded) 3DS, New 3DS or 2DS.
> It is not a PC program and not a setup for PC emulators: on a PC, use BizHawk and the regular
> [Ironmon Tracker](https://github.com/besteon/Ironmon-Tracker).

Play **IronMON** on a physical (modded) Nintendo 3DS: the Game Boy Advance Pokémon game on the top screen, the
[Ironmon Tracker](https://github.com/besteon/Ironmon-Tracker) on the touch screen, and **New Run** making a
fresh Kaizo seed right on the 3DS. No PC, Java or BizHawk needed once it is set up.

It is a fork of the [mGBA](https://github.com/mgba-emu/mgba) emulator (3DS port) that runs the **unmodified**
Ironmon Tracker Lua script through a small BizHawk-compatible layer, plus a built-in C port of the
[Universal Pokémon Randomizer ZX](https://github.com/Ajarmar/universal-pokemon-randomizer-zx) 4.6.1.

> **No games are included.** You need your own legally obtained ROMs. This project is not affiliated with
> Nintendo, Game Freak, The Pokémon Company, the IronMON community, or the Ironmon Tracker authors.

<p align="center">
  <img src="docs/new-3ds-photo.jpg" alt="A New 3DS running Ironmon 3DS: a Pokémon game on the top screen, the Ironmon Tracker with the touch strip on the bottom screen" width="360">
  <br>
  <em>Running on a New 3DS: the game on top, the Ironmon Tracker on the touch screen.</em>
</p>

## Features

- Game on the top screen, the full Ironmon Tracker on the bottom screen (touch works like the mouse).
- Touch strip with the tracker's shortcuts: Toggle view, Cycle stat, Mark stat, Team, New run.
- Tracker pop-ups (lookups, notes with the 3DS keyboard, settings) as full-screen touch lists.
- Team View as its own page, Time Machine restore points, crash-recovery undo.
- **New Run on the device**: A + B + START, or the New run button. The tracker's own "Generate ROM each time"
  mode works unchanged; the randomizer runs natively (a New Run takes about 20 seconds on a New 3DS).
- Game picker for several games, each with its own seed, attempt count and New Run profile.

## Supported games and New Run settings

| Game (USA) | New Run settings |
|---|---|
| Emerald | Official Emerald Kaizo, after the official one-time "boost" step |
| FireRed (Rev 1 recommended) | Official FireRed Kaizo |
| LeafGreen | Official FireRed Kaizo (there is no separate LeafGreen string) |
| Ruby, Sapphire | **Unofficial**: the Emerald Kaizo settings + the Emerald boost step (no official string exists) |

Settings strings are from the
[Official IronMON Randomizer Settings](https://gist.github.com/UTDZac/a147c497424dfbd537d8c4b0c22b5621).

**Is New Run the same as on PC?** The randomizer port was checked against the real UPR ZX 4.6.1 `.jar`:
for every game above, 25 seeds each (including negative and 64-bit seeds) produced **byte-identical ROMs and
logs**, and seeds made on a real New 3DS (Emerald and Ruby) matched too. Only the settings above are ported; anything else makes
the randomizer stop with a clear "not ported" error instead of producing a different seed.

## Install

You need a 3DS with custom firmware ([3ds.hacks.guide](https://3ds.hacks.guide)), with FBI or the Homebrew
Launcher. Tested on a New 3DS; an Old 3DS should work but is untested and may be slower.

1. Download `ironmon-3ds-sd.zip` and `ironmon-3ds.cia` (or `.3dsx`) from the
   [Releases](../../releases) page.
2. Unzip `ironmon-3ds-sd.zip` to the root of the SD card.
3. Copy your game ROM(s) into `/ironmon/games/` (any file name). Clean ROMs, or ones with only
   quality-of-life patches (for example Faster Emerald / Faster FireRed).
4. Install `ironmon-3ds.cia` with FBI ("Ironmon 3DS" on the HOME menu), or start the `.3dsx` from the
   Homebrew Launcher.
5. Start it. With two or more games you get a picker. The first time you play Emerald, Ruby or Sapphire,
   the app makes that game's boosted Source ROM once.

The full guide is `/ironmon/README-3DS.txt` in the SD zip.

## Build from source

Linux or WSL with [devkitPro](https://devkitpro.org) (`3ds-dev`, `3ds-portlibs`), CMake and Python 3:

```sh
cmake -B build -DCMAKE_TOOLCHAIN_FILE=src/platform/3ds/CMakeToolchain.txt -DCMAKE_BUILD_TYPE=Release -DUSE_LUA=OFF
cmake --build build --target mgba.elf -j
```

The [`ironmon-3ds/`](ironmon-3ds/) folder has the scripts for the `.3dsx`, the `.cia` (needs bannertool and
makerom) and the SD zip, and the randomizer cross-check against the real `.jar`. The project's own code is
in `src/platform/3ds/` (`ironmon/`, `ironmon-panel.c`, changes in `main.c`).

## Licenses and credits

- **The app as a whole is distributed under the GPL-3.0** ([COPYING-GPL-3.0](COPYING-GPL-3.0)), because it
  contains the randomizer port. Individual source files keep their own licenses:
  - mGBA by endrift and contributors: MPL-2.0 ([LICENSE](LICENSE)); the 3DS-side code of this project too.
  - Randomizer port (`src/platform/3ds/ironmon/randomizer/`): GPL-3.0, derived from Universal Pokémon
    Randomizer ZX (UPR-ZX team, based on Dabomstew's Universal Pokémon Randomizer). Its data files
    (offsets, text tables, patches, names) come from UPR ZX 4.6.1.
  - Lua 5.4 (PUC-Rio): MIT.
- **Ironmon Tracker** by besteon and contributors: MIT. Not stored in this repo; the SD zip contains an
  unmodified copy.
- Fonts: Libre Franklin (SIL OFL 1.1), DejaVu Sans (Bitstream Vera / DejaVu license).
- IronMON was created by iateyourpie: rules at [ironmon.gg](https://ironmon.gg).

Pokémon and all related names are trademarks of Nintendo, Game Freak and The Pokémon Company.
