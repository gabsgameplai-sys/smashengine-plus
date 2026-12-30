#!/usr/bin/env python3
"""test_app_entry_props.py: the loading screen waits for Smash 4 entrance props with the fighters (ctest tools_app_entry_props).

A Smash 4 fighter's entrance prop (Mario's pipe, Luigi's pipe: sm4sh_match.c kEntryArticles) was asked for at its first drawn frame, so
on a slow load (a sanitized build, a slow disk) it came in after the entrance was over: the 2026-12-28 playtest's "Mario's missing his
pipe in his entrance". The match's model requests now count them: a Mario-vs-Luigi match waits for 2 fighters, the stage and 2 pipes
("models at N ms (5 of 5)" in the match-start line); a pair with one prop waits for 4, a pair with none (Ness, Marth) for 3.

Skips (77) without a binary or Smash 4 data. SDL's dummy audio driver, --headless, an empty library and a temporary log folder.

    tools/test_app_entry_props.py [SMASHENGINE]   (default: build-fe/smashengine)
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SKIP = 77
MODELS = re.compile(r"models at (\d+) ms \((\d+) of (\d+)\)")


def run(exe, tmp, f1, f2):
    lib = os.path.join(tmp, "library.txt")
    open(lib, "w").close()
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SMASHENGINE_SETTINGS=os.path.join(tmp, "settings.ini"))
    cmd = [exe, "--headless", "--library", lib, "--log-dir", os.path.join(tmp, "logs"), "--games", "sm4sh", "--no-pads", "--no-picks", "--quick",
           "--game", "sm4sh", "--fighter", f1, "--game2", "sm4sh", "--fighter2", f2, "--window", "320x180", "--ticks", "60",
           "--screenshot", os.path.join(tmp, f1 + "_" + f2 + ".png")]
    r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=300)
    return r.returncode, r.stdout + r.stderr


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "smashengine")
    if not os.path.exists(exe):
        print(f"skip: no smashengine ({exe})")
        return SKIP
    tmp = tempfile.mkdtemp(prefix="entryprops_", dir="/tmp/smashengine" if os.path.isdir("/tmp/smashengine") else None)
    fails = []
    try:
        # (fighter, fighter, requests the match waits for: 2 bodies, the stage and the entrance props of the pair)
        for f1, f2, want in (("mario", "luigi", 5), ("mario", "ness", 4), ("ness", "marth", 3)):
            rc, log = run(exe, tmp, f1, f2)
            if "no game data opened" in log or "Smash 4: not found" in log:
                print("skip: no Smash 4 data")
                return SKIP
            m = MODELS.search(log)
            if rc or not m:
                fails.append(f"{f1} vs {f2}: exit {rc}, no 'models at' line")
            elif int(m.group(3)) != want or m.group(2) != m.group(3):
                fails.append(f"{f1} vs {f2}: the match waited for {m.group(2)} of {m.group(3)} requests, expected {want} of {want}")
            else:
                print(f"ok {f1} vs {f2}: {m.group(2)} of {m.group(3)}")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    for f in fails:
        print("FAIL", f)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
