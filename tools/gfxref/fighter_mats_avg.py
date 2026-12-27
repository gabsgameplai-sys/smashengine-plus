"""Average fighter_mats_cmp over several poses (research/ultimate/graphics.md, PB-GFX-MARIO).
usage: fighter_mats_avg.py GAME.png OURS_DIR_GLOB TICK     e.g. ... ref/c/out_battlefield_t400.png 'out/battlefield_s*' 186
Prints, per colour class, the mean of (ours - game) over the render sets (one per seed) with the spread, and the whole fighter's."""
import sys, glob
import numpy as np
sys.path.insert(0, __file__.rsplit('/', 1)[0])
from fighter_mats_cmp import analyse

game, pat, t = sys.argv[1:4]
box = tuple(int(v) for v in sys.argv[4].split(',')) if len(sys.argv) > 4 else (1380, 380, 1760, 760)
rows = {}
for d in sorted(glob.glob(pat)):
    try:
        r = analyse(game, d, t, box)
    except Exception as e:   # a set that is incomplete
        print('skip', d, e)
        continue
    print('%s IoU %.3f' % (d.rsplit('/', 1)[-1], r['iou']))
    for k, (so, sg) in list(r['classes'].items()) + [('WHOLE', r['whole'])]:
        rows.setdefault(k, []).append((so['L'] - sg['L'], so['C'] - sg['C'], *(so['rgb'] - sg['rgb']), sg['L'], sg['C']))
print('\nclass   n   dL (mean +- sd)   dC        dRGB                game L / C')
for k, v in rows.items():
    v = np.array(v)
    m, sd = v.mean(0), v.std(0)
    print('%-6s %2d  %+.3f +- %.3f  %+.3f   (%+4.0f %+4.0f %+4.0f)    %.3f / %.3f' % (k, len(v), m[0], sd[0], m[1], m[2], m[3], m[4], m[5], m[6]))
