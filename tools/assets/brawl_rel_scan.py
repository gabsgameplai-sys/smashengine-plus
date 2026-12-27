#!/usr/bin/env python3
"""brawl_rel_scan.py: the calls a Brawl REL module makes with constant arguments (research tool for the asset roles).

    brawl_rel_scan.py REL [--all]

Reads one of the user's own module files (a Nintendo REL), applies its relocations against itself, and walks its
code linearly, tracking r3..r10 through `li`, `lis`/`addi` pairs (relocated to the module's own data: strings) and
`mr`, and prints every `bl` whose arguments include a string (with --all: every bl), as
    <text offset of the bl> -> <callee: module-local text offset or "m<id>:<addr>"> r3=.. r4=.. r5=..
A stage module's createObj builds its grounds this way: grXxx::create(model data index, "<node>", "<task name>")
(stFinal: create(1, "", "grFinalMainBg")). Lossy on purpose (no control flow): a computed argument prints as '?'.
Only names (task / node names) and indices from its output go into the role files; never code.
"""
import struct
import sys


def be32(b, o):
    return struct.unpack_from(">I", b, o)[0]


def be16(b, o):
    return struct.unpack_from(">H", b, o)[0]


def parse(path):
    b = open(path, "rb").read()
    mid, nsec, secinfo = be32(b, 0), be32(b, 0x0C), be32(b, 0x10)
    impoff, impsize = be32(b, 0x28), be32(b, 0x2C)
    secs = []
    for i in range(nsec):
        off, ln = be32(b, secinfo + 8 * i), be32(b, secinfo + 8 * i + 4)
        secs.append((off & ~3, ln, off & 1))
    relocs = {}   # (section, offset) -> (type, target module, target section, addend)
    for k in range(impsize // 8):
        tmod, roff = be32(b, impoff + 8 * k), be32(b, impoff + 8 * k + 4)
        o, sec, cur = roff, 0, 0
        while o + 8 <= len(b):
            off, typ, s, add = be16(b, o), b[o + 2], b[o + 3], be32(b, o + 4)
            o += 8
            cur += off
            if typ == 203:
                break
            if typ == 202:
                sec, cur = s, 0
                continue
            if typ == 201:
                continue
            relocs[(sec, cur)] = (typ, tmod, s, add)
    return b, mid, secs, relocs


def cstr(b, secs, s, add):
    if s >= len(secs) or not secs[s][0]:
        return None
    o = secs[s][0] + add
    e = b.find(b"\0", o, o + 96)
    if e < 0:
        return None
    raw = b[o:e]
    if raw and all(32 <= c < 127 for c in raw):
        return raw.decode()
    return "" if not raw else None


def scan(path, show_all=False):
    """[(text offset, callee, [args r3..])] for the module's bl instructions."""
    b, mid, secs, relocs = parse(path)
    out = []
    for si, (off, ln, ex) in enumerate(secs):
        if not ex or not off:
            continue
        reg = {}
        for pc in range(0, ln, 4):
            w = be32(b, off + pc)
            op = w >> 26
            rd, ra, imm = (w >> 21) & 31, (w >> 16) & 31, w & 0xFFFF
            simm = imm - 0x10000 if imm & 0x8000 else imm
            rel = relocs.get((si, pc + 2)) or relocs.get((si, pc))
            if op == 14:   # addi / li
                if rel and rel[0] in (4, 5, 6) and rel[1] == mid:
                    reg[rd] = ("p", rel[2], rel[3])
                elif ra == 0:
                    reg[rd] = ("i", simm)
                elif ra in reg and reg[ra][0] == "p":   # a base address plus an offset (a string table)
                    reg[rd] = ("p", reg[ra][1], reg[ra][2] + simm)
                else:
                    reg.pop(rd, None)
            elif op == 15:   # lis
                if rel and rel[1] == mid:
                    reg[rd] = ("p", rel[2], rel[3])
                else:
                    reg.pop(rd, None)
            elif op == 31 and ((w >> 1) & 0x3FF) == 444 and rd == (w >> 11) & 31:   # mr ra, rs
                if rd in reg:
                    reg[ra] = reg[rd]
                else:
                    reg.pop(ra, None)
            elif op == 18 and (w & 1):   # bl
                if rel and rel[0] == 10:
                    tgt = "%x" % rel[3] if rel[1] == mid else "m%d:%x" % (rel[1], rel[3])
                else:
                    li = w & 0x3FFFFFC
                    li = li - 0x4000000 if li & 0x2000000 else li
                    tgt = "%x" % (pc + li)
                args, has_s = [], False
                for r in range(3, 9):
                    v = reg.get(r)
                    if v is None:
                        args.append("?")
                    elif v[0] == "i":
                        args.append(str(v[1]))
                    elif v[0] == "p" and cstr(b, secs, v[1], v[2]) is not None:
                        args.append('"%s"' % cstr(b, secs, v[1], v[2]))
                        has_s = True
                    else:
                        args.append("?")
                while args and args[-1] == "?":
                    args.pop()
                if has_s or show_all:
                    out.append((pc, tgt, args))
                for r in range(0, 13):
                    reg.pop(r, None)
            elif op == 19 and ((w >> 1) & 0x3FF) == 16 and ((w >> 21) & 0x14) == 0x14:   # blr
                reg.clear()
            elif op == 31:
                xo = (w >> 1) & 0x3FF
                reg.pop(ra if xo in (444, 412, 28, 60, 476, 316, 24, 536, 792, 824, 26, 954, 922) else rd, None)
            elif op in (24, 25, 26, 27, 28, 29, 20, 21, 23):   # ori/oris/xori/andi/rlwinm...: rA
                reg.pop(ra, None)
            elif op in (7, 8, 10, 11, 12, 13, 32, 33, 34, 35, 40, 41, 42, 43, 46):   # rD
                reg.pop(rd, None)
    return mid, out


if __name__ == "__main__":
    mid, calls = scan(sys.argv[1], "--all" in sys.argv)
    print("module %d" % mid)
    for pc, tgt, args in calls:
        print("%6x -> %-10s %s" % (pc, tgt, " ".join("r%d=%s" % (3 + i, a) for i, a in enumerate(args))))
