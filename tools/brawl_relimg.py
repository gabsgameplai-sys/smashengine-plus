#!/usr/bin/env python3
"""brawl_relimg.py: add REL modules the dump does not hold to a probe RAM dump, so tools/brawl_lift.py can lift them.

    brawl_relimg.py [--at 0xADDR] DUMP OUT REL [REL...]      DUMP and OUT are prefixes (<prefix>.mem1 / .mem2)

With --at the module goes there in MEM1 and the modules it overlaps leave the module list (tools/brawl_lift.py
and tools/brawl_xref.py only read vtables and code inside MEM1); without it, after the end of MEM2.

A match dump holds the modules the match loaded (sora_melee, the fighters', the stage's), not the Subspace
Emissary's (sora_enemy.rel, sora_adv_*.rel). This reads the user's own extracted .rel files (a Nintendo REL:
research/brawl/subspace.md), lays each module's sections after the dump's MEM2 image, applies its relocations
against the DOL (module 0), itself and the modules already in the dump (the same step the game's OSLink runs), and
links its header into the dump's module list (OSModuleList at 0x800030C8), so `brawl_lift.py OUT modules`,
`funcs`, `func` and `xref` see it like a loaded module (unnamed functions print as m<id>:<offset>). The code is
the user's game code: OUT goes to the cache drive by default and may be committed in the repo.

Relocation types handled: ADDR32/24/16/16_LO/16_HI/16_HA/14, REL24/REL14, NOP, SECTION, END (the ones a REL
uses); anything else is an error. Test: tools/test_brawl_lift.py (hand-made module, no game data).
"""
import struct
import sys

OS_MODULE_LIST = 0x800030C8
BASE_LAST = 0x90000000


def be32(b, o):
    return struct.unpack_from(">I", b, o)[0]


def parse_rel(b):
    h = {"id": be32(b, 0), "nsec": be32(b, 0x0C), "secinfo": be32(b, 0x10), "version": be32(b, 0x1C),
         "bss": be32(b, 0x20), "reloff": be32(b, 0x24), "impoff": be32(b, 0x28), "impsize": be32(b, 0x2C),
         "prolog_sec": b[0x30], "epilog_sec": b[0x31], "unres_sec": b[0x32], "bss_sec": b[0x33],
         "prolog": be32(b, 0x34), "epilog": be32(b, 0x38), "unres": be32(b, 0x3C)}
    h["align"] = be32(b, 0x40) if h["version"] >= 2 else 32
    h["bssalign"] = be32(b, 0x44) if h["version"] >= 2 else 32
    secs = []
    for i in range(h["nsec"]):
        off, ln = be32(b, h["secinfo"] + 8 * i), be32(b, h["secinfo"] + 8 * i + 4)
        secs.append((off & ~3, ln, off & 1))
    return h, secs


class Dump:
    def __init__(self, prefix):
        self.m1 = bytearray(open(prefix + ".mem1", "rb").read())
        self.m2 = bytearray(open(prefix + ".mem2", "rb").read())

    def w32(self, a):
        if 0x80000000 <= a < 0x80000000 + len(self.m1):
            return be32(self.m1, a - 0x80000000)
        return be32(self.m2, a - 0x90000000)

    def write(self, a, data):
        buf, o = (self.m1, a - 0x80000000) if a < 0x90000000 else (self.m2, a - 0x90000000)
        if o + len(data) > len(buf):
            if buf is self.m1:
                raise SystemExit("%08x is past MEM1" % a)
            buf.extend(b"\0" * (o + len(data) - len(buf)))
        buf[o:o + len(data)] = data

    def put(self, a, v, fmt):
        buf, o = (self.m1, a - 0x80000000) if a < 0x90000000 else (self.m2, a - 0x90000000)
        struct.pack_into(fmt, buf, o, v)


def modules_of(d):
    mods = {}
    a = d.w32(OS_MODULE_LIST)
    seen = set()
    while a and a not in seen:
        seen.add(a)
        mid, n, si = d.w32(a), d.w32(a + 12), d.w32(a + 16)
        mods[mid] = [(d.w32(si + 8 * i) & ~1) for i in range(min(n, 32))]
        mods["hdr%d" % mid] = a
        a = d.w32(a + 4)
    return mods


def apply_relocs(d, rel, h, secs, base, mods):
    mods = dict(mods)
    mods[h["id"]] = base
    imp = h["impoff"]
    for k in range(h["impsize"] // 8):
        mid, ro = be32(rel, imp + 8 * k), be32(rel, imp + 8 * k + 4)
        if mid == 0:
            tbase = None
        elif mid in mods:
            tbase = mods[mid]
        else:
            continue            # a module that is not loaded: its relocations stay unresolved
        sec = 0
        off = 0
        while True:
            delta, typ, tsec, add = struct.unpack_from(">HBBI", rel, ro)
            ro += 8
            off += delta
            if typ == 203:
                break
            if typ == 202:
                sec = tsec
                off = 0
                continue
            if typ == 201:
                continue
            sym = add if tbase is None else tbase[tsec] + add
            if sec >= len(base) or not base[sec]:
                raise SystemExit("reloc into an empty section %d" % sec)
            p = base[sec] + off
            if typ == 1:
                d.put(p, sym & 0xFFFFFFFF, ">I")
            elif typ == 2:
                v = d.w32(p)
                d.put(p, (v & 0xFC000003) | (sym & 0x03FFFFFC), ">I")
            elif typ == 3 or typ == 4:
                d.put(p, sym & 0xFFFF, ">H")
            elif typ == 5:
                d.put(p, (sym >> 16) & 0xFFFF, ">H")
            elif typ == 6:
                d.put(p, ((sym >> 16) + (1 if sym & 0x8000 else 0)) & 0xFFFF, ">H")
            elif typ == 7 or typ == 8 or typ == 9:
                v = d.w32(p)
                d.put(p, (v & 0xFFFF0003) | (sym & 0xFFFC), ">I")
            elif typ == 10:
                v = d.w32(p)
                d.put(p, (v & 0xFC000003) | ((sym - p) & 0x03FFFFFC), ">I")
            elif typ == 11:
                v = d.w32(p)
                d.put(p, (v & 0xFFFF0003) | ((sym - p) & 0xFFFC), ">I")
            else:
                raise SystemExit("relocation type %d at module %d section %d +0x%x" % (typ, mid, sec, off))


def layout(h, secs, start):
    """Section base addresses from `start` on, and the first free address after them."""
    cur = start
    base = []
    for off, ln, ex in secs:
        if ln == 0:
            base.append(0)
            continue
        al = max(h["bssalign"] if off == 0 else h["align"], 4)
        cur = (cur + al - 1) & ~(al - 1)
        base.append(cur)
        cur += ln
    return base, (cur + 31) & ~31


def unlink_overlapping(d, lo, hi):
    """Drop the modules whose sections overlap [lo, hi) from the module list; returns their ids."""
    gone = []
    prev = None
    a = d.w32(OS_MODULE_LIST)
    while a:
        nxt = d.w32(a + 4)
        mid, n, si = d.w32(a), d.w32(a + 12), d.w32(a + 16)
        hit = False
        for i in range(min(n, 32)):
            sa, sl = d.w32(si + 8 * i) & ~1, d.w32(si + 8 * i + 4)
            if sa and sl and sa < hi and sa + sl > lo:
                hit = True
        if hit:
            gone.append(mid)
            if prev is None:
                d.put(OS_MODULE_LIST, nxt, ">I")
            else:
                d.put(prev + 4, nxt, ">I")
            if nxt:
                d.put(nxt + 8, prev or 0, ">I")
        else:
            prev = a
        a = nxt
    return gone


def main():
    args = sys.argv[1:]
    at = None
    if "--at" in args:
        i = args.index("--at")
        at = int(args[i + 1], 16)
        del args[i:i + 2]
    if len(args) < 3:
        print(__doc__)
        return 1
    d = Dump(args[0])
    for path in args[2:]:
        rel = open(path, "rb").read()
        h, secs = parse_rel(rel)
        if h["id"] in modules_of(d):
            raise SystemExit("module id %d is already in the dump" % h["id"])
        start = at if at else 0x90000000 + len(d.m2)
        base, end = layout(h, secs, start)
        hdr = end
        sit = hdr + 0x80
        end = sit + 8 * len(secs)
        if at:
            gone = unlink_overlapping(d, start, end)
            print("replaced modules", gone)
        mods = modules_of(d)
        for i, (off, ln, ex) in enumerate(secs):
            if ln and off:
                d.write(base[i], rel[off:off + ln])
            elif ln:
                d.write(base[i], b"\0" * ln)
        d.write(hdr, b"\0" * 0x80)
        for i, (off, ln, ex) in enumerate(secs):
            d.write(sit + 8 * i, struct.pack(">II", base[i] | ex, ln))
        apply_relocs(d, rel, h, secs, base, mods)
        last = None
        a = d.w32(OS_MODULE_LIST)
        while a:
            last = a
            a = d.w32(a + 4)
        d.put(hdr, h["id"], ">I")
        d.put(hdr + 8, last or 0, ">I")
        d.put(hdr + 12, len(secs), ">I")
        d.put(hdr + 16, sit, ">I")
        d.put(hdr + 0x1C, h["version"], ">I")
        d.put(hdr + 0x20, 0x52454C49, ">I")     # 'RELI': brawl_lift.py drops the map's names inside this module
        if last:
            d.put(last + 4, hdr, ">I")
        else:
            d.put(OS_MODULE_LIST, hdr, ">I")
        print("module %d (%s): header %08x, sections %s" % (
            h["id"], path.split("/")[-1], hdr, " ".join("%d:%08x:%x" % (i, base[i], secs[i][1]) for i in range(len(secs)) if base[i])))
    open(args[1] + ".mem1", "wb").write(d.m1)
    open(args[1] + ".mem2", "wb").write(d.m2)
    return 0


if __name__ == "__main__":
    sys.exit(main())
