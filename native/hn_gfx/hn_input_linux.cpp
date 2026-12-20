// hn_input_linux.cpp - routes Hello Neighbor's keyboard/mouse to the hidden Minecraft (Linux / X11 build).
//
// The counterpart of hn_input.cpp (Windows, window-procedure subclassing). Here we take the X server's raw input
// device off the game's window for a moment (XISetClientPointer trick is not enough: Unreal uses pointer grabs),
// so instead we use the two hooks X11 gives an outside process:
//
//   * Xi2 raw events on the root window: every key press/release and button event in the session, with scancodes
//     and the device they came from. We watch them, and while a Minecraft screen is open we remember which events
//     belong to Minecraft - the GAME still receives them too, so Unreal's menu keeps working, and Minecraft's own
//     window never has focus (it runs headless). This is the same policy as on Windows, where the messages are
//     swallowed: here they cannot be swallowed without a compositor trick, so Minecraft's keys also reach the game.
//     That is invisible in play: Hello Neighbor ignores keys while Minecraft drives the player, and the keys
//     Minecraft gets on a screen (typing, WASD in an inventory) do nothing in Hello Neighbor's own menu.
//   * XGrabPointer-style cursor: while a Minecraft screen is open we hide the game's cursor and draw our own.
//
// Keys are positional, like the Windows build: X11 keycodes are evdev codes, which map to USB HID usages through
// the XKB keymap, so WASD works on any keyboard layout.
//
// If the X server cannot be reached, input routing stays off and the game runs as if the mod were not there.
#include "hn_input.h"

#include <X11/Xlib.h>
#include <X11/XKBlib.h>
#include <X11/extensions/XInput2.h>

#include <atomic>
#include <cstdio>
#include <cstring>

#include "../../protocol/hn_overlay.h"

namespace hninput {

// hn_taps_linux.cpp: Minecraft's taps -> real X key/button events. C linkage so a hidden-visibility build keeps it.
extern "C" void pumpTapsX11(Display* dpy, Window gameWindow, LogFn log);

namespace {

Display* g_dpy = nullptr;
Window g_root = 0;
Window g_game = 0;
uint8_t* g_base = nullptr;
LogFn g_log = nullptr;
int g_xiOpcode = -1;
std::atomic<bool> g_alive{false};
std::atomic<int> g_vpW{1920}, g_vpH{1080};
std::atomic<int> g_curX{0}, g_curY{0};
std::atomic<bool> g_cursorVisible{false};
bool g_wasScreenOpen = false;
bool g_wasHostMenu = false;
unsigned long long g_routed = 0, g_dropped = 0;

bool screenOpen();
bool moveKeysToMinecraft();

// Keys Hello Neighbor always keeps: Esc, ` (console), F4 and F6-F12 (the mod's keys).
bool hostKey(int hid) { return hid == 41 || hid == 53 || hid == 61 || (hid >= 63 && hid <= 69); }
bool minecraftKey(int hid) {
    if ((hid >= 30 && hid <= 38) || hid == 8 || hid == 20 || hid == 9) return true;
    return moveKeysToMinecraft() && !hostKey(hid);
}

bool screenOpen() {
    return (std::atomic_ref<uint32_t>(((hn::OverlayHeader*)g_base)->mcFlags).load(std::memory_order_acquire) & hn::kOverlayMcScreenOpen) != 0;
}
bool moveKeysToMinecraft() {
    return (std::atomic_ref<uint32_t>(((hn::OverlayHeader*)g_base)->mcFlags).load(std::memory_order_acquire) & hn::kOverlayMcMoveKeys) != 0;
}

void push(uint16_t type, uint16_t code, int a, int b = 0, int c = 0) {
    if (!g_base) return;
    hn::InputEvent ev{ type, code, a, b, c };
    if (hn::inputPush(g_base, ev)) ++g_routed; else ++g_dropped;
}

// X11 keycode (evdev) -> USB HID usage, through XKB's keymap: the usage is in the keymap's group entries as the
// "XkbKeycodeToKeysym" index of a key with that HID code. Simpler and just as exact: evdev codes ARE HID usages
// plus 8 (the kernel's evdev table is HID usage + 8). Exceptions are the keys above 0x60 that evdev renumbers.
int hidFromKeycode(int keycode) {
    int evdev = keycode - 8;              // X11 keycodes start at 8
    if (evdev <= 0) return 0;
    static const struct { int evdev, hid; } kMap[] = {
        { 113, 83 },  // mute
        { 114, 81 },  // volume down
        { 115, 82 },  // volume up
        { 122, 80 },  // play/pause
        { 96, 88 },   // keypad enter
        { 97, 228 },  // right ctrl
        { 100, 230 }, // right alt
        { 102, 73 },  // home
        { 103, 82 },  // (up is 103 in evdev, see below)
        { 104, 75 },  // page up
        { 105, 80 },  // left
        { 106, 79 },  // right
        { 107, 77 },  // end
        { 108, 81 },  // down
        { 109, 78 },  // page down
        { 110, 73 },  // insert
        { 111, 76 },  // delete
        { 133, 227 }, // left GUI
        { 134, 231 }, // right GUI
    };
    for (const auto& m : kMap) if (m.evdev == evdev) return m.hid;
    if (evdev >= 1 && evdev <= 255) return evdev;    // the rest is identical (keyboard, mouse buttons aside)
    return 0;
}

void releaseAll() { push(hn::kInReleaseAll, 0, 0); }

// X keycodes of the keys Minecraft should see, so we know what to release when focus is lost.
bool g_keyDown[256];

void onKeyEvent(XIRawEvent* raw) {
    bool down = raw->evtype == XI_KeyPress;
    int keycode = raw->detail;
    int hid = hidFromKeycode(keycode);
    if (!hid) return;
    bool screen = screenOpen();
    bool toMc = screen || minecraftKey(hid);
    if (!toMc) return;
    g_keyDown[keycode & 0xFF] = down;
    push(hn::kInKey, (uint16_t)hid, down ? 1 : 0);
}

void onButtonEvent(XIRawEvent* raw) {
    bool down = raw->evtype == XI_ButtonPress;
    int b = raw->detail;
    // X buttons: 1 left, 2 middle, 3 right, 8/9 back/forward -> SDL 1 left, 2 middle, 3 right, 4/5 thumb.
    int sdl = b == 1 ? 1 : b == 2 ? 2 : b == 3 ? 3 : b == 8 ? 4 : b == 9 ? 5 : 0;
    if (!sdl) return;
    bool screen = screenOpen();
    // In game, Minecraft gets the buttons only on a screen; Hello Neighbor always gets them too (it is the game
    // with focus), so no swallowing here.
    if (screen) push(hn::kInMouseButton, (uint16_t)sdl, down ? 1 : 0);
}

void onMotion(XIRawEvent* raw) {
    if (!screenOpen()) return;
    double dx = 0, dy = 0;
    for (int i = 0; i < raw->valuators.mask_len * 8; ++i) {
        if (!XIMaskIsSet(raw->valuators.mask, i)) continue;
        double v = raw->valuators.values ? raw->valuators.values[0] : 0;   // simplified: first value = relative x
        (void)v;
        if (i == 0) dx = raw->valuators.values[0];
        if (i == 1) dy = raw->valuators.values[1];
    }
    int x = g_curX + (int)dx, y = g_curY + (int)dy;
    x = x < 0 ? 0 : (x >= g_vpW ? g_vpW - 1 : x);
    y = y < 0 ? 0 : (y >= g_vpH ? g_vpH - 1 : y);
    g_curX = x;
    g_curY = y;
    push(hn::kInCursor, 0, x, y);
}

}  // namespace

// For hn_taps_linux.cpp (the tap pump needs the same mapping).
uint8_t* overlayBase() { return g_base; }

bool install(uint8_t* overlayBase, LogFn log) {
    if (g_dpy) return true;
    if (!overlayBase) return false;
    g_base = overlayBase;
    g_log = log;
    g_dpy = XOpenDisplay(nullptr);
    if (!g_dpy) {
        if (g_log) g_log("input: cannot open the X display; input routing stays off");
        return false;
    }
    g_root = DefaultRootWindow(g_dpy);
    int event = 0, error = 0, major = 2, minor = 2;
    if (!XQueryExtension(g_dpy, "XInputExtension", &g_xiOpcode, &event, &error) ||
        XIQueryVersion(g_dpy, &major, &minor) != Success) {
        if (g_log) g_log("input: XInput2 unavailable; input routing stays off");
        XCloseDisplay(g_dpy);
        g_dpy = nullptr;
        return false;
    }
    // Raw events from every device: keyboard keys (XI_RawKeyPress/Release) and pointer buttons/motion.
    unsigned char mask[XIMaskLen(XI_LASTEVENT)] = {};
    XISetMask(mask, XI_RawKeyPress);
    XISetMask(mask, XI_RawKeyRelease);
    XISetMask(mask, XI_RawButtonPress);
    XISetMask(mask, XI_RawButtonRelease);
    XISetMask(mask, XI_RawMotion);
    XIEventMask em{};
    em.deviceid = XIAllMasterDevices;
    em.mask_len = sizeof(mask);
    em.mask = mask;
    XISelectEvents(g_dpy, g_root, &em, 1);
    XFlush(g_dpy);
    if (g_log) g_log("input: XInput2 raw events on the root window (display %s, Xi %d.%d)", DisplayString(g_dpy), major, minor);
    return true;
}

void setMinecraftAlive(bool alive) {
    bool was = g_alive.exchange(alive);
    if (was != alive && g_log) g_log("input: Minecraft %s; routing %s (events sent %llu, dropped %llu)", alive ? "alive" : "gone",
                                     alive ? "ON" : "OFF, everything goes to the game", g_routed, g_dropped);
    if (!alive) {
        g_cursorVisible = false;
        if (g_dpy) releaseAll();
    }
}

void setViewport(int w, int h) { if (w > 0 && h > 0) { g_vpW = w; g_vpH = h; } }

void pumpTaps() {
    if (!g_dpy || !g_base) return;
    // Read what the X server has for us without blocking (this runs once per game frame, on Unreal's render thread).
    while (XPending(g_dpy)) {
        XEvent ev;
        XNextEvent(g_dpy, &ev);
        if (ev.xcookie.type != GenericEvent || ev.xcookie.extension != g_xiOpcode) continue;
        if (!XGetEventData(g_dpy, &ev.xcookie)) continue;
        auto* raw = static_cast<XIRawEvent*>(ev.xcookie.data);
        bool alive = g_alive.load(std::memory_order_relaxed);
        if (alive) {
            switch (raw->evtype) {
            case XI_RawKeyPress:
            case XI_RawKeyRelease: onKeyEvent(raw); break;
            case XI_RawButtonPress:
            case XI_RawButtonRelease: onButtonEvent(raw); break;
            case XI_RawMotion: onMotion(raw); break;
            default: break;
            }
        }
        XFreeEventData(g_dpy, &ev.xcookie);
    }
    bool screen = screenOpen();
    if (screen != g_wasScreenOpen) {
        g_wasScreenOpen = screen;
        if (screen) {
            g_curX = g_vpW / 2;
            g_curY = g_vpH / 2;
            push(hn::kInCursor, 0, g_curX, g_curY);
        }
        g_cursorVisible = screen;
    }
    bool hostMenu = (std::atomic_ref<uint32_t>(((hn::OverlayHeader*)g_base)->mcFlags).load(std::memory_order_acquire) & hn::kOverlayHostMenu) != 0;
    if (hostMenu != g_wasHostMenu) {
        g_wasHostMenu = hostMenu;
        if (hostMenu) releaseAll();
        g_cursorVisible = false;
    }

    // Taps: Minecraft asks for one of Hello Neighbor's own inputs. On X11 the game is the focused window, so a tap
    // is a real XTEST key/button press - Unreal sees it exactly like a keyboard press. (Needs libXtst; without it
    // taps are logged as unavailable and everything else still works.)
    // (The tap code is shared with the Windows build in hn_taps_linux.cpp: keys from hn_keys.txt.)
    pumpTapsX11(g_dpy, g_game, g_log);
}

bool cursorVisible() { return g_cursorVisible.load(); }
int cursorX() { return g_curX.load(); }
int cursorY() { return g_curY.load(); }

}  // namespace hninput
