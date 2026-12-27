#!/usr/bin/env python3
"""camdiff.py: our Brawl match camera against the game's, per tick (docs/porting/brawl-facts.md "Camera").

    camdiff.py GAME.cam.jsonl OURS.cam.jsonl [--from T] [--to T] [--worst N] [--csv F]

GAME is the Dolphin probe's sidecar (BRAWL_PROBE_CAM=1; tools/camrec.sh), OURS is `brawlsim ... --cam-out`. Compared every tick from
--from (default 209: the controller's first running tick is 208) on: the eye and the interest (stage units) and the field of view
(degrees) of the main camera. Prints max / mean / rms error per quantity and the worst ticks. Exit 1 when --tol (default 0.5 units,
0.01 degrees) is exceeded by the mean.
"""
import argparse, json, math, os, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import camtl


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("game")
    ap.add_argument("ours")
    ap.add_argument("--from", dest="lo", type=int, default=209)
    ap.add_argument("--to", dest="hi", type=int, default=10 ** 9)
    ap.add_argument("--worst", type=int, default=5)
    ap.add_argument("--csv")
    ap.add_argument("--tol", type=float, default=0.5)
    a = ap.parse_args()
    game = {r.tick: r for r in camtl.load(a.game)}
    ours = {}
    for l in open(a.ours):
        l = l.strip()
        if l:
            d = json.loads(l)
            ours[d["tick"]] = d
    errs = []
    for t in sorted(ours):
        if t < a.lo or t > a.hi or t not in game:
            continue
        g = game[t].cam(0)
        o = ours[t]
        de = math.dist(g["eye"], o["eye"])
        da = math.dist(g["at"], o["at"])
        df = abs(g["fovy"] - o["fov"])
        errs.append((t, de, da, df, [g["eye"][i] - o["eye"][i] for i in range(3)]))
    if not errs:
        print("no common ticks")
        return 2
    def stat(name, k):
        v = [e[k] for e in errs]
        print(f"  {name:6s} max {max(v):9.4f}  mean {sum(v) / len(v):9.4f}  rms {math.sqrt(sum(x * x for x in v) / len(v)):9.4f}")
    print(f"{len(errs)} ticks {errs[0][0]}..{errs[-1][0]}: error ours - game (stage units, degrees)")
    stat("eye", 1)
    stat("at", 2)
    stat("fov", 3)
    for k, name in enumerate("xyz"):
        v = [abs(e[4][k]) for e in errs]
        print(f"  eye.{name}  max {max(v):9.4f}  mean {sum(v) / len(v):9.4f}")
    print("worst eye ticks:", " ".join(f"t{e[0]}:{e[1]:.3f}" for e in sorted(errs, key=lambda e: -e[1])[:a.worst]))
    if a.csv:
        with open(a.csv, "w") as f:
            f.write("tick,eye_err,at_err,fov_err\n")
            for e in errs:
                f.write(f"{e[0]},{e[1]:.5f},{e[2]:.5f},{e[3]:.6f}\n")
    mean = sum(e[1] for e in errs) / len(errs)
    return 0 if mean <= a.tol else 1


if __name__ == "__main__":
    sys.exit(main())
