#!/usr/bin/env python3
"""Build the warm pool's Eden bundle (docs/PLAYTEST.md "Warm pool", probes/switch/NOTES.md "Warm pool") without touching
Eden's source tree or its build dir.

The pool's windowed Edens need one Eden change, `eden-window-park.patch` (src/yuzu/main_window.cpp: EDEN_PROBE_PARK_WINDOW
shows the main window invisible and inert, opacity 0, transparent for input, never focused, behind every window; `window.req`
"show" in EDEN_PROBE_DIR makes it an ordinary window and raises it; on Eden's `probes` branch). Until eden.app is rebuilt
with it, this script makes a bundle that has it: main_window.cpp is copied to a scratch folder (and patched if the tree lacks
the change), compiled with the compile command ninja recorded for it, and the Qt app is relinked with the recorded link line
(that one object swapped) into a copy of eden.app marked LSUIElement (an agent app: no Dock icon, never activated on launch,
as tools/emu_bg.py's EdenBG.app):
    $EMU_MATCH_CACHE/build/EdenPool.app      (default $SM_CACHE_DIR/emu/build/EdenPool.app; --out PATH)
Each pool slot then runs from its own copy of it (tools/emu_bg.py eden_pool_slot_bundle: its own bundle id, so its own Metal
compiler cache). The bundle is not replaced while an Eden runs from it (stop the pool first, or build to --out). Rerun after
Eden is rebuilt (tools/emu_bg.py eden_pool_bundle says when the copy is older than eden.app).
"""
import argparse
import os
import plistlib
import shlex
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "../../tools"))
import emu_bg  # noqa: E402

EDEN = os.path.expanduser("~/emulator_codebases/eden")
BUILD = os.path.join(EDEN, "build")
WORK = "/tmp/smashengine/pool_eden/build"
OPENSSL_OLD = "/opt/homebrew/Cellar/openssl@3/"   # (as build_headless_eden.py: Homebrew's versioned path may have moved)
OBJ = "src/yuzu/CMakeFiles/yuzu.dir/main_window.cpp.o"


def ninja_commands(target):
    return subprocess.run(["ninja", "-C", BUILD, "-t", "commands", target], capture_output=True, text=True,
                          check=True).stdout.strip().split("\n")


def fix(args):
    return ["/opt/homebrew/opt/openssl@3/lib/" + os.path.basename(x) if OPENSSL_OLD in x else x for x in args]


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--out", help="the bundle to write (default $EMU_MATCH_CACHE/build/EdenPool.app)")
    a = ap.parse_args()
    app = os.path.abspath(a.out) if a.out else os.path.join(emu_bg.CACHE, "EdenPool.app")
    busy = [pid for pid, cmd in emu_bg.eden_procs() if cmd.startswith(app + "/")]
    if busy:
        sys.exit(f"build_pool_eden: {app} is running (pids {', '.join(map(str, busy))}): stop the pool first or pass --out")
    os.makedirs(WORK, exist_ok=True)
    src = os.path.join(WORK, "main_window.cpp")
    shutil.copy(os.path.join(EDEN, "src/yuzu/main_window.cpp"), src)
    patch = os.path.join(HERE, "eden-window-park.patch")
    text = open(src, "rb").read()
    if emu_bg.WINDOW_PARK_MARK.encode() in text:
        print("main_window.cpp already has the window park (Eden's probes branch): building it as it is")
    elif b"EDEN_PROBE_PARK_WINDOW" in text:
        sys.exit("build_pool_eden: Eden's main_window.cpp has the old window park (off screen, 0cc075e): update Eden's probes branch")
    else:
        subprocess.run(["patch", "-s", src, patch], check=True)

    cmds = ninja_commands("bin/eden.app/Contents/MacOS/eden")
    comp = next(c for c in cmds if c.rstrip().endswith("src/yuzu/main_window.cpp") and " -c " in c)
    a = shlex.split(comp)
    obj = os.path.join(WORK, "main_window.cpp.o")
    a = a[:a.index("-MD")] + ["-I" + os.path.join(EDEN, "src/yuzu"), "-o", obj, "-c", src]
    print("compiling main_window.cpp (about a minute)", flush=True)
    subprocess.run(a, cwd=BUILD, check=True)

    link = cmds[-1].strip()
    if link.startswith(": && "):
        link = link[5:]
    if link.endswith(" && :"):
        link = link[:-5]
    a = fix(shlex.split(link))
    if OBJ not in a:
        sys.exit(f"build_pool_eden: the link line has no {OBJ}")
    a = [obj if x == OBJ else x for x in a]
    exe = os.path.join(WORK, "eden-pool")
    a[a.index("-o") + 1] = exe
    subprocess.run(a, cwd=BUILD, check=True, stderr=subprocess.DEVNULL)

    tmp = app + ".new"
    shutil.rmtree(tmp, ignore_errors=True)
    shutil.copytree(os.path.join(BUILD, "bin/eden.app"), tmp, symlinks=True)
    shutil.copy(exe, os.path.join(tmp, "Contents/MacOS/eden"))
    pl = os.path.join(tmp, "Contents/Info.plist")
    with open(pl, "rb") as f:
        raw = f.read()
    info = plistlib.loads(raw[raw.find(b"<?xml"):] if b"<?xml" in raw else raw)   # (a licence comment before it)
    info["LSUIElement"] = True
    info["CFBundleExecutable"] = "eden"
    info["CFBundleIdentifier"] = info.get("CFBundleIdentifier", "eden") + ".pool"
    with open(pl, "wb") as f:
        plistlib.dump(info, f)
    subprocess.run(["codesign", "--force", "--deep", "-s", "-", tmp], capture_output=True)
    shutil.rmtree(app, ignore_errors=True)
    os.rename(tmp, app)
    print("built", app)
    return 0


if __name__ == "__main__":
    sys.exit(main())
