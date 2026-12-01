#!/usr/bin/env bash
# run_two_process.sh - builds fake_host + fake_mc, runs them as two separate processes on a private mapping.
set -euo pipefail
cd "$(dirname "$0")"
CXX=${CXX:-g++}
B=build
mkdir -p "$B"
FLAGS=(-std=c++20 -O2 -Wall -Wextra -Wno-unused-parameter)
"$CXX" "${FLAGS[@]}" tools/fake_mc.cpp -o "$B/fake_mc"
"$CXX" "${FLAGS[@]}" tools/fake_host.cpp -o "$B/fake_host"
MAPNAME="Local\\HelloNeighborMC_twoproc_$$"
"$B/fake_mc" "$MAPNAME" &
MC=$!
set +e
"$B/fake_host" "$MAPNAME" 6
RC=$?
set -e
# fake_mc exits by itself ~2 s after the host heartbeat stops.
wait $MC || true
exit $RC
