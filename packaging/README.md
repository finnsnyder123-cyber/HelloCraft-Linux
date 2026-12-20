# packaging

| file | what it does |
|---|---|
| `build_appimage.sh` | builds `dist/HelloCraft-<version>-x86_64.AppImage`: the native libraries, the scripts, the Lua mod, the Minecraft mod jar, the sources |
| `appimage/AppRun` | what runs when the image is opened (`install` / `play` / `verify` / `doctor` / `uninstall` / `version`) |
| `appimage/hellocraft.desktop` | the menu entry the AppImage carries |
| `appimage/hellocraft.png` | the icon (512x512) |

```bash
./packaging/build_appimage.sh                  # downloads the Steam runtime sysroot into packaging/.cache once
./packaging/build_appimage.sh --no-download    # only what is already cached
./packaging/build_appimage.sh --out /tmp/out   # write the image somewhere else
```

Nothing in `packaging/.cache` or `dist/` is committed: both are build output.

The image is built against the **Steam runtime SDK sysroot** (`com.valvesoftware.SteamRuntime.Sdk-amd64,i386-sniper-sysroot`),
because a plain SteamOS image has no `/usr/include/features.h` and no X11 headers. `build_appimage.sh` downloads and
unpacks it once (~1.2 GB), points `SDK_SYSROOT` at it, and both `native/hn_gfx/build_linux.sh` and
`protocol/build_bridge.sh` then use that sysroot's compiler and libraries. Two details that cost time if missed:

* `$SYSROOT/lib64/ld-linux-x86-64.so.2` is a dangling link until it is pointed at `../lib/x86_64-linux-gnu/ld-2.31.so`;
  without it the link step fails with `cannot find /lib64/ld-linux-x86-64.so.2 inside <sysroot>`.
* the sysroot's `lib/x86_64-linux-gnu` has to come **before** `usr/lib/x86_64-linux-gnu` on the link line: the `libdl.so`
  in `usr/lib` is a link to the host's stub, which has no `dlopen` in it (`undefined symbol: __dlopen`).
