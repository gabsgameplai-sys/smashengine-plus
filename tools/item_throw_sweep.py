#!/usr/bin/env python3
"""The item-throw sweep: every Ultimate fighter takes Link's Remote Bomb and throws it with each input the game reads (the C-stick, the
stick flicked, held or tilted with A, A alone; on the floor and in a short and a full hop; facing right and left), and the throw must be
the game's: the motion, the item's way and the facing after (tools/specials/smitemthrow.c lists what Eden showed). The playtest of
2026-12-30 (daisy-fox notes 1, 3) asked for it after the air throws went forward and the stick up with A gave the up air.

  item_throw_sweep.py [--fighters a,b] [--delay 4] [-j N] [--bin SMITEMTHROW]

One smitemthrow process per fighter (our own sim, headless, nothing audible). Prints each wrong run and a summary; exit 1 when any run
was wrong, 77 without the game's data.
"""
import argparse
import concurrent.futures as cf
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
sys.path.insert(0, os.path.join(ROOT, "tools", "dev"))
import smdev_lib as L  # noqa: E402
from aerial_sweep import roster  # noqa: E402

# Fighters whose held item is not thrown by the common ITEM_THROW: what smitemthrow prints for them is right when it matches.
# (none known yet; the Ice Climbers, Steve and Rosalina don't take the bomb in smitemthrow's set-up and are counted apart)
EXPECTED = {}


def run_one(binp, kind, delay):
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0")
    r = subprocess.run([binp, "--p", kind, "--delay", str(delay)], capture_output=True, text=True, env=env, timeout=600)
    return kind, r.returncode, r.stdout, (r.stderr.strip().splitlines() or [""])[-1]


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--fighters", help="a comma list instead of the roster")
    ap.add_argument("--delay", type=int, default=4, help="ticks after leaving the floor the air input comes (default 4)")
    ap.add_argument("-j", type=int, default=3)
    ap.add_argument("--bin")
    a = ap.parse_args()
    binp = a.bin or L.tool("smitemthrow")
    kinds = a.fighters.split(",") if a.fighters else roster("ultimate")
    wrong, failed, untaken, runs, skipped = [], [], [], 0, False
    with cf.ThreadPoolExecutor(max_workers=a.j) as ex:
        for kind, rc, out, err in ex.map(lambda k: run_one(binp, k, a.delay), kinds):
            if rc == 77:
                skipped = True
                continue
            if rc == 2:
                untaken.append(f"ultimate {kind}: {err.strip()}")
                continue
            for line in out.splitlines():
                if line.endswith(" wrong") and ": " in line:
                    runs += int(line.rsplit(": ", 1)[1].split()[0])
                elif "FAIL" in line and not (EXPECTED.get(kind) and EXPECTED[kind] in line):
                    wrong.append(line)
            if rc not in (0, 1) or (rc == 1 and not any("FAIL" in x for x in out.splitlines())):
                failed.append(f"ultimate {kind}: exit {rc} {err.strip()}")
    if skipped and not runs:
        print("ultimate: SKIP (no game data)")
        return 77
    for line in wrong + failed + untaken:
        print(line)
    print(f"ultimate: {len(kinds)} fighters, {runs} runs, {len(wrong)} wrong, {len(failed)} failed, {len(untaken)} could not take the item")
    return 1 if wrong or failed else 0


if __name__ == "__main__":
    sys.exit(main())
