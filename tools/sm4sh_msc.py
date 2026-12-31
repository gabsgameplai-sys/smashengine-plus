#!/usr/bin/env python3
"""Disassemble a Smash 4 (Wii U) MSC script file (.mscsb): the fighters' status logic.

    sm4shtool IMG extract fighter/mario/script/msc/mario.mscsb /tmp/mario.mscsb   (inside or outside the repo)
    tools/sm4sh_msc.py /tmp/mario.mscsb [--script N ...] [--grep PATTERN] [--callers N] [--refs N]

A research aid (claim sm4sh.msc.format): nothing in the engine reads MSC. Every fighter's .mscsb
holds the whole status library (the common statuses compiled into each fighter's file, plus its
own), as bytecode for a stack VM. Format (tier 3, as read here; Sm4shTrainingModpack's pymsc
scripts use the same mnemonics):
  header 0x30 bytes: 16-byte magic B2 AC BC BA E6 90 32 01 FD 02 00 00 00 00 00 00, then
    little-endian u32s: +0x10 ?, +0x14 the entry script's offset, +0x18 script count, +0x1C ?,
    +0x20 string slot size, +0x24 string count
  code from 0x30 (every offset in the file is relative to 0x30), then the script table
  (count u32 LE offsets) ending 16-aligned right before the strings (count x slot size, NUL padded).
  Instructions: one opcode byte (bit 7 = the result is pushed, shown as a trailing '.'), then
  big-endian operands. Variables are (scope, index): scope 0 local, 1 global.
Output: one line per instruction, "offset: mnemonic operands", a script header per table entry.
Branch targets and pushed script offsets are shown as labels / script numbers.
"""
import argparse
import re
import struct
import sys

# opcode -> (mnemonic, operand struct format)
OPS = {
    0x00: ("nop", ""), 0x01: ("op01", ""), 0x02: ("begin", ">HH"), 0x03: ("end", ""),
    0x04: ("jump", ">I"), 0x05: ("jump5", ">I"), 0x06: ("return_6", ""), 0x07: ("return_7", ""),
    0x08: ("return_8", ""), 0x09: ("return_9", ""), 0x0A: ("pushInt", ">I"), 0x0B: ("pushVar", ">BH"),
    0x0C: ("op0c", ""), 0x0D: ("pushShort", ">H"), 0x0E: ("addi", ""), 0x0F: ("subi", ""),
    0x10: ("multi", ""), 0x11: ("divi", ""), 0x12: ("modi", ""), 0x13: ("negi", ""),
    0x14: ("i++", ">BH"), 0x15: ("i--", ">BH"), 0x16: ("bitAnd", ""), 0x17: ("bitOr", ""),
    0x18: ("bitNot", ""), 0x19: ("bitXor", ""), 0x1A: ("leftShift", ""), 0x1B: ("rightShift", ""),
    0x1C: ("setVar", ">BH"), 0x1D: ("i+=", ">BH"), 0x1E: ("i-=", ">BH"), 0x1F: ("i*=", ">BH"),
    0x20: ("i/=", ">BH"), 0x21: ("i%=", ">BH"), 0x22: ("i&=", ">BH"), 0x23: ("i|=", ">BH"),
    0x24: ("i^=", ">BH"), 0x25: ("equals", ""), 0x26: ("notEquals", ""), 0x27: ("lessThan", ""),
    0x28: ("lessOrEqual", ""), 0x29: ("greater", ""), 0x2A: ("greaterOrEqual", ""), 0x2B: ("not", ""),
    0x2C: ("printf", ">B"), 0x2D: ("sys", ">BB"), 0x2E: ("try", ">I"), 0x2F: ("callFunc", ">B"),
    0x30: ("callFunc2", ">B"), 0x31: ("callFunc3", ">B"), 0x32: ("push", ""), 0x33: ("pop", ""),
    0x34: ("if", ">I"), 0x35: ("ifNot", ">I"), 0x36: ("else", ">I"), 0x37: ("op37", ""),
    0x38: ("intToFloat", ">B"), 0x39: ("floatToInt", ">B"), 0x3A: ("addf", ""), 0x3B: ("subf", ""),
    0x3C: ("multf", ""), 0x3D: ("divf", ""), 0x3E: ("negf", ""), 0x3F: ("f++", ">BH"),
    0x40: ("f--", ">BH"), 0x41: ("floatVarSet", ">BH"), 0x42: ("f+=", ">BH"), 0x43: ("f-=", ">BH"),
    0x44: ("f*=", ">BH"), 0x45: ("f/=", ">BH"), 0x46: ("floatEquals", ""), 0x47: ("floatNotEqual", ""),
    0x48: ("floatLess", ""), 0x49: ("floatLessOrEqual", ""), 0x4A: ("floatGreater", ""),
    0x4B: ("floatGreaterOrEqual", ""), 0x4C: ("op4c", ""), 0x4D: ("exit", ""),
}
BRANCH = {"jump", "jump5", "try", "if", "ifNot", "else"}


def load(path):
    d = open(path, "rb").read()
    count, slot, nstr = struct.unpack_from("<I", d, 0x18)[0], struct.unpack_from("<I", d, 0x20)[0], \
        struct.unpack_from("<I", d, 0x24)[0]
    str_start = len(d) - slot * nstr
    tab = (str_start - count * 4) & ~0xF
    while struct.unpack_from("<I", d, tab)[0] != 0x10 and tab > 0x30:
        tab -= 0x10
    offs = list(struct.unpack_from("<%dI" % count, d, tab))
    strings = [d[str_start + i * slot:str_start + (i + 1) * slot].split(b"\0")[0].decode("latin1") for i in range(nstr)]
    code_end = tab
    return d, offs, strings, code_end


def decode(d, start, end):
    """Yield (offset, op, push, mnemonic, operands) from code offset start (relative to 0x30)."""
    pc = start
    while pc + 0x30 < end:
        b = d[0x30 + pc]
        op, push = b & 0x7F, bool(b & 0x80)
        name, fmt = OPS.get(op, ("op%02x" % op, ""))
        n = struct.calcsize(fmt) if fmt else 0
        args = struct.unpack_from(fmt, d, 0x30 + pc + 1) if fmt else ()
        yield pc, op, push, name, args
        pc += 1 + n
        if name == "end":
            return


def f32(u):
    return struct.unpack(">f", struct.pack(">I", u))[0]


def fmt_int(v, offs_set):
    if v in offs_set:
        return "script_%d" % offs_set[v]
    s = "0x%x" % v
    if 0x3C000000 <= v <= 0x47FFFFFF or 0xBC000000 <= v <= 0xC7FFFFFF:
        s += " (%gf)" % f32(v)
    return s


def dump(d, offs, strings, code_end, idx, out):
    ends = sorted(set(offs) | {code_end - 0x30})
    start = offs[idx]
    nxt = next(o for o in ends if o > start)
    offs_set = {o: i for i, o in enumerate(offs)}
    ins = list(decode(d, start, 0x30 + nxt))
    targets = {a[0] for _, _, _, n, a in ins if n in BRANCH}
    out.write("script_%d:  (0x%x)\n" % (idx, start))
    for pc, op, push, name, args in ins:
        if pc in targets:
            out.write("  loc_%x:\n" % pc)
        if name == "pushInt":
            a = fmt_int(args[0], offs_set)
        elif name in BRANCH:
            a = "loc_%x" % args[0]
        elif name == "printf" and ins:
            a = str(args[0])
        else:
            a = ", ".join("0x%x" % x for x in args)
        out.write("    %05x: %s%s %s\n" % (pc, name, "." if push else "", a))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("mscsb")
    ap.add_argument("--script", type=int, nargs="*", help="scripts to dump (default: all)")
    ap.add_argument("--grep", help="list scripts whose disassembly matches this regex")
    ap.add_argument("--strings", action="store_true", help="print the string table")
    args = ap.parse_args()
    d, offs, strings, code_end = load(args.mscsb)
    if args.strings:
        for i, s in enumerate(strings):
            print(i, repr(s))
        return 0
    idxs = args.script if args.script else range(len(offs))
    if args.grep:
        import io
        rx = re.compile(args.grep)
        for i in idxs:
            b = io.StringIO()
            dump(d, offs, strings, code_end, i, b)
            hits = [l for l in b.getvalue().splitlines() if rx.search(l)]
            if hits:
                print("script_%d: %d hits: %s" % (i, len(hits), hits[0].strip()))
        return 0
    for i in idxs:
        dump(d, offs, strings, code_end, i, sys.stdout)
    return 0


if __name__ == "__main__":
    sys.exit(main())
