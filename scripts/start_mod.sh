#!/usr/bin/env bash
# start_mod.sh - starts the whole Linux mod in the right order.
#
#   1. hn_bridge      (protocol/build/hn_bridge)     - connects Hello Neighbor's Lua mod to Minecraft
#   2. Hello Neighbor (with LD_PRELOAD=hn_preload.so) - which loads hn_gfx and draws Minecraft's overlay
#
# Minecraft itself (the Fabric mod) is started separately, e.g. from the Prism/MultiMC/vanilla launcher; this script
# only waits for it, it does not launch it.
#
# Usage:  scripts/start_mod.sh ["/path/to/steamapps/common/Hello Neighbor"]
#         (or set HN_DIR; default: whatever scripts/install_linux.sh saved in settings.ini)
#
# Environment it sets for the game:
#   LD_PRELOAD=.../native/hn_gfx/build/hn_preload.so   the library that hands hn_gfx the game's GLX calls
#   HN_GFX_LIB=.../native/hn_gfx/build/hn_gfx.so       the plugin itself
#   HN_GFX_DIR=<the game's folder>                     where hn_gfx.log, hn_keys.txt, hn_camera.txt live
#
# Stop everything with Ctrl+C (the bridge is killed with the script).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"

# settings.ini is written by scripts/install_linux.sh; it only fills in what is not given on the command line or in HN_DIR.
CONF_HN=""
# settings.ini: next to the scripts (a checkout), or in the user's config folder (what the AppImage writes)
CONF_FILE=""
if [ -f "$ROOT/settings.ini" ]; then CONF_FILE="$ROOT/settings.ini"
elif [ -f "${XDG_CONFIG_HOME:-$HOME/.config}/hellocraft/settings.ini" ]; then
    CONF_FILE="${XDG_CONFIG_HOME:-$HOME/.config}/hellocraft/settings.ini"
fi
[ -n "$CONF_FILE" ] && CONF_HN="$(sed -n 's/^hn_dir=//p' "$CONF_FILE" | head -1)"

GAME_DIR="${1:-${HN_DIR:-${CONF_HN:-$HOME/.steam/steam/steamapps/common/Hello Neighbor}}}"

log() { printf '\033[1;36m[HelloCraft]\033[0m %s\n' "$*"; }
die() { printf '\033[1;31m[HelloCraft]\033[0m %s\n' "$*" >&2; exit 1; }

[ -d "$GAME_DIR" ] || die "Hello Neighbor's folder not found: $GAME_DIR
Pass it as the first argument, set HN_DIR, or run scripts/install_linux.sh to find it."
BIN_DIR="$GAME_DIR"
[ -d "$GAME_DIR/HelloNeighbor/Binaries/Linux" ] && BIN_DIR="$GAME_DIR/HelloNeighbor/Binaries/Linux"
[ -d "$GAME_DIR/Binaries/Linux" ] && BIN_DIR="$GAME_DIR/Binaries/Linux"
[ -x "$BIN_DIR/HelloNeighbor-Linux-Shipping" ] || [ -f "$BIN_DIR/HelloNeighbor.sh" ] || \
    die "no HelloNeighbor-Linux-Shipping or HelloNeighbor.sh in $BIN_DIR
This copy has only the Windows build - in Steam, right-click Hello Neighbor -> Properties -> Compatibility and force
Steam Linux Runtime, then run this again."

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

log "starting Hello Neighbor from $BIN_DIR"
# The game's working folder is where HnLink and hn_gfx look for hn_camera.txt, hn_keys.txt and their logs.
cd "$GAME_DIR"
export HN_GFX_DIR="$GAME_DIR"
export HN_GFX_LIB="$ROOT/native/hn_gfx/build/hn_gfx.so"
export HN_GFX_PRELOAD_LOG="$GAME_DIR/hn_gfx_preload.log"
export LD_PRELOAD="$ROOT/native/hn_gfx/build/hn_preload.so${LD_PRELOAD:+:$LD_PRELOAD}"

if [ -x "$BIN_DIR/HelloNeighbor-Linux-Shipping" ]; then
    GAME="$BIN_DIR/HelloNeighbor-Linux-Shipping"
else
    GAME="$BIN_DIR/HelloNeighbor.sh"
fi

log "game: $GAME"
log "logs: $GAME_DIR/hn_gfx.log, $GAME_DIR/hn_gfx_preload.log; start Minecraft too, then walk into the game"
"$GAME" "$@"
