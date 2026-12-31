#!/usr/bin/env python3
"""tools_mii_keys: Ultimate's Miis get the portrait the app asks for (FIX1227, a player's report: the grid stuck at 86/89).

Ultimate's Miis wear Smash 4's guest heads when Smash 4 is open, and their bake keys mix in Smash 4's source. The app's
background bakes run `portraitbake --games ultimate`. portraitbake now opens Smash 4 beside Ultimate when the player has it and
the Miis are being baked, so that bake is the one the app (with both games open) looks up. Checked here: a Mii Brawler baked by
`--games ultimate` is "up to date" for a run with `--games sm4sh,ultimate`, which keys it as the app does.

Usage: test_mii_keys.py PORTRAITBAKE. Needs $ULT_ARC and $SM4SH_WUA (the player's own files; skipped, exit 77, without them)
and ultx ($ULTX). Everything goes to a scratch folder ($ULTPREP_TEST_DIR, else the system's temp folder), removed at the end.
"""
import os
import shutil
import subprocess
import sys
import tempfile


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    exe = sys.argv[1]
    arc, wua = os.environ.get("ULT_ARC", ""), os.environ.get("SM4SH_WUA", "")
    if not (arc and os.path.isfile(arc) and wua and os.path.exists(wua)):
        print("SKIP: needs $ULT_ARC and $SM4SH_WUA")
        return 77
    # ultx prepares Ultimate's data.arc (ultprep.h): $ULTX, else the checkout's own build (a worktree has none until it's built)
    ultx = os.environ.get("ULTX") or os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                                                  "tools", "import", "ultimate", "target", "release", "ultx")
    if not os.access(ultx, os.X_OK):
        print("SKIP: needs ultx (%s: set $ULTX, or build tools/import/ultimate)" % ultx)
        return 77
    base = os.environ.get("ULTPREP_TEST_DIR") or None
    root = tempfile.mkdtemp(prefix="tools_mii_keys.", dir=base)
    try:
        cache, out = os.path.join(root, "cache"), os.path.join(root, "out")
        os.makedirs(cache), os.makedirs(out)
        lib = os.path.join(root, "library.txt")
        with open(lib, "w") as f:
            f.write("source\t%s\nsource\t%s\n" % (arc, wua))
        env = dict(os.environ)
        # only the scratch library and cache: no game named by a variable, no label or move-script folder of the player's
        for k in ("ULT_ARC", "SM4SH_WUA", "SM4SH_IMG", "MELEE_ISO", "BRAWL_ISO", "SSB64_ROM", "SM_GAMEDATA_DIR", "ULT_LABELS_DIR",
                  "ULT_ACMD_DIR", "ULT_EXTRACT_DIR", "ULT_HASHES"):
            env.pop(k, None)
        env.update(SM_CACHE_DIR=cache, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0")

        def bake(games):
            cmd = [exe, "--out", out, "--cache-dir", cache, "--library", lib, "--games", games, "--fighters", "mii_brawler",
                   "--costumes", "0", "--jobs", "1", "--threads", "2", "--import-threads", "1"]
            p = subprocess.run(cmd, env=env, cwd=root, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace",
                               timeout=500)
            lines = [l for l in p.stdout.splitlines() if l.startswith("[") or "opened too" in l or "checked in" in l]
            print("--games %s: exit %d" % (games, p.returncode))
            for l in lines:
                print("  " + l)
            if p.returncode != 0:
                print(p.stdout[-3000:])
            return p.returncode, p.stdout

        rc1, o1 = bake("ultimate")
        rc2, o2 = bake("sm4sh,ultimate")
        fails = []
        if rc1 or rc2:
            fails.append("portraitbake failed (exit %d, %d)" % (rc1, rc2))
        if "Smash 4 opened too" not in o1:
            fails.append("--games ultimate didn't open Smash 4 for the Miis")
        if "ultimate mii_brawler c0: baked" not in o1:
            fails.append("--games ultimate didn't bake Ultimate's Mii Brawler")
        if "ultimate mii_brawler c0: up to date" not in o2:
            fails.append("the app's key (Smash 4 open) isn't the bake --games ultimate made: Ultimate's Mii Brawler was baked again")
        for f in fails:
            print("FAIL: " + f)
        print("tools_mii_keys: %s" % ("ok" if not fails else "%d failure(s)" % len(fails)))
        return 1 if fails else 0
    finally:
        shutil.rmtree(root, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
