#!/usr/bin/env python3
"""Generate the Melee asset catalogue's code-derived role tables from the Melee decomp (research/assets.md).

  tools/assets/melee_roles_gen.py [~/decomps/melee]

Writes data/assets/melee/effects.roles (each effect id the game's code spawns by number, with the functions that spawn
it; each particle generator the code creates by number; the effect ids' model descriptors and generators from our
dispatch table; the fighters' special moves' names) and data/assets/melee/items.roles (each ItemKind's number and the
decomp's own name and comment for it). All are facts about the game's code (names and call sites) or community names
(research/movesets, SSBWiki), no game data. Re-run after the decomp renames functions.
"""
import os
import re
import sys
from collections import defaultdict

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = os.path.join(ROOT, 'data', 'assets', 'melee')


def c_files(base):
    for d, _, fs in os.walk(base):
        for f in fs:
            if f.endswith('.c'):
                yield os.path.join(d, f)


FUNC = re.compile(r'^[A-Za-z_][\w \*]*?\b([A-Za-z_]\w*)\s*\([^;]*\)\s*\{?\s*$')
SPAWN = re.compile(r'ef(?:Sync|Async)_Spawn\w*\(([^;]*)')
NUM = re.compile(r'^\s*(0x[0-9A-Fa-f]+|\d+)\s*$')
# The calls that create a particle generator by number: (pattern, index of the id argument, index of the bank argument;
# None: the bank is the id / 1000, as efLib_CreateGenerator's hsd_8039F05C(0, gfx_id / 1000, gfx_id))
GEN_CALLS = [
    (re.compile(r'\bgrLib_801C(?:96F8|97DC|9808)\(([^;]*)'), 0, 1),   # (id, bank, ...)
    (re.compile(r'\bgrLib_801C99C0\(([^;]*)'), 1, 0),                  # (bank, id, jobj, flag)
    (re.compile(r'\bhsd_8039(?:EFAC|F05C|F6CC)\(([^;]*)'), 2, 1),      # (link, bank, id, ...)
    (re.compile(r'\befLib_CreateGenerator\w*\(([^;]*)'), 0, None),     # (id, ...)
]


def effects(decomp):
    src = os.path.join(decomp, 'src', 'melee')
    callers = defaultdict(set)
    for path in c_files(src):
        rel = os.path.relpath(path, os.path.join(decomp, 'src'))
        func = None
        with open(path, encoding='latin1') as f:
            for line in f:
                if line and not line[0].isspace() and '(' in line and not line.rstrip().endswith(';'):
                    m = FUNC.match(line.rstrip())
                    if m and m.group(1) not in ('if', 'while', 'for', 'switch', 'return'):
                        func = m.group(1)
                for m in SPAWN.finditer(line):
                    args = [a.strip() for a in m.group(1).split(',')]
                    # efSync_Spawn(id, ...); efAsync_Spawn(gobj, ptr, kind, id, ...)
                    cand = [args[0]] if 'Sync' in m.group(0) else (args[3:4] if len(args) > 3 else [])
                    for a in cand:
                        n = NUM.match(a)
                        if n and func:
                            callers[int(n.group(1), 0)].add('%s:%s' % (rel, func))
    return callers


def generators(decomp):
    """(bank, id) -> the functions that create that generator by number (outside the effect library and the dispatchers,
    whose rows are in melee_efx_table.h)."""
    src = os.path.join(decomp, 'src', 'melee')
    callers = defaultdict(set)
    for path in c_files(src):
        rel = os.path.relpath(path, os.path.join(decomp, 'src'))
        if rel.startswith('melee/ef/') or rel.endswith('gr/grlib.c'):
            continue
        func = None
        with open(path, encoding='latin1') as f:
            for line in f:
                if line and not line[0].isspace() and '(' in line and not line.rstrip().endswith(';'):
                    m = FUNC.match(line.rstrip())
                    if m and m.group(1) not in ('if', 'while', 'for', 'switch', 'return'):
                        func = m.group(1)
                for pat, ia, ib in GEN_CALLS:
                    for m in pat.finditer(line):
                        args = [a.strip() for a in m.group(1).split(',')]
                        if len(args) <= ia or not func:
                            continue
                        n = NUM.match(args[ia])
                        if not n:
                            continue
                        gid = int(n.group(1), 0)
                        if ib is None:
                            bank = gid // 1000
                        else:
                            if len(args) <= ib or not NUM.match(args[ib]):
                                continue
                            bank = int(args[ib], 0)
                        callers[(bank, gid)].add('%s:%s' % (rel, func))
    return callers


# research/movesets/melee/<name>.toml for each FighterKind's file stem (melee_fighters.h kMeleeFighters)
MOVESET = {'PlMr': 'mario', 'PlFx': 'fox', 'PlCa': 'captain_falcon', 'PlDk': 'donkey_kong', 'PlKb': 'kirby', 'PlKp': 'bowser',
           'PlLk': 'link', 'PlSk': 'sheik', 'PlNs': 'ness', 'PlPe': 'peach', 'PlPp': 'ice_climbers', 'PlNn': 'ice_climbers',
           'PlPk': 'pikachu', 'PlSs': 'samus', 'PlYs': 'yoshi', 'PlPr': 'jigglypuff', 'PlMt': 'mewtwo', 'PlLg': 'luigi',
           'PlMs': 'marth', 'PlZd': 'zelda', 'PlCl': 'young_link', 'PlDr': 'dr_mario', 'PlFc': 'falco', 'PlPc': 'pichu',
           'PlGw': 'mr_game_and_watch', 'PlGn': 'ganondorf', 'PlFe': 'roy'}


def specials():
    out = []
    try:
        import tomllib
    except ImportError:
        return out
    for stem, name in sorted(MOVESET.items()):
        path = os.path.join(ROOT, 'research', 'movesets', 'melee', name + '.toml')
        if not os.path.exists(path):
            continue
        with open(path, 'rb') as f:
            t = tomllib.load(f)
        for mv in t.get('move', []):
            if mv.get('slot') in ('neutral_b', 'side_b', 'up_b', 'down_b') and mv.get('name'):
                out.append((stem, mv['slot'], mv['name'].replace('|', '/')))
    return out


def items(decomp):
    path = os.path.join(decomp, 'src', 'melee', 'it', 'forward.h')
    text = open(path, encoding='latin1').read()
    start = text.index('It_Kind_Capsule')
    start = text.rindex('{', 0, start)
    end = text.index('} ItemKind', start)
    out = []
    names = {}
    val = 0
    for line in text[start + 1:end].split('\n'):
        m = re.match(r'\s*(?:/\*[^*]*\*/\s*)?(It_\w+)\s*(?:=\s*([^,/]+))?,?\s*(?:///?<?\s*(.*))?$', line)
        if not m:
            continue
        name, eq, comment = m.group(1), m.group(2), (m.group(3) or '').strip()
        if eq:
            eq = eq.strip()
            val = int(eq, 0) if re.match(r'^(0x[0-9A-Fa-f]+|\d+)$', eq) else names.get(eq, val)
        names[name] = val
        out.append((val, name, comment))
        val += 1
    return out


def main():
    decomp = os.path.expanduser(sys.argv[1] if len(sys.argv) > 1 else '~/decomps/melee')
    os.makedirs(OUT, exist_ok=True)
    cal = effects(decomp)
    with open(os.path.join(OUT, 'effects.roles'), 'w') as f:
        f.write('# Generated by tools/assets/melee_roles_gen.py from the Melee decomp: each effect id the game\'s code spawns by\n')
        f.write('# number (efSync_Spawn / efAsync_Spawn), with the functions that spawn it. Do not edit by hand.\n')
        f.write('# effect <id hex> | <spawning functions, src-relative>\n')
        for k in sorted(cal):
            f.write('effect 0x%X | %s\n' % (k, ', '.join(sorted(cal[k])[:6]) + (' (+%d more)' % (len(cal[k]) - 6) if len(cal[k]) > 6 else '')))
    # the effect ids' model descriptors (bank * 1000 + index), from our generated dispatch table
    rows = defaultdict(set)
    grows = defaultdict(set)
    tab = os.path.join(ROOT, 'engine', 'games', 'melee', 'gen', 'melee_efx_table.h')
    for line in open(tab):
        m = re.match(r'\s*\{ (0x[0-9A-Fa-f]+), MVK_(MODEL|GEN), [^,]+, [^,]+, [^,]+, (0x[0-9A-Fa-f]+|\d+),', line)
        if m:
            (rows if m.group(2) == 'MODEL' else grows)[int(m.group(3), 0)].add(int(m.group(1), 0))
    with open(os.path.join(OUT, 'effects.roles'), 'a') as f:
        f.write('# model <descriptor: bank * 1000 + index> | <effect ids whose dispatch plays it> (engine/games/melee/gen/melee_efx_table.h,\n')
        f.write('# itself generated from ef/efasync.c, efalt.c, efsync.c)\n')
        for k in sorted(rows):
            f.write('model %d | %s\n' % (k, ' '.join('0x%X' % v for v in sorted(rows[k]))))
        f.write('# gen <generator id hex: bank * 1000 + its index in the bank\'s table> | <effect ids whose dispatch creates it>\n')
        for k in sorted(grows):
            f.write('gen 0x%X | %s\n' % (k, ' '.join('0x%X' % v for v in sorted(grows[k]))))
        gens = generators(decomp)
        f.write('# ptcl <bank> <generator id hex> | <functions that create it by number> (grLib_801C96F8 / 801C97DC / 801C9808 /\n')
        f.write('# 801C99C0, hsd_8039EFAC / F05C / F6CC, efLib_CreateGenerator* outside the effect library)\n')
        for (bank, gid) in sorted(gens):
            fs = sorted(gens[(bank, gid)])
            f.write('ptcl %d 0x%X | %s\n' % (bank, gid, ', '.join(fs)))   # (all: a stage bank's id names one generator per stage)
        f.write('# special <fighter file stem> | <slot> | <name> (research/movesets/melee, SSBWiki: community names, display only)\n')
        for stem, slot, name in specials():
            f.write('special %s | %s | %s\n' % (stem, slot, name))
    its = items(decomp)
    with open(os.path.join(OUT, 'items.roles'), 'w') as f:
        f.write('# Generated by tools/assets/melee_roles_gen.py from the Melee decomp (src/melee/it/forward.h ItemKind): each\n')
        f.write('# item kind\'s number, the decomp\'s name and its comment. Do not edit by hand.\n')
        f.write('# itemkind <number hex> | <enum name> | <comment>\n')
        for v, n, c in its:
            f.write('itemkind 0x%X | %s | %s\n' % (v, n, c))
    print('effects: %d ids, items: %d kinds' % (len(cal), len(its)))


main()
