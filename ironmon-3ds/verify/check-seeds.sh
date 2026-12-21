#!/usr/bin/env bash
# Cross-checks the C randomizer port against the real Universal Pokemon Randomizer ZX 4.6.1 jar: same ROM, settings
# and seed through both, then compares ROM bytes, log text (minus the timing line) and RNG call counts.
# Usage: JAR=PokeRandoZX.jar ROM=your.gba SETTINGS=file.rnqs check-seeds.sh [seed ...]
# Needs Java (JDK, for javac) and gcc. Uses your own ROM; nothing is uploaded or kept except under $BUILD/verify.
set -uo pipefail
source "$(dirname "$0")/../scripts/env.sh"
: "${JAR:?set JAR}" "${ROM:?set ROM}" "${SETTINGS:?set SETTINGS}"
SEEDS=${*:-123456789 42 -7 987654321}
R=$ROOT/src/platform/3ds/ironmon/randomizer
W=$BUILD/verify; mkdir -p "$W/cls"
javac -cp "$JAR" -d "$W/cls" "$(dirname "$0")/SeededCut.java" || exit 1
gcc -std=gnu99 -O2 -ffp-contract=off -Wall -I"$R" "$R"/jrandom.c "$R"/upr-*.c "$R"/test/run-randomizer.c -lm \
  -o "$W/run-randomizer" || exit 1
fail=0
for seed in $SEEDS; do
  jr=$(java -cp "$JAR:$W/cls" SeededCut "$SETTINGS" "$ROM" "$W/java.gba" "$seed" 26 | tail -1)
  cr=$("$W/run-randomizer" "$R/data" "$SETTINGS" "$ROM" "$W/c.gba" "$seed" 26)
  rom=SAME; cmp -s "$W/java.gba" "$W/c.gba" || { rom=DIFF; fail=1; }
  grep -av '^Time elapsed' "$W/java.gba.log" > "$W/java.log"; grep -av '^Time elapsed' "$W/c.gba.log" > "$W/c.log"
  lg=SAME; cmp -s "$W/java.log" "$W/c.log" || { lg=DIFF; fail=1; }
  echo "seed $seed: rom=$rom log=$lg (java ${jr#RNG Calls: } / c $(echo "$cr" | grep 'RNG Calls' | cut -d' ' -f3) RNG calls)"
done
exit $fail
