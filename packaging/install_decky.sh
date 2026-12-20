#!/usr/bin/env bash
# install_decky.sh - puts HelloCraft into the Deck's Quick Access menu (a Decky Loader plugin).
#
#   scripts/install_decky.sh            install the plugin (asks for sudo: the plugins folder is root's)
#   scripts/install_decky.sh --dry-run  only say what it would do
#   scripts/install_decky.sh --uninstall
#
# What it does:
#   1. copies this HelloCraft payload (the scripts, the built libraries, the mod jar) into
#      ~/homebrew/plugins/HelloCraft/  - the plugin reads it from there, so the Decky menu needs nothing else
#   2. writes plugin.json, main.py and dist/index.js (the Quick Access panel) next to it
#   3. tells Decky Loader to reload its plugins (systemctl restart plugin_loader)
#
# Needs Decky Loader already installed (https://github.com/SteamDeckHomebrew/decky-loader). The panel is in the Quick
# Access menu under "HelloCraft": Install / Play / Verify / Doctor / Uninstall.
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PLUGINS="${DECKY_PLUGINS_DIR:-$HOME/homebrew/plugins}"
NAME="HelloCraft"
DEST="$PLUGINS/$NAME"
DRY=0
UNINSTALL=0
for a in "$@"; do
    case "$a" in
        --dry-run) DRY=1 ;;
        --uninstall) UNINSTALL=1 ;;
        -h|--help) sed -n '2,16p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) printf 'unknown option: %s\n' "$a" >&2; exit 2 ;;
    esac
done
C_B=$'\033[1;36m'; C_G=$'\033[1;32m'; C_Y=$'\033[1;33m'; C_R=$'\033[1;31m'; C_0=$'\033[0m'
step() { printf '\n%s==>%s %s\n' "$C_B" "$C_0" "$*"; }
ok()   { printf '    %s✓%s %s\n' "$C_G" "$C_0" "$*"; }
warn() { printf '    %s!%s %s\n' "$C_Y" "$C_0" "$*"; }
die()  { printf '    %s✗%s %s\n' "$C_R" "$C_0" "$*" >&2; exit 1; }
run()  { if [ "$DRY" = 1 ]; then printf '    would run: %s\n' "$*"; else "$@"; fi; }
SUDO=""
[ -w "$PLUGINS" ] || SUDO="sudo"

if [ "$UNINSTALL" = 1 ]; then
    step "removing the HelloCraft Decky plugin"
    [ -d "$DEST" ] || { warn "not installed ($DEST)"; exit 0; }
    run $SUDO rm -rf "$DEST"
    ok "removed $DEST"
    if command -v systemctl >/dev/null; then run $SUDO systemctl restart plugin_loader 2>/dev/null || warn "restart Decky Loader to unload the plugin"; fi
    exit 0
fi

if [ ! -d "$PLUGINS" ]; then
    die "Decky Loader is not installed ($PLUGINS not found) - install it first: https://github.com/SteamDeckHomebrew/decky-loader"
fi
# The plugin files sit in decky-plugin/ in a checkout; inside the AppImage they are next to this script.
PLUGIN_SRC="$ROOT/decky-plugin"
[ -f "$PLUGIN_SRC/main.py" ] || PLUGIN_SRC="$(cd "$(dirname "$0")/.." && pwd)"
[ -f "$PLUGIN_SRC/main.py" ] || die "the Decky plugin files are missing from this copy of HelloCraft"

step "1/3 the plugin folder"
run mkdir -p "$DEST" 2>/dev/null || { run $SUDO mkdir -p "$DEST"; }
# the plugin's own files
run $SUDO cp "$PLUGIN_SRC/plugin.json" "$PLUGIN_SRC/main.py" "$PLUGIN_SRC/src.js" "$DEST/"
run $SUDO mkdir -p "$DEST/dist"
run $SUDO cp "$PLUGIN_SRC/src.js" "$DEST/dist/index.js"
ok "$DEST (plugin.json, main.py, dist/index.js)"

step "2/3 the HelloCraft payload the plugin runs"
# The plugin runs the same scripts as the desktop window. They are copied next to main.py, so the plugin does not
# depend on where the AppImage or the checkout lives.
# The payload is either the folder this script lives in (inside the AppImage: .../usr/share/hellocraft) or the
# repo root (a checkout: scripts/ next to packaging/).
PAYLOAD="$ROOT"
[ -d "$PAYLOAD/scripts" ] || PAYLOAD="$(cd "$(dirname "$0")/.." && pwd)"
for d in scripts native protocol ue4ss-mods; do
    [ -d "$PAYLOAD/$d" ] || continue
    run $SUDO cp -r "$PAYLOAD/$d" "$DEST/"
done
for f in INSTALL-LINUX.md README.md VERSION; do
    [ -f "$PAYLOAD/$f" ] && run $SUDO cp "$PAYLOAD/$f" "$DEST/"
done
[ -d "$PAYLOAD/fabric-mod" ] && run $SUDO mkdir -p "$DEST/fabric-mod" && \
    for f in "$PAYLOAD"/fabric-mod/hnmc-*.jar "$PAYLOAD"/fabric-mod/fabric-api-*.jar; do [ -f "$f" ] && run $SUDO cp "$f" "$DEST/fabric-mod/"; done
[ -f "$PAYLOAD/native/hn_gfx/build_linux.sh" ] && ok "scripts and built libraries copied"
ok "payload in $DEST"

step "3/3 reloading Decky Loader"
if command -v systemctl >/dev/null && systemctl list-units --full -all 2>/dev/null | grep -q plugin_loader; then
    run $SUDO systemctl restart plugin_loader && ok "plugin_loader restarted" || warn "could not restart plugin_loader - reboot or restart Decky Loader"
else
    warn "the plugin_loader service was not found: restart Decky Loader (or reboot) to pick the plugin up"
fi

step "done"
printf '    the panel is in the Quick Access menu (... button) under "HelloCraft"\n'
printf '    it can: Install, Play, Verify, Doctor, Uninstall - the same as the desktop window\n'
