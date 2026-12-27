"""Compare our fighter pixels against Eden's at tick 400 (OKLab). usage: compare.py OURS_DIR [--sheet OUT_DIR] [--only pair_stage,...]
Reference frames: $SM_CACHE_DIR/ultgfx/ref/<pair>_<stage>_t400.png (1920x1080; game data, never in the repo).
Ours: OURS_DIR/<pair>_<stage>.png (full) and _f.png (fighters only), same camera. Masks: ours = fighters-only minus background; the
reference's = GrabCut inside each fighter's box."""
import sys, os, json, numpy as np, cv2

REF = os.environ.get('GFX_REF', os.path.expandvars('$SM_CACHE_DIR/ultgfx/ref'))
MASKS = os.environ.get('GFX_MASKS')   # a folder: masks are saved there on the first run and reused after
PAIRS = [('mario', 'kirby'), ('peach', 'zelda'), ('marth', 'captain'), ('pikachu', 'cloud')]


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


def load(p):
    im = cv2.imread(p, cv2.IMREAD_COLOR)
    if im is None:
        return None
    im = cv2.resize(im, (1920, 1080), interpolation=cv2.INTER_AREA)
    return im[..., ::-1].copy()


def our_masks(only):
    bg = only[2, 2].astype(int)
    d = np.abs(only.astype(int) - bg).sum(2) > 24
    d[:60] = False
    d[820:] = False   # the HUD panels
    d = cv2.morphologyEx(d.astype(np.uint8), cv2.MORPH_OPEN, np.ones((5, 5), np.uint8))
    d = cv2.morphologyEx(d, cv2.MORPH_CLOSE, np.ones((9, 9), np.uint8))
    n, lab, st, _ = cv2.connectedComponentsWithStats(d)
    comps = sorted([(st[i, cv2.CC_STAT_AREA], i) for i in range(1, n) if st[i, cv2.CC_STAT_AREA] > 1500], reverse=True)[:2]
    out = []
    for _, i in comps:
        x, y, w, h = st[i, :4]
        out.append(((lab == i), (x, y, w, h)))
    out.sort(key=lambda t: t[1][0])   # left to right
    return out


def ref_mask(ref, box):
    x, y, w, h = box
    pad = int(0.12 * max(w, h))
    x0, y0, x1, y1 = max(x - pad, 0), max(y - pad, 0), min(x + w + pad, 1919), min(y + h + pad, 1079)
    m = np.zeros(ref.shape[:2], np.uint8)
    # a hint from the geometry: the inner box probably foreground, the margin probably background
    m[y0:y1, x0:x1] = cv2.GC_PR_BGD
    m[y + h // 6:y + h - h // 6, x + w // 5:x + w - w // 5] = cv2.GC_PR_FGD
    m[:y0] = cv2.GC_BGD; m[y1:] = cv2.GC_BGD; m[:, :x0] = cv2.GC_BGD; m[:, x1:] = cv2.GC_BGD
    bgd = np.zeros((1, 65)); fgd = np.zeros((1, 65))
    sub = ref[..., ::-1].copy()
    cv2.grabCut(sub, m, None, bgd, fgd, 4, cv2.GC_INIT_WITH_MASK)
    return (m == cv2.GC_FGD) | (m == cv2.GC_PR_FGD)


def stats(lab, mask):
    mask = cv2.erode(mask.astype(np.uint8), np.ones((5, 5), np.uint8)).astype(bool)
    px = lab[mask]
    if len(px) < 50:
        return None
    L, a, b = px[:, 0], px[:, 1], px[:, 2]
    C = np.hypot(a, b)
    h = np.degrees(np.arctan2(b, a)) % 360
    skin = (h > 30) & (h < 80) & (C > 0.03) & (C < 0.13) & (L > 0.45) & (L < 0.95)
    r = dict(n=len(px), L=L.mean(), C=C.mean(), h=float(np.degrees(np.arctan2(b.mean(), a.mean())) % 360), sdL=L.std(), a=a.mean(), b=b.mean())
    r['skin_n'] = int(skin.sum())
    if skin.sum() > 30:
        r['skin'] = (L[skin].mean(), C[skin].mean(), float(np.degrees(np.arctan2(b[skin].mean(), a[skin].mean())) % 360))
    return r


def main():
    cv2.setRNGSeed(1)   # GrabCut's k-means: the same masks every run
    ours_dir = sys.argv[1]
    sheet = sys.argv[sys.argv.index('--sheet') + 1] if '--sheet' in sys.argv else None
    only = sys.argv[sys.argv.index('--only') + 1].split(',') if '--only' in sys.argv else None
    rows = []
    for pa, pb in PAIRS:
        for st in ['battlefield', 'end']:
            tag = f'{pa}_{pb}_{st}'
            if only and tag not in only:
                continue
            ref = load(f'{REF}/{tag}_t400.png')
            full = load(f'{ours_dir}/{tag}.png')
            fo = load(f'{ours_dir}/{tag}_f.png')
            if ref is None or full is None or fo is None:
                print(tag, 'missing')
                continue
            if ref[560:, :].mean() < 3:   # a cropped capture (the lower half black)
                print(tag, 'reference frame is cropped; skipped')
                continue
            ms = our_masks(fo)
            if MASKS:   # fixed masks (a baseline's): the rows then move only with the shading, not with GrabCut / silhouette noise
                mp = f'{MASKS}/{tag}.npz'
                if os.path.exists(mp):
                    z = np.load(mp)
                    ms = [(z['o0'], tuple(z['b0'])), (z['o1'], tuple(z['b1']))]
                    fixed = [z['r0'], z['r1']]
                else:
                    fixed = None
            else:
                fixed = None
            if len(ms) != 2:
                print(tag, 'our masks', len(ms))
                continue
            lo, lr = oklab(full), oklab(ref)
            names = [pb, pa]   # left fighter is P1's... the left one in the game is the CPU (second name)
            vis = []
            saved = []
            for k, ((om, box), name) in enumerate(zip(ms, names)):
                rm = fixed[k] if fixed else ref_mask(ref, box)
                saved.append((om, rm, box))
                so, sr = stats(lo, om), stats(lr, rm)
                if not so or not sr:
                    print(tag, name, 'no pixels')
                    continue
                dh = (so['h'] - sr['h'] + 180) % 360 - 180
                rows.append(dict(tag=tag, name=name, ref=sr, ours=so, dL=so['L'] - sr['L'], dC=so['C'] - sr['C'], dh=dh, dSD=so['sdL'] - sr['sdL']))
                vis.append((om, rm, box))
            if MASKS and not fixed and len(saved) == 2:
                os.makedirs(MASKS, exist_ok=True)
                np.savez_compressed(f'{MASKS}/{tag}.npz', o0=saved[0][0], b0=np.array(saved[0][2]), r0=saved[0][1], o1=saved[1][0], b1=np.array(saved[1][2]), r1=saved[1][1])
            if sheet:
                os.makedirs(sheet, exist_ok=True)
                x0 = min(b[0] for _, _, b in vis); x1 = max(b[0] + b[2] for _, _, b in vis)
                crops = []
                for img, mk in ((ref, 1), (full, 0)):
                    row = []
                    for om, rm, (x, y, w, h) in vis:
                        pad = 30
                        c = img[max(y - pad, 0):y + h + pad, max(x - pad, 0):x + w + pad]
                        row.append(cv2.resize(c, (240, 300)))
                    crops.append(np.hstack(row))
                cv2.imwrite(f'{sheet}/{tag}.png', np.vstack(crops)[..., ::-1])
    tot = dict(L=[], C=[], l=[])
    for r in rows:
        sk = ''
        if 'skin' in r['ref'] and 'skin' in r['ours']:
            sk = ' skin dL %+.3f dC %+.3f dh %+.0f' % (r['ours']['skin'][0] - r['ref']['skin'][0], r['ours']['skin'][1] - r['ref']['skin'][1],
                                                         (r['ours']['skin'][2] - r['ref']['skin'][2] + 180) % 360 - 180)
        print('%-28s %-8s ref L %.3f C %.3f h %3.0f | dL %+.3f dC %+.3f dh %+4.0f dSD %+.3f%s' % (
            r['tag'], r['name'], r['ref']['L'], r['ref']['C'], r['ref']['h'], r['dL'], r['dC'], r['dh'], r['dSD'], sk))
        tot['L'].append(abs(r['dL'])); tot['C'].append(abs(r['dC']))
        tot['l'].append(r['dL'] ** 2 + (2 * r['dC']) ** 2 + r['dSD'] ** 2 / 2)
    if rows:
        print('MEAN |dL| %.4f |dC| %.4f loss %.5f (n=%d)' % (np.mean(tot['L']), np.mean(tot['C']), np.mean(tot['l']), len(rows)))
    json.dump(rows, open(os.path.join(ours_dir, 'cmp.json'), 'w'), default=float)


main()
