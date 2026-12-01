#!/usr/bin/env bash
# run_bridge_test.sh - chain test: pipe_sim (stands in for Lua) -> hn_bridge -> shared memory -> fake_mc.
# Private names throughout. Runs TWO Lua sessions back to back on one bridge: reusing a dead pipe used to deadlock.
set -euo pipefail
cd "$(dirname "$0")"
CXX=${CXX:-g++}
B=build
mkdir -p "$B"
FLAGS=(-std=c++20 -O2 -Wall -Wextra -Wno-unused-parameter)
"$CXX" "${FLAGS[@]}" tools/hn_bridge.cpp -o "$B/hn_bridge"
"$CXX" "${FLAGS[@]}" tools/pipe_sim.cpp -o "$B/pipe_sim"
"$CXX" "${FLAGS[@]}" tools/fake_mc.cpp -o "$B/fake_mc"
MAPNAME="Local\\HelloNeighborMC_bridge_$$"
PIPE="hnmc_test_$$"
"$B/hn_bridge" "$MAPNAME" "$PIPE" --sessions 2 > "$B/bridge_test.out" 2>&1 &
BRIDGE=$!
"$B/fake_mc" "$MAPNAME" > "$B/fake_mc_test.out" 2>&1 &
MC=$!
sleep 0.3
RC=0
"$B/pipe_sim" "$PIPE" 4 || RC=1
[ $RC -eq 0 ] && { "$B/pipe_sim" "$PIPE" 4 || RC=1; }
wait $BRIDGE || true
wait $MC || true
cat "$B/bridge_test.out"
exit $RC
