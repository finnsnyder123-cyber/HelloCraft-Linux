#!/usr/bin/env bash
# build_bridge.sh - builds hn_bridge (release) into protocol/build, or into the folder given as the first argument
# (a running bridge does not lock its binary on Linux, but the release script keeps its own copy anyway).
#
# SDK_SYSROOT=<unpacked Steam runtime> builds with that sysroot's compiler and libraries, for a machine that has no
# development headers of its own (packaging/build_appimage.sh does this).
set -euo pipefail
cd "$(dirname "$0")"
CXX=${CXX:-g++}
B=${1:-build}
mkdir -p "$B"
if [ -n "${SDK_SYSROOT:-}" ] && [ -x "$SDK_SYSROOT/usr/bin/g++" ]; then
    S="$SDK_SYSROOT"
    # $S/lib first: the SDK's real libdl lives there (usr/lib's libdl.so points at the host's stub).
    CXX="$S/usr/bin/g++ -isysroot $S -B/usr/bin -B$S/usr/bin -L$S/lib/x86_64-linux-gnu -L$S/usr/lib/x86_64-linux-gnu"
    CXX="$CXX -Wl,-rpath-link,$S/lib/x86_64-linux-gnu -Wl,-rpath-link,$S/usr/lib/x86_64-linux-gnu -Wl,--sysroot=$S"
fi
$CXX -std=c++20 -O2 -Wall -Wextra -Wno-unused-parameter tools/hn_bridge.cpp -o "$B/hn_bridge"
echo "built $B/hn_bridge"
