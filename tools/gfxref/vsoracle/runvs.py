import sys, struct, subprocess
# runvs.py LOG FS[:N] FRAME K BIN [VERTS [q]]: evaluate a game vertex program (BIN, built by mkvs.sh) on the K-th draw of fragment shader FS (index
# count N) at FRAME of an Eden draw log with EDEN_DRAWLOG_FS, with the logged constant buffers (stage 0) and attributes (instance 0 of the per-instance
# streams). VERTS: the model's vertices, "x y z u v ..." lines (`ulteffecttool PKG verts MODELID`; default: the two logged vertices). Prints each vertex's
# world position (clip = c8[32..47] x world, inverted) and the program's outputs; with q only the world positions. Attributes 8+ are not logged by the
# draw-log patch (it dumps locations 0..7): programs that read them evaluate with zeros there. Research aid (research/ultimate/fighter_effects.md).
log, fs, frame, k, binp = sys.argv[1], sys.argv[2], sys.argv[3], int(sys.argv[4]), sys.argv[5]
verts = [tuple(map(float, l.split()[:5])) for l in open(sys.argv[6])] if len(sys.argv) > 6 else None
draws, cur = [], None
for l in open(log, errors='replace'):
    if l.startswith('CBFS'):
        cur = {'va': [], 'cb': []} if l.split()[1].startswith(fs.split(':')[0]) and (':' not in fs or l.split()[2] == 'n=' + fs.split(':')[1]) else None
        if cur is not None: draws.append(cur)
        continue
    if cur is None: continue
    if l.startswith('VA ') or l.startswith('CB '):
        h, w = l.split(':', 1)
        t = dict(x.split('=') for x in h.split()[1:])
        if t['f'] != frame:
            continue
        (cur['va'] if l[0] == 'V' else cur['cb']).append((t, w))
draws = [d for d in draws if d['cb']]
d = draws[k]
lines = []
for t, w in d['cb']:
    if t['s'] == '0': lines.append('CB %s %s' % (t['i'], ' '.join(w.split())))
def f4(ws, typ, size):
    if typ == '1' and size == '15':   # R16G16 snorm (the model's uv)
        b = struct.unpack('<hh', struct.pack('<I', int(ws[0], 16)))
        return [b[0] / 32767.0, b[1] / 32767.0, 0.0, 1.0]
    if typ == '1':   # snorm8 x4
        b = struct.unpack('<bbbb', struct.pack('<I', int(ws[0], 16)))
        return [x / 127.0 for x in b]
    return [struct.unpack('<f', struct.pack('<I', int(x, 16)))[0] for x in ws[:4]]
pervert = {}
for t, w in d['va']:
    recs = [r.split() for r in w.split('|') if r.split()]
    if t['inst'] == '1':
        v = f4(recs[0], t['type'], t['size'])
        if t['size'] == '2': v = v[:3] + [1.0]
        lines.append('A %s %g %g %g %g' % (t['a'], *v))
    else:
        pervert[t['a']] = (recs, t)
nv = 2 if verts is None else len(verts)
for i in range(nv):
    for a, (recs, t) in pervert.items():
        if a == '0' and verts is not None:
            v = list(verts[i][:3]) + [1.0]
        elif a == '1' and verts is not None and t['size'] == '15':
            v = [verts[i][3], verts[i][4], 0.0, 1.0]
        else:
            v = f4(recs[min(i, len(recs) - 1)], t['type'], t['size'])
            if t['size'] == '2': v = v[:3] + [1.0]
        lines.append('V %s %g %g %g %g' % (a, *v))
    lines.append('E')
out = subprocess.run([binp], input='\n'.join(lines) + '\n', capture_output=True, text=True).stdout
# world positions: clip = c8[32..47] (rows x, y, z, w) x world
c8 = [struct.unpack('<f', struct.pack('<I', int(x, 16)))[0] for t, w in d['cb'] if t['s'] == '0' and t['i'] == '8' for x in w.split()]
M = [c8[32 + 4 * r: 36 + 4 * r] for r in range(4)]
def solve(A, b):
    n = len(A); A = [row[:] + [b[i]] for i, row in enumerate(A)]
    for c in range(n):
        p = max(range(c, n), key=lambda r: abs(A[r][c])); A[c], A[p] = A[p], A[c]
        for r in range(n):
            if r != c:
                f = A[r][c] / A[c][c]
                A[r] = [x - f * y for x, y in zip(A[r], A[c])]
    return [A[i][n] / A[i][i] for i in range(n)]
quiet = len(sys.argv) > 7
for l in out.splitlines():
    p = l.split()
    cl = list(map(float, p[1:5]))
    wv = solve(M, cl) if cl[3] else [0, 0, 0, 1]
    if quiet: print('%.4f %.4f %.4f' % (wv[0] / wv[3], wv[1] / wv[3], wv[2] / wv[3]))
    else: print('world %.3f %.3f %.3f clip %s |' % (wv[0] / wv[3], wv[1] / wv[3], wv[2] / wv[3], ' '.join(p[1:5])), ' '.join(p[5:]))
