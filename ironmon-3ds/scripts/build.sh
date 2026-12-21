#!/usr/bin/env bash
# Builds the Homebrew Launcher app: $BUILD/3ds/ironmon-3ds.3dsx (BUILD defaults to <repo>/build-3ds).
# Needs devkitPro with 3ds-dev and 3ds-portlibs (DEVKITPRO defaults to /opt/devkitpro).
set -euo pipefail
source "$(dirname "$0")/env.sh"
mkdir -p "$BUILD" && cd "$BUILD"
[ -f CMakeCache.txt ] || cmake -DCMAKE_TOOLCHAIN_FILE="$ROOT/src/platform/3ds/CMakeToolchain.txt" \
  -DCMAKE_BUILD_TYPE=Release -DUSE_LUA=OFF "$ROOT"
make -j"$(nproc)" mgba.elf
cd 3ds
smdhtool --create "Ironmon 3DS" "Pokemon GBA + Ironmon Tracker" "Kol (mGBA by endrift)" "$ROOT/res/mgba-48.png" \
  ironmon-3ds.smdh
3dsxtool mgba.elf ironmon-3ds.3dsx --smdh=ironmon-3ds.smdh
echo "built $BUILD/3ds/ironmon-3ds.3dsx"
