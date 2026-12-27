#!/usr/bin/env python3
"""svgflat.py — flatten an SVG's paths (M L H V C S Q Z, relative or absolute) into polylines.
Used by tools/art/gen_controller_art.py. No dependencies; transforms on <g> are applied (translate/scale/matrix)."""
import math, re, xml.etree.ElementTree as ET

def _num(s):
    return [float(x) for x in re.findall(r'[-+]?(?:\d*\.\d+|\d+\.?)(?:[eE][-+]?\d+)?', s)]

def _mat(t):
    m = [1, 0, 0, 1, 0, 0]
    for name, args in re.findall(r'(\w+)\s*\(([^)]*)\)', t or ''):
        a = _num(args)
        if name == 'translate': n = [1, 0, 0, 1, a[0], a[1] if len(a) > 1 else 0]
        elif name == 'scale': n = [a[0], 0, 0, a[1] if len(a) > 1 else a[0], 0, 0]
        elif name == 'matrix': n = a
        elif name == 'rotate':
            c, s_ = math.cos(math.radians(a[0])), math.sin(math.radians(a[0])); n = [c, s_, -s_, c, 0, 0]
        else: continue
        m = _mul(m, n)
    return m

def _mul(p, q):   # apply q first, then p
    return [p[0]*q[0]+p[2]*q[1], p[1]*q[0]+p[3]*q[1], p[0]*q[2]+p[2]*q[3], p[1]*q[2]+p[3]*q[3],
            p[0]*q[4]+p[2]*q[5]+p[4], p[1]*q[4]+p[3]*q[5]+p[5]]

def _ap(m, x, y): return (m[0]*x+m[2]*y+m[4], m[1]*x+m[3]*y+m[5])

def flatten(d, steps=10):
    """-> list of (points, closed)"""
    out, cur, start, pts, closed = [], (0, 0), (0, 0), [], False
    toks = re.findall(r'[MmLlHhVvCcSsQqTtAaZz]|[-+]?(?:\d*\.\d+|\d+\.?)(?:[eE][-+]?\d+)?', d)
    i, cmd, lastc = 0, None, None
    def take(n):
        nonlocal i
        v = [float(t) for t in toks[i:i+n]]; i += n; return v
    while i < len(toks):
        if re.match(r'[A-Za-z]', toks[i]): cmd = toks[i]; i += 1
        if cmd in 'Zz':
            if pts: pts.append(start); out.append((pts, True))
            pts, cur, lastc = [], start, None; continue
        rel = cmd.islower(); C = cmd.upper()
        ox, oy = cur if rel else (0, 0)
        if C == 'M':
            x, y = take(2); cur = (ox+x, oy+y); start = cur
            if pts: out.append((pts, False))
            pts = [cur]; cmd = 'l' if rel else 'L'; lastc = None
        elif C == 'L':
            x, y = take(2); cur = (ox+x, oy+y); pts.append(cur); lastc = None
        elif C == 'H':
            x, = take(1); cur = (ox+x if rel else x, cur[1]); pts.append(cur); lastc = None
        elif C == 'V':
            y, = take(1); cur = (cur[0], oy+y if rel else y); pts.append(cur); lastc = None
        elif C in 'CS':
            if C == 'C': x1, y1, x2, y2, x, y = take(6); p1 = (ox+x1, oy+y1)
            else:
                x2, y2, x, y = take(4)
                p1 = (2*cur[0]-lastc[0], 2*cur[1]-lastc[1]) if lastc else cur
            p2, p3 = (ox+x2, oy+y2), (ox+x, oy+y); p0 = cur
            for k in range(1, steps+1):
                t = k/steps; u = 1-t
                pts.append((u**3*p0[0]+3*u*u*t*p1[0]+3*u*t*t*p2[0]+t**3*p3[0], u**3*p0[1]+3*u*u*t*p1[1]+3*u*t*t*p2[1]+t**3*p3[1]))
            cur, lastc = p3, p2
        elif C == 'Q':
            x1, y1, x, y = take(4); p1, p2 = (ox+x1, oy+y1), (ox+x, oy+y); p0 = cur
            for k in range(1, steps+1):
                t = k/steps; u = 1-t
                pts.append((u*u*p0[0]+2*u*t*p1[0]+t*t*p2[0], u*u*p0[1]+2*u*t*p1[1]+t*t*p2[1]))
            cur, lastc = p2, p1
        elif C == 'A':
            rx, ry, rot, fa, fs, x, y = take(7); cur = (ox+x, oy+y); pts.append(cur); lastc = None   # (chord only)
        else:
            raise ValueError('path command ' + cmd)
    if pts: out.append((pts, False))
    return out

def paths(svg_file):
    """-> list of dict(points, closed, fill, stroke, bbox) in document coordinates, document order"""
    root = ET.parse(svg_file).getroot()
    res = []
    def walk(el, m):
        tag = el.tag.split('}')[1]
        m = _mul(m, _mat(el.get('transform')))
        if tag == 'path':
            for pts, closed in flatten(el.get('d', '')):
                pp = [_ap(m, x, y) for x, y in pts]
                xs, ys = [p[0] for p in pp], [p[1] for p in pp]
                res.append(dict(points=pp, closed=closed, fill=el.get('fill'), stroke=el.get('stroke'), bbox=(min(xs), min(ys), max(xs), max(ys))))
        for c in el: walk(c, m)
    walk(root, [1, 0, 0, 1, 0, 0])
    return res
