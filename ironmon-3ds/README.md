# ironmon-3ds/

Build and test files for Ironmon 3DS. The app's code lives in `src/platform/3ds/` (`ironmon/`, `ironmon-panel.c`,
and changes in `main.c`); the randomizer port is in `src/platform/3ds/ironmon/randomizer/`.

| Path | What it is |
|---|---|
| `scripts/build.sh` | Builds `ironmon-3ds.3dsx` into `$BUILD` (default `build-3ds/`) |
| `scripts/build-cia.sh` | Builds `ironmon-3ds.cia` (needs `makerom` and `bannertool`) |
| `scripts/build-fonts.sh` | Converts the fonts to `.bcfnt` (devkitPro `mkbcfnt`) |
| `scripts/make-sd-package.sh` | Builds `ironmon-3ds-sd.zip`; set `TRACKER` to an Ironmon-Tracker checkout (v9.4.0) |
| `settings/` | The New Run settings (`.rnqs`) shipped in the SD zip, and the player guide `README-3DS.txt` |
| `verify/check-seeds.sh` | Runs the real UPR ZX 4.6.1 jar and the C port on the same ROM/settings/seed and compares them |

Typical release build:

```sh
ironmon-3ds/scripts/build.sh
ironmon-3ds/scripts/build-cia.sh
TRACKER=/path/to/Ironmon-Tracker ironmon-3ds/scripts/make-sd-package.sh
```

Checking the randomizer against the jar with your own ROM:

```sh
JAR=PokeRandoZX.jar ROM=Emerald.gba SETTINGS="ironmon-3ds/settings/Emerald Kaizo (official).rnqs" \
  ironmon-3ds/verify/check-seeds.sh 1 42 -7
```

The `.rnqs` files hold the official settings strings from the
[Official IronMON Randomizer Settings](https://gist.github.com/UTDZac/a147c497424dfbd537d8c4b0c22b5621) gist
(Ruby/Sapphire reuse the Emerald file). The official Emerald Kaizo setup randomizes a *boosted* Source ROM:
apply `Emerald Boost (official).rnqs` once, then the Kaizo settings to its output. The app does that itself.
