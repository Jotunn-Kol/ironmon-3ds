#!/usr/bin/env bash
# Converts the tracker's fonts to 3DS .bcfnt with devkitPro's mkbcfnt: Libre Franklin (OFL), with DejaVu Sans as
# the fallback for symbols Libre Franklin lacks (♂ ♀ ★ ...). Only the characters the tracker uses.
# Output: $BUILD/fonts/regular.bcfnt and bold.bcfnt
set -euo pipefail
source "$(dirname "$0")/env.sh"
F=$ROOT/src/platform/3ds/ironmon/fonts
OUT=$BUILD/fonts
mkdir -p "$OUT"
python3 - > "$OUT/whitelist.txt" <<'PY'
cps = list(range(0x20, 0x7F)) + list(range(0xA0, 0x100)) + [0x152, 0x153, 0x178]
cps += list(range(0x2010, 0x2028)) + list(range(0x2030, 0x203B)) + list(range(0x2190, 0x219A))
cps += [0x2605, 0x2606, 0x2630, 0x2640, 0x2642, 0x2570]
print(" ".join(str(c) for c in cps))
PY
mkbcfnt -s 24 -w "$OUT/whitelist.txt" -o "$OUT/regular.bcfnt" "$F/LibreFranklin-Medium.ttf" "$F/DejaVuSans.ttf"
mkbcfnt -s 24 -w "$OUT/whitelist.txt" -o "$OUT/bold.bcfnt" "$F/LibreFranklin-Bold.ttf" "$F/DejaVuSans-Bold.ttf"
echo "built $OUT/regular.bcfnt $OUT/bold.bcfnt"
