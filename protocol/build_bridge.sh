#!/usr/bin/env bash
# build_bridge.sh - builds hn_bridge (release) into protocol/build, or into the folder given as the first argument
# (a running bridge does not lock its binary on Linux, but the release script keeps its own copy anyway).
set -euo pipefail
cd "$(dirname "$0")"
CXX=${CXX:-g++}
B=${1:-build}
mkdir -p "$B"
"$CXX" -std=c++20 -O2 -Wall -Wextra -Wno-unused-parameter tools/hn_bridge.cpp -o "$B/hn_bridge"
echo "built $B/hn_bridge"
