#!/usr/bin/env python3
"""Disassemble Brawl (RSBE01 rev 2) code from a RAM dump, annotated with the function map.

There is no Brawl decomp; the fighter and article code lives in modules the game loads for the
match, so it is read from a dump of live memory taken by the Dolphin probe:

    BRAWL_PROBE_DUMP="<tick>:<prefix>" probes/dolphin/run_probe.py ...   # writes <prefix>.mem1/.mem2

    tools/brawl_disasm.py <prefix> <function-substring | 0xaddr[:len]> ...
    tools/brawl_disasm.py <prefix> --find 'wnFoxBlasterBullet'           # list map entries
    tools/brawl_disasm.py <prefix> --words 0x80b0c000:0x40                # raw words (with floats)

Each instruction line shows the address, the word and llvm-mc's disassembly (Homebrew llvm); `bl`/`b`
targets are named from the map (BrawlFuncMap.map), and loads off r2 / r13 (the small-data bases,
found in __init_registers) show the value there (float and hex). Paired-single (Gekko) opcodes that
llvm doesn't know are printed as `.long`.
"""
import argparse
import os
import re
import struct
import subprocess
import sys

MAP = os.path.expanduser(os.environ.get("BRAWL_MAP", "~/decomps/brawl_refs/BrawlFuncMap.map"))
LLVM_MC = os.environ.get("LLVM_MC", "/opt/homebrew/opt/llvm/bin/llvm-mc")


class Mem:
    def __init__(self, prefix):
        self.m1 = open(prefix + ".mem1", "rb").read()
        self.m2 = open(prefix + ".mem2", "rb").read() if os.path.exists(prefix + ".mem2") else b""

    def read(self, a, n):
        if 0x80000000 <= a < 0x80000000 + len(self.m1):
            o = a - 0x80000000
            return self.m1[o:o + n]
        if 0x90000000 <= a < 0x90000000 + len(self.m2):
            o = a - 0x90000000
            return self.m2[o:o + n]
        return None

    def w32(self, a):
        b = self.read(a, 4)
        return struct.unpack(">I", b)[0] if b and len(b) == 4 else None


def load_map():
    syms = []
    for line in open(MAP, errors="replace"):
        p = line.split(None, 4)
        if len(p) < 5 or not re.fullmatch(r"[0-9a-f]{8}", p[0]):
            continue
        syms.append((int(p[0], 16), int(p[1], 16), p[4].strip()))
    syms.sort()
    return syms


def sym_at(syms, a):
    lo, hi = 0, len(syms)
    while lo < hi:
        mid = (lo + hi) // 2
        if syms[mid][0] <= a:
            lo = mid + 1
        else:
            hi = mid
    if lo and syms[lo - 1][0] <= a < syms[lo - 1][0] + max(syms[lo - 1][1], 4):
        s = syms[lo - 1]
        return s[2] if a == s[0] else f"{s[2]}+0x{a - s[0]:x}"
    return None


def find_sda(mem):
    # __init_registers: lis r2,hi; ori r2,r2,lo ... lis r13,hi; ori r13,r13,lo
    r2 = r13 = None
    for a in range(0x80004000, 0x80010000, 4):
        w = mem.w32(a)
        n = mem.w32(a + 4)
        if w is None or n is None:
            break
        if w >> 16 == 0x3C40 and n >> 16 == 0x6042 and r2 is None:
            r2 = ((w & 0xFFFF) << 16) | (n & 0xFFFF)
        if w >> 16 == 0x3DA0 and n >> 16 == 0x61AD and r13 is None:
            r13 = ((w & 0xFFFF) << 16) | (n & 0xFFFF)
    return r2, r13


def disasm_words(words):
    src = "\n".join(" ".join(f"0x{b:02x}" for b in struct.pack(">I", w)) for w in words)
    r = subprocess.run([LLVM_MC, "--disassemble", "-triple=powerpc-unknown-unknown", "-mcpu=750"], input=src,
                       capture_output=True, text=True)
    out = []
    lines = [l.strip() for l in r.stdout.splitlines() if l.strip() and not l.strip().startswith(".text")]
    # llvm-mc prints one line per decodable word and a warning for the rest; re-run word by word when
    # the counts disagree
    if len(lines) == len(words):
        return lines
    for w in words:
        s = " ".join(f"0x{b:02x}" for b in struct.pack(">I", w))
        r = subprocess.run([LLVM_MC, "--disassemble", "-triple=powerpc-unknown-unknown", "-mcpu=750"], input=s,
                           capture_output=True, text=True)
        l = [x.strip() for x in r.stdout.splitlines() if x.strip() and not x.strip().startswith(".text")]
        out.append(l[0] if l else f".long 0x{w:08x}")
    return out


def fmt_word(mem, a):
    w = mem.w32(a)
    if w is None:
        return "?"
    f = struct.unpack(">f", struct.pack(">I", w))[0]
    return f"0x{w:08x} ({f:.9g})"


def show(mem, syms, sda, start, length):
    words = []
    for a in range(start, start + length, 4):
        w = mem.w32(a)
        if w is None:
            break
        words.append(w)
    text = disasm_words(words)
    r2, r13 = sda
    for i, (w, t) in enumerate(zip(words, text)):
        a = start + 4 * i
        if w >> 26 in (4, 56, 57, 60, 61):   # Gekko paired singles (psq_l/psq_st/ps_*): llvm misreads them
            t = f".long 0x{w:08x} (paired single)"
        note = ""
        op = w >> 26
        if op in (16, 18):   # bc / b
            if op == 18:
                off = w & 0x03FFFFFC
                if off & 0x02000000:
                    off -= 0x04000000
            else:
                off = w & 0xFFFC
                if off & 0x8000:
                    off -= 0x10000
            tgt = (off if w & 2 else a + off) & 0xFFFFFFFF
            s = sym_at(syms, tgt)
            note = f"-> {tgt:08x}" + (f" {s}" if s else "")
        elif op in (32, 34, 40, 48, 50, 36, 52, 38, 44, 54, 14):   # loads/stores/addi with a base register
            ra = (w >> 16) & 31
            d = w & 0xFFFF
            if d & 0x8000:
                d -= 0x10000
            base = r2 if ra == 2 else r13 if ra == 13 else None
            if base is not None:
                ea = (base + d) & 0xFFFFFFFF
                if op == 14:
                    note = f"= {ea:08x}"
                else:
                    note = f"[{ea:08x}] = {fmt_word(mem, ea)}"
                    s = sym_at(syms, ea)
                    if s:
                        note += f" {s}"
        s = sym_at(syms, a)
        head = f"{a:08x}: {w:08x}  {t:<32}"
        if s and "+" not in s:
            print(f"\n<{s}>:")
        print(head + (f"  # {note}" if note else ""))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("prefix", help="dump prefix (<prefix>.mem1 / .mem2)")
    ap.add_argument("what", nargs="*", help="function-name substrings or 0xaddr[:len]")
    ap.add_argument("--find", help="list map entries matching this substring")
    ap.add_argument("--words", help="0xaddr:len raw words")
    a = ap.parse_args()
    syms = load_map()
    if a.find:
        for s in syms:
            if a.find in s[2]:
                print(f"{s[0]:08x} {s[1]:6x} {s[2]}")
        return
    mem = Mem(a.prefix)
    sda = find_sda(mem)
    if a.words:
        addr, _, n = a.words.partition(":")
        addr = int(addr, 16)
        n = int(n, 16) if n else 0x40
        for o in range(0, n, 4):
            s = sym_at(syms, addr + o)
            print(f"{addr + o:08x}: {fmt_word(mem, addr + o)}" + (f"  {s}" if s else ""))
        return
    print(f"# r2 = {sda[0]:08x}, r13 = {sda[1]:08x}" if sda[0] and sda[1] else "# small-data bases not found")
    for w in a.what:
        if w.startswith("0x"):
            addr, _, n = w.partition(":")
            show(mem, syms, sda, int(addr, 16), int(n, 16) if n else 0x40)
            continue
        hits = [s for s in syms if w in s[2]]
        if not hits:
            print(f"# no map entry matches {w}", file=sys.stderr)
        for s in hits:
            show(mem, syms, sda, s[0], s[1])


if __name__ == "__main__":
    main()
