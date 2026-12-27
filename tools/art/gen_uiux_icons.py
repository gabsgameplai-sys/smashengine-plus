#!/usr/bin/env python3
"""gen_uiux_icons.py — the shell's icons from UI/UX Icons (uiuxicons.com, MIT: data/icons/uiuxicons/LICENSE) as triangles.

  gen_uiux_icons.py [SVG_DIR] > engine/frontend/app/icons_uiux.h

Each SVG (a filled path on a 24x24 viewBox: curves and arcs flattened, every subpath triangulated by ear clipping) becomes a
float array of triangles (x0 y0 x1 y1 x2 y2 ...) in the viewBox's units, which the draw list takes as filled triangles. Add an icon
by copying its SVG into data/icons/uiuxicons/ and naming it in ICONS.
"""
import math, os, re, sys

ICONS = ['sun', 'moon']
HERE = os.path.dirname(os.path.abspath(__file__))
SVG_DIR = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, '../../data/icons/uiuxicons')
NUM = re.compile(r'[-+]?(?:\d*\.\d+|\d+\.?)(?:[eE][-+]?\d+)?')


def tokens(d):
    i, n = 0, len(d)
    while i < n:
        c = d[i]
        if c.isalpha(): yield c; i += 1
        elif c in ' ,\t\n\r': i += 1
        else:
            m = NUM.match(d, i)
            yield float(m.group()); i = m.end()


def arc(p0, rx, ry, phi, fa, fs, p1, out):
    (x0, y0), (x1, y1) = p0, p1
    if rx == 0 or ry == 0: out.append(p1); return
    rx, ry = abs(rx), abs(ry); ph = math.radians(phi); cp, sp = math.cos(ph), math.sin(ph)
    dx, dy = (x0 - x1) / 2, (y0 - y1) / 2
    x1p, y1p = cp * dx + sp * dy, -sp * dx + cp * dy
    lam = x1p ** 2 / rx ** 2 + y1p ** 2 / ry ** 2
    if lam > 1: rx, ry = rx * math.sqrt(lam), ry * math.sqrt(lam)
    num = rx ** 2 * ry ** 2 - rx ** 2 * y1p ** 2 - ry ** 2 * x1p ** 2
    den = rx ** 2 * y1p ** 2 + ry ** 2 * x1p ** 2
    co = math.sqrt(max(0, num / den)) * (-1 if fa == fs else 1)
    cxp, cyp = co * rx * y1p / ry, -co * ry * x1p / rx
    cx, cy = cp * cxp - sp * cyp + (x0 + x1) / 2, sp * cxp + cp * cyp + (y0 + y1) / 2
    ang = lambda ux, uy, vx, vy: math.atan2(ux * vy - uy * vx, ux * vx + uy * vy)
    t1 = ang(1, 0, (x1p - cxp) / rx, (y1p - cyp) / ry)
    dt = ang((x1p - cxp) / rx, (y1p - cyp) / ry, (-x1p - cxp) / rx, (-y1p - cyp) / ry)
    if not fs and dt > 0: dt -= 2 * math.pi
    if fs and dt < 0: dt += 2 * math.pi
    steps = max(4, int(abs(dt) / (math.pi / 12)) + 1)
    for k in range(1, steps + 1):
        t = t1 + dt * k / steps
        x, y = rx * math.cos(t), ry * math.sin(t)
        out.append((cp * x - sp * y + cx, sp * x + cp * y + cy))


def cubic(p0, p1, p2, p3, out, steps=10):
    for k in range(1, steps + 1):
        t = k / steps; u = 1 - t
        out.append((u**3 * p0[0] + 3*u*u*t * p1[0] + 3*u*t*t * p2[0] + t**3 * p3[0],
                    u**3 * p0[1] + 3*u*u*t * p1[1] + 3*u*t*t * p2[1] + t**3 * p3[1]))


def subpaths(d):
    t = list(tokens(d)); i = 0; cmd = None; cur = (0, 0); start = (0, 0); poly = None; polys = []; last_c = None
    def num():
        nonlocal i; v = t[i]; i += 1; return v
    while i < len(t):
        if isinstance(t[i], str): cmd = t[i]; i += 1
        rel = cmd.islower(); c = cmd.upper(); ox, oy = cur if rel else (0, 0)
        if c == 'Z':
            if poly: polys.append(poly); poly = None
            cur = start; last_c = None; continue
        if c == 'M':
            if poly: polys.append(poly)
            cur = (ox + num(), oy + num()); start = cur; poly = [cur]; cmd = 'l' if rel else 'L'; last_c = None; continue
        if poly is None: poly = [cur]
        if c == 'L': cur = (ox + num(), oy + num()); poly.append(cur); last_c = None
        elif c == 'H': cur = ((cur[0] if rel else 0) + num(), cur[1]); poly.append(cur); last_c = None
        elif c == 'V': cur = (cur[0], (cur[1] if rel else 0) + num()); poly.append(cur); last_c = None
        elif c == 'C':
            p1 = (ox + num(), oy + num()); p2 = (ox + num(), oy + num()); p3 = (ox + num(), oy + num())
            cubic(cur, p1, p2, p3, poly); cur = p3; last_c = p2
        elif c == 'S':
            p1 = (2 * cur[0] - last_c[0], 2 * cur[1] - last_c[1]) if last_c else cur
            p2 = (ox + num(), oy + num()); p3 = (ox + num(), oy + num())
            cubic(cur, p1, p2, p3, poly); cur = p3; last_c = p2
        elif c == 'A':
            rx, ry, phi, fa, fs = num(), num(), num(), int(num()), int(num())
            p1 = (ox + num(), oy + num()); arc(cur, rx, ry, phi, fa, fs, p1, poly); cur = p1; last_c = None
        else: raise SystemExit('path command %s not handled' % cmd)
    if poly: polys.append(poly)
    return polys


def area(p): return sum(p[i][0] * p[(i + 1) % len(p)][1] - p[(i + 1) % len(p)][0] * p[i][1] for i in range(len(p))) / 2


def ear_clip(p):
    q = []
    for pt in p:
        if not q or math.dist(pt, q[-1]) > 1e-6: q.append(pt)
    if len(q) > 1 and math.dist(q[0], q[-1]) < 1e-6: q.pop()
    if area(q) < 0: q.reverse()
    tris = []
    cross = lambda a, b, c: (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])
    def inside(pt, a, b, c): return cross(a, b, pt) >= 0 and cross(b, c, pt) >= 0 and cross(c, a, pt) >= 0
    guard = 0
    while len(q) > 3 and guard < 10000:
        guard += 1
        for i in range(len(q)):
            a, b, c = q[i - 1], q[i], q[(i + 1) % len(q)]
            if cross(a, b, c) <= 1e-12: continue
            if any(inside(r, a, b, c) for r in q if r not in (a, b, c)): continue
            tris.append((a, b, c)); del q[i]; break
        else: break
    if len(q) == 3: tris.append(tuple(q))
    return tris


out = ['// icons_uiux.h — generated by tools/art/gen_uiux_icons.py from data/icons/uiuxicons/*.svg (UI/UX Icons, MIT, uiuxicons.com). Do not edit.',
       '// Triangles (x0, y0, x1, y1, x2, y2 ...) on the icons\' 24x24 viewBox.', '#pragma once', '']
for name in ICONS:
    svg = open(os.path.join(SVG_DIR, name + '.svg')).read()
    tris = [t for p in subpaths(re.search(r' d="([^"]+)"', svg).group(1)) for t in ear_clip(p)]
    fmt = lambda v: ('%.3f' % v).rstrip('0').rstrip('.') + ('.0F' if float('%.3f' % v) == int(float('%.3f' % v)) else 'F')
    flat = ', '.join(fmt(v) for tr in tris for pt in tr for v in pt)
    out += ['#define UIUX_%s_TRIS %d' % (name.upper(), len(tris)), 'static const float kUiux_%s[] = { %s };' % (name, flat), '']
print('\n'.join(out))
