#!/usr/bin/env python3
"""Roster-wide contact sheets of the baked portraits' cells (research/ui/baked_portraits.md).

    contact.py CELLS OUT [--width 2000] [--costume 0] [--official]

CELLS is portraitbake --sheets' DIR/cells (<game>_<id>_c<N>_baked.png, and _official.png for costume 0). Per game,
OUT/contact_<game>.png: every fighter's baked cell in roster order (the files' order), labelled; with --official the
game's own cell under each. Downscaled to --width. Needs Pillow. Writes outside the repo or into it.
"""
import argparse
import os
import re
from collections import defaultdict

from PIL import Image, ImageDraw

GAMES = ['ssb64', 'melee', 'brawl', 'sm4sh', 'ultimate']


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('cells')
    ap.add_argument('out')
    ap.add_argument('--width', type=int, default=2000)
    ap.add_argument('--costume', type=int, default=0)
    ap.add_argument('--official', action='store_true')
    a = ap.parse_args()
    pat = re.compile(r'^(%s)_(.+)_c(\d+)_baked\.png$' % '|'.join(GAMES))
    per = defaultdict(list)
    for f in sorted(os.listdir(a.cells), key=lambda n: os.path.getmtime(os.path.join(a.cells, n))):
        m = pat.match(f)
        if m and int(m.group(3)) == a.costume:
            per[m.group(1)].append(m.group(2))
    os.makedirs(a.out, exist_ok=True)
    cw, ch, lab = 160, 152, 14
    for g in GAMES:
        ids = per.get(g)
        if not ids:
            continue
        cols = 16
        rows = (len(ids) + cols - 1) // cols
        rh = ch * (2 if a.official else 1) + lab
        sheet = Image.new('RGB', (cols * cw, rows * rh), (34, 36, 42))
        d = ImageDraw.Draw(sheet)
        for i, fid in enumerate(ids):
            x, y = (i % cols) * cw, (i // cols) * rh
            for k, what in enumerate(['baked', 'official'] if a.official else ['baked']):
                p = os.path.join(a.cells, f'{g}_{fid}_c{a.costume}_{what}.png')
                if not os.path.exists(p):
                    continue
                im = Image.open(p).convert('RGBA')
                im.thumbnail((cw, ch), Image.LANCZOS)
                bg = Image.new('RGBA', (cw, ch), (58, 60, 68, 255))
                bg.alpha_composite(im, ((cw - im.width) // 2, (ch - im.height) // 2))
                sheet.paste(bg.convert('RGB'), (x, y + k * ch))
            d.text((x + 3, y + rh - lab + 1), fid[:24], fill=(220, 220, 220))
        if sheet.width > a.width:
            sheet = sheet.resize((a.width, sheet.height * a.width // sheet.width), Image.LANCZOS)
        sheet.save(os.path.join(a.out, f'contact_{g}.png'))
        print(g, len(ids), 'fighters')


if __name__ == '__main__':
    main()
