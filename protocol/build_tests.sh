#!/usr/bin/env bash
# build_tests.sh - builds and runs the protocol tests: layout, coordinates, the seqlock and the SPSC rings,
# the overlay triple buffer, and the shared-memory helpers against the Java side's layout.
# Needs only g++ (C++20) and pthreads.
set -euo pipefail
cd "$(dirname "$0")"
CXX=${CXX:-g++}
OUT=${OUT:-build}
mkdir -p "$OUT"
FLAGS=(-std=c++20 -O1 -g -Wall -Wextra -Wno-unused-parameter -pthread)
echo "== layout_test =="
$CXX "${FLAGS[@]}" tests/layout_test.cpp -o "$OUT/layout_test"
"$OUT/layout_test"
echo "== overlay_test =="
$CXX "${FLAGS[@]}" tests/overlay_test.cpp -o "$OUT/overlay_test"
"$OUT/overlay_test"
echo "== layout_dump (for the Java layout test) =="
$CXX "${FLAGS[@]}" tools/layout_dump.cpp -o "$OUT/layout_dump"
"$OUT/layout_dump" > "$OUT/layout.txt"
echo "wrote $OUT/layout.txt ($(wc -l < "$OUT/layout.txt") lines)"
