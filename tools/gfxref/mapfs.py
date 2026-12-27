import re, sys, collections
# usage: mapfs.py MATLOG DRAWLOG : label -> fragment hashes (matched by index count n)
fsby = collections.defaultdict(set)
for l in open(sys.argv[2]):
    if not l.startswith('D '):
        continue
    m = re.search(r'fs=(\w+) n=(\d+)', l)
    if m and m.group(1) != '0000000000000000':
        fsby[int(m.group(2))].add(m.group(1))
seen = {}
for l in open(sys.argv[1]):
    if not l.startswith('MAT '):
        continue
    p = l.split()
    label, n, shader = p[2], int(p[3].split('=')[1]), p[5].split('=')[1]
    key = (label, shader)
    seen.setdefault(key, set()).update(fsby.get(n, set()) if len(fsby.get(n, ())) <= 2 else set())
for (label, shader), fs in sorted(seen.items()):
    print('%-48s %-34s %s' % (label[:47], shader[:33], ','.join(sorted(fs))))
