// hn_world_gl.cpp - the Linux build of hn_world (Minecraft's blocks and entities in Hello Neighbor's 3D scene).
//
// Same world channel as on Windows (protocol/hn_world.h, mirrored in WorldLink.java): Minecraft publishes a block
// mesh + atlas + entity batches into the world mapping; HnLink (Lua) writes the camera pose and the grid offset to
// hn_camera.txt. This file reads all of it and draws it over the game's frame with OpenGL.
//
// What is the same as the Windows build:
//   * Minecraft (x, y, z) blocks -> Unreal (x, z, y) * 84 - grid offset in height, exactly like vsMesh in hn_world.cpp
//   * our own depth buffer, so blocks hide each other
//   * cutout (alpha < 0.1 discarded), entity batches with their own textures, two passes (opaque, then translucent)
//   * the F9 test cube and the depth preview pip
// What differs: Unreal's scene depth. On D3D11 the plugin hooks OMSetRenderTargets to learn which depth texture the
// game binds. On OpenGL that would mean hooking Unreal's own GL calls, which this build does not do (the preload
// library only sees GLX). Until a depth source exists, blocks are drawn with our own depth test only: they hide
// each other, but not the game's own geometry. HN_GFX_NO_WORLD=1 turns the whole world layer off.
//
// The camera: on Windows hn_camera.txt holds offsets into the game's memory. Here HnLink writes the pose itself,
// every frame, to hn_camera_pose.txt ("x y z pitch yaw roll fov"), so nothing has to read another process's memory.
#include "hn_world.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "../../protocol/hn_shm_linux.h"
#include "../../protocol/hn_world.h"

namespace hnworld {
namespace {

LogFn logf = nullptr;
GLFns* g_gl = nullptr;
GLFns* const& gl = g_gl;      // the name the drawing code below uses
std::string g_dir;
std::string g_camFile, g_poseFile, g_cubeFile, g_statusFile;
bool g_disabled = false;
bool g_installed = false;
unsigned long long g_frame = 0;

// ---------------- camera ----------------
// hn_camera.txt: "<POV address> <loc offset> <rot offset> <fov offset> <grid offset>" (written by HnLink, same as
// Windows). Here only the grid offset is used from it; the pose comes from hn_camera_pose.txt.
struct Cam { float loc[3]; float rot[3]; float fov; };
float g_yOff = 0.0f;
unsigned long long g_camReads = 0;

bool readCam(Cam& c) {
    FILE* f = std::fopen(g_poseFile.c_str(), "r");
    if (!f) return false;
    char buf[256] = {};
    size_t n = std::fread(buf, 1, sizeof(buf) - 1, f);
    std::fclose(f);
    buf[n] = 0;
    return std::sscanf(buf, "%f %f %f %f %f %f %f", &c.loc[0], &c.loc[1], &c.loc[2], &c.rot[0], &c.rot[1], &c.rot[2], &c.fov) == 7;
}

// ---------------- control files (polled) ----------------
struct TestCube { bool on; float x, y, z, size; };
TestCube g_cube{};

void pollFiles() {
    char buf[256];
    if (FILE* f = std::fopen(g_camFile.c_str(), "r")) {
        unsigned long long base = 0;
        long long loc = 0, rot = 0, fov = 0;
        float yOff = 0.0f;
        size_t n = std::fread(buf, 1, sizeof(buf) - 1, f);
        buf[n] = 0;
        std::fclose(f);
        int got = std::sscanf(buf, "%llu %lld %lld %lld %f", &base, &loc, &rot, &fov, &yOff);
        if (got == 5 && yOff != g_yOff) {
            g_yOff = yOff;
            logf("grid offset %.1f uu", yOff);
        }
    }
    if (FILE* f = std::fopen(g_cubeFile.c_str(), "r")) {
        TestCube c{};
        int on = 0;
        size_t n = std::fread(buf, 1, sizeof(buf) - 1, f);
        buf[n] = 0;
        std::fclose(f);
        if (std::sscanf(buf, "%d %f %f %f %f", &on, &c.x, &c.y, &c.z, &c.size) >= 1) {
            c.on = on != 0;
            if (c.on != g_cube.on || c.x != g_cube.x || c.y != g_cube.y || c.z != g_cube.z)
                logf("test cube %s at (%.1f, %.1f, %.1f) size %.1f", c.on ? "ON" : "off", c.x, c.y, c.z, c.size);
            g_cube = c;
        }
    }
}

// ---------------- world channel ----------------
hn::Shm g_worldShm;
uint8_t* g_worldBase = nullptr;
bool g_worldFailed = false;
uint64_t g_meshSeq = ~0ull, g_atlasSeq = 0, g_entSeq = ~0ull;
GLuint g_meshVao = 0, g_meshVbo = 0, g_entVao = 0, g_entVbo = 0, g_atlasTex = 0;
uint32_t g_meshVerts = 0, g_atlasW = 0, g_atlasH = 0, g_entVerts = 0, g_entBatches = 0;
double g_entOrigin[3] = {};
unsigned long long g_meshUploads = 0, g_entUploads = 0;

// Entity textures: id -> GL texture. The table is append-only, so we upload each id once.
constexpr uint32_t kMaxTextureId = 2048;
GLuint g_tex[kMaxTextureId] = {};
uint32_t g_texSeen = 0;
hn::WorldBatch g_batches[hn::kWorldMaxBatches];

bool openWorld() {
    if (g_worldBase) return true;
    if (g_worldFailed) return false;
    const char* env = std::getenv("HN_GFX_WORLD_NAME");
    if (!g_worldShm.open(env && *env ? env : hn::worldMappingName(), hn::kWorldMappingBytes)) {
        g_worldFailed = true;
        logf("world channel: cannot open %s (Minecraft not running?)", hn::worldMappingName());
        return false;
    }
    g_worldBase = g_worldShm.base;
    auto* h = reinterpret_cast<hn::WorldHeader*>(g_worldBase);
    logf("world channel open (magic %08x version %u)", h->magic, h->version);
    return true;
}

// ---------------- shaders ----------------
const char* kWorldVS = R"(#version 330 core
layout(location = 0) in vec3 aPos;      // Minecraft blocks
layout(location = 1) in vec2 aUv;
layout(location = 2) in vec4 aColor;    // RGBA8, normalised
uniform vec4 camPos, camF, camR, camU, proj;   // Unreal units
uniform vec4 mc;                        // x = units per block, y = grid offset
uniform vec3 entOrigin;                 // entities: positions are relative to this
uniform int isEntity;
out vec2 vUv;
out vec4 vColor;
out float vDepth;                       // our depth test: distance (blocks), smaller is nearer
void main() {
    vec3 p = aPos + (isEntity == 1 ? entOrigin : vec3(0.0));
    // Minecraft (x, y, z) -> Unreal (x, z, y) * 84, minus the grid offset in height (not mirrored).
    vec3 w = vec3(p.x * mc.x, p.z * mc.x, p.y * mc.x - mc.y);
    vec3 d = w - camPos.xyz;
    float f = dot(d, camF.xyz), r = dot(d, camR.xyz), u = dot(d, camU.xyz);
    // Unreal's reversed Z with an infinite far plane: depth = near / distance, 1 at the near plane.
    gl_Position = vec4(r * proj.x, u * proj.y, proj.z, max(f, 0.001));
    vDepth = f / mc.x;                  // blocks, for our own depth buffer
    vUv = aUv;
    vColor = aColor;
}
)";

const char* kWorldFS = R"(#version 330 core
in vec2 vUv;
in vec4 vColor;
in float vDepth;
uniform sampler2D atlas;
uniform int useVertexColor;   // blocks: atlas * tint; entities: their own texture * tint
out vec4 fragColor;
void main() {
    vec4 t = texture(atlas, vUv);
    if (t.a < 0.1) discard;                     // cutout (glass, torches, leaves, unused skin parts)
    fragColor = useVertexColor == 1 ? vec4(t.rgb * vColor.rgb, t.a) : t;
}
)";

// The F9 test cube, drawn from gl_VertexID like the Windows build (checker faces, dark edges).
const char* kCubeVS = R"(#version 330 core
uniform vec4 camPos, camF, camR, camU, proj;
uniform vec4 cube;          // xyz = min corner, w = size (Unreal units)
out vec3 vN;
out vec2 vUv;
out float vDepth;
const vec3 C[8] = vec3[8](vec3(0,0,0), vec3(1,0,0), vec3(1,1,0), vec3(0,1,0),
                          vec3(0,0,1), vec3(1,0,1), vec3(1,1,1), vec3(0,1,1));
const int I[36] = int[36](0,2,1, 0,3,2,  4,5,6, 4,6,7,  0,1,5, 0,5,4,  2,3,7, 2,7,6,  1,2,6, 1,6,5,  3,0,4, 3,4,7);
const vec3 N[6] = vec3[6](vec3(0,0,-1), vec3(0,0,1), vec3(0,-1,0), vec3(0,1,0), vec3(1,0,0), vec3(-1,0,0));
void main() {
    vec3 p = C[I[gl_VertexID]];
    vec3 w = cube.xyz + p * cube.w;
    vec3 d = w - camPos.xyz;
    float f = dot(d, camF.xyz), r = dot(d, camR.xyz), u = dot(d, camU.xyz);
    gl_Position = vec4(r * proj.x, u * proj.y, proj.z, max(f, 0.001));
    vDepth = f;
    vN = N[gl_VertexID / 6];
    vUv = abs(vN.x) > 0.5 ? p.yz : (abs(vN.y) > 0.5 ? p.xz : p.xy);
}
)";

const char* kCubeFS = R"(#version 330 core
in vec3 vN;
in vec2 vUv;
in float vDepth;
out vec4 fragColor;
void main() {
    float shade = 0.55 + 0.45 * clamp(dot(vN, normalize(vec3(0.4, 0.3, 0.85))) * 0.5 + 0.5, 0.0, 1.0);
    ivec2 t = ivec2(floor(vUv * 4.0));
    vec3 col = ((t.x + t.y) & 1) == 1 ? vec3(1.0, 0.25, 0.85) : vec3(0.15, 0.95, 0.6);
    float edge = min(min(vUv.x, 1.0 - vUv.x), min(vUv.y, 1.0 - vUv.y));
    if (edge < 0.03) col = vec3(0.05);
    fragColor = vec4(col * shade, 1.0);
}
)";

GLuint g_meshProgram = 0, g_entProgram = 0, g_cubeProgram = 0;
GLint g_meshU[6], g_entU[6], g_cubeU[6];
bool g_pipeFailed = false, g_pipeReady = false;
GLuint g_ourFbo = 0, g_ourDepthTex = 0, g_ourDepthColor = 0;
uint32_t g_ourW = 0, g_ourH = 0;

GLuint buildProgram(const char* vs, const char* fs, const char* what, const char* const* uniforms, int n, GLint* locs) {
    GLuint v = gl->CreateShader(GL_VERTEX_SHADER);
    gl->ShaderSource(v, 1, &vs, nullptr);
    gl->CompileShader(v);
    GLint ok = 0;
    gl->GetShaderiv(v, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048] = {};
        gl->GetShaderInfoLog(v, sizeof(log) - 1, nullptr, log);
        logf("%s vertex shader failed: %s", what, log);
        return 0;
    }
    GLuint f = gl->CreateShader(GL_FRAGMENT_SHADER);
    gl->ShaderSource(f, 1, &fs, nullptr);
    gl->CompileShader(f);
    gl->GetShaderiv(f, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048] = {};
        gl->GetShaderInfoLog(f, sizeof(log) - 1, nullptr, log);
        logf("%s fragment shader failed: %s", what, log);
        gl->DeleteShader(v);
        return 0;
    }
    GLuint p = gl->CreateProgram();
    gl->AttachShader(p, v);
    gl->AttachShader(p, f);
    gl->LinkProgram(p);
    gl->DeleteShader(v);
    gl->DeleteShader(f);
    gl->GetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048] = {};
        gl->GetProgramInfoLog(p, sizeof(log) - 1, nullptr, log);
        logf("%s program failed: %s", what, log);
        gl->DeleteProgram(p);
        return 0;
    }
    for (int i = 0; i < n; ++i) locs[i] = gl->GetUniformLocation(p, uniforms[i]);
    return p;
}

bool ensurePipeline() {
    if (g_pipeReady) return true;
    if (g_pipeFailed) return false;
    g_pipeFailed = true;
    static const char* meshU[] = { "camPos", "camF", "camR", "camU", "proj", "mc" };
    static const char* entU[] = { "camPos", "camF", "camR", "camU", "proj", "mc" };
    static const char* cubeU[] = { "camPos", "camF", "camR", "camU", "proj", "cube" };
    g_meshProgram = buildProgram(kWorldVS, kWorldFS, "world mesh", meshU, 6, g_meshU);
    g_entProgram = buildProgram(kWorldVS, kWorldFS, "world entities", entU, 6, g_entU);
    g_cubeProgram = buildProgram(kCubeVS, kCubeFS, "test cube", cubeU, 6, g_cubeU);
    if (!g_meshProgram || !g_entProgram || !g_cubeProgram) return false;
    gl->GenVertexArrays(1, &g_meshVao);
    gl->GenBuffers(1, &g_meshVbo);
    gl->GenVertexArrays(1, &g_entVao);
    gl->GenBuffers(1, &g_entVbo);
    glGenTextures(1, &g_atlasTex);
    g_pipeFailed = false;
    g_pipeReady = true;
    logf("world pipeline ready");
    return true;
}

void uploadMesh() {
    auto* h = reinterpret_cast<hn::WorldHeader*>(g_worldBase);
    uint64_t seq = std::atomic_ref<uint64_t>(h->meshSeq).load(std::memory_order_acquire);
    if (seq == g_meshSeq) return;
    uint32_t slot = hn::worldAcquire(h);
    if (slot == hn::kWorldNone) return;
    uint32_t count = h->vertexCount[slot];
    if (count > hn::kWorldMaxVerts) count = 0;
    if (count > 0) {
        gl->BindBuffer(GL_ARRAY_BUFFER, g_meshVbo);
        gl->BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)count * sizeof(hn::WorldVertex), hn::worldSlot(g_worldBase, slot), GL_STREAM_DRAW);
        gl->BindVertexArray(g_meshVao);
        gl->BindBuffer(GL_ARRAY_BUFFER, g_meshVbo);
        const GLsizei stride = sizeof(hn::WorldVertex);
        gl->VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (void*)0);
        gl->EnableVertexAttribArray(0);
        gl->VertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, stride, (void*)(3 * sizeof(float)));
        gl->EnableVertexAttribArray(1);
        gl->VertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, (void*)(5 * sizeof(float)));
        gl->EnableVertexAttribArray(2);
        gl->BindVertexArray(0);
    }
    hn::worldRelease(h);
    g_meshSeq = seq;
    g_meshVerts = count;
    if (++g_meshUploads <= 3 || g_meshUploads % 50 == 0) logf("world mesh uploaded: %u triangles (seq %llu)", count / 3, (unsigned long long)seq);
}

void uploadAtlas() {
    auto* h = reinterpret_cast<hn::WorldHeader*>(g_worldBase);
    uint64_t seq = std::atomic_ref<uint64_t>(h->atlasSeq).load(std::memory_order_acquire);
    if (seq == g_atlasSeq || h->atlasW == 0 || h->atlasH == 0 || h->atlasW > hn::kWorldAtlasMax || h->atlasH > hn::kWorldAtlasMax) return;
    g_atlasSeq = seq;
    g_atlasW = h->atlasW;
    g_atlasH = h->atlasH;
    gl->ActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, g_atlasTex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)g_atlasW, (GLsizei)g_atlasH, 0, GL_RGBA, GL_UNSIGNED_BYTE, hn::worldAtlas(g_worldBase));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);     // Minecraft's own look: crisp texels
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    logf("block atlas %ux%u uploaded (seq %llu)", g_atlasW, g_atlasH, (unsigned long long)seq);
}

void uploadEntities() {
    auto* h = reinterpret_cast<hn::WorldHeader*>(g_worldBase);
    uint64_t seq = std::atomic_ref<uint64_t>(h->entSeq).load(std::memory_order_acquire);
    if (seq == g_entSeq) return;
    uint32_t slot = hn::worldAcquireCtl(h->entCtl);
    if (slot == hn::kWorldNone) return;
    uint32_t nb = h->entBatchCount[slot], nv = h->entVertexCount[slot];
    if (nb > hn::kWorldMaxBatches || nv > hn::kWorldEntMaxVerts) nb = nv = 0;
    if (nv > 0) {
        gl->BindBuffer(GL_ARRAY_BUFFER, g_entVbo);
        gl->BufferData(GL_ARRAY_BUFFER, (GLsizeiptr)nv * sizeof(hn::WorldVertex), hn::worldEntVerts(g_worldBase, slot), GL_STREAM_DRAW);
        gl->BindVertexArray(g_entVao);
        gl->BindBuffer(GL_ARRAY_BUFFER, g_entVbo);
        const GLsizei stride = sizeof(hn::WorldVertex);
        gl->VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (void*)0);
        gl->EnableVertexAttribArray(0);
        gl->VertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, stride, (void*)(3 * sizeof(float)));
        gl->EnableVertexAttribArray(1);
        gl->VertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, (void*)(5 * sizeof(float)));
        gl->EnableVertexAttribArray(2);
        gl->BindVertexArray(0);
    }
    if (nb > 0) std::memcpy(g_batches, hn::worldEntBatches(g_worldBase, slot), size_t(nb) * sizeof(hn::WorldBatch));
    for (int i = 0; i < 3; ++i) g_entOrigin[i] = h->entOrigin[slot][i];
    hn::worldReleaseCtl(h->entCtl);
    g_entSeq = seq;
    g_entBatches = nb;
    g_entVerts = nv;
    if (++g_entUploads == 1 || g_entUploads % 3600 == 0) logf("entities: %u batch(es), %u triangles (update %llu)", nb, nv / 3, g_entUploads);
}

// Entity textures (world channel v2): each id is uploaded once, as it first appears.
void uploadTextures() {
    auto* h = reinterpret_cast<hn::WorldHeader*>(g_worldBase);
    uint32_t n = std::atomic_ref<uint32_t>(h->texCount).load(std::memory_order_acquire);
    if (n > hn::kWorldMaxTextures) n = hn::kWorldMaxTextures;
    const hn::WorldTexture* table = hn::worldTextures(g_worldBase);
    for (; g_texSeen < n; ++g_texSeen) {
        hn::WorldTexture t = table[g_texSeen];
        if (t.id == 0 || t.id >= kMaxTextureId || t.width == 0 || t.height == 0 || t.width > 8192 || t.height > 8192 ||
            size_t(t.offset) + size_t(t.width) * t.height * 4 > hn::kWorldTexHeapBytes) {
            logf("texture entry %u invalid (id %u %ux%u)", g_texSeen, t.id, t.width, t.height);
            continue;
        }
        if (!g_tex[t.id]) glGenTextures(1, &g_tex[t.id]);
        gl->ActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, g_tex[t.id]);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)t.width, (GLsizei)t.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, hn::worldTexHeap(g_worldBase) + t.offset);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        logf("texture id %u uploaded (%ux%u)", t.id, t.width, t.height);
    }
}

// Our own depth buffer: the back buffer's depth may be Unreal's and we must not rely on its contents.
bool ensureOurTarget(uint32_t w, uint32_t h) {
    if (g_ourFbo && g_ourW == w && g_ourH == h) return true;
    if (g_ourDepthTex) glDeleteTextures(1, &g_ourDepthTex);
    if (g_ourDepthColor) glDeleteTextures(1, &g_ourDepthColor);
    if (g_ourFbo) glDeleteFramebuffers(1, &g_ourFbo);
    g_ourFbo = g_ourDepthTex = g_ourDepthColor = 0;
    glGenFramebuffers(1, &g_ourFbo);
    gl->BindFramebuffer(GL_FRAMEBUFFER, g_ourFbo);
    glGenTextures(1, &g_ourDepthColor);
    glBindTexture(GL_TEXTURE_2D, g_ourDepthColor);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)w, (GLsizei)h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_ourDepthColor, 0);
    glGenTextures(1, &g_ourDepthTex);
    glBindTexture(GL_TEXTURE_2D, g_ourDepthTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, (GLsizei)w, (GLsizei)h, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, g_ourDepthTex, 0);
    bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    gl->BindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!ok) {
        logf("world layer: off-screen target %ux%u failed", w, h);
        return false;
    }
    g_ourW = w;
    g_ourH = h;
    return true;
}

// Camera basis, exactly as hn_world.cpp computes it (Unreal FRotationMatrix, degrees: pitch, yaw, roll).
void cameraUniforms(const Cam& cam, uint32_t w, uint32_t h, float* pos, float* f, float* r, float* u, float* proj) {
    const float d2r = 3.14159265f / 180.0f;
    float sp = std::sin(cam.rot[0] * d2r), cp = std::cos(cam.rot[0] * d2r);
    float sy = std::sin(cam.rot[1] * d2r), cy = std::cos(cam.rot[1] * d2r);
    float sr = std::sin(cam.rot[2] * d2r), cr = std::cos(cam.rot[2] * d2r);
    float F[3] = { cp * cy, cp * sy, sp };
    float R[3] = { sr * sp * cy - cr * sy, sr * sp * sy + cr * cy, -sr * cp };
    float U[3] = { -(cr * sp * cy + sr * sy), cy * sr - cr * sp * sy, cr * cp };
    float t = 1.0f / std::tan(cam.fov * 0.5f * d2r);
    for (int i = 0; i < 3; ++i) {
        pos[i] = cam.loc[i];
        f[i] = F[i];
        r[i] = R[i];
        u[i] = U[i];
    }
    proj[0] = t;
    proj[1] = t * (float)w / (float)h;
    proj[2] = 10.0f;      // Unreal's near plane (GNearClippingPlane)
}

void setCamera(GLint* locs, const float* pos, const float* f, const float* r, const float* u, const float* proj) {
    glUniform4f(locs[0], pos[0], pos[1], pos[2], 0);
    glUniform4f(locs[1], f[0], f[1], f[2], 0);
    glUniform4f(locs[2], r[0], r[1], r[2], 0);
    glUniform4f(locs[3], u[0], u[1], u[2], 0);
    glUniform4f(locs[4], proj[0], proj[1], proj[2], 0);
}

void writeStatus() {
    FILE* f = std::fopen(g_statusFile.c_str(), "w");
    if (!f) return;
    std::fprintf(f, "%llu %u %d\n", g_frame, g_meshVerts, 0);   // third field: scene depth available (none yet)
    std::fclose(f);
}

}  // namespace

void install(GLFns* gl, const char* exeDir, LogFn log) {
    if (g_installed) return;
    g_installed = true;
    g_gl = gl;
    logf = log;
    g_dir = exeDir && *exeDir ? exeDir : "";
    if (!g_dir.empty() && g_dir.back() != '/') g_dir += '/';
    g_camFile = g_dir + "hn_camera.txt";
    g_poseFile = g_dir + "hn_camera_pose.txt";
    g_cubeFile = g_dir + "hn_testcube.txt";
    g_statusFile = g_dir + "hn_world_status.txt";
    const char* off = std::getenv("HN_GFX_NO_WORLD");
    if (off && *off && *off != '0') {
        g_disabled = true;
        logf("world layer off (HN_GFX_NO_WORLD)");
    }
}

void releaseAll() {
    if (g_gl) {
        if (g_meshVbo) gl->DeleteBuffers(1, &g_meshVbo);
        if (g_entVbo) gl->DeleteBuffers(1, &g_entVbo);
        if (g_meshVao) gl->DeleteVertexArrays(1, &g_meshVao);
        if (g_entVao) gl->DeleteVertexArrays(1, &g_entVao);
        for (uint32_t i = 0; i < kMaxTextureId; ++i) if (g_tex[i]) glDeleteTextures(1, &g_tex[i]);
        std::memset(g_tex, 0, sizeof(g_tex));
    }
    g_texSeen = 0;
    g_meshVbo = g_entVbo = g_meshVao = g_entVao = 0;
    g_meshVerts = g_entVerts = g_entBatches = 0;
    g_meshSeq = ~0ull;
    g_entSeq = ~0ull;
    g_atlasSeq = 0;
}

void draw(GLFns* glPtr, unsigned w, unsigned h) {
    (void)glPtr;   // the table comes from hn_gfx (glFns()); the parameter only matches the Windows signature
    if (g_disabled || !g_installed || !g_gl || w == 0 || h == 0) return;
    ++g_frame;
    if (g_frame == 1 || g_frame % 30 == 0) pollFiles();
    if (!openWorld()) return;
    auto* wh = reinterpret_cast<hn::WorldHeader*>(g_worldBase);
    if (wh->magic != hn::kWorldMagic || wh->version != hn::kWorldVersion) return;
    uploadAtlas();
    uploadMesh();
    uploadTextures();
    uploadEntities();

    bool wantMesh = g_meshVerts > 0 && g_atlasTex != 0;
    bool wantEnt = g_entBatches > 0 && g_entVerts > 0;
    if (!(g_cube.on || wantMesh || wantEnt)) {
        if (g_frame % 60 == 0) writeStatus();
        return;
    }
    Cam cam;
    if (!readCam(cam)) {
        if (g_frame % 300 == 0) logf("world layer: no camera pose yet (hn_camera_pose.txt missing); blocks not drawn");
        return;
    }
    if (!(cam.fov > 5.0f && cam.fov < 170.0f) || !std::isfinite(cam.loc[0]) || !std::isfinite(cam.rot[1])) return;
    if (++g_camReads == 1) logf("camera: (%.1f, %.1f, %.1f) pitch %.1f yaw %.1f roll %.1f fov %.1f", cam.loc[0], cam.loc[1], cam.loc[2],
                                cam.rot[0], cam.rot[1], cam.rot[2], cam.fov);
    if (!ensurePipeline()) return;

    float pos[3], f[3], r[3], u[3], proj[3];
    cameraUniforms(cam, w, h, pos, f, r, u, proj);
    float mc[2] = { 84.0f, g_yOff };

    // GL state: saved by hn_gfx_linux.cpp around the whole overlay, but the world layer runs before it, so save here.
    GLint prevFbo = 0, prevProgram = 0, prevVao = 0, prevActive = 0, prevTex = 0, prevViewport[4];
    GLboolean prevBlend = glIsEnabled(GL_BLEND), prevDepth = glIsEnabled(GL_DEPTH_TEST), prevCull = glIsEnabled(GL_CULL_FACE);
    GLboolean prevScissor = glIsEnabled(GL_SCISSOR_TEST), prevDepthMask = GL_TRUE;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
    glGetIntegerv(GL_CURRENT_PROGRAM, &prevProgram);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prevVao);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &prevActive);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
    glGetIntegerv(GL_VIEWPORT, prevViewport);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &prevDepthMask);

    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    glViewport(0, 0, (GLsizei)w, (GLsizei)h);
    gl->ActiveTexture(GL_TEXTURE0);

    // 1. Our depth buffer, with the blocks and entities in it.
    if ((wantMesh || wantEnt) && ensureOurTarget(w, h)) {
        gl->BindFramebuffer(GL_FRAMEBUFFER, g_ourFbo);
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_BLEND);
        if (gl->BlendFuncSeparate) gl->BlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        else glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        if (wantMesh) {
            gl->UseProgram(g_meshProgram);
            setCamera(g_meshU, pos, f, r, u, proj);
            glUniform4f(g_meshU[5], mc[0], mc[1], 0, 0);
            glBindTexture(GL_TEXTURE_2D, g_atlasTex);
            glBindVertexArray(g_meshVao);
            glDrawArrays(GL_TRIANGLES, 0, (GLsizei)g_meshVerts);
        }
        if (wantEnt) {
            gl->UseProgram(g_entProgram);
            setCamera(g_entU, pos, f, r, u, proj);
            glUniform4f(g_entU[5], mc[0], mc[1], 0, 0);
            glUniform3f(gl->GetUniformLocation(g_entProgram, "entOrigin"), (float)g_entOrigin[0], (float)g_entOrigin[1], (float)g_entOrigin[2]);
            glBindVertexArray(g_entVao);
            // Cutout first, then translucent: blended, but still writing depth, like Minecraft's entity_translucent.
            for (int pass = 0; pass < 2; ++pass) {
                for (uint32_t i = 0; i < g_entBatches; ++i) {
                    const hn::WorldBatch& b = g_batches[i];
                    if ((int)(b.flags & 1) != pass || b.count == 0 || size_t(b.first) + b.count > g_entVerts) continue;
                    GLuint tex = b.texture == 0 ? g_atlasTex : (b.texture < kMaxTextureId ? g_tex[b.texture] : 0);
                    if (!tex) continue;
                    glBindTexture(GL_TEXTURE_2D, tex);
                    glDrawArrays(GL_TRIANGLES, (GLint)b.first, (GLsizei)b.count);
                }
            }
        }
        // 2. Blit that layer into the game's back buffer (premultiplied, as the layer was drawn over a transparent
        //    clear). The blocks keep their own depth, so they hide each other; the game's geometry is not tested
        //    against yet (no scene depth source on this build).
        gl->BindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
        gl->BindFramebuffer(GL_READ_FRAMEBUFFER, g_ourFbo);
        gl->BindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)prevFbo);
        gl->BlitFramebuffer(0, 0, (GLint)w, (GLint)h, 0, 0, (GLint)w, (GLint)h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        gl->BindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
    }

    // 3. The F9 test cube, straight into the game's frame.
    if (g_cube.on) {
        gl->UseProgram(g_cubeProgram);
        setCamera(g_cubeU, pos, f, r, u, proj);
        glUniform4f(g_cubeU[5], g_cube.x, g_cube.y, g_cube.z, g_cube.size);
        glBindVertexArray(g_meshVao);
        glDrawArrays(GL_TRIANGLES, 0, 36);
    }

    // Put the game's state back.
    glUseProgram((GLuint)prevProgram);
    if (gl->BindVertexArray) gl->BindVertexArray((GLuint)prevVao);
    gl->ActiveTexture((GLenum)prevActive);
    glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex);
    gl->BindFramebuffer(GL_FRAMEBUFFER, (GLuint)prevFbo);
    glViewport(prevViewport[0], prevViewport[1], prevViewport[2], prevViewport[3]);
    glDepthMask(prevDepthMask);
    if (prevBlend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
    if (prevDepth) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    if (prevCull) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
    if (prevScissor) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);

    std::atomic_ref<uint64_t>(wh->hostFrames).fetch_add(1, std::memory_order_relaxed);
    std::atomic_ref<uint32_t>(wh->hostVertsDrawn).store(wantMesh ? g_meshVerts : 0, std::memory_order_relaxed);
    if (g_frame % 60 == 0) writeStatus();
}

void endFrame() {}

}  // namespace hnworld
