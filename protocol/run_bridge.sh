#!/usr/bin/env bash
# run_bridge.sh - builds and starts the real bridge on the default mapping and pipe names. Leave this window open
# while playing (or let scripts/start_mod.sh do it).
set -euo pipefail
cd "$(dirname "$0")"
./build_bridge.sh
exec ./build/hn_bridge "$@"
