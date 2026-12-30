#!/usr/bin/env python3
"""Rosalina's Luma's follow place in Smash 4 and Ultimate against the game's records (R4-LUMA). SKIPs (77) without a simulator,
the game data or the traces.

    tools/test_luma_place.py --sm4shsim BIN --ultimatesim BIN

Runs tests/<game>/sp_rosetta_luma_follow.txt (her entrance, standing, walking, dashing and running, turning, turn dash, jumps,
fast fall, landings, crouch, shield) through each game's simulator and compares the Luma's place relative to her with the game's
(tools/luma_place.py, 0.5 units): the suite leaves the Smash 4 scenarios' items out, so this is the check that keeps the place.
The traces are $SM_TRACES/<game>/sp_rosetta_luma_follow.jsonl (default build-sim/).

Left out: Ultimate's walk start right after the wait's front ease, 941 .. 950 (0.62 at 944: the law does not take her first two walk
ticks' displacement there; divergence ult.tico.walk-start).
"""
import argparse
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TR = os.environ.get("SM_TRACES", os.path.join(ROOT, "build-sim"))
NAME = "sp_rosetta_luma_follow"
CASES = (
    ("sm4sh", [], []),
    ("ultimate", ["ULT_LUA=all", "ULT_LUA_SPECIALS=all"], ["--skip", "941-950"]),
)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sm4shsim")
    ap.add_argument("--ultimatesim")
    a = ap.parse_args()
    sims = {"sm4sh": a.sm4shsim, "ultimate": a.ultimatesim}
    data = os.environ.get("SM_GAMEDATA_DIR")
    ran = 0
    fail = 0
    with tempfile.TemporaryDirectory() as tmp:
        for game, env, extra in CASES:
            sim = sims[game]
            trace = os.path.join(TR, game, NAME + ".jsonl")
            missing = [p for p in (sim, trace) if not p or not os.path.exists(p)]
            if missing or not data:
                print("SKIP %s: missing %s" % (game, ", ".join(missing) or "SM_GAMEDATA_DIR"))
                continue
            out = os.path.join(tmp, game + ".jsonl")
            e = dict(os.environ, SDL_AUDIO_DRIVER="dummy")
            e.update(kv.split("=", 1) for kv in env)
            r = subprocess.run([sim, "--inputs", os.path.join(ROOT, "tests", game, NAME + ".txt"), "--trace", trace, "--out", out],
                               env=e, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=600)
            if r.returncode != 0 or not os.path.exists(out):
                print("FAIL %s: the simulator exited %d" % (game, r.returncode))
                fail += 1
                continue
            r = subprocess.run([sys.executable, os.path.join(ROOT, "tools", "luma_place.py"), trace, out, "--tol", "0.5"] + extra,
                               capture_output=True, text=True)
            print(r.stdout.strip().splitlines()[-1] if r.stdout.strip() else r.stderr.strip())
            ran += 1
            if r.returncode != 0:
                print(r.stdout)
                fail += 1
    if fail:
        return 1
    return 0 if ran else 77


if __name__ == "__main__":
    sys.exit(main())
