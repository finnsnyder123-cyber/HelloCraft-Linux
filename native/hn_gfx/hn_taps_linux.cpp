// hn_taps_linux.cpp - "taps": Minecraft asking for one of Hello Neighbor's own inputs.
//
// Minecraft's HUD is drawn over the game, so a click in an inventory lands on the game's window. When the player
// uses, applies or throws an item, HnLink writes a counter into the overlay mapping's hostTaps; this file turns a
// rising counter into a real key press (and a release once Minecraft lets go), through the X server's XTEST
// extension, so Unreal sees it exactly like a keyboard press. Slot keys (hotbar) are short taps.
//
// Which key: the player's CURRENT Hello Neighbor binding, read from hn_keys.txt ("use R", "apply LeftMouseButton",
// "throw RightMouseButton") - the same file the Windows build reads. Until it exists, Hello Neighbor's defaults.
//
// XTEST needs libXtst at build time and the XTEST extension on the server (every desktop has it). Without either,
// taps are logged as unavailable and everything else keeps working.
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/extensions/XTest.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unistd.h>

#include "../../protocol/hn_overlay.h"

namespace {

using LogFn = void (*)(const char* fmt, ...);
LogFn g_log = nullptr;
uint8_t* g_base = nullptr;
Display* g_dpy = nullptr;
int g_xtestEvent = -1, g_xtestError = -1, g_xtestMajor = 0, g_xtestMinor = 0;
bool g_xtestOk = false;
std::string g_keysFile;
char g_keysText[256];
int g_keysFrames = 0;

constexpr int kTapHoldFrames = 4;
uint32_t g_tapSeen[4];
bool g_tapInit = false;
int g_tapQueue[16][2];
int g_tapQueued = 0;
int g_tapActive[2] = { -1, 0 }, g_tapFrames = 0;
unsigned long long g_taps = 0;
bool g_holdDown[3];
int g_holdFrames[3];

// What a tap presses: a keyboard key (KeySym) or a mouse button (1 left, 2 middle, 3 right).
struct TapKey { KeySym key; int button; };
// Hello Neighbor's defaults: E = use/pick up, left mouse = apply, right mouse = throw.
TapKey g_tapKey[3] = { { XK_e, 0 }, { 0, 1 }, { 0, 3 } };

bool keyFromName(const char* n, TapKey& k) {
    k = { 0, 0 };
    if (!n[0]) return false;
    if (n[0] && !n[1]) {                       // a single letter or digit
        char s[2] = { n[0], 0 };
        k.key = XStringToKeysym(s);
        if (k.key == NoSymbol) { s[0] = (char)(n[0] | 0x20); k.key = XStringToKeysym(s); }
        return k.key != NoSymbol;
    }
    static const struct { const char* name; KeySym key; int button; } kTable[] = {
        { "LeftMouseButton", 0, 1 }, { "RightMouseButton", 0, 3 }, { "MiddleMouseButton", 0, 2 },
        { "Zero", XK_0, 0 }, { "One", XK_1, 0 }, { "Two", XK_2, 0 }, { "Three", XK_3, 0 }, { "Four", XK_4, 0 },
        { "Five", XK_5, 0 }, { "Six", XK_6, 0 }, { "Seven", XK_7, 0 }, { "Eight", XK_8, 0 }, { "Nine", XK_9, 0 },
        { "SpaceBar", XK_space, 0 }, { "Tab", XK_Tab, 0 }, { "Enter", XK_Return, 0 }, { "BackSpace", XK_BackSpace, 0 },
        { "LeftShift", XK_Shift_L, 0 }, { "RightShift", XK_Shift_R, 0 }, { "LeftControl", XK_Control_L, 0 },
        { "RightControl", XK_Control_R, 0 }, { "LeftAlt", XK_Alt_L, 0 }, { "RightAlt", XK_Alt_R, 0 },
        { "CapsLock", XK_Caps_Lock, 0 }, { "Semicolon", XK_semicolon, 0 }, { "Equals", XK_equal, 0 },
        { "Comma", XK_comma, 0 }, { "Hyphen", XK_minus, 0 }, { "Period", XK_period, 0 }, { "Slash", XK_slash, 0 },
        { "Tilde", XK_grave, 0 }, { "LeftBracket", XK_bracketleft, 0 }, { "Backslash", XK_backslash, 0 },
        { "RightBracket", XK_bracketright, 0 }, { "Apostrophe", XK_apostrophe, 0 },
        { "Insert", XK_Insert, 0 }, { "Delete", XK_Delete, 0 }, { "Home", XK_Home, 0 }, { "End", XK_End, 0 },
        { "PageUp", XK_Prior, 0 }, { "PageDown", XK_Next, 0 }, { "Up", XK_Up, 0 }, { "Down", XK_Down, 0 },
        { "Left", XK_Left, 0 }, { "Right", XK_Right, 0 },
    };
    for (const auto& e : kTable) {
        if (std::strcmp(n, e.name) == 0) {
            k.key = e.key;
            k.button = e.button;
            return true;
        }
    }
    if (n[0] == 'F' && n[1] >= '1' && n[1] <= '9') {
        int f = std::atoi(n + 1);
        if (f >= 1 && f <= 12) {
            k.key = XK_F1 + f - 1;
            return true;
        }
    }
    return false;
}

void loadTapKeys() {
    if (g_keysFile.empty()) {
        const char* dir = std::getenv("HN_GFX_DIR");
        char cwd[2048];
        if (!dir || !*dir) {
            if (!getcwd(cwd, sizeof(cwd))) std::snprintf(cwd, sizeof(cwd), ".");
            dir = cwd;
        }
        g_keysFile = std::string(dir);
        if (g_keysFile.back() != '/') g_keysFile += '/';
        g_keysFile += "hn_keys.txt";
    }
    FILE* f = std::fopen(g_keysFile.c_str(), "r");
    if (!f) return;
    char text[256] = {};
    size_t len = std::fread(text, 1, sizeof(text) - 1, f);
    std::fclose(f);
    text[len] = 0;
    if (std::strcmp(text, g_keysText) == 0) return;
    std::memcpy(g_keysText, text, sizeof(text));
    static const char* kKinds[] = { "use", "apply", "throw" };
    char line[96];
    for (const char* p = text; *p;) {
        const char* e = std::strchr(p, '\n');
        size_t l = e ? (size_t)(e - p) : std::strlen(p);
        if (l < sizeof(line)) {
            std::memcpy(line, p, l);
            line[l] = 0;
            if (l && line[l - 1] == '\r') line[l - 1] = 0;
            char* sp = std::strchr(line, ' ');
            if (sp) {
                *sp = 0;
                for (int k = 0; k < 3; ++k) {
                    if (std::strcmp(line, kKinds[k]) != 0) continue;
                    TapKey t;
                    if (keyFromName(sp + 1, t)) {
                        g_tapKey[k] = t;
                        if (g_log) g_log("input: Hello Neighbor '%s' = %s", kKinds[k], sp + 1);
                    } else if (g_log) {
                        g_log("input: Hello Neighbor '%s' is bound to %s, which hn_gfx cannot press; keeping the old key", kKinds[k], sp + 1);
                    }
                }
            }
        }
        if (!e) break;
        p = e + 1;
    }
}

void sendTap(int kind, int slot, bool down) {
    if (!g_xtestOk || !g_dpy) return;
    KeySym key = NoSymbol;
    int button = 0;
    if (kind >= 0 && kind < 3) {
        key = g_tapKey[kind].key;
        button = g_tapKey[kind].button;
    } else if (kind == hn::kTapSlot && slot >= 1 && slot <= 4) {
        key = XK_1 + slot - 1;
    }
    if (button) {
        XTestFakeButtonEvent(g_dpy, (unsigned)button, down ? True : False, CurrentTime);
    } else if (key != NoSymbol) {
        KeyCode code = XKeysymToKeycode(g_dpy, key);
        if (!code) return;
        XTestFakeKeyEvent(g_dpy, code, down ? True : False, CurrentTime);
    }
    XFlush(g_dpy);
}

}  // namespace

// Called by hninput::pumpTaps() once per game frame.
void pumpTapsX11(Display* dpy, Window gameWindow, LogFn log) {
    (void)gameWindow;
    if (!g_dpy) {
        g_dpy = dpy;
        g_log = log;
        g_xtestOk = XQueryExtension(g_dpy, "XTEST", &g_xtestEvent, &g_xtestError) &&
                    XTestQueryExtension(g_dpy, &g_xtestEvent, &g_xtestError, &g_xtestMajor, &g_xtestMinor);
        if (!g_xtestOk && g_log) g_log("input: the X server has no XTEST extension; Minecraft's taps cannot be sent");
    }
    // The overlay base is set by hn_input_linux.cpp's install(); read it from there.
    extern "C" uint8_t* hnInputOverlayBase();
    g_base = hnInputOverlayBase();
    if (!g_base || !g_dpy) return;
    hn::OverlayHeader* hd = (hn::OverlayHeader*)g_base;
    if (--g_keysFrames <= 0) {
        g_keysFrames = 120;   // ~2 s
        loadTapKeys();
    }
    static const char* kNames[] = { "pick up / interact", "use", "throw" };
    for (int k = 0; k < 3; ++k) {
        uint32_t v = std::atomic_ref<uint32_t>(hd->hostTaps[k]).load(std::memory_order_acquire);
        uint32_t count = v >> 1;
        bool held = (v & 1) != 0;
        if (!g_tapInit || count < g_tapSeen[k]) g_tapSeen[k] = count;
        if (count > g_tapSeen[k]) {
            g_tapSeen[k] = count;
            if (!g_holdDown[k]) {
                g_holdDown[k] = true;
                g_holdFrames[k] = 0;
                sendTap(k, 0, true);
                if (g_log && (++g_taps <= 20 || g_taps % 100 == 0)) g_log("input: press %llu -> Hello Neighbor %s", g_taps, kNames[k]);
            }
        }
        if (g_holdDown[k] && ++g_holdFrames[k] >= kTapHoldFrames && !held) {
            g_holdDown[k] = false;
            sendTap(k, 0, false);
            if (g_log && g_taps <= 20) g_log("input: release -> Hello Neighbor %s after %d frames", kNames[k], g_holdFrames[k]);
        }
    }
    {
        const int k = hn::kTapSlot;
        uint32_t v = std::atomic_ref<uint32_t>(hd->hostTaps[k]).load(std::memory_order_acquire);
        uint32_t count = v & 0xFFFFFF;
        if (!g_tapInit || count < g_tapSeen[k]) g_tapSeen[k] = count;
        while (g_tapSeen[k] < count) {
            ++g_tapSeen[k];
            if (g_tapQueued < 16) {
                g_tapQueue[g_tapQueued][0] = k;
                g_tapQueue[g_tapQueued][1] = (int)(v >> 24);
                ++g_tapQueued;
            }
        }
    }
    g_tapInit = true;
    if (g_tapActive[0] >= 0) {
        if (--g_tapFrames <= 0) {
            sendTap(g_tapActive[0], g_tapActive[1], false);
            g_tapActive[0] = -1;
        }
        return;
    }
    if (g_tapQueued == 0) return;
    g_tapActive[0] = g_tapQueue[0][0];
    g_tapActive[1] = g_tapQueue[0][1];
    std::memmove(g_tapQueue[0], g_tapQueue[1], sizeof(g_tapQueue[0]) * (size_t)(--g_tapQueued));
    g_tapFrames = kTapHoldFrames;
    sendTap(g_tapActive[0], g_tapActive[1], true);
    if (g_log && (++g_taps <= 20 || g_taps % 100 == 0)) g_log("input: tap %llu -> Hello Neighbor slot %d", g_taps, g_tapActive[1]);
}
