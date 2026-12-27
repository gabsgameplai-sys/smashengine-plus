#!/usr/bin/env python3
"""Interactive research helper for the Switch probe (menus, hook discovery).

    dev.py start [--menu]       boot Eden with the game and the installed plugins (background)
    dev.py stop                 kill Eden
    dev.py shot <out.png>       screenshot of the emulated screen (Eden probe hook, see NOTES.md)
    dev.py send '<lines>'       queue pad input for player 1: "<frames> <buttons> [<lx> <ly>]" per line,
                                buttons as in plugin/src/menu.rs (A B X Y L R l r + - < ^ > v), sticks ±32767
    dev.py log [n]              tail the plugin's debug log

Only for research; run_probe.py is the unattended path.
"""
import os
import subprocess
import sys
import time

HOME = os.path.expanduser("~")
EDEN = os.path.join(HOME, "emulator_codebases/eden/build/bin/eden.app/Contents/MacOS/eden")
GAME = os.path.join(os.path.expandvars("$SM_GAMEDATA_DIR"), "ultimate_13.0.2.nsp")
SD = os.path.join(HOME, ".local/share/eden/sdmc")
PROBE_DIR = os.path.join(SD, "smashprobe")


SAVE = os.path.join(HOME, ".local/share/eden/nand/user/save/0000000000000000/"
                    "E664EF6C3EE7C5E9407CEED33065AE41/01006A800016E000/save_data")
SAVE_BACKUP = os.path.join(HOME, "emulator_codebases/probe-build/switch/save_backup/save_data")


def restore_save():
    """Every run starts from the same save, so menus (last-used ruleset, unlocks) are identical."""
    import shutil
    if os.path.isdir(SAVE_BACKUP):
        shutil.rmtree(SAVE, ignore_errors=True)
        shutil.copytree(SAVE_BACKUP, SAVE)


def start():
    restore_save()
    import shutil
    shutil.rmtree(PROBE_DIR, ignore_errors=True)  # no run/ -> the plugin stays in research mode
    os.makedirs(PROBE_DIR, exist_ok=True)
    env = dict(os.environ, EDEN_PROBE_DIR=PROBE_DIR)
    subprocess.Popen([EDEN, "-g", GAME], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                     start_new_session=True)


def stop():
    subprocess.run(["pkill", "-9", "-f", "eden.app/Contents/MacOS/eden"])


def shot(out):
    png = os.path.join(PROBE_DIR, "shot.png")
    if os.path.exists(png):
        os.remove(png)
    open(os.path.join(PROBE_DIR, "shot.req"), "w").close()
    for _ in range(100):
        time.sleep(0.2)
        if os.path.exists(png) and os.path.getsize(png) > 0:
            time.sleep(0.3)
            subprocess.run(["sips", "-Z", "960", png, "--out", out], stdout=subprocess.DEVNULL, check=True)
            return
    sys.exit("no screenshot (is the game running?)")


def main():
    cmd = sys.argv[1]
    if cmd == "start":
        start()
    elif cmd == "stop":
        stop()
    elif cmd == "shot":
        shot(sys.argv[2])
    elif cmd == "send":
        with open(os.path.join(PROBE_DIR, "ctl.tmp"), "w") as f:
            f.write(sys.argv[2].replace(";", "\n") + "\n")
        os.replace(os.path.join(PROBE_DIR, "ctl.tmp"), os.path.join(PROBE_DIR, "ctl.txt"))
    elif cmd == "log":
        n = int(sys.argv[2]) if len(sys.argv) > 2 else 30
        subprocess.run(["tail", f"-{n}", os.path.join(PROBE_DIR, "debug.log")])
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
