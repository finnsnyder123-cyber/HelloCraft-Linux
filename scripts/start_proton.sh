#!/usr/bin/env bash
# start_proton.sh - starts HelloCraft on a PC where Hello Neighbor has no native Linux build (which is every Steam copy:
# the game is Windows-only). Hello Neighbor's Windows build runs under Proton, and the Linux port of hn_gfx rides along:
#
#   host                                   Proton prefix (the game)
#   ────                                   ─────────────────────
#   hn_bridge (host binary)  <─────────>   hn_gfx.so + hn_preload.so, loaded into HelloNeighbor-Win64-Shipping.exe
#   Minecraft (Fabric mod)                 through the folder below, which both sides can see
#
# How the plugin gets inside: Proton runs the game with Wine's loader, so Linux shared libraries that the game's
# process loads run natively - that is where hn_preload.so goes in. The game's Direct3D 11 calls are translated by
# Proton; with Proton's OpenGL renderer (wined3d) they reach the X server as GLX, which is exactly what hn_gfx hooks.
# Proton's default Vulkan renderer (DXVK) never produces GLX, so this script selects wined3d for Hello Neighbor
# (PROTON_USE_WINED3D) - that is the one setting that matters, and it is set here, not in the game.
#
# Usage:
#   scripts/start_proton.sh [--dry-run] ["/path/to/steamapps/common/Hello Neighbor"]
#
# Stop everything with Ctrl+C. Logs: <game>/hn_gfx.log and <game>/hn_gfx_preload.log (inside the game folder, which is
# also the game's working folder under Proton).
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DRY=0
GAME_ARG=""
for a in "$@"; do
    case "$a" in
        --dry-run) DRY=1 ;;
        -h|--help) sed -n '2,26p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) GAME_ARG="$a" ;;
    esac
done

log()  { printf '\033[1;36m[HelloCraft]\033[0m %s\n' "$*"; }
warn() { printf '\033[1;33m[HelloCraft]\033[0m %s\n' "$*"; }
die()  { printf '\033[1;31m[HelloCraft]\033[0m %s\n' "$*" >&2; exit 1; }
run()  { if [ "$DRY" = 1 ]; then printf '    would run: %s\n' "$*"; else "$@"; fi; }

# ---- the game folder -------------------------------------------------------------------------------------------
CONF_HN=""
# settings.ini: next to the scripts (a checkout), or in the user's config folder (what the AppImage writes)
CONF_FILE=""
if [ -f "$ROOT/settings.ini" ]; then CONF_FILE="$ROOT/settings.ini"
elif [ -f "${XDG_CONFIG_HOME:-$HOME/.config}/hellocraft/settings.ini" ]; then
    CONF_FILE="${XDG_CONFIG_HOME:-$HOME/.config}/hellocraft/settings.ini"
fi
[ -n "$CONF_FILE" ] && CONF_HN="$(sed -n 's/^hn_dir=//p' "$CONF_FILE" | head -1)"
GAME_DIR="${GAME_ARG:-${HN_DIR:-${CONF_HN:-}}}"
if [ -z "$GAME_DIR" ] || [ ! -d "$GAME_DIR" ]; then
    die "Hello Neighbor's folder not found${GAME_DIR:+: $GAME_DIR}
Run scripts/install_linux.sh first (it finds the game), or pass the folder:
  scripts/start_proton.sh \"/path/to/steamapps/common/Hello Neighbor\""
fi
EXE=""
for c in "$GAME_DIR/HelloNeighbor/Binaries/Win64/HelloNeighbor-Win64-Shipping.exe" \
         "$GAME_DIR/Binaries/Win64/HelloNeighbor-Win64-Shipping.exe"; do
    [ -f "$c" ] && { EXE="$c"; break; }
done
[ -n "$EXE" ] || die "HelloNeighbor-Win64-Shipping.exe not found under $GAME_DIR (is this the Hello Neighbor folder?)"
WIN64="$(dirname "$EXE")"
log "game: $EXE"

# ---- Proton ---------------------------------------------------------------------------------------------------
find_proton() {
    local d c
    for d in "$HOME/.steam/steam/steamapps/common" "$HOME/.local/share/Steam/steamapps/common" \
             "$HOME/.var/app/com.valvesoftware.Steam/data/Steam/steamapps/common"; do
        [ -d "$d" ] || continue
        for c in "$d/Proton - Experimental/proton" "$d/Proton Hotfix/proton" "$d"/Proton[[:space:]]*/proton; do
            [ -x "$c" ] && { printf '%s\n' "$c"; return 0; }
        done
    done
    return 1
}
PROTON="${PROTON_PATH:-$(find_proton || true)}"
if [ -z "$PROTON" ]; then
    warn "no Proton found under the Steam libraries"
    warn "install one in Steam (Library -> Tools -> Proton Experimental) or set PROTON_PATH=/path/to/proton"
    [ "$DRY" = 1 ] || die "nothing to start"
fi
[ -n "$PROTON" ] && log "proton: $PROTON"

# ---- shared folder for both sides -----------------------------------------------------------------------------
# The game runs inside Proton (its own XDG_RUNTIME_DIR, its own /tmp), the bridge on the host. One folder both can
# reach: the user's own $XDG_RUNTIME_DIR/hellocraft. HNCRAFT_RUNTIME_DIR is how every Linux piece is pointed at it.
HOST_RT="${XDG_RUNTIME_DIR:-/tmp}/hellocraft"
run mkdir -p -m 0700 "$HOST_RT" || die "cannot create $HOST_RT"

# ---- the libraries and the bridge -----------------------------------------------------------------------------
NEED_BUILD=0
[ -f "$ROOT/native/hn_gfx/build/hn_gfx.so" ] && [ -f "$ROOT/native/hn_gfx/build/hn_preload.so" ] || NEED_BUILD=1
[ -x "$ROOT/protocol/build/hn_bridge" ] || NEED_BUILD=1
if [ "$NEED_BUILD" = 1 ]; then
    [ "$DRY" = 1 ] && warn "hn_gfx and/or hn_bridge are not built yet - run scripts/install_linux.sh first" || \
        die "hn_gfx and/or hn_bridge are not built yet: run scripts/install_linux.sh (it builds both)"
fi

# Wine's loader only looks at the game folder: put the preload library next to the exe (a copy, refreshed every run).
PRELOAD_IN_GAME="$WIN64/hn_preload.so"
if [ "$NEED_BUILD" = 0 ]; then
    run cp -f "$ROOT/native/hn_gfx/build/hn_preload.so" "$PRELOAD_IN_GAME" || die "cannot copy hn_preload.so into $WIN64"
fi

# ---- environment ----------------------------------------------------------------------------------------------
# Read by the game process (hn_preload.so / hn_gfx.so) and by the bridge.
export HNCRAFT_RUNTIME_DIR="$HOST_RT"
export XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/tmp}"
export HN_GFX_LIB="$ROOT/native/hn_gfx/build/hn_gfx.so"      # the host path: the library is a Linux one, loaded natively
export HN_GFX_DIR="$GAME_DIR"
export HN_GFX_PRELOAD_LOG="$GAME_DIR/hn_gfx_preload.log"
export HN_GFX_LOG="$GAME_DIR/hn_gfx.log"
# Wine swaps a few windows that are not the game's; never draw Minecraft's HUD into those.
export HN_GFX_EXCLUDE="${HN_GFX_EXCLUDE:-explorer.exe,desktop,default ime,winemenubuilder}"
# Wine's loader picks up Linux libraries named in WINEDLLOVERRIDES ("native" = the Linux .so, not a Windows DLL).
export WINEDLLOVERRIDES="${WINEDLLOVERRIDES:+$WINEDLLOVERRIDES;}hn_preload.so=n,b"
# Proton's OpenGL renderer for Direct3D 11: without it the game draws through Vulkan and hn_gfx never sees a frame.
export PROTON_USE_WINED3D="${PROTON_USE_WINED3D:-1}"
# Keep Proton's own debug chatter out of the way unless asked for.
export WINEDEBUG="${WINEDEBUG:--all}"

log "runtime folder: $HOST_RT"
log "renderer: Proton + wined3d (OpenGL) - Minecraft's overlay is drawn on GLX frames"
[ "$DRY" = 1 ] && log "dry run: nothing started"

# ---- the bridge, then the game --------------------------------------------------------------------------------
BRIDGE_PID=""
cleanup() {
    if [ -n "$BRIDGE_PID" ] && kill -0 "$BRIDGE_PID" 2>/dev/null; then
        log "stopping the bridge"
        kill "$BRIDGE_PID" 2>/dev/null || true
    fi
}
trap cleanup EXIT INT TERM

if [ "$DRY" = 1 ]; then
    printf '    would run: %s/protocol/build/hn_bridge &\n' "$ROOT"
    printf '    would run: (cd %s && STEAM_COMPAT_CLIENT_INSTALL_PATH=... STEAM_COMPAT_DATA_PATH=... %s run %s)\n' \
        "$GAME_DIR" "$PROTON" "$EXE"
    exit 0
fi

log "starting the bridge"
"$ROOT/protocol/build/hn_bridge" &
BRIDGE_PID=$!
sleep 0.5

# Proton needs a prefix. If Steam already made one for this game, reuse it (Steam keeps it in <library>/steamapps/compatdata
# /<appid>/pfx); otherwise make one here so nothing of Steam's is touched.
APPID=521890   # Hello Neighbor
COMPAT=""
for lib in "$(dirname "$(dirname "$GAME_DIR")")" "$HOME/.steam/steam/steamapps" "$HOME/.local/share/Steam/steamapps"; do
    [ -d "$lib/compatdata/$APPID/pfx" ] && { COMPAT="$lib/compatdata/$APPID"; break; }
done
if [ -z "$COMPAT" ]; then
    COMPAT="$HOME/.local/share/hellocraft-proton"
    warn "no Steam prefix for Hello Neighbor found; using $COMPAT (first start creates it, which takes a minute)"
fi
mkdir -p "$COMPAT"

log "starting Hello Neighbor through Proton"
cd "$GAME_DIR" || die "cannot cd to $GAME_DIR"
STEAM_COMPAT_CLIENT_INSTALL_PATH="${STEAM_COMPAT_CLIENT_INSTALL_PATH:-$HOME/.steam/steam}" \
STEAM_COMPAT_DATA_PATH="$COMPAT" \
    "$PROTON" run "$EXE" "$@"
