import sys, re, collections
# fxdraws.py DRAWLOG TEXHASH_LOGS... : effect draws (any bound texture named ef_*) per fragment shader: textures, ticks, index count, instances
log = sys.argv[1]
names = {}
for f in sys.argv[2:]:
    for l in open(f, errors='replace'):
        if l.startswith('TEXHASH'):
            p = l.split()
            names[p[1]] = p[2].split(':', 1)[-1]
K = {}
by = collections.OrderedDict()
for l in open(log, errors='replace'):
    if l.startswith('K '):
        m = re.match(r'K f=(\d+) clk=([\d.]+)', l)
        f, c = int(m.group(1)), float(m.group(2))
        if c > 2: K[f] = f - round(60 * c)
        continue
    if not l.startswith('D ') or ' t4=' not in l: continue
    kv = dict(x.split('=', 1) for x in l.split()[1:] if '=' in x)
    tex = [names.get(t.split(':')[-1], '?' + t.split(':')[-1][:6]) for t in re.findall(r't4=(\S+)', l)]
    if not any(t.startswith('ef_') for t in tex): continue
    key = (kv['fs'], kv['n'])
    e = by.setdefault(key, {'tex': tex, 'f': [], 'inst': set(), 'bl': kv.get('bl'), 'vs': kv['vsb']})
    e['f'].append(int(kv['f'])); e['inst'].add(kv['inst'])
import os; t0 = int(os.environ.get("T0", "0"))
print('tick0 frame', t0, collections.Counter(K.values()).most_common(3))
for (fs, n), e in by.items():
    fr = sorted(set(e['f']))
    ticks = [x - t0 for x in fr]
    spans = []
    for t in ticks:
        if spans and t - spans[-1][1] <= 4: spans[-1][1] = t
        else: spans.append([t, t])
    print(fs, 'n=%s' % n, 'inst=%s' % ','.join(sorted(e['inst'], key=int)[:6]), 'bl=%s' % e['bl'], 'vs=%s' % e['vs'][:8], ' '.join(e['tex']), ' ticks', ' '.join('%d-%d' % tuple(s) for s in spans[:8]))
