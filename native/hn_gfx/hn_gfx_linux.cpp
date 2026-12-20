// hn_gfx_linux.cpp - the Linux build of hn_gfx: Minecraft's overlay drawn over Hello Neighbor (Unreal Engine 4,
// OpenGL RHI). The counterpart of hn_gfx.cpp (Windows/D3D11).
//
// How it attaches, without touching a single byte of the game:
//   We ship a tiny "preload" library (hn_preload.c). `scripts/start_mod.sh` runs the game with
//   LD_PRELOAD=hn_preload.so and HN_GFX_LINUX=1. The preload library forwards only the GLX entry points we need
//   (glXSwapBuffers, glXGetProcAddress, glXChooseFBConfig, glXGetFBConfigAttrib, glXGetVisualFromFBConfig,
//   glXMakeCurrent, glXCreateNewContext, glXCreateContextAttribsARB, glXDestroyContext) to the real ones, with a
//   log line and a short delay at start-up (Unreal's GL context does not exist before then). The real GLX keeps
//   working for the game exactly as before; our functions are never in Unreal's way.
//   Here we hook glXSwapBuffers: for the game's window (any window unless HN_GFX_WINDOW_ID names one) we draw the
//   overlay into the current GL back buffer just before the swap, and the game presents it for us.
//
// Everything else is the same protocol as on Windows: the overlay image, the input ring and mcFlags live in the
// overlay mapping (protocol/hn_overlay.h), the blocks/entities/atlas in the world mapping (protocol/hn_world.h);
// on Linux both are files in $XDG_RUNTIME_DIR/hellocraft (protocol/hn_shm_linux.h).
//
// The overlay texture is premultiplied RGBA8 (Minecraft renders GUI onto a transparent clear), rows bottom-up
// when the slot says so - exactly the order shared memory holds them - so the upload needs no flip and no copy.
//
// Drawing: one full-screen triangle with premultiplied blending, plus a hand-drawn mouse cursor while a Minecraft
// screen is open. All GL state we change is saved and put back, so Unreal never sees a difference.
//
// Blocks and entities (world channel) are drawn by hn_world_gl.cpp, with our own depth buffer.
//
// Logs to hn_gfx.log (next to the exe, or $HN_GFX_LOG). Kill switch: empty file hn_gfx.disable next to the exe.
// Test overrides (env): HN_GFX_WINDOW_ID, HN_GFX_OVERLAY_NAME, HN_GFX_LOG, HN_GFX_DEBUG.
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>

#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <dlfcn.h>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <unistd.h>

#include <GL/gl.h>
#include <GL/glx.h>
#include <GL/glext.h>

#include "../../protocol/hn_overlay.h"
#include "../../protocol/hn_shm_linux.h"
#include "../../protocol/hn_world.h"
#include "hn_input.h"
#include "hn_world.h"

namespace {

// ---------------- logging ----------------
FILE* g_log = nullptr;
std::mutex g_logLock;

void logf(const char* fmt, ...) {
    if (!g_log) return;
    std::lock_guard<std::mutex> lock(g_logLock);
    using namespace std::chrono;
    auto ms = duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count() % 86400000;
    std::fprintf(g_log, "[%02lld:%02lld:%02lld.%03lld] ", (long long)(ms / 3600000), (long long)(ms / 60000 % 60),
                 (long long)(ms / 1000 % 60), (long long)(ms % 1000));
    va_list ap;
    va_start(ap, fmt);
    std::vfprintf(g_log, fmt, ap);
    va_end(ap);
    std::fputc('\n', g_log);
    std::fflush(g_log);
}

// The game's folder: $HN_GFX_DIR if set, else the working directory Unreal runs in (its Binaries/Linux folder).
std::string g_dir;

void initPaths() {
    const char* env = std::getenv("HN_GFX_DIR");
    if (env && *env) {
        g_dir = env;
    } else {
        char buf[4096];
        if (getcwd(buf, sizeof(buf))) g_dir = buf;
    }
    if (!g_dir.empty() && g_dir.back() != '/') g_dir += '/';
    const char* logPath = std::getenv("HN_GFX_LOG");
    std::string path = logPath && *logPath ? std::string(logPath) : g_dir + "hn_gfx.log";
    g_log = std::fopen(path.c_str(), "w");
}

bool killSwitch() { return access((g_dir + "hn_gfx.disable").c_str(), F_OK) == 0; }

// ---------------- our own GL function pointers ----------------
// (Through glXGetProcAddress, which the preload library forwards to the real one.)
struct GL {
    PFNGLGENVERTEXARRAYSPROC GenVertexArrays = nullptr;
    PFNGLBINDVERTEXARRAYPROC BindVertexArray = nullptr;
    PFNGLDELETEVERTEXARRAYSPROC DeleteVertexArrays = nullptr;
    PFNGLGENBUFFERSPROC GenBuffers = nullptr;
    PFNGLBINDBUFFERPROC BindBuffer = nullptr;
    PFNGLBUFFERDATAPROC BufferData = nullptr;
    PFNGLDELETEBUFFERSPROC DeleteBuffers = nullptr;
    PFNGLVERTEXATTRIBPOINTERPROC VertexAttribPointer = nullptr;
    PFNGLENABLEVERTEXATTRIBARRAYPROC EnableVertexAttribArray = nullptr;
    PFNGLDISABLEVERTEXATTRIBARRAYPROC DisableVertexAttribArray = nullptr;
    PFNGLCREATESHADERPROC CreateShader = nullptr;
    PFNGLSHADERSOURCEPROC ShaderSource = nullptr;
    PFNGLCOMPILESHADERPROC CompileShader = nullptr;
    PFNGLGETSHADERIVPROC GetShaderiv = nullptr;
    PFNGLGETSHADERINFOLOGPROC GetShaderInfoLog = nullptr;
    PFNGLCREATEPROGRAMPROC CreateProgram = nullptr;
    PFNGLATTACHSHADERPROC AttachShader = nullptr;
    PFNGLLINKPROGRAMPROC LinkProgram = nullptr;
    PFNGLGETPROGRAMIVPROC GetProgramiv = nullptr;
    PFNGLGETPROGRAMINFOLOGPROC GetProgramInfoLog = nullptr;
    PFNGLDELETESHADERPROC DeleteShader = nullptr;
    PFNGLDELETEPROGRAMPROC DeleteProgram = nullptr;
    PFNGLUSEPROGRAMPROC UseProgram = nullptr;
    PFNGLGETUNIFORMLOCATIONPROC GetUniformLocation = nullptr;
    PFNGLUNIFORM1IPROC Uniform1i = nullptr;
    PFNGLUNIFORM4FPROC Uniform4f = nullptr;
    PFNGLUNIFORM2FPROC Uniform2f = nullptr;
    PFNGLACTIVETEXTUREPROC ActiveTexture = nullptr;
    PFNGLBLENDFUNCSEPARATEPROC BlendFuncSeparate = nullptr;
    PFNGLBLENDEQUATIONSEPARATEPROC BlendEquationSeparate = nullptr;
    PFNGLBINDFRAMEBUFFERPROC BindFramebuffer = nullptr;
    PFNGLBLITFRAMEBUFFERPROC BlitFramebuffer = nullptr;
    bool ok = false;

    template <class T>
    void get(T& fn, const char* name) {
        fn = reinterpret_cast<T>(glXGetProcAddressARB(reinterpret_cast<const GLubyte*>(name)));
        if (!fn) logf("GL function %s missing", name);
    }
    // Core GL entry points from the linked libGL: used when glXGetProcAddress does not hand them out.
    static void* direct(const char* name) {
        static void* h = dlopen("libGL.so.1", RTLD_LAZY | RTLD_NOLOAD);
        return h ? dlsym(h, name) : nullptr;
    }
    template <class T>
    void getCore(T& fn, const char* name) {
        fn = reinterpret_cast<T>(glXGetProcAddressARB(reinterpret_cast<const GLubyte*>(name)));
        if (!fn) fn = reinterpret_cast<T>(direct(name));
        if (!fn) logf("GL function %s missing", name);
    }

    bool load() {
        if (ok) return true;
        getCore(GenVertexArrays, "glGenVertexArrays");
        getCore(BindVertexArray, "glBindVertexArray");
        getCore(DeleteVertexArrays, "glDeleteVertexArrays");
        getCore(GenBuffers, "glGenBuffers");
        getCore(BindBuffer, "glBindBuffer");
        getCore(BufferData, "glBufferData");
        getCore(DeleteBuffers, "glDeleteBuffers");
        getCore(VertexAttribPointer, "glVertexAttribPointer");
        getCore(EnableVertexAttribArray, "glEnableVertexAttribArray");
        getCore(DisableVertexAttribArray, "glDisableVertexAttribArray");
        getCore(CreateShader, "glCreateShader");
        getCore(ShaderSource, "glShaderSource");
        getCore(CompileShader, "glCompileShader");
        getCore(GetShaderiv, "glGetShaderiv");
        getCore(GetShaderInfoLog, "glGetShaderInfoLog");
        getCore(CreateProgram, "glCreateProgram");
        getCore(AttachShader, "glAttachShader");
        getCore(LinkProgram, "glLinkProgram");
        getCore(GetProgramiv, "glGetProgramiv");
        getCore(GetProgramInfoLog, "glGetProgramInfoLog");
        getCore(DeleteShader, "glDeleteShader");
        getCore(DeleteProgram, "glDeleteProgram");
        getCore(UseProgram, "glUseProgram");
        getCore(GetUniformLocation, "glGetUniformLocation");
        get(Uniform1i, "glUniform1i");
        get(Uniform4f, "glUniform4f");
        get(Uniform2f, "glUniform2f");
        getCore(ActiveTexture, "glActiveTexture");
        getCore(BlendFuncSeparate, "glBlendFuncSeparate");
        getCore(BlendEquationSeparate, "glBlendEquationSeparate");
        getCore(BindFramebuffer, "glBindFramebuffer");
        getCore(BlitFramebuffer, "glBlitFramebuffer");
        ok = GenVertexArrays && BindVertexArray && GenBuffers && BindBuffer && BufferData && VertexAttribPointer &&
             EnableVertexAttribArray && CreateShader && ShaderSource && CompileShader && GetShaderiv && CreateProgram &&
             AttachShader && LinkProgram && GetProgramiv && UseProgram && GetUniformLocation && Uniform1i &&
             ActiveTexture && glGenTextures && BlendEquationSeparate;
        return ok;
    }
} gl;

// ---------------- shaders ----------------
const char* kOverlayVS = R"(#version 330 core
out vec2 uv;
void main() {
    // Full-screen triangle from gl_VertexID; uv = (0,0) bottom-left .. (1,1) top-right of the back buffer.
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    uv = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

// Premultiplied alpha (Minecraft blended its GUI onto a (0,0,0,0) clear), rows bottom-up in the texture.
const char* kOverlayFS = R"(#version 330 core
in vec2 uv;
uniform sampler2D overlayTex;
uniform vec4 cursor;        // xy = pixels from the top-left, z = on, w = size
uniform vec2 viewport;      // pixels
out vec4 fragColor;
bool arrow(vec2 p, float s) { return p.x >= 0.0 && p.y >= 0.0 && p.y < s && p.x <= p.y * 0.6 + 0.5; }
void main() {
    vec4 c = texture(overlayTex, uv);
    if (cursor.z > 0.5) {
        // The arrow's tip sits on the cursor position (GL's y counts up, the cursor counts down).
        vec2 p = uv * viewport - vec2(cursor.x, viewport.y - cursor.y);
        float s = cursor.w;
        if (arrow(p - vec2(1.0, 2.0), s - 3.0)) { fragColor = vec4(1.0); return; }
        if (arrow(p, s)) { fragColor = vec4(0.0, 0.0, 0.0, 1.0); return; }
    }
    fragColor = c;
}
)";

GLuint g_overlayProgram = 0, g_overlayVao = 0, g_overlayTex = 0;
GLint g_uOverlayTex = -1, g_uCursor = -1, g_uViewport = -1;
uint32_t g_ovW = 0, g_ovH = 0, g_ovFrameId = 0;
bool g_pipelineFailed = false;
unsigned long long g_ovUploads = 0, g_ovDraws = 0;

GLuint compileShader(GLenum type, const char* src, const char* what) {
    GLuint s = gl.CreateShader(type);
    gl.ShaderSource(s, 1, &src, nullptr);
    gl.CompileShader(s);
    GLint ok = 0;
    gl.GetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048] = {};
        gl.GetShaderInfoLog(s, sizeof(log) - 1, nullptr, log);
        logf("%s shader failed: %s", what, log);
        gl.DeleteShader(s);
        return 0;
    }
    return s;
}

bool createPipeline() {
    if (g_overlayProgram) return true;
    if (g_pipelineFailed) return false;
    g_pipelineFailed = true;
    if (!gl.load()) {
        logf("overlay disabled: GL functions unavailable");
        return false;
    }
    GLuint vs = compileShader(GL_VERTEX_SHADER, kOverlayVS, "overlay vertex");
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, kOverlayFS, "overlay fragment");
    if (!vs || !fs) return false;
    GLuint p = gl.CreateProgram();
    gl.AttachShader(p, vs);
    gl.AttachShader(p, fs);
    gl.LinkProgram(p);
    gl.DeleteShader(vs);
    gl.DeleteShader(fs);
    GLint ok = 0;
    gl.GetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048] = {};
        gl.GetProgramInfoLog(p, sizeof(log) - 1, nullptr, log);
        logf("overlay program failed: %s", log);
        gl.DeleteProgram(p);
        return false;
    }
    g_overlayProgram = p;
    g_uOverlayTex = gl.GetUniformLocation(p, "overlayTex");
    g_uCursor = gl.GetUniformLocation(p, "cursor");
    g_uViewport = gl.GetUniformLocation(p, "viewport");
    gl.GenVertexArrays(1, &g_overlayVao);
    g_pipelineFailed = false;
    logf("overlay pipeline ready (GL %s / %s)", (const char*)glGetString(GL_VERSION), (const char*)glGetString(GL_RENDERER));
    return true;
}

// ---------------- overlay channel ----------------
hn::OverlayMapping g_overlay;
bool g_overlayOpenFailed = false;
uint64_t g_lastPublished = 0;
std::chrono::steady_clock::time_point g_lastPublishAt{};
unsigned long long g_gameFrames = 0;
bool g_disabled = false;

// Pulls the newest Minecraft frame into the overlay texture. True if there is something to draw.
bool updateOverlay(uint32_t w, uint32_t h) {
    if (!g_overlay.base) {
        if (g_overlayOpenFailed) return false;
        const char* name = std::getenv("HN_GFX_OVERLAY_NAME");
        if (!g_overlay.open(name && *name ? name : hn::overlayMappingName())) {
            g_overlayOpenFailed = true;
            logf("cannot open overlay mapping %s", hn::overlayMappingName());
            return false;
        }
        if (!g_overlay.created && g_overlay.ready() && g_overlay.header()->version != hn::kOverlayVersion) {
            logf("overlay mapping has protocol v%u, we speak v%u: restart Minecraft; overlay + input disabled",
                 g_overlay.header()->version, hn::kOverlayVersion);
            g_overlay.close();
            g_overlayOpenFailed = true;
            return false;
        }
        logf("overlay mapping open (created: %d)", g_overlay.created);
        hninput::install(g_overlay.base, &logf);
    }
    hn::OverlayHeader* hd = g_overlay.header();
    // Tell Minecraft what size to render at, and how big our window is for the cursor.
    std::atomic_ref<uint32_t>(hd->hostViewportW).store(w, std::memory_order_relaxed);
    std::atomic_ref<uint32_t>(hd->hostViewportH).store(h, std::memory_order_release);
    hninput::setViewport((int)w, (int)h);
    // Minecraft counts as alive while it keeps publishing frames; otherwise all input goes to the game.
    uint64_t pub = std::atomic_ref<uint64_t>(hd->framesPublished).load(std::memory_order_relaxed);
    auto now = std::chrono::steady_clock::now();
    if (pub != g_lastPublished) {
        g_lastPublished = pub;
        g_lastPublishAt = now;
    }
    bool alive = g_lastPublishAt.time_since_epoch().count() != 0 &&
                 std::chrono::duration_cast<std::chrono::milliseconds>(now - g_lastPublishAt).count() < 1000;
    hninput::setMinecraftAlive(alive);
    hninput::pumpTaps();

    uint32_t slot = hn::overlayAcquire(hd);
    if (slot == hn::kOverlayNone) return g_overlayTex != 0;
    const hn::OverlaySlot& s = hd->slots[slot];
    if (s.frameId != g_ovFrameId && s.width > 0 && s.height > 0 && s.width <= hn::kOverlayMaxW && s.height <= hn::kOverlayMaxH) {
        if (!g_overlayTex) glGenTextures(1, &g_overlayTex);
        if (g_overlayTex == 0) {
            hn::overlayRelease(hd);
            return false;
        }
        gl.ActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, g_overlayTex);
        if (s.width != g_ovW || s.height != g_ovH) {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)s.width, (GLsizei)s.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            g_ovW = s.width;
            g_ovH = s.height;
            logf("overlay texture %ux%u (bottomUp=%d)", g_ovW, g_ovH, (s.flags & hn::kOverlayFlagBottomUp) != 0);
        }
        // Upload straight from shared memory: the pixels are already GL_RGBA rows bottom-up, so no flip, no copy.
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, (GLsizei)s.width, (GLsizei)s.height, GL_RGBA, GL_UNSIGNED_BYTE,
                        hn::overlayPixels(g_overlay.base, slot));
        g_ovFrameId = s.frameId;
        if (++g_ovUploads == 1) logf("first Minecraft frame uploaded (id %llu)", (unsigned long long)s.frameId);
        std::atomic_ref<uint64_t>(hd->framesShown).fetch_add(1, std::memory_order_relaxed);
    }
    hn::overlayRelease(hd);
    return g_overlayTex != 0;
}

// Every piece of GL state the overlay touches, so the game gets its own back untouched.
struct SavedState {
    GLint program, vao, activeTexture, tex2d, blendSrcRgb, blendDstRgb, blendSrcA, blendDstA, blendEqRgb, blendEqA;
    GLint viewport[4], scissor[4];
    GLboolean blend, depthTest, cullFace, scissorTest, depthMask, colorMask[4];
    GLint unpackAlign;
};

void saveState(SavedState& s) {
    glGetIntegerv(GL_CURRENT_PROGRAM, &s.program);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &s.vao);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &s.activeTexture);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &s.tex2d);
    glGetIntegerv(GL_BLEND_SRC_RGB, &s.blendSrcRgb);
    glGetIntegerv(GL_BLEND_DST_RGB, &s.blendDstRgb);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &s.blendSrcA);
    glGetIntegerv(GL_BLEND_DST_ALPHA, &s.blendDstA);
    glGetIntegerv(GL_BLEND_EQUATION_RGB, &s.blendEqRgb);
    glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &s.blendEqA);
    glGetIntegerv(GL_VIEWPORT, s.viewport);
    glGetIntegerv(GL_SCISSOR_BOX, s.scissor);
    s.blend = glIsEnabled(GL_BLEND);
    s.depthTest = glIsEnabled(GL_DEPTH_TEST);
    s.cullFace = glIsEnabled(GL_CULL_FACE);
    s.scissorTest = glIsEnabled(GL_SCISSOR_TEST);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &s.depthMask);
    glGetBooleanv(GL_COLOR_WRITEMASK, s.colorMask);
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &s.unpackAlign);
}

void restoreState(const SavedState& s) {
    gl.UseProgram((GLuint)s.program);
    if (gl.BindVertexArray) gl.BindVertexArray((GLuint)s.vao);
    gl.ActiveTexture((GLenum)s.activeTexture);
    glBindTexture(GL_TEXTURE_2D, (GLuint)s.tex2d);
    if (gl.BlendFuncSeparate) gl.BlendFuncSeparate((GLenum)s.blendSrcRgb, (GLenum)s.blendDstRgb, (GLenum)s.blendSrcA, (GLenum)s.blendDstA);
    gl.BlendEquationSeparate((GLenum)s.blendEqRgb, (GLenum)s.blendEqA);
    glViewport(s.viewport[0], s.viewport[1], s.viewport[2], s.viewport[3]);
    glScissor(s.scissor[0], s.scissor[1], s.scissor[2], s.scissor[3]);
    if (s.blend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
    if (s.depthTest) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    if (s.cullFace) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
    if (s.scissorTest) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
    glDepthMask(s.depthMask);
    glColorMask(s.colorMask[0], s.colorMask[1], s.colorMask[2], s.colorMask[3]);
    glPixelStorei(GL_UNPACK_ALIGNMENT, s.unpackAlign);
}

void drawOverlay(uint32_t w, uint32_t h) {
    if (!g_overlayTex || !g_overlayProgram) return;
    gl.UseProgram(g_overlayProgram);
    gl.BindVertexArray(g_overlayVao);
    gl.ActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, g_overlayTex);
    gl.Uniform1i(g_uOverlayTex, 0);
    float cursorSize = h >= 1400 ? 28.0f : 20.0f;
    gl.Uniform4f(g_uCursor, (float)hninput::cursorX(), (float)hninput::cursorY(), hninput::cursorVisible() ? 1.0f : 0.0f, cursorSize);
    gl.Uniform2f(g_uViewport, (float)w, (float)h);
    // Minecraft's GUI is premultiplied: one * src + (1 - src.a) * dst.
    glEnable(GL_BLEND);
    if (gl.BlendFuncSeparate) gl.BlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    else glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glDepthMask(GL_FALSE);
    glViewport(0, 0, (GLsizei)w, (GLsizei)h);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    if (++g_ovDraws == 1) logf("first overlay draw");
}

// ---------------- the swap hook ----------------
// glXSwapBuffers, forwarded by hn_preload.so. Called on Unreal's render thread.
using SwapFn = void (*)(Display*, GLXDrawable);
SwapFn g_realSwap = nullptr;
bool g_installed = false;
unsigned long long g_reentries = 0;

void hookSwap(Display* dpy, GLXDrawable drawable) {
    static thread_local bool inHook = false;
    if (inHook) {                     // our own swap (should not happen, but never recurse)
        ++g_reentries;
        g_realSwap(dpy, drawable);
        return;
    }
    inHook = true;
    ++g_gameFrames;

    // Only the game's window: HN_GFX_WINDOW_ID when set, otherwise the first window that swaps.
    static GLXDrawable gameDrawable = 0;
    if (gameDrawable == 0) {
        const char* want = std::getenv("HN_GFX_WINDOW_ID");
        if (want && *want) {
            GLXDrawable id = (GLXDrawable)std::strtoull(want, nullptr, 0);
            if (drawable != id) {
                inHook = false;
                g_realSwap(dpy, drawable);
                return;
            }
        }
        gameDrawable = drawable;
        logf("game drawable 0x%lx: drawing the overlay on it", (unsigned long)gameDrawable);
        if (g_overlay.base) hninput::install(g_overlay.base, &logf);
    }
    if (drawable != gameDrawable) {
        inHook = false;
        g_realSwap(dpy, drawable);
        return;
    }

    if (g_gameFrames == 1 || g_gameFrames % 1200 == 0) {
        g_disabled = killSwitch();
        logf("game frame %llu: drawing=%d, overlay uploads=%llu draws=%llu", g_gameFrames, !g_disabled, g_ovUploads, g_ovDraws);
    }
    if (!g_disabled && createPipeline()) {
        GLint vp[4] = { 0, 0, 0, 0 };
        glGetIntegerv(GL_VIEWPORT, vp);
        // The window size is what Minecraft renders for; the viewport can be smaller during Unreal's passes.
        XWindowAttributes wa{};
        uint32_t w = (uint32_t)vp[2], h = (uint32_t)vp[3];
        if (dpy && XGetWindowAttributes(dpy, drawable, &wa) && wa.width > 0 && wa.height > 0) {
            w = (uint32_t)wa.width;
            h = (uint32_t)wa.height;
        }
        bool overlay = updateOverlay(w, h);
        hnworld::draw(nullptr, w, h);   // blocks/entities of the world channel (it uses the same GL table), if any
        if (overlay) {
            SavedState s;
            saveState(s);
            drawOverlay(w, h);
            restoreState(s);
        }
        hnworld::endFrame();
    }
    inHook = false;
    g_realSwap(dpy, drawable);
}

}  // namespace

// Called by hn_preload.so (dlsym) when the game first makes a GL context current: hooks glXSwapBuffers here.
extern "C" __attribute__((visibility("default"))) void hn_gfx_install(void* realSwapBuffers, void* display) {
    if (g_installed) return;
    initPaths();
    if (!g_log) return;
    g_installed = true;
    g_realSwap = reinterpret_cast<SwapFn>(realSwapBuffers);
    logf("hn_gfx (Linux) loaded: real glXSwapBuffers %p, display %p, pid %d", realSwapBuffers, display, (int)getpid());
    if (killSwitch()) {
        logf("hn_gfx.disable present: not drawing");
        g_disabled = true;
    }
    if (gl.load()) {
        // The world layer keeps the same entry points: copy the loaded table into its struct.
        static hnworld::GLFns worldGl{};
        worldGl.GenVertexArrays = gl.GenVertexArrays;         worldGl.BindVertexArray = gl.BindVertexArray;
        worldGl.DeleteVertexArrays = gl.DeleteVertexArrays;   worldGl.GenBuffers = gl.GenBuffers;
        worldGl.BindBuffer = gl.BindBuffer;                   worldGl.BufferData = gl.BufferData;
        worldGl.DeleteBuffers = gl.DeleteBuffers;             worldGl.VertexAttribPointer = gl.VertexAttribPointer;
        worldGl.EnableVertexAttribArray = gl.EnableVertexAttribArray;
        worldGl.DisableVertexAttribArray = gl.DisableVertexAttribArray;
        worldGl.CreateShader = gl.CreateShader;               worldGl.ShaderSource = gl.ShaderSource;
        worldGl.CompileShader = gl.CompileShader;             worldGl.GetShaderiv = gl.GetShaderiv;
        worldGl.GetShaderInfoLog = gl.GetShaderInfoLog;       worldGl.CreateProgram = gl.CreateProgram;
        worldGl.AttachShader = gl.AttachShader;               worldGl.LinkProgram = gl.LinkProgram;
        worldGl.GetProgramiv = gl.GetProgramiv;               worldGl.GetProgramInfoLog = gl.GetProgramInfoLog;
        worldGl.DeleteShader = gl.DeleteShader;               worldGl.DeleteProgram = gl.DeleteProgram;
        worldGl.UseProgram = gl.UseProgram;                   worldGl.GetUniformLocation = gl.GetUniformLocation;
        worldGl.Uniform4f = gl.Uniform4f;
        worldGl.ActiveTexture = gl.ActiveTexture;             worldGl.BlendFuncSeparate = gl.BlendFuncSeparate;
        worldGl.BlendEquationSeparate = gl.BlendEquationSeparate;
        worldGl.BindFramebuffer = gl.BindFramebuffer;         worldGl.BlitFramebuffer = gl.BlitFramebuffer;
        hnworld::install(&worldGl, g_dir.c_str(), &logf);
    }
    // From now on every swap comes through hookSwap (hn_preload.c holds the pointer).
    extern void hn_preload_patch_swap(void*);
    hn_preload_patch_swap(reinterpret_cast<void*>(&hookSwap));
}
