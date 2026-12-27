#!/usr/bin/env python3
"""test_app_nodefaults.py: the app finds no game and no developer cache without a library, flag or variable (ctest tools_app_nodefaults).

Runs smashengine headless (--quick, nothing audible, no window) with every game variable ($SSB64_ROM, $MELEE_ISO, $BRAWL_ISO,
$SM4SH_WUA, $ULT_ARC), $SM_GAMEDATA_DIR and $SM_CACHE_DIR removed from its environment, an empty game library and its settings in a
fresh folder. Checks that it reports every game not found and no game data opened (and exits with failure, as it does then), and
that nothing in its output names a developer volume: there is no compiled-in game location or cache root (engine/core/sm_imagepath.h,
sm_cache.h). Skips (77) without the binary.

    tools/test_app_nodefaults.py [SMASHENGINE]
"""
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
UNSET = ("SSB64_ROM", "MELEE_ISO", "BRAWL_ISO", "SM4SH_WUA", "SM4SH_IMG", "ULT_ARC", "SM_GAMEDATA_DIR", "SM_CACHE_DIR", "SMASHDATA",
         "SM_THEMES_DIR")
GAMES = ("SSB64", "Melee", "Brawl", "Smash 4", "Ultimate")


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "smashengine")
    if not os.path.exists(exe):
        print("SKIP: no %s" % exe)
        return 77
    with tempfile.TemporaryDirectory(prefix="sm_nodefaults_") as base:
        lib = os.path.join(base, "library.txt")
        open(lib, "w").close()
        env = {k: v for k, v in os.environ.items() if k not in UNSET}
        env.update(SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SMASHENGINE_SETTINGS=os.path.join(base, "settings.ini"))
        cmd = [exe, "--library", lib, "--log-dir", os.path.join(base, "logs"), "--no-pads", "--headless", "--quick",
               "--screenshot", os.path.join(base, "out.png"), "--ticks", "1"]
        p = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=120)
        out = p.stdout
    fails = []
    for g in GAMES:
        if "gamedata: %s: not found" % g not in out:
            fails.append("%s not reported as not found" % g)
    if "no game data opened" not in out:
        fails.append("no 'no game data opened' line")
    if p.returncode == 0:
        fails.append("exit status 0 with no game")
    for bad in ("/Volumes/", "smash_stuff"):
        if bad in out:
            fails.append("output names a developer path (%s)" % bad)
    for f in fails:
        print("FAIL " + f)
    if fails:
        print(out[-4000:])
        return 1
    print("test_app_nodefaults: ok (every game absent, no developer path)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
