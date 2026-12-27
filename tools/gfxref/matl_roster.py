"""The roster's fighter materials by shader label and flags (research/ultimate/graphics.md, PB-GFX-FIGHTER2).
usage: matl_roster.py DIR [--fighter NAME]   (DIR holds <fighter>.numatb: `ultx extract data.arc fighter/<name>/model/body/c00/model.numatb`)
Reads each MATL (the layout of engine/games/ultimate/ult_mdl.c ult_matl_parse: entries at 0x18, 32 bytes each; attributes 24 bytes: id, value
pointer, type) and prints
  - per shader label (SFX_PBS_<flags>_<pass>): materials, fighters, and the materials with CustomBoolean1 = 0 / 1 / absent (the game's program then
    ignores PRM.a: F0 is the constant 0.034; claim ult.shader.fighter-flags)
  - the materials and fighters with each flag off: CustomBoolean1 (PRM.a not the specular), 3 (no reflection cube), 4 (no direct specular)
  - with --fighter: that fighter's materials (label, shader, booleans, CustomVector30 / 11 / 14 / 8 when set).
The shader label names the game's fragment program (the table in graphics.md maps label -> program hash); the roster counts are by label, over the
body model's c00 materials (the Miis have no such model here)."""
import sys, os, struct, glob, collections


def le(b, o, n):
    return int.from_bytes(b[o:o + n], 'little')


def cstr(b, o):
    e = b.index(b'\0', o)
    return b[o:e].decode('latin1')


def parse(path):
    d = open(path, 'rb').read()
    assert d[0x10:0x14] == b'LTAM', path
    p = 0x18
    ep = p + le(d, p, 8)
    ne = le(d, p + 8, 8)
    out = []
    for i in range(ne):
        e = ep + 32 * i
        label = cstr(d, e + le(d, e, 8))
        shader = cstr(d, e + 24 + le(d, e + 24, 8))
        ap = e + 8 + le(d, e + 8, 8)
        na = le(d, e + 16, 8)
        bools, vecs, floats = {}, {}, {}
        for k in range(na):
            a = ap + 24 * k
            pid, vp, ty = le(d, a, 8), a + 8 + le(d, a + 8, 8), le(d, a + 16, 8)
            if ty == 2 and 232 <= pid <= 244:
                bools[pid - 232] = int(le(d, vp, 4) != 0)
            elif ty == 5 and (152 <= pid <= 171 or 315 <= pid <= 342):
                v = struct.unpack('<4f', d[vp:vp + 16])
                vecs[pid - 152 if pid <= 171 else pid - 315 + 20] = v
            elif ty == 1 and 192 <= pid <= 211:
                floats[pid - 192] = struct.unpack('<f', d[vp:vp + 4])[0]
        out.append(dict(label=label, shader=shader, bools=bools, vecs=vecs, floats=floats))
    return out


def main():
    a = sys.argv[1:]
    files = sorted(glob.glob(os.path.join(a[0], '*.numatb')))
    only = a[a.index('--fighter') + 1] if '--fighter' in a else None
    by = collections.defaultdict(lambda: dict(n=0, fighters=set(), b1_0=0, b1_1=0, b1_none=0))
    off = {b: [0, set()] for b in (1, 3, 4)}
    total = 0
    for f in files:
        name = os.path.basename(f)[:-7]
        for m in parse(f):
            total += 1
            r = by[m['shader']]
            r['n'] += 1
            r['fighters'].add(name)
            b1 = m['bools'].get(1)
            r['b1_0' if b1 == 0 else 'b1_1' if b1 == 1 else 'b1_none'] += 1
            for b in off:
                if m['bools'].get(b) == 0:
                    off[b][0] += 1
                    off[b][1].add(name)
            if only == name:
                print('%-34s %-44s bools %s %s' % (m['label'][:34], m['shader'], ' '.join('%d:%d' % kv for kv in sorted(m['bools'].items())),
                      ' '.join('cv%d=%s' % (k, ','.join('%.3g' % x for x in v)) for k, v in sorted(m['vecs'].items()) if k in (8, 11, 14, 30))))
    print('%-44s %5s %5s %6s %6s %6s' % ('shader label', 'mats', 'ftrs', 'b1=0', 'b1=1', 'b1 n/a'))
    for k, r in sorted(by.items(), key=lambda kv: -kv[1]['n']):
        print('%-44s %5d %5d %6d %6d %6d' % (k, r['n'], len(r['fighters']), r['b1_0'], r['b1_1'], r['b1_none']))
    print('\n%d materials of %d fighters; with a boolean off: %s' % (total, len(files), '; '.join(
        'CustomBoolean%d=0: %d materials in %d fighters' % (b, n, len(s)) for b, (n, s) in off.items())))


if __name__ == '__main__':
    main()
