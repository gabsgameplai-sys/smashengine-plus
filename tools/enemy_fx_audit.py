#!/usr/bin/env python3
"""Brawl Subspace enemies: the sound / effect audit (research/brawl/subspace.md section 16).

Compares the sound (0A xx) and graphic (11 xx) events an enemy's archive holds with the ones the engine emitted:

  game:  `brawltool GAME enemyscripts KIND` (the subactions' threads), `... KIND @19 / @20 / @21` (the statuses' loop / exit / init scripts, EnmCommon's
         inlined) and `... KIND wpn` (the weapons' activation scripts and anim-cmd packs), `... KIND aiscripts` (the AI records' check and exec scripts), each walked from its start with the Primid family's kind branch
         (If IC-Basic 21007 == N) taken as the kind decides and every other If taken both ways;
  ours:  `SM_ENEMY_AUDIT=FILE frontend_enemy` (each kind's natural run, the fighter's jabs, every status forced).

  tools/enemy_fx_audit.py DUMPDIR AUDIT [--kind K] [--rows]

DUMPDIR holds kK.txt, kK_w19.txt, kK_w20.txt, kK_w21.txt, kK_wpn.txt, kK_ai.txt (the brawltool outputs above; kept outside the repo or committed in it). Prints, per kind, the events the
game has, the ones ours emitted, and the rows on one side only; --rows prints every (event, id, bone) row with where the game has it.
"""
import argparse
import collections
import os
import re
import sys

LINE = re.compile(r'^\s+(\d+)\s+(\S+)\s+(?:([0-9A-F]{8})\s+)?(.*)$')
KIND_IF = re.compile(r'->@(\d+) req7 IC-Basic21007 2 (\d+)f')
ANY_IF = re.compile(r'->@(\d+)')
CALL = re.compile(r'CALL @(\d+)')
GOTO = re.compile(r'GOTO @(\d+)')


def blocks(path):
    """Yield (label, {offset: (op, word, rest)}) for each script block of a brawltool dump."""
    label, cur, sub = None, None, ''
    if not os.path.exists(path):
        return
    for raw in open(path, errors='replace'):
        if raw.startswith('=== ') or raw.startswith('--- '):
            if cur:
                yield label, cur
            if raw.startswith('==='):
                sub = raw[4:].strip()
                label = sub
            else:
                label = (sub + ' ' + raw[4:].strip()).strip()
            cur = {}
            continue
        m = LINE.match(raw)
        if m and cur is not None:
            cur[int(m.group(1))] = (m.group(2), m.group(3) or '', m.group(4))
    if cur:
        yield label, cur


def walk(code, kind, frames=False):
    """The cosmetic events reachable from offset 0 (kind branches decided, other Ifs both ways); with `frames`, each with the motion frame its waits put it at
    (WAIT_REL / WAIT_ABS on the first pass through a loop)."""
    out, seen = [], set()
    offs = sorted(code)
    nxt = {o: offs[i + 1] if i + 1 < len(offs) else None for i, o in enumerate(offs)}
    stack = [(0, 0.0)] if 0 in code else ([(offs[0], 0.0)] if offs else [])
    while stack:
        o, f = stack.pop()
        while o is not None and o not in seen and o in code:
            seen.add(o)
            op, word, rest = code[o]
            if op == 'RETURN':
                break
            if op in ('WAIT_REL', 'WAIT_ABS'):
                try:
                    n = float(rest.split()[0].rstrip('f'))
                    f = f + n if op == 'WAIT_REL' else n
                except (ValueError, IndexError):
                    pass
            if op == 'COSMETIC' and word:
                out.append((word[:4], rest, f) if frames else (word[:4], rest))
            m = CALL.search('CALL ' + rest) if op == 'CALL' else None
            if m:
                stack.append((int(m.group(1)), f))
            if op == 'GOTO':
                m = GOTO.search(op + ' ' + rest) or GOTO.search(rest)
                o = int(m.group(1)) if m else None
                continue
            if op == 'IF':
                mk = KIND_IF.search(rest)
                if mk:
                    if int(mk.group(2)) != kind:
                        o = int(mk.group(1))
                        continue
                else:
                    ma = ANY_IF.search(rest)
                    if ma:
                        stack.append((int(ma.group(1)), f))
            o = nxt[o]
    return out


def norm(word, rest):
    """(event, id, bone) of a cosmetic event as the audit prints them: ids decimal, bones -1 where none."""
    parts = re.split(r'\s{2,}', rest.strip(), maxsplit=1)   # (the event's name, padded, then its arguments)
    args = parts[1].split() if len(parts) > 1 else []
    # the dump prints the event's name before its arguments: take the first number-looking tokens
    nums = [a for a in args if re.fullmatch(r'-?\d+(\.\d+)?f?|LA-\S+|IC-\S+|true|false', a)]
    ev = word.upper()
    if ev.startswith('0A'):
        return (ev, nums[0] if nums else '?', -1)
    if ev in ('1103', '1104'):
        return (ev, nums[0] if nums else '?', int(nums[2]) if len(nums) > 2 and nums[2].lstrip('-').isdigit() else -1)
    if ev.startswith('11'):
        gid = nums[0] if nums else '?'
        bone = int(nums[1]) if len(nums) > 1 and nums[1].lstrip('-').isdigit() else -1
        if ev in ('1105', '1115'):
            bone = -1
        return (ev, gid, bone)
    return (ev, nums[0] if nums else '-', -1)


def game_rows(dumpdir, kind, played):
    """The game's rows; a subaction's own threads count where the kind plays it (`played`: the audit's motion lines), the rest go to `unused`."""
    rows, unused = collections.defaultdict(set), collections.defaultdict(set)
    for suffix, what in (('', 'sub'), ('_w19', 'loop'), ('_w20', 'exit'), ('_w21', 'init'), ('_wpn', 'weapon'), ('_ai', 'ai')):
        for label, code in blocks(os.path.join(dumpdir, 'k%d%s.txt' % (kind, suffix))):
            m = re.match(r'sub (\d+) ', label) if what == 'sub' else None
            dst = unused if m and int(m.group(1)) not in played else rows
            for word, rest in walk(code, kind):
                if word[:2] not in ('0A', '11'):
                    continue
                key = norm(word, rest)
                dst[key].add('%s %s' % (what, label))
    return rows, unused


def played_subs(audit, kind):
    out = set()
    for raw in open(audit):
        p = raw.split()
        if len(p) == 4 and p[2] == 'motion' and int(p[0]) == kind:
            out.add(int(p[3]))
    return out


def ours_rows(audit, kind):
    rows = collections.defaultdict(set)
    for raw in open(audit):
        p = raw.split()
        if len(p) < 17 or int(p[0]) != kind or p[2] not in ('enemy', 'weapon'):
            continue
        ev, gid, bone = p[12].upper(), int(p[14], 16), int(p[16])
        if not (ev.startswith('0A') or ev.startswith('11')):
            continue
        if ev.startswith('0A'):
            bone = -1
        if ev in ('1105', '1115'):
            bone = -1
        rows[(ev, str(gid), bone)].add('%s %s st%s' % (p[2], p[1], p[4]))
    return rows


def timing(dumpdir, audit, kind):
    """Each sound / effect our enemy emitted from a subaction's own threads (tables 13 / 16) against the frames the script puts it at: (checked, on frame, off rows)."""
    script = collections.defaultdict(list)
    for label, code in blocks(os.path.join(dumpdir, 'k%d.txt' % kind)):
        m = re.match(r'sub (\d+) \S+ table (1[36])$', label)
        if not m:
            continue
        for word, rest, f in walk(code, kind, frames=True):
            key = norm(word, rest)
            script[(int(m.group(1)), key[0], key[1])].append(f)
    checked, on, off = 0, 0, []
    for raw in open(audit):
        p = raw.split()
        if len(p) < 17 or int(p[0]) != kind or p[2] != 'enemy' or not (p[1] == 'natural' or p[1].startswith('status')):
            continue
        ev, gid, sub, fr = p[12].upper(), str(int(p[14], 16)), int(p[6]), float(p[8])
        fs = script.get((sub, ev, gid))
        if not fs:
            continue   # (a status script's or the AI's event, or the frame the subaction began on: not a subaction thread's)
        checked += 1
        best = min(abs(fr - x) for x in fs)
        # (the log has the frame at the end of the tick: up to one motion step past the event's; the loops' later passes repeat the first pass's frames modulo the motion)
        if best <= 1.6 or any(x > 0 and fr > x and abs(((fr - x) % max(x, 1.0))) < 1.6 for x in fs):
            on += 1
        else:
            off.append('sub %d %s %s ours frame %.0f, script %s' % (sub, ev, gid, fr, '/'.join('%.0f' % x for x in fs)))
    return checked, on, off


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('dumpdir')
    ap.add_argument('audit')
    ap.add_argument('--kind', type=int, action='append')
    ap.add_argument('--rows', action='store_true')
    ap.add_argument('--timing', action='store_true', help="also check the subaction threads' events against their script frames")
    a = ap.parse_args()
    kinds = a.kind or [23, 28, 31, 32, 33, 34, 35, 0, 16, 25, 2, 3, 13, 20, 4, 15, 21, 40]   # (the last six: PB-B-SSE10 part RUN's)
    for k in kinds:
        (g, unused), o = game_rows(a.dumpdir, k, played_subs(a.audit, k)), ours_rows(a.audit, k)
        both = set(g) & set(o)
        print('kind %d: game %d events, ours %d, both %d; game only %d, ours only %d (in subactions this kind never plays: %d more)' %
              (k, len(g), len(o), len(both), len(set(g) - set(o)), len(set(o) - set(g)), len(set(unused) - set(g))))
        for key in sorted(set(g) | set(o)):
            side = 'both' if key in both else ('GAME ONLY' if key in g else 'OURS ONLY')
            if side == 'both' and not a.rows:
                continue
            where = sorted(g.get(key, o.get(key, set())))
            print('  %-9s %s id %s bone %d  [%s%s]' % (side, key[0], key[1], key[2], '; '.join(where[:3]), ' ...' if len(where) > 3 else ''))
        if a.timing:
            c, n, off = timing(a.dumpdir, a.audit, k)
            print('  timing: %d subaction-thread events checked, %d on their script frames' % (c, n))
            for row in sorted(set(off))[:8]:
                print('    off: ' + row)
    return 0


if __name__ == '__main__':
    sys.exit(main())
