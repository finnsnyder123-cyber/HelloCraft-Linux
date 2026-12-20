#!/usr/bin/env python3
"""HelloCraft launcher window - the GUI that HelloCraft.AppImage opens.

A small Tk window with the four things you would otherwise type:

    Install / Play / Verify / Doctor      (plus Uninstall, behind a confirm)

It runs the same scripts the command line does (usr/share/hellocraft/scripts/*), streams their output into the window
and turns the last lines into a plain verdict. Nothing is done silently: Play and Install say what they are about to
touch, Uninstall asks first.

    gui.py [--headless-check]      --headless-check prints what the window would show and exits (used by verify)
"""
import os
import shutil
import subprocess
import sys
import threading

HERE = os.path.dirname(os.path.abspath(__file__))          # .../usr/share/hellocraft inside the image
APPDIR = os.environ.get("APPDIR", "")                      # .../usr  (what AppRun exports)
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
    ("Install into Hello Neighbor", cmd_install, "Finds Hello Neighbor and puts the mod files in place."),
    ("Play", cmd_play, "Starts the bridge, then Hello Neighbor under Proton with Minecraft on top."),
    ("Verify", cmd_verify, "Checks the bundled libraries, the bridge, the Lua mod and X11/GL."),
    ("Doctor", cmd_doctor, "Prints what this machine has: game, Proton, Prism, Java, X11."),
]
DANGER = ("Uninstall", cmd_uninstall, "Removes what install put into the game folder.")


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


def main():
    if "--headless-check" in sys.argv:
        return headless_check()

    try:
        import tkinter as tk
        from tkinter import font as tkfont
        from tkinter import messagebox, ttk
    except Exception as exc:                       # no Tk on this Python: fall back to the terminal
        print("HelloCraft: this Python has no Tk (%s); run 'HelloCraft.AppImage verify' or 'play' instead." % exc)
        return 1
    if not os.environ.get("DISPLAY") and not os.environ.get("WAYLAND_DISPLAY"):
        print("HelloCraft: no display to open the window on. Use: HelloCraft.AppImage install | play | verify")
        return 1

    BG, FG = "#10151c", "#e8eef6"
    ACCENT, MUTED = "#4fc3f7", "#8aa0b4"

    root = tk.Tk()
    root.title("HelloCraft %s" % version())
    root.configure(bg=BG)
    root.minsize(720, 470)
    for icon in (os.path.join(APPDIR, "hellocraft.png"), os.path.join(HERE, "..", "hellocraft.png")):
        try:
            root.iconphoto(True, tk.PhotoImage(file=icon))
            break
        except Exception:
            continue

    big = tkfont.Font(family="TkDefaultFont", size=20, weight="bold")
    small = tkfont.Font(family="TkDefaultFont", size=10)
    mono = tkfont.Font(family="TkFixedFont", size=9)

    head = tk.Frame(root, bg=BG)
    head.pack(fill="x", padx=18, pady=(14, 6))
    tk.Label(head, text="HelloCraft", font=big, fg=FG, bg=BG).pack(side="left")
    tk.Label(head, text="  Minecraft inside Hello Neighbor", font=small, fg=MUTED, bg=BG).pack(side="left", pady=(10, 0))

    hint = tk.Label(root, text="Pick one. The output shows up below.", font=small, fg=MUTED, bg=BG)
    hint.pack(anchor="w", padx=18)

    bar = tk.Frame(root, bg=BG)
    bar.pack(fill="x", padx=18, pady=(10, 6))

    log = tk.Text(root, height=14, bg="#0b0f14", fg=FG, insertbackground=FG, font=mono,
                  relief="flat", wrap="word", padx=10, pady=8)
    log.pack(fill="both", expand=True, padx=18, pady=(0, 6))
    log.configure(state="disabled")

    status = tk.Label(root, text="", font=small, fg=MUTED, bg=BG, anchor="w")
    status.pack(fill="x", padx=18, pady=(0, 10))

    busy = {"running": False}
    proc = {"p": None}

    def append(text):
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
            status.configure(text="done", fg="#7ee787")
        else:
            status.configure(text="finished with code %d - read the output above" % code, fg="#ff7b72")

    def runner(argv, label):
        try:
            p = subprocess.Popen(argv, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, bufsize=1)
        except Exception as exc:
            append("\n%s: cannot start %s: %s\n" % (label, argv[0], exc))
            finish(1)
            return
        proc["p"] = p
        for line in p.stdout:
            append(line)
        p.wait()
        append("\n[%s finished, exit %d]\n" % (label, p.returncode))
        root.after(0, finish, p.returncode)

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

    def make_button(parent, text, fn, tip):
        b = tk.Button(parent, text=text, command=lambda: start(fn, text), font=small,
                      bg="#1c2733", fg=FG, activebackground=ACCENT, activeforeground="#08121a",
                      relief="flat", padx=14, pady=8, cursor="hand2", highlightthickness=0)
        b.pack(side="left", padx=(0, 8))
        b.bind("<Enter>", lambda e: status.configure(text=tip, fg=MUTED))
        b.bind("<Leave>", lambda e: status.configure(text="", fg=MUTED) if not busy["running"] else None)
        return b

    all_buttons = []
    for text, fn, tip in BUTTONS:
        all_buttons.append(make_button(bar, text, fn, tip))
    all_buttons.append(make_button(bar, DANGER[0], DANGER[1], DANGER[2]))
    # Uninstall is the one that changes something by removing it: confirm first.
    all_buttons[-1].configure(command=lambda: start(cmd_uninstall(), "Uninstall",
                                                    "Remove what install put into the Hello Neighbor folder?"))

    append("HelloCraft %s\n" % version())
    append("mod folder: %s\n" % SHARE)
    append("\nChoose Install to put the mod into Hello Neighbor, then Play.\n")
    root.mainloop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
