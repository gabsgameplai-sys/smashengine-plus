#!/usr/bin/env python3
"""Recover Smash Ultimate's move scripts (ACMD) from the game's own compiled code.

(The reference implementation: `ultx acmd` (tools/import/ultimate/src/acmd.rs) is its Rust port, byte-identical,
which the game library runs on import. Keep the two in step.)

  ultimate_acmd_extract.py [--names FILE] [--names-from DIR] NRO... -o OUTDIR
  ultimate_acmd_extract.py NRO --script NAME                    (one script to stdout)

In Ultimate the ACMD was written in Lua and compiled to C++ ("lua2cpp") into per-fighter code
modules, prebuilt:/nro/release/lua2cpp_<fighter>.nro, with the shared scripts in
lua2cpp_common.nro. Extract them with `ultx extract-many` (tools/import/ultimate) to any directory,
inside or outside the repo; the modules and anything disassembled from them may be committed in the
repo. Output goes to the gitignored cache/ultimate/acmd/<module>.acmd by default. Needs capstone
(pip install capstone) and c++filt.

How it works (no decompiler, no hand decompilation):
  1. The NRO's dynamic symbols name each agent factory,
     lua2cpp::create_agent_fighter_animcmd_{game,effect,sound,expression}[_share]_<fighter>.
     Walking its dispatch on the agent hash (fox, fox_blaster, ...) collects every
     sv_set_function_hash(wrapper, hash40("game_attackairn")) and the agent object's vtable. The
     wrapper's one local call is the script body; a wrapper without one is the script itself (an
     empty script, or one that only runs a common script through the vtable).
     lua2cpp_common.nro exports its scripts by name (L2CFighterAnimcmdGameCommon::game_CaptureCutCommon).
  2. Each body is run through a small symbolic AArch64 interpreter: concrete stack, symbolic
     agent / lua_State / module accessor, L2CValue objects tracked by address, the lua stack
     (clear_lua_stack / push_lua_stack / pop_lua_stack) modelled. A call to an imported
     app::sv_animcmd::X(lua_State*) consumes the pushed values as its arguments; a call to
     app::lua_bind::XModule__y_impl takes them from the argument registers by its demangled
     signature. Local helpers (the compiled macros, e.g. ATTACK's 36-pointer wrapper) run inline;
     a call to another script body is `callscript`; a virtual call through the agent's vtable is
     resolved from the vtable. Constants are reads of lua2cpp::L2CAgentGeneratedBase::
     const_value_table__[i]; --consts names index i (rubendal's const_value_table, whose 19469 keys
     equal the key table in 13.0.2's lua2cpp_common.nro entry for entry: checked here when the
     module is given).
  3. Blocks are walked in reverse postorder (source order, with rotated loops put right), states
     merging where paths join. A forward branch becomes `jmp_if` / `goto`; a jump back to a block
     makes it a loop: `loop 0` ... `endloop` for an unconditional one, `loop N` ... `endloop` for a
     do-while latch on a counter with a known start (N from the counter), and `jmp_if C T` to the
     top of the body (continue) for a conditional one that isn't the loop's last latch.

Output, one file per module (the input of the C translator, ult_acmd_translate_ext):

  script <category> <name> <hash40> <agent> <address> [unknown=N]
    # notes
    0 frame f:4.0
    1 call macros::is_excute self
    2 jmp_if (not (r 1)) 5                    jump to op 5 when op 1's result is false
    ...
  end

Ops: `frame F`, `wait F`, `call NAME ARG...`, `common NAME` (a lua2cpp_common script run on this
agent), `callscript NAME` (another script of this agent), `jmp_if COND T`, `goto T`, `loop N`,
`endloop`, `unknown TEXT` (what the interpreter could not express; counted). NAME is the dump's
spelling: macros::ATTACK for sv_animcmd::ATTACK, WorkModule::on_flag for
lua_bind::WorkModule__on_flag_impl, effect! for sv_module_access::effect, frame / wait / execute /
wait_loop_clear bare. ARG: self (the agent: first argument of every macro and module call), i:N,
f:X (shortest decimal of the f32), b:0|1, h:0xHASH40, c:CONST_NAME, c#INDEX, nil (None),
(r K) the result of op K, (vec X Y Z), (g Singleton), (not A), (cmp OP A B), ? unknown. A script
agent `<agent>.share` holds an agent's shared scripts (run for other fighters). The category column
is informational.
"""
import argparse
import os
import re
import struct
import subprocess
import sys
import zlib
from collections import Counter

try:
    from capstone import CS_ARCH_ARM64, CS_MODE_ARM, Cs
    from capstone.arm64 import ARM64_OP_IMM, ARM64_OP_MEM, ARM64_OP_REG, ARM64_OP_FP
except ImportError:
    sys.exit("ultimate_acmd_extract: needs capstone (pip install capstone)")


def hash40(s):
    return (len(s) << 32) | zlib.crc32(s.encode())


# --- NRO -----------------------------------------------------------------------------------------

class Nro:
    """A Switch NRO module: segments, dynamic symbols, relocations applied, imports by GOT slot."""

    def __init__(self, path):
        b = open(path, 'rb').read()
        if b[0x10:0x14] != b'NRO0':
            raise ValueError('%s: not an NRO' % path)
        mod0 = struct.unpack_from('<I', b, 4)[0]
        if b[mod0:mod0 + 4] != b'MOD0':
            raise ValueError('%s: no MOD0' % path)
        self.text = struct.unpack_from('<II', b, 0x20)
        dyn = mod0 + struct.unpack_from('<i', b, mod0 + 4)[0]
        d = {}
        while True:
            tag, val = struct.unpack_from('<qQ', b, dyn)
            dyn += 16
            if tag == 0:
                break
            d.setdefault(tag, val)
        strtab, symtab = d[5], d[6]
        nsym = struct.unpack_from('<II', b, d[4])[1] if 4 in d else (strtab - symtab) // 24
        self.syms = []
        for k in range(nsym):
            name, info, other, shndx, value, size = struct.unpack_from('<IBBHQQ', b, symtab + 24 * k)
            e = b.index(b'\0', strtab + name)
            self.syms.append((b[strtab + name:e].decode(), value, size, shndx))
        self.mem = bytearray(b)
        self.imp_at = {}  # GOT slot -> imported symbol name
        for off, sz in ((d.get(7), d.get(8)), (d.get(23), d.get(2))):
            if off is None:
                continue
            for k in range(sz // 24):
                o, info, add = struct.unpack_from('<QQq', b, off + 24 * k)
                typ, si = info & 0xffffffff, info >> 32
                if typ == 1027:  # R_AARCH64_RELATIVE
                    struct.pack_into('<Q', self.mem, o, add)
                elif typ in (257, 1025, 1026):  # ABS64, GLOB_DAT, JUMP_SLOT
                    nm, val, _, shndx = self.syms[si]
                    if shndx:   # defined here, still reached through the GOT
                        struct.pack_into('<Q', self.mem, o, val + add)
                    self.imp_at[o] = nm
        self.defined = {}  # mangled name -> (addr, size)
        for nm, val, size, shndx in self.syms:
            if shndx and val:
                self.defined[nm] = (val, size)
        self.plt = self._plt()

    def _plt(self):
        """PLT stub address -> imported name (adrp x16; ldr x17, [x16, #o]; add; br x17)."""
        m = {}
        t0, tl = self.text
        for a in range(t0, t0 + tl - 16, 4):
            w0 = self.u32(a)
            if (w0 & 0x9f00001f) != 0x90000010 or self.u32(a + 12) != 0xd61f0220:
                continue
            imm = ((w0 >> 29) & 3) | (((w0 >> 5) & 0x7ffff) << 2)
            if imm & (1 << 20):
                imm -= 1 << 21
            slot = (a & ~0xfff) + (imm << 12) + ((self.u32(a + 4) >> 10) & 0xfff) * 8
            if slot in self.imp_at:
                m[a] = self.imp_at[slot]
        return m

    def u32(self, a):
        return struct.unpack_from('<I', self.mem, a)[0]

    def u64(self, a):
        return struct.unpack_from('<Q', self.mem, a)[0]


_demangled = {}


def demangle_all(names):
    todo = sorted({n for n in names if n not in _demangled})
    if todo:
        out = subprocess.run(['c++filt'], input='\n'.join(todo), capture_output=True, text=True).stdout.split('\n')
        _demangled.update(zip(todo, out))


def demangle(n):
    if n not in _demangled:
        demangle_all([n])
    return _demangled[n]


def split_params(sig):
    """'f(a, b<c, d>, e)' -> ['a', 'b<c, d>', 'e'] (the outermost parameter list)."""
    i = sig.find('(')
    if i < 0:
        return []
    depth, cur, out = 0, '', []
    for ch in sig[i + 1:]:
        if ch in '(<':
            depth += 1
        elif ch in ')>':
            if depth == 0:
                break
            depth -= 1
        if ch == ',' and depth == 0:
            out.append(cur.strip())
            cur = ''
        else:
            cur += ch
    if cur.strip():
        out.append(cur.strip())
    return out


# --- values ----------------------------------------------------------------------------------------
# Register and memory values: a Python int (concrete integer or pointer), a float (an FP register),
# or a tuple:
#   ('ptr', base, off)  pointer into a symbolic object: base 'agent', 'ctab' (const table), 'nil'
#   ('lua',) ('boma',)  the agent's lua_State and module accessor
#   ('const', idx)      const_value_table__[idx]
#   ('ret', k)          the result of op k
#   ('bool', v)         operator bool() of an L2CValue holding v
#   ('not', v) ('cmp', op, a, b) ('unk',)
# L2CValue objects (by address): (type, v) with type i f b h, ('nil',), or ('?', v).

UNK = ('unk',)
STACK_TOP = 0x7f0000000
RET_SLOT = 0x6f0000000
M64 = (1 << 64) - 1


def is_int(v):
    return isinstance(v, int)


class State:
    __slots__ = ('r', 'mem', 'l2c', 'lua', 'flags')

    def __init__(self):
        self.r = {}
        self.mem = {}
        self.l2c = {}
        self.lua = []
        self.flags = None

    def copy(self):
        s = State()
        s.r = dict(self.r)
        s.mem = dict(self.mem)
        s.l2c = dict(self.l2c)
        s.lua = list(self.lua)
        s.flags = self.flags
        return s


def excute_of(v):
    """('bool', ('excute', k)) and ('r', ('excute', k)) -> the same with k None, else None."""
    if isinstance(v, tuple) and len(v) == 2 and v[0] in ('bool', 'r') and isinstance(v[1], tuple) and v[1][0] == 'excute':
        return (v[0], ('excute', None))
    return None


def meet(states):
    if len(states) == 1:
        return states[0].copy()
    s = states[0].copy()
    for o in states[1:]:
        for d, od in ((s.r, o.r), (s.mem, o.mem), (s.l2c, o.l2c)):
            for k in list(d):
                if od.get(k, UNK) != d[k]:
                    e = excute_of(d[k])
                    if e is not None and e == excute_of(od.get(k, UNK)):
                        d[k] = e
                    else:
                        del d[k]
        if s.lua != o.lua:
            s.lua = []
        if s.flags != o.flags:
            s.flags = None
    return s


def reg(name):
    """Canonical register: x0/w0 -> x0, s0/d0/q0/v0 -> v0, sp/wsp -> sp, xzr/wzr -> zr."""
    if name in ('sp', 'wsp'):
        return 'sp'
    if name in ('xzr', 'wzr'):
        return 'zr'
    if name == 'fp':
        return 'x29'
    if name == 'lr':
        return 'x30'
    c = name[0]
    if c in 'xw':
        return 'x' + name[1:]
    if c in 'sdqvbh':
        return 'v' + name[1:].split('.')[0]
    return name


class Fail(Exception):
    pass


# --- the interpreter -----------------------------------------------------------------------------

CC_OP = {'eq': '==', 'ne': '!=', 'lt': '<', 'lo': '<', 'cc': '<', 'le': '<=', 'ls': '<=', 'gt': '>', 'hi': '>',
         'ge': '>=', 'hs': '>=', 'cs': '>='}
FCC_OP = {'eq': '==', 'ne': '!=', 'mi': '<', 'lt': '<', 'ls': '<=', 'le': '<=', 'gt': '>', 'hi': '>', 'ge': '>=',
          'pl': '>='}
COND_INV = {'eq': 'ne', 'ne': 'eq', 'lt': 'ge', 'ge': 'lt', 'le': 'gt', 'gt': 'le', 'lo': 'hs', 'hs': 'lo',
            'ls': 'hi', 'hi': 'ls', 'mi': 'pl', 'pl': 'mi', 'cc': 'cs', 'cs': 'cc'}


def s64(v):
    v &= M64
    return v - (1 << 64) if v >> 63 else v


def eval_cond(cc, a, b, width):
    mask = (1 << width) - 1
    ua, ub = a & mask, b & mask
    sa = ua - (1 << width) if ua >> (width - 1) else ua
    sb = ub - (1 << width) if ub >> (width - 1) else ub
    return {'eq': ua == ub, 'ne': ua != ub, 'lt': sa < sb, 'ge': sa >= sb, 'le': sa <= sb, 'gt': sa > sb,
            'lo': ua < ub, 'cc': ua < ub, 'hs': ua >= ub, 'cs': ua >= ub, 'ls': ua <= ub, 'hi': ua > ub,
            'mi': ((ua - ub) & mask) >> (width - 1) == 1, 'pl': ((ua - ub) & mask) >> (width - 1) == 0}[cc]


class Script:
    def __init__(self, name, agent, h, body):
        self.name, self.agent, self.hash, self.body = name, agent, h, body
        self.ops = []        # (addr, seq, text-list)
        self.notes = []
        self.unknown = 0


class Interp:
    def __init__(self, nro, consts):
        self.n = nro
        self.consts = consts
        self.md = Cs(CS_ARCH_ARM64, CS_MODE_ARM)
        self.md.detail = True
        self.cache = {}
        demangle_all(set(nro.plt.values()) | set(nro.imp_at.values()) | set(nro.defined))
        self.local_names = {a: demangle(nm) for nm, (a, _) in nro.defined.items()}
        self.bodies = {}
        self.vtable = None

    def insn(self, a):
        i = self.cache.get(a)
        if i is None:
            try:
                i = next(self.md.disasm(bytes(self.n.mem[a:a + 4]), a))
            except StopIteration:
                raise Fail('undecodable instruction at %x' % a)
            self.cache[a] = i
        return i

    # -- CFG -------------------------------------------------------------------------------------

    def is_unwind(self, i):
        """bl _Unwind_Resume: a landing pad (reached after a call that never returns, such as a
        script that loops forever)."""
        return i.mnemonic == 'bl' and self.n.plt.get(i.operands[0].imm) == '_Unwind_Resume'

    def is_branch(self, i):
        m = i.mnemonic
        return m in ('b', 'ret', 'udf', 'br', 'cbz', 'cbnz', 'tbz', 'tbnz') or m.startswith('b.')

    def cfg(self, entry):
        """Basic blocks reachable from entry without following calls (landing pads, which only
        unwinding reaches, are left out). Returns {start: (end, [(kind, succ)])}, kind 'fall' or
        'taken'; the last instruction of a block is at end - 4."""
        leaders, seen, todo = {entry}, set(), [entry]
        while todo:
            a = todo.pop()
            while a not in seen:
                seen.add(a)
                i = self.insn(a)
                m = i.mnemonic
                if m in ('ret', 'udf', 'br') or self.is_unwind(i):
                    break
                if m == 'b':
                    t = i.operands[0].imm
                    if t in self.n.plt or t in self.local_names:   # tail call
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
                if m in ('ret', 'udf', 'br') or self.is_unwind(i):
                    succ = []
                elif m == 'b':
                    t = i.operands[0].imm
                    succ = [] if (t in self.n.plt or t in self.local_names) else [('taken', t)]
                elif self.is_branch(i):
                    succ = [('taken', i.operands[-1].imm), ('fall', a + 4)]
                elif a + 4 in leaders:
                    succ = [('fall', a + 4)]
                else:
                    a += 4
                    continue
                blocks[start] = (a + 4, succ)
                break
        return blocks

    def rpo(self, entry, blocks):
        """Reverse postorder; successors visited taken-first so that source order is kept."""
        order, seen = [], set()
        stack = [(entry, iter([t for _, t in blocks[entry][1]]))]
        seen.add(entry)
        while stack:
            b, it = stack[-1]
            nxt = next(it, None)
            if nxt is None:
                order.append(b)
                stack.pop()
            elif nxt not in seen:
                seen.add(nxt)
                stack.append((nxt, iter([t for _, t in blocks[nxt][1]])))
        order.reverse()
        return order

    def run_script(self, sc, agent_reg):
        blocks = self.cfg(sc.body)
        order = self.rpo(sc.body, blocks)
        pos = {b: k for k, b in enumerate(order)}
        self.posmap = sc.pos = pos
        self.sc = sc
        self.seq = 0
        st = State()
        st.r['sp'] = STACK_TOP
        st.r['x29'] = STACK_TOP
        st.r['x0'] = RET_SLOT
        st.r['x8'] = RET_SLOT
        st.r[agent_reg] = ('ptr', 'agent', 0)
        incoming = {sc.body: [st]}   # block -> states along forward edges
        self.loops = self.natural_loops(blocks, pos)
        self.markers = {}
        entry_state = {}             # block -> its in-state (for loop trip counts)
        dead_calls = 0
        for k, b in enumerate(order):
            end, succ = blocks[b]
            ins = incoming.pop(b, [])
            if not ins:
                # dead: every edge into it was decided by constants
                dead_calls += sum(1 for a in range(b, end, 4) if self.insn(a).mnemonic == 'bl'
                                  and self.insn(a).operands[0].imm in self.n.plt
                                  and not demangle(self.n.plt[self.insn(a).operands[0].imm]).startswith('lib::'))
                continue
            cur = meet(ins)
            entry_state[b] = cur.copy()
            self.pos = k
            for a in range(b, end - 4, 4):
                self.top = a
                self.exec(cur, self.insn(a))
            self.top = end - 4
            last = self.insn(end - 4)
            if not self.is_branch(last) and not self.is_unwind(last):
                self.exec(cur, last)
            nxt = order[k + 1] if k + 1 < len(order) else None
            self.leave(cur, b, last, succ, pos, nxt, incoming, entry_state)
        if dead_calls and agent_reg == 'x1':   # (a wrapper script repeats its call on the dead path)
            sc.notes.append('%d commands in code that constants rule out' % dead_calls)
        sc.ops.sort(key=lambda o: o[0])

    def unknown(self, what):
        self.emit('unknown', what)
        self.sc.unknown += 1

    def emit(self, *parts):
        self.seq += 1
        self.sc.ops.append(((self.pos, self.top, self.seq), self.seq, list(parts)))
        return self.seq

    def natural_loops(self, blocks, pos):
        """header -> ([latches], set()) for every back edge (a jump to a block not after it)."""
        loops = {}
        for b, (_, succ) in blocks.items():
            for _, t in succ:
                if b in pos and t in pos and pos[t] <= pos[b]:
                    loops.setdefault(t, ([], set()))[0].append(b)
        return loops

    def marker(self, header, count):
        if header not in self.markers:
            op = ((self.posmap[header], -1, 0), -1, ['loop', count])
            self.markers[header] = op
            self.sc.ops.append(op)
        elif count and self.markers[header][2][1] == 0:
            self.markers[header][2][1] = count

    def leave(self, st, b, last, succ, pos, nxt, incoming, entry_state):
        """Block exit: pass states along forward edges, emit jumps and loops."""
        m = last.mnemonic
        if m == 'b' and not succ:   # tail call
            self.call(st, last.operands[0].imm, last.address)
            return
        if not succ:
            return
        cond = None                                # None: plain fall-through
        if m == 'b':
            cond = True
        elif self.is_branch(last):
            cond = self.branch_cond(st, last)      # True, False, or the symbolic "taken" condition
        back = [(k, t) for k, t in succ if pos[t] <= pos[b]]
        if back and isinstance(cond, bool) and len(succ) == 2:
            # a counted latch decided by constants on the first pass: both ways are live
            k, h = back[0]
            n = self.trip_count(st, entry_state.get(h), last, k)
            if n is None:
                self.unknown('backward branch at %x to %x (%s %s): no trip count' % (last.address, h, m, last.op_str))
            else:
                self.marker(h, n)
                self.emit('endloop')
            for kk, t in succ:
                if pos[t] > pos[b]:
                    incoming.setdefault(t, []).append(st.copy())
                    if t != nxt:
                        self.emit('goto', ('@b', t))
            return
        for kind, t in succ:
            c = cond if kind == 'taken' else (None if cond is None else
                                               (not cond) if isinstance(cond, bool) else ('not', cond))
            if c is False:
                continue
            if pos[t] > pos[b]:
                incoming.setdefault(t, []).append(st.copy())
                if t == nxt and kind == 'fall':
                    continue
                if c is None or c is True:
                    self.emit('goto', ('@b', t))
                else:
                    self.emit('jmp_if', c, ('@b', t))
                continue
            # back edge. A loop with several (a tail the compiler duplicated into each path)
            # ends at its last latch; the others `continue` (jump to the top of the body).
            self.marker(t, 0)
            last_latch = max(self.loops[t][0], key=lambda x: pos[x])
            if (c is None or c is True) and b != last_latch:
                self.emit('goto', ('@body', t))
            elif c is None or c is True:
                self.emit('endloop')
            elif b == last_latch:
                # the loop's own test (repeat ... until): leave when c fails, else round again
                other = [x for kk, x in succ if kk != kind]
                if other:
                    self.emit('jmp_if', ('not', c), ('@b', other[0]))
                self.emit('endloop')
            else:
                # a conditional jump back to the top: `continue` when c holds
                self.emit('jmp_if', c, ('@body', t))

    def trip_count(self, st, hs, i, kind):
        """A do-while latch 'cmp r, #N; b.cc header' (or the inverse, falling back to the header):
        the number of passes, from r at the header and at the latch."""
        if hs is None or not st.flags or st.flags[0] != 'cmp' or not i.mnemonic.startswith('b.'):
            return None
        _, a, b, width, regname = st.flags
        if not (is_int(a) and is_int(b)) or regname is None:
            return None
        r0 = self.get(hs, regname)
        if not is_int(r0):
            return None
        step = a - r0      # r at the latch = r at the header + one pass's step
        if step == 0:
            return None
        cc = i.mnemonic[2:]
        v, n = a, 1
        while eval_cond(cc, v, b, width) == (kind == 'taken'):
            n += 1
            v += step
            if n > 100000:
                return None
        return n

    # -- values ------------------------------------------------------------------------------------

    def get(self, st, name):
        r = reg(name)
        if r == 'zr':
            return 0
        v = st.r.get(r, UNK)
        if is_int(v) and name[0] == 'w':
            return v & 0xffffffff
        if name[0] in 'sd' and isinstance(v, tuple) and v[0] == 'vec':
            return v[1][0]
        return v

    def set(self, st, name, v):
        r = reg(name)
        if r == 'zr':
            return
        if is_int(v):
            v &= 0xffffffff if name[0] == 'w' else M64
        st.r[r] = v

    def op_val(self, st, i, op):
        if op.type == ARM64_OP_REG:
            v = self.get(st, i.reg_name(op.reg))
            if is_int(v) and op.shift.type and op.shift.value:
                sh = op.shift.type
                v = (v << op.shift.value) & M64 if sh == 1 else v >> op.shift.value if sh == 2 else UNK
            return v
        if op.type == ARM64_OP_IMM:
            v = op.imm
            if op.shift.type == 1 and op.shift.value:
                v <<= op.shift.value
            return v & M64
        if op.type == ARM64_OP_FP:
            return op.fp
        return UNK

    def addr_of(self, st, i, op):
        m = op.mem
        base = self.get(st, i.reg_name(m.base)) if m.base else 0
        if m.index:
            idx = self.get(st, i.reg_name(m.index))
            if not is_int(idx):
                return UNK
            if op.shift.type == 1 and op.shift.value:
                idx <<= op.shift.value
            off = idx + m.disp
        else:
            off = m.disp
        return self.add(base, off)

    def add(self, a, b):
        if is_int(a) and is_int(b):
            return (a + b) & M64
        if is_int(b) and isinstance(a, tuple) and a[0] == 'ptr':
            return ('ptr', a[1], s64(a[2] + b))
        if is_int(a) and isinstance(b, tuple) and b[0] == 'ptr':
            return ('ptr', b[1], s64(b[2] + a))
        return UNK

    def load(self, st, a, size, fp=False):
        if is_int(a):
            if a in st.mem:
                v = st.mem[a]
                if is_int(v) and size < 8:
                    v &= (1 << (8 * size)) - 1
                return v
            if 0 <= a < len(self.n.mem) - 8:
                if a in self.n.imp_at:
                    nm = self.n.imp_at[a]
                    if 'const_value_table' in nm:
                        return ('ptr', 'ctab', 0)
                    if nm == '_ZN3lib8L2CValue3NILE':
                        return ('ptr', 'nil', 0)
                    return ('ptr', 'import:' + nm, 0)
                if fp:
                    return struct.unpack_from('<f' if size == 4 else '<d', self.n.mem, a)[0]
                return int.from_bytes(self.n.mem[a:a + size], 'little')
            return UNK
        if isinstance(a, tuple) and a[0] == 'ptr':
            if a[1] == 'agent':
                if a[2] == 0 and self.vtable is not None:
                    return self.vtable
                return {8: ('lua',), 0x40: ('boma',)}.get(a[2], ('agentfield', a[2]))
            if a[1] == 'ctab':
                return ('const', a[2] // 4)
            if a[1].startswith('import:') and a[2] == 0:
                return ('global', a[1][7:])
        return UNK

    def store(self, st, a, v):
        if is_int(a):
            st.mem[a] = v

    def branch_cond(self, st, i):
        m = i.mnemonic
        if m in ('cbz', 'cbnz', 'tbz', 'tbnz'):
            v = self.get(st, i.reg_name(i.operands[0].reg))
            if m[0] == 't':
                bit = i.operands[1].imm
                if is_int(v):
                    z = not ((v >> bit) & 1)
                    return z if m == 'tbz' else not z
                if bit == 0 and isinstance(v, tuple) and v[0] == 'bool':
                    return ('not', v[1]) if m == 'tbz' else v[1]
                return ('?', '%s %s' % (m, i.op_str))
            if is_int(v):
                return (v == 0) == (m == 'cbz')
            if isinstance(v, tuple) and v[0] in ('boma', 'bobj', 'lua', 'ptr', 'global'):
                return m == 'cbnz'   # the agent's own objects are never null
            if isinstance(v, tuple) and v[0] == 'bool':
                return ('not', v[1]) if m == 'cbz' else v[1]
            return ('?', '%s %s' % (m, i.op_str))
        cc = m[2:]
        f = st.flags
        if f is None:
            return ('?', '%s (no flags)' % m)
        if f[0] == 'cmp':
            _, a, b, width, _ = f
            if is_int(a) and is_int(b):
                return eval_cond(cc, a, b, width)
            return ('cmp', CC_OP.get(cc, cc), a, b)
        if f[0] == 'fcmp':
            _, a, b = f
            if isinstance(a, float) and isinstance(b, float):
                return {'eq': a == b, 'ne': a != b, 'gt': a > b, 'ge': a >= b, 'mi': a < b, 'lt': not a >= b,
                        'ls': a <= b, 'le': not a > b, 'hi': not a <= b, 'pl': not a < b}.get(cc, ('?', m))
            return ('cmp', FCC_OP.get(cc, cc), a, b)
        return ('?', '%s %s' % (m, f[0]))

    def exec(self, st, i):
        m = i.mnemonic
        ops = i.operands
        g = lambda k: self.op_val(st, i, ops[k])
        rn = lambda k: i.reg_name(ops[k].reg)
        if m == 'bl':
            self.call(st, ops[0].imm, i.address)
            return
        if m == 'blr':
            t = self.get(st, rn(0))
            if isinstance(t, tuple) and t[0] == 'ptr' and t[1].startswith('import:') and t[2] == 0:
                self.import_call(st, t[1][7:], i.address)
            elif is_int(t) and t:
                self.call(st, t, i.address)
            else:
                self.sc.unknown += 1
                self.emit('unknown', 'indirect call at %x' % i.address)
                self.clobber(st)
            return
        if m in ('mov', 'ins') and len(ops) == 2 and ops[0].vector_index != -1:
            # insert a lane: mov v1.s[2], v0.s[0] / mov v1.s[1], w8
            d = reg(rn(0))
            lanes = list(self.lanes(st.r.get(d, UNK)))
            if ops[1].type == ARM64_OP_REG and ops[1].vector_index != -1:
                v = self.lanes(st.r.get(reg(rn(1)), UNK))[ops[1].vector_index]
            else:
                v = self.as_float(g(1))
            if ops[0].vector_index < 4:
                lanes[ops[0].vector_index] = v
            st.r[d] = ('vec', tuple(lanes))
            return
        if m == 'movi':
            v = g(1)
            st.r[reg(rn(0))] = ('vec', (0.0,) * 4) if v == 0 else UNK
            return
        if m in ('mov', 'movz', 'fmov', 'orr') and len(ops) == 2:
            v = g(1)
            d = rn(0)
            if m == 'fmov' and is_int(v) and d[0] in 'sd' and ops[1].type == ARM64_OP_REG:
                v = struct.unpack('<f', struct.pack('<I', v & 0xffffffff))[0] if d[0] == 's' else \
                    struct.unpack('<d', struct.pack('<Q', v))[0]
            elif m == 'fmov' and isinstance(v, float) and d[0] in 'wx':
                v = struct.unpack('<I', struct.pack('<f', v))[0] if d[0] == 'w' else struct.unpack('<Q', struct.pack('<d', v))[0]
            elif ops[1].type == ARM64_OP_IMM and d[0] in 'sd':
                v = float(v)
            self.set(st, d, v)
            return
        if m == 'movk':
            d = rn(0)
            old = self.get(st, d)
            sh = ops[1].shift.value if ops[1].shift.type else 0
            self.set(st, d, (old & ~(0xffff << sh)) | (ops[1].imm << sh) if is_int(old) else UNK)
            return
        if m == 'movn':
            self.set(st, rn(0), ~g(1))
            return
        if m in ('adrp', 'adr'):
            self.set(st, rn(0), ops[1].imm)
            return
        if m in ('add', 'sub', 'adds', 'subs', 'cmp', 'cmn'):
            if m in ('cmp', 'cmn'):
                a, b, d = g(0), g(1), None
            else:
                a, b, d = g(1), g(2), rn(0)
            neg = m.startswith('sub') or m == 'cmp'
            if neg:
                r = (a - b) & M64 if is_int(a) and is_int(b) else self.add(a, -b if is_int(b) else UNK) if is_int(b) else UNK
            else:
                r = self.add(a, b)
            if d:
                self.set(st, d, r)
            if m in ('adds', 'subs', 'cmp', 'cmn'):
                width = 32 if i.reg_name(ops[0].reg)[0] == 'w' else 64
                first = ops[0] if m in ('cmp', 'cmn') else ops[1]
                regname = i.reg_name(first.reg) if first.type == ARM64_OP_REG else None
                bb = b if neg else ((-b) & M64 if is_int(b) else UNK)
                st.flags = ('cmp', a, bb, width, regname)
            return
        if m in ('and', 'ands', 'orr', 'eor', 'tst', 'lsl', 'lsr', 'asr', 'mul', 'udiv', 'sdiv', 'bic', 'orn'):
            if m == 'tst':
                a, b, d = g(0), g(1), None
            else:
                a, b, d = g(1), g(2), rn(0)
            r = UNK
            if m in ('and', 'ands') and b == 1 and isinstance(a, tuple):
                r = a      # bool normalisation of a call result
            if is_int(a) and is_int(b):
                r = {'and': a & b, 'ands': a & b, 'tst': a & b, 'orr': a | b, 'eor': a ^ b, 'lsl': a << (b & 63),
                     'lsr': a >> (b & 63), 'asr': s64(a) >> (b & 63), 'mul': a * b, 'bic': a & ~b,
                     'orn': a | ~b}.get(m, UNK)
            if d:
                self.set(st, d, r)
            if m in ('ands', 'tst'):
                width = 32 if i.reg_name(ops[0].reg)[0] == 'w' else 64
                st.flags = ('cmp', r, 0, width, None) if is_int(r) else ('tst',)
            return
        if m in ('sxtw', 'uxtw', 'sxtb', 'uxtb', 'sxth', 'uxth'):
            v = g(1)
            if is_int(v):
                bits = {'w': 32, 'b': 8, 'h': 16}[m[-1]]
                v &= (1 << bits) - 1
                if m[0] == 's' and v >> (bits - 1):
                    v -= 1 << bits
            self.set(st, rn(0), v)
            return
        if m in ('scvtf', 'ucvtf'):
            v = g(1)
            self.set(st, rn(0), float(s64(v) if m[0] == 's' and rn(1)[0] == 'x' else (v - (1 << 32) if m[0] == 's' and v >> 31 else v)) if is_int(v) else v)
            return
        if m in ('fcvtzs', 'fcvtzu'):
            v = g(1)
            self.set(st, rn(0), int(v) if isinstance(v, float) else UNK)
            return
        if m in ('fadd', 'fsub', 'fmul', 'fdiv') and len(ops) == 3:
            a, b = g(1), g(2)
            r = UNK
            if isinstance(a, float) and isinstance(b, float):
                r = {'fadd': a + b, 'fsub': a - b, 'fmul': a * b, 'fdiv': a / b if b else UNK}[m]
                if isinstance(r, float) and rn(0)[0] == 's':
                    r = struct.unpack('<f', struct.pack('<f', r))[0]
            self.set(st, rn(0), r)
            return
        if m == 'fneg':
            v = g(1)
            self.set(st, rn(0), -v if isinstance(v, float) else UNK)
            return
        if m in ('fcmp', 'fcmpe'):
            st.flags = ('fcmp', g(0), g(1) if ops[1].type != ARM64_OP_FP else ops[1].fp)
            return
        if m in ('csel', 'csinc', 'cset', 'cinc', 'csetm', 'csneg', 'csinv', 'fcsel'):
            # condition from flags when concrete
            cc = i.op_str.split(',')[-1].strip()
            f = st.flags
            c = None
            if f and f[0] == 'cmp' and is_int(f[1]) and is_int(f[2]) and cc in COND_INV:
                c = eval_cond(cc, f[1], f[2], f[3])
            d = rn(0)
            if c is None:
                self.set(st, d, UNK)
            elif m == 'cset':
                self.set(st, d, 1 if c else 0)
            elif m == 'csetm':
                self.set(st, d, M64 if c else 0)
            elif m == 'cinc':
                v = g(1)
                self.set(st, d, v + 1 if (c and is_int(v)) else v)
            else:
                a, b = g(1), g(2)
                if c:
                    self.set(st, d, a)
                elif m in ('csel', 'fcsel'):
                    self.set(st, d, b)
                elif m == 'csinc':
                    self.set(st, d, b + 1 if is_int(b) else UNK)
                else:
                    self.set(st, d, UNK)
            return
        if m in ('ldr', 'ldur', 'ldrb', 'ldrh', 'ldrsw', 'ldrsb', 'ldrsh', 'ldarb', 'ldar', 'ldurb', 'ldursw', 'ldp', 'ldpsw'):
            mem_op = ops[-1] if ops[-1].type == ARM64_OP_MEM else ops[-2]
            post = ops[-1].type == ARM64_OP_IMM
            ea = self.addr_of(st, i, mem_op)
            dests = [rn(0)] + ([rn(1)] if m.startswith('ldp') else [])
            base = i.reg_name(mem_op.mem.base)
            addr = self.get(st, base) if post else ea
            for k, d in enumerate(dests):
                size = 1 if m.endswith('b') else 2 if m.endswith('h') else 4 if (d[0] in 'ws' or m in ('ldrsw', 'ldursw', 'ldpsw')) else 16 if d[0] == 'q' else 8
                a2 = self.add(addr, k * (4 if d[0] in 'ws' else 16 if d[0] == 'q' else 8)) if k else addr
                if d[0] == 'q':
                    v = ('vec', tuple(self.load(st, self.add(a2, 4 * j), 4, fp=True) for j in range(4)))
                else:
                    v = self.load(st, a2, size, fp=d[0] in 'sdq')
                if m in ('ldrsw', 'ldursw') and is_int(v) and v >> 31:
                    v -= 1 << 32
                self.set(st, d, v)
            if i.writeback:
                self.set(st, base, self.add(self.get(st, base), ops[-1].imm) if post else ea)
            return
        if m in ('str', 'stur', 'strb', 'strh', 'stp', 'sturb', 'stlr', 'stlrb'):
            mem_op = ops[-1] if ops[-1].type == ARM64_OP_MEM else ops[-2]
            post = ops[-1].type == ARM64_OP_IMM
            ea = self.addr_of(st, i, mem_op)
            base = i.reg_name(mem_op.mem.base)
            addr = self.get(st, base) if post else ea
            srcs = [ops[0]] + ([ops[1]] if m == 'stp' else [])
            for k, o in enumerate(srcs):
                nm = i.reg_name(o.reg)
                step = 4 if nm[0] in 'ws' else 16 if nm[0] == 'q' else 8
                a2 = self.add(addr, k * step) if k else addr
                v = self.get(st, nm)
                if nm[0] == 'q' and isinstance(v, tuple) and v[0] == 'vec':
                    for j, lane in enumerate(v[1]):
                        self.store(st, self.add(a2, 4 * j), lane)
                else:
                    self.store(st, a2, v)
            if i.writeback:
                self.set(st, base, self.add(self.get(st, base), ops[-1].imm) if post else ea)
            return
        if m in ('nop', 'prfm', 'hint', 'dmb'):
            return
        # anything else: its written registers become unknown
        try:
            _, written = i.regs_access()
            for r in written:
                self.set(st, i.reg_name(r), UNK)
        except Exception:
            pass

    # -- calls -------------------------------------------------------------------------------------

    def l2c(self, st, p):
        if isinstance(p, tuple) and p[0] == 'ptr' and p[1] == 'nil':
            return ('nil',)
        if is_int(p):
            return st.l2c.get(p, ('?', UNK))
        return ('?', UNK)

    def val_of(self, lv):
        """An L2CValue's content as a register value."""
        if lv[0] == 'nil':
            return 0
        return lv[1]

    def call(self, st, t, site):
        n = self.n
        if t in n.plt:
            self.import_call(st, n.plt[t], site)
        elif t in self.bodies:
            # another script body of this module (game_attack100 runs game_attack100sub)
            k = self.emit('callscript', self.bodies[t])
            self.clobber(st)
            st.r['x0'] = ('ret', k)
        else:
            self.inline(st, t)
        # caller-saved registers are clobbered (results set by the handlers are kept)

    def inline(self, st, entry, depth=[0]):
        """Execute a local helper (compiled macro) in place. It must be straight-line or decide its
        branches from concrete values."""
        if depth[0] > 8:
            raise Fail('helper nesting too deep at %x' % entry)
        depth[0] += 1
        try:
            saved = {r: st.r.get(r, UNK) for r in ['x%d' % k for k in range(19, 31)] + ['sp'] + ['v%d' % k for k in range(8, 16)]}
            st.r['x30'] = 0xdead0000
            a = entry
            for _ in range(200000):
                i = self.insn(a)
                m = i.mnemonic
                if m == 'ret':
                    break
                if m == 'b':
                    t = i.operands[0].imm
                    if t in self.n.plt or t in self.local_names:
                        self.call(st, t, a)
                        break
                    a = t
                    continue
                if m.startswith('b.') or m in ('cbz', 'cbnz', 'tbz', 'tbnz'):
                    c = self.branch_cond(st, i)
                    if c is True:
                        a = i.operands[-1].imm
                        continue
                    if c is False:
                        a += 4
                        continue
                    raise Fail('helper %x branches on an unknown value at %x' % (entry, a))
                if m in ('udf', 'br', 'blr'):
                    raise Fail('helper %x: %s at %x' % (entry, m, a))
                self.exec(st, i)
                a += 4
            else:
                raise Fail('helper %x does not return' % entry)
            for r, v in saved.items():
                st.r[r] = v
        finally:
            depth[0] -= 1

    def clobber(self, st):
        for k in list(range(0, 19)):
            st.r.pop('x%d' % k, None)
        for k in list(range(0, 8)) + list(range(16, 32)):
            st.r.pop('v%d' % k, None)

    def import_call(self, st, mangled, site):
        name = demangle(mangled)
        x = lambda k: self.get(st, 'x%d' % k)
        base = name.split('(')[0]
        # L2CValue plumbing
        if base == 'lib::L2CValue::L2CValue':
            params = split_params(name)
            dst = x(0)
            p = params[0] if params else ''
            if p == 'int' or p == 'unsigned int':
                v = x(1)
                if is_int(v):
                    v &= 0xffffffff
                    v = v - (1 << 32) if v >> 31 else v
                lv = ('i', v)
            elif p in ('long', 'unsigned long', 'long long', 'unsigned long long'):
                lv = ('i', s64(x(1)) if is_int(x(1)) else x(1))
            elif p == 'float':
                lv = ('f', self.get(st, 's0'))
            elif p == 'double':
                lv = ('f', self.get(st, 'd0'))
            elif p == 'bool':
                v = x(1)
                lv = ('b', v & 1 if is_int(v) else v)
            elif p == 'phx::Hash40':
                lv = ('h', x(1))
            elif p == 'lib::L2CValue const&':
                lv = self.l2c(st, x(1))
            elif p.endswith('*'):   # L2CValue(void*): a pointer (the module accessor, an object)
                lv = ('p', x(1))
            elif p == '':
                lv = ('nil',)
            else:
                lv = ('?', ('ctor', p))
            if is_int(dst):
                st.l2c[dst] = lv
            self.clobber(st)
            st.r['x0'] = dst
            return
        if base == 'lib::L2CValue::~L2CValue':
            self.clobber(st)
            return
        if base == 'lib::L2CValue::operator=':
            dst = x(0)
            if is_int(dst):
                st.l2c[dst] = self.l2c(st, x(1))
            self.clobber(st)
            st.r['x0'] = dst
            return
        if base in ('lib::L2CValue::as_number', 'lib::L2CValue::as_integer', 'lib::L2CValue::as_bool',
                    'lib::L2CValue::as_hash', 'lib::L2CValue::as_pointer'):
            lv = self.l2c(st, x(0))
            v = self.val_of(lv)
            self.clobber(st)
            if base.endswith('as_number'):
                st.r['v0'] = float(v) if is_int(v) and lv[0] != 'h' else v
            else:
                if isinstance(v, float):
                    v = int(v) if base.endswith('integer') else UNK
                st.r['x0'] = v
            return
        if base == 'lib::L2CValue::operator bool':
            lv = self.l2c(st, x(0))
            v = self.val_of(lv)
            self.clobber(st)
            if is_int(v) or isinstance(v, float):
                st.r['x0'] = 1 if v else 0
            else:
                st.r['x0'] = ('bool', v)
            return
        if base.startswith('lib::L2CValue::operator') and name.endswith('const'):
            # comparisons and arithmetic between L2CValues: a symbolic expression
            opname = base[len('lib::L2CValue::operator'):]
            a = self.l2c(st, x(0))
            b = self.l2c(st, x(1)) if split_params(name) else None
            res = ('cmp', opname, a, b)
            if opname in ('==', '<', '<=', '!') or opname.startswith('=='):
                self.clobber(st)
                st.r['x0'] = ('bool', res)
            else:
                dst = x(8)
                if is_int(dst):
                    st.l2c[dst] = ('?', res)
                self.clobber(st)
            return
        if base == 'lib::L2CAgent::clear_lua_stack':
            st.lua = []
            self.clobber(st)
            return
        if base == 'lib::L2CAgent::push_lua_stack':
            st.lua.append(self.l2c(st, x(1)))
            self.clobber(st)
            return
        if base == 'lib::L2CAgent::pop_lua_stack':
            dst = x(8)
            if is_int(dst):
                st.l2c[dst] = ('r', self.last_sym) if self.last_ret is not None else ('nil',)
            self.clobber(st)
            return
        if base in ('app::sv_system::battle_object', 'app::sv_system::battle_object_module_accessor'):
            # the agent's object / module accessor, for a specializer call: `self` there
            self.clobber(st)
            st.r['x0'] = ('boma',) if base.endswith('accessor') else ('bobj',)
            return
        if base in ('lib::utility::Variadic::get_format', '__cxa_guard_acquire', '__cxa_guard_release'):
            self.clobber(st)
            st.r['x0'] = 0
            return
        # an ACMD command
        self.command(st, mangled, name, site)

    last_ret = None
    last_sym = None

    def command(self, st, mangled, name, site):
        base = name.split('(')[0]
        params = split_params(name)
        args = []
        out = None
        if base.startswith('lua2cpp::L2CFighterAnimcmd') and 'Common::' in base:
            # a script in lua2cpp_common.nro, called on this agent
            k = self.emit('common', base.split('::')[-1])
            self.last_ret = k
            self.clobber(st)
            return
        if base.startswith('app::sv_animcmd::') or base.startswith('app::sv_') and params == ['lua_State*']:
            short = base.split('::')[-1]
            if params == ['lua_State*']:
                args = [self.fmt(v) for v in st.lua]
            else:   # frame(lua_State*, float), wait(...)
                args = self.reg_args(st, params[1:], first_x=1)
            if base.startswith('app::sv_animcmd::'):
                if short in ('frame', 'wait') and len(args) == 1:
                    out = [short, args[0]]
                elif short != 'is_excute' and short.islower():
                    # the lowercase ones (execute, wait_loop_clear, get_value_float, ...) are
                    # written bare, the macros (ATTACK, EFFECT, ...) and is_excute as macros::
                    out = ['call', short, 'self'] + args
                else:
                    out = ['call', 'macros::' + short, 'self'] + args
            elif base.startswith('app::sv_module_access::') or base == 'app::sv_battle_object::notify_event_msc_cmd':
                out = ['call', short + '!', 'self'] + args
            else:
                out = ['call', base[len('app::'):], 'self'] + args
        elif base.startswith('app::lua_bind::'):
            nm = base[len('app::lua_bind::'):]
            mod, _, fn = nm.partition('__')
            fn = fn[:-5] if fn.endswith('_impl') else fn
            first = 1 if params and params[0] == 'app::BattleObjectModuleAccessor*' else 0
            args = self.reg_args(st, params[first:], first_x=first)
            # on the agent's module accessor: WorkModule::on_flag(self, ...); on another object
            # (a singleton): lua_bind::FighterCutInManager::set_throw_finish_zoom_rate((g ...), ...)
            out = ['call', ('%s::%s' if first else 'lua_bind::%s::%s') % (mod, fn)] + (['self'] if first else []) + args
        else:
            nm = base[len('app::'):] if base.startswith('app::') else base
            first = 0
            args = self.reg_args(st, params, first_x=0)
            out = ['call', nm] + args
        k = self.emit(*out)
        self.last_ret = k
        # is_excute's answer is the same wherever it is asked: where paths that each asked it join
        # (the compiler shares the test), the merged value is still "is_excute" (see meet)
        self.last_sym = ('excute', k) if out[1] == 'macros::is_excute' else ('ret', k)
        self.clobber(st)
        st.r['x0'] = self.last_sym
        st.r['v0'] = self.last_sym

    def reg_args(self, st, params, first_x):
        xi, vi, stk = first_x, 0, 0
        sp = st.r.get('sp')
        out = []

        def stack_arg():   # past x7 / v7: the next 8-byte slot at sp (AAPCS64)
            nonlocal stk
            v = st.mem.get(sp + 8 * stk, UNK) if is_int(sp) else UNK
            stk += 1
            return v
        for p in params:
            if p in ('float', 'double'):
                v = self.get(st, 'v%d' % vi) if vi < 8 else self.as_float(stack_arg())
                out.append(self.fmt(('f', v)))
                vi += 1
                continue
            mv = re.match(r'phx::Vector(\d)f$', p)
            if mv:   # phx::Vector3f by value: a 128-bit vector in one register, a float per lane
                k = int(mv.group(1))
                lanes = self.lanes(st.r.get('v%d' % vi, UNK))
                out.append('(vec %s)' % ' '.join(self.fmt(('f', lanes[j])) for j in range(k)))
                vi += 1
                continue
            v = self.get(st, 'x%d' % xi) if xi < 8 else stack_arg()
            xi += 1
            if p == 'bool':
                out.append(self.fmt(('b', v & 1 if is_int(v) else v)))
            elif p == 'phx::Hash40':
                out.append(self.fmt(('h', v)))
            elif p == 'lib::L2CValue const&':
                out.append(self.fmt(self.l2c(st, v)))
            elif p == 'lua_State*':
                out.append('lua')
            elif p == 'app::BattleObjectModuleAccessor*':
                out.append('self' if v == ('boma',) else self.fmt(('?', v)))
            elif p.endswith('const&') and 'Vector' in p:
                n = {'2': 2, '3': 3, '4': 4}.get(re.sub(r'.*Vector(\d).*', r'\1', p), 4)
                vals = [st.mem.get(v + 4 * k, UNK) if is_int(v) else UNK for k in range(n)]
                out.append('(vec %s)' % ' '.join(self.fmt(('f', self.as_float(x))) for x in vals))
            elif (p.endswith('*') or p.endswith('&')) and v in (('boma',), ('bobj',)):
                out.append('self')   # agent.module_accessor / agent.battle_object
            elif p.endswith('*') or p.endswith('&'):
                out.append(self.fmt(('?', v)))
            elif p in ('unsigned long', 'long', 'unsigned long long', 'long long'):
                if is_int(v) and 0xffffffff < v < (1 << 40):
                    out.append(self.fmt(('h', v)))   # a hash40 passed as a 64-bit integer
                else:
                    out.append(self.fmt(('i', s64(v) if is_int(v) else v)))
            else:   # int, unsigned int, enums
                if is_int(v):
                    v &= 0xffffffff
                    v = v - (1 << 32) if v >> 31 and not p.startswith('unsigned') else v
                out.append(self.fmt(('i', v)))
        return out

    def lanes(self, v):
        if isinstance(v, tuple) and v[0] == 'vec':
            return v[1]
        return (v, UNK, UNK, UNK)

    def as_float(self, v):
        if is_int(v):
            return struct.unpack('<f', struct.pack('<I', v & 0xffffffff))[0]
        return v

    # -- formatting --------------------------------------------------------------------------------

    def fmt(self, lv):
        ty = lv[0]
        if ty == 'nil':
            return 'nil'
        v = lv[1]
        if isinstance(v, tuple):
            return self.fmt_sym(v)
        if ty == 'i':
            return 'i:%d' % v if is_int(v) else '?'
        if ty == 'f':
            if is_int(v):
                return 'f:%s' % fmt_float(float(v))
            return 'f:%s' % fmt_float(v) if isinstance(v, float) else '?'
        if ty == 'b':
            return 'b:%d' % (v & 1) if is_int(v) else '?'
        if ty == 'h':
            return 'h:0x%010x' % v if is_int(v) else '?'
        return '?'

    def fmt_sym(self, v):
        k = v[0]
        if k == 'const':
            nm = self.consts[v[1]] if 0 <= v[1] < len(self.consts) else None
            if nm and ':' in nm and '::' not in nm:
                nm = nm.replace(':', '::')   # enum members: EffectScreenLayer::GROUND
            return 'c:%s' % nm if nm else 'c#%d' % v[1]
        if k == 'ret':
            return '(r %d)' % v[1]
        if k == 'excute':   # is_excute's result; (excute) where several asks join
            return '(r %d)' % v[1] if v[1] is not None else '(excute)'
        if k == 'bool':
            return self.fmt_sym(v[1]) if isinstance(v[1], tuple) else '?'
        if k == 'not':
            return '(not %s)' % self.fmt_any(v[1])
        if k == 'cmp':
            f = lambda x: self.fmt(x) if isinstance(x, tuple) and x and x[0] in ('i', 'f', 'b', 'h', 'nil', '?', 'r') else self.fmt_any(x)
            return '(cmp %s %s %s)' % (v[1], f(v[2]), f(v[3]))
        if k == 'ptr' and v[1] == 'agent' and v[2] == 0:
            return 'self'
        if k == 'global':
            dm = demangle(v[1])
            mt = re.match(r'lib::Singleton<(?:app::|lib::)?(\w+)>::instance_', dm)
            return '(g %s)' % (mt.group(1) if mt else dm.replace(' ', ''))
        if k == 'lua':
            return 'lua'
        if k == 'boma':
            return 'boma'
        return '?'

    def fmt_any(self, v):
        if isinstance(v, tuple):
            return self.fmt_sym(v)
        if isinstance(v, float):
            return 'f:%s' % fmt_float(v)
        if is_int(v):
            return 'i:%d' % s64(v) if v >> 63 else 'i:%d' % v
        return '?'


def fmt_float(f):
    if f != f or f in (float('inf'), float('-inf')):
        return repr(f)
    f32 = struct.unpack('<f', struct.pack('<f', f))[0]
    for p in range(1, 10):   # the shortest decimal that reads back as the same f32
        s = '%.*g' % (p, f32)
        if struct.unpack('<f', struct.pack('<f', float(s)))[0] == f32:
            return repr(float(s))
    return repr(f32)


# --- script discovery ------------------------------------------------------------------------------

def walk_registrations(it, entry, agent0=None, depth=0):
    """(agent hash, script hash, wrapper, vtable) for every sv_set_function_hash in an agent
    factory, following it into the agent constructors it calls (some factories register there)."""
    n = it.n
    out = []
    todo = [(entry, {}, agent0, None)]
    seen = set()
    vtable = None
    while todo:
        a, regs, agent, cmpv = todo.pop()
        while a not in seen:
            seen.add(a)
            i = it.insn(a)
            m, ops = i.mnemonic, i.operands
            if m in ('mov', 'movz') and ops[1].type == ARM64_OP_IMM:
                regs[reg(i.reg_name(ops[0].reg))] = ops[1].imm & M64
            elif m == 'movk':
                r = reg(i.reg_name(ops[0].reg))
                sh = ops[1].shift.value if ops[1].shift.type else 0
                regs[r] = (regs.get(r, 0) & ~(0xffff << sh)) | (ops[1].imm << sh)
            elif m == 'adrp' or m == 'adr':
                regs[reg(i.reg_name(ops[0].reg))] = ops[1].imm
            elif m == 'add' and ops[2].type == ARM64_OP_IMM and reg(i.reg_name(ops[1].reg)) in regs:
                regs[reg(i.reg_name(ops[0].reg))] = regs[reg(i.reg_name(ops[1].reg))] + ops[2].imm
            elif m == 'cmp':
                cmpv = regs.get(reg(i.reg_name(ops[1].reg))) if ops[1].type == ARM64_OP_REG else ops[1].imm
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
            elif m == 'str' and ops[1].type == ARM64_OP_MEM and ops[1].mem.disp == 0 and \
                    reg(i.reg_name(ops[1].mem.base)) == 'x19' and reg(i.reg_name(ops[0].reg)) in regs:
                vtable = regs[reg(i.reg_name(ops[0].reg))]   # the agent object's vtable
            elif m == 'bl':
                nm = n.plt.get(ops[0].imm, '')
                if 'sv_set_function_hash' in nm:
                    out.append((agent, regs.get('x2'), regs.get('x1'), vtable))
                elif not nm and depth < 2 and ops[0].imm not in it.local_names:
                    out.extend(walk_registrations(it, ops[0].imm, agent, depth + 1))
            a += 4
    return out


def body_of(it, wrapper):
    """The script body a registered wrapper calls (its first call to a local function)."""
    a = wrapper
    for _ in range(64):
        i = it.insn(a)
        if i.mnemonic == 'bl' and i.operands[0].imm not in it.n.plt:
            return i.operands[0].imm
        if i.mnemonic in ('ret', 'b'):
            break
        a += 4
    return None


CATS = ('game', 'effect', 'sound', 'expression')


def discover(it, labels):
    """[(category, agent name, script name, hash, body address, agent register)]"""
    n = it.n
    found = []
    for mangled, (addr, size) in sorted(n.defined.items(), key=lambda kv: kv[1][0]):
        dm = demangle(mangled)
        mt = re.match(r'lua2cpp::create_agent_fighter_animcmd_(game|effect|sound|expression)(_share)?_(\w+)\(', dm)
        if mt:
            cat, share, fighter = mt.group(1), mt.group(2), mt.group(3)
            if fighter == 'common':
                continue
            for agent, h, w, vt in walk_registrations(it, addr):
                if w is None or h is None:
                    continue
                # The wrapper calls the body (agent in x1), or is the script itself (agent in x0:
                # an empty script, or one that only calls a common script).
                body = body_of(it, w)
                aname = labels.get(agent, '0x%010x' % agent if agent is not None else '?')
                if share:   # the agent's shared scripts (run by other fighters: Kirby's copy, being thrown)
                    aname += '.share'
                sname = labels.get(h, '0x%010x' % h)
                found.append((cat + ('_share' if share else ''), aname, sname, h, body or w, 'x1' if body else 'x0', vt))
            continue
        mt = re.match(r'lua2cpp::L2CFighterAnimcmd(Game|Effect|Sound|Expression)Common::((game|effect|sound|expression)_\w+)\(\)$', dm)
        if mt:
            found.append((mt.group(1).lower(), 'common', mt.group(2), hash40(mt.group(2).lower()), addr, 'x0', None))
    return found


class Consts(list):
    """const_value_table__ entry names by index, and their keys."""
    keys = ()


def load_consts(path):
    names = Consts()
    keys = []
    if path and os.path.exists(path):
        for line in open(path):
            p = line.strip().split(',')
            if len(p) >= 2:
                names.append(p[1])
                keys.append(int(p[0], 16))
    names.keys = keys
    return names


def check_const_keys(it, consts):
    """lua2cpp_common.nro holds the table's keys (construct_bind_const_value_table loops over them
    calling lib::lua_bind_get_value<int>): compare them with the names file's. Returns the number of
    differing entries, or -1 when the module isn't lua2cpp_common."""
    n = it.n
    fn = next((a for nm, (a, _) in n.defined.items() if 'construct_bind_const_value_table' in nm), None)
    if fn is None or not consts.keys:
        return -1
    regs, table, count = {}, None, None
    for a in range(fn, fn + 0x100, 4):
        i = it.insn(a)
        ops = i.operands
        if i.mnemonic == 'adrp':
            regs[reg(i.reg_name(ops[0].reg))] = ops[1].imm
        elif i.mnemonic == 'add' and len(ops) == 3 and ops[2].type == ARM64_OP_IMM and reg(i.reg_name(ops[1].reg)) in regs:
            v = regs.pop(reg(i.reg_name(ops[1].reg))) + ops[2].imm
            if table is None and n.text[1] <= v < len(n.mem):
                table = v   # adrp + add: the key array
        elif i.mnemonic.startswith('ld') and ops[0].type == ARM64_OP_REG:
            regs.pop(reg(i.reg_name(ops[0].reg)), None)
        elif i.mnemonic in ('mov', 'movz') and ops[1].type == ARM64_OP_IMM and ops[1].imm > 0x100:
            count = ops[1].imm
        elif i.mnemonic == 'ret':
            break
    if table is None or count is None:
        return -1
    keys = [n.u64(table + 8 * k) for k in range(count)]
    differ = sum(1 for a, b in zip(keys, consts.keys) if a != b) + abs(len(keys) - len(consts.keys))
    print('%s: const_value_table__ keys: %d in the module, %d in the names file, %d differ' %
          ('lua2cpp_common', len(keys), len(consts.keys), differ), file=sys.stderr)
    return differ


def load_labels(d, extra=()):
    lab = {}
    for s in extra:
        lab[hash40(s)] = s
    if d:
        p = os.path.join(d, 'ParamLabels.csv')
        if os.path.exists(p):
            for line in open(p, encoding='utf-8', errors='replace'):
                h, _, s = line.strip().partition(',')
                try:
                    lab.setdefault(int(h, 16), s)
                except ValueError:
                    pass
    return lab


def extract(path, consts, labels, only=None, verbose=False):
    n = Nro(path)
    it = Interp(n, consts)
    base = os.path.basename(path)
    fighter = re.sub(r'^lua2cpp_|\.nro$', '', base)
    lab = dict(labels)
    lab[hash40(fighter)] = fighter
    scripts = []
    stats = Counter()
    found = discover(it, lab)
    it.bodies = {body: name for cat, agent, name, h, body, areg, vt in found if areg == 'x1'}
    stats['const_keys_differ'] = check_const_keys(it, consts)
    for cat, agent, name, h, body, areg, vt in found:
        if only and name != only:
            continue
        sc = Script(name, agent, h, body)
        sc.cat = cat
        try:
            it.last_ret = None
            it.vtable = vt
            it.run_script(sc, areg)
        except Fail as e:
            sc.notes.append('FAIL %s' % e)
            sc.unknown += 1
            stats['failed'] += 1
        stats['scripts'] += 1
        stats['ops'] += len(sc.ops)
        if sc.unknown:
            stats['with_unknown'] += 1
        scripts.append(sc)
    return it, fighter, scripts, stats


def resolve(it, sc):
    """The op list as text: branch targets and result references as op indices; a jump to the
    next op (the compiler's join after an if block) is dropped."""
    ops = sc.ops
    while True:
        keys = [o[0] for o in ops]

        def target(p):
            key = (sc.pos[p[1]], -1, -1) if p[0] == '@b' else (sc.pos[p[1]], 0, 0)
            for k, kk in enumerate(keys):
                if kk >= key:
                    return k
            return len(ops)

        drop = [k for k, (_, _, parts) in enumerate(ops) if parts[0] in ('goto', 'jmp_if') and target(parts[-1]) == k + 1]
        if not drop:
            break
        ops = [o for k, o in enumerate(ops) if k not in drop]
    index = {seq: k for k, (_, seq, _) in enumerate(ops)}
    out = []
    for _, _, parts in ops:
        txt = []
        for p in parts:
            if isinstance(p, tuple) and p and p[0] in ('@b', '@body'):
                txt.append(str(target(p)))
            elif isinstance(p, str):
                txt.append(p)
            elif isinstance(p, int) and not isinstance(p, bool):
                txt.append(str(p))
            else:
                txt.append(it.fmt_any(p))
        line = ' '.join(txt)
        line = re.sub(r'\(r (\d+)\)', lambda m: '(r %d)' % index.get(int(m.group(1)), -1), line)
        out.append(line)
    return out


def write(o, it, fighter, scripts):
    o.write('# ultimate_acmd_extract: lua2cpp_%s.nro\n' % fighter)
    for sc in scripts:
        o.write('script %s %s 0x%010x %s 0x%x%s\n' % (sc.cat, sc.name, sc.hash, sc.agent, sc.body,
                                                       ' unknown=%d' % sc.unknown if sc.unknown else ''))
        for note in sc.notes:
            o.write('  # %s\n' % note)
        for k, line in enumerate(resolve(it, sc)):
            o.write('  %d %s\n' % (k, line))
        o.write('end\n')



def cache_root():
    """The import cache's root, as engine/core/sm_cache.h resolves it: $SM_CACHE_DIR, else the
    repo-relative cache/."""
    if os.environ.get("SM_CACHE_DIR"):
        return os.environ["SM_CACHE_DIR"]
    return "cache"


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('nro', nargs='+')
    ap.add_argument('-o', '--out', help='output directory (e.g. <cache root>/ultimate/acmd)')
    ap.add_argument('--consts', default=os.path.join(cache_root(), 'ultimate/labels/const_value_table.csv'))
    ap.add_argument('--labels', default=os.path.join(cache_root(), 'ultimate/labels'))
    ap.add_argument('--script', help='only this script name (print to stdout)')
    ap.add_argument('--names', help='names to hash (one per line: script and agent names)')
    ap.add_argument('--names-from', help='a community dump (smashline/): its function and directory names')
    a = ap.parse_args()
    consts = load_consts(a.consts)
    extra = []
    if a.names and os.path.exists(a.names):
        extra = [l.strip() for l in open(a.names) if l.strip()]
    if a.names_from:   # names only: a name is used only when its hash40 is the one the game has
        for root, dirs, files in os.walk(a.names_from):
            extra.extend(dirs)
            for f in files:
                if f.endswith('.txt'):
                    extra.extend(re.findall(r'\bfn (\w+)\(', open(os.path.join(root, f), errors='replace').read()))
    labels = load_labels(a.labels, extra)
    total = Counter()
    for p in a.nro:
        it, fighter, scripts, stats = extract(p, consts, labels, a.script)
        total += stats
        if a.script or not a.out:
            write(sys.stdout, it, fighter, scripts)
        else:
            os.makedirs(a.out, exist_ok=True)
            with open(os.path.join(a.out, fighter + '.acmd'), 'w') as o:
                write(o, it, fighter, scripts)
        print('%s: %d scripts, %d ops, %d with unknowns, %d failed' % (fighter, stats['scripts'], stats['ops'],
              stats['with_unknown'], stats['failed']), file=sys.stderr)
    if len(a.nro) > 1:
        print('total: %d scripts, %d ops, %d with unknowns, %d failed' % (total['scripts'], total['ops'],
              total['with_unknown'], total['failed']), file=sys.stderr)


if __name__ == '__main__':
    main()
