#!/usr/bin/env python3
"""The baked portraits' cells beside the official ones, every bake at once (research/ui/baked_portraits.md).

    cells.py DIR OUT.png

DIR holds portraitbake --dump's pieces. A column per bake: the official cell art over the baked cell (studio light),
the theme cell under them where there is one. Needs Pillow. Writes outside the repo or into it.
"""
import os
import re
import sys

from PIL import Image, ImageDraw, ImageFont

GAMES = ["ssb64", "melee", "brawl", "sm4sh", "ultimate"]
T = 120


def main():
    src, out = sys.argv[1], sys.argv[2]
    keys = set()
    for f in os.listdir(src):
        m = re.match(r"(ssb64|melee|brawl|sm4sh|ultimate)_(.+)_c(\d+)_baked_cell\.png$", f)
        if m:
            keys.add((GAMES.index(m[1]), m[2], int(m[3])))
    keys = sorted(keys, key=lambda k: (k[1], k[0], k[2]))
    f = ImageFont.truetype("/System/Library/Fonts/Supplemental/Arial.ttf", 12)
    rows = [("official_cell", "official"), ("baked_cell", "baked"), ("theme_cell", "theme")]
    per = 17  # columns a band: the bakes wrap into bands of this many
    bands = (len(keys) + per - 1) // per
    band_h = 18 + T * len(rows) + 10
    im = Image.new("RGB", (70 + T * min(per, len(keys)), band_h * bands), (58, 60, 66))
    d = ImageDraw.Draw(im)
    for i, (g, fid, c) in enumerate(keys):
        bx, by = 70 + (i % per) * T, (i // per) * band_h
        if i % per == 0:
            for r, (_, name) in enumerate(rows):
                d.text((4, by + 18 + r * T + T // 2), name, fill=(230, 230, 230), font=f)
        d.text((bx + 2, by + 2), f"{GAMES[g][:5]} {fid[:6]} c{c}", fill=(230, 230, 230), font=f)
        for r, (what, _) in enumerate(rows):
            p = os.path.join(src, f"{GAMES[g]}_{fid}_c{c}_{what}.png")
            if not os.path.exists(p):
                continue
            t = Image.open(p).convert("RGBA")
            t = t.resize((T - 6, int((T - 6) * t.height / t.width)) if t.width >= t.height else (int((T - 6) * t.width / t.height), T - 6),
                         Image.LANCZOS)
            bg = Image.new("RGBA", (T, T), (40, 42, 48, 255))
            bg.alpha_composite(t, ((T - t.width) // 2, (T - t.height) // 2))
            im.paste(bg.convert("RGB"), (bx, by + 18 + r * T))
    if im.width > 2000 and "--full" not in sys.argv:
        im = im.resize((2000, int(im.height * 2000 / im.width)), Image.LANCZOS)
    im.save(out, optimize=True)
    print("wrote", out)


if __name__ == "__main__":
    main()
