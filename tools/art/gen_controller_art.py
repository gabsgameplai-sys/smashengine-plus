#!/usr/bin/env python3
"""gen_controller_art.py — turn the controller icons into engine/frontend/app/ctrl_art.h.

Three icons, each a cropped tile (TW x TH) that shows only the device's distinctive controls, all drawn here:
  gc    the face buttons (A B X Y) and the C stick with its octagon ridges
  pad   a generic pad: four round face buttons and a right stick (the shell labels the buttons: ABXY or PlayStation)
  keys  W A S D and the space bar, with the neighbouring keys in a second, dimmed array
Each array is flat floats: polylines as `npts, x0, y0, x1, y1, ...` with the tile's longer side scaled to 1, ended by 0.
Run:  python3 tools/art/gen_controller_art.py > engine/frontend/app/ctrl_art.h
"""
import math, os, sys
sys.path.insert(0, os.path.dirname(__file__))
import svgflat

ROOT = os.path.join(os.path.dirname(__file__), '..', '..')
SRC = os.path.join(ROOT, 'data', 'art', 'src')

def rdp(pts, eps):
    if len(pts) < 3: return pts
    (x0, y0), (x1, y1) = pts[0], pts[-1]
    dx, dy = x1 - x0, y1 - y0
    L = math.hypot(dx, dy) or 1e-9
    best, bi = -1, 0
    for i in range(1, len(pts) - 1):
        d = abs(dy * (pts[i][0] - x0) - dx * (pts[i][1] - y0)) / L
        if d > best: best, bi = d, i
    if best <= eps: return [pts[0], pts[-1]]
    return rdp(pts[:bi + 1], eps)[:-1] + rdp(pts[bi:], eps)

def normalise(polys, eps_frac=0.006):
    xs = [p[0] for pl in polys for p in pl]; ys = [p[1] for pl in polys for p in pl]
    x0, y0, x1, y1 = min(xs), min(ys), max(xs), max(ys)
    s = max(x1 - x0, y1 - y0)
    out = []
    for pl in polys:
        q = [((x - x0) / s, (y - y0) / s) for x, y in pl]
        if len(q) > 3 and q[0] == q[-1]:   # closed: split it so the chord isn't a point
            m = len(q) // 2
            q = rdp(q[:m + 1], eps_frac)[:-1] + rdp(q[m:], eps_frac)
        else:
            q = rdp(q, eps_frac)
        if len(q) >= 2: out.append(q)
    return out, (x1 - x0) / s, (y1 - y0) / s

def circle(cx, cy, r, n=14): return [(cx + r * math.cos(2 * math.pi * i / n), cy + r * math.sin(2 * math.pi * i / n)) for i in range(n + 1)]
def rrect(x, y, w, h, r, n=5):
    pts = []
    for (cx, cy, a0) in ((x + w - r, y + r, -90), (x + w - r, y + h - r, 0), (x + r, y + h - r, 90), (x + r, y + r, 180)):
        for i in range(n + 1):
            a = math.radians(a0 + 90 * i / n); pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    pts.append(pts[0]); return pts

TW, TH = 10.0, 14.0   # the tile, in drawing units; every icon is cropped to it

def ellipse(cx, cy, rx, ry, n=16): return [(cx + rx * math.cos(2 * math.pi * i / n), cy + ry * math.sin(2 * math.pi * i / n)) for i in range(n + 1)]
def circle(cx, cy, r, n=16): return ellipse(cx, cy, r, r, n)
def octagon(cx, cy, r, rot=22.5): return [(cx + r * math.cos(math.radians(rot + 45 * i)), cy + r * math.sin(math.radians(rot + 45 * i))) for i in range(9)]
def box(x, y, w, h): return [(x, y), (x + w, y), (x + w, y + h), (x, y + h), (x, y)]

def arc(cx, cy, r, a0, a1, n=10):
    return [(cx + r * math.cos(math.radians(a0 + (a1 - a0) * i / n)), cy + r * math.sin(math.radians(a0 + (a1 - a0) * i / n))) for i in range(n + 1)]

def bean(cx, cy, r1, r2, a0, a1):   # a curved pad round (cx, cy): the band between radii r1 and r2 from angle a0 to a1, ends rounded
    rm, rr = (r1 + r2) * 0.5, (r2 - r1) * 0.5
    ea, eb = math.radians(a1), math.radians(a0)
    end1 = (cx + rm * math.cos(ea), cy + rm * math.sin(ea)); end0 = (cx + rm * math.cos(eb), cy + rm * math.sin(eb))
    cap1 = arc(end1[0], end1[1], rr, a1, a1 + 180, 6)           # outer end -> inner end, bulging past the band's end
    cap0 = arc(end0[0], end0[1], rr, a0 + 180, a0 + 360, 6)     # inner start -> outer start, bulging back
    return arc(cx, cy, r2, a0, a1, 10) + cap1 + arc(cx, cy, r1, a1, a0, 10) + cap0 + [arc(cx, cy, r2, a0, a1, 10)[0]]

def gc():   # A big, B small, X and Y curved pads wrapped round A, the C stick below: a ridged octagon
    ax, ay, ra = 4.5, 5.5, 2.0
    pl = [circle(ax, ay, ra, 20), circle(ax + 3.35 * math.cos(math.radians(140)), ay + 3.35 * math.sin(math.radians(140)), 0.85, 12)]
    pl.append(bean(ax, ay, ra + 0.75, ra + 2.0, -50, -5))     # X: right of A
    pl.append(bean(ax, ay, ra + 0.75, ra + 2.0, -150, -105))  # Y: above A
    cx, cy = 5.2, 10.9
    pl += [octagon(cx, cy, 2.4), octagon(cx, cy, 1.25)]
    for i in range(8):   # the ridges: spokes from the inner to the outer octagon's corners
        a = math.radians(22.5 + 45 * i)
        pl.append([(cx + 1.25 * math.cos(a), cy + 1.25 * math.sin(a)), (cx + 2.4 * math.cos(a), cy + 2.4 * math.sin(a))])
    return pl

BTN = [(6.1, 1.7), (8.5, 4.1), (6.1, 6.5), (3.7, 4.1)]   # a pad's face buttons: north, east, south, west
BTN_R = 1.15
def pad():
    pl = [circle(cx, cy, BTN_R, 18) for cx, cy in BTN]
    pl += [circle(3.3, 10.6, 2.4, 20), circle(3.3, 10.6, 1.0, 14)]
    # the body's edge: the right grip's outline, curving from the right side down into the grip and out of the crop
    (x0, y0), (cx, cy), (x1, y1) = (9.9, 5.6), (9.9, 11.6), (5.6, 13.95)
    pl.append([((1 - t) ** 2 * x0 + 2 * (1 - t) * t * cx + t * t * x1, (1 - t) ** 2 * y0 + 2 * (1 - t) * t * cy + t * t * y1)
               for t in (i / 12 for i in range(13))])
    return pl

def keys():   # (lit, dim): W A S D and the space bar are lit
    lit, dim = [], []
    K, P, X0 = 2.2, 2.4, 0.5
    for row, letters in enumerate(('QWER', 'ASDF', 'ZXCV')):
        for col, ch in enumerate(letters):
            (lit if ch in 'WASD' else dim).append(box(X0 + col * P + row * 0.0, 1.9 + row * 2.9, K, K))
    dim.append(box(X0, 10.6, 2.0, 2.0))
    lit.append(box(X0 + 2.5, 10.6, 6.5, 2.0))
    return lit, dim

def emit(name, polys):
    s = max(TW, TH)
    print(f'// {name}: {len(polys)} polylines, {sum(len(p) - 1 for p in polys)} segments')
    print(f'#define CA_{name.upper()}_W {TW / s:.4f}F\n#define CA_{name.upper()}_H {TH / s:.4f}F')
    print(f'static const float CA_{name.upper()}[] = {{')
    for pl in polys:
        print('    %d, ' % len(pl) + ', '.join(f'{x / s:.4f}F, {y / s:.4f}F' for x, y in pl) + ',')
    print('    0,\n};\n')

print('// ctrl_art.h — GENERATED by tools/art/gen_controller_art.py; do not edit.\n#pragma once\n')
emit('gc', gc()); emit('pad', pad())
lit, dim = keys(); emit('keys', lit); emit('keys_dim', dim)
print('// the generic pad\'s face buttons (centre x, y, then radius), north east south west, in the same units')
print('static const float CA_PAD_BTN[4][2] = { ' + ', '.join('{ %.4fF, %.4fF }' % (x / max(TW, TH), y / max(TW, TH)) for x, y in BTN) + ' };')
print('#define CA_PAD_BTN_R %.4fF' % (BTN_R / max(TW, TH)))
