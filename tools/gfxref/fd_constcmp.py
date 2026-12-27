#!/usr/bin/env python3
"""The game's per-draw vertex constants over a match against ours (SM_ULT_UVLOG / SM_ULT_CV8LOG lines).
usage: fd_constcmp.py OURS_CONSTLOG GAME_LOG.gz [GAME_LOG2.gz ...] [--uv] [--cv8] [--gain] [--detail KEY]
uv: the scroll offsets (m2 = -sx t vx, m5 = sy t vy, t = the draw's own c11[28]) of every scrolling map; cv8: the colour multiplier words;
gain: the colour correction c11[20..22].
Ours: one headless run with SM_ULT_UVLOG=1 SM_ULT_CV8LOG=1 SM_DRAWLOG=/dev/null SM_DRAWLOG_EVERY=1, stderr kept. The game's log: EDEN_DRAWLOG
through fd_fifo_filter.py. Keys are (fragment program, index count): two materials sharing both (fedb249a/96, /864) cannot be told apart and
read as errors. ee27e608 (the ground under the clouds) keeps CustomVector31 in words 0-3 and CustomVector6 in 8-11."""
import sys
sys.path.insert(0, __file__.rsplit('/', 1)[0])
import fd_dl as dl

FAM = {  # fs prefix: (maps: (our map, word base, flag word), cv8 base)
    '06ab17f5': (((0, 0, 25), (1, 8, 26), (2, 12, 27)), 20), '34641475': (((0, 0, 25), (1, 8, 26), (2, 12, 27)), 20),
    'e79a5857': (((0, 0, 25), (1, 8, 26), (2, 12, 27)), 20), 'ee27e608': (((1, 0, 26), (0, 8, 27), (2, 12, 28)), 20),
    'fedb249a': (((2, 0, 21), (3, 8, 22)), 16), 'de407907': (((2, 0, 21), (3, 8, 22)), 16),
    'e112bfac': (((2, 0, 16),), 12), '0e4edbc5': (((2, 0, 16),), None),
}
args = [a for a in sys.argv[1:] if not a.startswith('--')]
detail = None
for i, a in enumerate(sys.argv):
    if a == '--detail':
        detail = sys.argv[i + 1]
        args.remove(detail)
ours_uv, ours_cv, ours_gain = {}, {}, {}
for l in open(args[0]):
    p = l.split()
    if p[0] == 'UVLOG':
        ours_uv.setdefault((int(p[6]), int(p[8])), {}).setdefault(int(float(p[2])), []).append((float(p[12]), float(p[13]), float(p[14]), float(p[15])))
    elif p[0] == 'CV8LOG':
        ours_cv.setdefault(int(p[6]), {}).setdefault(int(float(p[2])), []).append(tuple(float(x) for x in p[10:14]))
    elif p[0] == 'WGAINLOG':
        ours_gain[int(float(p[2]))] = tuple(float(x) for x in p[4:7])


def near(d, t):
    if not d:
        return None, None
    k = min(d, key=lambda x: abs(x - t))
    return (k, d[k]) if abs(k - t) <= 6 else (None, None)


RING = ('89633459', '3024')
res_uv, res_cv, res_gain = {}, {}, []
for path in args[1:]:
    L = dl.load(path)
    for f in sorted(L.frames):
        fr = L.frames[f]
        T = None
        for d in fr['draws']:
            if (d['fs'][:8], d['n']) == RING and (0, 11) in d['cb']:
                T = round(dl.f32(L.words(d['cb'][(0, 11)])[28]) * 60)
        if T is None or f > 9700:
            continue
        gdone = False
        for d in fr['draws']:
            fam = FAM.get(d['fs'][:8])
            if not fam or (0, 9) not in d['cb'] or (0, 11) not in d['cb']:
                continue
            c9 = L.words(d['cb'][(0, 9)])
            c11 = L.words(d['cb'][(0, 11)])
            t = dl.f32(c11[28])
            n = int(d['n'])
            key = d['fs'][:8] + '/' + d['n']
            if not gdone and '--gain' in sys.argv:
                gdone = True
                g = tuple(dl.f32(x) for x in c11[20:23])
                to, o = near(ours_gain, T)
                res_gain.append((T, g, o))
            if '--uv' in sys.argv:
                for om, base, flag in fam[0]:
                    sx, sy, vx, vy = (dl.f32(x) for x in c9[base:base + 4])
                    on = c9[flag] != 0
                    e = res_uv.setdefault((key, om), {'n': 0, 'on': 0, 'miss': 0, 'max': 0.0, 'rate': set(), 'worst': None})
                    e['n'] += 1
                    if not on:
                        continue
                    e['on'] += 1
                    e['rate'].add((round(sx, 4), round(sy, 4), round(vx, 4), round(vy, 4)))
                    to, o = near(ours_uv.get((n, om)), T)
                    if o is None:
                        e['miss'] += 1
                        continue
                    dt = (to - T) / 60.0
                    gm2, gm5 = -sx * (t + dt) * vx, sy * (t + dt) * vy
                    err = min(abs(x[1] - gm2) + abs(x[3] - gm5) + abs(x[0] - sx) + abs(x[2] - sy) for x in o)
                    if err > e['max']:
                        e['max'] = err
                        e['worst'] = (T, round(gm2, 4), round(gm5, 4), o[:2])
                    if detail == key:
                        print('  ', key, om, 'T', T, 'clock', round(t, 3), 'game', round(gm2, 4), round(gm5, 4), 'ours', o[:2])
            if '--cv8' in sys.argv and fam[1] is not None:
                g = tuple(dl.f32(x) for x in c9[fam[1]:fam[1] + 4])
                e = res_cv.setdefault(key, {'n': 0, 'miss': 0, 'max': 0.0, 'worst': None, 'rng': [g, g]})
                e['n'] += 1
                e['rng'] = [tuple(min(a, b) for a, b in zip(e['rng'][0], g)), tuple(max(a, b) for a, b in zip(e['rng'][1], g))]
                to, o = near(ours_cv.get(n), T)
                if o is None:
                    e['miss'] += 1
                    continue
                err = min(max(abs(a - b) for a, b in zip(x, g)) for x in o)
                if err > e['max']:
                    e['max'] = err
                    e['worst'] = (T, tuple(round(x, 3) for x in g), [tuple(round(y, 3) for y in x) for x in o[:2]])
                if detail == key:
                    print('  ', key, 'T', T, 'game', tuple(round(x, 3) for x in g), 'ours', [tuple(round(y, 3) for y in x) for x in o[:2]])
if '--uv' in sys.argv:
    print('uv scroll: key map | game draws, scrolling, ours missing | max error (uv units) | game (sx sy vx vy)')
    for (key, om), e in sorted(res_uv.items()):
        if e['on']:
            print(key, om, '|', e['n'], e['on'], e['miss'], '| %.4f' % e['max'], '|', sorted(e['rate'])[:3], e['worst'] if e['max'] > 0.01 else '')
if '--cv8' in sys.argv:
    print('cv8: key | game draws, ours missing | max error | game range | worst')
    for key, e in sorted(res_cv.items()):
        print(key, '|', e['n'], e['miss'], '| %.3f' % e['max'], '|', tuple(round(x, 2) for x in e['rng'][0]), tuple(round(x, 2) for x in e['rng'][1]), '|', e['worst'] if e['max'] > 0.02 else '')
if '--gain' in sys.argv:
    last = None
    mx = 0
    for T, g, o in res_gain:
        if o is None:
            continue
        err = max(abs(a - b) for a, b in zip(g, o))
        mx = max(mx, err)
        gr = tuple(round(x, 3) for x in g)
        if gr != last or err > 0.02:
            last = gr
            print(T, 'game', gr, 'ours', tuple(round(x, 3) for x in o), ('ERR %.3f' % err) if err > 0.02 else '')
    print('gain max error', round(mx, 4))
