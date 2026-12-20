#!/usr/bin/env bash
# build_linux.sh - builds the Linux hn_gfx into native/hn_gfx/build/ (or the folder given as the first argument):
#   build/hn_gfx.so       the plugin (overlay, input, world layer)
#   build/hn_preload.so   the small library LD_PRELOAD loads into the game, which hands hn_gfx its GLX calls
#
# Needs a C++20 compiler and these development headers (on SteamOS / Arch):
#   sudo pacman -S base-devel glibc mesa libglvnd libx11 libxtst
# (base-devel/glibc bring /usr/include/features.h and the x86_64-linux-gnu headers; mesa and libglvnd bring GL/glx.h;
#  libx11 and libxtst bring X11/Xlib.h and X11/extensions/XTest.h.)
#
# If the host cannot compile (a fresh SteamOS image has no headers) but the Steam runtime SDK is unpacked somewhere,
# point SDK_SYSROOT at it and the build uses that sysroot's compiler and libraries instead:
#   SDK_SYSROOT=~/.local/share/hellocraft-sdk ./build_linux.sh
# packaging/build_appimage.sh fetches that sysroot and sets this up by itself.
set -euo pipefail
cd "$(dirname "$0")"
CXX=${CXX:-g++}
CC=${CC:-gcc}
B=${1:-build}
mkdir -p "$B"

if [ -n "${SDK_SYSROOT:-}" ]; then
    S="$SDK_SYSROOT"
    if [ -x "$S/usr/bin/g++" ]; then
        # $S/lib comes first on purpose: the SDK's libdl.so is a real library there (in usr/lib it is a link to
        # /lib, which points at the host's stub - a libdl with no dlopen in it - and the link would pick that).
        SYSFLAGS=(-isysroot "$S" -B/usr/bin -B"$S/usr/bin" -L"$S/lib/x86_64-linux-gnu" -L"$S/usr/lib/x86_64-linux-gnu"
                  -Wl,-rpath-link,"$S/lib/x86_64-linux-gnu" -Wl,-rpath-link,"$S/usr/lib/x86_64-linux-gnu" -Wl,--sysroot="$S")
        CXX="$S/usr/bin/g++ ${SYSFLAGS[*]}"
        CC="$S/usr/bin/gcc ${SYSFLAGS[*]}"
        echo "using the Steam runtime SDK in $S"
    else
        echo "SDK_SYSROOT=$S has no usr/bin/g++ - ignoring it" >&2
    fi
fi

# A quick check with a clear message instead of a wall of compiler errors.
if ! echo '#include <cstdio>' | $CXX -x c++ -fsyntax-only - >/dev/null 2>&1; then
    echo "error: the C++ standard headers are missing (/usr/include/features.h)." >&2
    echo "       On SteamOS/Arch run:  sudo pacman -S base-devel glibc" >&2
    exit 1
fi
if ! echo '#include <X11/Xlib.h>' | $CC -x c -fsyntax-only - >/dev/null 2>&1; then
    echo "error: the X11 headers are missing (X11/Xlib.h)." >&2
    echo "       On SteamOS/Arch run:  sudo pacman -S libx11 libxtst mesa libglvnd" >&2
    exit 1
fi

CXXFLAGS=(-std=c++20 -O2 -Wall -Wextra -Wno-unused-parameter -fPIC -fvisibility=hidden)
LDLIBS=(-lGL -lX11 -lXtst -lXi)
# libdl only exists up to glibc 2.33: from 2.34 on, dlopen and friends live in libc, and a modern libdl is an empty
# stub. Name the library file explicitly when the toolchain has one (the SDK does), so the NEEDED entry is real.
DLFLAGS=()
if [ -n "${SDK_SYSROOT:-}" ] && [ -e "$SDK_SYSROOT/lib/x86_64-linux-gnu/libdl.so.2" ]; then
    DLFLAGS=("$SDK_SYSROOT/lib/x86_64-linux-gnu/libdl.so.2")
elif ldconfig -p 2>/dev/null | grep -q 'libdl\.so\.2'; then
    DLFLAGS=(-ldl)
fi

echo "building $B/hn_gfx.so"
$CXX "${CXXFLAGS[@]}" -shared \
    hn_gfx_linux.cpp hn_input_linux.cpp hn_world_gl.cpp hn_taps_linux.cpp \
    -o "$B/hn_gfx.so" "${LDLIBS[@]}" "${DLFLAGS[@]}"

echo "building $B/hn_preload.so"
$CC -O2 -Wall -Wextra -fPIC -fvisibility=hidden -shared \
    hn_preload.c -o "$B/hn_preload.so" -lGL -lX11 "${DLFLAGS[@]}"

echo "built $B/hn_gfx.so and $B/hn_preload.so"
