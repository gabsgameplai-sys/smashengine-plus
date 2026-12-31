#!/usr/bin/env python3
"""A stage's mesh emitters, vertex by vertex: what the game's vertex program hands its fragment program against what ours hands ours.

  fd_eftcmp.py game ROWS.jsonl.gz --vsdir DIR [--em NAME] [--fs HASH] [--max-vert N] --out GAME.jsonl
  fd_eftcmp.py cmp GAME.jsonl OURS.log [--em SET/NAME,...] [--shift N]

`game`: the rows of `fxdrawdiff.py extract` (an every-tick draw log with the emitters' buffers and vertex records). Each mesh draw's own vertex
program (built by `fxdrawdiff.py world` into DIR) is run on its logged vertices; one line per draw: tick (60 x the scene clock), emitter, the set
block (colour, clock, alpha, matrix), the emitter block's fragment constants (warp 64 / 65, rim 370 / 371, cut 378) and per vertex the model
position, the texture coordinates of the three samplers (out 2.xy, 2.zw, 3.xy), colour 0 / colour 1 (out 0, 1), the factors (out 5: set alpha,
warp strength; out 6: vertex colour) and the world position (the clip position through the inverse camera).
`cmp`: ours' `uvmeshv` lines (SM_ULTFX_EFTVERT=N: the first N vertices of every stage mesh emitter per tick) against them, vertices paired by
model position, per emitter over the ticks both sides have: the largest and mean difference of each quantity. Texture coordinates are compared
modulo 1 where the sampler repeats (samplers 0 and 1); the ramp's (sampler 2) as they are. c0 / c1: the colours x the programs' gains
(c0u8: with ours clamped at 1, what an 8-bit vertex colour carries).
Nothing here reads game files; the inputs describe game data and may live inside or outside the repo.
"""
import argparse, collections, json, math, os, re, subprocess, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fxdrawdiff as X


def game(a):
    rows = list(X.rows_of(a.rows))
    out = open(a.out, 'w')
    tick = None
    procs = {}
    n = 0
    for r in rows:
        if 'K' in r:
            tick = round(float(r['clk']) * 60)   # (the frame's tick; a draw is keyed by its set's own clock below)
            continue
        if not r.get('cb') or r.get('va') is None or r['n'] <= 4:
            continue
        name = X.emitter_name(r)
        if a.em and name not in a.em.split(','):
            continue
        if a.fs and not r['fs'].startswith(a.fs):
            continue
        binp, cbs = X.build_vs(r['vsb'], a.vsdir, '')
        if not binp:
            continue
        L, ni, nv = X.draw_input(r, cbs, {}, 8, a.max_vert)   # (a mesh particle emitter draws one instance per live particle)
        res = subprocess.run([binp], input='\n'.join(L) + '\n', capture_output=True, text=True).stdout.splitlines()
        perv = [v for v in r['va'] if not v['inst']]
        peri = [v for v in r['va'] if v['inst']]
        c8 = [X.fl(x) for x in X.words(r['cb'].get('0.8', ''))]
        inv = X.inv4([c8[32 + 4 * k: 36 + 4 * k] for k in range(4)])
        c9 = [X.fl(x) for x in X.words(r['cb'].get('4.9', '') or r['cb'].get('0.9', ''))]
        c10 = [X.fl(x) for x in X.words(r['cb'].get('0.10', ''))]
        c16 = [X.fl(x) for x in X.words(r['cb'].get('4.16', ''))]
        V = []
        for kk, l in enumerate(res[:ni * nv]):
            k = kk % nv
            seg = l[2:].split('|')
            clip = [float(x) for x in seg[0].split()]
            o = [[float(x) for x in s.split()] for s in seg[1:9]]
            w = [sum(inv[i][j] * clip[j] for j in range(4)) for i in range(4)]
            nrec = min(len(v['r']) for v in perv)
            kr = k * nrec // nv if ni > 1 else k   # (draw_input's pick: several instances take nv of the records spread across the logged range)
            at = {v['a']: X.decode_attr(v['r'][kr], v['size'], v['type']) for v in perv}
            V.append({'p': kk // nv, 'at': {str(i): [round(x, 5) for x in v] for i, v in at.items()}, 'w': [round(w[i] / w[3], 4) for i in range(3)],
                      'o': [[round(x, 5) for x in q] for q in o]})
        out.write(json.dumps({'t': int(round(c10[8])), 'tick': tick, 'em': name, 'fs': r['fs'][:8], 'vs': r['vsb'][:8], 'n': r['n'], 'bl': r['bl'], 'cull': r['cull'],
                              'set': [round(x, 5) for x in c10[:32]], 'k': {i: round(c9[i], 5) for i in (64, 65, 370, 371, 378) if i < len(c9)},
                              'g': [round(x, 5) for x in c16[:21]],
                              'pi': [{str(v['a']): [round(x, 5) for x in X.decode_attr(v['r'][i], v['size'], v['type'])] for v in peri} for i in range(ni)], 'v': V}, separators=(',', ':')) + '\n')
        n += 1
    print('game: %d mesh draws' % n)
    return 0


def read_ours(path, shift):
    """uvmeshv SET/EM age A i K mp x y z uv u0 v0 u1 v1 u2 v2 w x y z c0 r g b c1 r g b a A ek k0 k1 k2 k3"""
    O = collections.defaultdict(dict)
    insts = {}
    for l in open(path, errors='replace'):
        if not l.startswith('uvmeshv '):
            continue
        f = l.split()
        d = {}
        i = 2
        while i < len(f):
            key = f[i]
            n = {'age': 1, 'i': 1, 'at': 3, 'mp': 3, 'uv': 6, 'w': 3, 'c0': 3, 'c1': 3, 'a': 1, 'vc': 4, 'ek': 4}.get(key)
            if n is None:
                break
            d[key] = [float(x) for x in f[i + 1:i + 1 + n]]
            i += 1 + n
        inst = insts.setdefault((f[1], tuple(d['at'])), len([1 for q in insts if q[0] == f[1]]))   # (a set's instances: by their place)
        O[(f[1], inst, int(d['age'][0]) + shift)][int(d['i'][0])] = d
    return O


def wrapd(a, b):
    d = (a - b) % 1.0
    return min(d, 1.0 - d)


def cmp(a):
    G = collections.defaultdict(list)
    for l in open(a.game):
        g = json.loads(l)
        G[g['em']].append(g)
    O = read_ours(a.ours, a.shift)
    ours_by_em = collections.defaultdict(list)
    for (name, inst, t) in O:
        ours_by_em[name].append((inst, t))
    want = a.em.split(',') if a.em else sorted(ours_by_em)
    for name in want:
        em = name.split('/')[-1]
        insts = sorted(set(i for i, _ in ours_by_em.get(name, [])))
        gd = G.get(em, [])
        if not gd or not insts:
            print('%-34s game draws %d, ours instances %d: nothing to pair' % (name, len(gd), len(insts)))
            continue
        for inst in insts:
            S = collections.defaultdict(list)
            nt = 0
            for g in gd:
                ov = O.get((name, inst, g['t']))
                if not ov:
                    continue
                # (several instances of one set: the game's draw whose set translation is nearest ours' first vertex's world offset)
                o0 = next(iter(ov.values()))
                gs = g['set']
                gv0 = g['v'][0]
                best = None
                for gv in g['v']:
                    mp = gv['at'].get('0')
                    if mp is None:
                        continue
                    k = min(ov, key=lambda q: sum((ov[q]['mp'][j] - mp[j]) ** 2 for j in range(3)))
                    d = ov[k]
                    if sum((d['mp'][j] - mp[j]) ** 2 for j in range(3)) > 1e-4:
                        continue
                    pd = math.sqrt(sum((d['w'][j] - gv['w'][j]) ** 2 for j in range(3)))
                    S['_pos'].append(pd)
                    o = gv['o']
                    S['uv0'].append(max(wrapd(d['uv'][0], o[2][0]), wrapd(d['uv'][1], o[2][1])))
                    S['uv1'].append(max(wrapd(d['uv'][2], o[2][2]), wrapd(d['uv'][3], o[2][3])))
                    S['uv2'].append(max(abs(d['uv'][4] - o[3][0]), abs(d['uv'][5] - o[3][1])))
                    gg = g['g'][0] * g['g'][8]   # (the fragment program's colour gains: c16[0] x c16[8])
                    S['c0'].append(max(abs(d['c0'][j] * d['ek'][3] - o[0][j] * gg) for j in range(3)))
                    S['c1'].append(max(abs(d['c1'][j] * d['ek'][3] - o[1][j] * gg) for j in range(3)))
                    S['c0u8'].append(max(abs(min(1.0, d['c0'][j]) * d['ek'][3] - o[0][j] * gg) for j in range(3)))
                    S['vcol'].append(max(abs(d['vc'][j] - o[6][j]) for j in range(4)))
                    S['alpha'].append(abs(d['a'][0] - o[0][3]))
                    S['setalpha'].append(abs(d['ek'][2] - o[5][0]))
                    S['warp'].append(max(abs(d['ek'][0] - o[5][1] * g['k'].get('64', 0.0)), abs(d['ek'][1] - o[5][1] * g['k'].get('65', 0.0))))
                    best = True
                nt += bool(best)
            if not nt:
                continue
            if a.far is not None and S['_pos'] and sum(S['_pos']) / len(S['_pos']) > a.far:
                continue   # (another instance of the set: not this draw)
            print('%-34s inst %d  ticks %d  vertices %d' % (name, inst, nt, len(S['_pos'])))
            for key in ('_pos', 'uv0', 'uv1', 'uv2', 'c0', 'c0u8', 'c1', 'vcol', 'alpha', 'setalpha', 'warp'):
                v = S[key]
                print('    %-9s max %9.4f  mean %9.4f' % (key.strip('_'), max(v), sum(v) / len(v)))
    return 0


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest='cmd', required=True)
    q = sub.add_parser('game')
    q.add_argument('rows')
    q.add_argument('--vsdir', required=True)
    q.add_argument('--em')
    q.add_argument('--fs')
    q.add_argument('--max-vert', type=int, default=96)
    q.add_argument('--out', required=True)
    q = sub.add_parser('cmp')
    q.add_argument('game')
    q.add_argument('ours')
    q.add_argument('--em')
    q.add_argument('--shift', type=int, default=0, help='ours\' age + shift = the game\'s tick')
    q.add_argument('--far', type=float, help='skip a pairing whose mean world distance is above this (another instance of the same set)')
    a = p.parse_args()
    return {'game': game, 'cmp': cmp}[a.cmd](a)


if __name__ == '__main__':
    sys.exit(main())
