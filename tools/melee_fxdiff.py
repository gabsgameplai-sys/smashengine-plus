#!/usr/bin/env python3
"""Melee effect requests, the game's against ours.

    tools/melee_fxdiff.py PROBE_LOG OURS_FX [--ids 1057,1052] [--tol 0.01]

PROBE_LOG is the Dolphin probe's log (`<trace>.probe.log`, the "fx sync|async ID gobj ..." lines the
efSync_Spawn / efAsync_Spawn hooks write); OURS_FX is `meleesim --fx-out`. Only the effect ids in --ids
(default: every id ours emits plus the item despawn ids 0x421 0x41C 0x40C 0x237) are compared, per tick:
GAME ONLY / OURS ONLY rows, and the position when the game's call carried a position pointer.
Exit status 1 when anything differs. docs/porting/melee.md "Item despawn".
"""
import argparse
import json
import re
import sys
from collections import defaultdict

DESPAWN_IDS = {0x421, 0x41C, 0x40C, 0x237}
ROW = re.compile(r"tick (\d+): fx (sync|async) (\d+) gobj ([0-9a-f]+) (?:p=[0-9a-f]+ (\S+) (\S+) (\S+)|a=[0-9a-f]+)")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("probe_log")
    ap.add_argument("ours")
    ap.add_argument("--ids", help="comma-separated decimal or 0x ids")
    ap.add_argument("--tol", type=float, default=0.01)
    a = ap.parse_args()
    game = defaultdict(list)
    for l in open(a.probe_log):
        m = ROW.search(l)
        if m and m.group(2) == "sync":
            pos = tuple(float(m.group(i)) for i in (5, 6, 7)) if m.group(5) else None
            game[(int(m.group(1)), int(m.group(3)))].append(pos)
    ours = defaultdict(list)
    for l in open(a.ours):
        d = json.loads(l)
        ours[(d["tick"], d["gfx"])].append(tuple(d["pos"]))
    ids = {int(x, 0) for x in a.ids.split(",")} if a.ids else DESPAWN_IDS | {k[1] for k in ours}
    bad = 0
    for key in sorted(set(game) | set(ours)):
        if key[1] not in ids:
            continue
        g, o = game.get(key, []), ours.get(key, [])
        tag = "tick %d id %#x" % key
        if len(g) > len(o):
            print("GAME ONLY", tag, "x%d" % (len(g) - len(o)), g[len(o):]); bad += 1
        elif len(o) > len(g):
            print("OURS ONLY", tag, "x%d" % (len(o) - len(g)), o[len(g):]); bad += 1
        for gp, op in zip(g, o):
            if gp and any(abs(x - y) > a.tol for x, y in zip(gp, op)):
                print("POS DIFF ", tag, "game", gp, "ours", op); bad += 1
    n = sum(len(v) for k, v in game.items() if k[1] in ids)
    print("%d game requests of the compared ids, %d differing rows" % (n, bad))
    return 1 if bad else 0


sys.exit(main())
