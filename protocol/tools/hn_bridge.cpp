// hn_bridge.cpp - the host side of the link. UE4SS Lua cannot map shared memory, so
// the Lua mod talks to this process over two pipes and this process owns the
// shared mapping.
//
//   Lua --writes--> \\.\pipe\hnmc_to_bridge   (text lines)      Linux: the Unix socket $XDG_RUNTIME_DIR/hellocraft/hnmc_to_bridge
//   Lua <--reads--- \\.\pipe\hnmc_from_bridge (text lines)      Linux: the Unix socket $XDG_RUNTIME_DIR/hellocraft/hnmc_from_bridge
//
// Lines from Lua:
//   C <type> <a> <b> <c> <d>                       a host->MC command
//   S <flags> <tp> <world> <x> <y> <z> <yaw> <pitch> <onGround> <secs>   host state; triggers a reply
// Reply to every S (events first, then exactly one M line):
//   E <type> <a> <b> <c> <d>                       an MC->host event
//   M <flags> <x> <y> <z> <yaw> <pitch> <tpAck> <slot> <tick>            MC state
//
// Usage: hn_bridge [mappingName] [pipePrefix] [--sessions N]
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

#include "../hn_shm.h"
#include "hn_pipe.h"

using namespace hn;

static void sleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
static unsigned long long nowMs() {
    using namespace std::chrono;
    return (unsigned long long)duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

int main(int argc, char** argv) {
    const char* mapName = argc > 1 ? argv[1] : mappingName();
    std::string prefix = argc > 2 ? argv[2] : "hnmc";
    std::string pipeIn = prefix + "_to_bridge", pipeOut = prefix + "_from_bridge";
    // Test hook: exit after N sessions (0 = run forever).
    int maxSessions = (argc > 4 && std::strcmp(argv[3], "--sessions") == 0) ? std::atoi(argv[4]) : 0, sessions = 0;
    if (maxSessions <= 0) maxSessions = 1 << 30;

    Mapping map;
    if (!map.open(mapName)) { std::printf("bridge: cannot open mapping\n"); return 2; }
    map.header()->hostPid = (uint32_t)hnpipe::pid();
    Ring cmds = cmdRing(map), events = eventRing(map);

    hnpipe::Listener in, out;
    if (!in.listen(pipeIn, true) || !out.listen(pipeOut, false)) { std::printf("bridge: cannot create pipes (%s, %s)\n", pipeIn.c_str(), pipeOut.c_str()); return 3; }

    std::printf("bridge: up (mapping %s, pipes %s*), waiting for Lua...\n", mapName, prefix.c_str());
    std::fflush(stdout);

    for (;;) {
        // Fresh pipe instances for every session. A disconnected instance is not listening until the next
        // accept() (Windows: ConnectNamedPipe), and the Lua side opens both pipes back to back, so reusing
        // instances deadlocks.
        if (!in.accept()) { sleepMs(100); continue; }
        if (!out.accept()) { in.disconnect(); sleepMs(100); continue; }
        std::printf("bridge: Lua connected\n"); std::fflush(stdout);

        std::string buf;
        unsigned long long samples = 0, cmdCount = 0, evCount = 0;
        bool alive = true;
        while (alive) {
            char chunk[4096];
            long n = in.conn().read(chunk, sizeof(chunk));
            if (n <= 0) break;  // Lua closed the pipe
            buf.append(chunk, (size_t)n);

            size_t nl;
            while ((nl = buf.find('\n')) != std::string::npos) {
                std::string line = buf.substr(0, nl);
                buf.erase(0, nl + 1);
                if (line.empty()) continue;

                if (line[0] == 'C') {
                    unsigned type; int a, b, c, d;
                    if (std::sscanf(line.c_str(), "C %u %d %d %d %d", &type, &a, &b, &c, &d) == 5) {
                        Message m{}; m.type = type; m.a = a; m.b = b; m.c = c; m.d = d; m.seq = (uint32_t)++cmdCount;
                        cmds.push(m);
                    }
                } else if (line[0] == 'S') {
                    HostState hs{};
                    unsigned flags, tp, world; int ground; double secs;
                    float yaw, pitch;
                    if (std::sscanf(line.c_str(), "S %u %u %u %lf %lf %lf %f %f %d %lf", &flags, &tp, &world,
                                    &hs.posX, &hs.posY, &hs.posZ, &yaw, &pitch, &ground, &secs) != 10) continue;
                    hs.flags = flags; hs.teleportSeq = tp; hs.worldId = world;
                    hs.yaw = yaw; hs.pitch = pitch; hs.onGround = ground != 0; hs.gameSeconds = (float)secs;
                    seqWrite(map.hostState(), hs);
                    map.header()->hostHeartbeatMs = nowMs();
                    ++samples;

                    std::string reply;
                    char tmp[256];
                    Message ev;
                    while (events.pop(ev)) {
                        std::snprintf(tmp, sizeof(tmp), "E %u %d %d %d %d\n", ev.type, ev.a, ev.b, ev.c, ev.d);
                        reply += tmp; ++evCount;
                    }
                    // The last CLEAN McState: if Minecraft is mid-write for too long, resend that rather than garbage.
                    static McState lastMs{};
                    seqRead(map.mcState(), lastMs);
                    const McState& ms = lastMs;
                    std::snprintf(tmp, sizeof(tmp), "M %u %.6f %.6f %.6f %.3f %.3f %u %u %llu %.4f %.4f %.4f %.4f %.3f %.3f %.3f\n", ms.flags, ms.x, ms.y, ms.z,
                                  ms.yaw, ms.pitch, ms.teleportAck, ms.hotbarSlot, (unsigned long long)ms.tickCounter, ms.eyeHeight,
                                  ms.camDX, ms.camDY, ms.camDZ, ms.camYaw, ms.camPitch, ms.camFov);
                    reply += tmp;
                    if (!out.conn().write(reply.data(), reply.size())) { alive = false; break; }
                }
            }
        }
        std::printf("bridge: Lua disconnected (%llu samples, %llu commands, %llu events)\n", samples, cmdCount, evCount);
        std::fflush(stdout);
        in.disconnect();
        out.disconnect();
        // No more heartbeats now, so the Minecraft side notices the host is gone.
        if (++sessions >= maxSessions) break;
    }
    map.close();
    return 0;
}
