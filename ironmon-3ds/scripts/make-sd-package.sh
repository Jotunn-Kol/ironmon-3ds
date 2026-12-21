#!/usr/bin/env bash
# Builds the SD card package: $BUILD/ironmon-3ds-sd.zip (unzip to the SD card root). No ROM is ever included.
# Needs: TRACKER = path to a checkout of https://github.com/besteon/Ironmon-Tracker (tested with v9.4.0),
# a built .3dsx (scripts/build.sh) and fonts (scripts/build-fonts.sh, run here if missing).
set -euo pipefail
source "$(dirname "$0")/env.sh"
: "${TRACKER:?set TRACKER to an Ironmon-Tracker checkout}"
S=$ROOT/ironmon-3ds/settings
W=$BUILD/sd-package
[ -f "$BUILD/fonts/regular.bcfnt" ] || bash "$(dirname "$0")/build-fonts.sh"
[ -f "$BUILD/3ds/ironmon-3ds.3dsx" ] || { echo "run scripts/build.sh first"; exit 1; }
rm -rf "$W" && mkdir -p "$W/ironmon/Ironmon-Tracker" "$W/ironmon/setup" "$W/ironmon/games" "$W/ironmon/fonts" "$W/3ds"
rsync -a --exclude .git --exclude .github --exclude .vscode --exclude 'Settings.ini' --exclude '*.log' \
  "$TRACKER/" "$W/ironmon/Ironmon-Tracker/"
printf '[tracker]\r\nGenerate_ROM_each_time=true\r\nUse_premade_ROMs=false\r\n' > "$W/ironmon/Ironmon-Tracker/Settings.ini"
Q=$W/ironmon/Ironmon-Tracker/quickload
cp "$S/Emerald Kaizo (official).rnqs" "$Q/"
printf 'Placeholder. The Ironmon Tracker only checks that a randomizer .jar is in this folder.\r\nIronmon 3DS never runs Java: it runs its built-in port of Universal Pokemon Randomizer ZX 4.6.1 (GPL-3.0).\r\n' > "$Q/PokeRandoZX.jar"
cp "$S/Emerald Boost (official).rnqs" "$S/FireRed Kaizo (official).rnqs" "$S/LeafGreen Kaizo (official).rnqs" \
   "$S/Ruby Kaizo (Emerald settings).rnqs" "$S/Sapphire Kaizo (Emerald settings).rnqs" "$W/ironmon/setup/"
printf 'Put your own game ROMs here (.gba, any file name): Pokemon Emerald, FireRed, LeafGreen,\r\nRuby or Sapphire. With two or more games the app shows a game picker at launch.\r\nSee /ironmon/README-3DS.txt.\r\n' > "$W/ironmon/games/PUT YOUR GAMES HERE.txt"
F=$ROOT/src/platform/3ds/ironmon/fonts
cp "$BUILD/fonts/regular.bcfnt" "$BUILD/fonts/bold.bcfnt" "$W/ironmon/fonts/"
cp "$F/OFL.txt" "$W/ironmon/fonts/LibreFranklin-OFL.txt"
cp "$F/DejaVu-LICENSE.txt" "$W/ironmon/fonts/"
cp "$S/README-3DS.txt" "$W/ironmon/README-3DS.txt"
cp "$BUILD/3ds/ironmon-3ds.3dsx" "$W/3ds/"
rm -f "$BUILD/ironmon-3ds-sd.zip"
(cd "$W" && python3 -c "
import os, zipfile
with zipfile.ZipFile('$BUILD/ironmon-3ds-sd.zip', 'w', zipfile.ZIP_DEFLATED) as z:
    for root, _, files in os.walk('.'):
        for f in sorted(files):
            p = os.path.join(root, f)
            z.write(p, os.path.relpath(p, '.'))
")
echo "built $BUILD/ironmon-3ds-sd.zip ($(find "$W" -type f | wc -l) files)"
