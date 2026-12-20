// hn_preload.c - the small library LD_PRELOAD loads into Hello Neighbor on Linux, so hn_gfx can see the game's GLX
// calls without patching a single byte of the game or of Unreal's own libraries.
//
// It replaces six GLX entry points with its own (the game's calls resolve to these):
//   glXSwapBuffers        counted; once hn_gfx is attached, handed to hn_gfx's swap hook
//   glXMakeCurrent        passed through; the first successful one attaches hn_gfx (its GL context exists now)
//   glXChooseFBConfig     passed through, then logged (visual format, sRGB, samples) for hn_gfx's log
//   glXGetFBConfigAttrib  passed through
//   glXGetVisualFromFBConfig passed through
//   glXGetProcAddress/ARB  passed through: this is how hn_gfx gets the rest of GL
// Everything else is untouched: the real libGL keeps doing its job for the game.
//
// The real functions come from dlsym(RTLD_NEXT), so another preload (MangoHud, gamemode) still gets its calls
// first - we only sit between the game and libGL.
//
// hn_gfx is found next to this file (hn_gfx.so) or in $HN_GFX_LIB; it is dlopen()ed with RTLD_NOW the first time a
// GL context is made current, and its hn_gfx_install() entry point is called. If anything is missing we log it to
// hn_gfx_preload.log and stay out of the way: the game runs normally, just without the mod's drawing.
#define _GNU_SOURCE
/* This library exists to be called from outside (the game's calls and hn_gfx's dlsym): keep its symbols visible even
   when the build passes -fvisibility=hidden. */
#pragma GCC visibility push(default)
#include <dlfcn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <GL/glx.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>

typedef void (*SwapFn)(Display*, GLXDrawable);
typedef Bool (*MakeCurrentFn)(Display*, GLXDrawable, GLXContext);
typedef GLXFBConfig* (*ChooseFBConfigFn)(Display*, int, const int*, int*);
typedef int (*GetFBConfigAttribFn)(Display*, GLXFBConfig, int, int*);
typedef XVisualInfo* (*GetVisualFn)(Display*, GLXFBConfig);
typedef __GLXextFuncPtr (*GetProcAddressFn)(const GLubyte*);
typedef __GLXextFuncPtr (*GetProcAddressARBFn)(const GLubyte*);

static SwapFn real_swap;
static MakeCurrentFn real_make_current;
static ChooseFBConfigFn real_choose_fb;
static GetFBConfigAttribFn real_fb_attrib;
static GetVisualFn real_visual;
static GetProcAddressFn real_get_proc;
static GetProcAddressARBFn real_get_proc_arb;

static SwapFn gfx_swap;                 /* hn_gfx's swap hook, once attached */
static int installed;                   /* hn_gfx_install() called */
static int attach_tried;
static char log_path[4096];
static int have_log_path;
static int frame_count;

/* Wine/Proton: Hello Neighbor's Windows build runs under Proton, which translates Direct3D 11 to OpenGL (wined3d) or
   Vulkan (DXVK). In the OpenGL case the game's presents arrive here as glXSwapBuffers on a Wine window, so the same
   overlay works - but a few Wine windows that are not the game's are swapped too, and drawing Minecraft's HUD into
   them would be wrong. HN_GFX_EXCLUDE names them (comma separated, case-insensitive substrings of the window title or
   class); start_mod.sh sets the default list for Proton. */
static char excluded[1024];
static int excluded_read;

static int window_is_excluded(Display* dpy, GLXDrawable drawable) {
    if (!excluded_read) {
        excluded_read = 1;
        const char* e = getenv("HN_GFX_EXCLUDE");
        if (e && *e) snprintf(excluded, sizeof(excluded), "%s", e);
    }
    if (!excluded[0] || !dpy) return 0;
    Window w = (Window)drawable;
    char title[512] = "", cls[512] = "";
    XTextProperty tp;
    if (XGetWMName(dpy, w, &tp) && tp.value && tp.nitems) {
        snprintf(title, sizeof(title), "%s", (char*)tp.value);
        if (tp.value) XFree(tp.value);
    }
    XClassHint ch;
    if (XGetClassHint(dpy, w, &ch)) {
        if (ch.res_name) { snprintf(cls, sizeof(cls), "%s", ch.res_name); XFree(ch.res_name); }
        if (ch.res_class) { XFree(ch.res_class); }
    }
    char low[1024];
    snprintf(low, sizeof(low), "%s %s", title, cls);
    for (char* c = low; *c; ++c) if (*c >= 'A' && *c <= 'Z') *c = (char)(*c - 'A' + 'a');
    const char* p = excluded;
    while (*p) {
        const char* comma = strchr(p, ',');
        size_t n = comma ? (size_t)(comma - p) : strlen(p);
        char needle[128];
        if (n > 0 && n < sizeof(needle)) {
            snprintf(needle, sizeof(needle), "%.*s", (int)n, p);
            for (char* c = needle; *c; ++c) if (*c >= 'A' && *c <= 'Z') *c = (char)(*c - 'A' + 'a');
            if (strstr(low, needle)) return 1;
        }
        if (!comma) break;
        p = comma + 1;
    }
    return 0;
}

/* What the game is running on, read once: Unreal picks its pixel format early. */
static int game_visual_ok, game_visual;
static int game_samples = -1, game_srgb = -1;

static void preload_log(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
static void preload_log(const char* fmt, ...) {
    if (!have_log_path) {
        const char* p = getenv("HN_GFX_PRELOAD_LOG");
        if (p && *p) {
            snprintf(log_path, sizeof(log_path), "%s", p);
        } else {
            char cwd[2048];
            if (!getcwd(cwd, sizeof(cwd))) snprintf(cwd, sizeof(cwd), ".");
            snprintf(log_path, sizeof(log_path), "%s/hn_gfx_preload.log", cwd);
        }
        have_log_path = 1;
    }
    FILE* f = fopen(log_path, "a");
    if (!f) return;
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    fprintf(f, "[%02d:%02d:%02d] ", tm.tm_hour, tm.tm_min, tm.tm_sec);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

/* The real functions, from the next library in the search order (libGL). */
static void resolve(void) {
    if (real_swap) return;
    real_swap = (SwapFn)dlsym(RTLD_NEXT, "glXSwapBuffers");
    real_make_current = (MakeCurrentFn)dlsym(RTLD_NEXT, "glXMakeCurrent");
    real_choose_fb = (ChooseFBConfigFn)dlsym(RTLD_NEXT, "glXChooseFBConfig");
    real_fb_attrib = (GetFBConfigAttribFn)dlsym(RTLD_NEXT, "glXGetFBConfigAttrib");
    real_visual = (GetVisualFn)dlsym(RTLD_NEXT, "glXGetVisualFromFBConfig");
    real_get_proc = (GetProcAddressFn)dlsym(RTLD_NEXT, "glXGetProcAddress");
    real_get_proc_arb = (GetProcAddressARBFn)dlsym(RTLD_NEXT, "glXGetProcAddressARB");
    if (!real_get_proc_arb) real_get_proc_arb = real_get_proc;
    if (!real_get_proc) real_get_proc = real_get_proc_arb;
}

/* ---- the interface hn_gfx uses ---- */
void hn_preload_patch_swap(void* hook);            /* hn_gfx: install its swap hook */
void hn_preload_patch_swap(void* hook) {
    gfx_swap = (SwapFn)hook;
    preload_log("hn_gfx attached; swaps now go through its hook");
}

/* Path of hn_gfx.so: next to this library, or $HN_GFX_LIB. */
static void gfx_lib_path(char* out, size_t cap) {
    const char* env = getenv("HN_GFX_LIB");
    if (env && *env) {
        snprintf(out, cap, "%s", env);
        return;
    }
    Dl_info info;
    if (dladdr((void*)&hn_preload_patch_swap, &info) && info.dli_fname && info.dli_fname[0] == '/') {
        const char* slash = strrchr(info.dli_fname, '/');
        if (slash) {
            size_t n = (size_t)(slash - info.dli_fname) + 1;
            if (n < cap) {
                snprintf(out, cap, "%.*shn_gfx.so", (int)n, info.dli_fname);
                return;
            }
        }
    }
    snprintf(out, cap, "hn_gfx.so");
}

/* Load hn_gfx and attach it. Called once, on the thread that first makes a GL context current. */
static void attach(void) {
    attach_tried = 1;
    resolve();
    if (!real_swap) {
        preload_log("no real glXSwapBuffers (dlsym RTLD_NEXT failed): the mod stays off");
        return;
    }
    char path[4096];
    gfx_lib_path(path, sizeof(path));
    /* Unreal's GL context does not exist yet when it first calls glXMakeCurrent (it makes a probe context first).
       Give it a moment, then attach: by then Unreal's own context is current. */
    usleep(1500 * 1000);
    void* lib = dlopen(path, RTLD_NOW | RTLD_GLOBAL);
    if (!lib) {
        preload_log("cannot load %s: %s", path, dlerror());
        return;
    }
    void (*install)(void*, void*) = (void (*)(void*, void*))dlsym(lib, "hn_gfx_install");
    if (!install) {
        preload_log("%s has no hn_gfx_install export", path);
        return;
    }
    installed = 1;
    preload_log("hn_gfx loaded from %s", path);
    install((void*)real_swap, (void*)glXGetCurrentDisplay());
}

/* ---- the replaced GLX entry points ---- */
void glXSwapBuffers(Display* dpy, GLXDrawable drawable) {
    resolve();
    if (!real_swap) return;
    if (gfx_swap && window_is_excluded(dpy, drawable)) {   /* Wine's own windows: pass straight through */
        real_swap(dpy, drawable);
        return;
    }
    ++frame_count;
    if (gfx_swap) {
        gfx_swap(dpy, drawable);      /* hn_gfx draws, then calls the real swap itself */
        return;
    }
    if (!installed && !attach_tried && frame_count == 1) attach();
    real_swap(dpy, drawable);
}

Bool glXMakeCurrent(Display* dpy, GLXDrawable drawable, GLXContext ctx) {
    resolve();
    if (!real_make_current) return False;
    Bool r = real_make_current(dpy, drawable, ctx);
    if (r && ctx && !installed && !attach_tried) attach();
    return r;
}

GLXFBConfig* glXChooseFBConfig(Display* dpy, int screen, const int* attribs, int* n) {
    resolve();
    if (!real_choose_fb) return NULL;
    GLXFBConfig* list = real_choose_fb(dpy, screen, attribs, n);
    if (list && n && *n > 0 && game_samples < 0 && real_fb_attrib) {
        int visual = -1, samples = -1, srgb = -1;
        real_fb_attrib(dpy, list[0], GLX_VISUAL_ID, &visual);
        real_fb_attrib(dpy, list[0], GLX_SAMPLES, &samples);
        real_fb_attrib(dpy, list[0], GLX_FRAMEBUFFER_SRGB_CAPABLE_ARB, &srgb);
        game_visual = visual;
        game_visual_ok = visual > 0;
        game_samples = samples;
        game_srgb = srgb;
        preload_log("game FBConfig: visual 0x%x, samples %d, sRGB capable %d", visual, samples, srgb);
    }
    return list;
}

int glXGetFBConfigAttrib(Display* dpy, GLXFBConfig config, int attribute, int* value) {
    resolve();
    if (!real_fb_attrib) return -1;
    return real_fb_attrib(dpy, config, attribute, value);
}

XVisualInfo* glXGetVisualFromFBConfig(Display* dpy, GLXFBConfig config) {
    resolve();
    if (!real_visual) return NULL;
    return real_visual(dpy, config);
}

__GLXextFuncPtr glXGetProcAddress(const GLubyte* name) {
    resolve();
    if (!real_get_proc) return NULL;
    return real_get_proc(name);
}

__GLXextFuncPtr glXGetProcAddressARB(const GLubyte* name) {
    resolve();
    if (!real_get_proc_arb) return NULL;
    return real_get_proc_arb(name);
}

#pragma GCC visibility pop
