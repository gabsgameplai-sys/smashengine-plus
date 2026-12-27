#!/usr/bin/env python3
"""Side-by-side comparison of the emulator's frames and ours, tick by tick, with a difference score.

    tools/fxcompare.py --dolphin DIR --ours DIR --out DIR [--ticks 200-235] [--crop x0,y0,x1,y1] [--strip N]
                       [--sheet PNG [--sheet-width 2000]]

DIR/tick_<T>.png on both sides (probes/dolphin/run_probe.py --frames, engine/frontend/tools/meleefxshot).
Writes OUT/side_<T>.png (emulator left, ours right, the absolute difference below) and OUT/strip.png
(a grid of the crops, emulator row over ours, N ticks a row), and prints per tick the mean absolute
difference over the crop (0..255) and the same over the pixels where either side changed from its own
previous frame (where the motion and the effects are). Needs Pillow and numpy.
"""
import argparse
import os
import sys

import numpy as np
from PIL import Image


def load(path, size):
    im = Image.open(path).convert("RGB")
    if im.size != size:
        im = im.resize(size, Image.BILINEAR)
    return np.asarray(im).astype(np.int16)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--dolphin", required=True)
    ap.add_argument("--ours", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--ticks")
    ap.add_argument("--crop", help="x0,y0,x1,y1 in 640x480 pixels")
    ap.add_argument("--strip", type=int, default=8)
    ap.add_argument("--sheet", help="also write the strip, tiles labelled, scaled to --sheet-width, here")
    ap.add_argument("--sheet-width", type=int, default=2000)
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    ticks = []
    if a.ticks:
        for part in a.ticks.split(","):
            lo, _, hi = part.partition("-")
            ticks += list(range(int(lo), int(hi or lo) + 1))
    else:
        for f in os.listdir(a.ours):
            if f.startswith("tick_") and f.endswith(".png"):
                ticks.append(int(f[5:-4]))
        ticks.sort()
    size = (640, 480)
    crop = tuple(int(v) for v in a.crop.split(",")) if a.crop else (0, 0, 640, 480)
    rows = []
    prev_d = prev_o = None
    scores = []
    for t in ticks:
        pd, po = os.path.join(a.dolphin, "tick_%d.png" % t), os.path.join(a.ours, "tick_%d.png" % t)
        if not (os.path.exists(pd) and os.path.exists(po)):
            continue
        d, o = load(pd, size), load(po, size)
        diff = np.abs(d - o)
        x0, y0, x1, y1 = crop
        cd, co, cf = d[y0:y1, x0:x1], o[y0:y1, x0:x1], diff[y0:y1, x0:x1]
        mad = float(cf.mean())
        moving = None
        if prev_d is not None:
            m = (np.abs(cd - prev_d).sum(axis=2) > 30) | (np.abs(co - prev_o).sum(axis=2) > 30)
            if m.any():
                moving = float(cf[m].mean())
        prev_d, prev_o = cd, co
        scores.append((t, mad, moving))
        side = np.concatenate([np.concatenate([cd, co], axis=1), np.concatenate([cf, cf], axis=1)], axis=0)
        Image.fromarray(np.clip(side, 0, 255).astype(np.uint8)).save(os.path.join(a.out, "side_%d.png" % t))
        rows.append((cd, co))
    for t, mad, mv in scores:
        print("tick %d: mean |diff| %.1f%s" % (t, mad, "" if mv is None else ", where moving %.1f" % mv))
    if scores:
        print("overall: mean |diff| %.1f over %d ticks" % (sum(s[1] for s in scores) / len(scores), len(scores)))
    if rows:
        n = a.strip
        h, w = rows[0][0].shape[:2]
        nr = (len(rows) + n - 1) // n
        img = np.zeros((nr * 2 * h, n * w, 3), np.int16)
        for i, (cd, co) in enumerate(rows):
            r, c = divmod(i, n)
            img[r * 2 * h:r * 2 * h + h, c * w:(c + 1) * w] = cd
            img[r * 2 * h + h:(r + 1) * 2 * h, c * w:(c + 1) * w] = co
        Image.fromarray(np.clip(img, 0, 255).astype(np.uint8)).save(os.path.join(a.out, "strip.png"))
        print("wrote %s" % os.path.join(a.out, "strip.png"))
        if a.sheet:
            # the strip scaled to --sheet-width, each tile labelled with its tick (emulator row over ours)
            from PIL import ImageDraw
            im = Image.fromarray(np.clip(img, 0, 255).astype(np.uint8))
            dr = ImageDraw.Draw(im)
            for i, (t, _, _) in enumerate(scores[:len(rows)]):
                r, c = divmod(i, n)
                for k, tag in ((0, "emu"), (1, "ours")):
                    x, y = c * w + 6, (r * 2 + k) * h + 4
                    dr.rectangle((x - 2, y - 2, x + 90, y + 13), fill=(0, 0, 0))
                    dr.text((x, y), "%s %d" % (tag, t), fill=(255, 255, 0))
            k = a.sheet_width / im.width
            if k < 1:
                im = im.resize((a.sheet_width, max(1, int(im.height * k))), Image.LANCZOS)
            im.save(a.sheet)
            print("wrote %s" % a.sheet)


if __name__ == "__main__":
    main()
