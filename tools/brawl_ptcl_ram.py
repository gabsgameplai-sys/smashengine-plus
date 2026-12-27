#!/usr/bin/env python3
"""brawl_ptcl_ram.py: the game's live nw4r::ef particles in a Brawl RAM dump, by emitter name, to compare with ours (SM_PTCL_LOG).

    tools/brawl_ptcl_ram.py DUMP                 one line per emitter: its live particles' count and the first few (tick, size, colours)
    tools/brawl_ptcl_ram.py DUMP NAME... [-v]    those emitters' particles, one line each (-v: scale, rotation, position, velocity, axis, texture)

DUMP is a probe RAM dump prefix (DUMP.mem1 / DUMP.mem2: BRAWL_PROBE_DUMP="TICK:PATH", docs/porting/brawl.md step 4). Every REFF in RAM is
found by its block magic and name table (offsets from the table); a ParticleManager is a word at +0x24 equal to an emitter resource
(the emitter desc - 8), a Particle a word at +0xc8 equal to a manager. Particle fields (claim brawl.fx.ptcl-state-ram): +0x20 layer 1
first / second colour, +0x28 layer 2's, +0x30 size, +0x38 scale, +0x40 rotation, +0x88 texture 1, +0xa0 velocity, +0xac position,
+0xcc directional axis, +0xdc tick. Freed particles keep their manager word: a pile of identical last-tick entries (Marth's Suzi at
tick 5) is the free pool, not live particles. Reads the game's memory only; prints numbers, nothing of the dump is written.
"""
import struct
import sys
from collections import defaultdict


def main():
    args = [a for a in sys.argv[1:] if a != '-v']
    verbose = '-v' in sys.argv[1:]
    if not args:
        sys.exit(__doc__)
    dump, names = args[0], set(args[1:])
    m1 = open(dump + '.mem1', 'rb').read()
    m2 = open(dump + '.mem2', 'rb').read()
    mems = ((m1, 0x80000000), (m2, 0x90000000))

    def rd(a, n):
        for m, base in mems:
            if base <= a < base + len(m):
                return m[a - base:a - base + n]
        return b''

    def u32(a):
        b = rd(a, 4)
        return struct.unpack('>I', b)[0] if len(b) == 4 else None

    def u16(a):
        b = rd(a, 2)
        return struct.unpack('>H', b)[0] if len(b) == 2 else None

    def f32s(a, n):
        b = rd(a, 4 * n)
        return tuple(round(x, 3) for x in struct.unpack('>%df' % n, b)) if len(b) == 4 * n else ()

    res = {}   # emitter resource address -> (REFF name, emitter name)
    for m, base in mems:
        i = 0
        while True:
            i = m.find(b'REFF', i)
            if i < 0:
                break
            blk, i = base + i, i + 4
            for t in range(blk + 0x18, blk + 0x40, 2):
                tsz, n = u32(t), u16(t + 4)
                if not tsz or not n or not (0x40 < tsz < 0x200000) or n > 3000:
                    continue
                p, ents = t + 8, {}
                for _ in range(n):
                    ln = u16(p)
                    nm = rd(p + 2, ln) if ln and ln <= 64 else b''
                    if len(nm) != ln or not nm or nm[-1] != 0:
                        ents = None
                        break
                    ents[t + u32(p + 2 + ln)] = nm[:-1].decode('latin1')
                    p += 2 + ln + 8
                if ents:
                    fname = rd(blk + 0x16, min(u16(blk + 0x14) or 0, 40)).split(b'\0')[0].decode('latin1')
                    for r, nm in ents.items():
                        res[r] = (fname, nm)
                    break
    words = [(struct.unpack('>%dI' % (len(m) // 4), m), base) for m, base in mems]
    pms = {}
    for arr, base in words:
        for i, v in enumerate(arr):
            if v in res:
                pms[base + 4 * i - 0x24] = v
    out = defaultdict(list)
    for arr, base in words:
        for i, v in enumerate(arr):
            if v not in pms:
                continue
            p = base + 4 * i - 0xc8
            tick, size = u16(p + 0xdc), f32s(p + 0x30, 2)
            if tick is None or tick > 4000 or not size or not (0.0001 < abs(size[0]) < 10000):
                continue
            key = res[pms[v]]
            if names and key[1] not in names:
                continue
            c = rd(p + 0x20, 16)
            row = (tick, size, tuple(c[0:4]), tuple(c[4:8]))
            if verbose:
                row += (('scale', f32s(p + 0x38, 2)), ('rot', f32s(p + 0x40, 3)), ('pos', f32s(p + 0xac, 3)), ('vel', f32s(p + 0xa0, 3)),
                        ('axis', f32s(p + 0xcc, 3)), ('tex', hex(u32(p + 0x88) or 0)), ('at', hex(p)))
            out[key].append(row)
    for k in sorted(out):
        v = sorted(out[k], key=lambda r: r[0])
        if names:
            print('%s %s: %d' % (k[0], k[1], len(v)))
            for r in v:
                print('  ', *r)
        else:
            print(k[0], k[1], len(v), v[:3])


if __name__ == '__main__':
    main()
