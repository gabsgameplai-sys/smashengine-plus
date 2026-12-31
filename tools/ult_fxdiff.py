#!/usr/bin/env python3
"""Numeric effect-region comparison between the game's frame and ours (ImageMagick for decoding, no PIL).

    tools/ult_fxdiff.py --bg BG.png GAME.png OURS.png [--bg2 BG2.png] [--thr 24] [--crop WxH+X+Y] [--json]

The effect region of a frame is every pixel that differs from the same scene without the effect (BG for the game, BG2 for ours,
default BG: the two sides must then share a camera, see effects-lessons round 4, SM_MATCH_CAMERA). Per side the script prints the
pixel count, the bbox, the centroid, the principal-axis angle (degrees from the x axis) and the mean colour; then the deltas
(ours - game). A later round can put a bound on each (bbox within 10%, centroid within 8 px, angle within 8 degrees).
Images are scaled to the game's size first when they differ. Frames are game data: they may be kept inside or outside the repo.
"""
import argparse
import json
import math
import subprocess
import sys


def load(path, crop=None, size=None):
    cmd = ["magick", path]
    if size:
        cmd += ["-resize", "%dx%d!" % size]
    if crop:
        cmd += ["-crop", crop, "+repage"]
    cmd += ["-depth", "8", "rgb:-"]
    raw = subprocess.run(cmd, check=True, capture_output=True).stdout
    dims = subprocess.run(["magick", "identify", "-format", "%w %h"] + ([] if not crop else []) + [path],
                          check=True, capture_output=True, text=True).stdout.split()
    return raw, (int(dims[0]), int(dims[1]))


def size_after(path, crop, size):
    cmd = ["magick", path]
    if size:
        cmd += ["-resize", "%dx%d!" % size]
    if crop:
        cmd += ["-crop", crop, "+repage"]
    cmd += ["-format", "%w %h", "info:"]
    w, h = subprocess.run(cmd, check=True, capture_output=True, text=True).stdout.split()
    return int(w), int(h)


def region(img, bg, w, h, thr):
    n = cnt = 0
    sx = sy = sxx = syy = sxy = 0.0
    r = g = b = 0
    xs, ys = [], []
    x0 = y0 = 1 << 30
    x1 = y1 = -1
    for i in range(0, len(img) - 2, 3):
        d = max(abs(img[i] - bg[i]), abs(img[i + 1] - bg[i + 1]), abs(img[i + 2] - bg[i + 2]))
        if d < thr:
            continue
        p = i // 3
        y, x = divmod(p, w)
        cnt += 1
        sx += x; sy += y; sxx += x * x; syy += y * y; sxy += x * y
        r += img[i]; g += img[i + 1]; b += img[i + 2]
        x0 = min(x0, x); x1 = max(x1, x); y0 = min(y0, y); y1 = max(y1, y)
        xs.append(x); ys.append(y)
    if not cnt:
        return {"pixels": 0}
    mx, my = sx / cnt, sy / cnt
    cxx, cyy, cxy = sxx / cnt - mx * mx, syy / cnt - my * my, sxy / cnt - mx * my
    ang = 0.5 * math.degrees(math.atan2(2 * cxy, cxx - cyy))
    xs.sort(); ys.sort()
    lo, hi = int(cnt * 0.02), min(cnt - 1, int(cnt * 0.98))   # the 2nd..98th percentile box: a few stray pixels of scene noise don't set it
    return {"pixels": cnt, "bbox": [x0, y0, x1, y1], "w": xs[hi] - xs[lo] + 1, "h": ys[hi] - ys[lo] + 1, "full_w": x1 - x0 + 1, "full_h": y1 - y0 + 1,
            "centroid": [round(mx, 1), round(my, 1)], "angle": round(ang, 1),
            "colour": [round(r / cnt), round(g / cnt), round(b / cnt)]}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("game")
    ap.add_argument("ours")
    ap.add_argument("--bg", required=True, help="the game's scene without the effect")
    ap.add_argument("--bg2", help="our scene without the effect (default: --bg)")
    ap.add_argument("--thr", type=int, default=24)
    ap.add_argument("--crop", help="ImageMagick geometry WxH+X+Y, applied on the game's pixel grid")
    ap.add_argument("--json", action="store_true")
    a = ap.parse_args()
    gsize = tuple(int(v) for v in subprocess.run(["magick", "identify", "-format", "%w %h", a.game],
                                                 check=True, capture_output=True, text=True).stdout.split())
    w, h = size_after(a.game, a.crop, None)
    out = {}
    for name, path, bgp in (("game", a.game, a.bg), ("ours", a.ours, a.bg2 or a.bg)):
        sz = gsize if name == "ours" else None
        img = subprocess.run(["magick", path] + (["-resize", "%dx%d!" % gsize] if sz else []) +
                             (["-crop", a.crop, "+repage"] if a.crop else []) + ["-depth", "8", "rgb:-"],
                             check=True, capture_output=True).stdout
        bgd = subprocess.run(["magick", bgp, "-resize", "%dx%d!" % gsize] +
                             (["-crop", a.crop, "+repage"] if a.crop else []) + ["-depth", "8", "rgb:-"],
                             check=True, capture_output=True).stdout
        out[name] = region(img, bgd, w, h, a.thr)
    g, o = out["game"], out["ours"]
    if g["pixels"] and o["pixels"]:
        out["delta"] = {"pixels_ratio": round(o["pixels"] / g["pixels"], 2),
                        "w_ratio": round(o["w"] / g["w"], 2), "h_ratio": round(o["h"] / g["h"], 2),
                        "centroid_px": [round(o["centroid"][0] - g["centroid"][0], 1),
                                        round(o["centroid"][1] - g["centroid"][1], 1)],
                        "angle_deg": round(o["angle"] - g["angle"], 1),
                        "colour": [o["colour"][i] - g["colour"][i] for i in range(3)]}
    if a.json:
        json.dump(out, sys.stdout, indent=1)
        print()
    else:
        for k in ("game", "ours", "delta"):
            if k in out:
                print("%-6s %s" % (k, out[k]))


if __name__ == "__main__":
    main()
