#!/usr/bin/env bash
# install_linux.sh - installs HelloCraft on this Linux machine, the way INSTALL-LINUX.md describes.
#
# It is safe to run again: every step checks what is already there and skips it.
#   ./scripts/install_linux.sh              install (asks before touching anything outside this repo)
#   ./scripts/install_linux.sh --dry-run    only say what it would do
#   ./scripts/install_linux.sh --uninstall  remove what it installed (mod folder, mod list line, libraries)
#
# What it does, in order:
#   1. finds Hello Neighbor through Steam's library folders, and Prism Launcher if it is installed
#   2. checks the build dependencies (C++ headers, X11, libXtst) and says the one pacman/apt line if something is missing
#   3. builds hn_gfx (hn_gfx.so + hn_preload.so) and the bridge (hn_bridge)
#   4. copies the UE4SS Lua mod (ue4ss-mods/HnLink) into the game and enables it in ue4ss/Mods/mods.txt
#   5. builds the Minecraft mod jar (fabric-mod) - only if a JDK is present
#   6. writes settings.ini next to this script, which start_mod.sh reads
#
# It never installs system packages itself: sudo is yours to run.
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
# shellcheck source=scripts/launchers.sh
. "$ROOT/scripts/launchers.sh" 2>/dev/null || true
DRY=0
UNINSTALL=0
for a in "$@"; do
    case "$a" in
        --dry-run) DRY=1 ;;
        --uninstall) UNINSTALL=1 ;;
        -h|--help) sed -n '2,22p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) printf 'unknown option: %s (see --help)\n' "$a" >&2; exit 2 ;;
    esac
done

C_B=$'\033[1;36m'; C_G=$'\033[1;32m'; C_Y=$'\033[1;33m'; C_R=$'\033[1;31m'; C_0=$'\033[0m'
step() { printf '\n%s==>%s %s\n' "$C_B" "$C_0" "$*"; }
ok()   { printf '    %s✓%s %s\n' "$C_G" "$C_0" "$*"; }
warn() { printf '    %s!%s %s\n' "$C_Y" "$C_0" "$*"; }
bad()  { printf '    %s✗%s %s\n' "$C_R" "$C_0" "$*"; }
run()  { if [ "$DRY" = 1 ]; then printf '    would run: %s\n' "$*"; else "$@"; fi; }
# Where the settings go: next to the scripts when that folder can be written (a checkout), otherwise in the user's
# config folder - inside the AppImage the script's own folder is a read-only mount.
SETTINGS="$ROOT/settings.ini"
if [ ! -w "$ROOT" ] && [ ! -e "$ROOT/settings.ini" ]; then
    SETTINGS="${XDG_CONFIG_HOME:-$HOME/.config}/hellocraft/settings.ini"
fi
# Both places are looked at when reading: a settings.ini next to the scripts wins.
settings_path() {
    if [ -f "$ROOT/settings.ini" ]; then printf '%s\n' "$ROOT/settings.ini"
    elif [ -f "${XDG_CONFIG_HOME:-$HOME/.config}/hellocraft/settings.ini" ]; then
        printf '%s\n' "${XDG_CONFIG_HOME:-$HOME/.config}/hellocraft/settings.ini"
    fi
}

# ---------------------------------------------------------------- 1. find the game
find_hn() {
    local libs=() home="$HOME" steam
    for steam in "$home/.steam/steam" "$home/.local/share/Steam" "$home/.var/app/com.valvesoftware.Steam/data/Steam"; do
        [ -d "$steam/steamapps" ] && libs+=("$steam")
    done
    local vdf
    for vdf in "${libs[@]}"; do
        [ -f "$vdf/steamapps/libraryfolders.vdf" ] || continue
        while IFS= read -r p; do
            p="${p//\\\\//}"
            [ -d "$p/steamapps" ] && libs+=("$p")
        done < <(sed -n 's/.*"path"[[:space:]]*"\([^"]*\)".*/\1/p' "$vdf/steamapps/libraryfolders.vdf")
    done
    local l
    for l in "${libs[@]}"; do
        local d="$l/steamapps/common/Hello Neighbor"
        # The game folder itself is what gets printed: the Lua mod, hn_camera.txt and the logs all live in the working
        # folder the game is started in (that is where start_mod.sh cd's to), not inside Binaries/.
        [ -d "$d/HelloNeighbor/Binaries/Linux" ] && { printf '%s\n' "$d"; return 0; }
        [ -d "$d/HelloNeighbor/Binaries/Win64" ] && { printf '%s\n' "$d"; return 0; }
    done
    return 1
}

find_prism() {
    command -v prismlauncher 2>/dev/null && return 0
    for p in "$HOME/.local/bin/prismlauncher" /usr/bin/prismlauncher /usr/local/bin/prismlauncher \
             "$HOME/.var/app/org.prismlauncher.PrismLauncher/data/PrismLauncher/prismlauncher"; do
        [ -x "$p" ] && { printf '%s\n' "$p"; return 0; }
    done
    return 1
}

prism_data() {
    local d
    for d in "$HOME/.var/app/org.prismlauncher.PrismLauncher/data/PrismLauncher" "$HOME/.local/share/PrismLauncher" \
             "$HOME/.config/PrismLauncher"; do
        [ -d "$d" ] && { printf '%s\n' "$d"; return 0; }
    done
    return 1
}

if [ "$UNINSTALL" = 1 ]; then
    step "uninstalling"
    HN_DIR="$(find_hn || true)"
    [ -n "${HN_DIR:-}" ] && [ -d "$HN_DIR" ] || HN_DIR="$ROOT"
    BIN="$HN_DIR"
    MODDIR="$BIN/ue4ss/Mods/HnLink"
    if [ -d "$MODDIR" ]; then run rm -rf "$MODDIR"; ok "removed $MODDIR"; else warn "no $MODDIR"; fi
    for f in "$BIN/ue4ss/Mods/mods.txt" "$BIN/mods.txt"; do
        if [ -f "$f" ] && grep -qi '^\s*HnLink' "$f"; then
            if [ "$DRY" = 1 ]; then printf '    would disable HnLink in %s\n' "$f"
            else grep -vi '^\s*HnLink' "$f" > "$f.tmp" && mv "$f.tmp" "$f"; ok "disabled HnLink in $f"; fi
        fi
    done
    for f in "$BIN/hn_camera.txt" "$BIN/hn_camera_pose.txt" "$BIN/hn_keys.txt" "$BIN/hn_testcube.txt" "$BIN/hn_world_status.txt"; do
        [ -f "$f" ] && { run rm -f "$f"; ok "removed $(basename "$f")"; }
    done
    for f in "$BIN/hn_gfx.log" "$BIN/hn_gfx_preload.log" "$BIN/hn_gfx.disable"; do
        [ -f "$f" ] && { run rm -f "$f"; ok "removed $(basename "$f")"; }
    done
    SP="$(settings_path)"
    [ -n "$SP" ] && { run rm -f "$SP"; ok "removed $(basename "$SP")"; }
    warn "the built libraries stay in $ROOT/native/hn_gfx/build (delete them yourself if you want)"
    exit 0
fi

step "1/6 finding the games"
HN_BIN=""
if HN_BIN="$(find_hn)"; then
    ok "Hello Neighbor: $HN_BIN"
else
    bad "Hello Neighbor not found in any Steam library"
    printf '    Install it from Steam, or pass the folder when you start the mod: scripts/start_mod.sh <folder>\n'
    HN_BIN=""
fi
PRISM="$(find_prism || true)"
PDATA="$(prism_data || true)"
# Every launcher found (Prism, MultiMC, ATLauncher, GDLauncher, Modrinth, CurseForge, HMCL, the vanilla one): the mod
# goes into all of their instances at the end. A launcher with no instances is listed but nothing is written into it.
LAUNCHERS="$(launchers_list 2>/dev/null || true)"
if [ -n "$LAUNCHERS" ]; then
    while IFS=$'\t' read -r lname ldata; do
        [ -n "$lname" ] || continue
        n="$(launcher_instance_dirs "$lname" "$ldata" 2>/dev/null | wc -l | tr -d ' ')"
        f="$(launcher_instance_dirs "$lname" "$ldata" 2>/dev/null | while IFS= read -r md; do is_fabric_instance "$md" && echo x; done | wc -l | tr -d ' ')"
        ok "$lname: $ldata ($n instance(s), $f Fabric)"
    done <<< "$LAUNCHERS"
else
    warn "no Minecraft launcher found (Prism, MultiMC, ATLauncher, GDLauncher, Modrinth, CurseForge, HMCL or the vanilla one)"
    warn "the Minecraft side is one jar: drop fabric-mod/build/release-mods/hnmc-1.0.0.jar into any Fabric 1.21 instance"
fi

# Hello Neighbor is a Windows-only game (its Steam listing has no Linux build), so the normal case is Proton.
if [ -n "$HN_BIN" ] && [ -d "$HN_BIN/HelloNeighbor/Binaries/Win64" ] && [ ! -d "$HN_BIN/HelloNeighbor/Binaries/Linux" ]; then
    ok "Windows build found: it runs under Proton (Hello Neighbor has no Linux build), which is the normal case"
    MODE="proton"
elif [ -n "$HN_BIN" ] && [ -d "$HN_BIN/HelloNeighbor/Binaries/Linux" ]; then
    ok "native Linux build found"
    MODE="native"
else
    MODE=""
fi

# ---------------------------------------------------------------- 2. dependencies
step "2/6 checking build dependencies"
MISSING=()
echo '#include <cstdio>' | g++ -x c++ -fsyntax-only - >/dev/null 2>&1 || MISSING+=("c++ stdlib headers")
echo '#include <X11/Xlib.h>' | gcc -x c -fsyntax-only - >/dev/null 2>&1 || MISSING+=("X11 headers (X11/Xlib.h)")
echo '#include <X11/extensions/XTest.h>' | gcc -x c -fsyntax-only - >/dev/null 2>&1 || MISSING+=("libXtst headers (X11/extensions/XTest.h)")
[ -f /usr/include/GL/glx.h ] || MISSING+=("GL/GLX headers (GL/glx.h)")
if [ ${#MISSING[@]} -eq 0 ]; then
    ok "everything the build needs is present"
else
    bad "missing: ${MISSING[*]}"
    if command -v pacman >/dev/null; then
        printf '    run:  %ssudo pacman -S --needed base-devel glibc mesa libglvnd libx11 libxtst%s\n' "$C_Y" "$C_0"
    elif command -v apt >/dev/null; then
        printf '    run:  %ssudo apt install build-essential libgl1-mesa-dev libglvnd-dev libx11-dev libxtst-dev%s\n' "$C_Y" "$C_0"
    elif command -v dnf >/dev/null; then
        printf '    run:  %ssudo dnf install gcc-c++ mesa-libGL-devel libX11-devel libXtst-devel%s\n' "$C_Y" "$C_0"
    fi
    printf '    then run this script again. (The game, the mod files and the rest do not need these; only the build does.)\n'
    BUILD=0
fi
BUILD=${BUILD:-1}

# ---------------------------------------------------------------- 3. build
step "3/6 building hn_gfx and the bridge"
if [ "$BUILD" = 1 ]; then
    if [ "$DRY" = 1 ]; then
        printf '    would run: native/hn_gfx/build_linux.sh\n    would run: protocol/build_bridge.sh\n'
    else
        if "$ROOT/native/hn_gfx/build_linux.sh"; then ok "hn_gfx.so + hn_preload.so"; else bad "hn_gfx did not build (see above)"; fi
        if "$ROOT/protocol/build_bridge.sh"; then ok "protocol/build/hn_bridge"; else bad "hn_bridge did not build (see above)"; fi
    fi
else
    warn "skipped: the build tools are missing"
fi

# ---------------------------------------------------------------- 4. the Lua mod
step "4/6 installing the UE4SS Lua mod into Hello Neighbor"
MODS_TXT=""
if [ -n "$HN_BIN" ] && [ -d "$HN_BIN" ]; then
    MODS_DIR="$HN_BIN/ue4ss/Mods"
    if [ ! -d "$MODS_DIR" ]; then
        warn "UE4SS is not installed yet (no $MODS_DIR)"
        if [ "${MODE:-}" = "proton" ]; then
            warn "under Proton use UE4SS's Windows release (the same dwmapi.dll as on a Windows PC), put into"
            warn "  $HN_BIN/HelloNeighbor/Binaries/Win64  - then run this script again to add HnLink"
        else
            warn "install UE4SS's Linux build into $HN_BIN first: https://github.com/UE4SS-RE/RE-UE4SS/releases"
        fi
        warn "then run this script again to put the mod in"
    else
        run mkdir -p "$MODS_DIR/HnLink"
        for f in "$ROOT/ue4ss-mods/HnLink"/*; do
            [ -e "$f" ] || continue
            run cp -r "$f" "$MODS_DIR/HnLink/"
        done
        ok "copied HnLink into $MODS_DIR/HnLink"
        for cand in "$MODS_DIR/mods.txt" "$HN_BIN/mods.txt" "$HN_BIN/ue4ss/Mods/mods.txt"; do
            [ -f "$cand" ] && { MODS_TXT="$cand"; break; }
        done
        if [ -z "$MODS_TXT" ]; then
            MODS_TXT="$MODS_DIR/mods.txt"
            [ "$DRY" = 1 ] || printf 'HnLink : 1\n' > "$MODS_TXT"
            ok "created $MODS_TXT with HnLink enabled"
        elif grep -qi '^\s*HnLink' "$MODS_TXT"; then
            ok "HnLink already listed in $MODS_TXT"
        else
            if [ "$DRY" = 1 ]; then printf '    would add "HnLink : 1" to %s\n' "$MODS_TXT"
            else printf 'HnLink : 1\n' >> "$MODS_TXT"; ok "enabled HnLink in $MODS_TXT"; fi
        fi
    fi
else
    warn "skipped: no game folder"
fi

# ---------------------------------------------------------------- 5. the Minecraft mod
step "5/6 the Minecraft mod (Fabric)"
JAR="$ROOT/fabric-mod/build/libs"
RELEASE="$ROOT/fabric-mod/build/release-mods"
# The image ships the built jar; a checkout builds it. Only build when there is nothing to use yet.
SHIPPED=""
# the image keeps them in fabric-mod/ (a checkout builds into fabric-mod/build/release-mods)
for c in "$ROOT"/fabric-mod/hnmc-*.jar "$RELEASE"/hnmc-*.jar "$JAR"/hnmc-*.jar; do
    [ -f "$c" ] && { SHIPPED="$c"; break; }
done
if [ -n "$SHIPPED" ]; then
    ok "using the jar that came with this image: $(basename "$SHIPPED")"
elif [ -d "$ROOT/fabric-mod" ]; then
    if [ -x "$ROOT/fabric-mod/gradlew" ] && command -v java >/dev/null; then
        if [ "$DRY" = 1 ]; then
            printf '    would run: (cd fabric-mod && ./gradlew build)\n'
        else
            ( cd "$ROOT/fabric-mod" && ./gradlew --console=plain -q build ) && ok "jar in $JAR" || bad "the Minecraft mod did not build (see above)"
        fi
    else
        warn "no Java (or no gradlew): build the Minecraft mod where you play, or install a JDK 21 and run: (cd fabric-mod && ./gradlew build)"
    fi
else
    warn "no fabric-mod folder in $ROOT"
fi
# Put the jar (and Fabric API, when the image ships it) into every launcher instance found. Nothing is deleted, and
# a launcher with no instance mods folder is left alone.
RELEASE="$ROOT/fabric-mod/build/release-mods"
MOD_JAR=""
for c in "$ROOT"/fabric-mod/hnmc-*.jar "$RELEASE"/hnmc-*.jar "$JAR"/hnmc-*.jar; do [ -f "$c" ] && { MOD_JAR="$c"; break; }; done
API_JAR=""
for c in "$ROOT"/fabric-mod/fabric-api-*.jar "$RELEASE"/fabric-api-*.jar; do [ -f "$c" ] && { API_JAR="$c"; break; }; done
if [ -n "$MOD_JAR" ]; then
    step "5b/6 putting the Minecraft mod into the launchers"
    if [ "$DRY" = 1 ]; then
        launchers_install "$MOD_JAR" "$API_JAR" --dry-run
    else
        before="$(launchers_fabric_dirs 2>/dev/null | wc -l | tr -d ' ')"
        launchers_install "$MOD_JAR" "$API_JAR"
        after="$(launchers_fabric_dirs 2>/dev/null | wc -l | tr -d ' ')"
        if [ "$before" -gt 0 ]; then
            ok "copied $(basename "$MOD_JAR")${API_JAR:+ and $(basename "$API_JAR")} into $after Fabric instance(s)"
        else
            warn "no Fabric instance found in any launcher yet: make one (Fabric 1.21) once, then run this again"
        fi
    fi
else
    warn "no Minecraft mod jar built yet: the Minecraft side was skipped"
fi

# ---------------------------------------------------------------- 6. settings
step "6/6 saving what this script found"
if [ "$DRY" = 1 ]; then
    printf '    would write %s (hn_dir, prism_data)\n' "$SETTINGS"
else
    mkdir -p "$(dirname "$SETTINGS")" 2>/dev/null || true
    {
        printf '# written by scripts/install_linux.sh - read by scripts/start_mod.sh\n'
        [ -n "$HN_BIN" ] && printf 'hn_dir=%s\n' "$HN_BIN"
        [ -n "${MODE:-}" ] && printf 'mode=%s\n' "$MODE"
        [ -n "$PDATA" ] && printf 'prism_data=%s\n' "$PDATA"
    } > "$SETTINGS" 2>/dev/null && ok "wrote $SETTINGS" || warn "could not write $SETTINGS (the mod still works: pass the game folder to start_proton.sh)"
fi

step "done"
if [ "${MODE:-}" = "proton" ]; then
    printf '    start everything with:  %sscripts/start_proton.sh%s   (Hello Neighbor under Proton)\n' "$C_G" "$C_0"
else
    printf '    start everything with:  %sscripts/start_mod.sh%s\n' "$C_G" "$C_0"
fi
printf '    logs:                   <game>/hn_gfx.log and <game>/hn_gfx_preload.log\n'
printf '    install guide:          %s/INSTALL-LINUX.md\n' "$ROOT"
