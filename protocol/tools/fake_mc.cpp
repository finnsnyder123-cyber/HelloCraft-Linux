// fake_mc.cpp - stands in for the Fabric mod. Runs at 20 Hz like Minecraft ticks:
// mirrors HostState into McState (converted to MC coordinates), acks teleports,
// answers commands with events, keeps a heartbeat. Exits when the host goes quiet.
#include <chrono>
#include <cstdio>
#include <thread>

#include "../hn_coords.h"
#include "../hn_shm.h"

using namespace hn;

// The three platform calls this tool needs (Windows and Linux).
#ifdef _WIN32
#define HN_PID() ((unsigned long)GetCurrentProcessId())
#define HN_NOW() GetTickCount64()
#define HN_SLEEP(ms) Sleep(ms)
#else
#define HN_PID() ((unsigned long)getpid())
#define HN_NOW() hn_nowMs()
#define HN_SLEEP(ms) std::this_thread::sleep_for(std::chrono::milliseconds(ms))
static unsigned long long hn_nowMs() {
    using namespace std::chrono;
    return (unsigned long long)duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
#endif

int main(int argc, char** argv) {
    const char* name = argc > 1 ? argv[1] : mappingName();
    Mapping map;
    if (!map.open(name)) { std::printf("fake_mc: cannot open mapping\n"); return 2; }
    map.header()->mcPid = (uint32_t)HN_PID();
    std::printf("fake_mc: up (pid %lu, created mapping: %d)\n", HN_PID(), map.created);

    Ring cmds = cmdRing(map), events = eventRing(map);
    McState mc{};
    uint64_t tick = 0, handled = 0;
    unsigned long long start = HN_NOW();
    bool sawHost = false;

    for (;;) {
        unsigned long long now = HN_NOW();
        map.header()->mcHeartbeatMs = now;

        HostState hs;
        if (seqRead(map.hostState(), hs) && (hs.flags & kHostInGame)) {
            Vec3d p = hostToMc(hs.posX, hs.posY, hs.posZ);
            mc.x = p.x; mc.y = p.y; mc.z = p.z;
            mc.yaw = (float)hostYawToMc(hs.yaw);
            mc.flags = kMcInWorld | kMcDriving;
            mc.teleportAck = hs.teleportSeq;
        }
        Message m;
        while (cmds.pop(m)) {
            ++handled;
            Message ev{}; ev.type = kEvBlockChange; ev.a = m.a; ev.b = m.b; ev.c = m.c;
            ev.d = (m.type == kCmdPlaceBlock) ? m.d : kBlockAir; ev.seq = (uint32_t)handled;
            events.push(ev);
        }
        mc.tickCounter = ++tick;
        seqWrite(map.mcState(), mc);

        unsigned long long hb = map.header()->hostHeartbeatMs;
        if (hb) sawHost = true;
        if (sawHost && now - hb > 2000) { std::printf("fake_mc: host heartbeat lost, exiting (%llu ticks, %llu commands)\n", (unsigned long long)tick, (unsigned long long)handled); break; }
        if (!sawHost && now - start > 20000) { std::printf("fake_mc: no host after 20s, exiting\n"); break; }
        HN_SLEEP(50);
    }
    map.close();
    return 0;
}
