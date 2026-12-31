#!/usr/bin/env python3
"""Comparison sheets for the baked portraits (research/ui/baked_portraits.md).

    sheets.py DIR OUT [--width 2000]

DIR holds portraitbake --dump's pieces (<game>_<id>_c<N>_<what>.png). Per game and fighter, OUT/<game>_<id>.png:
a row per costume with the official render and cell art beside the model lit as the game lights it, the baked
composite under each light preset, the baked cell, the theme recolour when baked with --theme, and the layers.
Needs Pillow (a venv: python3 -m venv V && V/bin/pip install pillow). Writes outside the repo or into it.
"""
import os
import re
import sys
from collections import defaultdict

from PIL import Image, ImageDraw, ImageFont

COLS = [("official", "official render"), ("official_cell", "official cell"), ("gamelit", "model, game light"),
        ("baked_studio", "baked: studio"), ("baked_warm", "baked: warm"), ("baked_rim", "baked: rim"),
        ("baked_flat", "baked: flat"), ("baked_cell", "baked cell"), ("frame", "framing"), ("theme", "theme (I'm Blue)"),
        ("theme_warm", "theme, warm"), ("theme_cell", "theme cell")]
TILE = 300
BG = (58, 60, 66)


def font(size):
    for p in ("/System/Library/Fonts/Supplemental/Arial.ttf", "/System/Library/Fonts/Helvetica.ttc"):
        if os.path.exists(p):
            return ImageFont.truetype(p, size)
    return ImageFont.load_default()


def tile(path, size):
    im = Image.open(path).convert("RGBA")
    bbox = im.getbbox() if "cell" not in path and "frame" not in path else None
    if bbox:  # trim the transparent margin so renders of different framing compare at one height
        im = im.crop(bbox)
    im.thumbnail((size - 8, size - 8), Image.LANCZOS)
    t = Image.new("RGBA", (size, size), BG + (255,))
    t.alpha_composite(im, ((size - im.width) // 2, (size - im.height) // 2))
    return t


def main():
    src, out = sys.argv[1], sys.argv[2]
    width = int(sys.argv[sys.argv.index("--width") + 1]) if "--width" in sys.argv else 2000
    os.makedirs(out, exist_ok=True)
    pieces = defaultdict(lambda: defaultdict(dict))
    for f in os.listdir(src):
        m = re.match(r"(ssb64|melee|brawl|sm4sh|ultimate)_(.+)_c(\d+)_(.+)\.png$", f)
        if m:
            pieces[(m[1], m[2])][int(m[3])][m[4]] = os.path.join(src, f)
    f_head, f_lab = font(26), font(17)
    for (game, fid), costumes in sorted(pieces.items()):
        cols = [c for c in COLS if any(c[0] in p for p in costumes.values())]
        rows = sorted(costumes)
        lab_h, row_h = 22, TILE + 22 + TILE * 0  # tile row with its labels
        layers_h = TILE // 2
        W = len(cols) * TILE
        H = 44 + len(rows) * (TILE + lab_h + layers_h + 8)
        sheet = Image.new("RGBA", (W, H), BG + (255,))
        d = ImageDraw.Draw(sheet)
        d.text((10, 8), f"{game} {fid}", fill=(240, 240, 240), font=f_head)
        y = 44
        for c in rows:
            p = costumes[c]
            for i, (key, name) in enumerate(cols):
                d.text((i * TILE + 6, y), f"c{c} {name}", fill=(220, 220, 220), font=f_lab)
                if key in p:
                    sheet.alpha_composite(tile(p[key], TILE), (i * TILE, y + lab_h))
            y += TILE + lab_h
            if "layers" in p:
                la = Image.open(p["layers"]).convert("RGBA")
                la.thumbnail((W, layers_h), Image.LANCZOS)
                strip = Image.new("RGBA", la.size, (30, 30, 34, 255))
                strip.alpha_composite(la)
                sheet.alpha_composite(strip, (0, y))
            y += layers_h + 8
        if sheet.width > width:
            sheet = sheet.resize((width, int(sheet.height * width / sheet.width)), Image.LANCZOS)
        sheet.convert("RGB").save(os.path.join(out, f"{game}_{fid}.png"), optimize=True)
        print("wrote", os.path.join(out, f"{game}_{fid}.png"))


if __name__ == "__main__":
    main()
