#!/usr/bin/env python3
"""Before/after sheets of the baked portraits (research/ui/baked_portraits.md).

    beforeafter.py BEFORE AFTER OUT [--width 2000] [--before-light studio] [--after-light portrait]

BEFORE and AFTER are two portraitbake --dump directories of the same fighters. Per game, OUT/ba_<game>.png: a row per
fighter (costume 0) with the official render, then before and after: the model under the game's light, the composite,
the cell; and the official cell. Downscaled to --width. Needs Pillow. Writes outside the repo or into it.
"""
import argparse
import os
import re
from collections import defaultdict

from PIL import Image, ImageDraw

GAMES = ['ssb64', 'melee', 'brawl', 'sm4sh', 'ultimate']


def tile(path, h):
    try:
        im = Image.open(path).convert('RGBA')
    except (OSError, ValueError):
        return Image.new('RGB', (h, h), (60, 60, 64))
    im = im.resize((max(1, im.width * h // im.height), h), Image.LANCZOS)
    bg = Image.new('RGBA', im.size, (88, 90, 98, 255))
    bg.alpha_composite(im)
    return bg.convert('RGB')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('before')
    ap.add_argument('after')
    ap.add_argument('out')
    ap.add_argument('--width', type=int, default=2000)
    ap.add_argument('--before-light', default='studio')
    ap.add_argument('--after-light', default='portrait')
    a = ap.parse_args()
    pat = re.compile(r'^(%s)_(.+)_c0_official\.png$' % '|'.join(GAMES))
    per = defaultdict(list)
    for f in sorted(os.listdir(a.after)):
        m = pat.match(f)
        if m:
            per[m.group(1)].append(m.group(2))
    for f in sorted(os.listdir(a.after)):   # (SSB64 has no render: its cell art names it)
        m = re.match(r'^(ssb64)_(.+)_c0_official_cell\.png$', f)
        if m and m.group(2) not in per['ssb64']:
            per['ssb64'].append(m.group(2))
    os.makedirs(a.out, exist_ok=True)
    H = 300
    cols = [('official', a.after, 'official render'), ('gamelit', a.before, 'before: model, game light'),
            (f'baked_{a.before_light}', a.before, f'before: baked ({a.before_light})'), ('baked_cell', a.before, 'before: cell'),
            ('gamelit', a.after, 'after: model, game light'), (f'baked_{a.after_light}', a.after, f'after: baked ({a.after_light})'),
            ('baked_cell', a.after, 'after: cell'), ('official_cell', a.after, 'official cell')]
    for g in GAMES:
        ids = per.get(g)
        if not ids:
            continue
        rows = []
        for fid in ids:
            ims = [tile(os.path.join(d, f'{g}_{fid}_c0_{w}.png'), H) for w, d, _ in cols]
            r = Image.new('RGB', (sum(i.width for i in ims), H + 18), (40, 42, 48))
            x = 0
            d = ImageDraw.Draw(r)
            for im, (_, _, lab) in zip(ims, cols):
                r.paste(im, (x, 18))
                d.text((x + 4, 3), f'{g} {fid}: {lab}' if x == 0 else lab, fill=(230, 230, 230))
                x += im.width
            rows.append(r)
        W = max(r.width for r in rows)
        sheet = Image.new('RGB', (W, sum(r.height for r in rows)), (40, 42, 48))
        y = 0
        for r in rows:
            sheet.paste(r, (0, y))
            y += r.height
        if sheet.width > a.width:
            sheet = sheet.resize((a.width, sheet.height * a.width // sheet.width), Image.LANCZOS)
        sheet.save(os.path.join(a.out, f'ba_{g}.png'))
        print(g, len(ids))


if __name__ == '__main__':
    main()
