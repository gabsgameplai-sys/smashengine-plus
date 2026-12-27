#!/usr/bin/env python3
"""The baked portraits' per-game grade against the official renders (research/ui/baked_portraits.md "The light").

    calibrate.py MEASURE.tsv

MEASURE.tsv is portraitbake --measure's: per fighter (costume 0, Melee to Ultimate) the composite under the default light
without a game grade, and the official render, as OKLab statistics of their opaque pixels (mean lightness, mean chroma,
10th and 90th lightness percentiles). Prints per game the medians and the factors bakeport.c's bakeport_light_game takes:
the saturation (chroma ratio) and the exposure (lightness ratio cubed: OKLab's L is about luminance's cube root).
No dependencies; reads only its input.
"""
import statistics
import sys
from collections import defaultdict


def main():
    rows = defaultdict(list)
    with open(sys.argv[1]) as f:
        for line in f:
            p = line.rstrip('\n').split('\t')
            if len(p) < 10:
                continue
            rows[p[0]].append([float(x) for x in p[2:10]])
    print(f"{'game':9} {'n':>4}  {'L baked':>7} {'L off':>6} {'C baked':>7} {'C off':>6}  {'sat':>5} {'exposure':>8}  {'p10/p90 baked':>13} {'p10/p90 off':>11}")
    for g in ('melee', 'brawl', 'sm4sh', 'ultimate'):
        r = rows.get(g)
        if not r:
            continue
        med = [statistics.median(x[k] for x in r) for k in range(8)]
        sat = statistics.median(x[5] / x[1] for x in r if x[1] > 1e-3)
        expo = statistics.median((x[4] / x[0]) ** 3 for x in r if x[0] > 1e-3)
        print(f"{g:9} {len(r):4}  {med[0]:7.3f} {med[4]:6.3f} {med[1]:7.3f} {med[5]:6.3f}  {sat:5.2f} {expo:8.2f}  "
              f"{med[2]:6.2f}/{med[3]:.2f} {med[6]:6.2f}/{med[7]:.2f}")


if __name__ == '__main__':
    main()
