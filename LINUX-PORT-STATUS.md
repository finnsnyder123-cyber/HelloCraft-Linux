# HelloCraft on Linux - port status

This is the Linux port of HelloCraft (the Hello Neighbor <-> Minecraft bridge). The Windows build is
untouched: every change is behind `#ifdef _WIN32` or has a Windows path that still compiles with MSVC.

## Done and checked here

| Area | Files | State |
|---|---|---|
| Platform layer | `protocol/hn_platform.h` | runtime folder `$XDG_RUNTIME_DIR/hellocraft` (0700, else `/tmp/hellocraft`), pipe name resolution |
| Shared memory | `protocol/hn_shm_linux.h`, `protocol/hn_shm.h` | Linux `shm_open`/`mmap`/`ftruncate`; same binary layout as Windows |
| Overlay / world / protocol headers | `hn_overlay.h`, `hn_world.h`, `hn_protocol.h` | use the platform layer |
| Bridge process | `protocol/tools/hn_bridge.cpp`, `hn_pipe.h` | POSIX sockets + `std::chrono`; listen socket survives a client disconnect |
| Test tools | `protocol/tools/{pipe_sim,fake_mc,fake_host,layout_dump}.cpp` | cross-platform, no Win32 calls left |
| Build/run scripts | `protocol/*.sh` | Linux twins of the `.bat` files |
| Fabric mod | `fabric-mod/.../link/{Posix,SharedMemory,OverlayLink,WorldLink,McLink,Layout}.java` | Java FFM calls to libc instead of Win32; `Win32.java` deleted; Java side compiles (only `HnItems` comes from the rest of the mod) |
| UE4SS Lua mod | `ue4ss-mods/HnLink/Scripts/main.lua` | no longer opens `\\.\pipe\...`: a small Python 3 helper (written next to the sockets) bridges the Unix sockets to Lua's stdio. Compiles under Lua 5.4 (`lua5.4 -e "assert(loadfile(...))"`). |

## Not done yet

1. **`native/hn_gfx/`** (`hn_gfx.cpp`, `hn_input.cpp`, `hn_world.cpp`) is still D3D11 + Win32. It needs an OpenGL 3.3 +
   X11 (or GLFW) port: window subclassing -> X11 event selection, `IDXGISwapChain` present -> GLX swap,
   named-pipe reads -> `hn_pipe.h` connect. This is the largest remaining piece (~1800 lines).
2. **C++ compilation could not be verified on this machine**: g++ 16.1.1 is installed but the system C library
   headers (`/usr/include/features.h`, `/usr/include/x86_64-linux-gnu`) are missing, so no C++ file compiles here.
   Install the development headers (`sudo pacman -S glibc base-devel` on SteamOS) and then run
   `protocol/build_tests.sh` and `protocol/run_bridge_test.sh` to prove the protocol layer.
3. **Lua socket helper is untested in game**: its Python half compiles (`py_compile`) and the Lua half compiles
   under Lua 5.4, but the end-to-end handshake was not run (the local test harness needs a C++ bridge to compile).
4. Repo not created/pushed yet.

## How the Linux pieces fit

```
Hello Neighbor (UE4SS) --main.lua-- python3 helper --unix socket--> hn_bridge <--unix socket-- hn_gfx
                                        |                              |
                                        +---- shared memory (protocol/hn_shm.h) ----+
                                                                                    |
Minecraft (Fabric)  ---------------- shared memory + Posix.java ------------------- +
```

Socket/mapping names on Linux: `$XDG_RUNTIME_DIR/hellocraft/hnmc_to_bridge`,
`.../hnmc_from_bridge`, and one file per mapping (`HelloNeighborMC_v0`, `_overlay_v0`, `_world_v2`),
with `Local\` turned into a `~` in the file name.
