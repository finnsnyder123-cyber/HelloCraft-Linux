"""HelloCraft for Decky - the backend half of the plugin.

The plugin is a thin wrapper: it finds the HelloCraft files (the AppImage, or a checkout of the repo) and runs the same
scripts the desktop window runs, so the Deck's Quick Access menu gets Install / Play / Verify / Doctor / Uninstall.

Where the HelloCraft files come from, in order:
  1. $HNCRAFT_HOME, when set
  2. the plugin's own folder (a copy of usr/share/hellocraft dropped next to main.py)
  3. ~/.local/share/hellocraft (the usual place for the AppImage unpacked)
  4. ~/HelloCraft-Linux (a git checkout)
  5. an AppImage in ~/Downloads or ~/Desktop
"""
import asyncio
import os
import re
import shutil
import subprocess
import typing

import decky_plugin  # type: ignore

logger = decky_plugin.logger
HOME = os.path.expanduser("~")
PLUGIN_DIR = decky_plugin.DECKY_PLUGIN_DIR

ANSI = re.compile(r"\x1b\[[0-9;]*m")


def _candidates() -> typing.List[str]:
    out = []
    if os.environ.get("HNCRAFT_HOME"):
        out.append(os.environ["HNCRAFT_HOME"])
    out += [
        PLUGIN_DIR,
        os.path.join(HOME, ".local/share/hellocraft"),
        os.path.join(HOME, "HelloCraft-Linux"),
        os.path.join(HOME, "hellocraft"),
    ]
    return out


def find_home() -> typing.Optional[str]:
    """The folder that holds scripts/install_linux.sh - i.e. the HelloCraft payload."""
    for base in _candidates():
        for sub in ("", "usr/share/hellocraft", "share/hellocraft"):
            p = os.path.join(base, sub) if sub else base
            if os.path.isfile(os.path.join(p, "scripts/install_linux.sh")):
                return p
    return None


def find_appimage() -> typing.Optional[str]:
    for d in (os.path.join(HOME, "Downloads"), os.path.join(HOME, "Desktop"), HOME):
        try:
            for name in sorted(os.listdir(d), reverse=True):
                if name.startswith("HelloCraft") and name.endswith(".AppImage"):
                    return os.path.join(d, name)
        except OSError:
            continue
    return None


def script_path(name: str) -> typing.Optional[str]:
    home = find_home()
    if not home:
        return None
    p = os.path.join(home, "scripts", name)
    return p if os.path.isfile(p) else None


async def _run(argv: typing.List[str], timeout: int = 900) -> typing.Dict[str, typing.Any]:
    """Run one script and hand back its exit code and its last lines, colours stripped."""
    logger.info("running: %s", " ".join(argv))
    env = dict(os.environ)
    env.setdefault("XDG_RUNTIME_DIR", f"/run/user/{os.getuid()}")
    try:
        proc = await asyncio.create_subprocess_exec(
            *argv,
            stdout=asyncio.subprocess.PIPE,
            stderr=asyncio.subprocess.STDOUT,
            env=env,
        )
        try:
            out, _ = await asyncio.wait_for(proc.communicate(), timeout=timeout)
        except asyncio.TimeoutError:
            proc.kill()
            return {"ok": False, "code": -1, "text": "timed out"}
        text = ANSI.sub("", out.decode("utf-8", "replace"))
        tail = "\n".join(text.strip().splitlines()[-14:])
        return {"ok": proc.returncode == 0, "code": proc.returncode, "text": tail}
    except FileNotFoundError:
        return {"ok": False, "code": 127, "text": f"not found: {argv[0]}"}
    except Exception as exc:                      # noqa: BLE001 - a broken script must not take the menu down
        logger.error("run failed: %s", exc)
        return {"ok": False, "code": -1, "text": str(exc)}


class Plugin:
    # ---- what the menu asks first
    async def status(self) -> typing.Dict[str, typing.Any]:
        home = find_home()
        appimage = find_appimage()
        game = None
        for base in (
            os.path.join(HOME, ".steam/steam/steamapps/common/Hello Neighbor"),
            os.path.join(HOME, ".local/share/Steam/steamapps/common/Hello Neighbor"),
        ):
            if os.path.isdir(base):
                game = base
                break
        if not game:
            for lib in ("/run/media/deck", "/run/media"):
                try:
                    for d in os.listdir(lib):
                        cand = os.path.join(lib, d, "steamapps/common/Hello Neighbor")
                        if os.path.isdir(cand):
                            game = cand
                            break
                except OSError:
                    continue
                if game:
                    break
        return {
            "home": home,
            "appimage": appimage,
            "game": game,
            "installed": bool(game and os.path.isdir(os.path.join(game, "ue4ss/Mods/HnLink"))),
            "version": self._version(home),
        }

    def _version(self, home: typing.Optional[str]) -> str:
        if not home:
            return ""
        try:
            with open(os.path.join(home, "VERSION")) as f:
                return f.read().strip()
        except OSError:
            return ""

    # ---- the five things the menu can do
    async def install(self) -> typing.Dict[str, typing.Any]:
        s = script_path("install_linux.sh")
        if not s:
            return {"ok": False, "code": 127, "text": "HelloCraft files not found: unpack the AppImage into "
                                                         "~/.local/share/hellocraft or clone the repo into ~/HelloCraft-Linux"}
        return await _run(["bash", s])

    async def play(self) -> typing.Dict[str, typing.Any]:
        s = script_path("start_proton.sh")
        if not s:
            return {"ok": False, "code": 127, "text": "HelloCraft files not found"}
        # Detached: the game keeps running when the menu closes.
        env = dict(os.environ)
        env.setdefault("XDG_RUNTIME_DIR", f"/run/user/{os.getuid()}")
        try:
            subprocess.Popen(["bash", s], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                             stdin=subprocess.DEVNULL, env=env, start_new_session=True)
            return {"ok": True, "code": 0, "text": "starting Hello Neighbor through Proton..."}
        except Exception as exc:                  # noqa: BLE001
            return {"ok": False, "code": -1, "text": str(exc)}

    async def verify(self) -> typing.Dict[str, typing.Any]:
        s = script_path("verify_appimage.sh")
        if not s:
            return {"ok": False, "code": 127, "text": "HelloCraft files not found"}
        return await _run(["bash", s], timeout=300)

    async def doctor(self) -> typing.Dict[str, typing.Any]:
        s = script_path("doctor.sh")
        if not s:
            return {"ok": False, "code": 127, "text": "HelloCraft files not found"}
        return await _run(["bash", s], timeout=120)

    async def uninstall(self) -> typing.Dict[str, typing.Any]:
        s = script_path("install_linux.sh")
        if not s:
            return {"ok": False, "code": 127, "text": "HelloCraft files not found"}
        return await _run(["bash", s, "--uninstall"], timeout=300)

    # ---- called by the loader
    async def _main(self):
        logger.info("HelloCraft plugin loaded: %s", find_home() or "payload not found")

    async def _unload(self):
        logger.info("HelloCraft plugin unloaded")
