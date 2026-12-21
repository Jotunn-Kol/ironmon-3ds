#!/usr/bin/env bash
# Packages the build as an installable .cia: its own title "Ironmon 3DS" (unique ID 0xF1A30), so it never replaces
# stock mGBA. Needs makerom and bannertool on PATH (or MAKEROM / BANNERTOOL set to them).
# Output: $BUILD/3ds/ironmon-3ds.cia
set -euo pipefail
source "$(dirname "$0")/env.sh"
MAKEROM=${MAKEROM:-makerom}; BANNERTOOL=${BANNERTOOL:-bannertool}
command -v "$MAKEROM" >/dev/null && command -v "$BANNERTOOL" >/dev/null || { echo "makerom/bannertool not found"; exit 1; }
bash "$(dirname "$0")/build.sh" >/dev/null
P3=$ROOT/src/platform/3ds
cd "$BUILD/3ds"
grep -q 'CTR-P-IRON' cia.rsf || { echo "cia.rsf is stale: delete $BUILD and build again"; exit 1; }
arm-none-eabi-strip -o ironmon-3ds-stripped.elf mgba.elf
"$BANNERTOOL" makesmdh -s "Ironmon 3DS" -l "Pokemon GBA + Ironmon Tracker" -p "Kol (mGBA by endrift)" \
  -i "$ROOT/res/mgba-48.png" -o ironmon-3ds.smdh >/dev/null
"$BANNERTOOL" makebanner -ci "$P3/banner.cgfx" -a "$P3/bios.wav" -o ironmon-3ds.bnr >/dev/null
"$MAKEROM" -f cia -o ironmon-3ds.cia -rsf cia.rsf -target t -exefslogo -elf ironmon-3ds-stripped.elf \
  -icon ironmon-3ds.smdh -banner ironmon-3ds.bnr -major 1 -minor 0 -micro 0
echo "built $BUILD/3ds/ironmon-3ds.cia"
