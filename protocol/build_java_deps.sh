#!/usr/bin/env bash
# build_java_deps.sh - builds the layout dump (from the C++ headers) and the fake host, for the Java tests.
# Windows has protocol/build_java_deps.bat for the same thing.
#
#   build/layout.txt     every protocol offset the Java side mirrors (dev.hnmc.link.LayoutTest compares it)
#   build/fake_host       a Hello Neighbor stand-in: creates the mappings, writes a HostState, reads McState
#
# Needs g++ (C++20). On a machine without it, LayoutTest skips itself and the Java tests that do not need the
# native side still run.
set -euo pipefail
cd "$(dirname "$0")"
CXX=${CXX:-g++}
OUT=${OUT:-build}
mkdir -p "$OUT"
if ! command -v "$CXX" >/dev/null 2>&1 || ! echo 'int main(){}' | "$CXX" -x c++ - -o /dev/null 2>/dev/null; then
  echo "no working C++ compiler ($CXX): skipping layout.txt and fake_host (the Java layout test will skip)"
  exit 0
fi
FLAGS=(-std=c++20 -O1 -g -Wall -Wextra -Wno-unused-parameter)
"$CXX" "${FLAGS[@]}" tools/layout_dump.cpp -o "$OUT/layout_dump"
"$OUT/layout_dump" > "$OUT/layout.txt"
"$CXX" "${FLAGS[@]}" tools/fake_host.cpp -o "$OUT/fake_host"
echo "wrote $OUT/layout.txt and $OUT/fake_host"
