"""Per-material colour of a fighter, ours against the game's, pixel for pixel (research/ultimate/graphics.md, PB-GFX-FIGHTER2).

fighter_mats_cmp.py (PB-GFX-MARIO) compares colour classes because Mario's wait pose differs from the game's. A fighter whose pose matches (the
same wait variant at the same tick; --seed makes ours repeat) can be compared per pixel and per material, which is more exact: every material's
mask is ours (a render with the material hidden, `SM_ULT_VISOFF`, subtracted from the one without), the game's colour is read at the same pixels.
A pose a few pixels off moves only the mask's edge, so masks are eroded (--erode) and a share of pixels beyond --reach of the game's own
silhouette is reported (a pose too far off shows as a low overlap).

usage: fighter_pixels.py GAME.png OURS_DIR TICK --box x0,y0,x1,y1 --mats name=token,name=token [--erode 3] [--sheet OUT.png] [--bloom]
  OURS_DIR: full0_<T>.png (bloom off), only_<T>.png (SM_FIGHTERS_ONLY=1 SM_BLOOM=0), no_<token>_<T>.png (SM_BLOOM=0 and SM_ULT_VISOFF=<token>)
  --masks DIR  take the silhouette and the material masks from that set (one rendered with the same binary: full0 minus no_<token>) and the colours
            from OURS_DIR (a render of the same seed and tick with a changed shader: only `full0_<T>.png` is needed there)
  --bloom   compare the bloom-on render `full_<T>.png` (the default is the bloom-off one: the bloom is the backdrop's calibration, see the notes)
Output per material: pixels, ours / game mean sRGB, ours - game (sRGB and OKLab L), MAE (mean |dRGB| over pixels), and the same for the whole
silhouette and for the fighter's own pixels brighter / darker than its median (contrast: the 5th and 95th percentile of L, ours | game).
numpy + cv2 (a Python venv that has them)."""
import sys, os
import numpy as np, cv2
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from fighter_mats_cmp import oklab, stats, fmt


def parse(a):
    o = {'--erode': '3', '--box': '0,0,1920,1080', '--mats': '', '--sheet': None, '--masks': None}
    for k in list(o):
        if k in a:
            o[k] = a[a.index(k) + 1]
    return o


def silhouette(only, box):
    bg = only[2, 2].astype(int)
    m = np.abs(only.astype(int) - bg).sum(2) > 90
    out = np.zeros(m.shape, bool)
    x0, y0, x1, y1 = box
    out[y0:y1, x0:x1] = m[y0:y1, x0:x1]
    return out


def main():
    a = sys.argv[1:]
    game_png, d, t = a[0], a[1], a[2]
    o = parse(a)
    box = tuple(int(v) for v in o['--box'].split(','))
    n = int(o['--erode'])
    game = cv2.imread(game_png)[..., ::-1]
    md = o['--masks'] or d
    rd = lambda name, dd=d: cv2.imread(os.path.join(dd, '%s_%s.png' % (name, t)))[..., ::-1]
    full0 = rd('full0', md)
    ours = rd('full') if '--bloom' in a else rd('full0')
    sil = silhouette(rd('only', md), box)
    er = lambda m, k=n: cv2.erode(m.astype(np.uint8), np.ones((k, k), np.uint8)) > 0
    sil_e = er(sil)
    # how much of our silhouette the game's fighter covers: the game's pixels are not background-like (no stage reference is at hand, so
    # the check is the game's colour differing from ours by more than 60 (summed) on the eroded mask's ring, a pose guide only)
    ring = sil & ~er(sil, 9)
    print('silhouette %d px (eroded %d); ring pixels where game and ours differ by < 90 (summed RGB): %.2f' % (
        sil.sum(), sil_e.sum(), (np.abs(ours[ring].astype(int) - game[ring].astype(int)).sum(1) < 90).mean()))
    rows = []
    for spec in filter(None, o['--mats'].split(',')):
        name, tok = spec.split('=') if '=' in spec else (spec, spec)
        p = os.path.join(md, 'no_%s_%s.png' % (tok, t))
        if not os.path.exists(p):
            print('  %-14s (no render)' % name)
            continue
        dd = np.abs(full0.astype(int) - cv2.imread(p)[..., ::-1].astype(int)).max(2)
        m = np.zeros(sil.shape, bool)
        x0, y0, x1, y1 = box
        m[y0:y1, x0:x1] = dd[y0:y1, x0:x1] > 12
        rows.append((name, m & sil_e))
    rows.append(('WHOLE', sil_e))
    print('%-14s %6s  %-16s %-16s %-17s %7s %6s  %s' % ('material', 'px', 'ours rgb', 'game rgb', 'ours-game rgb', 'dL', 'MAE', 'L p5/p95 ours | game'))
    for name, m in rows:
        if m.sum() < 30:
            print('%-14s %6d' % (name, m.sum()))
            continue
        po, pg = ours[m].astype(float), game[m].astype(float)
        lo, lg = oklab(po)[:, 0], oklab(pg)[:, 0]
        dr = po.mean(0) - pg.mean(0)
        print('%-14s %6d  %3.0f %3.0f %3.0f      %3.0f %3.0f %3.0f      %+4.0f %+4.0f %+4.0f     %+.3f %6.1f  %.2f %.2f | %.2f %.2f' % (
            name, m.sum(), *po.mean(0), *pg.mean(0), *dr, lo.mean() - lg.mean(), np.abs(po - pg).mean(),
            np.percentile(lo, 5), np.percentile(lo, 95), np.percentile(lg, 5), np.percentile(lg, 95)))
    if o['--sheet']:
        x0, y0, x1, y1 = box
        t_ = lambda img: img[y0:y1, x0:x1]
        diff = np.clip(128 + (ours.astype(int) - game.astype(int)) * 2, 0, 255).astype(np.uint8)
        diff[~sil_e] = 128
        cv2.imwrite(o['--sheet'], np.hstack([t_(game), t_(ours), t_(diff)])[..., ::-1])


if __name__ == '__main__':
    main()
