#!/usr/bin/env python3
"""ult_interp_smoke.py FIGHTER... | --all : the ground and air specials of a fighter (against a no-input Fox), run through the hand port's templates and through the
lua2cpp interpreter (ULT_LUA=<f> ULT_LUA_SPECIALS=<f>), and what the interpreter did: the status sequence, the natives it was missing, the
engine's "not implemented" notes, and a status that stayed over 250 ticks (a stuck special; Giga Bowser's breath is 180 by itself: start 42 + 1.5 loops of 40 + end 90). There is no Switch trace of these moves: this is
the check that a fighter's whole special set runs and comes back to Wait / Fall, not that it matches (claims ult.lua.specials-unverified).

  tools/ult_interp_smoke.py --sim build/ultimatesim --trace BASE.jsonl --work /tmp/x/ mario fox ...

BASE.jsonl is any hits-probe trace of at least 1500 ticks for two fighters (the sim takes the match's flow and the start positions from it;
a short one can be extended by repeating its last record). Each fighter's script is written to the work directory.
Needs the importer's caches (ultimatesim finds them as usual). Headless; opens no windows."""
import argparse, json, os, subprocess, sys

ap = argparse.ArgumentParser()
ap.add_argument('fighters', nargs='*')
ap.add_argument('--all', action='store_true')
ap.add_argument('--sim', default='build/ultimatesim')
ap.add_argument('--trace', required=True)
ap.add_argument('--work', required=True)
ap.add_argument('--ticks', type=int, default=1500)
ap.add_argument('--fighters-dir', default=os.path.expandvars('$SM_CACHE_DIR/ultimate/fighters'))
a = ap.parse_args()
os.makedirs(a.work, exist_ok=True)
fs = a.fighters
if a.all:
    fs = sorted(f[:-5] for f in os.listdir(a.fighters_dir) if f.endswith('.json') and not f.startswith(('item', 'miienemy', 'element')))

def script(f):
    ev, t = [], 360
    for sx, sy in ((0, 0), (-1, 0), (0, 1), (0, -1)):   # ground: neutral, side (toward Fox), up, down
        ev += [(t, 'B', sx, sy), (t + 2, '-', 0, 0)]
        t += 110
    for sx, sy in ((0, 0), (-1, 0), (0, 1), (0, -1)):   # air: a jump, then each
        ev += [(t, 'X', 0, 0), (t + 2, '-', 0, 0), (t + 14, 'B', sx, sy), (t + 16, '-', 0, 0)]
        t += 130
    p = os.path.join(a.work, f'sp_{f}.txt')
    open(p, 'w').write(f'fighters {f} fox\nstage end\nitems off\ndummy 1\n\n' + ''.join(f'{x} 0 {b} {c} {d}\n' for x, b, c, d in ev))
    return p

def run(f, interp):
    env = dict(os.environ)
    out = os.path.join(a.work, f'sp_{f}.{"int" if interp else "hand"}.jsonl')
    env.pop('ULT_LUA', None), env.pop('ULT_LUA_SPECIALS', None)
    if interp:
        env['ULT_LUA'] = f
        env['ULT_LUA_SPECIALS'] = f
    p = subprocess.run([a.sim, '--inputs', script(f), '--trace', a.trace, '--ticks', str(a.ticks), '--out', out, '--lua2cpp-stats'], env=env, capture_output=True, text=True)
    seq, last = [], None
    for l in open(out):
        try:
            d = json.loads(l)
        except ValueError:   # (a sim that died leaves a cut line: report what it had)
            seq.append((-1, 'died'))
            break
        x = [q for q in d['fighters'] if q['port'] == 0]
        if x and x[0]['state'] != last and d['tick'] >= 300:
            seq.append((d['tick'], x[0]['state']))
        last = x[0]['state'] if x else last
    return p, seq

print(f'{"fighter":13s} {"missing":>7s} {"notes":>5s} stuck')
for f in fs:
    p, seq = run(f, True)
    txt = p.stdout + p.stderr
    miss = sorted({l.split('missing native ')[1].split(' ')[0] for l in txt.splitlines() if 'missing native' in l and l.startswith('missing')})
    notes = sorted({l.strip() for l in txt.splitlines() if 'not implemented' in l})
    stuck = [(s, seq[i + 1][0] - t) for i, (t, s) in enumerate(seq[:-1]) if seq[i + 1][0] - t > 250 and s != 0]   # (koopag's SPECIAL_N 0x1dc takes 180 ticks, fireframe 60 and long motions: not stuck)
    print(f'{f:13s} {len(miss):7d} {len(notes):5d} {" ".join("%x:%d" % x for x in stuck)}')
    for m in miss:
        print('    missing', m)
    for n in notes:
        print('    note', n)
