#!/usr/bin/env python3
"""ultimate_lift.py: a lossy lifter for Smash Ultimate's compiled code, written to be READ (by a person or
an LLM) in few tokens. It is not a decompiler: nothing it prints recompiles, and it drops what doesn't
change the reading (L2CValue construction/copy/destruction, the lua stack, spills, register shuffles).

  ultimate_lift.py status NRO [-o OUT.lst] [--only SUBSTR]     every status function of a lua2cpp module
  ultimate_lift.py native NAME|0xADDR... [-o OUT] [--follow N]  functions of the main executable
  ultimate_lift.py nro NRO NAME|0xADDR... [-o OUT]               named (glob) or addressed lua2cpp functions of a
                                                                 module, e.g. lua2cpp_common's status_*, with the
                                                                 loops and helpers they reach

status: the module's agents (the fighter and its weapons/articles, from the
lua2cpp::create_agent_fighter_status_script_<fighter> dispatch) and each agent's
sv_set_status_func(status, condition, func) registrations (run symbolically out of the agent's vtable), then
one block per function:

  ## pickel SPECIAL_N pre @91660                 agent, status (FIGHTER_/<AGENT>_STATUS_KIND_ dropped), phase
  ## pickel SPECIAL_N1_WAIT main.loop @6e3a0      a main's loop function (sub_shift_status_main's argument)
  ## pickel fn_5e930 @5e930                       a local helper, lifted once
  = same as SPECIAL_S main                        an identical body

native: functions of main (NAME is a glob over the demangled main.syms names, e.g.
'app::FighterSpecializer_Pickel::*'), with --follow N also the unnamed functions they call, N levels down.
Module calls through a module accessor are named from the lua_bind impls (`Work.int(x)`); other loads are
`[p+0x4c8]`.

Reading the output: `if c {` / `} else {` / `loop {` / `while c {` / `do { } while c` / `switch v { 0,1: ...}` /
`break` / `continue` / `ret v`; `L<addr>:` a label a `goto L<addr>` jumps to (what didn't structure). `tN = call`
is a call whose result is used more than once or that has effects; single-use getters are folded into their use;
`t5.2` a lua function's third result. `r20`, `L40`, `rv` (the return value) are variables: a register or stack
L2CValue whose value differs where paths join; `eN` a long expression named once. `G.SITUATION_KIND` the
agent's global table, `T3[1]` a table made here, `a1` an argument, `t5:Work.int(x)` a module call on another
object's accessor, `[p+0x4c8]` a load. Constants: FIGHTER_ dropped, `@` = FIGHTER_<this fighter>_, `W@` =
WEAPON_<this fighter>_, and the prefixes in the file's legend line (IW_ INSTANCE_WORK_ID_, S_ STATUS_KIND_...).
Hashes `h"name"` when labelled, else `h#0x..`. `?` an unknown value; `?(what @addr)` something not lifted (read
the disassembly there: probes/switch/nro_dis.py, or capstone on main.reloc.bin). Lossy: a folded getter may print
after a call it ran before, an assignment at a join is printed at the end of the predecessor, casts and value
sizes are dropped; native C++ (containers, inlined param lookups) reads worse than lua2cpp.

The summary on stderr compares the dump's bytes with the plain disassembly of the same functions
("addr: mnemonic operands", callee names added); tokens ~ bytes/4.

Inputs: the NRO and --main (default ~/emulator_codebases/dumps/ultimate_13.0.2, probes/switch/NOTES.md) are the
user's dumps; labels from <cache>/ultimate/labels. Output goes to the cache drive by default (it may be committed in the repo):

  PY=~/emulator_codebases/probe-build/switch/venv/bin/python3          (capstone; c++filt from the system)
  $PY tools/ultimate_lift.py status $DUMP/nro/lua2cpp_pickel.nro -o <cache>/ultimate/status/pickel.lst
  $PY tools/ultimate_lift.py native 'app::FighterSpecializer_Pickel::*' --follow 1 -o <cache>/ultimate/status/pickel_main.lst
"""
import argparse
import fnmatch
import hashlib
import os
import re
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ultimate_acmd_extract as U  # noqa: E402
from capstone.arm64 import ARM64_OP_IMM, ARM64_OP_REG  # noqa: E402

DUMP = os.path.expanduser('~/emulator_codebases/dumps/ultimate_13.0.2')
UNK = U.UNK
is_int = U.is_int


def hash40(s):
    return (len(s) << 32) | zlib.crc32(s.encode())


# --- the main executable as an Nro-like image ------------------------------------------------------

class MainImage:
    """main.reloc.bin (relocations applied) and main.syms ("0xADDR SIZE TYPE NAME")."""

    def __init__(self, d):
        self.mem = bytearray(open(os.path.join(d, 'main.reloc.bin'), 'rb').read())
        self.text = (0, 0x39C8000)
        self.ro = 0x39C8000
        self.data = 0x4F17000
        self.plt = {}
        self.imp_at = {}
        self.defined = {}
        for line in open(os.path.join(d, 'main.syms')):
            p = line.split()
            if len(p) == 4 and p[2] == 'FUNC':
                self.defined[p[3]] = (int(p[0], 16), int(p[1]))

    def u32(self, a):
        return struct.unpack_from('<I', self.mem, a)[0]

    def u64(self, a):
        return struct.unpack_from('<Q', self.mem, a)[0]


# --- names -----------------------------------------------------------------------------------------

GNAMES = {0x2: 'FIGHTER_KIND', 0x3: 'OBJECT_ID', 0x4: 'OBJECT', 0x5: 'MODULE_ACCESSOR', 0x8: 'IS_STOP', 0x9: 'STATUS_KIND_INTERRUPT',
          0xA: 'PREV_STATUS_KIND', 0xB: 'STATUS_KIND', 0xE: 'STATUS_FRAME', 0x13: 'SUB_STATUS3', 0x14: 'SUB_STATUS2',
          0x15: 'SUB_STATUS', 0x16: 'SITUATION_KIND', 0x17: 'PREV_SITUATION_KIND', 0x1A: 'STICK_X', 0x1B: 'STICK_Y',
          0x1C: 'FLICK_X', 0x1D: 'FLICK_Y', 0x20: 'CMD_CAT1', 0x21: 'CMD_CAT2', 0x22: 'CMD_CAT3', 0x23: 'CMD_CAT4'}
GLOBAL_TABLE = 0xC8     # L2CFighterBase.global_table (NOTES.md "Trace fields")

ABBREV = (('INSTANCE_WORK_ID_', 'IW_'), ('STATUS_WORK_ID_', 'SW_'), ('STATUS_KIND_', 'S_'), ('SITUATION_KIND_', 'SIT_'),
          ('STATUS_WORK_KEEP_FLAG_', 'KEEP_'), ('STATUS_TRANSITION_TERM_ID_', 'TT_'), ('KINETIC_ENERGY_ID_', 'KE_'),
          ('LOG_MASK_FLAG_', 'LOG_'), ('GROUND_CORRECT_KIND_', 'GC_'), ('FS_SUCCEEDS_', 'FS_'), ('KINETIC_TYPE_', 'KT_'),
          ('MOTION_PART_SET_KIND_', 'MPS_'), ('STATUS_ATTR_', 'ATTR_'), ('GROUND_CLIFF_CHECK_KIND_', 'CLIFF_'),
          ('TREADED_KIND_', 'TREAD_'), ('GROUND_TOUCH_FLAG_', 'GT_'), ('CONTROL_PAD_BUTTON_', 'BTN_'),
          ('PAD_CMD_CAT', 'CAT'), ('ATTACK_DIRECTION_', 'ADIR_'), ('COLLISION_KIND_', 'COLL_'))
CTX = {'fighter': None}
LEGEND = ('# legend: FIGHTER_ dropped; @ = FIGHTER_<this fighter>_, W@ = WEAPON_<this fighter>_; '
          + ', '.join('%s %s' % (b, a) for a, b in ABBREV) + ';\n'
          '# G.x the agent global table; tN a call result used twice or with effects; rN/LN a register/stack value\n'
          '# merged at a join; ?(..@a) not lifted (read the disassembly at a); see tools/ultimate_lift.py\n')


def short_const(nm):
    nm = nm.replace(':', '::') if ':' in nm and '::' not in nm else nm
    f = CTX['fighter']
    if f and nm.startswith('FIGHTER_%s_' % f):
        nm = '@' + nm[9 + len(f):]
    elif f and nm.startswith('WEAPON_%s_' % f):
        nm = 'W@' + nm[8 + len(f):]
    elif nm.startswith('FIGHTER_'):
        nm = nm[8:]
    for a, b in ABBREV:
        nm = nm.replace(a, b)
    return nm


PURE = re.compile(r'^(get_|is_|check_|has_|count|find|frame$|rate$|end_frame|motion_kind|status_kind|situation_kind|'
                  r'prev_|lr$|pos|length|angle|speed|scale|stick|button|trigger|.*_num$|damage$|power$)')


def short_call(base):
    """'app::lua_bind::WorkModule__get_int_impl' -> ('Work', 'int'); other names -> (None, short)."""
    m = re.match(r'app::lua_bind::(\w+?)Module__(\w+?)(_impl)?$', base)
    if m:
        mod, fn = m.group(1), m.group(2)
        stem = re.sub(r'(?<!^)([A-Z])', r'_\1', mod).lower()
        fn = re.sub(r'_' + stem + '$', '', fn)
        if fn.startswith('get_'):
            fn = fn[4:]
        return mod, fn
    m = re.match(r'app::lua_bind::(\w+?)__(\w+?)(_impl)?$', base)
    if m:
        return m.group(1), m.group(2)
    for pre in ('lua2cpp::L2CFighterCommon::', 'lua2cpp::L2CFighterBase::', 'lua2cpp::L2CWeaponCommon::',
                'lua2cpp::L2CAgentBase::', 'lib::L2CAgent::', 'app::sv_animcmd::', 'app::sv_module_access::',
                'app::FighterSpecializer_', 'app::WeaponSpecializer_', 'app::', 'lib::', 'lua2cpp::', 'phx::', 'nn::'):
        if base.startswith(pre):
            base = base[len(pre):]
            break
    if '::' in base:
        a, _, b = base.rpartition('::')
        return a.split('::')[-1], b
    return None, base


# --- state -----------------------------------------------------------------------------------------

class St(U.State):
    __slots__ = ('dirty',)

    def __init__(self):
        super().__init__()
        self.dirty = set()

    def copy(self):
        s = St()
        s.r, s.mem, s.l2c, s.lua, s.flags, s.dirty = dict(self.r), dict(self.mem), dict(self.l2c), list(self.lua), \
            self.flags, set(self.dirty)
        return s


MASK40 = (1 << 40) - 1
ARGREGS = ['x%d' % k for k in range(9)] + ['v%d' % k for k in range(8)]
MAXI = 40000      # instructions per pass a function may take (a huge one is cut with a marker)


class Call:
    __slots__ = ('k', 'mod', 'fn', 'recv', 'args', 'pure', 'addr')

    def __init__(self, k, mod, fn, recv, args, pure, addr):
        self.k, self.mod, self.fn, self.recv, self.args, self.pure, self.addr = k, mod, fn, recv, args, pure, addr


class Lifter(U.Interp):
    """One function at a time: run_pass executes the blocks in reverse postorder (U.Interp's model, with
    variables where values differ at a join or round a loop), structure() turns the CFG into if/loop."""

    def __init__(self, img, consts, labels, native=False, modtab=None):
        self.native = native
        super().__init__(img, consts)
        self.labels = labels
        self.modtab = modtab or {}
        self.modoff = {}
        for (mo, vo), (mod, fn, _) in self.modtab.items():
            self.modoff.setdefault(mo, mod)
        self.addr_name = {a: U.demangle(nm) for nm, (a, _) in img.defined.items()}
        self.sizes = {a: s for nm, (a, s) in img.defined.items()}
        self.fake = 0x7e000000
        self.vtable = None
        self.calls = {}
        self.seq = 0
        self.wanted = []        # (addr, kind) functions this one references (loop functions, helpers)
        self.capture = None     # registration capture hook
        self.inl = {}
        self.modimpl = set()
        self.nret_cache = {}
        self.ret_states = []
        self.jt = {}
        self.jt_cmp = {}        # the bound check's address -> the index register
        self.jt_val = {}        # ... -> the index's value there (this pass)
        self.wids = {}
        self.ctx_tags = ()

    # -- CFG ----------------------------------------------------------------------------------------

    def is_tail(self, t, lo, hi):
        if t in self.n.plt:
            return True
        if t == lo:
            return False
        if t in self.local_names:
            return True
        return hi is not None and not (lo <= t < hi)

    def cfg(self, entry):
        hi = entry + self.sizes[entry] if self.sizes.get(entry) else None
        leaders, seen, todo = {entry}, set(), [entry]
        n = 0
        while todo:
            a = todo.pop()
            while a not in seen:
                seen.add(a)
                n += 1
                if n > MAXI:
                    raise U.Fail('function too large')
                i = self.insn(a)
                m = i.mnemonic
                if m == 'br' and a not in self.jt:
                    self.jt[a] = self.jump_table(a, entry)
                if m == 'br' and self.jt.get(a):
                    for t in set(self.jt[a][1]):
                        leaders.add(t)
                        todo.append(t)
                    break
                if m in ('ret', 'udf', 'br') or self.is_unwind(i):
                    break
                if m == 'b':
                    t = i.operands[0].imm
                    if self.is_tail(t, entry, hi):
                        break
                    leaders.add(t)
                    todo.append(t)
                    break
                if self.is_branch(i):
                    t = i.operands[-1].imm
                    leaders.add(t)
                    leaders.add(a + 4)
                    todo.append(t)
                a += 4
        blocks = {}
        for start in leaders:
            a = start
            while True:
                i = self.insn(a)
                m = i.mnemonic
                if m == 'br' and self.jt.get(a):
                    succ = [('case', t) for t in dict.fromkeys(self.jt[a][1])]
                elif m in ('ret', 'udf', 'br') or self.is_unwind(i):
                    succ = []
                elif m == 'b':
                    t = i.operands[0].imm
                    succ = [] if self.is_tail(t, entry, hi) else [('taken', t)]
                elif self.is_branch(i):
                    succ = [('taken', i.operands[-1].imm), ('fall', a + 4)]
                elif a + 4 in leaders:
                    succ = [('fall', a + 4)]
                else:
                    a += 4
                    continue
                blocks[start] = (a + 4, succ)
                break
        return self.split_tails(entry, blocks)

    def jump_table(self, br, lo):
        """A `br` through a table bounded by an earlier `cmp idx, #N`: (idx register, [target for idx 0..N]),
        each target found by running the instructions before the br with idx set."""
        cmpa = None
        for back in range(1, 24):
            a = br - 4 * back
            if a < lo:
                break
            i = self.insn(a)
            if i.mnemonic == 'cmp' and i.operands[1].type == ARM64_OP_IMM:
                cmpa, R, N = a, U.reg(i.reg_name(i.operands[0].reg)), i.operands[1].imm
                break
        if cmpa is None or N > 256:
            return None
        tr = U.reg(self.insn(br).reg_name(self.insn(br).operands[0].reg))
        saved = getattr(self, 'cur_stmts', None)
        self.cur_stmts = []
        out = []
        try:
            for k in range(N + 1):
                st = St()
                st.r['sp'] = U.STACK_TOP
                for a in range(max(lo, cmpa - 64), br, 4):
                    i = self.insn(a)
                    if a == cmpa:
                        st.r[R] = k
                        continue
                    if self.is_branch(i) or i.mnemonic in ('bl', 'blr'):
                        continue
                    U.Interp.exec(self, st, i)
                t = st.r.get(tr)
                if not is_int(t) or not (self.n.text[0] <= t < self.n.text[1]):
                    return None
                out.append(t)
        except Exception:
            return None
        finally:
            self.cur_stmts = saved
        self.jt_cmp[cmpa] = R
        return R, out, cmpa

    PLUMBING = ('lib::L2CValue::', 'lib::L2CTable::')

    def plumbing_only(self, b, end):
        """A block that only builds, compares and drops L2CValues before a conditional branch: the compiler's
        shared comparison tail."""
        last = self.insn(end - 4)
        if not (last.mnemonic.startswith('b.') or last.mnemonic in ('cbz', 'cbnz', 'tbz', 'tbnz')):
            return False
        if (end - b) // 4 > 40:
            return False
        for a in range(b, end - 4, 4):
            i = self.insn(a)
            if i.mnemonic in ('bl', 'blr', 'br', 'b'):
                if i.mnemonic != 'bl':
                    return False
                nm = U.demangle(self.n.plt.get(i.operands[0].imm, '')) if i.operands[0].imm in self.n.plt else ''
                if not nm.startswith(self.PLUMBING) or 'operator[]' in nm:
                    return False
        return True

    def split_tails(self, entry, blocks):
        """Copy each shared comparison tail into its predecessors (ids addr | k << 40), so the comparison is
        lifted with each path's own values instead of variables merged at the join."""
        made = 0
        for _ in range(4):
            order = self.rpo(entry, blocks)
            pos = {b: k for k, b in enumerate(order)}
            preds = {}
            for b in order:
                for _, t in blocks[b][1]:
                    preds.setdefault(t, []).append(b)
            changed = False
            for b in order:
                ps = preds.get(b, [])
                if len(ps) < 2 or b == entry or any(pos[p] >= pos[b] for p in ps):
                    continue
                if not self.plumbing_only(b & MASK40, blocks[b][0]):
                    continue
                for k, p in enumerate(ps[1:], 1):
                    nid = b | ((made + k) << 40)
                    blocks[nid] = blocks[b]
                    end, succ = blocks[p]
                    blocks[p] = (end, [(kind, nid if t == b else t) for kind, t in succ])
                made += len(ps) - 1
                changed = True
                if made > 400:
                    return blocks
            if not changed:
                break
        return blocks

    # -- values -------------------------------------------------------------------------------------

    def set(self, st, name, v):
        if isinstance(v, tuple) and v and v[0] in ('bin', 'sel', 'ld', 'fn', 'neg', 'ptr') and tsize(v) > 10:
            self.nexpr += 1             # a big expression gets a name, printed once
            var = ('var', 'e%d' % self.nexpr)
            self.cur_stmts.append(('set', var, v))
            v = var
        super().set(st, name, v)
        r = U.reg(name)
        if r in ARGREGS:
            st.dirty.add(r)

    def add(self, a, b):
        if is_int(a) and is_int(b):
            return (a + b) & U.M64
        if isinstance(a, tuple) and a[0] == 'ptr' and is_int(b):
            return ('ptr', a[1], U.s64(a[2] + b))
        if isinstance(b, tuple) and b[0] == 'ptr' and is_int(a):
            return ('ptr', b[1], U.s64(b[2] + a))
        if isinstance(a, tuple) and a != UNK and is_int(b):
            return ('ptr', a, U.s64(b)) if b else a
        if isinstance(b, tuple) and b != UNK and is_int(a):
            return ('ptr', b, U.s64(a)) if a else b
        if a == UNK or b == UNK:
            return UNK
        return ('bin', '+', a, b)

    def load(self, st, a, size, fp=False):
        if is_int(a):
            if a in st.l2c and (a not in st.mem or not (isinstance(st.mem[a], tuple) and st.mem[a][0] == 'l2cval')):
                return ('l2cval', st.l2c[a])     # an L2CValue copied as raw words
            if a in st.mem:
                return super().load(st, a, size, fp)
            if self.native and a >= self.n.data and a < len(self.n.mem):
                v = int.from_bytes(self.n.mem[a:a + size], 'little')
                if v == 0 or not (0 <= v < len(self.n.mem)):
                    return ('glob', a)      # a writable global: its run-time value
            if a >= U.STACK_TOP - 0x100000 and a < U.STACK_TOP + 0x1000:
                return ('stk', a)           # an unwritten stack slot
            return super().load(st, a, size, fp)
        if isinstance(a, tuple) and a[0] == 'ptr':
            if a[1] == 'agent':
                if a[2] == 0 and self.vtable is not None:
                    return self.vtable
                return {8: ('lua',), 0x40: ('boma',)}.get(a[2], ('ld', ('self',), a[2]))
            if isinstance(a[1], tuple):
                if a[2] == 0x20 and a[1][0] == 'arg' and a[1][1] in ('fighter', 'weapon', 'item'):
                    return ('boma',)        # BattleObject +0x20: its module accessor
                return ('ld', a[1], a[2])
            return super().load(st, a, size, fp)
        if isinstance(a, tuple) and a != UNK and a[0] not in ('const',):
            return ('ld', a, 0)
        return UNK

    def store(self, st, a, v):
        if is_int(a):
            st.mem[a] = v
            if isinstance(v, tuple) and v[0] == 'l2cval':
                st.l2c[a] = v[1]
            return
        if isinstance(a, tuple) and a != UNK:
            base = ('self',) if a[0] == 'ptr' and a[1] == 'agent' else a[1] if a[0] == 'ptr' else a
            off = a[2] if a[0] == 'ptr' else 0
            if base == ('self',) and self.native is False and off in (8, 0x40):
                return
            self.stmt(st, ('store', ('ld', base, off), v))

    def stmt(self, st, s):
        self.cur_stmts.append(s)

    # -- conditions ---------------------------------------------------------------------------------

    def cond_of(self, f, cc):
        """The condition `cc` on flags f: True, False, or an expression."""
        if f is None:
            return ('?c', cc)
        k = f[0]
        if k == 'cmp':
            _, a, b, width, _ = f
            if is_int(a) and is_int(b):
                return U.eval_cond(cc, a, b, width)
            if cc in ('mi', 'pl'):
                return ('cmp', '<' if cc == 'mi' else '>=', a, b)
            return ('cmp', U.CC_OP.get(cc, cc), a, b)
        if k == 'fcmp':
            _, a, b = f
            if isinstance(a, float) and isinstance(b, float):
                return {'eq': a == b, 'ne': a != b, 'gt': a > b, 'ge': a >= b, 'mi': a < b, 'lt': not a >= b,
                        'ls': a <= b, 'le': not a > b, 'hi': not a <= b, 'pl': not a < b}.get(cc, ('?c', cc))
            return ('cmp', U.FCC_OP.get(cc, cc), a, b)
        if k == 'tst':
            _, a, b = f
            e = a if b == U.M64 or b == 0xffffffff else ('bin', '&', a, b)
            if cc == 'eq':
                return ('not', e)
            if cc == 'ne':
                return e
            return ('?c', cc)
        if k == 'nzcv':
            return nzcv_holds(f[1], cc)
        if k == 'ccmp':
            _, prev, pcc, inner, nz = f
            p = self.cond_of(prev, pcc)
            c = self.cond_of(inner, cc)
            alt = nzcv_holds(nz, cc)
            # flags = p ? inner : nzcv
            if p is True:
                return c
            if p is False:
                return alt
            return or_(and_(p, c), and_(neg(p), alt))
        return ('?c', cc)

    def branch_cond(self, st, i):
        m = i.mnemonic
        if m in ('cbz', 'cbnz', 'tbz', 'tbnz'):
            v = self.get(st, i.reg_name(i.operands[0].reg))
            if m[0] == 't':
                bit = i.operands[1].imm
                if is_int(v):
                    z = not ((v >> bit) & 1)
                    return z if m == 'tbz' else not z
                e = v[1] if isinstance(v, tuple) and v[0] == 'bool' else v if bit == 0 else ('bit', v, bit)
                return neg(e) if m == 'tbz' else e
            if is_int(v):
                return (v == 0) == (m == 'cbz')
            if isinstance(v, tuple) and v[0] in ('boma', 'bobj', 'lua', 'global', 'self'):
                return m == 'cbnz'
            if isinstance(v, tuple) and v[0] == 'ptr' and v[1] == 'agent':
                return m == 'cbnz'
            e = v[1] if isinstance(v, tuple) and v[0] == 'bool' else v
            return neg(e) if m == 'cbz' else e
        return self.cond_of(st.flags, m[2:])

    # -- instructions ------------------------------------------------------------------------------

    def exec(self, st, i):
        m = i.mnemonic
        ops = i.operands
        if i.address in self.jt_cmp:
            self.jt_val[i.address] = self.get(st, self.jt_cmp[i.address])
        self.ninsn += 1
        if self.ninsn > MAXI:
            raise U.Fail('too many instructions')
        try:
            g = lambda k: self.op_val(st, i, ops[k])
            rn = lambda k: i.reg_name(ops[k].reg)
            if m in ('ccmp', 'ccmn', 'fccmp', 'fccmpe'):
                cc = i.op_str.split(',')[-1].strip()
                nz = ops[2].imm
                if m.startswith('f'):
                    inner = ('fcmp', g(0), g(1) if ops[1].type != 4 else ops[1].fp)
                else:
                    a, b = g(0), g(1)
                    if m == 'ccmn':
                        b = (-b) & U.M64 if is_int(b) else ('neg', b)
                    inner = ('cmp', a, b, 32 if rn(0)[0] == 'w' else 64, None)
                st.flags = ('ccmp', st.flags, cc, inner, nz)
                return
            if m in ('csel', 'csinc', 'cset', 'cinc', 'csetm', 'csneg', 'csinv', 'fcsel', 'cneg'):
                cc = i.op_str.split(',')[-1].strip()
                c = self.cond_of(st.flags, cc)
                d = rn(0)
                if m == 'cset':
                    v = (1 if c else 0) if isinstance(c, bool) else c
                elif m == 'csetm':
                    v = (U.M64 if c else 0) if isinstance(c, bool) else ('neg', c)
                elif m == 'cinc':
                    a = g(1)
                    v = (a + 1 if is_int(a) else self.add(a, 1)) if c is True else a if c is False else \
                        ('sel', c, self.add(a, 1), a)
                elif m == 'cneg':
                    a = g(1)
                    v = ('neg', a) if c is True else a if c is False else ('sel', c, ('neg', a), a)
                else:
                    a, b = g(1), g(2)
                    if m == 'csinc':
                        b = self.add(b, 1)
                    elif m == 'csneg':
                        b = ('neg', b)
                    elif m == 'csinv':
                        b = ('bin', '^', b, -1)
                    v = a if c is True else b if c is False else ('sel', c, a, b)
                self.set(st, d, v)
                return
            if m in ('tst', 'ands') and not all(is_int(g(k)) for k in (range(2) if m == 'tst' else range(1, 3))):
                a, b = (g(0), g(1)) if m == 'tst' else (g(1), g(2))
                st.flags = ('tst', a, b)
                if m == 'ands':
                    self.set(st, rn(0), ('bin', '&', a, b))
                return
            if m in ('cmp', 'cmn', 'subs', 'adds') and len(ops) >= 2:
                a, b = (g(0), g(1)) if m in ('cmp', 'cmn') else (g(1), g(2))
                if not (is_int(a) and is_int(b)) and not (isinstance(a, tuple) and a[0] == 'ptr' and is_int(b)):
                    if m in ('cmn', 'adds'):
                        b = (-b) & U.M64 if is_int(b) else ('neg', b)
                    if m in ('subs', 'adds'):
                        self.set(st, rn(0), ('bin', '-', a, b))
                    st.flags = ('cmp', a, b, 32 if i.reg_name(ops[0].reg)[0] == 'w' else 64, None)
                    return
            if m in ('add', 'sub') and len(ops) == 3:
                a, b = g(1), g(2)
                if m == 'sub':
                    if is_int(b):
                        r = self.add(a, -b) if not is_int(a) else (a - b) & U.M64
                    else:
                        r = ('bin', '-', a, b) if a != UNK and b != UNK else UNK
                else:
                    r = self.add(a, b)
                self.set(st, rn(0), r)
                return
            if m in ('mul', 'and', 'orr', 'eor', 'lsl', 'lsr', 'asr', 'udiv', 'sdiv', 'bic') and len(ops) == 3:
                a, b = g(1), g(2)
                if not (is_int(a) and is_int(b)):
                    if m == 'and' and b == 1 and isinstance(a, tuple):
                        r = a
                    elif m in ('and', 'orr') and a == b:
                        r = a
                    elif a == UNK or b == UNK:
                        r = UNK
                    else:
                        r = ('bin', {'mul': '*', 'and': '&', 'orr': '|', 'eor': '^', 'lsl': '<<', 'lsr': '>>',
                                     'asr': '>>', 'udiv': '/', 'sdiv': '/', 'bic': '&~'}[m], a, b)
                    self.set(st, rn(0), r)
                    return
            if m in ('madd', 'msub', 'fmadd', 'fmsub', 'fnmsub', 'fnmadd'):
                a, b, c = g(1), g(2), g(3)
                p = fold_bin('*', a, b)
                r = fold_bin('+' if m in ('madd', 'fmadd') else '-', c, p) if m != 'fnmsub' else fold_bin('-', p, c)
                self.set(st, rn(0), r)
                return
            if m in ('fadd', 'fsub', 'fmul', 'fdiv', 'fmin', 'fmax', 'fminnm', 'fmaxnm') and len(ops) == 3:
                if rn(0)[0] in 'sd':
                    a, b = g(1), g(2)
                    if not (isinstance(a, float) and isinstance(b, float)):
                        op = {'fadd': '+', 'fsub': '-', 'fmul': '*', 'fdiv': '/'}.get(m)
                        r = fold_bin(op, a, b) if op else ('fn', m[1:4], a, b)
                        self.set(st, rn(0), r)
                        return
            if m in ('fneg', 'neg', 'fabs', 'fsqrt', 'mvn', 'frintm', 'frintp', 'frintz', 'frinta', 'frintn') and len(ops) == 2:
                v = g(1)
                if not isinstance(v, (int, float)) or m in ('fabs', 'fsqrt') or m.startswith('frint'):
                    if isinstance(v, float) and m == 'fabs':
                        r = abs(v)
                    elif m in ('fneg', 'neg'):
                        r = ('neg', v) if not isinstance(v, float) else -v
                    elif m == 'mvn':
                        r = ('bin', '^', v, -1)
                    else:
                        r = ('fn', {'fabs': 'abs', 'fsqrt': 'sqrt', 'frintm': 'floor', 'frintp': 'ceil',
                                    'frintz': 'trunc', 'frinta': 'round', 'frintn': 'round'}[m], v)
                    self.set(st, rn(0), r)
                    return
            if m in ('scvtf', 'ucvtf', 'fcvt', 'sxtw', 'uxtw', 'sxtb', 'uxtb', 'sxth', 'uxth') and len(ops) == 2:
                v = g(1)
                if not isinstance(v, (int, float)):
                    self.set(st, rn(0), v)
                    return
                if m == 'fcvt':
                    self.set(st, rn(0), v)
                    return
            if m in ('fcvtzs', 'fcvtzu', 'fcvtms', 'fcvtps', 'fcvtas') and len(ops) == 2:
                v = g(1)
                self.set(st, rn(0), int(v) if isinstance(v, float) else ('fn', 'int', v))
                return
            if m in ('ubfx', 'sbfx', 'ubfiz', 'bfi', 'bfxil', 'sbfiz', 'extr', 'rbit', 'clz', 'rev', 'umulh', 'smulh'):
                self.set(st, rn(0), UNK)
                return
            if m in ('fmov',) and len(ops) == 2 and ops[1].type == ARM64_OP_REG:
                v = g(1)
                if isinstance(v, tuple):
                    self.set(st, rn(0), v)
                    return
            if m in ('mov', 'dup', 'ins') and len(ops) == 2 and ops[1].type == ARM64_OP_REG and \
                    ops[1].vector_index != -1 and ops[0].vector_index == -1:
                v = self.lanes(st.r.get(U.reg(rn(1)), UNK))[ops[1].vector_index]
                self.set(st, rn(0), v)
                return
            if m in ('str', 'stur') and ops[0].type == ARM64_OP_REG and rn(0)[0] == 'q':
                v = st.r.get(U.reg(rn(0)), UNK)
                if isinstance(v, tuple) and v[0] != 'vec' and v != UNK:
                    ea = self.addr_of(st, i, ops[1])
                    for j, lane in enumerate(self.lanes(v)):
                        self.store(st, self.add(ea, 4 * j), lane)
                    return
            if m == 'blr':
                t = self.get(st, rn(0))
                if isinstance(t, tuple) and t[0] == 'ptr' and isinstance(t[1], str) and t[1].startswith('import:') and t[2] == 0:
                    self.import_call(st, t[1][7:], i.address)
                elif is_int(t) and t:
                    self.call(st, t, i.address)
                else:
                    self.vcall(st, t, i.address)
                return
            if m in ('ldr', 'ldur', 'ldrb', 'ldrh', 'ldrsw', 'ldrsb', 'ldrsh', 'ldarb', 'ldar', 'ldurb', 'ldursw', 'ldp',
                     'ldpsw', 'ldurh', 'ldursb', 'ldursh', 'ldaxr', 'ldxr') and ops[0].type == ARM64_OP_REG:
                # a load through a symbolic pointer keeps its size implicit
                return super().exec(st, i)
            return super().exec(st, i)
        except U.Fail:
            raise
        except Exception as e:  # an instruction form we don't model: its result unknown
            if os.environ.get('LIFT_DEBUG'):
                import traceback
                traceback.print_exc()
            self.stmt(st, ('unk', '%s %s: %s' % (m, i.op_str, type(e).__name__), i.address))
            try:
                _, written = i.regs_access()
                for r in written:
                    self.set(st, i.reg_name(r), UNK)
            except Exception:
                pass

    def op_val(self, st, i, op):
        v = super().op_val(st, i, op)
        if op.type == ARM64_OP_REG and isinstance(v, tuple) and v != UNK and op.shift.type and op.shift.value:
            if op.shift.type == 1:
                return ('bin', '*', v, 1 << op.shift.value)
            return ('bin', '>>', v, op.shift.value)
        return v

    def addr_of(self, st, i, op):
        m = op.mem
        if m.index:
            idx = self.get(st, i.reg_name(m.index))
            if isinstance(idx, tuple) and idx != UNK:
                base = self.get(st, i.reg_name(m.base)) if m.base else 0
                if op.shift.type == 1 and op.shift.value:
                    idx = ('bin', '*', idx, 1 << op.shift.value)
                return self.add(self.add(base, idx), m.disp) if m.disp else self.add(base, idx)
        return super().addr_of(st, i, op)

    def lanes(self, v):
        if isinstance(v, tuple) and v[0] == 'vec':
            return v[1]
        if isinstance(v, tuple) and v != UNK:
            return (v, ('lane', v, 1), ('lane', v, 2), ('lane', v, 3))
        return (v, UNK, UNK, UNK)

    # -- calls ------------------------------------------------------------------------------------

    def nret(self, t):
        """How many results a local lua function writes to its output array (x0)."""
        cache = self.nret_cache
        if t in cache:
            return cache[t]
        cache[t] = 1
        sub = Lifter(self.n, self.consts, self.labels, native=False)
        sub.nret_cache = cache
        sub.cache = self.cache
        try:
            blocks = sub.cfg(t)
            order = sub.rpo(t, blocks)
            sub.run_pass(t, blocks, order, {b: k for k, b in enumerate(order)}, {}, sub.init_state(None, ('x1', True)))
            n = 1
            for st in sub.ret_states:
                for j in range(1, 8):
                    if (U.RET_SLOT + 0x10 * j) in st.l2c:
                        n = max(n, j + 1)
            cache[t] = n
        except (U.Fail, RecursionError):
            pass
        return cache[t]

    def new_call(self, st, mod, fn, recv, args, pure, addr, ret_l2c=False, addr_target=None):
        self.seq += 1
        k = self.seq
        self.calls[k] = Call(k, mod, fn, recv, args, pure, addr)
        self.stmt(st, ('call', k))
        x8 = st.r.get('x8')
        x0 = st.r.get('x0')
        self.clobber(st)
        st.r['x0'] = ('ret', k)
        st.r['v0'] = ('ret', k)
        if ret_l2c and is_int(x8) and self.is_stack(x8):
            st.l2c[x8] = ('?', ('ret', k))
        if ret_l2c == 'x0' and is_int(x0) and self.is_stack(x0):
            st.l2c[x0] = ('?', ('ret', k))
            for j in range(1, self.nret(addr_target[0]) if addr_target else 1):   # a lua function's further results
                st.l2c[x0 + 0x10 * j] = ('?', ('mret', ('ret', k), j))
        st.dirty = set()
        return k

    def l2c(self, st, p):
        if isinstance(p, tuple) and p[0] == 'ptr' and isinstance(p[1], tuple) and p[1][0] == 'arg' and p[2] == 0:
            return ('?', p[1])
        if isinstance(p, tuple) and p[0] == 'ptr' and p[1] == 'agent':
            return ('?', ('ld', ('self',), p[2]))
        return super().l2c(st, p)

    @staticmethod
    def is_fake(a):
        return is_int(a) and 0x7e000000 <= a < 0x80000000

    @staticmethod
    def is_stack(a):
        return U.STACK_TOP - 0x100000 <= a <= U.STACK_TOP

    def dirty_args(self, st, first=0, l2c=True):
        """The argument registers written since the last call (x<first>..x7, then v0..v7)."""
        xs = [k for k in range(first, 8) if 'x%d' % k in st.dirty]
        vs = [k for k in range(8) if 'v%d' % k in st.dirty]
        out = []
        for k in range(first, (max(xs) + 1) if xs else first):
            v = self.get(st, 'x%d' % k)
            if l2c and is_int(v) and v in st.l2c:
                v = st.l2c[v]
            elif l2c and isinstance(v, tuple) and v[0] == 'ptr' and isinstance(v[1], tuple) and v[1][0] == 'arg' and v[2] == 0:
                v = v[1]
            if v == ('ptr', 'agent', 0) and not self.native:
                continue
            out.append(v)
        for k in range(0, (max(vs) + 1) if vs else 0):
            out.append(self.get(st, 'v%d' % k))
        return out

    def call(self, st, t, site):
        n = self.n
        if t in n.plt:
            self.import_call(st, n.plt[t], site)
            return
        if self.capture is not None:     # registration capture: helpers run in place
            self.inline(st, t)
            return
        nm = self.addr_name.get(t)
        if nm:
            self.named_call(st, nm, t, site)
            return
        args = self.dirty_args(st, first=0 if self.native else 1)
        selfreg = next((r for r in ('x1', 'x0', 'x2') if self.get(st, r) == ('ptr', 'agent', 0)), None)
        self.wanted.append((t, 'fn', selfreg, is_int(st.r.get('x0')) and self.is_stack(st.r.get('x0'))))
        self.new_call(st, None, 'fn_%x' % t if not self.native else 'sub_%x' % t, None, args, False, site,
                      ret_l2c='x0' if not self.native else False, addr_target=(t,))

    def named_call(self, st, name, t, site):
        base = name.split('(')[0]
        params = U.split_params(name)
        mod, fn = short_call(base)
        if self.native and mod and t in self.modimpl:
            pass
        args = self.typed_args(st, params, 0)
        recv = None
        if args and args[0] in (('boma',), ('arg', 0)) and params and 'ModuleAccessor' in params[0]:
            args = args[1:]
        self.new_call(st, mod, fn, recv, args, bool(PURE.match(fn.split('::')[-1])), site)

    def typed_args(self, st, params, first_x):
        xi, vi, stk = first_x, 0, [0]
        out = []
        sp = st.r.get('sp')

        def stack_arg():   # past x7 / v7: the next 8-byte slot at sp (AAPCS64)
            v = st.mem.get(sp + 8 * stk[0], UNK) if is_int(sp) else UNK
            stk[0] += 1
            return v
        for p in params:
            if p in ('float', 'double'):
                out.append(self.get(st, 'v%d' % vi) if vi < 8 else self.as_float(stack_arg()))
                vi += 1
                continue
            if re.match(r'phx::Vector(\d)f$', p):
                out.append(('vecr', self.lanes(st.r.get('v%d' % vi, UNK))))
                vi += 1
                continue
            v = self.get(st, 'x%d' % xi) if xi < 8 else stack_arg()
            xi += 1
            if p == 'phx::Hash40' or p in ('unsigned long', 'unsigned long long') and is_int(v) and 0xffffffff < v < (1 << 40):
                out.append(('h', v))
            elif p == 'bool':
                out.append(v & 1 if is_int(v) else v)
            elif p.startswith('lib::L2CValue'):
                out.append(self.l2c(st, v) if not (isinstance(v, tuple) and v[0] == 'ptr' and isinstance(v[1], tuple)) else v[1])
            elif p.endswith('const&') and 'Vector' in p:
                k = {'2': 2, '3': 3, '4': 4}.get(re.sub(r'.*Vector(\d).*', r'\1', p), 3)
                out.append(('vecr', tuple(self.as_float(st.mem.get(v + 4 * j, UNK)) if is_int(v) else UNK for j in range(k))))
            elif p in ('int', 'unsigned int') or p.startswith('app::') and not p.endswith(('*', '&')):
                if is_int(v):
                    v &= 0xffffffff
                    v = v - (1 << 32) if v >> 31 and p != 'unsigned int' else v
                out.append(v)
            else:
                out.append(v)
        return out

    def vcall(self, st, t, site):
        """An indirect call: a module method (through a module accessor's module and its vtable), else shown."""
        name = None
        recv = None
        if isinstance(t, tuple) and t[0] == 'ld' and isinstance(t[1], tuple) and t[1][0] == 'ld' and t[1][2] == 0:
            obj = t[1][1]     # the object whose vtable is read
            voff = t[2]
            if isinstance(obj, tuple) and obj[0] == 'ld':
                key = (obj[2], voff)
                if key in self.modtab:
                    name = self.modtab[key]
                    recv = obj[1]
            if name is None and isinstance(obj, tuple) and obj[0] == 'ld' and obj[2] in self.modoff:
                args = self.dirty_args(st, first=1)
                recv = None if obj[1] in (('boma',), ('arg', 0)) else obj[1]
                self.new_call(st, self.modoff[obj[2]], 'v%x' % voff, recv, args, False, site)
                return
            if name is None:
                args = self.dirty_args(st, first=1)
                self.new_call(st, None, '(*%s)' % self.ex(('vt', obj, voff)), None, args, False, site)
                return
        if name is None:
            args = self.dirty_args(st, first=1)
            self.new_call(st, None, '(*%s)' % self.ex(t), None, args, False, site)
            return
        mod, fn, params = name
        args = self.typed_args(st, params[1:], 1)
        if recv in (('arg', 0), ('boma',)) or (isinstance(recv, tuple) and recv in self.boma_like):
            recv = None
        self.new_call(st, mod, fn, recv, args, bool(PURE.match(fn)), site)

    def import_call(self, st, mangled, site):
        name = U.demangle(mangled)
        base = name.split('(')[0]
        x = lambda k: self.get(st, 'x%d' % k)
        if self.capture is not None and 'sv_set_status_func' in base:
            self.capture.append((self.l2c(st, x(1)), self.l2c(st, x(2)), x(3)))
            self.clobber(st)
            return
        if base == 'lib::L2CValue::operator[]':
            recv, key = x(0), x(1)
            p = U.split_params(name)
            if p and p[0] == 'lib::L2CValue const&':
                key = self.l2c(st, key)
            elif p and p[0] == 'phx::Hash40':
                key = ('h', key)
            if recv == ('ptr', 'agent', GLOBAL_TABLE):
                tab = ('G',)
            elif is_int(recv) and recv in st.l2c:
                tab = st.l2c[recv]
            else:
                tab = recv
            self.fake += 0x40
            st.l2c[self.fake] = ('?', ('idx', tab, key))
            self.clobber(st)
            st.r['x0'] = self.fake
            st.dirty = set()
            return
        if base == 'lib::L2CValue::operator=' or (base == 'lib::L2CValue::L2CValue' and self.is_fake(x(0))):
            dst = x(0)
            p = U.split_params(name)
            if p and p[0].startswith('lib::L2CValue'):
                v = self.l2c(st, x(1))
            elif p and p[0] in ('float', 'double'):
                v = ('f', self.get(st, 'v0'))
            elif p and p[0] == 'phx::Hash40':
                v = ('h', x(1))
            elif p and p[0] == 'bool':
                v = ('b', x(1))
            else:
                v = ('i', x(1))
            old = st.l2c.get(dst) if self.is_fake(dst) else None
            if old and old[0] == '?' and isinstance(old[1], tuple) and old[1][0] == 'idx':
                self.stmt(st, ('store', old[1], v))
            elif isinstance(dst, tuple) and dst[0] == 'ptr' and dst[1] == 'agent':
                self.stmt(st, ('store', ('ld', ('self',), dst[2]), v))
            elif is_int(dst):
                st.l2c[dst] = v
            self.clobber(st)
            st.r['x0'] = dst
            st.dirty = set()
            return
        if base == 'lib::L2CValue::L2CValue':
            p = U.split_params(name)
            if p and ('(' in p[0] or p[0] == 'void*') and is_int(x(1)) and self.n.text[0] <= x(1) < self.n.text[1]:
                # a function pointer (sub_shift_status_main's loop, a callback)
                if is_int(x(0)):
                    st.l2c[x(0)] = ('?', ('fnptr', x(1)))
                self.wanted.append((x(1), 'loop', 'x0', False))
                self.clobber(st)
                st.r['x0'] = x(0)
                st.dirty = set()
                return
            if p and p[0].startswith('lib::L2CTable') and is_int(x(0)):
                st.l2c[x(0)] = ('?', x(1))
                self.clobber(st)
                st.r['x0'] = x(0)
                st.dirty = set()
                return
        if base == 'operator new':
            self.seq += 1
            self.clobber(st)
            st.r['x0'] = ('tbl', self.seq)
            st.dirty = set()
            return
        if base in ('lib::L2CTable::L2CTable', 'lib::L2CValue::~L2CValue', 'lib::L2CTable::~L2CTable', 'operator delete',
                    '__cxa_guard_acquire', '__cxa_guard_release'):
            self.clobber(st)
            st.dirty = set()
            if base.startswith('__cxa'):
                st.r['x0'] = 0
            return
        if base in ('lib::L2CValue::as_number', 'lib::L2CValue::as_integer', 'lib::L2CValue::as_bool',
                    'lib::L2CValue::as_hash', 'lib::L2CValue::as_pointer', 'lib::L2CValue::operator bool',
                    'lib::L2CAgent::clear_lua_stack', 'lib::L2CAgent::push_lua_stack', 'lib::L2CAgent::pop_lua_stack',
                    'app::sv_system::battle_object', 'app::sv_system::battle_object_module_accessor',
                    'lib::utility::Variadic::get_format', 'lib::L2CValue::L2CValue') or \
                (base.startswith('lib::L2CValue::operator') and name.endswith('const')):
            if base == 'lib::L2CValue::operator!':     # returns an L2CValue (in x8)
                dst, v = x(8), self.l2c(st, x(0))
                if is_int(dst):
                    vv = self.val_of(v)
                    st.l2c[dst] = ('b', 0 if vv else 1) if isinstance(vv, (int, float)) else ('?', ('not', v))
                self.clobber(st)
                st.dirty = set()
                return
            if base.startswith('lib::L2CValue::operator') and name.endswith('const') and base[23:] in ('==', '<', '<='):
                a, b = self.val_of(self.l2c(st, x(0))), self.val_of(self.l2c(st, x(1)))
                if isinstance(a, (int, float)) and isinstance(b, (int, float)) and not isinstance(a, tuple):
                    r = {'==': a == b, '<': a < b, '<=': a <= b}[base[23:]]
                    self.clobber(st)
                    st.r['x0'] = 1 if r else 0
                    st.dirty = set()
                    return
            if base == 'lib::L2CAgent::pop_lua_stack':
                dst = x(8)
                if is_int(dst):
                    st.l2c[dst] = ('?', self.last_sym) if self.last_sym is not None else ('nil',)
                self.clobber(st)
                st.dirty = set()
                return
            super().import_call(st, mangled, site)
            st.dirty = set()
            return
        self.command(st, mangled, name, site)

    last_sym = None

    def command(self, st, mangled, name, site):
        base = name.split('(')[0]
        params = U.split_params(name)
        if base.startswith('app::sv_') and params == ['lua_State*']:
            mod, fn = short_call(base)
            args = list(st.lua)
            k = self.new_call(st, mod, fn, None, args, bool(PURE.match(fn)), site)
            self.last_sym = ('ret', k)
            return
        mod, fn = short_call(base)
        if base.startswith('app::lua_bind::'):
            first = 1 if params and params[0].startswith('app::') and params[0].endswith('*') else 0
            recv = self.get(st, 'x0') if first else None
            args = self.typed_args(st, params[first:], first)
            if recv in (('boma',),) or recv in self.boma_like:
                recv = None
            k = self.new_call(st, mod, fn, recv, args, bool(PURE.match(fn)), site, ret_l2c=True)
        else:
            # a member function (lua2cpp::L2CFighterCommon::x) has `this` in x0, not in its parameters
            member = base.startswith('lua2cpp::') or base.startswith('lib::L2C') and '::math_' not in base
            args = self.typed_args(st, params, 1 if member else 0)
            if not member and args and params and 'ModuleAccessor' in params[0] and \
                    (args[0] in (('boma',),) or args[0] in self.boma_like):
                args = args[1:]
            k = self.new_call(st, mod, fn, None, args, bool(PURE.match(fn.split('::')[-1])), site, ret_l2c=True)
        self.last_sym = ('ret', k)

    @property
    def boma_like(self):
        return (('?', ('idx', ('G',), 5)), ('idx', ('G',), 5), ('?', ('idx', ('G',), 4)), ('idx', ('G',), 4))

    def inline(self, st, entry, depth=[0]):
        saved = self.capture
        super().inline(st, entry, depth)
        self.capture = saved

    # -- one function -------------------------------------------------------------------------------

    def init_state(self, sig=None, helper=None):
        st = St()
        st.r['sp'] = U.STACK_TOP
        st.r['x29'] = U.STACK_TOP
        if self.native:
            params = U.split_params(sig) if sig else []
            xi = vi = 0
            for p in params:
                if p in ('float', 'double') or re.match(r'phx::Vector\df$', p):
                    st.r['v%d' % vi] = ('arg', 'f%d' % vi)
                    vi += 1
                    continue
                nm = 'boma' if 'ModuleAccessor' in p else 'fighter' if p.startswith('app::Fighter&') else \
                    'weapon' if p.startswith('app::Weapon&') else 'item' if p.startswith('app::Item&') else xi
                st.r['x%d' % xi] = ('boma',) if nm == 'boma' else ('arg', nm)
                xi += 1
            for k in range(xi, 8):
                st.r['x%d' % k] = ('arg', k)
            for k in range(vi, 8):
                st.r['v%d' % k] = ('arg', 'f%d' % k)
            st.r['x8'] = U.RET_SLOT
        else:
            selfreg, outx0 = helper or ('x0', False)
            st.r['x8'] = U.RET_SLOT
            for k in range(0, 8):
                st.r['x%d' % k] = ('ptr', ('arg', k), 0)
            st.r[selfreg or 'x0'] = ('ptr', 'agent', 0)
            if outx0:
                st.r['x0'] = U.RET_SLOT
        return st

    def key_name(self, key):
        kind, k = key
        if kind == 'r':
            return k if k[0] == 'v' else 'r' + k[1:]
        if kind == 'l':
            return 'rv' if k == U.RET_SLOT else 'L%x' % ((U.STACK_TOP - k) & 0xffff)
        return 'M%x' % ((U.STACK_TOP - k) & 0xffff)

    @staticmethod
    def keys(st):
        for r in st.r:
            if r not in ('sp', 'x29', 'x30'):
                yield ('r', r)
        for a in st.l2c:
            if is_int(a) and a < 0x7e000000 or a >= 0x80000000:
                yield ('l', a)
        for a in st.mem:
            yield ('m', a)

    @staticmethod
    def kget(st, key):
        kind, k = key
        return (st.r if kind == 'r' else st.l2c if kind == 'l' else st.mem).get(k, UNK)

    @staticmethod
    def kset(st, key, v):
        kind, k = key
        (st.r if kind == 'r' else st.l2c if kind == 'l' else st.mem)[k] = v

    def join(self, b, ins, forced):
        """Merge the states along forward edges; a key whose values differ becomes a variable, assigned at the
        end of each predecessor."""
        if len(ins) == 1 and not forced:
            return ins[0][1].copy()
        s = ins[0][1].copy()
        allkeys = set()
        for _, o in ins:
            allkeys |= set(self.keys(o))
        for key in allkeys:
            vals = [self.kget(o, key) for _, o in ins]
            if key in forced or any(v != vals[0] for v in vals[1:]):
                var = self.var_of(key)
                for (p, o), v in zip(ins, vals):
                    if v != var and p is not None and v != UNK:
                        self.add_set(p, var, v)
                self.kset(s, key, var)
        for _, o in ins[1:]:
            if s.lua != o.lua:
                s.lua = []
            if s.flags != o.flags:
                s.flags = None
            s.dirty |= o.dirty
        return s

    def var_of(self, key):
        if key[0] == 'l':
            return ('?', ('var', self.key_name(key)))
        return ('var', self.key_name(key))

    def run_pass(self, entry, blocks, order, pos, loopvars, init):
        self.stmts = {b: [] for b in order}
        self.ret_states = []
        self.term = {}
        self.hin = {}
        self.latch = {}
        self.calls = {}
        self.seq = 0
        self.wanted = []
        self.ninsn = 0
        self.nexpr = 0
        self.fake = 0x7e000000
        incoming = {entry: [(None, init)]}
        for b in order:
            end, succ = blocks[b]
            ins = incoming.pop(b, [])
            if not ins:
                continue
            forced = loopvars.get(b, set())
            self.cur_stmts = self.stmts[b]
            cur = self.join(b, ins, forced)
            self.hin[b] = cur.copy()
            self.cur_stmts = self.stmts[b]
            for a in range((b & MASK40), end - 4, 4):
                self.top = a
                self.exec(cur, self.insn(a))
            self.top = end - 4
            last = self.insn(end - 4)
            if not self.is_branch(last) and not self.is_unwind(last):
                self.exec(cur, last)
            m = last.mnemonic
            if m == 'b' and not succ:      # a tail call
                self.call(cur, last.operands[0].imm, last.address)
                self.stmts[b].append(('ret', self.ret_value(cur)))
                self.term[b] = ([], None)
                continue
            if not succ:
                if m == 'ret':
                    self.ret_states.append(cur)
                    self.stmts[b].append(('ret', self.ret_value(cur)))
                elif m == 'br':
                    self.stmts[b].append(('unk', 'br %s (a jump table)' % last.op_str, last.address))
                elif m == 'udf':
                    self.stmts[b].append(('unk', 'trap', last.address))
                self.term[b] = ([], None)
                continue
            if m == 'br' and self.jt.get(last.address):
                R, tl, cmpa = self.jt[last.address]
                v = self.jt_val.get(cmpa, UNK)
                if is_int(v) and v < len(tl):
                    live, cond = [tl[v]], None
                else:
                    live, cond = list(dict.fromkeys(tl)), ('switch', v, tuple(tl))
            elif len(succ) == 1:
                live, cond = [succ[0][1]], None
            else:
                c = self.branch_cond(cur, last)
                t, f = succ[0][1], succ[1][1]
                live, cond = ([t] if c is True else [f] if c is False else [t, f]), (None if isinstance(c, bool) else c)
            self.term[b] = (live, cond)
            for t in live:
                if pos[t] > pos[b]:
                    incoming.setdefault(t, []).append((b, cur.copy()))
                else:
                    self.latch[(b, t)] = cur.copy()
        # loop variables: what a pass round a loop changes
        new = {}
        for (b, h), s in self.latch.items():
            hs = self.hin.get(h)
            if hs is None:
                continue
            for key in set(self.keys(s)) | set(self.keys(hs)):
                v = self.kget(s, key)
                if v != self.kget(hs, key) and key not in loopvars.get(h, set()):
                    new.setdefault(h, set()).add(key)
                if key in loopvars.get(h, set()) and v != self.var_of(key) and v != UNK:
                    self.add_set(b, self.var_of(key), v)
        return new

    def add_set(self, b, var, v):
        lst = self.stmts[b]
        lst[:] = [x for x in lst if not (x[0] == 'set' and x[1] == var)]
        lst.append(('set', var, v))

    def finish(self):
        """After the last pass: a block's branch condition names the variables its end assigns (it is read after
        them), and assignments nothing reads are dropped (liveness over the blocks)."""
        def subst(v, m, d=0):
            if d > 40 or not isinstance(v, tuple):
                return v
            if v in m:
                return m[v]
            return tuple(subst(x, m, d + 1) if isinstance(x, tuple) else x for x in v)
        for b, (live, cond) in list(self.term.items()):
            sets = {x[2]: x[1] for x in self.stmts[b] if x[0] == 'set' and x[1][0] == 'var' and isinstance(x[2], tuple)
                    and x[2][0] in ('bin', 'ptr', 'neg', 'fn', 'sel')}
            if cond is not None and sets:
                self.term[b] = (live, subst(cond, sets))
        uses, defs = {}, {}
        for b in self.term:
            u, d = set(), set()
            for x in self.stmts[b]:
                if x[0] == 'set':
                    u |= self.vars_of([x[2]]) - d
                    d.add(self.var_name(x[1]))
                else:
                    u |= self.vars_of(self.stmt_vals(x)) - d
            cu = self.vars_of([self.term[b][1]])
            uses[b], defs[b], self.cuse = u, d, getattr(self, 'cuse', {})
            self.cuse[b] = cu
        live_in = {b: set() for b in self.term}
        changed = True
        while changed:
            changed = False
            for b in self.term:
                out = set()
                for t in self.term[b][0]:
                    out |= live_in.get(t, set())
                new = uses[b] | ((out | self.cuse[b]) - defs[b])
                if new != live_in[b]:
                    live_in[b] = new
                    changed = True
        for b in self.term:
            out = set(self.cuse[b])
            for t in self.term[b][0]:
                out |= live_in.get(t, set())
            # walking back: a set is live when a later read in the block or the block's exit needs it
            need = set(out)
            keep = []
            for x in reversed(self.stmts[b]):
                if x[0] == 'set':
                    nm = self.var_name(x[1])
                    if nm not in need:
                        continue
                    need.discard(nm)
                    need |= self.vars_of([x[2]])
                else:
                    need |= self.vars_of(self.stmt_vals(x))
                keep.append(x)
            self.stmts[b] = keep[::-1]

    @staticmethod
    def var_name(v):
        return v[1][1] if v[0] == '?' else v[1]

    def stmt_vals(self, x):
        if x[0] == 'call':
            c = self.calls[x[1]]
            return list(c.args) + ([c.recv] if c.recv is not None else [])
        if x[0] == 'store':
            return [x[1], x[2]]
        if x[0] == 'ret':
            return [x[1]]
        return []

    def vars_of(self, vals):
        out = set()

        def rec(v, d=0):
            if d > 60 or not isinstance(v, tuple):
                return
            if v and v[0] == 'var':
                out.add(v[1])
                return
            if v and v[0] == 'ret':
                c = self.calls.get(v[1])
                if c:
                    for a in c.args:
                        rec(a, d + 1)
                return
            for x in v:
                if isinstance(x, tuple):
                    rec(x, d + 1)
        for v in vals:
            rec(v)
        return out

    def ret_value(self, st):
        if self.native:
            v = st.r.get('x0', UNK)
            if 'v0' in st.dirty and 'x0' not in st.dirty:
                return st.r.get('v0', UNK)
            return v if 'x0' in st.dirty or (isinstance(v, tuple) and v[0] == 'ret') else None
        return st.l2c.get(U.RET_SLOT, None)

    def lift(self, entry, sig=None, helper=None):
        """-> list of output lines (the body, without the header)."""
        try:
            blocks = self.cfg(entry)
            order = self.rpo(entry, blocks)
            pos = {b: k for k, b in enumerate(order)}
            loopvars = {}
            for _ in range(4):
                new = self.run_pass(entry, blocks, order, pos, loopvars, self.init_state(sig, helper))
                if not new:
                    break
                for h, ks in new.items():
                    loopvars.setdefault(h, set()).update(ks)
            self.finish()
            tree = Structurer(self, entry, order, pos).run()
            return Printer(self).lines(tree)
        except U.Fail as e:
            return ['?(FAIL %s @%x)' % (e, entry)]
        except RecursionError:
            return ['?(FAIL nesting too deep @%x)' % entry]
        except Exception as e:     # a bug of ours: show it, keep going
            if os.environ.get('LIFT_DEBUG'):
                raise
            return ['?(FAIL %s: %s @%x)' % (type(e).__name__, e, entry)]

    # -- expressions --------------------------------------------------------------------------------

    def hname(self, v):
        if not is_int(v):
            return self.ex(v)
        s = self.labels.get(v)
        return 'h"%s"' % s if s else 'h#%#x' % v

    def cname(self, idx):
        nm = self.consts[idx] if 0 <= idx < len(self.consts) else None
        return short_const(nm) if nm else 'c#%d' % idx

    def ex(self, v, prec=0):
        """A value as text (prec: the binding strength of the context)."""
        if v is None:
            return 'nil'
        if isinstance(v, bool):
            return 'true' if v else 'false'
        if is_int(v):
            sv = U.s64(v)
            if self.is_stack(v) and v > U.STACK_TOP - 0x100000:
                return '&stk_%x' % ((U.STACK_TOP - v) & 0xfffff)
            if v == U.RET_SLOT:
                return '&rv'
            if -0x10000 < sv < 0x10000:
                return str(sv)
            if 0xffffffff < v < (1 << 40) and v in self.labels:
                return self.hname(v)
            if v >= 0x80000000 and v < 0x100000000:
                return str(v - (1 << 32)) if v >> 31 and v > 0xffff0000 else '%#x' % v
            return '%#x' % v
        if isinstance(v, float):
            return U.fmt_float(v).rstrip('0').rstrip('.') if '.' in U.fmt_float(v) and 'e' not in U.fmt_float(v) else U.fmt_float(v)
        if not isinstance(v, tuple) or not v:
            return '?'
        k = v[0]
        if k in ('i', 'f', 'b', 'p') and len(v) == 2:
            x = v[1]
            if k == 'f' and is_int(x):
                return '%d.0' % x if -0x10000 < x < 0x10000 else self.ex(x)
            if k == 'b' and is_int(x):
                return 'true' if x & 1 else 'false'
            return self.ex(x, prec)
        if k == 'h' and len(v) == 2:
            return self.hname(v[1])
        if k == 'nil':
            return 'nil'
        if k == '?' and len(v) == 2:
            return self.ex(v[1], prec)
        if k == 'r' and len(v) == 2:
            return self.ex(v[1], prec)
        if k == 'unk':
            return '?'
        if k == 'const':
            return self.cname(v[1])
        if k == 'ret':
            c = self.calls.get(v[1])
            if c is None:
                return 't%d' % v[1]
            if self.inl.get(v[1]):
                return self.call_text(c)
            return 't%d' % v[1]
        if k == 'excute':
            return 'is_excute'
        if k == 'var':
            return v[1]
        if k == 'bool':
            return self.ex(v[1], prec)
        if k == 'not':
            inner = v[1]
            if isinstance(inner, tuple) and inner[0] == 'cmp' and inner[1] in NEGCMP:
                return self.ex(('cmp', NEGCMP[inner[1]], inner[2], inner[3]), prec)
            return '!' + self.ex(inner, 7)
        if k == 'cmp':
            op, a, b = v[1], v[2], v[3]
            op = {'==': '==', '<': '<', '<=': '<=', '+': '+', '-': '-', '*': '*', '/': '/', '%': '%', '!': '!'}.get(op, op)
            if op in ('==', '!=') and b in (0, ('i', 0), ('b', 0)) and self.boolish(a):
                return self.ex(a, prec) if op == '!=' else '!' + self.ex(a, 7)
            if op in ('==', '!=') and b in (1, ('b', 1)) and self.boolish(a):
                return self.ex(a, prec) if op == '==' else '!' + self.ex(a, 7)
            p = PREC.get(op, 3)
            if b is None:
                return self.paren(op + self.ex(a, 7), p, prec)
            return self.paren('%s%s%s' % (self.ex(a, p), op, self.ex(b, p + 1)), p, prec)
        if k == 'bin':
            op, a, b = v[1], v[2], v[3]
            p = PREC.get(op, 5)
            return self.paren('%s%s%s' % (self.ex(a, p), op, self.ex(b, p + 1)), p, prec)
        if k in ('and', 'or'):
            op = '&&' if k == 'and' else '||'
            p = PREC[op]
            return self.paren(op.join(self.ex(x, p) for x in v[1]), p, prec)
        if k == 'neg':
            return '-' + self.ex(v[1], 7)
        if k == 'sel':
            return self.paren('%s?%s:%s' % (self.ex(v[1], 1), self.ex(v[2], 1), self.ex(v[3], 1)), 0, prec)
        if k == 'fn':
            return '%s(%s)' % (v[1], ','.join(self.ex(x) for x in v[2:]))
        if k == 'mret':
            return '%s.%d' % (self.ex(v[1], 7), v[2])
        if k == 'l2cval':
            return self.ex(v[1], prec)
        if k == 'lane':
            return '%s.%s' % (self.ex(v[1], 7), 'xyzw'[v[2]])
        if k == 'bit':
            return self.paren('%s.bit%d' % (self.ex(v[1], 7), v[2]), 7, prec)
        if k == 'ptr':
            if v[1] == 'agent':
                return 'self' if v[2] == 0 else 'self+%#x' % v[2]
            if isinstance(v[1], tuple):
                if v[1][0] == 'arg' and v[2] == 0:
                    return self.ex(v[1])
                return self.paren('%s+%#x' % (self.ex(v[1], 7), v[2]) if v[2] >= 0 else '%s-%#x' % (self.ex(v[1], 7), -v[2]), 4, prec)
            if v[1] == 'nil':
                return 'nil'
            if v[1].startswith('import:'):
                return U.demangle(v[1][7:]).split('(')[0]
            return '?'
        if k == 'ld':
            base, off = v[1], v[2]
            if base == ('self',):
                return 'self[%#x]' % off
            if is_int(base) and self.native:
                return self.glob_name(base + off)
            return '[%s%s]' % (self.ex(base, 4), '+%#x' % off if off > 0 else '-%#x' % -off if off < 0 else '')
        if k == 'glob':
            return self.glob_name(v[1])
        if k == 'stk':
            return 'stk_%x' % ((U.STACK_TOP - v[1]) & 0xffff)
        if k == 'arg':
            return 'a%s' % v[1] if is_int(v[1]) else str(v[1])
        if k == 'G':
            return 'G'
        if k == 'idx':
            tab, key = v[1], v[2]
            if tab == ('G',):
                kk = key if is_int(key) else key[1] if isinstance(key, tuple) and key[0] == 'i' and is_int(key[1]) else None
                if kk is not None:
                    return 'G.%s' % GNAMES.get(kk, '%#x' % kk)
                return 'G[%s]' % self.ex(key)
            return '%s[%s]' % (self.ex(tab, 7), self.ex(key))
        if k == 'tbl':
            return 'T%d' % v[1]
        if k == 'fnptr':
            return '&' + self.fn_label(v[1])
        if k == 'boma':
            return 'boma'
        if k == 'bobj':
            return 'bobj'
        if k == 'lua':
            return 'lua'
        if k == 'self':
            return 'self'
        if k == 'global':
            dm = U.demangle(v[1])
            mt = re.match(r'lib::Singleton<(?:app::|lib::)?(\w+)>::instance_', dm)
            return mt.group(1) if mt else dm.split('(')[0]
        if k == 'vecr':
            return '(%s)' % ','.join(self.ex(x) for x in v[1] if x != UNK) if any(x != UNK for x in v[1]) else '(?)'
        if k == 'vec':
            return '(%s)' % ','.join(self.ex(x) for x in v[1])
        if k == 'vt':
            return '%s.vt[%#x]' % (self.ex(v[1], 7), v[2])
        if k == '?c':
            return '?cc_%s' % v[1]
        if k == 'agentfield':
            return 'self[%#x]' % v[1]
        return '?'

    def glob_name(self, a):
        nm = self.addr_name.get(a)
        return nm.split('(')[0] if nm else 'g_%x' % a

    def fn_label(self, a):
        return self.fn_labels.get(a, 'fn_%x' % a) if hasattr(self, 'fn_labels') else 'fn_%x' % a

    @staticmethod
    def paren(s, p, prec):
        return '(%s)' % s if p < prec else s

    def boolish(self, a):
        while isinstance(a, tuple) and a and a[0] in ('?', 'r', 'b', 'bool') and len(a) == 2:
            if a[0] == 'b':
                return True
            a = a[1]
        if isinstance(a, tuple) and a and a[0] == 'ret':
            c = self.calls.get(a[1])
            return c is not None and re.match(r'(is_|check_|has_|.*_trigger|.*_on$)', c.fn.split('::')[-1] or '') is not None
        return isinstance(a, tuple) and a and a[0] in ('not', 'and', 'or', 'excute')

    def work_name(self, v, kind):
        """A work id (native code passes plain numbers): its lua_const name, the context fighter's first."""
        names = self.wids.get(v, ())
        tag = '_%s_' % kind
        cand = [n for n in names if tag in n and 'WORK_ID' in n]
        if not cand:
            return None
        ctx = self.ctx_tags

        def score(n):
            if any(t in n for t in ctx):
                return 0
            if re.match(r'(FIGHTER|WEAPON|ITEM)_(INSTANCE|STATUS)_WORK_ID_', n):
                return 1
            return 2
        best = min(cand, key=lambda n: (score(n), len(n)))
        return None if score(best) == 2 else short_const(best)

    def work_arg(self, v, kind):
        if is_int(v):
            return self.work_name(v, kind) or self.ex(v)
        if isinstance(v, tuple) and v[0] == 'bin' and v[1] == '+' and is_int(v[3]):
            nm = self.work_name(v[3], kind)
            if nm:
                return '%s+%s' % (nm, self.ex(v[2], 5))
        if isinstance(v, tuple) and v[0] == 'ptr' and isinstance(v[1], tuple) and is_int(v[2]):
            nm = self.work_name(v[2], kind)
            if nm:
                return '%s+%s' % (nm, self.ex(v[1], 5))
        return self.ex(v)

    def call_text(self, c):
        args = [self.ex(a) for a in c.args]
        if self.native and c.mod == 'Work' and c.args:
            kind = 'INT64' if 'int64' in c.fn else 'INT' if 'int' in c.fn else 'FLOAT' if 'float' in c.fn else \
                'FLAG' if 'flag' in c.fn else None
            if kind:
                args[-1] = self.work_arg(c.args[-1], kind)
        if c.mod:
            nm = '%s.%s' % (c.mod, c.fn)
        else:
            nm = c.fn
        if c.recv is not None:
            nm = '%s:%s' % (self.ex(c.recv, 7), nm)
        return '%s(%s)' % (nm, ','.join(args))


def tsize(v, lim=12):
    n = 0
    todo = [v]
    while todo and n <= lim:
        x = todo.pop()
        n += 1
        if isinstance(x, tuple):
            todo.extend(y for y in x[1:] if isinstance(y, tuple))
    return n


NEGCMP = {'==': '!=', '!=': '==', '<': '>=', '>=': '<', '>': '<=', '<=': '>'}
PREC = {'||': 1, '&&': 2, '==': 3, '!=': 3, '<': 3, '<=': 3, '>': 3, '>=': 3, '|': 4, '^': 4, '&': 4, '&~': 4,
        '+': 5, '-': 5, '<<': 5, '>>': 5, '*': 6, '/': 6, '%': 6}


def nzcv_holds(nz, cc):
    N, Z, C, V = (nz >> 3) & 1, (nz >> 2) & 1, (nz >> 1) & 1, nz & 1
    return {'eq': Z == 1, 'ne': Z == 0, 'cs': C == 1, 'hs': C == 1, 'cc': C == 0, 'lo': C == 0, 'mi': N == 1,
            'pl': N == 0, 'vs': V == 1, 'vc': V == 0, 'hi': C == 1 and Z == 0, 'ls': C == 0 or Z == 1,
            'ge': N == V, 'lt': N != V, 'gt': Z == 0 and N == V, 'le': Z == 1 or N != V}.get(cc, False)


def neg(c):
    if isinstance(c, bool):
        return not c
    if isinstance(c, tuple) and c and c[0] == 'not':
        return c[1]
    if isinstance(c, tuple) and c and c[0] == 'cmp' and c[1] in NEGCMP:
        return ('cmp', NEGCMP[c[1]], c[2], c[3])
    if isinstance(c, tuple) and c and c[0] in ('and', 'or'):
        return ('or' if c[0] == 'and' else 'and', tuple(neg(x) for x in c[1]))
    return ('not', c)


def and_(a, b):
    if a is True:
        return b
    if b is True:
        return a
    if a is False or b is False:
        return False
    return ('and', (a[1] if a[0] == 'and' else (a,)) + (b[1] if b[0] == 'and' else (b,)))


def or_(a, b):
    if a is False:
        return b
    if b is False:
        return a
    if a is True or b is True:
        return True
    return ('or', (a[1] if a[0] == 'or' else (a,)) + (b[1] if b[0] == 'or' else (b,)))


def fold_bin(op, a, b):
    if isinstance(a, float) and isinstance(b, float):
        r = {'+': a + b, '-': a - b, '*': a * b, '/': a / b if b else float('nan')}[op]
        return struct.unpack('<f', struct.pack('<f', r))[0] if abs(r) < 3.4e38 else r
    if a == UNK or b == UNK:
        return UNK
    if op == '*' and (a == 1.0 or a == 1):
        return b
    if op == '*' and (b == 1.0 or b == 1):
        return a
    if op in ('+', '-') and (b == 0.0 or b == 0) and not isinstance(b, bool):
        return a
    return ('bin', op, a, b)


# --- structuring -------------------------------------------------------------------------------------

class Structurer:
    """Blocks -> a tree: ('s', stmt) | ('if', cond, then, else) | ('loop', body) | ('break',) | ('continue',) |
    ('goto', block) | ('label', block)."""

    def __init__(self, lf, entry, order, pos):
        self.lf, self.entry = lf, entry
        # an empty block with one way out is passed through
        empty = {b for b in order if b in lf.term and b != entry and len(lf.term[b][0]) == 1 and
                 not lf.stmts[b]}

        def fwd(t):
            seen = set()
            while t in empty and t not in seen:
                seen.add(t)
                t = lf.term[t][0][0]
            return t
        self.order = [b for b in order if b in lf.term and b not in empty]
        self.pos = pos
        self.succ = {b: [fwd(t) for t in lf.term[b][0]] for b in self.order}
        for b in self.order:
            if len(self.succ[b]) == 2 and self.succ[b][0] == self.succ[b][1]:
                self.succ[b] = self.succ[b][:1]
        self.cond = {b: lf.term[b][1] for b in self.order}
        for b in self.order:
            c = self.cond[b]
            if isinstance(c, tuple) and c and c[0] == 'switch':
                self.cond[b] = ('switch', c[1], tuple(fwd(t) for t in c[2]))
        self.pred = {b: [] for b in self.order}
        for b in self.order:
            for t in self.succ[b]:
                if t in self.pred:
                    self.pred[t].append(b)
        self.dom = self.dominators()
        self.ipdom = self.postdominators()
        self.headers = {}
        for b in self.order:
            for t in self.succ[b]:
                if t in self.pos and self.pos[t] <= self.pos[b] and self.dominates(t, b):
                    self.headers.setdefault(t, []).append(b)
        self.body = {h: self.loop_body(h, ls) for h, ls in self.headers.items()}
        self.follow = {h: self.loop_follow(h) for h in self.headers}
        self.done = set()
        self.labels = set()

    def dominators(self):
        idom = {self.entry: self.entry}
        changed = True
        rpo = self.order
        while changed:
            changed = False
            for b in rpo[1:]:
                ps = [p for p in self.pred[b] if p in idom]
                if not ps:
                    continue
                new = ps[0]
                for p in ps[1:]:
                    new = self.intersect(idom, p, new, self.pos)
                if idom.get(b) != new:
                    idom[b] = new
                    changed = True
        return idom

    @staticmethod
    def intersect(idom, a, b, pos):
        while a != b:
            while pos[a] > pos[b]:
                a = idom[a]
            while pos[b] > pos[a]:
                b = idom[b]
        return a

    def dominates(self, a, b):
        while True:
            if a == b:
                return True
            nb = self.dom.get(b)
            if nb is None or nb == b:
                return False
            b = nb

    def postdominators(self):
        X = 'exit'
        rsucc = {b: (self.succ[b] or [X]) for b in self.order}
        # reverse postorder of the reverse graph, from the exit
        rpred = {X: [b for b in self.order if not self.succ[b]]}
        for b in self.order:
            rpred.setdefault(b, [])
        for b in self.order:
            for t in self.succ[b]:
                rpred.setdefault(t, []).append(b)
        seen, post = set(), []
        stack = [(X, iter(rpred[X]))]
        seen.add(X)
        while stack:
            n, it = stack[-1]
            nx = next(it, None)
            if nx is None:
                post.append(n)
                stack.pop()
            elif nx not in seen:
                seen.add(nx)
                stack.append((nx, iter(rpred.get(nx, []))))
        rorder = list(reversed(post))
        rpos = {b: k for k, b in enumerate(rorder)}
        ipd = {X: X}
        changed = True
        while changed:
            changed = False
            for b in rorder[1:]:
                ps = [s for s in rsucc[b] if s in ipd]
                if not ps:
                    continue
                new = ps[0]
                for p in ps[1:]:
                    new = self.intersect(ipd, p, new, rpos)
                if ipd.get(b) != new:
                    ipd[b] = new
                    changed = True
        return {b: (None if ipd.get(b) in (None, X) else ipd[b]) for b in self.order}

    def loop_body(self, h, latches):
        body = {h}
        todo = [l for l in latches]
        while todo:
            b = todo.pop()
            if b in body:
                continue
            body.add(b)
            todo.extend(p for p in self.pred[b] if p not in body)
        return body

    def loop_follow(self, h):
        body = self.body[h]
        exits = [t for b in body for t in self.succ[b] if t not in body]
        if not exits:
            return None
        latch_exits = [t for l in self.headers[h] for t in self.succ[l] if t not in body]
        if latch_exits:
            return min(latch_exits, key=lambda t: self.pos[t])
        ip = self.ipdom.get(h)
        if ip is not None and ip not in body:
            return ip
        return min(exits, key=lambda t: self.pos[t])

    def run(self):
        out = self.region(self.entry, None, None, None)
        # what only gotos reach
        while True:
            todo = sorted((b for b in self.labels if b not in self.done), key=lambda b: self.pos[b])
            if not todo:
                break
            out.extend(self.region(todo[0], None, None, None))
        return out

    def stmts(self, b):
        return [('s', s) for s in self.lf.stmts[b]]

    def region(self, cur, stop, hdr, fol, first=False):
        out = []
        while cur is not None and cur != stop:
            if hdr is not None and not first:
                if cur == hdr:
                    out.append(('continue',))
                    return out
                if cur == fol:
                    out.append(('break',))
                    return out
                if cur not in self.body[hdr] and cur not in self.done and \
                        not all(p in self.body[hdr] for p in self.pred[cur]):
                    out.append(('goto', cur))      # leaves the loop for code others reach too
                    self.labels.add(cur)
                    return out
            if cur in self.done:
                out.append(('goto', cur))
                self.labels.add(cur)
                return out
            if cur in self.headers and not (first and cur == hdr):
                f = self.follow[cur]
                body = self.region(cur, None, cur, f, first=True)
                out.append(('loop', body))
                if f is None:
                    return out
                cur = f
                continue
            first = False
            self.done.add(cur)
            out.append(('label', cur))
            out.extend(self.stmts(cur))
            live, cond = self.succ[cur], self.cond[cur]
            if not live:
                return out
            if len(live) == 1:
                cur = live[0]
                continue
            if isinstance(cond, tuple) and cond and cond[0] == 'switch':
                join = self.ipdom.get(cur)
                if hdr is not None and join is not None and join not in self.body[hdr]:
                    join = None
                cases = []
                for t in live:
                    vals = [k for k, x in enumerate(cond[2]) if x == t]
                    cases.append((vals, self.region(t, join, hdr, fol)))
                out.append(('switch', cond[1], cases))
                cur = join
                continue
            t, f = live
            join = self.ipdom.get(cur)
            if hdr is not None and join is not None and join not in self.body[hdr]:
                join = None     # each branch ends in break / continue / goto / ret
            a = self.region(t, join, hdr, fol)
            b = self.region(f, join, hdr, fol)
            out.append(('if', cond, a, b))
            cur = join
        return out


# --- printing --------------------------------------------------------------------------------------

def lab(b):
    return 'L%x' % (b & MASK40) + ('_%d' % (b >> 40) if b >> 40 else '')


def is_term(node):
    return node[0] in ('break', 'continue', 'goto') or (node[0] == 's' and node[1][0] == 'ret')


class Printer:
    def __init__(self, lf):
        self.lf = lf

    def lines(self, tree):
        lf = self.lf
        tree = self.simplify(tree)
        # live variables and call references
        lf.inl = {}
        refs = {}
        for node in self.flat(tree):
            for v in self.node_vals(node):
                self.count_rets(v, refs)
        for k, c in lf.calls.items():
            lf.inl[k] = c.pure and refs.get(k, 0) == 1
        self.refs = refs
        out = []
        self.emit(tree, 0, out)
        # labels only where a goto lands
        used = set(re.findall(r'goto (L[0-9a-f_]+)', '\n'.join(out)))
        out = [l for l in out if not (l.strip().endswith(':') and l.strip()[:-1].startswith('L') and l.strip()[:-1] not in used)]
        return self.dedup(out)

    def var_text(self, v):
        return v[1][1] if v[0] == '?' else v[1]

    def walk_nodes(self, tree, sets):
        for node in self.flat(tree):
            if node[0] == 's' and node[1][0] == 'set':
                sets.append((('var', self.var_text(node[1][1])), node[1][2]))

    def flat(self, tree):
        for node in tree:
            yield node
            if node[0] == 'if':
                yield from self.flat(node[2])
                yield from self.flat(node[3])
            elif node[0] == 'loop':
                yield from self.flat(node[1])
            elif node[0] == 'switch':
                for _, body in node[2]:
                    yield from self.flat(body)

    def node_vals(self, node):
        if node[0] in ('if', 'switch'):
            return [node[1]]
        if node[0] == 's':
            s = node[1]
            if s[0] == 'call':
                c = self.lf.calls[s[1]]
                return list(c.args) + ([c.recv] if c.recv is not None else [])
            if s[0] == 'set':
                return [s[2]]
            if s[0] == 'store':
                return [s[1], s[2]]
            if s[0] == 'ret':
                return [s[1]]
        return []

    def vars_in(self, vals):
        out = set()

        def rec(v, d=0):
            if d > 60 or not isinstance(v, tuple):
                return
            if v and v[0] == 'var':
                out.add(v[1])
                return
            if v and v[0] == 'ret':
                c = self.lf.calls.get(v[1])
                if c:
                    for a in c.args:
                        rec(a, d + 1)
                return
            for x in v:
                if isinstance(x, tuple):
                    rec(x, d + 1)
        for v in vals:
            rec(v)
        return out

    def count_rets(self, v, refs, d=0):
        if d > 60 or not isinstance(v, tuple):
            return
        if v and v[0] == 'ret':
            refs[v[1]] = refs.get(v[1], 0) + 1
            if refs[v[1]] == 1:
                c = self.lf.calls.get(v[1])
                if c:
                    for a in c.args:
                        self.count_rets(a, refs, d + 1)
            return
        for x in v:
            if isinstance(x, tuple):
                self.count_rets(x, refs, d + 1)

    # -- tree simplification --------------------------------------------------------------------

    def simplify(self, tree):
        out = []
        for node in tree:
            if node[0] == 'if':
                c, a, b = node[1], self.simplify(node[2]), self.simplify(node[3])
                if not a and not b:
                    continue
                if not a:
                    c, a, b = neg(c), b, []
                if a == b:
                    out.extend(a)
                    continue
                if len(a) == 1 and a[0][0] == 'if' and not a[0][3] and not b:
                    c, a = and_(c, a[0][1]), a[0][2]
                out.append(('if', c, a, b))
                # `if c {..; ret} else {B}` -> `if c {..; ret} B`
                if b and a and is_term(a[-1]):
                    out[-1] = ('if', c, a, [])
                    out.extend(b)
                continue
            if node[0] == 'loop':
                body = self.simplify(node[1])
                out.append(('loop', body))
                continue
            if node[0] == 'switch':
                out.append(('switch', node[1], [(v, self.simplify(b)) for v, b in node[2]]))
                continue
            out.append(node)
        return out

    # -- emitting -------------------------------------------------------------------------------

    def stmt_text(self, s):
        lf = self.lf
        k = s[0]
        if k == 'call':
            c = lf.calls[s[1]]
            if lf.inl.get(c.k):
                return None
            t = lf.call_text(c)
            if self.refs.get(c.k):
                return 't%d = %s' % (c.k, t)
            return t
        if k == 'set':
            name = self.var_text(s[1])
            return '%s = %s' % (name, lf.ex(s[2]))
        if k == 'store':
            return '%s = %s' % (lf.ex(s[1]), lf.ex(s[2]))
        if k == 'ret':
            return 'ret' if s[1] is None else 'ret %s' % lf.ex(s[1])
        if k == 'unk':
            return '?(%s @%x)' % (s[1], s[2])
        return '?(%r)' % (s,)

    def emit(self, tree, ind, out):
        pad = ' ' * ind
        k = 0
        while k < len(tree):
            node = tree[k]
            kind = node[0]
            if kind == 'label':
                out.append('%s%s:' % (pad, lab(node[1])))
            elif kind == 's':
                t = self.stmt_text(node[1])
                if t is not None:
                    out.append(pad + t)
            elif kind == 'if':
                self.emit_if(node, ind, out, '')
            elif kind == 'loop':
                body = node[1]
                if body and body[0][0] == 'label':
                    out.append('%s%s:' % (pad, lab(body[0][1])))
                    body = body[1:]
                # `loop { if c {break} ... }` -> `while !c {`
                lead = [n for n in body if n[0] != 'label']
                if lead and lead[0][0] == 'if' and lead[0][2] == [('break',)] and not lead[0][3]:
                    idx = body.index(lead[0])
                    pre = body[:idx]
                    if not any(n[0] == 's' and self.stmt_text(n[1]) for n in pre):
                        out.append('%swhile %s {' % (pad, self.lf.ex(neg(lead[0][1]))))
                        self.emit(body[idx + 1:], ind + 1, out)
                        out.append(pad + '}')
                        k += 1
                        continue
                tail = [n for n in body if n[0] != 'label']
                if len(tail) >= 2 and tail[-1] == ('break',) and tail[-2][0] == 'if' and tail[-2][2] == [('continue',)] \
                        and not tail[-2][3]:
                    cut = len(body) - 1 - body[::-1].index(tail[-2])
                    out.append(pad + 'do {')
                    self.emit(body[:cut], ind + 1, out)
                    out.append('%s} while %s' % (pad, self.lf.ex(tail[-2][1])))
                    k += 1
                    continue
                out.append(pad + 'loop {')
                self.emit(body, ind + 1, out)
                out.append(pad + '}')
            elif kind == 'switch':
                out.append('%sswitch %s {' % (pad, self.lf.ex(node[1])))
                for vals, body in node[2]:
                    out.append('%s %s:' % (pad, ','.join(str(v) for v in vals)))
                    self.emit(body, ind + 2, out)
                out.append(pad + '}')
            elif kind == 'break':
                out.append(pad + 'break')
            elif kind == 'continue':
                out.append(pad + 'continue')
            elif kind == 'goto':
                out.append('%sgoto %s' % (pad, lab(node[1])))
            k += 1

    def emit_if(self, node, ind, out, prefix):
        pad = ' ' * ind
        _, c, a, b = node
        out.append('%s%sif %s {' % (pad if not prefix else '', prefix, self.lf.ex(c)))
        self.emit(a, ind + 1, out)
        rest = [n for n in b if n[0] != 'label']
        if len(rest) == 1 and rest[0][0] == 'if' and all(n[0] == 'label' or n is rest[0] for n in b):
            sub = []
            self.emit_if(rest[0], ind, sub, pad + '} else ')
            out.extend(sub)
            return
        if b:
            out.append(pad + '} else {')
            self.emit(b, ind + 1, out)
        out.append(pad + '}')

    @staticmethod
    def dedup(lines):
        """A block of 4+ lines (an if/loop body) that repeats an earlier one in the function: `= same as #k`."""
        def body_end(i):
            ind = len(lines[i]) - len(lines[i].lstrip())
            j = i + 1
            while j < len(lines) and (len(lines[j]) - len(lines[j].lstrip()) > ind):
                j += 1
            return j
        seen = {}
        out = []
        i = 0
        tag = 0
        marks = {}
        while i < len(lines):
            line = lines[i]
            if line.rstrip().endswith('{'):
                j = body_end(i)
                if j - i - 1 >= 4:
                    ind = len(line) - len(line.lstrip())
                    key = '\n'.join(l[ind:] for l in lines[i + 1:j])
                    if key in seen:
                        first = seen[key]
                        if first not in marks:
                            tag += 1
                            marks[first] = tag
                        out.append(line)
                        out.append(' ' * (ind + 1) + '= same as #%d' % marks[first])
                        i = j
                        continue
                    seen[key] = len(out)
            out.append(line)
            i += 1
        for at, t in marks.items():
            out[at] = out[at] + ' #%d' % t
        return out


# --- discovery (status mode) -----------------------------------------------------------------------

def agent_vtables(it, entry):
    """[(agent hash, vtable)] of a status-script factory's dispatch."""
    n = it.n
    out = []
    todo = [(entry, {}, None, None)]
    seen = set()
    while todo:
        a, regs, agent, cmpv = todo.pop()
        while (a, agent) not in seen:
            seen.add((a, agent))
            i = it.insn(a)
            m, ops = i.mnemonic, i.operands
            if m in ('mov', 'movz') and ops[1].type == ARM64_OP_IMM:
                regs[U.reg(i.reg_name(ops[0].reg))] = ops[1].imm & U.M64
            elif m == 'movk':
                r = U.reg(i.reg_name(ops[0].reg))
                sh = ops[1].shift.value if ops[1].shift.type else 0
                regs[r] = (regs.get(r, 0) & ~(0xffff << sh)) | (ops[1].imm << sh)
            elif m in ('adrp', 'adr'):
                regs[U.reg(i.reg_name(ops[0].reg))] = ops[1].imm
            elif m == 'add' and ops[2].type == ARM64_OP_IMM and U.reg(i.reg_name(ops[1].reg)) in regs:
                regs[U.reg(i.reg_name(ops[0].reg))] = regs[U.reg(i.reg_name(ops[1].reg))] + ops[2].imm
            elif m == 'cmp':
                cmpv = regs.get(U.reg(i.reg_name(ops[1].reg))) if ops[1].type == ARM64_OP_REG else ops[1].imm
            elif m == 'b.eq':
                todo.append((ops[0].imm, dict(regs), cmpv, cmpv))
            elif m == 'b.ne':
                todo.append((ops[0].imm, dict(regs), agent, cmpv))
                agent = cmpv
            elif m.startswith('b.') or m in ('cbz', 'cbnz', 'tbz', 'tbnz'):
                todo.append((ops[-1].imm, dict(regs), agent, cmpv))
            elif m == 'b':
                if ops[0].imm in n.plt:
                    break
                a = ops[0].imm
                continue
            elif m in ('ret', 'udf'):
                break
            elif m == 'str' and ops[1].mem.disp == 0 and U.reg(i.reg_name(ops[0].reg)) in regs and agent is not None:
                out.append((agent, regs[U.reg(i.reg_name(ops[0].reg))]))
            a += 4
    return sorted(set(out), key=lambda x: x[1])


def vtable_entries(n, vt, limit=1200):
    out = []
    t0, tl = n.text
    for k in range(0, limit):
        a = vt + 8 * k
        if a + 8 > len(n.mem):
            break
        if a in n.imp_at:
            continue
        v = n.u64(a)
        if t0 <= v < t0 + tl and v % 4 == 0:
            out.append(v)
        elif k > 4 and v == 0 and a not in n.imp_at:
            break
    return out


def calls_status_func(it, fn, setf, depth=0, memo={}):
    if fn in memo:
        return memo[fn]
    memo[fn] = False
    try:
        blocks = it.cfg(fn)
    except Exception:
        return False
    r = False
    for b, (end, _) in blocks.items():
        for a in range(b, end, 4):
            i = it.insn(a)
            if i.mnemonic == 'bl':
                t = i.operands[0].imm
                if t in setf or (depth < 2 and t not in it.n.plt and calls_status_func(it, t, setf, depth + 1)):
                    r = True
    memo[fn] = r
    return r


PHASES = {'STATUS_PRE': 'pre', 'STATUS_MAIN': 'main', 'STATUS_END': 'end', 'INIT_STATUS': 'init',
          'EXEC_STATUS': 'exec', 'EXEC_STOP': 'exec_stop', 'EXIT_STATUS': 'exit', 'CALC_PARAM': 'calc_param',
          'FIX_POS_SLOW': 'fix_pos_slow', 'CHECK_ATTACK': 'check_attack', 'CHECK_DAMAGE': 'check_damage',
          'ON_CHANGE_LR': 'on_change_lr', 'LEAVE_STOP': 'leave_stop', 'NOTIFY_EVENT_GIMMICK': 'notify_gimmick',
          'FIX_CAMERA': 'fix_camera', 'MAP_CORRECTION': 'map_correction', 'POST_EXEC_STATUS': 'post_exec'}
PHASE_ORDER = ['pre', 'init', 'main', 'exec', 'exec_stop', 'post_exec', 'end', 'exit']


def status_mode(a, consts, labels):
    n = U.Nro(a.nro)
    fighter = re.sub(r'^lua2cpp_|\.nro$', '', os.path.basename(a.nro))
    CTX['fighter'] = fighter.upper()
    lf = Lifter(n, consts, labels)
    fac = next((ad for nm, (ad, _) in n.defined.items()
                if U.demangle(nm).startswith(('lua2cpp::create_agent_fighter_status_script_',
                                              'lua2cpp::create_agent_item_status_script'))), None)   # (lua2cpp_item: the items' factory)
    if fac is None:
        sys.exit('no status script factory in %s' % a.nro)
    agents = agent_vtables(lf, fac)
    setf = {ad for ad, nm in n.plt.items() if 'sv_set_status_func' in nm}
    # agent names: the fighter and fighter_<article> for every WEAPON_KIND_<FIGHTER>_<ARTICLE>
    cand = {hash40(fighter): fighter}
    for c in consts:   # <fighter>_<article> from WEAPON_KIND_<FIGHTER>_<ARTICLE> and WEAPON_<FIGHTER>_<ARTICLE>_...
        mt = re.match(r'WEAPON_(?:KIND_)?(%s_\w+)$' % fighter.upper(), c)
        if mt:
            tok = mt.group(1).lower().split('_')
            for k in range(2, len(tok) + 1):
                nm = '_'.join(tok[:k])
                cand[hash40(nm)] = nm
    regs = []    # (agent, status name, phase, func)
    vts = sorted(vt for _, vt in agents)
    for agent, vt in agents:
        aname = cand.get(agent, labels.get(agent, '%#x' % agent))
        lf.vtable = vt
        nxt = [v for v in vts if v > vt]
        span = ((nxt[0] - vt) // 8) if nxt else (vts[1] - vts[0]) // 8 if len(vts) > 1 else 64
        for e in vtable_entries(n, vt, span):
            if not calls_status_func(lf, e, setf):
                continue
            lf.capture = []
            try:
                lf.native = False
                lf.run_pass(e, lf.cfg(e), lf.rpo(e, lf.cfg(e)), {b: k for k, b in enumerate(lf.rpo(e, lf.cfg(e)))}, {},
                            lf.init_state())
            except U.Fail as ex:
                print('%s: setup %#x: %s' % (aname, e, ex), file=sys.stderr)
            cap, lf.capture = lf.capture, None
            for stv, cdv, fn in cap:
                sn = lf.ex(stv) if stv[0] != '?' else '?'
                cn = consts[cdv[1][1]] if cdv[0] == 'i' and isinstance(cdv[1], tuple) and cdv[1][0] == 'const' and 0 <= cdv[1][1] < len(consts) else '?'
                sn = re.sub(r'^.*?S_', '', sn)
                ph = PHASES.get(cn.replace('LUA_SCRIPT_STATUS_FUNC_', ''), cn.replace('LUA_SCRIPT_STATUS_FUNC_', '').lower())
                regs.append((aname, sn, ph, fn if is_int(fn) else None, vt))
    if a.only:
        regs = [r for r in regs if a.only in '%s %s %s' % r[:3]]
    # group: per function, its (status, phase) names, in agent / status / phase order
    byfn = {}
    for ag, sn, ph, fn, vt in regs:
        if fn is None:
            continue
        byfn.setdefault((ag, fn), []).append((sn, ph, vt))
    lf.fn_labels = {}
    order = []
    for (ag, fn), names in byfn.items():
        statuses = []
        for sn, ph, vt in names:
            if sn not in statuses:
                statuses.append(sn)
        ph = names[0][1]
        lab = '%s %s %s' % (ag, ','.join(statuses), ph)
        lf.fn_labels[fn] = '%s.%s' % (statuses[0], ph)
        order.append((ag, statuses[0], PHASE_ORDER.index(ph) if ph in PHASE_ORDER else 99, fn, lab, names[0][2]))
    seen_agents = []
    for x in order:
        if x[0] not in seen_agents:
            seen_agents.append(x[0])
    order.sort(key=lambda x: (seen_agents.index(x[0]), x[1], x[2]))
    out = [LEGEND, '# ultimate_lift status: lua2cpp_%s.nro: %d agents, %d registrations, %d functions\n' %
           (fighter, len(agents), len(regs), len(order))]
    bodies = {}
    done = set()
    stats = {'functions': 0, 'unknown': 0, 'failed': 0, 'insns': 0}

    def emit(fn, header, vt, helper=None):
        if fn in done:
            return
        done.add(fn)
        lf.vtable = vt
        body = lf.lift(fn, helper=helper)
        stats['functions'] += 1
        stats['insns'] += lf.fn_insns(fn)
        stats['unknown'] += sum(len(re.findall(r'\?\([^()]*@[0-9a-f]+\)', l)) for l in body)
        stats['failed'] += sum(1 for l in body if l.startswith('?(FAIL'))
        key = '\n'.join(body)
        wanted = list(lf.wanted)
        if key in bodies and len(body) > 1:
            out.append('%s @%x\n = same as %s\n' % (header, fn, bodies[key]))
        else:
            bodies.setdefault(key, header[3:])
            out.append('%s @%x\n%s\n' % (header, fn, '\n'.join(' ' + l for l in body)))
        for t, kind, selfreg, outx0 in wanted:
            if t in done:
                continue
            if kind == 'loop':
                lf.fn_labels.setdefault(t, '%s.loop' % lf.fn_labels.get(fn, 'fn_%x' % fn).split(' ')[0])
                emit(t, '## %s %s' % (header.split()[1], lf.fn_labels[t]), vt)
            else:
                helpers.append((t, header.split()[1], vt, (selfreg, outx0)))

    helpers = []
    for ag, st, _, fn, lab, vt in order:
        emit(fn, '## ' + lab, vt)
    while helpers:
        t, ag, vt, hl = helpers.pop(0)
        emit(t, '## %s fn_%x' % (ag, t), vt, hl)
    stats['raw'] = getattr(lf, 'raw_bytes', 0)
    return ''.join(out), stats


def fn_insns(self, fn):
    """Instructions of a function's reachable blocks, and the bytes of their plain listing
    ("%x: mnemonic operands", callee names added) -- what reading the raw disassembly costs."""
    try:
        n = nb = 0
        for b, (end, _) in self.cfg(fn).items():
            if b >> 40:
                continue
            for a in range(b, end, 4):
                i = self.insn(a)
                n += 1
                nb += len('%x: %s %s\n' % (a, i.mnemonic, i.op_str))
                if i.mnemonic in ('bl', 'b') and i.operands[0].type == ARM64_OP_IMM:
                    t = i.operands[0].imm
                    nm = self.n.plt.get(t) or self.addr_name.get(t)
                    if nm:
                        nb += len(U.demangle(nm).split('(')[0]) + 1
        self.raw_bytes = getattr(self, 'raw_bytes', 0) + nb
        return n
    except U.Fail:
        return 0


Lifter.fn_insns = fn_insns


def nro_mode(a, consts, labels):
    n = U.Nro(a.nro)
    CTX['fighter'] = re.sub(r'^lua2cpp_|\.nro$', '', os.path.basename(a.nro)).upper()
    lf = Lifter(n, consts, labels)
    lf.fn_labels = {}
    todo = []
    for spec in a.funcs:
        if spec.startswith('0x'):
            todo.append((int(spec, 16), 'fn_' + spec[2:], None))
            continue
        for nm, (ad, _) in sorted(n.defined.items(), key=lambda kv: kv[1][0]):
            dm = U.demangle(nm).split('(')[0]
            if fnmatch.fnmatchcase(dm, spec) or fnmatch.fnmatchcase(dm.split('::')[-1], spec):
                todo.append((ad, dm.split('::')[-1], None))
    out = [LEGEND, '# ultimate_lift nro: %s %s\n' % (os.path.basename(a.nro), ' '.join(a.funcs))]
    done = set()
    stats = {'functions': 0, 'unknown': 0, 'failed': 0, 'insns': 0}
    while todo:
        ad, label, helper = todo.pop(0)
        if ad in done:
            continue
        done.add(ad)
        lf.fn_labels.setdefault(ad, label)
        body = lf.lift(ad, helper=helper)
        stats['functions'] += 1
        stats['insns'] += lf.fn_insns(ad)
        stats['unknown'] += sum(len(re.findall(r'\?\([^()]*@[0-9a-f]+\)', l)) for l in body)
        out.append('## %s @%x\n%s\n' % (label, ad, '\n'.join(' ' + l for l in body)))
        for t, kind, selfreg, outx0 in list(lf.wanted):
            if t not in done:
                lf.fn_labels.setdefault(t, '%s.loop' % label if kind == 'loop' else 'fn_%x' % t)
                todo.append((t, lf.fn_labels[t], (selfreg, outx0) if kind == 'fn' else None))
    stats['raw'] = getattr(lf, 'raw_bytes', 0)
    return ''.join(out), stats


# --- native mode ---------------------------------------------------------------------------------------

def module_table(img):
    """(module offset, vtable offset) -> (module short name, method, signature params) from main's lua_bind
    impls: `ldr x0, [x0, #M]; ldr x8, [x0]; ldr xN, [x8, #V]; ... br xN`."""
    tab = {}
    from capstone import CS_ARCH_ARM64, CS_MODE_ARM, Cs
    md = Cs(CS_ARCH_ARM64, CS_MODE_ARM)
    names = [nm for nm in img.defined if 'lua_bind' in nm and nm.endswith(nm) and '__' in nm]
    U.demangle_all(names)
    for nm in names:
        dm = U.demangle(nm)
        base = dm.split('(')[0]
        if not base.startswith('app::lua_bind::') or not base.endswith('_impl'):
            continue
        a, size = img.defined[nm]
        ins = list(md.disasm(bytes(img.mem[a:a + min(size, 64)]), a))
        if len(ins) < 4 or ins[0].mnemonic != 'ldr' or not ins[0].op_str.startswith('x0, [x0, #'):
            continue
        moff = int(ins[0].op_str.split('#')[1].rstrip(']'), 16)
        voff = None
        for i in ins[1:]:
            if i.mnemonic == 'ldr' and ', [x8, #' in i.op_str:
                voff = int(i.op_str.split('#')[1].rstrip(']'), 16)
            if i.mnemonic in ('br', 'blr', 'ret', 'bl', 'b'):
                break
        if voff is None:
            continue
        mod, fn = short_call(base)
        tab.setdefault((moff, voff), (mod, fn, U.split_params(dm)))
    return tab


def native_mode(a, consts, labels):
    img = MainImage(a.main)
    modtab = module_table(img)
    lf = Lifter(img, consts, labels, native=True, modtab=modtab)
    lf.modimpl = set()
    p = os.path.join(a.labels, 'lua_const.rs')
    if os.path.exists(p):
        for line in open(p):
            mt = re.match(r'\s+(\w+): (0x[0-9A-Fa-f]+|-?\d+),', line)
            if mt:
                lf.wids.setdefault(int(mt.group(2), 0), []).append(mt.group(1))
    byname = {}
    for nm, (ad, sz) in img.defined.items():
        byname.setdefault(U.demangle(nm).split('(')[0], []).append((ad, U.demangle(nm)))
    todo = []
    for spec in a.funcs:
        if spec.startswith('0x'):
            ad = int(spec, 16)
            todo.append((ad, lf.addr_name.get(ad, 'sub_%x' % ad), 0))
            continue
        hit = [(ad, dm) for base, lst in byname.items() if fnmatch.fnmatchcase(base, spec) for ad, dm in lst]
        if not hit:
            print('no function matches %s' % spec, file=sys.stderr)
        todo.extend((ad, dm, 0) for ad, dm in sorted(hit))
    out = [LEGEND, '# ultimate_lift native: main (13.0.2) %s\n' % ' '.join(a.funcs)]
    done = set()
    stats = {'functions': 0, 'unknown': 0, 'failed': 0, 'insns': 0}
    lf.fn_labels = {}
    while todo:
        ad, dm, depth = todo.pop(0)
        if ad in done:
            continue
        done.add(ad)
        sig = dm if '(' in dm else None
        mt = re.search(r'Specializer_([A-Za-z]+)', dm) or re.search(r'app::([a-z]+?)(?:object|bomb)?::', dm)
        lf.ctx_tags = ('_%s_' % mt.group(1).upper(),) if mt else ()
        body = lf.lift(ad, sig)
        stats['functions'] += 1
        stats['insns'] += lf.fn_insns(ad)
        stats['unknown'] += sum(len(re.findall(r'\?\([^()]*@[0-9a-f]+\)', l)) for l in body)
        stats['failed'] += sum(1 for l in body if l.startswith('?(FAIL'))
        nm = re.sub(r'^app::', '', dm)
        out.append('## %s @%x\n%s\n' % (nm, ad, '\n'.join(' ' + l for l in body)))
        if depth < a.follow:
            for t, kind, _, _ in lf.wanted:
                if t not in done and t not in lf.addr_name:
                    todo.append((t, 'sub_%x' % t, depth + 1))
    stats['raw'] = getattr(lf, 'raw_bytes', 0)
    return ''.join(out), stats


# --- main ----------------------------------------------------------------------------------------------

def load_labels(d, extra=()):
    lab = U.load_labels(d, extra)
    p = os.path.join(d, 'Hashes')
    if os.path.exists(p):
        for line in open(p, encoding='utf-8', errors='replace'):
            s = line.rstrip('\n')
            if s:
                lab.setdefault(hash40(s), s)
    return lab


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    sub = ap.add_subparsers(dest='mode', required=True)
    s = sub.add_parser('status')
    s.add_argument('nro')
    s.add_argument('--only', help='only registrations whose "agent status phase" contains this')
    q = sub.add_parser('nro')
    q.add_argument('nro')
    q.add_argument('funcs', nargs='+')
    n = sub.add_parser('native')
    n.add_argument('funcs', nargs='+')
    n.add_argument('--follow', type=int, default=0, help='also lift unnamed callees, this many levels down')
    n.add_argument('--main', default=DUMP)
    for p in (s, n, q):
        p.add_argument('-o', '--out')
        p.add_argument('--labels', default=os.path.join(U.cache_root(), 'ultimate/labels'))
        p.add_argument('--stats', action='store_true', help='print size stats to stderr')
    a = ap.parse_args()
    consts = U.load_consts(os.path.join(a.labels, 'const_value_table.csv'))
    labels = load_labels(a.labels)
    text, stats = (status_mode if a.mode == 'status' else nro_mode if a.mode == 'nro' else native_mode)(a, consts, labels)
    if a.out:
        os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
        open(a.out, 'w').write(text)
    else:
        sys.stdout.write(text)
    raw = stats.get('raw', 0)
    print('%d functions, %d instructions, %d unlifted spots, %d failed; %d bytes (~%d tokens) vs %d bytes of plain '
          'disassembly (~%d tokens): %.1fx' % (stats['functions'], stats['insns'], stats['unknown'], stats['failed'],
                                              len(text), len(text) // 4, raw, raw // 4, raw / max(1, len(text))),
          file=sys.stderr)


if __name__ == '__main__':
    main()
