"""A fighter's pixels through the game's program, any fighter (research/ultimate/graphics.md, PB-GFX-FIGHTER2; the Mario-only fighter_oracle.py's successor).

usage: fighter_oracle2.py --set SETDIR --aov AOVDIR --tick T --game GAME.png --log DRAWLOG_FS --frame F --fs FRAGHASH --cam eye,tgt,fov
                          --mat TOKEN --box x0,y0,x1,y1 [--skin] [--off cube,spec,rim] [--ours-sh r0,r1,r2,r3,g0..,b0..]
  SETDIR   a rendset (full0_<T>, only_<T>, no_<TOKEN>_<T>: tools/gfxref/fighter_pixels.py)
  AOVDIR   a10..a15_<T>.png from a build with aov_capture.patch (SM_GFX=gl SM_AOV=10..15 SM_BLOOM=0): our shading normal, vertex normal, albedo, PRM
           (r = PRM.r even for skin, the scattering mask), shadow term / PRM.a / normal map alpha, the reflection cube x AO
  --log/--frame/--fs  the game's constant buffers of that fragment program (EDEN_DRAWLOG_FS boot) give the scene constants (c11 key, light, rim, the
           fighter's own SH set c11[76..87]) and the material's (c9: skin CV30 [4 5], CV11 [8..10], CV14 [12..14] rim tint, [15] rim amount, CF8 [24];
           standard CV14 [4..6], CV8.x [7], CF8 [16])
  --skin   the skin variant (PRM.r the scattering mask)
Prints, over the material's pixels: the game's formula on OUR inputs with the GAME's constants against (a) our rendered pixels and (b) the game's
frame, both through the one tone curve fitted from our own render against the same formula on our constants (--ours-sh; default: the game's), so
(a) tells what our shader does differently from the formula and (b) what the formula's inputs (maps, normals, light constants) still leave."""
import sys, os, argparse
import numpy as np, cv2
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gamefrag import fighter_pbs, srgb_to_lin, _norm, _dot
from fightermats import parse_log, f32
from fighter_mats_cmp import oklab
from fighter_pixels import silhouette


def view_dirs(shape, cam):
    eye, tgt, fov = cam
    h, w = shape[:2]
    f = _norm(tgt - eye)
    r = _norm(np.cross(f, [0, 1, 0]))
    u = np.cross(r, f)
    th = np.tan(np.radians(fov / 2))
    ys, xs = np.mgrid[0:h, 0:w]
    nx = ((xs + .5) / w * 2 - 1) * th * w / h
    ny = (1 - (ys + .5) / h * 2) * th
    return -_norm(f + nx[..., None] * r + ny[..., None] * u)


def rd(d, n, t):
    return cv2.imread('%s/%s_%s.png' % (d, n, t))[..., ::-1].astype(float) / 255


def game_consts(log, frame, fs, skin):
    for d in parse_log(log, frame)[frame]:
        if d['fs'].startswith(fs) and (4, 11) in d['cb'] and (4, 9) in d['cb']:
            c11 = [f32(x) for x in d['cb'][(4, 11)]]
            c10 = [f32(x) for x in d['cb'][(4, 10)]]
            c9 = [f32(x) for x in d['cb'][(4, 9)]]
            C = dict(key=np.array(c11[52:55]), L=-np.array(c11[56:59]), sh=np.array(c11[76:88]).reshape(3, 4), rim=np.array(c11[40:43]), rim_w=c11[43],
                     rim_dir=np.array(c10[48:51]), cubegain=c10[205] * np.array(c10[196:199]))
            if skin:
                C.update(cv14=np.array(c9[12:15]), cv8x=c9[15], cf8=c9[24])
                sk = dict(cv30x=c9[4], cv30y=c9[5], cv11=np.array(c9[8:11]))
            else:
                C.update(cv14=np.array(c9[4:7]), cv8x=c9[7], cf8=c9[16])
                sk = None
            return C, sk
    raise SystemExit('no draw of %s in frame %d' % (fs, frame))


def main():
    ap = argparse.ArgumentParser()
    for k in ('set', 'aov', 'tick', 'game', 'log', 'frame', 'fs', 'cam', 'mat', 'box'):
        ap.add_argument('--' + k, required=True)
    ap.add_argument('--skin', action='store_true')
    ap.add_argument('--sheet', default='')
    ap.add_argument('--dump', default='')
    ap.add_argument('--off', default='')
    ap.add_argument('--ours-sh', default='')
    a = ap.parse_args()
    t = a.tick
    box = tuple(int(v) for v in a.box.split(','))
    cv = [float(v) for v in a.cam.split(',')]
    cam = (np.array(cv[0:3]), np.array(cv[3:6]), cv[6])
    off = tuple(x for x in a.off.split(',') if x)
    full0, only = rd(a.set, 'full0', t), rd(a.set, 'only', t)
    game = cv2.imread(a.game)[..., ::-1].astype(float) / 255
    N = _norm(rd(a.aov, 'a10', t) * 2 - 1)
    Ng = _norm(rd(a.aov, 'a11', t) * 2 - 1)
    alb, prm, a14, env = rd(a.aov, 'a12', t), rd(a.aov, 'a13', t), rd(a.aov, 'a14', t), rd(a.aov, 'a15', t) * 4
    V = view_dirs(N.shape, cam)
    sil = cv2.erode(silhouette((only[..., ::-1] * 255).astype(np.uint8), box).astype(np.uint8), np.ones((5, 5), np.uint8)) > 0
    dd = np.abs(full0 - rd(a.set, 'no_' + a.mat, t)).max(2)
    m = np.zeros(sil.shape, bool)
    m[box[1]:box[3], box[0]:box[2]] = dd[box[1]:box[3], box[0]:box[2]] > 12 / 255
    m &= sil
    C, sk = game_consts(a.log, int(a.frame), a.fs, a.skin)
    Co = dict(C)
    if a.ours_sh:
        Co['sh'] = np.array([float(v) for v in a.ours_sh.split(',')]).reshape(3, 4)

    def run(c):
        skd = None
        if sk:
            skd = dict(sk, vnl=np.clip(_dot(Ng, c['L']), -1, 1)[m])
        args = [x[m] for x in (N, Ng, V, srgb_to_lin(alb), prm[..., 0], prm[..., 1], prm[..., 2], a14[..., 1], a14[..., 2], a14[..., 0])]
        cube = env[m] / np.maximum(prm[..., 2][m], .05)[:, None]
        return fighter_pbs(*args, cube, c, skd, off)

    xo, xg = run(Co), run(C)
    y = full0[m]
    gm = game[m]
    print('pixels', int(m.sum()))
    enc = lambda x: np.clip(x, 0, None) ** (1 / 2.2)
    print('formula(ours consts) linear mean %s | formula(game consts) %s | ours rendered (enc) %s | game (enc) %s' % (
        xo.mean(0).round(3), xg.mean(0).round(3), y.mean(0).round(3), gm.mean(0).round(3)))

    def curve(x, y):   # per channel: the median rendered value in bins of the formula's encoded value
        out = []
        for c in range(3):
            e = enc(x[:, c])
            qs = np.quantile(e, np.linspace(0, 1, 41))
            idx = np.clip(np.searchsorted(qs, e, side='right') - 1, 0, 39)
            xs = np.array([e[idx == i].mean() if (idx == i).any() else np.nan for i in range(40)])
            ys = np.array([np.median(y[idx == i, c]) if (idx == i).any() else np.nan for i in range(40)])
            ok = ~np.isnan(xs)
            out.append((xs[ok], ys[ok]))
        return out

    if a.dump:
        np.savez(a.dump, xo=xo, xg=xg, y=y, gm=gm, N=N[m], Ng=Ng[m], alb=alb[m], prm=prm[m], a14=a14[m])
    cur = curve(xo, y)
    ap_ = lambda x: np.stack([np.interp(enc(x[:, c]), *cur[c]) for c in range(3)], -1)
    po, pg = ap_(xo), ap_(xg)
    print('through the tone curve fitted on our render:')
    print('  formula(ours consts) vs ours rendered : mean err %s  MAE %.4f  corr %.3f' % ((po - y).mean(0).round(4), np.abs(po - y).mean(), np.corrcoef(po.ravel(), y.ravel())[0, 1]))
    print('  formula(game consts) vs game frame    : mean err %s  MAE %.4f  corr %.3f' % ((pg - gm).mean(0).round(4), np.abs(pg - gm).mean(), np.corrcoef(pg.ravel(), gm.ravel())[0, 1]))
    print('  ours rendered        vs game frame    : mean err %s  MAE %.4f  corr %.3f' % ((y - gm).mean(0).round(4), np.abs(y - gm).mean(), np.corrcoef(y.ravel(), gm.ravel())[0, 1]))
    L = lambda a_: oklab(a_ * 255)[:, 0]
    for nm, arr in (('ours rendered', y), ('formula(game) ', pg), ('game frame   ', gm)):
        print('  L percentiles 5/25/50/75/95 %-14s %s' % (nm, ' '.join('%.3f' % v for v in np.percentile(L(arr), [5, 25, 50, 75, 95]))))
    if a.sheet:   # game | the formula on the game's constants | ours rendered | residual (formula - game, x3, grey = 0)
        pred = np.zeros(game.shape)
        pred[m] = pg
        ours_img = np.zeros(game.shape)
        ours_img[m] = y
        res = np.full(game.shape, 0.5)
        res[m] = np.clip(0.5 + 3 * (pg - gm), 0, 1)
        gg = game.copy()
        gg[~m] = 0.2
        x0, y0, x1, y1 = box
        cv2.imwrite(a.sheet, (np.hstack([t_[y0:y1, x0:x1] for t_ in (gg, pred, ours_img, res)])[..., ::-1] * 255).astype(np.uint8))


if __name__ == '__main__':
    main()
