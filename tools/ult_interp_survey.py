#!/usr/bin/env python3
"""Survey Ultimate's lua2cpp status code across the cast: how big an ARM64 status interpreter has to be.

    tools/ult_interp_survey.py [--nro DIR] [--fighter fox ...] [--all] [--bound engine/games/ultimate/ult_lua_natives.c]

For each fighter module the status functions it registers (sv_set_status_func(status, line, fn) in its set-up
code; the function pointer is the adrp+add loaded into x3 before the call) are walked through the
call graph: local functions, and exported functions of lua2cpp_common (a PLT stub whose symbol common defines).
Everything else a walk reaches is an import from `main` (the game's executable), which the interpreter must
bind as a native. Reports, per fighter and for the whole cast:
  - entries, functions and instructions reached, the distinct mnemonics used (the interpreter's subset)
  - the natives reached (demangled), split into L2CValue methods, lua_bind module calls and the rest
  - the indirect calls (blr) and how many go through a vtable load
  - with --bound: which natives the interpreter binds (the "_Z..." mangled names in the file)
Capstone is needed (probe-build/switch/venv). Nothing is written into the repo; a research aid
(claim ult.interp.survey); nothing in the engine reads its output. The modules are read from the user's own dump.
"""
import argparse
import collections
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ultimate_acmd_extract as U  # noqa: E402
from capstone import CS_ARCH_ARM64, CS_MODE_ARM, Cs  # noqa: E402

DEF_DIR = os.path.expanduser('~/emulator_codebases/dumps/ultimate_13.0.2/nro')


class Mod:
    def __init__(self, path):
        self.n = U.Nro(path)
        self.plt = self.n.plt
        self.md = Cs(CS_ARCH_ARM64, CS_MODE_ARM)
        self.md.detail = False
        self.cache = {}
        self.t0, self.tl = self.n.text

    def insn(self, a):
        i = self.cache.get(a)
        if i is None:
            g = list(self.md.disasm(bytes(self.n.mem[a:a + 4]), a))
            i = g[0] if g else None
            self.cache[a] = i
        return i


def walk(mods, common, start_mod, start, st):
    """Walk the call graph from (module, addr)."""
    work = [(start_mod, start)]
    seen_fn = st['fns']
    while work:
        m, f = work.pop()
        if (id(m), f) in seen_fn:
            continue
        seen_fn.add((id(m), f))
        blocks, todo = set(), [f]
        while todo:
            a = todo.pop()
            while True:
                if a in blocks or not (m.t0 <= a < m.t0 + m.tl):
                    break
                blocks.add(a)
                i = m.insn(a)
                if i is None:
                    break
                st['insns'] += 1
                mn, op = i.mnemonic, i.op_str
                st['mn'][mn] += 1
                if mn == 'mov' and op.startswith('w1, #'):
                    st['lastw1'] = int(op.split('#')[1], 0)
                if mn == 'bl':
                    t0 = int(op[1:], 16)
                    pn = m.plt.get(t0)
                    if pn in ('_ZNK3lib8L2CValueixEi',):
                        st['gtkeys'][st.get('lastw1')] += 1
                if mn == 'ret':
                    break
                if mn in ('bl', 'b') and op.startswith('#'):
                    t = int(op[1:], 16)
                    nm = m.plt.get(t)
                    if nm is not None:
                        d = common.n.defined.get(nm) if common is not m else None
                        if d is not None:
                            work.append((common, d[0]))
                        else:
                            st['nat'][nm] += 1
                    else:
                        work.append((m, t))
                    if mn == 'b':
                        break
                elif mn == 'b.' or mn.startswith('b.'):
                    todo.append(int(op[1:], 16))
                elif mn in ('cbz', 'cbnz'):
                    todo.append(int(op.split('#')[1], 16))
                elif mn in ('tbz', 'tbnz'):
                    todo.append(int(op.split('#')[-1], 16))
                elif mn in ('blr', 'br'):
                    st['indirect'] += 1
                    st['ind_sites'].append((id(m), a))
                    if mn == 'br':
                        break
                a += 4


def registrations(m):
    """(status const, line, function addr) for each sv_set_status_func call in the module."""
    setf = [a for a, nm in m.plt.items() if 'sv_set_status_func' in U.demangle(nm)]
    out, x3, t = [], None, m.t0
    adrp = {}
    for a in range(m.t0, m.t0 + m.tl, 4):
        i = m.insn(a)
        if i is None:
            continue
        mn, op = i.mnemonic, i.op_str
        if mn == 'adrp':
            r, v = op.split(', ')
            adrp[r] = int(v[1:], 16)
        elif mn == 'add' and op.startswith('x3, x3, #') and 'x3' in adrp:
            x3 = adrp['x3'] + int(op.split('#')[1], 16)
        elif mn == 'bl' and int(op[1:], 16) in setf and x3 is not None:
            out.append((a, x3))
            x3 = None
    return out


def classify(nm):
    d = U.demangle(nm)
    if d.startswith('lib::L2CValue') or d.startswith('lib::L2CTable') or 'lua_bind_get_value' in d:
        return 'L2C'
    if d.startswith('app::lua_bind::'):
        return 'lua_bind'
    if d.startswith('app::sv_animcmd') or d.startswith('app::sv_'):
        return 'sv'
    return 'other'


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--nro', default=DEF_DIR)
    ap.add_argument('--fighter', action='append')
    ap.add_argument('--all', action='store_true')
    ap.add_argument('--bound')
    ap.add_argument('--list', action='store_true', help='print every native, not just counts')
    ap.add_argument('--mangled', action='store_true', help='with --list: also the mangled import name')
    ap.add_argument('--json', help='write each fighter\'s native set (mangled names) and sizes to this file')
    a = ap.parse_args()
    common = Mod(os.path.join(a.nro, 'lua2cpp_common.nro'))
    names = a.fighter or []
    if a.all:
        names = sorted(f[len('lua2cpp_'):-4] for f in os.listdir(a.nro)
                       if f.startswith('lua2cpp_') and f.endswith('.nro') and f != 'lua2cpp_common.nro')
    bound = set()
    if a.bound:
        for l in open(a.bound):
            for mt in re.finditer(r'"(_Z[^"]+)"', l):
                bound.add(mt.group(1))
    cast = collections.Counter()
    sets = {}
    cast_mn = collections.Counter()
    per = {}
    for nm in names:
        m = Mod(os.path.join(a.nro, 'lua2cpp_%s.nro' % nm))
        st = {'fns': set(), 'insns': 0, 'mn': collections.Counter(), 'nat': collections.Counter(), 'indirect': 0, 'ind_sites': [], 'gtkeys': collections.Counter()}
        regs = registrations(m)
        ents = {f for _, f in regs if m.t0 <= f < m.t0 + m.tl}
        for f in sorted(ents):
            walk(None, common, m, f, st)
        nat = {U.demangle(k).split('(')[0] if False else k: v for k, v in st['nat'].items()}
        sets[nm] = {'natives': sorted(nat), 'entries': len(ents), 'fns': len(st['fns']), 'insns': st['insns'], 'indirect': st['indirect']}
        per[nm] = (len(ents), len(st['fns']), st['insns'], st['mn'], nat, st['indirect'])
        for k in nat:
            cast[k] += 1
        cast_mn.update(st['mn'])
        kinds = collections.Counter(classify(k) for k in nat)
        un = [k for k in nat if k not in bound] if a.bound else []
        print('%-12s entries %3d fns %5d insns %7d mnemonics %3d natives %4d (L2C %d lua_bind %d sv %d other %d) indirect %d%s' %
              (nm, len(ents), len(st['fns']), st['insns'], len(st['mn']), len(nat), kinds['L2C'], kinds['lua_bind'],
               kinds['sv'], kinds['other'], st['indirect'], ('  unbound %d' % len(un)) if a.bound else ''))
        if a.list and len(names) == 1:
            for k, v in sorted(nat.items(), key=lambda kv: U.demangle(kv[0])):
                print('   %s %5d %s' % ('B' if k in bound else ' ', v, U.demangle(k)) + ('   [%s]' % k if a.mangled else ''))
            print('mnemonics:', ' '.join('%s:%d' % kv for kv in sorted(st['mn'].items(), key=lambda kv: -kv[1])))
            print('operator[](int) keys:', ' '.join('%s:%d' % (hex(k) if k is not None else '?', v) for k, v in sorted(st['gtkeys'].items(), key=lambda kv: -kv[1])))
    if a.json:
        _dump(a.json, sets)
    if len(names) > 1:
        kinds = collections.Counter(classify(k) for k in cast)
        print('CAST: %d fighters, %d distinct natives (L2C %d lua_bind %d sv %d other %d), %d mnemonics' %
              (len(names), len(cast), kinds['L2C'], kinds['lua_bind'], kinds['sv'], kinds['other'], len(cast_mn)))
        if a.bound:
            print('   bound %d / %d' % (len([k for k in cast if k in bound]), len(cast)))
        hist = collections.Counter()
        for k, v in cast.items():
            hist[min(v, 10)] += 1
        print('   natives by number of fighters reaching them (10 = 10 or more):', dict(sorted(hist.items())))
        if a.list:
            for k, v in sorted(cast.items(), key=lambda kv: (-kv[1], U.demangle(kv[0]))):
                print('   %s %3d %s' % ('B' if k in bound else ' ', v, U.demangle(k)))
            print('mnemonics:', ' '.join('%s:%d' % kv for kv in sorted(cast_mn.items(), key=lambda kv: -kv[1])))


def _dump(path, sets):
    import json
    json.dump(sets, open(path, 'w'))


if __name__ == '__main__':
    main()
