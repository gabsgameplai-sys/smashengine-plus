#!/usr/bin/env python3
# tools/ult_effrec.py FILE SETSUBSTR [EMITTER] [offsets...]  (effects round 7)
# The non-zero words (floats where they look like floats) of 0x700..0xA00 of the emitter records of the sets whose name contains SETSUBSTR, from
# `build-fe/ulteffecttool PKG raw > FILE` (every record as hex words). With offsets (hex): just those words. For reading the record layout
# statistically over a package (e.g. the 0x808 values of ef_common: 0 x 323, 9 x 196, 10 x 168). Set names there are the internal ones
# (P_CmnHitNormalS, P_CmnHitNormalShockWave, P_CmnAttackImpact), not the handles'.
import sys, struct, re
f = sys.argv[1]
setp = sys.argv[2]
em = sys.argv[3] if len(sys.argv) > 3 and sys.argv[3] != "-" else None
offs = [int(x, 16) for x in sys.argv[4:]]


def fl(w):
    return struct.unpack("<f", struct.pack("<I", w))[0]


for ln in open(f):
    p = ln.split()
    if setp not in p[0]:
        continue
    if em and p[1] != em:
        continue
    w = [int(x, 16) for x in p[2:]]
    if offs:
        print(p[0], p[1], " ".join("%x:%s" % (o, ("%g" % fl(w[o // 4])) if (w[o // 4] > 0x30000000 or w[o // 4] == 0) and w[o // 4] != 0 else "%d" % w[o // 4]) for o in offs))
    else:
        out = []
        for i in range(0x700 // 4, min(len(w), 0xA00 // 4)):
            if w[i] and w[i] != 0xFFFFFFFF:
                v = w[i]
                out.append("%x:%s" % (i * 4, ("%.4g" % fl(v)) if 0x20000000 < v < 0xE0000000 and v & 0xFFFF0000 else "%d" % v if v < 100000 else hex(v)))
        print(p[0], p[1], " ".join(out))
