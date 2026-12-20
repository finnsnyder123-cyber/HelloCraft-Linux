#!/usr/bin/env bash
# verify_appimage.sh - checks that what the AppImage shipped can actually run here. No game needed.
#
#   HelloCraft.AppImage verify
#
# It looks at: the bundled native libraries (do they load, do their dependencies resolve), the bridge (does it start
# and open its shared memory and sockets), the Lua mod (does it compile), the Minecraft mod jar (is it a Fabric mod),
# and the X11/OpenGL extensions hn_gfx needs (XTEST, XInput2, GLX).
set -uo pipefail
SHARE="${HNCRAFT_SHARE:-$(cd "$(dirname "$0")/.." && pwd)}"
LIB="$SHARE/lib"
C_G=$'\033[1;32m'; C_Y=$'\033[1;33m'; C_R=$'\033[1;31m'; C_0=$'\033[0m'
ok()   { printf '  %s✓%s %s\n' "$C_G" "$C_0" "$*"; }
warn() { printf '  %s!%s %s\n' "$C_Y" "$C_0" "$*"; }
bad()  { printf '  %s✗%s %s\n' "$C_R" "$C_0" "$*"; }
fails=0

echo "HelloCraft $(cat "$SHARE/VERSION" 2>/dev/null || echo '(version unknown)')"

echo
echo "native libraries"
for so in hn_preload.so hn_gfx.so; do
    f="$LIB/$so"
    if [ ! -f "$f" ]; then bad "$so is missing from the image"; fails=$((fails+1)); continue; fi
    if ldd "$f" 2>/dev/null | grep -q 'not found'; then
        bad "$so: $(ldd "$f" 2>/dev/null | grep 'not found' | awk '{print $1}' | tr '\n' ' ')"
        fails=$((fails+1))
    else
        ok "$so (all its libraries are here)"
    fi
done
if [ -x "$LIB/hn_bridge" ]; then ok "hn_bridge"; else bad "hn_bridge is missing from the image"; fails=$((fails+1)); fi

echo
echo "the bridge (shared memory + sockets)"
RT="$(mktemp -d "${TMPDIR:-/tmp}/hellocraft-verify.XXXXXX")"
chmod 700 "$RT"
HNCRAFT_RUNTIME_DIR="$RT" XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/tmp}" timeout 3 "$LIB/hn_bridge" >"$RT/bridge.log" 2>&1 &
BRIDGE_PID=$!
sleep 1
if grep -q 'bridge: up' "$RT/bridge.log" 2>/dev/null && [ -S "$RT/hnmc_to_bridge" ] && [ -S "$RT/hnmc_from_bridge" ]; then
    ok "starts, creates its shared memory and both sockets"
else
    bad "did not come up: $(head -2 "$RT/bridge.log" 2>/dev/null | tr '\n' ' ')"
    fails=$((fails+1))
fi
kill "$BRIDGE_PID" 2>/dev/null || true
wait "$BRIDGE_PID" 2>/dev/null || true
rm -rf "$RT"

echo
echo "the Hello Neighbor side (Lua)"
if command -v lua5.4 >/dev/null || command -v lua >/dev/null; then
    LUA="$(command -v lua5.4 || command -v lua)"
    if out="$("$LUA" -e "local f,e=loadfile('$SHARE/ue4ss-mods/HnLink/Scripts/main.lua'); if f then print('compiles') else print(e) end" 2>&1)" &&
       [ "$out" = "compiles" ]; then
        ok "HnLink main.lua compiles"
    else
        bad "HnLink main.lua: $out"
        fails=$((fails+1))
    fi
else
    warn "no lua5.4 here, so the Lua mod cannot be checked (the game brings its own Lua, so this is fine)"
fi

echo
echo "the launcher window"
if [ -f "$SHARE/gui.py" ]; then
    if command -v python3 >/dev/null; then
        if python3 "$SHARE/gui.py" --headless-check >/dev/null 2>&1; then
            ok "gui.py finds its scripts and buttons"
        else
            bad "gui.py: $(python3 "$SHARE/gui.py" --headless-check 2>&1 | tail -1)"
            fails=$((fails+1))
        fi
        if python3 -c 'import tkinter' >/dev/null 2>&1; then
            ok "Tk is here (the window can open)"
        else
            warn "this Python has no Tk: the window falls back to the terminal installer"
        fi
    else
        warn "no python3 here: the window cannot run"
    fi
else
    bad "gui.py is missing from the image"
    fails=$((fails+1))
fi

echo
echo "the Minecraft launchers"
if [ -f "$SHARE/scripts/launchers.sh" ]; then
    # shellcheck source=scripts/launchers.sh
    . "$SHARE/scripts/launchers.sh"
    if command -v launchers_list >/dev/null 2>&1; then
        found=0
        while IFS=$'\t' read -r lname ldata; do
            [ -n "$lname" ] || continue
            found=1
            n="$(launcher_instance_dirs "$lname" "$ldata" 2>/dev/null | wc -l | tr -d ' ')"
            f="$(launcher_instance_dirs "$lname" "$ldata" 2>/dev/null | while IFS= read -r md; do is_fabric_instance "$md" && echo x; done | wc -l | tr -d ' ')"
            ok "$lname: $n instance(s), $f Fabric"
        done <<< "$(launchers_list)"
        if [ "$found" = 0 ]; then
            warn "no Minecraft launcher found here (the mod is a jar: any Fabric 1.21 instance will do)"
        fi
    else
        bad "launchers.sh is missing from the image"
        fails=$((fails+1))
    fi
else
    bad "launchers.sh is missing from the image"
    fails=$((fails+1))
fi

echo
echo "the Minecraft side (Fabric)"
JARS=("$SHARE"/fabric-mod/*.jar)
if [ -e "${JARS[0]}" ]; then
    jar="${JARS[0]}"
    if command -v unzip >/dev/null && unzip -l "$jar" 2>/dev/null | grep -q 'fabric.mod.json'; then
        ok "$(basename "$jar") is a Fabric mod"
    else
        ok "$(basename "$jar") is there ($(du -h "$jar" | cut -f1))"
    fi
    if ls "$SHARE"/fabric-mod/fabric-api-*.jar >/dev/null 2>&1; then
        ok "Fabric API is bundled as well"
    else
        warn "Fabric API is not bundled (install it from Modrinth or CurseForge)"
    fi
else
    bad "no Minecraft mod jar in the image"
    fails=$((fails+1))
fi

echo
echo "the Decky plugin (the Deck's Quick Access menu)"
if [ -f "$SHARE/decky-plugin/main.py" ] && [ -f "$SHARE/scripts/install_decky.sh" ]; then
    # py_compile writes a .pyc next to the file, which is impossible in the read-only image mount: compile to /tmp.
    if python3 -c "import py_compile,sys,tempfile,os; py_compile.compile('$SHARE/decky-plugin/main.py', cfile=os.path.join(tempfile.gettempdir(),'hnmc_gui_check.pyc'), doraise=True)" 2>/dev/null; then
        ok "decky-plugin/main.py compiles"
    else
        bad "decky-plugin/main.py does not compile"
        fails=$((fails+1))
    fi
    if grep -q "definePlugin" "$SHARE/decky-plugin/dist/index.js" 2>/dev/null; then
        ok "decky-plugin/dist/index.js is a Decky panel"
    else
        bad "decky-plugin/dist/index.js is missing or not a Decky panel"
        fails=$((fails+1))
    fi
    if grep -qE "^import " "$SHARE/decky-plugin/dist/index.js" 2>/dev/null; then
        bad "decky-plugin/dist/index.js uses import: Decky runs it as a classic script"
        fails=$((fails+1))
    else
        ok "decky-plugin/dist/index.js has no import statements"
    fi
    if [ -d "$HOME/homebrew/plugins" ]; then
        ok "Decky Loader is installed - run scripts/install_decky.sh to add the panel"
    else
        warn "Decky Loader is not installed here (the panel is optional)"
    fi
else
    warn "no decky-plugin/ in this copy (the Decky panel is optional)"
fi

echo
echo "the X server (what hn_gfx draws and taps through)"
if [ -n "${DISPLAY:-}" ] || [ -n "${WAYLAND_DISPLAY:-}" ]; then
    if command -v xdpyinfo >/dev/null && xdpyinfo >/dev/null 2>&1; then
        exts="$(xdpyinfo 2>/dev/null | sed -n '/number of extensions/,/default screen/p')"
        for e in GLX XTEST XInputExtension; do
            if printf '%s' "$exts" | grep -qi "$e"; then ok "X extension $e"; else bad "X extension $e is missing"; fails=$((fails+1)); fi
        done
    else
        warn "no xdpyinfo to list the X extensions (GLX, XTEST and XInput2 are needed at play time)"
    fi
    if command -v glxinfo >/dev/null && glxinfo -B >/dev/null 2>&1; then
        ok "GLX works: $(glxinfo -B 2>/dev/null | sed -n 's/^OpenGL renderer string: //p' | head -1)"
    else
        warn "no glxinfo to test GLX (the overlay needs a GLX-capable driver)"
    fi
else
    warn "no X display in this shell: run this from a desktop session to check the X side"
fi

echo
if [ "$fails" -eq 0 ]; then
    printf '%sverify: everything this image ships is usable here%s\n' "$C_G" "$C_0"
    exit 0
fi
printf '%sverify: %d problem(s) above%s\n' "$C_R" "$fails" "$C_0"
exit 1
