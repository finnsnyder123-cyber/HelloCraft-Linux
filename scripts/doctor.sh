#!/usr/bin/env bash
# doctor.sh - prints what this machine has: the game, Proton, Prism, Java, the X11/GL pieces. Nothing is changed.
#
#   HelloCraft.AppImage doctor
set -uo pipefail
SHARE="${HNCRAFT_SHARE:-$(cd "$(dirname "$0")/.." && pwd)}"
C_B=$'\033[1;36m'; C_G=$'\033[1;32m'; C_Y=$'\033[1;33m'; C_0=$'\033[0m'
have() { if [ -n "$1" ]; then printf '  %s✓%s %s\n' "$C_G" "$C_0" "$2"; else printf '  %s!%s %s\n' "$C_Y" "$C_0" "$2"; fi; }

echo "HelloCraft $(cat "$SHARE/VERSION" 2>/dev/null || echo '(version unknown)')"
echo "image: $SHARE"
echo
echo "this machine"
echo "  system:  $(uname -sr)"
[ -f /etc/os-release ] && echo "  distro:  $(sed -n 's/^PRETTY_NAME=//p' /etc/os-release | tr -d '\"')"
echo "  user:    $(id -un)  (uid $(id -u))"
echo "  shell:   ${SHELL:-unknown}"
echo
echo "the games and tools"
echo "  Hello Neighbor: $(for d in "$HOME/.steam/steam/steamapps/common/Hello Neighbor" "$HOME/.local/share/Steam/steamapps/common/Hello Neighbor" /run/media/*/steamapps/common/"Hello Neighbor"; do [ -d "$d" ] && printf '%s ' "$d"; done)"
PROTON="$(for c in "$HOME/.steam/steam/steamapps/common/Proton - Experimental/proton" "$HOME/.steam/steam/steamapps/common/Proton Hotfix/proton" "$HOME/.steam/steam/steamapps/common"/Proton*/proton; do [ -x "$c" ] && printf '%s ' "$c"; done)"
have "$PROTON" "Proton: ${PROTON:-not found}"
# Every Minecraft launcher this script knows about, and how many instance mods folders each has.
. "$SHARE/scripts/launchers.sh" 2>/dev/null || true
if command -v launchers_list >/dev/null 2>&1; then
    found_any=0
    while IFS=$'\t' read -r lname ldata; do
        [ -n "$lname" ] || continue
        found_any=1
        n="$(launcher_instance_dirs "$lname" "$ldata" 2>/dev/null | wc -l | tr -d ' ')"
        f="$(launcher_instance_dirs "$lname" "$ldata" 2>/dev/null | while IFS= read -r md; do is_fabric_instance "$md" && echo x; done | wc -l | tr -d ' ')"
        printf '  %s✓%s %s: %s  (%s instance(s), %s Fabric)\n' "$C_G" "$C_0" "$lname" "$ldata" "$n" "$f"
    done <<< "$(launchers_list)"
    [ "$found_any" = 1 ] || printf '  %s!%s no Minecraft launcher found (Prism, MultiMC, ATLauncher, GDLauncher, Modrinth, CurseForge, HMCL, vanilla)\n' "$C_Y" "$C_0"
fi
have "$(command -v java 2>/dev/null || true)" "Java: $(java -version 2>&1 | head -1)"
have "$(command -v python3 2>/dev/null || true)" "Python 3: $(python3 --version 2>&1)"
echo
echo "the display"
have "${DISPLAY:-}" "DISPLAY=${DISPLAY:-not set}"
have "${WAYLAND_DISPLAY:-}" "WAYLAND_DISPLAY=${WAYLAND_DISPLAY:-not set}"
if [ -n "${DISPLAY:-}" ] && command -v xdpyinfo >/dev/null; then
    for e in GLX XTEST XInputExtension; do
        xdpyinfo 2>/dev/null | grep -qi "$e" && printf '  %s✓%s X extension %s\n' "$C_G" "$C_0" "$e" || printf '  %s!%s X extension %s missing\n' "$C_Y" "$C_0" "$e"
    done
fi
if command -v glxinfo >/dev/null && glxinfo -B >/dev/null 2>&1; then
    echo "  GL: $(glxinfo -B 2>/dev/null | sed -n 's/^OpenGL renderer string: //p' | head -1)"
fi
echo
echo "what the image shipped"
if [ -d "$SHARE/lib" ] && [ -n "$(ls -A "$SHARE/lib" 2>/dev/null)" ]; then
    ls -1 "$SHARE/lib" 2>/dev/null | sed 's/^/  /'
else
    echo "  (no lib/ here - a checkout builds them into native/hn_gfx/build and protocol/build)"
fi
exit 0
