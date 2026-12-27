"""Our fighter's pixels through the game's program (PB-GFX-MARIO). usage: fighter_oracle.py SETDIR AOVDIR TICK GAME.png
SETDIR: a rendset (full/full0/only/no_*), AOVDIR: SM_AOV=10..15 renders (a patch of mesh_gl.c's capture mode; see graphics.md)."""
import sys, os
import numpy as np, cv2
sys.path.insert(0, os.path.dirname(__file__))
from gamefrag import *
from gamefrag import _norm, _dot
from fighter_mats_cmp import silhouette, MATS, oklab

BOX = (1380, 380, 1760, 760)
CAM = dict(eye=np.array([0, 44.4703, 124.4692]), tgt=np.array([0, 43.5987, 114.5072]), fov=30.0)

def rd(d, n, t):
    return cv2.imread('%s/%s_%s.png' % (d, n, t))[..., ::-1].astype(float) / 255

def view_dirs(shape):
    h, w = shape[:2]
    f = _norm(CAM['tgt'] - CAM['eye']); r = _norm(np.cross(f, [0, 1, 0])); u = np.cross(r, f)
    th = np.tan(np.radians(CAM['fov'] / 2))
    ys, xs = np.mgrid[0:h, 0:w]
    nx = ((xs + .5) / w * 2 - 1) * th * w / h; ny = (1 - (ys + .5) / h * 2) * th
    d = f + nx[..., None] * r + ny[..., None] * u
    return -_norm(d)

OFF = tuple(x for x in os.environ.get('ORACLE_OFF', '').split(',') if x)

def consts(game):
    if game:   # Battlefield, the game's Mario draw (c11 / c10 of tools/gfxref/fightermats.py)
        sh = np.array([[0.62902, -0.57068, 0.11767, 1.2262], [0.58174, -0.56303, 0.058981, 1.1129], [0.58117, -0.46549, 0.038506, 1.1682]])
        key = np.array([5.005, 4.345, 4.07]); L = -np.array([0.55667, -0.76604, 0.32139])
    else:      # ours (SM_ULT_LIGHTLOG): the light x pi, the probes' set at Mario
        sh = np.array([[0.538, -0.722, 0.004, 1.093], [0.522, -0.595, 0.020, 1.055], [0.517, -0.443, 0.024, 1.104]])
        key = np.array([1.593, 1.383, 1.296]) * np.pi; L = np.array([-0.557, 0.766, -0.321])
    return dict(key=key, L=L, sh=sh, rim=np.array([1.5, 2.5, 2.3333]), rim_w=1.0, rim_dir=np.array([-0.96593, 0.25882, 0.0]),
                cv14=np.ones(3), cf8=0.4, cv8x=1.0, cubegain=np.ones(3))

if __name__ == '__main__':
    sd, ad, t, gpng = sys.argv[1:5]
    full0, only = rd(sd, 'full0', t), rd(sd, 'only', t)
    N = rd(ad, 'a10', t) * 2 - 1; Ng = rd(ad, 'a11', t) * 2 - 1; alb = rd(ad, 'a12', t); prm = rd(ad, 'a13', t); a14 = rd(ad, 'a14', t); env = rd(ad, 'a15', t) * 4
    N = _norm(N); Ng = _norm(Ng); V = view_dirs(N.shape)
    sil = silhouette((only[..., ::-1] * 255).astype(np.uint8), BOX)
    sil = cv2.erode(sil.astype(np.uint8), np.ones((5, 5), np.uint8)) > 0
    masks = {}
    for name, tok in MATS.items():
        p = '%s/no_%s_%s.png' % (sd, tok, t)
        if os.path.exists(p):
            dd = np.abs(full0 - rd(sd, 'no_' + tok, t)).max(2)
            m = np.zeros(sil.shape, bool); m[BOX[1]:BOX[3], BOX[0]:BOX[2]] = dd[BOX[1]:BOX[3], BOX[0]:BOX[2]] > 12 / 255
            masks[name] = m & sil
    masks['cloth'] &= ~masks['cap']
    A = srgb_to_lin(alb)
    out = {}
    for game in (False, True):
        C = consts(game)
        res = np.zeros(N.shape)
        for name in ('cloth', 'cap', 'skin', 'hair', 'brow/moustache'):
            m = masks[name]
            c = dict(C)
            if name == 'hair': c['cv14'] = np.full(3, .5); c['cf8'] = .7
            if name in ('brow/moustache', 'skin'): c['cf8'] = .7
            sk = dict(cv30x=.5, cv30y=1.5, cv11=[.25, .0333, 0], vnl=np.clip(_dot(Ng, C['L']), -1, 1)[m]) if name == 'skin' else None
            args = [x[m] for x in (N, Ng, V, A, prm[..., 0], prm[..., 1], prm[..., 2], a14[..., 1], a14[..., 2], a14[..., 0])]
            cube = env[m] / np.maximum(prm[..., 2][m], .05)[:, None]
            res[m] = fighter_pbs(*args, cube, c, sk, OFF)
        out[game] = res
    # ours: the oracle with our constants against our rendered pixels -> the tone curve (per channel, binned medians), then the same curve on the game's constants
    allm = np.zeros(sil.shape, bool)
    for k in ('cloth', 'cap', 'skin', 'hair', 'brow/moustache'): allm |= masks[k]
    x = out[False][allm]; y = full0[allm]
    print('pixels', allm.sum(), ' oracle(ours constants) linear mean', x.mean(0), ' ours rendered mean', y.mean(0))
    # compare in encoded space with a power curve fit y ~ a * x^(1/2.2) x gain
    for c in range(3):
        xs = np.clip(x[:, c], 1e-4, None) ** (1 / 2.2)
        a = (xs * y[:, c]).sum() / (xs * xs).sum()
        r = y[:, c] - a * xs
        print('ch', c, 'fit gain %.3f  residual sd %.3f  corr %.3f' % (a, r.std(), np.corrcoef(xs, y[:, c])[0, 1]))
    for k in ('cloth', 'cap', 'skin', 'hair', 'brow/moustache'):
        m = masks[k]
        print('%-15s oracle ours-consts %s  game-consts %s  ratio %s' % (k, out[False][m].mean(0).round(3), out[True][m].mean(0).round(3), (out[True][m].mean(0) / out[False][m].mean(0)).round(3)))
    print('\nper material: rendered mean (encoded) | oracle(ours consts) encoded | oracle(game consts) encoded')
    for k in ('cloth', 'cap', 'skin', 'hair', 'brow/moustache'):
        m = masks[k]
        e = lambda a: (np.clip(a[m], 0, None) ** (1 / 2.2)).mean(0).round(3)
        print('%-15s %s | %s | %s' % (k, full0[m].mean(0).round(3), e(out[False]), e(out[True])))
    # by oracle brightness bin (cloth + cap): rendered vs oracle
    m = masks['cloth'] | masks['cap']
    xo = (np.clip(out[False][m], 0, None) ** (1 / 2.2)).mean(1); yo = full0[m].mean(1)
    for lo in np.arange(0, 1.0, .1):
        s = (xo >= lo) & (xo < lo + .1)
        if s.sum() > 50: print('oracle enc %.1f-%.1f  n=%5d  rendered mean %.3f' % (lo, lo + .1, s.sum(), yo[s].mean()))
    from fighter_mats_cmp import classes
    rend = (full0 * 255)
    cl = classes(rend)
    for k in ('white', 'red', 'blue', 'skin'):
        m = cl[k] & allm
        for nm, a in (('rendered', rend), ('oracle ours-c', np.clip(out[False], 0, 1) ** (1 / 2.2) * 255), ('oracle game-c', np.clip(out[True], 0, 1) ** (1 / 2.2) * 255)):
            L = oklab(a[m])[:, 0]
            print('%-6s %-14s n=%5d L pct 5/25/50/75/95 %s  mean RGB %s' % (k, nm, m.sum(), ' '.join('%.3f' % v for v in np.percentile(L, [5, 25, 50, 75, 95])), a[m].mean(0).round(0)))
