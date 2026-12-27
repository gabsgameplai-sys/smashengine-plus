"""Which sets of a stage folder does the game draw? (research/ultimate/graphics.md round 13)
usage: setmatch.py DRAWLOG OURS.err
DRAWLOG: Eden's EDEN_DRAWLOG file; OURS.err: stderr of our app with SM_ULT_MATLOG= (empty) and SM_ULT_EXTRASETS= naming the sets to test.
For every set prints how many of its meshes' index counts occur among the game's draws of the last logged frame (a count is a weak key:
a high share of distinct counts, 4+ meshes, says the set is drawn), and the game's counts that no set has."""
import re, sys, collections

frames = collections.defaultdict(list)
for l in open(sys.argv[1]):
    m = re.match(r'D f=(\d+) .* idx=(\d+) .*rt=(\d+)x(\d+)', l)
    if not m:
        continue
    n = re.search(r' n=(\d+) ', l)
    frames[int(m.group(1))].append((int(n.group(1)), int(m.group(3))))
last = max(frames)
game = collections.Counter(n for n, w in frames[last] if w >= 1920 and n > 6)
sets = collections.OrderedDict()
cur = None
for l in open(sys.argv[2], errors='replace'):
    if l.startswith('MATSET'):
        cur = l.split('/')[-1].strip()
        sets.setdefault(cur, set())
    elif l.startswith('MAT ') and cur:
        m = re.search(r'nidx=(\d+)', l)
        if m:
            sets[cur].add(int(m.group(1)))
allours = set()
for s, c in sets.items():
    hit = sorted(c & set(game))
    allours |= c
    print('%-34s meshes %3d  in game %3d  %s' % (s, len(c), len(hit), 'DRAWN' if len(hit) >= max(3, len(c) // 2) else ''))
print('game counts with no set (>6 idx, 1920 wide, frame %d): %d of %d' % (last, len([n for n in game if n not in allours]), len(game)))
