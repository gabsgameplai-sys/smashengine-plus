#!/usr/bin/env python3
"""status_funcs.py NRO : list a lua2cpp fighter module's status functions, as its agents register them
(lua2cpp::L2CAgentBase::sv_set_status_func(status, condition, func) in each agent's set-up function):
one line per registration, `<setup fn> <status const> <condition const> <func addr>`. The constants
are const_value_table indices named from const_value_table.csv (NOTES.md "Specials"). Research helper;
needs capstone (probe-build/switch/venv)."""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'tools'))
import ultimate_acmd_extract as U  # noqa: E402
from capstone import CS_ARCH_ARM64, CS_MODE_ARM, Cs  # noqa: E402

CONSTS = os.path.join(U.cache_root(), 'ultimate', 'labels', 'const_value_table.csv')


def main():
    n = U.Nro(sys.argv[1])
    names = [l.strip().split(',')[1] for l in open(CONSTS) if ',' in l]
    plt = {a: U.demangle(nm) for a, nm in n.plt.items()}
    setf = [a for a, nm in plt.items() if nm.startswith('lua2cpp::L2CAgentBase::sv_set_status_func')]
    ctor = [a for a, nm in plt.items() if nm.startswith('lib::L2CValue::L2CValue(int)')]
    md = Cs(CS_ARCH_ARM64, CS_MODE_ARM)
    md.skipdata = True
    t0, tl = n.text
    fn = None
    w8 = None
    loaded = None          # const index last loaded into w1
    ints = []              # L2CValue(int) constructions since the last registration
    x3 = None
    for i in md.disasm(bytes(n.mem[t0:t0 + tl]), t0):
        m, o = i.mnemonic, i.op_str
        if m == 'sub' and o.startswith('sp, sp') or (m == 'stp' and o.endswith('!') and 'sp, #-' in o):
            if fn is None or i.address - fn > 0 and ints == []:
                pass
        if m == 'mov' and o.startswith('w8, #'):
            w8 = int(o.split('#')[1], 16 if '0x' in o else 10)
        if m == 'ldr' and o.startswith('w1, [x23'):
            if ', x8]' in o and w8 is not None:
                loaded = w8 // 4
            elif '#' in o:
                loaded = int(o.split('#')[1].rstrip(']'), 16 if '0x' in o else 10) // 4
            else:
                loaded = 0
        if m == 'adrp' and o.startswith('x3,'):
            x3 = int(o.split('#')[1], 16)
        if m == 'add' and o.startswith('x3, x3, #') and x3 is not None:
            x3 += int(o.split('#')[1], 16 if '0x' in o else 10)
        if m == 'bl':
            t = int(o[1:], 16)
            if t in ctor:
                ints.append(loaded)
                loaded = None
            elif t in setf:
                st = ints[-2] if len(ints) >= 2 else None
                cd = ints[-1] if ints else None
                nm = lambda k: names[k] if k is not None and k < len(names) else str(k)
                print('%08x %-60s %-45s %#x' % (i.address, nm(st), nm(cd), x3 or 0))
                ints = []
                x3 = None


if __name__ == '__main__':
    main()
