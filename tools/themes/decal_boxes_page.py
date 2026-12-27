#!/usr/bin/env python3
"""decal_boxes_page.py: the page for marking where the decal tee's picture goes on each fighter (data/suits/README.md "Decal boxes").

    python3 tools/themes/decal_boxes_page.py [--dir DIR]

DIR (default ./decal_boxes) holds the renders the app makes headless with

    smashengine --headless --library LIB --no-pads --suit-sheet GAME|all --decal-boxes DIR/renders

(DIR/renders/<game>/<fighter>_front.png, _back.png and <fighter>.json, the projection). This writes DIR/index.html: one file, the
projections inside it, the renders beside it by relative path. Open it from disk (`open DIR/index.html`); nothing is fetched.

On the page: a tab per game, one fighter at a time, its bind pose from the front and the back. Drag on a view to draw the box the
picture's face is fitted into (one per view; drag inside it to move it, its corners and edges to resize it; drawing again replaces it).
Which view the decal goes on: front, back or both. A notes box for special cases and a "no decal" switch. Everything is kept in the
browser (localStorage) as it changes; Export downloads decal_boxes.json (each box in the render's pixels and in model units from the
anchor joint, the views, the notes), Import loads one back. tools/themes/decal_boxes_import.py writes an export into the repo.
"""
import argparse
import json
import os
import sys

GAMES = ["ssb64", "melee", "brawl", "sm4sh", "ultimate"]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--dir", default="decal_boxes", help="the folder with renders/ (the page is written there)")
    a = ap.parse_args()
    root = os.path.abspath(a.dir)
    rdir = os.path.join(root, "renders")
    data = {}
    for g in GAMES:
        gd = os.path.join(rdir, g)
        if not os.path.isdir(gd):
            continue
        out = []
        for fn in sorted(os.listdir(gd)):
            if not fn.endswith(".json"):
                continue
            with open(os.path.join(gd, fn)) as f:
                p = json.load(f)
            name = fn[:-5]
            if not all(os.path.exists(os.path.join(gd, f"{name}_{v}.png")) for v in ("front", "back")):
                continue
            p["img"] = {v: f"renders/{g}/{name}_{v}.png" for v in ("front", "back")}
            out.append(p)
        if out:
            data[g] = out
    if not data:
        sys.exit(f"no renders under {rdir}")
    here = os.path.dirname(os.path.abspath(__file__))
    with open(os.path.join(here, "decal_boxes_page.html")) as f:
        page = f.read()
    page = page.replace("/*DATA*/null", json.dumps(data, separators=(",", ":")))
    out = os.path.join(root, "index.html")
    with open(out, "w") as f:
        f.write(page)
    n = sum(len(v) for v in data.values())
    print(f"{out}: {n} fighters ({', '.join(f'{g} {len(v)}' for g, v in data.items())})")


if __name__ == "__main__":
    main()
