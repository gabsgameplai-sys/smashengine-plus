#!/usr/bin/env python3
"""find_hash.py NAME|0xHASH40 ... : sites in the 13.0.2 main image (the flat dump, NOTES.md) that build
a hash40 constant in a register (mov #lo16; movk #mid16, lsl 16; movk #hi8, lsl 32, in any order
within 6 instructions): where the executable reads a param or names a motion by hash. Research helper
(numpy; probe-build/switch/venv)."""
import os
import sys
import zlib

import numpy as np

IMG = os.path.expanduser('~/emulator_codebases/dumps/ultimate_13.0.2/main.bin')
TEXT_END = 0x039C7A90


def h40(s):
    return (len(s) << 32) | zlib.crc32(s.encode())


def main():
    w = np.frombuffer(open(IMG, 'rb').read()[:TEXT_END], dtype='<u4')
    for arg in sys.argv[1:]:
        h = int(arg, 16) if arg.startswith('0x') else h40(arg)
        lo, mid, hi = h & 0xFFFF, (h >> 16) & 0xFFFF, (h >> 32) & 0xFF
        # movk xd, #mid, lsl #16: 0xF2A00000 | mid << 5 | rd
        mk = (w & 0xFFFFFFE0) == (0xF2A00000 | (mid << 5))
        sites = []
        for i in np.nonzero(mk)[0]:
            rd = int(w[i]) & 31
            ok_lo = ok_hi = False
            for j in range(max(0, i - 6), min(len(w), i + 7)):
                x = int(w[j])
                if (x & 0x1F) != rd:
                    continue
                if (x & 0xFFE00000) in (0xD2800000, 0x52800000) and ((x >> 5) & 0xFFFF) == lo and (x >> 21) & 3 == 0:
                    ok_lo = True
                if (x & 0xFFE00000) == 0xF2C00000 and ((x >> 5) & 0xFFFF) == hi:
                    ok_hi = True
            if ok_lo and ok_hi:
                sites.append(i * 4)
        print('%s %#x: %s' % (arg, h, ' '.join('%X' % s for s in sites[:40])))


if __name__ == '__main__':
    main()
