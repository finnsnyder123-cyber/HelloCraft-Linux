// hn_input.h - routes Hello Neighbor's keyboard/mouse to the hidden Minecraft.
// Linux build: reads X11 events from the game's window (see hn_input_linux.cpp); the Windows build subclasses the
// window procedure (hn_input.cpp). Same interface, same routing rules.
#pragma once
#include <cstdint>

namespace hninput {

using LogFn = void (*)(const char* fmt, ...);

// Start watching the game window. overlayBase = the overlay mapping (input ring + mcFlags live there).
// On Linux the display and window come from the GL context that is current when this is called; nothing to pass.
bool install(uint8_t* overlayBase, LogFn log);

// The overlay mapping this module was installed with (nullptr before install); hn_taps_linux.cpp reads hostTaps from it.
uint8_t* overlayBase();

// Called by the drawing hook every frame.
void setMinecraftAlive(bool alive);        // false => every event passes straight to the game
void setViewport(int w, int h);            // back-buffer size: cursor range
void pumpTaps();                           // Minecraft's hostTaps -> Hello Neighbor's own key/button presses

// For drawing the cursor while a Minecraft screen is open.
bool cursorVisible();
int cursorX();
int cursorY();

}  // namespace hninput
