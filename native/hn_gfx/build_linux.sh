#!/usr/bin/env bash
# build_linux.sh - builds the Linux hn_gfx into native/hn_gfx/build/ (or the folder given as the first argument):
#   build/hn_gfx.so       the plugin (overlay, input, world layer)
#   build/hn_preload.so   the small library LD_PRELOAD loads into the game, which hands hn_gfx its GLX calls
#
# Needs a C++20 compiler and these development headers (on SteamOS / Arch):
#   sudo pacman -S base-devel glibc mesa libglvnd libx11 libxtst
# (base-devel/glibc bring /usr/include/features.h and the x86_64-linux-gnu headers; mesa and libglvnd bring GL/glx.h;
#  libx11 and libxtst bring X11/Xlib.h and X11/extensions/XTest.h.)
set -euo pipefail
cd "$(dirname "$0")"
CXX=${CXX:-g++}
CC=${CC:-gcc}
B=${1:-build}
mkdir -p "$B"

# A quick check with a clear message instead of a wall of compiler errors.
if ! echo '#include <cstdio>' | "$CXX" -x c++ -fsyntax-only - >/dev/null 2>&1; then
    echo "error: the C++ standard headers are missing (/usr/include/features.h)." >&2
    echo "       On SteamOS/Arch run:  sudo pacman -S base-devel glibc" >&2
    exit 1
fi
if ! echo '#include <X11/Xlib.h>' | "$CC" -x c -fsyntax-only - >/dev/null 2>&1; then
    echo "error: the X11 headers are missing (X11/Xlib.h)." >&2
    echo "       On SteamOS/Arch run:  sudo pacman -S libx11 libxtst mesa libglvnd" >&2
    exit 1
fi

CXXFLAGS=(-std=c++20 -O2 -Wall -Wextra -Wno-unused-parameter -fPIC -fvisibility=hidden)
LDLIBS=(-lGL -lX11 -lXtst -ldl)

echo "building $B/hn_gfx.so"
"$CXX" "${CXXFLAGS[@]}" -shared \
    hn_gfx_linux.cpp hn_input_linux.cpp hn_world_gl.cpp hn_taps_linux.cpp \
    -o "$B/hn_gfx.so" "${LDLIBS[@]}"

echo "building $B/hn_preload.so"
"$CC" -O2 -Wall -Wextra -fPIC -fvisibility=hidden -shared \
    hn_preload.c -o "$B/hn_preload.so" -lGL -lX11 -ldl

echo "built $B/hn_gfx.so and $B/hn_preload.so"
