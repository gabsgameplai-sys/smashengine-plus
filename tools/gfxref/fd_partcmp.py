#!/usr/bin/env python3
"""Which stage meshes each side draws over a match: the game's draws (index counts per tick) against ours (SM_ULT_PARTLOG).
usage: fd_partcmp.py OURS_PARTLOG GAME_LOG.gz [--min TICKS] [--all] [--detail INDEXCOUNT] [--fs PREFIX]
Ours: one headless run with SM_ULT_PARTLOG=1 SM_ULT_MATLOG= SM_DRAWLOG=/dev/null SM_DRAWLOG_EVERY=10, stderr kept (PARTDEF / MAT / PARTLOG lines).
The game's log: EDEN_DRAWLOG through fd_fifo_filter.py (main-pass draws, any fragment program). A mesh is keyed by its index count; meshes
sharing a count are compared by how many draws of that count a tick has. Prints, per index count, the tick spans where ours draws more
(`extra`) or fewer (`missing`) than the game, with our meshes' names; spans shorter than --min ticks (default 40) are left out."""
import sys, re, collections
sys.path.insert(0, __file__.rsplit('/', 1)[0])
import fd_dl as dl

args = [a for a in sys.argv[1:] if not a.startswith('--')]
mn = 40
only_fs = None   # --fs PREFIX: the game's draws of one fragment program only (index counts the HUD shares, like 6)
for i, a in enumerate(sys.argv):
    if a in ('--min', '--detail', '--fs'):
        if a == '--min':
            mn = int(sys.argv[i + 1])
        if a == '--fs':
            only_fs = sys.argv[i + 1]
        args.remove(sys.argv[i + 1])
show_all = '--all' in sys.argv

seen = {}
partdef = {}   # (set, part) -> [(mesh, mat, occurrence)]
nidx = {}      # (mesh, mat) -> index count
ours = collections.defaultdict(lambda: collections.Counter())   # tick -> Counter(n)
names = collections.defaultdict(set)
setparts = collections.defaultdict(list)
for l in open(args[0], errors='replace'):
    if l.startswith('PARTDEF'):
        p = l.split()
        if int(p[4]) >= 0:
            mm = (p[6], p[8] if len(p) > 8 else '')
            seen[mm] = seen.get(mm, 0) + 1   # (the same mesh and material names in two sets: the k-th PARTDEF is the k-th MAT line)
            partdef.setdefault((int(p[2]), int(p[4])), []).append(mm + (seen[mm] - 1,))
            setparts[int(p[2])].append(int(p[4]))
    elif l.startswith('MAT '):
        m = re.match(r'MAT (\S+) (\S+) nidx=(\d+)', l)
        if m:
            nidx.setdefault((m.group(1), m.group(2)), []).append(int(m.group(3)))
    elif l.startswith('PARTLOG'):
        p = l.split()
        t, k = int(float(p[2])), int(p[4])
        parts = sorted(set(setparts[k])) if p[5] == 'all' else [int(x) for x in p[8:]]
        for q in parts:
            for mm in partdef.get((k, q), []):
                nl = nidx.get(mm[:2])
                n = nl[mm[2] % len(nl)] if nl else 0
                if n:
                    ours[t][n] += 1
                    names[n].add('%d:%s' % (k, mm[0]))
game = collections.defaultdict(lambda: collections.Counter())
for path in args[1:]:
    L = dl.load(path)
    t0 = L.tick0()
    for f, fr in L.frames.items():
        if fr['clk'] is None:
            continue
        t = round(fr['clk'] * 60)
        if not any(d['fs'].startswith('0e4edbc5') or d['fs'].startswith('1b4de458') for d in fr['draws']) and len(fr['draws']) < 100:
            continue   # (a frame the log caught part of)
        if f - 60 * fr['clk'] > t0 + 60:
            continue   # (after the match: the clock started again)
        for d in fr['draws']:
            if d.get('rt') != '1920x1080' or d['fs'].startswith('0000') or (only_fs and not d['fs'].startswith(only_fs)):
                continue
            game[(t, path)][int(d['n'])] += 1
# The log catches part of some frames (which draws are missing differs per boot): a tick's count is the most any logged frame within
# 12 ticks has, over all the logs given.
raw = collections.defaultdict(lambda: collections.Counter())
for (t, path), c in game.items():
    for n, v in c.items():
        if v > raw[t][n]:
            raw[t][n] = v
game = collections.defaultdict(lambda: collections.Counter())
rt = sorted(raw)
for i, t in enumerate(rt):
    j = i
    while j > 0 and t - rt[j - 1] <= 12:
        j -= 1
    while j < len(rt) and rt[j] - t <= 12:
        for n, c in raw[rt[j]].items():
            if c > game[t][n]:
                game[t][n] = c
        j += 1
ot = sorted(ours)
gt = sorted(t for t in game if ot[0] <= t <= ot[-1])


def near(t):
    import bisect
    i = bisect.bisect_left(ot, t)
    c = [ot[j] for j in (i - 1, i) if 0 <= j < len(ot)]
    return min(c, key=lambda x: abs(x - t))


def spans(ts, gap=45):
    out = []
    for t in ts:
        if out and t - out[-1][1] <= gap:
            out[-1][1] = t
        else:
            out.append([t, t])
    return out


detail = None
for i, a in enumerate(sys.argv):
    if a == '--detail':
        detail = int(sys.argv[i + 1])
if detail is not None:   # one index count, tick by tick: game count / ours count
    row = ['%d:%d/%d' % (t, game[t][detail], ours[near(t)][detail]) for t in gt if game[t][detail] or ours[near(t)][detail]]
    for i in range(0, len(row), 16):
        print(' '.join(row[i:i + 16]))
    sys.exit(0)
for n in sorted(names):
    extra, missing, both = [], [], []
    for t in gt:
        o, g = ours[near(t)][n], game[t][n]
        (extra if o > g else missing if o < g else both).append(t) if (o or g) else None
    ex = [s for s in spans(extra) if s[1] - s[0] >= mn]
    mi = [s for s in spans(missing) if s[1] - s[0] >= mn]
    if ex or mi or show_all:
        f = lambda ss: ' '.join('%d-%d' % (a, b) for a, b in ss)
        print('n=%d %s\n    same %s\n    extra %s\n    missing %s' % (n, ' '.join(sorted(names[n]))[:160], f(spans(both)), f(ex), f(mi)))
