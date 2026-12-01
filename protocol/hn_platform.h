// hn_platform.h - the one place the protocol headers know about the operating system.
//
// Windows keeps its named objects in a per-session namespace: "Local\\HelloNeighborMC_v0" is a file
// mapping, "\\.\pipe\hnmc_to_bridge" a named pipe. Linux has no such namespace. Both are emulated by
// the small helper process in protocol/tools/hn_shm_server.cpp:
//
//   shared memory:  a file in $XDG_RUNTIME_DIR (or /dev/shm) whose NAME is the mapping name with the
//                   slashes and backslashes turned into '~' - every process that opens the same
//                   mapping name therefore opens the same file, and it vanishes with the session.
//   pipes:          a Unix socket in the same folder; a line-based text protocol, so the bridge, the
//                   Lua mod and hn_gfx talk to it exactly as they would to a named pipe.
//
// This header gives the rest of the code the names to use and nothing else; hn_platform.cpp (the
// native plugins) and HnPlatform.java (the Minecraft mod) implement the two sides.
#pragma once
#include <cstdlib>
#include <cstring>

namespace hn {

#ifdef _WIN32
inline const char* mappingName() { return "Local\\HelloNeighborMC_v0"; }
inline const char* overlayMappingName() { return "Local\\HelloNeighborMC_overlay_v0"; }
inline const char* worldMappingName() { return "Local\\HelloNeighborMC_world_v2"; }
inline const char* pipeToBridge() { return "\\\\.\\pipe\\hnmc_to_bridge"; }
inline const char* pipeFromBridge() { return "\\\\.\\pipe\\hnmc_from_bridge"; }
#else
// "$HNCRAFT_RUNTIME_DIR" if set, else "$XDG_RUNTIME_DIR/hellocraft/" (a 0700 folder, so the names cannot be
// squatted by another user).
inline const char* runtimeDir() {
    static char dir[512];
    if (!dir[0]) {
        // HNCRAFT_RUNTIME_DIR wins: the bridge is started inside Proton's prefix (XDG_RUNTIME_DIR there is Proton's
        // own), while the game runs on the host and cannot see that folder. start_mod.sh sets both to one folder.
        const char* base = std::getenv("HNCRAFT_RUNTIME_DIR");
        if (!base || !*base) base = std::getenv("XDG_RUNTIME_DIR");
        if (!base || !*base) base = "/tmp";
        std::snprintf(dir, sizeof(dir), "%s/hellocraft", base);
    }
    return dir;
}
// The mapping names as file names inside runtimeDir(): "Local\\Foo" -> "Local~Foo".
inline const char* fileName(const char* mapping) {
    static char names[8][128];
    static int next = 0;
    char* out = names[next++ & 7];
    size_t i = 0;
    for (; mapping[i] && i < 127; ++i) out[i] = (mapping[i] == '\\' || mapping[i] == '/') ? '~' : mapping[i];
    out[i] = 0;
    return out;
}
inline const char* mappingName() { return "Local\\HelloNeighborMC_v0"; }
inline const char* overlayMappingName() { return "Local\\HelloNeighborMC_overlay_v0"; }
inline const char* worldMappingName() { return "Local\\HelloNeighborMC_world_v2"; }
inline const char* pipeToBridge() { return "hnmc_to_bridge"; }
inline const char* pipeFromBridge() { return "hnmc_from_bridge"; }
#endif

}  // namespace hn
