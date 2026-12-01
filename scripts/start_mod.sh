#!/usr/bin/env bash
# start_mod.sh - starts the whole Linux mod in the right order.
#
#   1. hn_bridge      (protocol/build/hn_bridge)     - connects Hello Neighbor's Lua mod to Minecraft
#   2. Hello Neighbor (with LD_PRELOAD=hn_preload.so) - which loads hn_gfx and draws Minecraft's overlay
#
# Minecraft itself (the Fabric mod) is started separately, e.g. from the Prism/MultiMC/vanilla launcher; this script
# only waits for it, it does not launch it.
#
# Usage:  scripts/start_mod.sh [/path/to/HelloNeighbor/Binaries/Linux]
#         (or set HN_DIR to that folder; default: $HOME/.steam/steam/steamapps/common/Hello Neighbor/HelloNeighbor/Binaries/Linux)
#
# Environment it sets for the game:
#   LD_PRELOAD=.../native/hn_gfx/build/hn_preload.so   the library that hands hn_gfx the game's GLX calls
#   HN_GFX_LIB=.../native/hn_gfx/build/hn_gfx.so       the plugin itself
#   HN_GFX_DIR=<the game's Linux binaries folder>      where hn_gfx.log, hn_keys.txt, hn_camera.txt live
#
# Stop everything with Ctrl+C (the bridge is killed with the script).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
GAME_DIR="${1:-${HN_DIR:-$HOME/.steam/steam/steamapps/common/Hello Neighbor/HelloNeighbor/Binaries/Linux}}"

log() { printf '\033[1;36m[HelloCraft]\033[0m %s\n' "$*"; }
die() { printf '\033[1;31m[HelloCraft]\033[0m %s\n' "$*" >&2; exit 1; }

[ -d "$GAME_DIR" ] || die "Hello Neighbor's Linux folder not found: $GAME_DIR
Pass it as the first argument, or set HN_DIR. (On a Steam Deck it is usually
$HOME/.steam/steam/steamapps/common/Hello Neighbor/HelloNeighbor/Binaries/Linux)"
[ -f "$GAME_DIR/HelloNeighbor-Linux-Shipping" ] || [ -f "$GAME_DIR/HelloNeighbor.sh" ] || \
    log "warning: no HelloNeighbor-Linux-Shipping in $GAME_DIR - starting 'HelloNeighbor.sh' anyway"

# --- the two shared libraries ---
if [ ! -f "$ROOT/native/hn_gfx/build/hn_gfx.so" ] || [ ! -f "$ROOT/native/hn_gfx/build/hn_preload.so" ]; then
    log "building hn_gfx (first run)"
    "$ROOT/native/hn_gfx/build_linux.sh" || die "hn_gfx did not build - see the message above"
fi

# --- the bridge ---
if [ ! -x "$ROOT/protocol/build/hn_bridge" ]; then
    log "building hn_bridge (first run)"
    "$ROOT/protocol/build_bridge.sh" || die "hn_bridge did not build - see the message above"
fi

mkdir -p "${XDG_RUNTIME_DIR:-/tmp}/hellocraft" 2>/dev/null || true

cleanup() {
    if [ -n "${BRIDGE_PID:-}" ] && kill -0 "$BRIDGE_PID" 2>/dev/null; then
        log "stopping the bridge"
        kill "$BRIDGE_PID" 2>/dev/null || true
    fi
}
trap cleanup EXIT INT TERM

log "starting the bridge"
"$ROOT/protocol/build/hn_bridge" &
BRIDGE_PID=$!
sleep 0.5

log "starting Hello Neighbor from $GAME_DIR"
cd "$GAME_DIR"
export HN_GFX_DIR="$GAME_DIR"
export HN_GFX_LIB="$ROOT/native/hn_gfx/build/hn_gfx.so"
export HN_GFX_PRELOAD_LOG="$GAME_DIR/hn_gfx_preload.log"
export LD_PRELOAD="$ROOT/native/hn_gfx/build/hn_preload.so${LD_PRELOAD:+:$LD_PRELOAD}"

if [ -x "$GAME_DIR/HelloNeighbor-Linux-Shipping" ]; then
    GAME="$GAME_DIR/HelloNeighbor-Linux-Shipping"
else
    GAME="$GAME_DIR/HelloNeighbor.sh"
fi

log "game: $GAME"
log "logs: $GAME_DIR/hn_gfx.log, $GAME_DIR/hn_gfx_preload.log; start Minecraft too, then walk into the game"
"$GAME" "$@"
