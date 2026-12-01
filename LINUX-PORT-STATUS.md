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

## hn_gfx on Linux (OpenGL + X11)

The Windows plugin (`native/hn_gfx/hn_gfx.cpp` + `hn_input.cpp` + `hn_world.cpp`, D3D11 + Win32) has a Linux twin. The
game and Unreal's libraries are not patched; a small `LD_PRELOAD` library hands the plugin the game's GLX calls.

| Piece | File | What it does |
|---|---|---|
| Preload shim | `native/hn_gfx/hn_preload.c` | forwards `glXMakeCurrent`, `glXChooseFBConfig`, `glXGetFBConfigAttrib`, `glXGetVisualFromFBConfig`, `glXGetProcAddress[ARB]`; hooks `glXSwapBuffers`; `dlopen`s `hn_gfx.so` on the first real context |
| Overlay | `native/hn_gfx/hn_gfx_linux.cpp` | own GL function table, GLSL 330 full-screen triangle (premultiplied alpha, bottom-up rows, hand-drawn cursor), state save/restore, overlay mapping open + version check, upload straight from shm |
| Input | `native/hn_gfx/hn_input_linux.cpp` | XInput2 raw events on the root window, HID keycodes, cursor visibility tied to Minecraft's screen |
| Taps | `native/hn_gfx/hn_taps_linux.cpp` | Minecraft's use/apply/throw and hotbar taps -> real X key/mouse events through XTEST, following `hn_keys.txt` |
| World | `native/hn_gfx/hn_world_gl.cpp` | blocks + entities from the world channel, own FBO/depth, atlas + per-id entity textures, F9 test cube, camera from `hn_camera_pose.txt` |
| Build | `native/hn_gfx/build_linux.sh` | `build/hn_gfx.so` and `build/hn_preload.so` |
| Test | `native/hn_gfx/tests/{harness_linux.cpp,run_harness.sh}` | a pretend game window + pretend Minecraft, checks the overlay is blended into the frame |
| Start | `scripts/start_mod.sh` | bridge + game with `LD_PRELOAD`, logs next to the game binary |

**The one architectural difference:** Unreal's scene depth. The Windows plugin hooks `OMSetRenderTargets` to learn which
depth texture the game binds, so blocks hide behind the game's walls. That needs Unreal's own GL calls, which this port
does not hook (the preload only sees GLX). Until a depth source exists the blocks are drawn into their own
depth buffer and blitted into the frame: they hide each other, but not the game's geometry. `HN_GFX_NO_WORLD=1` turns
the layer off entirely. The camera pose is read from `hn_camera_pose.txt` (written by HnLink) instead of the game's
memory, which Linux cannot read the Windows way.

## Running it: Proton, because the game has no Linux build

Hello Neighbor's Steam listing (appid 521890) is Windows-only - there is no native Linux binary. So on Linux the game
runs under Proton, and the port is arranged around that:

| Piece | File | What it does |
|---|---|---|
| Proton launcher | `scripts/start_proton.sh` | finds the game and a Proton, copies `hn_preload.so` into `Binaries/Win64`, sets `PROTON_USE_WINED3D=1`, `WINEDLLOVERRIDES="hn_preload.so=n,b"`, `HNCRAFT_RUNTIME_DIR`, starts the bridge then the game |
| Wine window filter | `hn_preload.c` (`HN_GFX_EXCLUDE`) | never draws Minecraft's HUD into Wine's own windows (explorer, desktop, IME) |
| Shared folder | `HNCRAFT_RUNTIME_DIR` (`hn_platform.h`, `hn_shm_linux.h`, `hn_pipe.h`) | the game is inside Proton (its own `/tmp` and `XDG_RUNTIME_DIR`), the bridge is on the host: both are pointed at one folder the user owns |

`PROTON_USE_WINED3D=1` is the setting that matters: wined3d translates the game's Direct3D 11 to **OpenGL**, so its
presents arrive as `glXSwapBuffers` and hn_gfx can hook them. Proton's default DXVK path (D3D11 -> Vulkan) produces no
GLX at all.

## Not done yet

1. **C++ compilation could not be verified on this machine**: g++ 16.1.1 is installed but the system C library
   headers (`/usr/include/features.h`, `/usr/include/x86_64-linux-gnu`) and the X11 headers are missing, so no C++
   file compiles here. `native/hn_gfx/build_linux.sh` says so up front and names the packages:
   `sudo pacman -S base-devel glibc mesa libglvnd libx11 libxtst`. After that, run `protocol/build_tests.sh`,
   `protocol/run_bridge_test.sh`, and `native/hn_gfx/tests/run_harness.sh` to prove both layers.
2. **Lua side must write the camera pose**: `hn_camera_pose.txt` ("x y z pitch yaw roll fov") every frame, otherwise
   the block layer draws nothing. This replaces the Windows memory reads and is the last piece of the Lua port.
3. **Lua socket helper is untested in game**: its Python half compiles (`py_compile`) and the Lua half compiles
   under Lua 5.4, but the end-to-end handshake was not run (the local test harness needs a C++ bridge to compile).

## How the Linux pieces fit

```
Hello Neighbor (UE4SS) --main.lua-- python3 helper --unix socket--> hn_bridge <--unix socket-- hn_gfx
     (hn_preload.so + hn_gfx.so inside the game process: overlay, input, blocks)
                                        |                              |
                                        +---- shared memory (protocol/hn_shm.h) ----+
                                                                                    |
Minecraft (Fabric)  ---------------- shared memory + Posix.java ------------------- +
```

Socket/mapping names on Linux: `$XDG_RUNTIME_DIR/hellocraft/hnmc_to_bridge`,
`.../hnmc_from_bridge`, and one file per mapping (`HelloNeighborMC_v0`, `_overlay_v0`, `_world_v2`),
with `Local\` turned into a `~` in the file name.
