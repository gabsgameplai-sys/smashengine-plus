"""Per-material colour of a fighter, ours against the game's (research/ultimate/graphics.md, PB-GFX-MARIO).
usage: fighter_mats_cmp.py GAME.png OURS_DIR TICK [--box x0,y0,x1,y1] [--sheet OUT.png] [--truth]

OURS_DIR holds one render set from the same seed and tick (--seed N makes the wait variant repeat; SM_SHOT_WORLD=1 --shot-at TICK):
  full_<T>.png                 the match frame (camera: the game's, tools/gfxref/cams.txt)
  only_<T>.png                 SM_FIGHTERS_ONLY=1 SM_BLOOM=0 (the fighter against a flat background: its silhouette; no bloom halo)
  no_<mat>_<T>.png             SM_ULT_VISOFF=<material or mesh name> SM_BLOOM=0 (that material hidden: full with SM_BLOOM=0 (full0_<T>.png) minus this = its pixels)
The game's silhouette: GrabCut seeded by ours (a pose a few pixels off still gives the fighter). Materials of ours are exact masks; the game's
frame has no ids, so both sides are also split into colour classes (red cloth, blue cloth, white gloves, skin, brown, yellow) in OKLab and each
class is compared as a mean: pose differences move pixels between classes' shading but not the class's mean much. --truth prints how well the
classes reproduce our own material masks (so a class is trusted only where it is clean).
Output per class: pixel counts, mean sRGB, mean OKLab L / chroma / hue (ours, game, ours - game). Needs numpy + cv2 (tools/gfxref/compare.py's)."""
import sys, os, re
import numpy as np, cv2

REACH = 30
MATS = {  # name -> (hidden-by-name file token, kind)
    'skin': 'skin_mario_001', 'hair': 'alp_mario_001', 'brow/moustache': 'alp_mario_002', 'eyeL': 'EyeL', 'eyeR': 'EyeR',
    'cap': 'Hathead', 'cloth': 'phong0_sfx_0x9a011063_____VTC___TANGENT___BINORMAL_101',
}


def lin(c):
    c = c / 255.0
    return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)


def oklab(rgb):
    r, g, b = lin(rgb[..., 0]), lin(rgb[..., 1]), lin(rgb[..., 2])
    l = np.cbrt(0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b)
    m = np.cbrt(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b)
    s = np.cbrt(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b)
    return np.stack([0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s,
                     1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s,
                     0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s], -1)


def classes(rgb):
    """-> {name: bool mask} over an (h, w, 3) RGB array (OKLab thresholds, tuned on our own material masks)"""
    L, A, B = np.moveaxis(oklab(rgb.astype(float)), -1, 0)
    C = np.hypot(A, B)
    H = (np.degrees(np.arctan2(B, A)) + 360) % 360
    out = {}
    out['white'] = (L > 0.80) & (C < 0.05)
    out['blue'] = (H > 245) & (H < 295) & (C > 0.03) & ~out['white']
    out['red'] = (C > 0.09) & ((H < 32) | (H > 335)) & (L > 0.25)
    out['yellow'] = (H > 80) & (H < 118) & (C > 0.07) & (L > 0.6)
    out['skin'] = (H >= 32) & (H < 80) & (L > 0.55) & (C > 0.035) & (C < 0.13) & ~out['red']
    out['dark'] = (L < 0.50) & (H >= 15) & (H < 90) & (C < 0.12) & ~out['red']
    return out


def silhouette(only, box):
    bg = only[2, 2].astype(int)
    m = np.abs(only.astype(int) - bg).sum(2) > 90
    x0, y0, x1, y1 = box
    o = np.zeros(m.shape, np.uint8)
    o[y0:y1, x0:x1] = m[y0:y1, x0:x1]
    o = cv2.morphologyEx(o, cv2.MORPH_CLOSE, np.ones((5, 5), np.uint8))
    n, lab, st, _ = cv2.connectedComponentsWithStats(o)
    if n > 1:
        o = (lab == 1 + int(np.argmax(st[1:, cv2.CC_STAT_AREA]))).astype(np.uint8)
    return o.astype(bool)


def game_mask(game, seed):
    mask = np.full(game.shape[:2], cv2.GC_BGD, np.uint8)
    k = lambda n: np.ones((n, n), np.uint8)
    mask[cv2.dilate(seed.astype(np.uint8), k(41)) > 0] = cv2.GC_PR_BGD
    mask[cv2.dilate(seed.astype(np.uint8), k(11)) > 0] = cv2.GC_PR_FGD
    mask[cv2.erode(seed.astype(np.uint8), k(13)) > 0] = cv2.GC_FGD
    cv2.setRNGSeed(1)
    cv2.grabCut(game, mask, None, np.zeros((1, 65)), np.zeros((1, 65)), 6, cv2.GC_INIT_WITH_MASK)
    return (mask == cv2.GC_FGD) | (mask == cv2.GC_PR_FGD)


def stats(rgb, m):
    if m.sum() < 20:
        return None
    px = rgb[m].astype(float)
    ok = oklab(px)
    C = np.hypot(ok[:, 1], ok[:, 2])
    H = (np.degrees(np.arctan2(ok[:, 2].mean(), ok[:, 1].mean())) + 360) % 360
    return dict(n=int(m.sum()), rgb=px.mean(0), L=ok[:, 0].mean(), C=C.mean(), H=H)


def fmt(s):
    return 'n=%5d rgb=(%3.0f %3.0f %3.0f) L=%.3f C=%.3f h=%3.0f' % (s['n'], *s['rgb'], s['L'], s['C'], s['H'])


def analyse(game_png, d, t, box=(1380, 380, 1760, 760), sheet=None):
    """-> dict(iou, mats {name: stats of ours}, classes {name: (ours, game)}, whole (ours, game), truth {mat: {class: share}})"""
    game = cv2.imread(game_png)[..., ::-1]   # RGB
    rd = lambda n: cv2.imread(os.path.join(d, '%s_%s.png' % (n, t)))[..., ::-1]
    full0 = rd('full0')
    full, only = (full0 if os.environ.get('CMP_NOBLOOM') else rd('full')), rd('only')
    sil = silhouette(only[..., ::-1], box)
    gm = game_mask(game[..., ::-1].copy(), sil)
    near = cv2.dilate(sil.astype(np.uint8), np.ones((2 * REACH + 1,) * 2, np.uint8)) > 0   # (the game's pose is a few ticks off: how far its pixels may lie)
    gm = gm & near
    er = lambda m, n=3: cv2.erode(m.astype(np.uint8), np.ones((n, n), np.uint8)) > 0
    sil_e, gm_e = er(sil), er(gm)
    res = dict(iou=(sil & gm).sum() / max((sil | gm).sum(), 1), nours=int(sil.sum()), ngame=int(gm.sum()), mats={}, classes={}, truth={})
    mats = {}
    for name, tok in MATS.items():
        p = os.path.join(d, 'no_%s_%s.png' % (tok, t))
        if os.path.exists(p):
            dd = np.abs(full0.astype(int) - cv2.imread(p)[..., ::-1].astype(int)).max(2)
            m = np.zeros(sil.shape, bool)
            x0, y0, x1, y1 = box
            m[y0:y1, x0:x1] = dd[y0:y1, x0:x1] > 12
            mats[name] = m & sil_e
    if 'cloth' in mats and 'cap' in mats:
        mats['cloth'] = mats['cloth'] & ~mats['cap']
    for k, m in mats.items():
        res['mats'][k] = stats(full, m)
    oc, gc = classes(full), classes(game)
    for k in ('red', 'blue', 'white', 'skin', 'yellow', 'dark'):
        so, sg = stats(full, oc[k] & sil_e), stats(game, gc[k] & gm_e)
        if so and sg:
            so['share'], sg['share'] = so['n'] / sil_e.sum(), sg['n'] / gm_e.sum()
            res['classes'][k] = (so, sg)
    res['whole'] = (stats(full, sil_e), stats(game, gm_e))
    for k, m in mats.items():
        tot = max(m.sum(), 1)
        res['truth'][k] = {c: (oc[c] & m).sum() / tot for c in oc}
    if sheet:
        x0, y0, x1, y1 = box
        def tile(img, m):
            t_ = img.copy()
            t_[m & ~er(m, 5)] = (255, 0, 255)
            return t_[y0:y1, x0:x1]
        cv2.imwrite(sheet, np.hstack([tile(game, gm), tile(full, sil)])[..., ::-1])
    return res


def main():
    a = sys.argv[1:]
    box = (1380, 380, 1760, 760)
    if '--box' in a:
        box = tuple(int(v) for v in a[a.index('--box') + 1].split(','))
    res = analyse(a[0], a[1], a[2], box, a[a.index('--sheet') + 1] if '--sheet' in a else None)
    print('silhouette: ours %d px, game %d px, IoU %.3f' % (res['nours'], res['ngame'], res['iou']))
    print('\nours, by material (exact masks):')
    for k, s in res['mats'].items():
        if s:
            print('  %-15s %s' % (k, fmt(s)))
    print('\ncolour classes (whole silhouette, eroded): ours | game | ours - game')
    for k, (so, sg) in res['classes'].items():
        print('  %-7s ours %s\n          game %s\n          diff dL %+.3f dC %+.3f  dRGB (%+.0f %+.0f %+.0f)  share ours %.2f game %.2f' % (
            k, fmt(so), fmt(sg), so['L'] - sg['L'], so['C'] - sg['C'], *(so['rgb'] - sg['rgb']), so['share'], sg['share']))
    so, sg = res['whole']
    print('\nwhole fighter: ours %s\n               game %s\n               diff dL %+.3f dC %+.3f dRGB (%+.0f %+.0f %+.0f)' % (
        fmt(so), fmt(sg), so['L'] - sg['L'], so['C'] - sg['C'], *(so['rgb'] - sg['rgb'])))
    if '--truth' in a:
        print('\nclass vs our material masks (share of the material\'s pixels falling in each class):')
        for k, row in res['truth'].items():
            print('  %-15s %s' % (k, ' '.join('%s %.2f' % (c, v) for c, v in row.items())))


if __name__ == '__main__':
    main()
