#!/usr/bin/env python3
"""HelloCraft launcher window - the GUI that HelloCraft.AppImage opens.

A small window with the four things you would otherwise type:

    Install / Play / Verify / Doctor      (plus Uninstall, behind a confirm)

It runs the same scripts the command line does (usr/share/hellocraft/scripts/*), streams their output into the
window, and turns the last lines into a plain verdict. Nothing is done silently: Uninstall asks first.

    gui.py [--headless-check]      --headless-check prints what the window would show and exits (used by verify)
"""
import os
import shutil
import subprocess
import sys
import threading

HERE = os.path.dirname(os.path.abspath(__file__))          # .../usr/share/hellocraft inside the image
APPDIR = os.environ.get("APPDIR", "")                      # .../usr (what AppRun exports)
SHARE = os.environ.get("HNCRAFT_SHARE") or HERE
if not os.path.isdir(os.path.join(SHARE, "scripts")):
    # running straight from the source tree (packaging/appimage/gui.py)
    SHARE = os.path.abspath(os.path.join(HERE, "..", ".."))
SCRIPTS = os.path.join(SHARE, "scripts")


def version():
    try:
        with open(os.path.join(SHARE, "VERSION")) as f:
            return f.read().strip()
    except OSError:
        return "unknown"


# ---------------------------------------------------------------- what the buttons run
def cmd_install():
    return [os.path.join(SCRIPTS, "install_linux.sh")]


def cmd_play():
    return [os.path.join(SCRIPTS, "start_proton.sh")]


def cmd_verify():
    return [os.path.join(SCRIPTS, "verify_appimage.sh")]


def cmd_doctor():
    return [os.path.join(SCRIPTS, "doctor.sh")]


def cmd_uninstall():
    return [os.path.join(SCRIPTS, "install_linux.sh"), "--uninstall"]


BUTTONS = [
    ("Install", cmd_install, "Finds Hello Neighbor and the Minecraft launchers, and puts the mod files in place."),
    ("Play", cmd_play, "Starts the bridge, then Hello Neighbor under Proton with Minecraft on top."),
    ("Verify", cmd_verify, "Checks the bundled libraries, the bridge, the Lua mod and X11/GL."),
    ("Doctor", cmd_doctor, "Prints what this machine has: game, Proton, launchers, Java, X11."),
]
DANGER = ("Uninstall", cmd_uninstall, "Removes what install put into the game folder and the launchers.")

# What the window says the machine has, from the same shell the scripts use.
SUMMARY_CMD = r'''
. "$1/scripts/launchers.sh" 2>/dev/null || true
echo "game=$(for d in "$HOME/.steam/steam/steamapps/common/Hello Neighbor" "$HOME/.local/share/Steam/steamapps/common/Hello Neighbor" /run/media/*/steamapps/common/"Hello Neighbor"; do [ -d "$d" ] && { printf '%s' "$d"; break; }; done)"
echo "proton=$(for c in "$HOME/.steam/steam/steamapps/common/Proton - Experimental/proton" "$HOME/.steam/steam/steamapps/common/Proton Hotfix/proton" "$HOME/.steam/steam/steamapps/common"/Proton*/proton; do [ -x "$c" ] && { printf '%s' "$c"; break; }; done)"
echo "java=$(command -v java 2>/dev/null || true)"
if command -v launchers_list >/dev/null 2>&1; then launchers_list; fi
'''


def headless_check():
    """Print what the window knows, without opening a display (used by verify_appimage.sh)."""
    missing = [s for s in ("install_linux.sh", "start_proton.sh", "verify_appimage.sh", "doctor.sh")
               if not os.path.exists(os.path.join(SCRIPTS, s))]
    print("gui: HelloCraft %s" % version())
    print("gui: share %s" % SHARE)
    print("gui: %d buttons, %d script(s) missing" % (len(BUTTONS) + 1, len(missing)))
    for name in missing:
        print("gui: missing %s" % name)
    return 1 if missing else 0


def probe():
    """Ask the shell what is installed: game, proton, java, launchers. Returns a dict of lines."""
    out = {}
    try:
        r = subprocess.run(["bash", "-c", SUMMARY_CMD, "probe", SHARE], capture_output=True, text=True, timeout=20)
        for line in r.stdout.splitlines():
            if "\t" in line:
                k, v = line.split("\t", 1)
                out.setdefault(k, []).append(v)
            elif "=" in line:
                k, v = line.split("=", 1)
                out.setdefault(k, []).append(v)
    except Exception:
        pass
    return out


def main():
    if "--headless-check" in sys.argv:
        return headless_check()

    try:
        import tkinter as tk
        from tkinter import font as tkfont
        from tkinter import messagebox
    except Exception as exc:                       # no Tk on this Python: fall back to the terminal
        print("HelloCraft: this Python has no Tk (%s); run 'HelloCraft.AppImage verify' or 'play' instead." % exc)
        return 1
    if not os.environ.get("DISPLAY") and not os.environ.get("WAYLAND_DISPLAY"):
        print("HelloCraft: no display to open the window on. Use: HelloCraft.AppImage install | play | verify")
        return 1

    BG, FG = "#10151c", "#e8eef6"
    CARD, EDGE = "#151c25", "#26313d"
    ACCENT, MUTED = "#4fc3f7", "#8aa0b4"
    GOOD, BAD, WARN = "#7ee787", "#ff7b72", "#f2cc60"

    root = tk.Tk()
    root.title("HelloCraft %s" % version())
    root.configure(bg=BG)
    root.geometry("760x560")
    root.minsize(700, 500)
    for icon in (os.path.join(APPDIR, "hellocraft.png"), os.path.join(HERE, "..", "hellocraft.png")):
        try:
            root.iconphoto(True, tk.PhotoImage(file=icon))
            break
        except Exception:
            continue

    big = tkfont.Font(family="TkDefaultFont", size=20, weight="bold")
    small = tkfont.Font(family="TkDefaultFont", size=10)
    tiny = tkfont.Font(family="TkDefaultFont", size=9)
    mono = tkfont.Font(family="TkFixedFont", size=9)

    # ---- header: name, version, what this machine has
    head = tk.Frame(root, bg=BG)
    head.pack(fill="x", padx=18, pady=(14, 4))
    tk.Label(head, text="HelloCraft", font=big, fg=FG, bg=BG).pack(side="left")
    tk.Label(head, text="  v%s  ·  Minecraft inside Hello Neighbor" % version(), font=small, fg=MUTED, bg=BG).pack(
        side="left", pady=(10, 0))

    info = tk.Frame(root, bg=CARD, highlightthickness=1, highlightbackground=EDGE)
    info.pack(fill="x", padx=18, pady=(6, 10))
    info_row = tk.Label(info, text="", font=tiny, fg=MUTED, bg=CARD, anchor="w", justify="left")
    info_row.pack(fill="x", padx=12, pady=8)

    def refresh_info():
        p = probe()
        parts = []
        game = (p.get("game") or [""])[0]
        proton = (p.get("proton") or [""])[0]
        java = (p.get("java") or [""])[0]
        launchers = p.get("Prism Launcher", []) + p.get("MultiMC", []) + p.get("ATLauncher", []) + \
            p.get("GDLauncher", []) + p.get("Modrinth App", []) + p.get("CurseForge", []) + \
            p.get("Hello Minecraft! Launcher", []) + p.get("Minecraft launcher", [])
        parts.append(("Hello Neighbor: found" if game else "Hello Neighbor: not found", bool(game)))
        parts.append(("Proton: found" if proton else "Proton: not found", bool(proton)))
        parts.append(("Java: found" if java else "Java: not found", bool(java)))
        parts.append(("%d Minecraft launcher(s)" % len(launchers) if launchers else "no Minecraft launcher found",
                      bool(launchers)))
        info_row.configure(text="   ".join(t for t, _ in parts))

    refresh_info()

    # ---- the buttons
    bar = tk.Frame(root, bg=BG)
    bar.pack(fill="x", padx=18, pady=(0, 8))

    log = tk.Text(root, height=14, bg="#0b0f14", fg=FG, insertbackground=FG, font=mono,
                  relief="flat", wrap="word", padx=10, pady=8)
    log.pack(fill="both", expand=True, padx=18, pady=(0, 6))
    log.configure(state="disabled")

    status = tk.Label(root, text="Pick one - its output shows up here.", font=small, fg=MUTED, bg=BG, anchor="w")
    status.pack(fill="x", padx=18, pady=(0, 10))

    busy = {"running": False}
    proc = {"p": None}
    all_buttons = []

    def append(text):
        # Tk is not thread-safe: this is called from the worker thread, so the edit is handed to the main loop.
        if threading.current_thread() is threading.main_thread():
            _append_ui(text)
        else:
            root.after(0, _append_ui, text)

    def _append_ui(text):
        log.configure(state="normal")
        log.insert("end", text)
        log.see("end")
        log.configure(state="disabled")

    def finish(code):
        busy["running"] = False
        proc["p"] = None
        for b in all_buttons:
            b.configure(state="normal")
        if code == 0:
            status.configure(text="done", fg=GOOD)
        else:
            status.configure(text="finished with code %d - read the output above" % code, fg=BAD)
        refresh_info()

    def runner(argv, label):
        # One long-running job at a time, and any failure inside it is printed rather than lost: a traceback in a
        # background thread would leave the window stuck on "running" with no explanation.
        try:
            p = subprocess.Popen(argv, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, bufsize=1)
        except Exception as exc:
            append("\n%s: cannot start %s: %s\n" % (label, argv[0], exc))
            root.after(0, finish, 1)
            return
        proc["p"] = p
        try:
            for line in p.stdout:
                append(line)
            p.wait()
            append("\n[%s finished, exit %d]\n" % (label, p.returncode))
            root.after(0, finish, p.returncode)
        except Exception as exc:                       # something went wrong reading its output
            append("\n%s: %s\n" % (label, exc))
            try:
                p.kill()
            except Exception:
                pass
            root.after(0, finish, 1)

    def start(fn, label, confirm=None):
        if busy["running"]:
            return
        if confirm and not messagebox.askyesno("HelloCraft", confirm, parent=root):
            return
        busy["running"] = True
        for b in all_buttons:
            b.configure(state="disabled")
        status.configure(text="running %s ..." % label, fg=ACCENT)
        append("\n$ %s\n" % " ".join(fn()))
        threading.Thread(target=runner, args=(fn(), label), daemon=True).start()

    def make_button(parent, text, fn, tip, danger=False):
        b = tk.Button(parent, text=text, command=lambda: start(fn, text), font=small,
                      bg="#1c2733" if not danger else "#2a1c20", fg=FG,
                      activebackground=ACCENT, activeforeground="#08121a",
                      relief="flat", padx=16, pady=9, cursor="hand2", highlightthickness=0)
        b.pack(side="left", padx=(0, 8))
        b.bind("<Enter>", lambda e: status.configure(text=tip, fg=MUTED))
        b.bind("<Leave>", lambda e: status.configure(text="", fg=MUTED) if not busy["running"] else None)
        return b

    for text, fn, tip in BUTTONS:
        all_buttons.append(make_button(bar, text, fn, tip))
    all_buttons.append(make_button(bar, DANGER[0], DANGER[1], DANGER[2], danger=True))
    # Uninstall is the one that changes something by removing it: confirm first.
    all_buttons[-1].configure(command=lambda: start(cmd_uninstall(), "Uninstall",
                                                    "Remove what install put into the Hello Neighbor folder?"))

    append("HelloCraft %s\n" % version())
    append("mod folder: %s\n" % SHARE)
    append("\nInstall puts the mod into Hello Neighbor and into every Minecraft launcher it finds.\n")
    append("Then Play starts the bridge and Hello Neighbor; Verify checks the pieces.\n")
    root.after(150, refresh_info)
    # The output panel is the record: keep it scrollable and selectable, and let Ctrl+C copy.
    log.bind("<Control-c>", lambda e: (root.clipboard_clear(), root.clipboard_append(log.get("sel.first", "sel.last"))))
    root.mainloop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
