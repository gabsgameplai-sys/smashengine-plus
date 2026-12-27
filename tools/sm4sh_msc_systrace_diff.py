#!/usr/bin/env python3
"""Compare the game's MSC native calls with the engine's, tick by tick (the MSC interpreter's oracle).

    tools/sm4sh_msc_systrace_diff.py GAME.sys SIM.sys [--from T] [--to T] [--ctx fighter0|...] [--max N]

GAME.sys: probes/cemu run_probe.py --systrace (lines "tick ctx code pc sys: args -> result", addresses
hex); SIM.sys: sm4shsim --msc-trace (the same with the entity index for ctx and the file's name for code).
Contexts are matched by order of first appearance per kind: the game's contexts running the fighter file
(the code base with the most calls) are fighters 0, 1, ... in that order, the rest weapons; the engine's
are named by entity (fighters first in entity order). Each tick's calls per context are compared as
(pc, sys, args, result); the first difference in each tick/context is printed with a little context.
Ticks where the engine made no call (a status it runs in C) are skipped, and a tick's game calls are taken
from the first one at the position the engine's first call has (the game runs every status from its MSC).
A research aid: where the interpreter's bindings or its call order depart from the game's.
"""
import argparse
import collections
import sys


def load(path, is_game):
    recs = collections.defaultdict(list)   # (tick, ctxname) -> [(pc, sys, args, res)]
    codes = collections.Counter()
    lines = [ln for ln in open(path).read().splitlines() if len(ln.split()) >= 5 and ln.split()[0].isdigit()]   # (a printf's newline splits a record; '@' lines, the probe's object list, are dropped too)
    for ln in lines:
        codes[ln.split()[2]] += 1
    fighter_code = codes.most_common(1)[0][0] if is_game else None
    names = {}
    counts = collections.Counter()
    for ln in lines:
        head, _, res = ln.partition(' -> ')
        p = head.split()
        tick, ctx, code, pc, sysid = int(p[0]), p[1], p[2], p[3], p[4].rstrip(':')
        if is_game:
            kind = 'fighter' if code == fighter_code else 'weapon'
        else:
            kind = 'fighter' if code not in ('blaster_bullet',) and not code.endswith('_bullet') else 'weapon'
        key = (kind, ctx)
        if key not in names:
            names[key] = '%s%d' % (kind, counts[kind])
            counts[kind] += 1
        recs[(tick, names[key])].append((pc, sysid, tuple(p[5:]), res.strip()))
    return recs


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('game')
    ap.add_argument('sim')
    ap.add_argument('--from', dest='t0', type=int, default=0)
    ap.add_argument('--to', dest='t1', type=int, default=1 << 30)
    ap.add_argument('--ctx')
    ap.add_argument('--max', type=int, default=20)
    a = ap.parse_args()
    g = load(a.game, True)
    s = load(a.sim, False)
    keys = sorted(set(k for k in g if a.t0 <= k[0] <= a.t1) | set(k for k in s if a.t0 <= k[0] <= a.t1))
    shown = 0
    same = 0
    for k in keys:
        if a.ctx and k[1] != a.ctx:
            continue
        ga, sa = g.get(k, []), s.get(k, [])
        if not sa:
            continue   # a status the engine runs in C (the game runs every status from its MSC)
        # the engine's calls start where the game's reach the same script position (the game ran its C-side
        # statuses' MSC before a change into an MSC-run one)
        start = next((i for i, c in enumerate(ga) if c[:2] == sa[0][:2]), 0)
        ga = ga[start:]
        if ga == sa:
            same += 1
            continue
        i = 0
        while i < min(len(ga), len(sa)) and ga[i] == sa[i]:
            i += 1
        print('tick %d %s: %d game calls, %d sim calls, first difference at call %d' % (k[0], k[1], len(ga), len(sa), i))
        for j in range(max(0, i - 2), min(max(len(ga), len(sa)), i + 3)):
            gl = ga[j] if j < len(ga) else None
            sl = sa[j] if j < len(sa) else None
            fmt = lambda c: '-' if c is None else '%s sys%s(%s) -> %s' % (c[0], c[1], ' '.join(c[2]), c[3])
            print('   %s %-50s | %s' % ('*' if gl != sl else ' ', fmt(gl), fmt(sl)))
        shown += 1
        if shown >= a.max:
            break
    print('%d tick/context pairs identical' % same)


if __name__ == '__main__':
    sys.exit(main())
