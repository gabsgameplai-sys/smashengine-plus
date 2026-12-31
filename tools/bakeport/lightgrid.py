#!/usr/bin/env python3
"""lightgrid.py - the portrait light's arrangement grids (research/ui/baked_portraits.md "Light arrangements").

From `portraitbake --dump-lean --look-crops --look A.toml --look B.toml ...` pictures in DUMP
(<game>_<fighter>_c0_look_<name>_{big,face}.png), one grid: a row per look (labelled), a column per fighter.

    lightgrid.py --dump DIR --game ultimate --fighters chrom,marth,... --looks current,fill2,... \
                 [--labels "current,second fill,..."] [--kind big|face] [--scale 0.5] --out GRID.png

Needs Pillow. The pictures are the user's game data rendered: keep the grids beside the dump, inside or outside the repo.
"""
import argparse
import os
import sys

from PIL import Image, ImageDraw, ImageFont


def font(size):
    for p in ("/System/Library/Fonts/Helvetica.ttc", "/System/Library/Fonts/SFNS.ttf",
              "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"):
        if os.path.exists(p):
            try:
                return ImageFont.truetype(p, size)
            except OSError:
                pass
    return ImageFont.load_default()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dump", required=True)
    ap.add_argument("--game", required=True, help="one game, or game:fighter pairs in --fighters")
    ap.add_argument("--fighters", required=True)
    ap.add_argument("--looks", required=True)
    ap.add_argument("--labels")
    ap.add_argument("--kind", default="big")
    ap.add_argument("--scale", type=float, default=0.5)
    ap.add_argument("--bg", default="#3a3d44")
    ap.add_argument("--title", default="")
    ap.add_argument("--out", required=True)
    a = ap.parse_args()
    looks = a.looks.split(",")
    labels = a.labels.split(",") if a.labels else looks
    cols = []
    for f in a.fighters.split(","):
        g, _, n = f.rpartition(":")
        cols.append((g or a.game, n))
    tiles = {}
    tw = th = 0
    for r, lk in enumerate(looks):
        for c, (g, n) in enumerate(cols):
            p = os.path.join(a.dump, f"{g}_{n}_c0_look_{lk}_{a.kind}.png")
            if not os.path.exists(p):
                print(f"lightgrid: missing {p}", file=sys.stderr)
                continue
            im = Image.open(p).convert("RGBA")
            im = im.resize((max(1, int(im.width * a.scale)), max(1, int(im.height * a.scale))), Image.LANCZOS)
            tiles[r, c] = im
            tw, th = max(tw, im.width), max(th, im.height)
    if not tiles:
        sys.exit("lightgrid: no pictures")
    lab_w, head_h, title_h, pad = 190, 26, (34 if a.title else 0), 4
    W = lab_w + len(cols) * (tw + pad) + pad
    H = title_h + head_h + len(looks) * (th + pad) + pad
    out = Image.new("RGB", (W, H), "#1d1f24")
    d = ImageDraw.Draw(out)
    ft, fs, fb = font(22), font(15), font(17)
    if a.title:
        d.text((pad + 4, 6), a.title, fill="#ffffff", font=ft)
    for c, (g, n) in enumerate(cols):
        name = n if g == a.game else f"{g} {n}"
        d.text((lab_w + c * (tw + pad) + pad + 4, title_h + 5), name, fill="#d8dce4", font=fs)
    for r, lb in enumerate(labels):
        y = title_h + head_h + r * (th + pad) + pad
        words, line, lines = lb.split(" "), "", []
        for w_ in words:
            if d.textlength(line + " " + w_, font=fb) > lab_w - 14 and line:
                lines.append(line)
                line = w_
            else:
                line = (line + " " + w_).strip()
        lines.append(line)
        for i, ln in enumerate(lines):
            d.text((8, y + 6 + i * 21), ln, fill="#ffffff", font=fb)
        for c in range(len(cols)):
            x = lab_w + c * (tw + pad) + pad
            cell = Image.new("RGBA", (tw, th), a.bg)
            im = tiles.get((r, c))
            if im:
                cell.alpha_composite(im, ((tw - im.width) // 2, (th - im.height) // 2))
            out.paste(cell.convert("RGB"), (x, y))
    out.save(a.out)
    print(f"lightgrid: {a.out} {W}x{H}")


if __name__ == "__main__":
    main()
