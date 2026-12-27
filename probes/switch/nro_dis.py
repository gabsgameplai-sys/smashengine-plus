#!/usr/bin/env python3
"""nro_dis.py NRO ADDR [N] : disassemble N instructions (default 200) of a lua2cpp module at ADDR (hex,
module offset), naming PLT calls (imports) and defined symbols, and showing adrp+add/ldr targets with
the 8-byte value there (relocations applied). Research helper for the fighter modules' status code
(NOTES.md "Specials"); needs capstone (probe-build/switch/venv). Nothing from the module is written.

  nro_dis.py NRO --funcs         list every bl target in the text with its call count (local functions)
  nro_dis.py NRO --find-imm V    instructions whose immediate is V (hex)
"""
import os
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'tools'))
import ultimate_acmd_extract as U  # noqa: E402
from capstone import CS_ARCH_ARM64, CS_MODE_ARM, Cs  # noqa: E402


def names(n):
    loc = {a: U.demangle(nm) for nm, (a, _) in n.defined.items()}
    plt = {a: U.demangle(nm) for a, nm in n.plt.items()}
    return loc, plt


CONSTS = os.path.expandvars('$SM_CACHE_DIR/ultimate/labels/const_value_table.csv')
CNAMES = [l.strip().split(',')[1] for l in open(CONSTS) if ',' in l] if os.path.exists(CONSTS) else []


def dis(n, a, cnt, loc, plt):
    md = Cs(CS_ARCH_ARM64, CS_MODE_ARM)
    regs = {}
    ctab = set()      # registers holding const_value_table__
    w8 = {}
    for i in md.disasm(bytes(n.mem[a:a + 4 * cnt]), a):
        note = ''
        o = i.op_str
        if i.mnemonic == 'mov' and o.startswith('w') and ', #' in o:
            try:
                w8[o.split(',')[0].replace('w', 'x')] = int(o.split('#')[1], 16 if '0x' in o else 10)
            except ValueError:
                pass
        if i.mnemonic == 'ldr' and o.startswith('w') and '[x' in o:
            ops = [x.strip() for x in o.replace('[', '').replace(']', '').split(',')]
            if ops[1] in ctab:
                off = None
                if len(ops) > 2 and ops[2].startswith('#'):
                    off = int(ops[2][1:], 16 if '0x' in ops[2] else 10)
                elif len(ops) > 2 and ops[2] in w8:
                    off = w8[ops[2]]
                elif len(ops) == 2:
                    off = 0
                if off is not None and off // 4 < len(CNAMES):
                    print('%08x  %-7s %-40s const %s' % (i.address, i.mnemonic, o, CNAMES[off // 4]))
                    continue
        if i.mnemonic in ('bl', 'b') and i.op_str.startswith('#'):
            t = int(i.op_str[1:], 16)
            note = plt.get(t) or loc.get(t) or ''
        if i.mnemonic == 'adrp':
            r, v = i.op_str.split(', ')
            regs[r] = int(v[1:], 16)
        elif i.mnemonic in ('add', 'ldr') and '#' in i.op_str:
            ops = [x.strip() for x in i.op_str.replace('[', '').replace(']', '').split(',')]
            src = ops[1]
            if src in regs and len(ops) >= 3:
                try:
                    t = regs[src] + int(ops[2].lstrip('#'), 16 if '0x' in ops[2] else 10)
                    val = n.u64(t) if t + 8 <= len(n.mem) else 0
                    nm = loc.get(val) or plt.get(val) or n.imp_at.get(t, '')
                    if 'const_value_table' in U.demangle(n.imp_at.get(t, '')):
                        ctab.add(ops[0])
                    note = '-> %#x [%#x] %s' % (t, val, U.demangle(nm) if nm else '')
                except ValueError:
                    pass
        print('%08x  %-7s %-40s %s' % (i.address, i.mnemonic, i.op_str, note))


def main():
    n = U.Nro(sys.argv[1])
    loc, plt = names(n)
    if sys.argv[2] == '--funcs':
        md = Cs(CS_ARCH_ARM64, CS_MODE_ARM)
        t0, tl = n.text
        c = {}
        for k in range(t0, t0 + tl, 4):
            w = n.u32(k)
            if (w & 0xFC000000) == 0x94000000:
                off = w & 0x3FFFFFF
                if off & (1 << 25):
                    off -= 1 << 26
                t = k + off * 4
                c[t] = c.get(t, 0) + 1
        for t, k in sorted(c.items()):
            print('%08x %5d %s' % (t, k, plt.get(t) or loc.get(t) or ''))
        return
    if sys.argv[2] == '--find-imm':
        v = int(sys.argv[3], 16)
        md = Cs(CS_ARCH_ARM64, CS_MODE_ARM)
        t0, tl = n.text
        for i in md.disasm(bytes(n.mem[t0:t0 + tl]), t0):
            if ('#%#x' % v) in i.op_str or ('#%d' % v) in i.op_str:
                print('%08x  %-7s %s' % (i.address, i.mnemonic, i.op_str))
        return
    a = int(sys.argv[2], 16)
    dis(n, a, int(sys.argv[3]) if len(sys.argv) > 3 else 200, loc, plt)


if __name__ == '__main__':
    main()
