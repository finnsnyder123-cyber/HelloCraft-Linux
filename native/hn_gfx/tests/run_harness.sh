#!/usr/bin/env bash
# run_harness.sh - builds and runs the Linux harness against build/hn_gfx.so (build that first with ../build_linux.sh).
# The harness pretends to be Hello Neighbor (an X11 window with a GL context) and Minecraft (an overlay frame);
# hn_gfx is loaded through LD_PRELOAD exactly like in the game.
set -euo pipefail
cd "$(dirname "$0")"
CXX=${CXX:-g++}
B=../build
if [ ! -f "$B/hn_gfx.so" ] || [ ! -f "$B/hn_preload.so" ]; then
    echo "build hn_gfx first: ../build_linux.sh" >&2
    exit 1
fi
"$CXX" -std=c++20 -O2 -Wall -Wextra harness_linux.cpp -o "$B/harness_linux" -lGL -lX11

# Private names so a running Minecraft / Hello Neighbor is not disturbed, and the log goes next to the build.
export XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/tmp}"
export HN_GFX_OVERLAY_NAME="Local\\HelloNeighborMC_overlay_harness"
export HN_GFX_WORLD_NAME="Local\\HelloNeighborMC_world_harness"
export HN_GFX_LOG="$PWD/$B/harness_hn_gfx.log"
export HN_GFX_PRELOAD_LOG="$PWD/$B/harness_preload.log"
export HN_GFX_LIB="$PWD/$B/hn_gfx.so"
export HN_GFX_NO_WORLD=1
export LD_PRELOAD="$PWD/$B/hn_preload.so"

set +e
"$B/harness_linux" "${1:-60}"
RC=$?
set -e
echo "---- hn_gfx.log ----"
cat "$HN_GFX_LOG" 2>/dev/null | tail -25
echo "---- preload log ----"
cat "$HN_GFX_PRELOAD_LOG" 2>/dev/null | tail -10
exit $RC
