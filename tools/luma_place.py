#!/usr/bin/env python3
"""luma_place.py GAME_TRACE OURS_TRACE [--game sm4sh|ultimate] [--from T] [--to T] [--skip A-B]... [--tol U] [--port P] [--list]

Rosalina's Luma's place, the game's against ours, tick by tick.

The game's trace lists the Luma as an item (Smash 4: kind 154; Ultimate: kind 230, id 1000), ours as a companion body whose
simulator writes the same item row (sm4shsim with `#! bodies` / `bodies`, sm4sh_tico.c; ultimatesim's ult_tico_trace_row). The
suite leaves the items of Rosalina's Smash 4 scenarios out (items.*: the Luma's other fields, its state and motion numbers, are
the game's own), so this compares the one thing the player sees: where it floats, relative to Rosalina (port P, default 0), in x
by her facing and in y.

Prints, per run of ticks with the same Rosalina status, the largest difference and the tick it is at; then the worst tick.
Exit 0 when every compared tick is within --tol (default 0.5 units), 1 otherwise, 2 on a missing file or no tick to compare.
--list prints every tick (game's place, ours, the difference). Ticks where either trace has no Luma (out of play, its
entrance before it is listed) are skipped and counted.
"""
import argparse
import json
import sys

KIND = {"sm4sh": 154, "ultimate": 230}


def load(path, kind, port):
    rows = {}
    with open(path) as f:
        for line in f:
            line = line.strip()
            if not line or line[0] != "{":
                continue
            r = json.loads(line)
            t = r.get("tick")
            ros = next((p for p in r.get("fighters", []) if p.get("port", 0) == port), None)
            luma = next((i for i in r.get("items", []) if i.get("kind") == kind and i.get("owner", port) == port), None)
            if t is None or ros is None:
                continue
            rows[t] = (ros, luma)
    return rows


def rel(ros, luma):
    fx = -1.0 if ros.get("facing", 1) < 0 else 1.0
    return ((luma["pos"][0] - ros["pos"][0]) * fx, luma["pos"][1] - ros["pos"][1])


def ranges(specs):
    out = []
    for s in specs or []:
        a, _, b = s.partition("-")
        out.append((int(a), int(b or a)))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("game_trace")
    ap.add_argument("ours_trace")
    ap.add_argument("--game", choices=sorted(KIND), default=None, help="default: the traces' own \"game\" field")
    ap.add_argument("--from", dest="t0", type=int, default=0)
    ap.add_argument("--to", dest="t1", type=int, default=1 << 30)
    ap.add_argument("--skip", action="append", help="ticks A-B left out (repeatable)")
    ap.add_argument("--tol", type=float, default=0.5)
    ap.add_argument("--port", type=int, default=0)
    ap.add_argument("--list", action="store_true")
    a = ap.parse_args()
    game = a.game
    if not game:
        try:
            with open(a.game_trace) as f:
                game = json.loads(f.readline()).get("game")
        except (OSError, ValueError):
            game = None
    if game not in KIND:
        print("luma_place: pass --game sm4sh|ultimate", file=sys.stderr)
        return 2
    try:
        g = load(a.game_trace, KIND[game], a.port)
        o = load(a.ours_trace, KIND[game], a.port)
    except OSError as e:
        print("luma_place: %s" % e, file=sys.stderr)
        return 2
    skip = ranges(a.skip)
    worst = (0.0, None)
    runs = []   # [status, first, last, max, tick of max]
    n = missing = 0
    for t in sorted(g):
        if t < a.t0 or t > a.t1 or any(lo <= t <= hi for lo, hi in skip):
            continue
        gr, gl = g[t]
        orow = o.get(t)
        if gl is None or orow is None or orow[1] is None:
            if gl is not None:
                missing += 1
            continue
        gx, gy = rel(gr, gl)
        ox, oy = rel(orow[0], orow[1])
        d = max(abs(gx - ox), abs(gy - oy))
        n += 1
        st = gr.get("state")
        if not runs or runs[-1][0] != st or runs[-1][2] != t - 1:
            runs.append([st, t, t, d, t])
        r = runs[-1]
        r[2] = t
        if d > r[3]:
            r[3], r[4] = d, t
        if d > worst[0] or worst[1] is None:
            worst = (d, t)
        if a.list:
            print("%5d st %4s  game (%8.3f %8.3f)  ours (%8.3f %8.3f)  diff %.3f" % (t, st, gx, gy, ox, oy, d))
    if not n:
        print("luma_place: no tick has the Luma in both traces", file=sys.stderr)
        return 2
    if not a.list:
        for st, t0, t1, d, td in runs:
            flag = "  <-- over %.2f" % a.tol if d > a.tol else ""
            print("%5d .. %5d  Rosalina status %4s  max %.3f at %d%s" % (t0, t1, st, d, td, flag))
    ok = worst[0] <= a.tol
    print("luma_place: %s: %d ticks compared%s, worst %.3f at tick %d (tolerance %.2f): %s" % (
        game, n, ", %d without our Luma" % missing if missing else "", worst[0], worst[1], a.tol, "ok" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
