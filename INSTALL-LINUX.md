# Installing HelloCraft on Linux

This is the Linux install guide for the port. It covers everything: the two games, the mod files, the bridge, and
how to start it all. If you only want the short version, jump to [Quick start](#quick-start).

> Unofficial fan project. Not affiliated with tinyBuild, Dynamic Pixels, Mojang or Microsoft. You need your own copy of
> Hello Neighbor and your own Minecraft: Java Edition account; no game files are included here.

---

## Quick start

```bash
git clone https://github.com/finnsnyder123-cyber/HelloCraft-Linux
cd HelloCraft-Linux
./scripts/install_linux.sh      # finds Hello Neighbor, builds everything, installs the Lua mod
./scripts/start_mod.sh          # starts the bridge, then the game with hn_gfx loaded
```

`install_linux.sh` tells you the one package line to run if the build tools are missing, and skips whatever is already
in place, so running it again is always safe. `--dry-run` says what it would do; `--uninstall` takes the mod back out.

---

## 1. What you need

| Thing | Why | Where |
|---|---|---|
| **Hello Neighbor** (Steam, Linux build) | the game the Minecraft world is shown in | Steam |
| **Minecraft: Java Edition** | the client that actually runs the world | your Microsoft account |
| **Fabric Loader + Fabric API** for Minecraft | loads the HelloCraft Minecraft mod | [fabricmc.net](https://fabricmc.net/use/installer/) |
| **UE4SS** (the Linux build) | runs the Lua half of the mod inside Hello Neighbor | [UE4SS releases](https://github.com/UE4SS-RE/RE-UE4SS/releases) |
| **Prism Launcher** (recommended, not required) | sets up Java and Fabric for you, keeps Minecraft in its own folder | [prismlauncher.org](https://prismlauncher.org/) |
| A C++ toolchain + X11 headers | only to *build* hn_gfx; the mod is source-only for now | see step 3 |

This port was written and checked on **SteamOS / Arch** (Steam Deck in desktop mode). It should work on any recent
glibc distribution with X11. **Wayland note:** Hello Neighbor's Linux build is an X11/GLX game. It runs through
XWayland, which this port talks to, so it works - but start the game with Proton **off** (the native Linux build).

---

## 2. Put the Minecraft side in place

1. Install Prism Launcher and sign in with your Microsoft account (then you can close it).
2. Build the Minecraft mod once:
   ```bash
   cd fabric-mod
   ./gradlew build          # on Windows: gradlew.bat build
   ```
   The jar ends up in `fabric-mod/build/libs/` (take the one without `-sources`).
3. In Prism Launcher: **Add Instance → Minecraft 1.21.x → Fabric**, pick a recent Java 21, then
   **Edit → Mods → Add** and choose the jar from step 2, plus **Fabric API** (from Modrinth, inside Prism).

Nothing else to configure: the mod finds the bridge by itself through the folder described in step 4.

---

## 3. Build the Hello Neighbor side

`./scripts/install_linux.sh` does this step for you. Doing it by hand: the Linux plugin is two shared libraries, built
from `native/hn_gfx`:

```bash
# build tools and headers (Arch / SteamOS; on Debian/Ubuntu: build-essential libgl1-mesa-dev libx11-dev libxtst-dev)
sudo pacman -S base-devel glibc mesa libglvnd libx11 libxtst

cd native/hn_gfx
./build_linux.sh
```

You get:

```
native/hn_gfx/build/hn_gfx.so        the plugin (overlay, input, blocks)
native/hn_gfx/build/hn_preload.so    loaded into the game by LD_PRELOAD; hands the plugin the game's GLX calls
```

Build the bridge too (it connects Hello Neighbor's Lua mod to Minecraft):

```bash
cd protocol
./build_bridge.sh
```

You get `protocol/build/hn_bridge`.

---

## 4. Install the Lua mod into Hello Neighbor

1. Install **UE4SS** into Hello Neighbor's Linux build. The game folder is usually
   `~/.steam/steam/steamapps/common/Hello Neighbor/HelloNeighbor/Binaries/Linux`.
   UE4SS's Linux readme explains the exact files; the important part is that `libUE4SS.so` (or the loader the release
   ships) is preloaded or injected when the game starts, and that it creates a `ue4ss` folder with `Mods` inside the
   `Binaries/Linux` folder.
2. Copy the mod folder:
   ```bash
   cp -r ue4ss-mods/HnLink  "<game>/Binaries/Linux/ue4ss/Mods/HnLink"
   ```
3. Add `HnLink : 1` to `ue4ss/Mods/mods.txt` (UE4SS's mod list) so it loads enabled.
4. First start creates `hn_keys.txt`, `hn_camera.txt` and a log next to the game binary. The Lua mod's own log lines
   appear in UE4SS's console window.

---

## 5. Start everything

The easy way - one script starts the bridge and then Hello Neighbor with the preload library set:

```bash
scripts/start_mod.sh                                   # uses the folder install_linux.sh found
scripts/start_mod.sh "/path/to/steamapps/common/Hello Neighbor"   # or say it yourself
```

(`HN_DIR=...` works too. The script needs the game's **Linux** build - if Steam only downloaded the Windows one, set
Hello Neighbor's Properties → Compatibility → *Steam Linux Runtime* once.)

Then start Minecraft from Prism Launcher, join any single-player world, and switch back to Hello Neighbor. The order
does not matter much: the bridge keeps both ends waiting until the other side appears.

Doing it by hand instead:

```bash
# terminal 1
protocol/build/hn_bridge

# terminal 2 - from the game's folder (the one with HelloNeighbor/ inside), where the mod's files live
cd "/path/to/steamapps/common/Hello Neighbor"
LD_PRELOAD="/path/to/HelloCraft-Linux/native/hn_gfx/build/hn_preload.so" \
HN_GFX_LIB="/path/to/HelloCraft-Linux/native/hn_gfx/build/hn_gfx.so" \
HN_GFX_DIR="$PWD" \
./HelloNeighbor/Binaries/Linux/HelloNeighbor-Linux-Shipping
```

---

## 6. Check it works

Look at the two log files next to the game binary:

| File | What it should say |
|---|---|
| `hn_gfx_preload.log` | `game FBConfig: ...`, then `hn_gfx loaded from ...` and `hn_gfx attached` |
| `hn_gfx.log` | `hn_gfx (Linux) loaded`, `overlay pipeline ready (GL ...)`, `overlay mapping open`, `first Minecraft frame uploaded`, `game drawable 0x...: drawing the overlay on it`, `first overlay draw` |
| `hn_gfx.log` (input) | `input: XInput2 raw events on the root window (...)`, `input: Minecraft alive; routing on ...` |
| UE4SS console | the HnLink mod's own lines (`link: helper started`, `link: connected`) |

In the game you should see Minecraft's hotbar and hand over Hello Neighbor's view, and moving in Minecraft should
move you through Hello Neighbor.

Kill switches, if something misbehaves:

* an empty file named `hn_gfx.disable` next to the game binary stops all drawing (input routing too);
* `HN_GFX_NO_WORLD=1` starts the game without the block/entity layer;
* deleting `native/hn_gfx/build/hn_preload.so` (or unsetting `LD_PRELOAD`) gives you a plain, unmodded game.

---

## 7. What works on Linux today, and what does not

* **Overlay** (Minecraft's hand, hotbar, HUD, screens): drawn over the game in the plugin's own GL state - this is the
  part the harness test (`native/hn_gfx/tests/run_harness.sh`) checks, against a pretend game window.
* **Input routing** (keys, mouse, cursor): works through X11/XInput2; Minecraft's taps (use/throw/slot keys) are sent
  with XTEST, and follow your Hello Neighbor bindings from `hn_keys.txt`.
* **Blocks and entities** in the 3D scene: drawn with their own depth buffer. The camera pose comes from
  `hn_camera_pose.txt`, which the Lua side must write every frame (the Windows build reads the game's memory instead;
  Linux cannot). **If that file is missing, blocks are not drawn** - see `LINUX-PORT-STATUS.md`.
* **Not done yet:** testing Unreal's own scene depth (so blocks currently do not hide behind the game's walls), and
  the automatic installer that Windows has.

---

## 8. Troubleshooting

| Symptom | Look at | Likely fix |
|---|---|---|
| No overlay at all | `hn_gfx_preload.log` is missing | the game was started without `LD_PRELOAD` - use `scripts/start_mod.sh` |
| `cannot load .../hn_gfx.so` | path in `hn_gfx_preload.log` | run `./build_linux.sh` in `native/hn_gfx`, or set `HN_GFX_LIB` to the `.so` |
| `overlay shader failed` | `hn_gfx.log` | your GPU driver is older than OpenGL 3.3; update Mesa |
| Overlay draws but Minecraft's frames never arrive | `hn_gfx.log` | the Fabric mod is not running, or it is a different Minecraft; restart Minecraft |
| `hn_bridge: ...` errors | the bridge's terminal | `protocol/build_bridge.sh` again, and check `$XDG_RUNTIME_DIR/hellocraft/` exists |
| Keys go to the wrong game | `hn_gfx.log` | `input: XInput2 raw events ...` should be there; on Wayland make sure the game runs through XWayland |
| Blocks invisible | `hn_world_status.txt` | no camera pose: check the Lua mod writes `hn_camera_pose.txt` |

The build's own tests, if you want to check your machine:

```bash
protocol/build_tests.sh && protocol/run_bridge_test.sh     # the protocol between the two games
native/hn_gfx/tests/run_harness.sh                         # hn_gfx against a pretend game (needs a display)
```

---

## 9. Uninstall

```bash
./scripts/install_linux.sh --uninstall        # add --dry-run first to see the list
```

It removes `ue4ss/Mods/HnLink`, the `HnLink` line in `mods.txt`, the mod's small files and logs next to the game, and
`settings.ini` - and nothing else. The built libraries stay in `native/hn_gfx/build` (delete them yourself if you want
them gone), and you remove the HelloCraft jar from the Prism instance by hand. The shared files in
`$XDG_RUNTIME_DIR/hellocraft/` are temporary and disappear with your session.
