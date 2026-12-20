// hn_world.h - the world layer (Minecraft's blocks + entities in Hello Neighbor's 3D scene).
//
// Windows: hn_world.cpp (D3D11: scene depth found by hooking OMSetRenderTargets, camera read from game memory).
// Linux:   hn_world_gl.cpp (OpenGL: our own depth buffer, camera pose from hn_camera_pose.txt).
// Same world channel (protocol/hn_world.h) and the same coordinates on both.
#pragma once
#include <cstdint>

namespace hnworld {

using LogFn = void (*)(const char* fmt, ...);

#ifdef _WIN32
// ---- Windows (D3D11): the declarations the Windows build uses, unchanged ----
#include <d3d11_1.h>
void install(ID3D11Device* dev, ID3D11DeviceContext* ctx, const char* exeDir, LogFn log);
void releaseAll();
void draw(ID3D11DeviceContext1* ctx, ID3D11RenderTargetView* rtv, unsigned w, unsigned h);
void endFrame();
#else
// ---- Linux (OpenGL): the GL functions hn_gfx uses, loaded once through glXGetProcAddress ----
#ifndef GL_GLEXT_PROTOTYPES
#define GL_GLEXT_PROTOTYPES 1     // glGenFramebuffers, glBindVertexArray, ... are plain functions here, as the code calls them
#endif
#include <GL/gl.h>
#include <GL/glext.h>
struct GLFns {
    PFNGLGENVERTEXARRAYSPROC GenVertexArrays;
    PFNGLBINDVERTEXARRAYPROC BindVertexArray;
    PFNGLDELETEVERTEXARRAYSPROC DeleteVertexArrays;
    PFNGLGENBUFFERSPROC GenBuffers;
    PFNGLBINDBUFFERPROC BindBuffer;
    PFNGLBUFFERDATAPROC BufferData;
    PFNGLDELETEBUFFERSPROC DeleteBuffers;
    PFNGLVERTEXATTRIBPOINTERPROC VertexAttribPointer;
    PFNGLENABLEVERTEXATTRIBARRAYPROC EnableVertexAttribArray;
    PFNGLDISABLEVERTEXATTRIBARRAYPROC DisableVertexAttribArray;
    PFNGLCREATESHADERPROC CreateShader;
    PFNGLSHADERSOURCEPROC ShaderSource;
    PFNGLCOMPILESHADERPROC CompileShader;
    PFNGLGETSHADERIVPROC GetShaderiv;
    PFNGLGETSHADERINFOLOGPROC GetShaderInfoLog;
    PFNGLCREATEPROGRAMPROC CreateProgram;
    PFNGLATTACHSHADERPROC AttachShader;
    PFNGLLINKPROGRAMPROC LinkProgram;
    PFNGLGETPROGRAMIVPROC GetProgramiv;
    PFNGLGETPROGRAMINFOLOGPROC GetProgramInfoLog;
    PFNGLDELETESHADERPROC DeleteShader;
    PFNGLDELETEPROGRAMPROC DeleteProgram;
    PFNGLUSEPROGRAMPROC UseProgram;
    PFNGLGETUNIFORMLOCATIONPROC GetUniformLocation;
    PFNGLUNIFORMMATRIX4FVPROC UniformMatrix4fv;
    PFNGLUNIFORM4FPROC Uniform4f;
    PFNGLACTIVETEXTUREPROC ActiveTexture;
    PFNGLBLENDFUNCSEPARATEPROC BlendFuncSeparate;
    PFNGLBLENDEQUATIONSEPARATEPROC BlendEquationSeparate;
    PFNGLBINDFRAMEBUFFERPROC BindFramebuffer;
    PFNGLBLITFRAMEBUFFERPROC BlitFramebuffer;
};

// Once: the exe folder (for hn_camera.txt, hn_testcube.txt, hn_world_status.txt).
void install(GLFns* gl, const char* exeDir, LogFn log);
// Called every game frame, with the current back buffer size (pixels).
void draw(GLFns* gl, unsigned w, unsigned h);
// End of the frame: reset per-frame counters.
void endFrame();
// The game's window was destroyed / a new one appeared.
void releaseAll();
#endif

}  // namespace hnworld
