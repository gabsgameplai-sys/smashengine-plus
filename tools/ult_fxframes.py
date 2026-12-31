#!/usr/bin/env python3
"""Numbers for one hit effect against the game's frames, tick by tick (research/ultimate/graphics.md, effects round 5).

    tools/ult_fxframes.py GAMEDIR GAMEBGDIR OURS_PREFIX OURS_BG_PREFIX FIRST_GAME_TICK OURS_TICKS [--crop WxH+X+Y] [--thr N]

GAMEDIR / GAMEBGDIR hold shot_<tick>.png of the game with and without the effect (tools/ult_fxshot.py, the second one recorded with
--fx-suppress <hashes of the effect's requests>: the same scene, camera and fighters, so the difference is the effect only);
OURS_PREFIX / OURS_BG_PREFIX are the app's --shot-at files <prefix>_<tick>.png with the effect and with SM_ULTFX_EMIT=none; the
i-th of OURS_TICKS (comma separated) is paired with game tick FIRST_GAME_TICK + i. Per pair tools/ult_fxdiff.py's numbers are
printed on one line: pixels (game / ours), bounding box size, principal-axis angle, centroid offset. Frames are game data: keep
them inside or outside the repo.
"""
import argparse
import json
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("gamedir")
    ap.add_argument("gamebgdir")
    ap.add_argument("ours")
    ap.add_argument("oursbg")
    ap.add_argument("first", type=int)
    ap.add_argument("ticks")
    ap.add_argument("--crop", default="900x800+400+250")
    ap.add_argument("--thr", type=int, default=40)
    a = ap.parse_args()
    print("%-5s %-9s %-9s %-7s %-12s %-12s %-8s %-8s %s" % ("tick", "px game", "px ours", "ratio", "game w x h", "ours w x h", "angle g", "angle o", "d centroid"))
    for i, t in enumerate(a.ticks.split(",")):
        gt = a.first + i
        cmd = [sys.executable, os.path.join(HERE, "ult_fxdiff.py"), "--json", "--thr", str(a.thr), "--crop", a.crop,
               "--bg", os.path.join(a.gamebgdir, "shot_%04d.png" % gt), "--bg2", "%s_%s.png" % (a.oursbg, t),
               os.path.join(a.gamedir, "shot_%04d.png" % gt), "%s_%s.png" % (a.ours, t)]
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode:
            print(gt, "failed:", r.stderr.strip()[-120:])
            continue
        o = json.loads(r.stdout)
        g, u, d = o["game"], o["ours"], o.get("delta", {})
        gs = "%dx%d" % (g.get("w", 0), g.get("h", 0)) if g["pixels"] else "-"
        us = "%dx%d" % (u.get("w", 0), u.get("h", 0)) if u["pixels"] else "-"
        print("%-5d %-9d %-9d %-7s %-12s %-12s %-8s %-8s %s" % (gt, g["pixels"], u["pixels"], d.get("pixels_ratio", "-"), gs, us,
                                                              g.get("angle", "-"), u.get("angle", "-"), d.get("centroid_px", "-")))


if __name__ == "__main__":
    main()
