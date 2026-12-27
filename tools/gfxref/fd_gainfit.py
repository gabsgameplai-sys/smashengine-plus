#!/usr/bin/env python3
"""The game's colour correction (vertex c11[20..22] of the ring draw) over a match against the rule read from end.stdat:
each list starts at its segment's start; over the first BLEND ticks the old list (still running) crossfades into the new one.
usage: fd_gainfit.py LOG.gz [LOG2.gz ...] [--dump]"""
import sys
sys.path.insert(0, __file__.rsplit('/', 1)[0])
import fd_dl as dl

K = {
    'dark': [(0, 1, 1, 1), (800, 1, 1, 1), (1000, .8, 1, .8), (1800, .8, 1, .8), (2000, 1, .8, .5), (2800, 1, .8, .5), (3000, 1, 1, 1)],
    'd2m': [(0, .5, .5, .5), (900, .5, .5, .5)],
    'median': [(0, 1, 1, 1), (200, 1, 1, 1), (250, 1, .85, 1.1), (450, 1, .85, 1.1), (500, 1, 1.1, .9), (700, 1, 1.1, .9), (750, 1, .85, 1.2), (950, 1, .85, 1.2), (1000, 1, 1, 1), (1300, 1, 1, 1)],
    'm2l': [(0, 1, 1, 1), (200, .9, .9, .9), (749, 1, 1, 1), (750, 1.2, 1.2, 1.4), (1200, 1.2, 1.2, 1.4)],
    'light': [(0, 1, 1, 1), (800, 1, 1, 1), (1000, 1, 1.05, .95), (1800, 1, 1.05, .95), (2000, 1, .9, 1.1), (2800, 1, .9, 1.1), (3000, 1, 1, 1)],
    'l2d': [(0, 1.1, .8, .8), (570, 1.1, .8, .8), (585, 1, .5, .5), (960, 1, .5, .5), (980, .3, .3, .3), (1200, .3, .3, .3)],
}


def at(k, f):
    k = K[k]
    f = f % k[-1][0]
    if f <= k[0][0]:
        return k[0][1:]
    for a, b in zip(k, k[1:]):
        if f < b[0]:
            u = (f - a[0]) / (b[0] - a[0])
            return tuple(x + (y - x) * u for x, y in zip(a[1:], b[1:]))
    return k[-1][1:]


OFF = int(sys.argv[sys.argv.index('--off') + 1]) if '--off' in sys.argv else -1
BLEND = 60
# (start tick, list): changes start at change_t0 + OFF; worlds at the change's start + its clip's final frame
SEG = [(0, 'dark'), (1780 + OFF, 'd2m'), (1780 + OFF + 930, 'median'), (4710 + OFF, 'm2l'), (4710 + OFF + 810, 'light'), (7410 + OFF, 'l2d'), (7410 + OFF + 1000, 'dark')]


def model(t):
    j = 0
    while j + 1 < len(SEG) and SEG[j + 1][0] <= t:
        j += 1
    c = at(SEG[j][1], t - SEG[j][0])
    if j > 0 and t - SEG[j][0] < BLEND:
        p = at(SEG[j - 1][1], t - SEG[j - 1][0])
        u = (t - SEG[j][0]) / BLEND
        c = tuple(a + (b - a) * u for a, b in zip(p, c))
    return c


RING = ('89633459', '3024')
for path in [a for a in sys.argv[1:] if a.endswith('.gz')]:
    L = dl.load(path)
    mx, n, worst = 0, 0, None
    for f in sorted(L.frames):
        for d in L.frames[f]['draws']:
            if (d['fs'][:8], d['n']) == RING and (0, 11) in d['cb']:
                w = L.words(d['cb'][(0, 11)])
                T = round(dl.f32(w[28]) * 60)
                g = tuple(dl.f32(x) for x in w[20:23])
                m = model(T)
                e = max(abs(a - b) for a, b in zip(g, m))
                n += 1
                if e > mx:
                    mx, worst = e, (T, g, m)
                if '--dump' in sys.argv or e > 0.012:
                    print(T, ' '.join('%.3f' % x for x in g), '|', ' '.join('%.3f' % x for x in m), 'ERR' if e > 0.012 else '')
                break
    print(path, 'samples', n, 'max error %.4f' % mx, worst)
