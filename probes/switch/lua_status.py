#!/usr/bin/env python3
"""lua_status.py FUNC-substring|0xADDR [NRO] : run a lua2cpp status function through ultimate_acmd_extract's
symbolic interpreter (agent in x0) and print its op list (calls, conditions, jumps). NOTES.md "Ledges".
Needs the dumped lua2cpp_common.nro and the const_value_table.csv labels (paths below; not in the repo)."""
import os, sys, io
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'tools'))
import ultimate_acmd_extract as U

# the fighter's lua global table slots (community names, SSBU dumped status scripts' globals.rs)
GNAMES = {0x9: 'STATUS_KIND_INTERRUPT', 0xA: 'PREV_STATUS_KIND', 0xB: 'STATUS_KIND', 0xE: 'CURRENT_FRAME',
          0x16: 'SITUATION_KIND', 0x17: 'PREV_SITUATION_KIND', 0x1A: 'STICK_X', 0x1B: 'STICK_Y', 0x1C: 'FLICK_X',
          0x1D: 'FLICK_Y', 0x20: 'CMD_CAT1', 0x21: 'CMD_CAT2', 0x22: 'CMD_CAT3', 0x8: 'IS_STOP', 0x5: 'MODULE_ACCESSOR'}
FAKE = [0x7e000000]


class I(U.Interp):
    def import_call(self, st, mangled, site):
        name = U.demangle(mangled)
        base = name.split('(')[0]
        x = lambda k: self.get(st, 'x%d' % k)
        if base == 'lib::L2CValue::operator[]':
            idx = x(1)
            FAKE[0] += 0x40
            a = FAKE[0]
            nm = GNAMES.get(idx, 'g%x' % idx) if U.is_int(idx) else 'idx'
            st.l2c[a] = ('?', ('G', nm))
            self.clobber(st)
            st.r['x0'] = a
            return
        return super().import_call(st, mangled, site)

    def call(self, st, t, site):
        n = self.n
        if t not in n.plt and t not in self.bodies and t not in self.local_names:
            # an unnamed helper of a fighter module: run it in place when it is straight-line (a
            # compiled macro), else show it as a sub-call (read it by address)
            import copy
            snap = (copy.deepcopy(st.r), copy.deepcopy(st.l2c), len(self.ops) if hasattr(self, 'ops') else None)
            try:
                return super().call(st, t, site)
            except U.Fail:
                st.r, st.l2c = snap[0], snap[1]
                dst = self.get(st, 'x8')
                k = self.emit('sub', 'fn_%x' % t)
                self.clobber(st)
                st.r['x0'] = ('ret', k)
                if U.is_int(dst):
                    st.l2c[dst] = ('?', ('ret', k))
                return
        if t not in n.plt and t not in self.bodies and t in self.local_names:
            nm = self.local_names[t].replace('lua2cpp::L2CFighterCommon::', '').replace('lua2cpp::L2CFighterBase::', 'Base::')
            dst = self.get(st, 'x8')
            k = self.emit('sub', nm.split('(')[0])
            self.clobber(st)
            st.r['x0'] = ('ret', k)
            if U.is_int(dst):
                st.l2c[dst] = ('?', ('ret', k))
            return
        return super().call(st, t, site)

    def command(self, st, mangled, name, site):
        for k, p in enumerate(U.split_params(name)):
            if p.strip() in ('lib::L2CValue', 'lib::L2CValue const&'):
                r = 'x%d' % (k + 1)
                v = self.get(st, r)
                if U.is_int(v) and v in st.l2c:
                    lv = st.l2c[v]
                    st.r[r] = lv[1] if lv[0] != 'nil' else 0
        return super().command(st, mangled, name, site)

    def fmt_sym(self, v):
        if v and v[0] == 'G':
            return 'G.%s' % v[1]
        return super().fmt_sym(v)

    def fmt(self, lv):
        if lv[0] in ('i', 'f', 'b') and isinstance(lv[1], tuple):
            return self.fmt_sym(lv[1])
        return super().fmt(lv)


nro = sys.argv[2] if len(sys.argv) > 2 else os.path.expanduser('~/emulator_codebases/dumps/ultimate_13.0.2/nro/lua2cpp_common.nro')
n = U.Nro(nro)
it = I(n, U.load_consts(os.path.join(U.cache_root(), 'ultimate', 'labels', 'const_value_table.csv')))
pat = sys.argv[1]
# an address (a fighter module's unnamed status function, from status_funcs.py) or a name substring
c = [('fn_' + pat, int(pat, 16))] if pat.startswith('0x') else \
    [(U.demangle(k), a) for k, (a, s) in n.defined.items() if pat in U.demangle(k)]
ex = [x for x in c if x[0].split('(')[0].endswith('::' + pat)]
if len(ex) == 1:
    c = ex
if len(c) != 1:
    for x in c[:60]:
        print(x)
    sys.exit(0)
sc = U.Script(c[0][0], 'agent', 0, c[0][1])
sc.cat = 'status'
try:
    it.run_script(sc, 'x0')
except U.Fail as e:
    print('FAIL', e)
o = io.StringIO()
U.write(o, it, 'common', [sc])
print(o.getvalue())
