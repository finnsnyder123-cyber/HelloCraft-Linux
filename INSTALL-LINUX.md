# Installing HelloCraft on Linux

This is the Linux install guide for the port. It covers everything: the two games, the mod files, the bridge, and
how to start it all. If you only want the short version, jump to [Quick start](#quick-start).

> Unofficial fan project. Not affiliated with tinyBuild, Dynamic Pixels, Mojang or Microsoft. You need your own copy of
> Hello Neighbor and your own Minecraft: Java Edition account; no game files are included here.

---

## Quick start

### From the AppImage (one file, nothing to build)

Download `HelloCraft-1.0.0-x86_64.AppImage` from the
[releases page](https://github.com/finnsnyder123-cyber/HelloCraft-Linux/releases) and make it executable:

```bash
chmod +x HelloCraft-1.0.0-x86_64.AppImage
./HelloCraft-1.0.0-x86_64.AppImage            # opens the HelloCraft window (see below)
./HelloCraft-1.0.0-x86_64.AppImage gui        # the same, explicitly
./HelloCraft-1.0.0-x86_64.AppImage install    # finds Hello Neighbor, installs the mod files
./HelloCraft-1.0.0-x86_64.AppImage play       # starts the bridge, then Hello Neighbor under Proton
./HelloCraft-1.0.0-x86_64.AppImage verify     # checks the bundled libraries, bridge, Lua mod and X11/GL
./HelloCraft-1.0.0-x86_64.AppImage doctor     # what this machine has: game, Proton, Prism, Java, X11
./HelloCraft-1.0.0-x86_64.AppImage uninstall  # takes the mod back out of the game folder
```

**The window.** Opened from the desktop (or with no command), the image opens a HelloCraft window: a header with the
version, a strip saying what it found on this machine (Hello Neighbor, Proton, Java, how many Minecraft launchers), then
**Install**, **Play**, **Verify**, **Doctor** and **Uninstall**. Whichever you press, its output streams into the panel
and a one-line verdict ends it. Uninstall asks before it removes anything. It is a Tk window, so it needs a display and
a Python with Tk - both come with the SteamOS desktop; if Tk is missing it falls back to the terminal installer, and the
commands above always work.

**On the Steam Deck (Decky plugin).** The same five things are also a Decky Loader panel, so they can be used from
the Quick Access menu without leaving Game Mode:

```bash
# from a checkout, or from the image unpacked with --appimage-extract:
./scripts/install_decky.sh            # asks for sudo: ~/homebrew/plugins is root's
./scripts/install_decky.sh --uninstall
```

It copies the HelloCraft files (the scripts, the built libraries, the mod jar) into `~/homebrew/plugins/HelloCraft/`
next to the plugin's own `main.py` and `dist/index.js`, then restarts Decky Loader. The panel shows what it found
(Hello Neighbor, whether the mod is installed, the version) and has **Install**, **Play**, **Verify**, **Doctor** and
**Uninstall**; Play detaches, so the game keeps running when the menu closes. The panel is a plain ES module - no npm
build step - and it needs Decky Loader to be installed already.

**Minecraft launchers.** The Minecraft mod is one jar (`hnmc-1.0.0.jar`, plus Fabric API). `install` puts it into every
**Fabric** instance it finds, whatever launcher owns it:

| launcher | where its instances live |
|---|---|
| Prism Launcher | `<data>/instances/<name>/minecraft/mods` |
| MultiMC | `<data>/instances/<name>/minecraft/mods` |
| ATLauncher | `<data>/instances/<name>/mods` |
| GDLauncher | `<data>/instances/<name>/mods` |
| Modrinth App | `<data>/profiles/<name>/mods` |
| CurseForge | `<data>/Instances/<name>/mods` |
| Hello Minecraft! Launcher | `<data>/versions/<name>/mods` |
| the vanilla launcher | `~/.minecraft/mods` |

Forge and NeoForge instances are listed as skipped and left alone - a Fabric mod would only break them. A launcher with
no instances yet is reported, nothing is written. `doctor` and `verify` print the same list, with how many instances
each launcher has and how many of those are Fabric.

The image carries the built `hn_gfx.so`, `hn_preload.so` and `hn_bridge`, the Lua mod, the Minecraft mod jar with
Fabric API, and the sources - so `install` can rebuild the native pieces on a machine that has its own headers. It
writes only into the Hello Neighbor folder and `settings.ini`; nothing is installed system-wide and no root is needed.
On SteamOS without FUSE, run it unpacked instead: `./HelloCraft-1.0.0-x86_64.AppImage --appimage-extract && ./squashfs-root/AppRun install`.

To build the image yourself: `./packaging/build_appimage.sh` (it fetches the Steam runtime sysroot once, ~1.2 GB,
because a plain SteamOS image has no development headers; `--no-download` uses what is already in `packaging/.cache`).

### From a checkout

```bash
git clone https://github.com/finnsnyder123-cyber/HelloCraft-Linux
cd HelloCraft-Linux
./scripts/install_linux.sh      # finds Hello Neighbor, builds everything, installs the Lua mod
./scripts/start_proton.sh       # starts the bridge, then Hello Neighbor under Proton with hn_gfx loaded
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
glibc distribution with X11.

**Hello Neighbor has no Linux build.** Steam's listing for the game (`appid 521890`) is Windows-only, and there is no
native Linux binary to install the mod into. So on Linux the game runs under **Proton**, and the port rides along:
`start_proton.sh` starts the game through Proton with Proton's OpenGL renderer (wined3d), puts `hn_preload.so` where
Wine's loader picks it up, and the rest is the same as on Windows - Minecraft's overlay is drawn on the game's GLX
frames. Nothing in Steam, in the game's files or in Proton is patched.

**Wayland note:** Proton's window is an X11 (XWayland) one, which is what this port talks to, so it works.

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

1. Install **UE4SS** into the game. Since the game runs under Proton, this is UE4SS's **Windows** release - the same
   `dwmapi.dll` proxy as on a Windows PC - copied into
   `~/.steam/steam/steamapps/common/Hello Neighbor/HelloNeighbor/Binaries/Win64`. UE4SS's readme explains the files;
   the important part is that it creates a `ue4ss` folder with `Mods` next to the exe. (A Linux UE4SS build would only
   be needed if the game had a native Linux build, which it does not.)
2. Copy the mod folder:
   ```bash
   cp -r ue4ss-mods/HnLink  "<game>/HelloNeighbor/Binaries/Win64/ue4ss/Mods/HnLink"
   ```
   (`install_linux.sh` does this for you once UE4SS is there.)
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

`HN_DIR=...` works too.

**On Linux this is `scripts/start_proton.sh`, not `start_mod.sh`** - the game has no Linux build, so it runs under
Proton (see [1. What you need](#1-what-you-need) and the Proton notes in section 7).

```bash
scripts/start_proton.sh --dry-run      # says what it would start, changes nothing
```

Then start Minecraft from Prism Launcher, join any single-player world, and switch back to Hello Neighbor. The order
does not matter much: the bridge keeps both ends waiting until the other side appears.

Doing it by hand instead:

```bash
# terminal 1
protocol/build/hn_bridge

# terminal 2 - the game under Proton, with the plugin loaded (this is what start_proton.sh runs)
cd "/path/to/steamapps/common/Hello Neighbor"
HNCRAFT_RUNTIME_DIR="$XDG_RUNTIME_DIR/hellocraft" \
HN_GFX_LIB="/path/to/HelloCraft-Linux/native/hn_gfx/build/hn_gfx.so" \
HN_GFX_DIR="$PWD" \
PROTON_USE_WINED3D=1 \
WINEDLLOVERRIDES="hn_preload.so=n,b" \
STEAM_COMPAT_CLIENT_INSTALL_PATH="$HOME/.steam/steam" \
STEAM_COMPAT_DATA_PATH="$HOME/.local/share/hellocraft-proton" \
"/path/to/Proton - Experimental/proton" run HelloNeighbor/Binaries/Win64/HelloNeighbor-Win64-Shipping.exe
# hn_preload.so must be in that Win64 folder first: start_proton.sh copies it there
```

---

## 6. Check it works

Look at the two log files next to the game binary:

| File | What it should say |
|---|---|
| `hn_gfx_preload.log` | `hn_gfx loaded from ...`, then `hn_gfx attached; swaps now go through its hook` |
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
* **Proton specifics:** the game must run with Proton's OpenGL renderer (`PROTON_USE_WINED3D=1`, set by
  `start_proton.sh`). With Proton's default Vulkan renderer (DXVK) the game never makes GLX calls, so the plugin has
  nothing to hook. Wine also swaps a few windows that are not the game's; `HN_GFX_EXCLUDE` (default set by the script)
  keeps the overlay off them.
* **Not done yet:** testing Unreal's own scene depth (so blocks currently do not hide behind the game's walls), and
  the automatic installer that Windows has.

---

## 8. Troubleshooting

| Symptom | Look at | Likely fix |
|---|---|---|
| No overlay at all | `hn_gfx_preload.log` is missing | started without the plugin: use `scripts/start_proton.sh` |
| Overlay never appears under Proton, log says `no GLX swap` or nothing | Proton's renderer | `PROTON_USE_WINED3D=1` must be set (the script does it); with DXVK the game is on Vulkan |
| `hn_preload.so` not found by Wine | `WINEDLLOVERRIDES` | it must be `hn_preload.so=n,b`, and the file must sit in `Binaries/Win64` next to the exe |
| Minecraft's HUD drawn into a Wine popup | `HN_GFX_EXCLUDE` | add that window's title to the list (comma separated) |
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
