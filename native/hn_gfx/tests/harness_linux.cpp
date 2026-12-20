// harness_linux.cpp - tests hn_gfx.so outside the game (the Linux counterpart of harness.cpp).
//
// It is a tiny "Hello Neighbor": an X11 window with a GLX 3.3 context, double buffered, and it pretends to be
// Minecraft:
//   * a publishing thread keeps an overlay frame in the overlay mapping at the size hn_gfx asks for (hostViewport),
//     transparent except a half-transparent red square in the UPPER half, rows bottom-up - exactly what Minecraft's
//     GL readback produces;
//   * the main loop clears the window to blue, calls glXSwapBuffers 60 times, and reads the back buffer before each
//     swap: the red square must be blended over the blue in the upper half, the lower half untouched.
// hn_gfx.so is loaded by LD_PRELOAD through hn_preload.so, like in the game (run_harness.sh sets that up).
//
// Usage: harness_linux [frames]      exit code 0 = passed. Writes nothing; prints a summary.
#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>

#include <GL/gl.h>
#include <GL/glx.h>
#include <GL/glext.h>

#include "../../../protocol/hn_overlay.h"

namespace {

const int kWidth = 640, kHeight = 480;
const int SQ_X0 = 100, SQ_X1 = 300, SQ_Y0 = 250, SQ_Y1 = 400;   // image coordinates, rows from the bottom here

hn::OverlayMapping g_overlay;
std::atomic<unsigned> g_published{0};

// Minecraft's side: publish the same test frame; called from the render loop, so no thread is needed.
void publishOnce() {
    static uint32_t frameId = 0;
    {
        uint32_t w = std::atomic_ref<uint32_t>(g_overlay.header()->hostViewportW).load(std::memory_order_relaxed);
        uint32_t h = std::atomic_ref<uint32_t>(g_overlay.header()->hostViewportH).load(std::memory_order_acquire);
        if (w == 0 || h == 0 || w > hn::kOverlayMaxW || h > hn::kOverlayMaxH) return;
        uint32_t slot = hn::overlayPickWriteSlot(g_overlay.header());
        if (slot == hn::kOverlayNone) return;
        uint8_t* px = hn::overlayPixels(g_overlay.base, slot);
        std::memset(px, 0, size_t(w) * h * 4);
        for (uint32_t y = SQ_Y0; y < (uint32_t)SQ_Y1 && y < h; ++y) {
            uint8_t* row = px + size_t(y) * w * 4;
            for (uint32_t x = SQ_X0; x < (uint32_t)SQ_X1 && x < w; ++x) {
                row[x * 4 + 0] = 128;   // premultiplied half-transparent red
                row[x * 4 + 1] = 0;
                row[x * 4 + 2] = 0;
                row[x * 4 + 3] = 128;
            }
        }
        hn::OverlaySlot& sh = g_overlay.header()->slots[slot];
        sh.width = w;
        sh.height = h;
        sh.flags = hn::kOverlayFlagBottomUp;
        sh.frameId = ++frameId;
        hn::overlayPublish(g_overlay.header(), slot);
        g_published.fetch_add(1);
    }
}

}  // namespace

int main(int argc, char** argv) {
    int frames = argc > 1 ? std::atoi(argv[1]) : 60;

    Display* dpy = XOpenDisplay(nullptr);
    if (!dpy) {
        std::printf("harness: cannot open the X display\n");
        return 2;
    }
    int screen = DefaultScreen(dpy);
    int glxMajor = 0, glxMinor = 0;
    if (!glXQueryVersion(dpy, &glxMajor, &glxMinor)) {
        std::printf("harness: no GLX\n");
        return 2;
    }
    int attribs[] = { GLX_RGBA, GLX_DOUBLEBUFFER, GLX_RED_SIZE, 8, GLX_GREEN_SIZE, 8, GLX_BLUE_SIZE, 8, GLX_ALPHA_SIZE, 8,
                      GLX_DEPTH_SIZE, 24, None };
    XVisualInfo* vi = glXChooseVisual(dpy, screen, attribs);
    if (!vi) {
        std::printf("harness: no RGBA visual\n");
        return 2;
    }
    Colormap cmap = XCreateColormap(dpy, RootWindow(dpy, vi->screen), vi->visual, AllocNone);
    XSetWindowAttributes swa{};
    swa.colormap = cmap;
    swa.event_mask = StructureNotifyMask | KeyPressMask | KeyReleaseMask | ButtonPressMask | ButtonReleaseMask;
    Window win = XCreateWindow(dpy, RootWindow(dpy, vi->screen), 0, 0, kWidth, kHeight, 0, vi->depth, InputOutput,
                               vi->visual, CWColormap | CWEventMask, &swa);
    XStoreName(dpy, win, "hn_gfx harness (pretend Hello Neighbor)");
    XMapWindow(dpy, win);
    XFlush(dpy);

    GLXContext ctx = glXCreateContext(dpy, vi, nullptr, True);
    if (!ctx || !glXMakeCurrent(dpy, win, ctx)) {
        std::printf("harness: cannot make a GL context current\n");
        return 2;
    }
    // hn_gfx attaches on the first make-current; give it the moment its preload library waits for, then go on.
    std::printf("harness: GL %s / %s\n", (const char*)glGetString(GL_VERSION), (const char*)glGetString(GL_RENDERER));
    usleep(2 * 1000 * 1000);   // hn_preload waits 1.5 s after the first make-current before it attaches

    if (!g_overlay.open()) {
        std::printf("harness: cannot open overlay mapping\n");
        return 2;
    }
    // Read what actually reaches the window, not the buffer we clear: the overlay is drawn during glXSwapBuffers,
    // so after a swap the front buffer holds the finished frame.
    glReadBuffer(GL_FRONT);
    int ok = 0, checked = 0;
    for (int i = 0; i < frames; ++i) {
        publishOnce();                     // Minecraft's frame for this host frame
        glReadBuffer(GL_BACK);
        glViewport(0, 0, kWidth, kHeight);
        glClearColor(0.0f, 0.0f, 1.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glXSwapBuffers(dpy, win);          // hn_gfx draws the overlay here
        glReadBuffer(GL_FRONT);            // ... so it is in the front buffer now
        if (i >= 10) {
            unsigned char px[4], lo[4];
            glReadPixels(SQ_X0 + 50, SQ_Y0 + 50, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);   // inside the square
            glReadPixels(SQ_X0 + 50, 50, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, lo);            // lower half: blue
            bool red = px[0] > 90 && px[0] < 170 && px[1] < 40 && px[2] > 90 && px[2] < 170;
            bool blue = lo[0] < 40 && lo[1] < 40 && lo[2] > 200;
            ++checked;
            if (red && blue) {
                ++ok;
            } else if (checked <= 3) {
                std::printf("harness: frame %d: square pixel %u %u %u %u, lower pixel %u %u %u %u\n", i, px[0], px[1], px[2], px[3],
                            lo[0], lo[1], lo[2], lo[3]);
            }
        }
        while (XPending(dpy)) { XEvent ev; XNextEvent(dpy, &ev); }
        usleep(16 * 1000);
    }
    glXMakeCurrent(dpy, None, nullptr);
    glXDestroyContext(dpy, ctx);
    XDestroyWindow(dpy, win);
    XCloseDisplay(dpy);

    std::printf("harness: %d/%d frames correct (overlay published %u times)\n", ok, checked, g_published.load());
    if (checked == 0) {
        std::printf("harness: hn_gfx never drew (see hn_gfx.log)\n");
        return 1;
    }
    return ok * 10 >= checked * 9 ? 0 : 1;
}
