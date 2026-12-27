#!/usr/bin/env python3
"""trailcmp.py: the game's weapon trails (probe `ecTrace` rows, BRAWL_PROBE_FX=life) against ours (brawlsim --fx-life-out `vTstep` rows).

    trailcmp.py GAME.exp.fx.jsonl OURS.life.jsonl [--owner N] [--shift K] [-v]

Pairs game trails and ours by order of first appearance (per owner), then per tick compares the sample lists (newest first, two edge points
each): the maximum point distance, the sample counts and the fade. `--shift K` compares our tick T with the game's tick T+K. Prints a summary
per trail and, with -v, every tick.
"""
import json, sys, math


def load(path, fn):
    rows = []
    with open(path) as f:
        for line in f:
            if '"%s"' % fn not in line:
                continue
            try:
                rows.append(json.loads(line))
            except ValueError:
                pass
    return rows


def game_pts(r):
    n, cur, filled, ring = r['n'], r['cur'], r['filled'], r['ring']
    out = []
    for k in range(filled):
        i = (cur - k) % n
        out.append(ring[6 * i:6 * i + 6])
    return out


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('-')]
    verbose = '-v' in sys.argv
    shift = 0
    if '--shift' in sys.argv:
        shift = int(sys.argv[sys.argv.index('--shift') + 1])
        args = [a for a in args if a != str(shift)]
    g = load(args[0], 'ecTrace')
    o = load(args[1], 'vTstep')
    # group by id
    gt, ot = {}, {}
    for r in g:
        gt.setdefault(r['id'], {})[r['tick']] = r
    for r in o:
        ot.setdefault(r['tid'], {})[r['tick']] = r
    gids = sorted(gt, key=lambda i: min(gt[i]))
    oids = sorted(ot, key=lambda i: min(ot[i]))
    print('game trails %d, ours %d' % (len(gids), len(oids)))
    for k, (gi, oi) in enumerate(zip(gids, oids)):
        gs, os_ = gt[gi], ot[oi]
        print('trail %d: game ticks %d-%d (%d), ours %d-%d (%d)' % (k, min(gs), max(gs), len(gs), min(os_), max(os_), len(os_)))
        worst = 0.0
        nmatch = 0
        for t in sorted(os_):
            gr = gs.get(t + shift)
            orr = os_[t]
            if gr is None:
                if verbose:
                    print('  t%d ours only (filled %d)' % (t, orr['filled']))
                continue
            gp = game_pts(gr)
            op = orr['pts']
            nop = len(op) // 6
            m = min(len(gp), nop)
            err = 0.0
            for s in range(m):
                for q in range(6):
                    err = max(err, abs(gp[s][q] - op[6 * s + q]))
            worst = max(worst, err)
            nmatch += 1
            if verbose or len(gp) != nop or abs(gr['fade'] - orr['fade']) > 1e-4:
                print('  t%d samples game %d ours %d  max err %.4f  fade game %.3f ours %.3f' % (t, len(gp), nop, err, gr['fade'], orr['fade']))
        for t in sorted(gs):
            if t - shift not in os_:
                print('  t%d game only (filled %d, fade %.3f)' % (t, gs[t]['filled'], gs[t]['fade']))
        print('  compared %d ticks, worst point error %.4f' % (nmatch, worst))


main()
