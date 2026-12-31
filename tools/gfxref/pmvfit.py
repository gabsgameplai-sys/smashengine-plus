#!/usr/bin/env python3
"""A model emitter's particles against the game's: the linear map from the model's vertices to the world, per particle, on both sides.

  pmvfit.py GAME.jsonl OURS.log [--em NAME,...] [--set SET] [--detail]

GAME.jsonl is `fd_eftcmp.py game ... --max-vert 24` (the game's vertex program run on up to 24 logged vertices of each instance of a mesh draw: model
position `at.0` and world position `w`); OURS.log a run with SM_ULTFX_PMVERT=N SM_ULTFX_PMEM=NAMES (the `pmv` lines: ours' model position and world
position of the first N vertices of every model particle). Vertices are paired by model position. A particle's world position is an affine function of
the model position (scale, turn, translation), so each side is fitted with one 3x3 matrix and a translation; the columns' lengths are the particle's
scale along the model's axes, and the game / ours ratio of those is the size row's answer without the particle count or the spread of the particles
in the way. Nothing here reads game files; the inputs describe game data and may live inside or outside the repo.
"""
import argparse, collections, json, math, re


def solve(A, b):
    n = len(A)
    M = [r[:] + [b[i]] for i, r in enumerate(A)]
    for c in range(n):
        p = max(range(c, n), key=lambda r: abs(M[r][c]))
        M[c], M[p] = M[p], M[c]
        if abs(M[c][c]) < 1e-9:
            return None
        for r in range(n):
            if r != c:
                f = M[r][c] / M[c][c]
                for k in range(c, n + 1):
                    M[r][k] -= f * M[c][k]
    return [M[i][n] / M[i][i] for i in range(n)]


def fit(P, W):
    """world = M model + t by least squares: (M rows, t, the largest residual)."""
    rows = [list(p) + [1.0] for p in P]
    AtA = [[sum(r[i] * r[j] for r in rows) + (1e-6 if i == j and i < 3 else 0.0) for j in range(4)] for i in range(4)]   # (ridge: a flat model has no scale along its normal)
    cols = []
    for k in range(3):
        Atb = [sum(r[i] * W[n][k] for n, r in enumerate(rows)) for i in range(4)]
        x = solve([r[:] for r in AtA], Atb)
        if x is None:
            return None
        cols.append(x)
    err = max(abs(sum(rows[n][i] * cols[k][i] for i in range(4)) - W[n][k]) for n in range(len(rows)) for k in range(3))
    return [[cols[k][i] for i in range(3)] for k in range(3)], [cols[k][3] for k in range(3)], err


def colnorms(M):
    return [math.sqrt(sum(M[k][i] ** 2 for k in range(3))) for i in range(3)]


RX = re.compile(r'^pmv (\S+) age (\S+) i (\d+) mp (\S+) (\S+) (\S+) w (\S+) (\S+) (\S+) org (\S+) (\S+) (\S+) k (\S+) S (\S+) (\S+) (\S+)')


def key(p):
    return tuple(round(x, 3) for x in p)


def read_ours(path):
    """{set/em: [(age, {mp key: world})]} one entry per particle draw."""
    out = collections.defaultdict(list)
    cur = None
    for l in open(path, errors='replace'):
        m = RX.match(l)
        if not m:
            continue
        name, age, i = m.group(1), float(m.group(2)), int(m.group(3))
        mp = [float(m.group(4 + j)) for j in range(3)]
        w = [float(m.group(7 + j)) for j in range(3)]
        if i == 0:
            cur = (age, {}, [float(m.group(14 + j)) for j in range(3)], float(m.group(13)))
            out[name].append(cur)
        cur[1][key(mp)] = w
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('game')
    ap.add_argument('ours')
    ap.add_argument('--em')
    ap.add_argument('--set')
    ap.add_argument('--detail', action='store_true')
    a = ap.parse_args()
    O = read_ours(a.ours)
    byem = collections.defaultdict(list)   # set/em -> [(ratio per axis, age, tick, residual game, residual ours)]
    for l in open(a.game):
        g = json.loads(l)
        if a.em and g['em'] not in a.em.split(','):
            continue
        if not g['pi'] or '5' not in g['pi'][0]:
            continue
        for ii, pi in enumerate(g['pi']):
            gv = [(v['at']['0'][:3], v['w']) for v in g['v'] if v['p'] == ii and '0' in v['at']]
            if len(gv) < 6:
                continue
            gf = fit([p for p, _ in gv], [w for _, w in gv])
            if gf is None or gf[2] > 0.3:
                continue
            gage = g['set'][8] - pi['5'][3]
            best = None
            for name, plist in O.items():
                if name.split('/')[-1] != g['em'] or (a.set and a.set not in name):
                    continue
                for age, vs, S, k in plist:
                    if abs(age - gage) > 1.01:
                        continue
                    pr = [(key(p), w) for p, w in gv if key(p) in vs]
                    if len(pr) < 6:
                        continue
                    of = fit([list(kk) for kk, _ in pr], [vs[kk] for kk, _ in pr])
                    if of is None:
                        continue
                    d = math.dist(gf[1], of[1])   # (the translations: which particle of ours is this one)
                    if best is None or d < best[0]:
                        best = (d, of, name, age, S, k)
            if best is None:
                continue
            d, of, name, age, S, k = best
            gn, on = colnorms(gf[0]), colnorms(of[0])
            byem[name].append(([gn[i] / on[i] if on[i] > 1e-6 else float('nan') for i in range(3)], gage, g['tick'], d, gf[2], of[2], gn, on, S, k))
    print('%-38s %4s  game/ours column length (x y z)       |t| apart  e.g.' % ('set/emitter', 'n'))
    for name in sorted(byem):
        v = [r for r in byem[name] if r[3] < 2.0] or byem[name]
        med = [sorted(r[0][i] for r in v if r[0][i] == r[0][i])[len([1 for r in v if r[0][i] == r[0][i]]) // 2] if any(r[0][i] == r[0][i] for r in v) else float('nan') for i in range(3)]
        mid = v[len(v) // 2]
        print('%-38s %4d  %6.3f %6.3f %6.3f   %8.2f  age %.0f tick %d  game cols %s ours cols %s S %s k %.2f' % (
            name, len(v), med[0], med[1], med[2], mid[3], mid[1], mid[2], [round(x, 2) for x in mid[6]], [round(x, 2) for x in mid[7]], [round(x, 2) for x in mid[8]], mid[9]))
        if a.detail:
            for r in sorted(v, key=lambda r: (r[2], r[1])):
                print('      tick %d age %.0f  ratio %s  apart %.2f  game %s ours %s' % (r[2], r[1], [round(x, 3) for x in r[0]], r[3], [round(x, 3) for x in r[6]], [round(x, 3) for x in r[7]]))


if __name__ == '__main__':
    main()
