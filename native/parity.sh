#!/bin/bash
# The C++ rules, hand-written players and b37's advice against engine.js: every play of the same games must be the same.
# Run: native/parity.sh [build folder]
cd "$(dirname "$0")" || exit 1
OUT=${1:-/tmp/big2-native}; mkdir -p "$OUT"
g++ -O3 -march=native -std=c++17 -Wall -Wno-unused-function -o "$OUT/parity" parity.cpp || exit 1
bad=0
check() { "$OUT/parity" "$@" > "$OUT/a.txt"; node parity.js "$@" > "$OUT/b.txt"; if cmp -s "$OUT/a.txt" "$OUT/b.txt"; then echo "same: $* ($(wc -l < "$OUT/a.txt") games)"; else echo "DIFFERENT: $*"; diff "$OUT/a.txt" "$OUT/b.txt" | head -4 | cut -c1-600; bad=1; fi; }
for o in smart s mix noisy greedy rule; do check 150 $o s 1; check 150 $o smart 77; done
check 3 pimc s 5
check 2 smart b37 9 300
check 2 s b37 11 300
exit $bad
