#!/usr/bin/env bash
# build_appimage.sh - packs HelloCraft into one file you can double-click: HelloCraft-<version>-x86_64.AppImage
#
#   packaging/build_appimage.sh                build (downloads what it needs into packaging/.cache)
#   packaging/build_appimage.sh --no-download  never download: use what is already in packaging/.cache
#   packaging/build_appimage.sh --out DIR      write the .AppImage into DIR (default: dist/)
#
# What goes in the image:
#   usr/share/hellocraft/lib/           hn_gfx.so, hn_preload.so (built here), hn_bridge (built here)
#   usr/share/hellocraft/scripts/       install_linux.sh, start_proton.sh, start_mod.sh, verify_appimage.sh, doctor.sh
#   usr/share/hellocraft/native, protocol, ue4ss-mods   the sources, so the libraries can be rebuilt on a machine that
#                                       has its own development headers (install_linux.sh does that)
#   usr/share/hellocraft/fabric-mod/    the Minecraft mod jar and Fabric API, when they could be built here
#   usr/share/hellocraft/INSTALL-LINUX.md, README.md, VERSION
#
# Two things make this buildable on a plain SteamOS image, which has no development headers and no sudo:
#   * the C/C++ pieces are compiled against the Steam runtime SDK's sysroot, which this script downloads once
#     (~1.2 GB, unpacked) into packaging/.cache/sysroot;
#   * the Minecraft mod needs a JDK (java/gradlew); without one the jar is left out and the installer says where to
#     get it.
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

OUT_DIR="$ROOT/dist"
DOWNLOAD=1
for a in "$@"; do
    case "$a" in
        --no-download) DOWNLOAD=0 ;;
        --out) shift; OUT_DIR="${1:-$OUT_DIR}" ;;
        -h|--help) sed -n '2,22p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) printf 'unknown option: %s (see --help)\n' "$a" >&2; exit 2 ;;
    esac
done

C_B=$'\033[1;36m'; C_G=$'\033[1;32m'; C_Y=$'\033[1;33m'; C_R=$'\033[1;31m'; C_0=$'\033[0m'
step() { printf '\n%s==>%s %s\n' "$C_B" "$C_0" "$*"; }
ok()   { printf '    %s✓%s %s\n' "$C_G" "$C_0" "$*"; }
warn() { printf '    %s!%s %s\n' "$C_Y" "$C_0" "$*"; }
die()  { printf '    %s✗%s %s\n' "$C_R" "$C_0" "$*" >&2; exit 1; }

VERSION="$(sed -n 's/^version=//p' fabric-mod/gradle.properties 2>/dev/null | head -1)"
VERSION="${HNCRAFT_VERSION:-${VERSION:-1.0.0}}"
CACHE="$ROOT/packaging/.cache"
APP="$CACHE/AppDir"
mkdir -p "$CACHE" "$OUT_DIR"

SYSROOT_URL="https://repo.steampowered.com/steamrt3/images/latest-public-beta/com.valvesoftware.SteamRuntime.Sdk-amd64%2Ci386-sniper-sysroot.tar.gz"
APPIMAGETOOL_URL="https://github.com/AppImage/appimagetool/releases/download/continuous/appimagetool-x86_64.AppImage"

# ---------------------------------------------------------------- 1. the sysroot
step "1/7 the Steam runtime sysroot (the compiler and headers this image is built with)"
SYSROOT="${SDK_SYSROOT:-$CACHE/sysroot}"
if [ -x "$SYSROOT/usr/bin/g++" ] && [ -f "$SYSROOT/usr/include/features.h" ]; then
    ok "already unpacked: $SYSROOT"
elif [ "$DOWNLOAD" = 0 ]; then
    die "no sysroot in $SYSROOT and downloads are off (--no-download); set SDK_SYSROOT to one"
else
    if [ ! -f "$CACHE/sysroot.tar.gz" ]; then
        echo "    downloading the SDK sysroot (~1.2 GB, once)"
        curl -fL -C - --progress-bar -o "$CACHE/sysroot.tar.gz" "$SYSROOT_URL" || die "download failed"
    fi
    ok "downloaded $CACHE/sysroot.tar.gz"
    echo "    unpacking (takes a few minutes)"
    rm -rf "$SYSROOT" && mkdir -p "$SYSROOT"
    tar -xzf "$CACHE/sysroot.tar.gz" -C "$SYSROOT" --strip-components=1 || die "cannot unpack the sysroot"
    ok "unpacked to $SYSROOT"
fi
# The sysroot's dynamic loader is a dangling link until it is pointed at the real one; without this nothing links.
if [ ! -e "$SYSROOT/lib64/ld-linux-x86-64.so.2" ]; then
    mkdir -p "$SYSROOT/lib64"
    ln -sf ../lib/x86_64-linux-gnu/ld-2.31.so "$SYSROOT/lib64/ld-linux-x86-64.so.2" 2>/dev/null || true
fi
# gcc writes its temporaries into $TMPDIR: keep them next to the cache (the build can be big).
export TMPDIR="${TMPDIR:-$CACHE/tmp}"
mkdir -p "$TMPDIR"

# ---------------------------------------------------------------- 2. the native libraries
step "2/7 hn_gfx, the preload shim and the bridge"
BUILD="$CACHE/build"
rm -rf "$BUILD" && mkdir -p "$BUILD"
SDK_SYSROOT="$SYSROOT" ./native/hn_gfx/build_linux.sh "$BUILD" >"$CACHE/build_hn_gfx.log" 2>&1 \
    || { tail -20 "$CACHE/build_hn_gfx.log"; die "hn_gfx did not build (full log: $CACHE/build_hn_gfx.log)"; }
ok "hn_gfx.so + hn_preload.so"
SDK_SYSROOT="$SYSROOT" ./protocol/build_bridge.sh "$BUILD" >"$CACHE/build_bridge.log" 2>&1 \
    || { tail -20 "$CACHE/build_bridge.log"; die "hn_bridge did not build (full log: $CACHE/build_bridge.log)"; }
ok "hn_bridge"

# ---------------------------------------------------------------- 3. the Minecraft mod
step "3/7 the Minecraft mod (Fabric)"
MODDIR="$CACHE/mods"
rm -rf "$MODDIR" && mkdir -p "$MODDIR"
if command -v java >/dev/null 2>&1 && [ -x fabric-mod/gradlew ]; then
    if ( cd fabric-mod && ./gradlew --console=plain -q releaseMods ) >"$CACHE/build_fabric.log" 2>&1; then
        cp fabric-mod/build/release-mods/*.jar "$MODDIR"/ 2>/dev/null
        ok "built: $(cd "$MODDIR" && ls -1 | tr '\n' ' ')"
    else
        warn "the Minecraft mod did not build (log: $CACHE/build_fabric.log) - the image ships without it"
    fi
else
    warn "no Java here: the image ships without the Minecraft mod jar (install a JDK and run this again)"
fi

# ---------------------------------------------------------------- 3b. the Decky plugin
step "3b/7 the Decky plugin (the Deck's Quick Access menu)"
if [ -d decky-plugin ]; then
    ok "decky-plugin/: plugin.json, main.py, dist/index.js (the panel)"
else
    warn "decky-plugin/ is missing from this checkout"
fi

# ---------------------------------------------------------------- 4. the image's tree
step "4/7 laying out the image"
rm -rf "$APP"
SHARE="$APP/usr/share/hellocraft"
mkdir -p "$SHARE/lib" "$SHARE/scripts" "$APP/usr/bin" \
         "$APP/usr/share/applications" "$APP/usr/share/icons/hicolor/512x512/apps"

cp "$BUILD/hn_gfx.so" "$BUILD/hn_preload.so" "$BUILD/hn_bridge" "$SHARE/lib/"
cp scripts/*.sh "$SHARE/scripts/"
cp packaging/install_decky.sh "$SHARE/scripts/install_decky.sh"
cp -r native protocol ue4ss-mods "$SHARE/"
rm -rf "$SHARE/native/hn_gfx/build" "$SHARE/protocol/build"   # sources only, no build output of this machine
cp INSTALL-LINUX.md README.md LINUX-PORT-STATUS.md LICENSE "$SHARE/" 2>/dev/null
[ -d docs ] && cp -r docs "$SHARE/"
printf '%s\n' "$VERSION" > "$SHARE/VERSION"
mkdir -p "$SHARE/fabric-mod"
[ -n "$(ls -A "$MODDIR" 2>/dev/null)" ] && cp "$MODDIR"/*.jar "$SHARE/fabric-mod/"
cp fabric-mod/gradle.properties fabric-mod/build.gradle fabric-mod/settings.gradle "$SHARE/fabric-mod/" 2>/dev/null
cp -r fabric-mod/src "$SHARE/fabric-mod/" 2>/dev/null

# packaging/appimage: AppRun, the window, the .desktop file and the icon
cp packaging/appimage/AppRun "$APP/AppRun"
cp packaging/appimage/gui.py "$SHARE/gui.py"
# the Decky plugin: the same payload, plus the panel and the backend that runs these scripts
cp -r decky-plugin "$SHARE/decky-plugin"
rm -rf "$SHARE/decky-plugin/__pycache__"
cp decky-plugin/src.js "$SHARE/decky-plugin/dist/index.js"
cp packaging/appimage/hellocraft.desktop "$APP/usr/share/applications/"
cp packaging/appimage/hellocraft.png "$APP/usr/share/icons/hicolor/512x512/apps/"
cp packaging/appimage/hellocraft.png "$APP/hellocraft.png"
ln -sf "usr/share/applications/hellocraft.desktop" "$APP/hellocraft.desktop"
ln -sf "usr/share/icons/hicolor/512x512/apps/hellocraft.png" "$APP/.DirIcon"
printf '%s\n' '#!/usr/bin/env bash' '# From a terminal: hellocraft (window) | install | play | verify | doctor | uninstall' 'exec "${APPDIR:-/proc/self/exe}" "$@"' > "$APP/usr/bin/hellocraft"
chmod +x "$APP/AppRun" "$APP/usr/bin/hellocraft" "$SHARE/gui.py"
chmod +x "$SHARE/scripts/"*.sh "$SHARE/lib/hn_bridge" "$SHARE/native/hn_gfx/build_linux.sh" "$SHARE/protocol/build_bridge.sh" 2>/dev/null
find "$APP" -name '*.sh' -exec chmod +x {} +
ok "image tree in $APP"

# The Python that the Lua mod's socket bridge calls: check it is named python3 on this system.
command -v python3 >/dev/null || warn "no python3 on this machine: the Lua mod needs it at play time"

# ---------------------------------------------------------------- 5. appimagetool
step "5/7 appimagetool"
TOOL="${APPIMAGETOOL:-$(command -v appimagetool || true)}"
if [ -z "$TOOL" ] || [ ! -x "$TOOL" ]; then
    TOOL="$CACHE/appimagetool"
    if [ -x "$TOOL" ] && "$TOOL" --version >/dev/null 2>&1; then
        ok "already downloaded: $TOOL"
    elif [ "$DOWNLOAD" = 0 ]; then
        die "no appimagetool and downloads are off (--no-download); set APPIMAGETOOL=/path/to/appimagetool"
    else
        echo "    downloading appimagetool"
        curl -fL --progress-bar -o "$TOOL.part" "$APPIMAGETOOL_URL" || die "download failed"
        mv "$TOOL.part" "$TOOL" && chmod +x "$TOOL"
        ok "downloaded $TOOL"
    fi
else
    ok "using $TOOL"
fi
# An AppImage needs FUSE to run from itself; unpacked, it runs anywhere.
if ! "$TOOL" --version >/dev/null 2>&1; then
    EXTRACTED="$CACHE/appimagetool-extracted"
    if [ ! -x "$EXTRACTED/AppRun" ]; then
        ( cd "$CACHE" && rm -rf squashfs-root && "$TOOL" --appimage-extract >/dev/null 2>&1 && mv squashfs-root "$EXTRACTED" ) \
            || die "cannot run or unpack appimagetool"
    fi
    TOOL="$EXTRACTED/AppRun"
    ok "using the unpacked appimagetool (no FUSE here)"
fi

# ---------------------------------------------------------------- 6. the AppImage
step "6/7 packing"
NAME="HelloCraft-$VERSION-x86_64.AppImage"
export ARCH=x86_64
export VERSION
( cd "$CACHE" && "$TOOL" --no-appstream "$APP" "$OUT_DIR/$NAME" ) || die "appimagetool failed"
chmod +x "$OUT_DIR/$NAME"
ok "$OUT_DIR/$NAME ($(du -h "$OUT_DIR/$NAME" | cut -f1))"

# ---------------------------------------------------------------- 7. check it
step "7/7 checking the image"
if "$OUT_DIR/$NAME" version >/dev/null 2>&1; then
    ok "runs: $("$OUT_DIR/$NAME" version)"
else
    # No FUSE on this machine (SteamOS often has none for the deck user): run it unpacked and say so.
    warn "the image cannot be run directly here (no FUSE); checking it unpacked instead"
    rm -rf "$CACHE/check" && mkdir -p "$CACHE/check"
    ( cd "$CACHE/check" && "$OUT_DIR/$NAME" --appimage-extract >/dev/null 2>&1 ) || die "cannot unpack the image"
    APPDIR="$CACHE/check/squashfs-root" "$CACHE/check/squashfs-root/AppRun" version >/dev/null 2>&1 \
        && ok "runs unpacked: $("$CACHE/check/squashfs-root/AppRun" version)" \
        || die "the packed image does not run"
fi

step "done"
printf '    %s\n' "$OUT_DIR/$NAME"
printf '    install:  %s install\n' "$NAME"
printf '    play:     %s play\n' "$NAME"
printf '    check:    %s verify\n' "$NAME"
