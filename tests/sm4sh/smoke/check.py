#!/usr/bin/env python3
"""check.py SCRIPT TRACE [SFX]: reads the `# expect:` lines of a smoke scenario and checks the sim's output trace.

  seen PORT STATE MOTION     the fighter on PORT was in status STATE playing motion kind MOTION on some tick
  absent PORT STATE MOTION   it never was
  percent_gt PORT VALUE      the fighter on PORT ended with more than VALUE percent
  state_seen PORT STATE      the fighter on PORT was in status STATE on some tick
  state_absent PORT STATE    it never was
  state_first PORT STATE TICK  it was first in status STATE on tick TICK
  sound ID TICK              a sound of id ID (hex) started on tick TICK (SFX: sm4shsim --sfx-out's lines)
  item_state STATE           an item (Olimar's Pikmin, kind 60) was in article status STATE on some tick (PB-S4-OLIMAR)
  items_final N              N Pikmin items are out on the last tick
  ymax_gt PORT VALUE         the fighter on PORT was higher than VALUE on some tick
  percent_between PORT LO HI the fighter on PORT ended with a percent in [LO, HI]
  item_made OWNER TICK       the first item OWNER spawned appeared on tick TICK (a charged special's held shot, claim sm4sh.weapon.held-charge)
  item_flies OWNER TICK      and the first of OWNER's items to move (|vel x| > 0.5) moved first on tick TICK (it was held still before)

Statuses and motions are the numbers of the trace (`state` and `x.sm4sh.motion`). Exit 0 when every line holds.
"""
import json
import sys


def main():
    script, trace = sys.argv[1], sys.argv[2]
    sounds = set()
    if len(sys.argv) > 3:
        try:
            for line in open(sys.argv[3]):
                try:
                    ev = json.loads(line)
                except ValueError:
                    continue
                if ev.get('type') == 'play':
                    sounds.add((int(str(ev.get('id', '0')), 16), ev.get('tick')))
        except OSError:
            pass
    expects = []
    for line in open(script):
        if line.startswith('# expect:'):
            expects.append(line.split(':', 1)[1].split())
    seen = set()
    states = set()
    first = {}
    last = {}
    item_states = set()
    ymax = {}
    items_last = 0
    item_made = {}
    item_flies = {}
    for line in open(trace):
        try:
            tick = json.loads(line)
        except ValueError:
            continue
        for i in tick.get('items', []):
            o = i.get('owner')
            item_made.setdefault(o, tick.get('tick'))
            v = i.get('vel')
            if isinstance(v, list) and v and abs(v[0]) > 0.5:
                item_flies.setdefault(o, tick.get('tick'))
        pk = [i for i in tick.get('items', []) if i.get('kind') == 60]
        items_last = len(pk)
        item_states.update(i.get('state') for i in pk)
        for p in tick.get('fighters', []):
            port = p.get('port')
            ymax[port] = max(ymax.get(port, -1e9), p.get('pos', [0, 0])[1])
            motion = p.get('x', {}).get('sm4sh.motion')
            seen.add((port, p.get('state'), motion))
            states.add((port, p.get('state')))
            first.setdefault((port, p.get('state')), tick.get('tick'))
            last[port] = p
    bad = 0
    for e in expects:
        op, args = e[0], e[1:]
        if op in ('seen', 'absent'):
            ok = (int(args[0]), int(args[1]), int(args[2])) in seen
            ok = ok if op == 'seen' else not ok
        elif op == 'state_seen':
            ok = (int(args[0]), int(args[1])) in states
        elif op == 'state_absent':
            ok = (int(args[0]), int(args[1])) not in states
        elif op == 'state_first':
            ok = first.get((int(args[0]), int(args[1]))) == int(args[2])
        elif op == 'sound':
            ok = (int(args[0], 16), int(args[1])) in sounds
        elif op == 'item_state':
            ok = int(args[0]) in item_states
        elif op == 'items_final':
            ok = items_last == int(args[0])
        elif op == 'ymax_gt':
            ok = ymax.get(int(args[0]), -1e9) > float(args[1])
        elif op == 'percent_between':
            ok = float(args[1]) <= float(last.get(int(args[0]), {}).get('percent', 0)) <= float(args[2])
        elif op == 'item_made':
            ok = item_made.get(int(args[0])) == int(args[1])
        elif op == 'item_flies':
            ok = item_flies.get(int(args[0])) == int(args[1])
        elif op == 'percent_gt':
            ok = float(last.get(int(args[0]), {}).get('percent', 0)) > float(args[1])
        else:
            print('unknown expectation', e)
            ok = False
        if not ok:
            bad += 1
            print('  FAIL expect', ' '.join(e))
    print('%s: %d expectations, %d failed' % (script.rsplit('/', 1)[-1], len(expects), bad))
    return 1 if bad or not expects else 0


sys.exit(main())
