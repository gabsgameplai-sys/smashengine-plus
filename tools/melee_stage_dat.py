#!/usr/bin/env python3
"""Melee stage .dat explorer (research only: prints what melee_stage.c / melee_ground.c read).

    tools/melee_stage_dat.py FILE roots
    tools/melee_stage_dat.py FILE coll [lines]    # MapCollData: collision joints, ranges, (every line)
    tools/melee_stage_dat.py FILE maphead         # map_head: general points, map GObjs (GrJoint lists)
    tools/melee_stage_dat.py FILE tree GOBJ       # a map GObj's HSD_Joint tree (depth-first, SRT, flags)
    tools/melee_stage_dat.py FILE anim GOBJ [N]   # its animation N's AObjs (end frame, FObj track types)
    tools/melee_stage_dat.py FILE words ROOT N [OFF]

FILE is a disc file (GrIz.dat, GrPs1.dat, ...) read from $MELEE_ISO (default
$SM_GAMEDATA_DIR/melee_usa.iso). Pointers are not relocated: a null reads 0 or -1.
"""
import os
import struct
import sys

ISO = os.environ.get('MELEE_ISO', os.path.expandvars('$SM_GAMEDATA_DIR/melee_usa.iso'))


def u32(b, o): return struct.unpack('>I', b[o:o + 4])[0]
def s32(b, o): return struct.unpack('>i', b[o:o + 4])[0]
def u16(b, o): return struct.unpack('>H', b[o:o + 2])[0]
def s16(b, o): return struct.unpack('>h', b[o:o + 2])[0]
def f32(b, o): return struct.unpack('>f', b[o:o + 4])[0]


def iso_files():
    iso = open(ISO, 'rb')
    iso.seek(0x424)
    fst_off, fst_size = struct.unpack('>II', iso.read(8))
    iso.seek(fst_off)
    fst = iso.read(fst_size)
    n = u32(fst, 8)
    strtab = fst[n * 12:]
    files = {}
    for i in range(1, n):
        e = fst[i * 12:i * 12 + 12]
        no = struct.unpack('>I', b'\0' + e[1:4])[0]
        name = strtab[no:strtab.index(b'\0', no)].decode()
        if not e[0]:
            files[name] = (u32(e, 4), u32(e, 8))
    return iso, files


class Dat:
    def __init__(self, name):
        iso, files = iso_files()
        off, size = files[name]
        iso.seek(off)
        dat = iso.read(size)
        data_size, reloc_n, root_n, ext_n = u32(dat, 4), u32(dat, 8), u32(dat, 12), u32(dat, 16)
        self.d = dat[0x20:0x20 + data_size]
        roots_off = 0x20 + data_size + reloc_n * 4
        str_off = roots_off + (root_n + ext_n) * 8
        self.roots = {}
        for r in range(root_n):
            o = u32(dat, roots_off + 8 * r)
            so = u32(dat, roots_off + 8 * r + 4)
            nm = dat[str_off + so:dat.index(b'\0', str_off + so)].decode()
            self.roots[nm] = o

    def u32(self, o): return u32(self.d, o)
    def s32(self, o): return s32(self.d, o)
    def s16(self, o): return s16(self.d, o)
    def u16(self, o): return u16(self.d, o)
    def f32(self, o): return f32(self.d, o)


def joint_walk(dat, j, parent=-1, out=None, depth=0):
    """Depth-first over HSD_Joint (child +8, next +C): list of (addr, parent, depth)."""
    if out is None: out = []
    while j:
        me = len(out)
        out.append((j, parent, depth))
        flags = dat.u32(j + 4)
        child = dat.u32(j + 8)
        if child and not (flags & 0x1000):
            joint_walk(dat, child, me, out, depth + 1)
        j = dat.u32(j + 0xC)
    return out


def main():
    dat = Dat(sys.argv[1])
    cmd = sys.argv[2]
    if cmd == 'roots':
        for k, v in dat.roots.items(): print(hex(v), k)
    elif cmd == 'coll':
        c = dat.roots['coll_data']
        verts, nv, lines, nl = dat.u32(c), dat.s32(c + 4), dat.u32(c + 8), dat.s32(c + 12)
        print('verts', nv, 'lines', nl, 'ranges', [(dat.s16(c + 0x10 + 4 * g), dat.s16(c + 0x12 + 4 * g)) for g in range(5)])
        joints, nj = dat.u32(c + 0x24), dat.s32(c + 0x28)
        print('joints', nj)
        for i in range(nj):
            j = joints + 0x28 * i
            r = [(dat.s16(j + 4 * g), dat.s16(j + 2 + 4 * g)) for g in range(5)]
            b = [dat.f32(j + 0x14 + 4 * k) for k in range(4)]
            print(' joint %d ranges F%s C%s R%s L%s D%s bounds %s vtx %d+%d' % (i, r[0], r[1], r[2], r[3], r[4],
                  ['%.1f' % x for x in b], dat.s16(j + 0x24), dat.s16(j + 0x26)))
        if len(sys.argv) > 3:
            for l in range(nl):
                m = lines + 0x10 * l
                v0, v1 = dat.u16(m), dat.u16(m + 2)
                p0 = (dat.f32(verts + 8 * v0), dat.f32(verts + 8 * v0 + 4))
                p1 = (dat.f32(verts + 8 * v1), dat.f32(verts + 8 * v1 + 4))
                print('  line %3d v%d-%d (%.2f,%.2f)-(%.2f,%.2f) links %d %d %d %d hi %04x lo %04x' % (
                    l, v0, v1, *p0, *p1, dat.s16(m + 4), dat.s16(m + 6), dat.s16(m + 8), dat.s16(m + 10),
                    dat.u16(m + 12), dat.u16(m + 14)))
    elif cmd == 'maphead':
        h = dat.roots['map_head']
        ents, n = dat.u32(h), dat.s32(h + 4)
        print('general point entries', n)
        for i in range(n):
            e = ents + 12 * i
            jt, pairs, np_ = dat.u32(e), dat.u32(e + 4), dat.s32(e + 8)
            ids = [(dat.s16(pairs + 4 * k), dat.s16(pairs + 4 * k + 2)) for k in range(np_)]
            print(' entry %d joint %x pairs %s' % (i, jt, ids))
        g, ng = dat.u32(h + 8), dat.s32(h + 0xC)
        print('gobjs', ng)
        for i in range(ng):
            e = g + 0x34 * i
            jl, nj = dat.u32(e + 0x20), dat.s32(e + 0x24)
            gj = [(dat.s16(jl + 6 * k), dat.s16(jl + 6 * k + 2), dat.s16(jl + 6 * k + 4)) for k in range(nj)]
            print(' gobj %d joint %x anim %x matanim %x shapeanim %x grjoints %s' % (
                i, dat.u32(e), dat.u32(e + 4), dat.u32(e + 8), dat.u32(e + 0xC), gj))
        for k in range(0x10, 0x30, 8):
            print(' map_head+%x: %x %d' % (k, dat.u32(h + k), dat.s32(h + k + 4)))
    elif cmd == 'tree':
        h = dat.roots['map_head']
        g = dat.u32(h + 8) + 0x34 * int(sys.argv[3])
        root = dat.u32(g)
        for i, (j, p, depth) in enumerate(joint_walk(dat, root)):
            fl = dat.u32(j + 4)
            r = [dat.f32(j + 0x14 + 4 * k) for k in range(3)]
            s = [dat.f32(j + 0x20 + 4 * k) for k in range(3)]
            t = [dat.f32(j + 0x2C + 4 * k) for k in range(3)]
            print('%3d %s p%-3d fl %08x R(%.3f %.3f %.3f) S(%.3f %.3f %.3f) T(%.3f %.3f %.3f) dobj %x' % (
                i, '  ' * depth, p, fl, *r, *s, *t, dat.u32(j + 0x10)))
    elif cmd == 'words':
        base = dat.roots[sys.argv[3]] + (int(sys.argv[5], 16) if len(sys.argv) > 5 else 0)
        for i in range(int(sys.argv[4])):
            o = base + 4 * i
            print('x%02X %-12g 0x%08x s16:%d,%d' % (4 * i, dat.f32(o), dat.u32(o), dat.s16(o), dat.s16(o + 2)))


def animjoint_walk(dat, a, out=None):
    if out is None: out = []
    while a:
        out.append(a)
        c = dat.u32(a)
        if c: animjoint_walk(dat, c, out)
        a = dat.u32(a + 4)
    return out


def anim_cmd():
    dat = Dat(sys.argv[1])
    h = dat.roots['map_head']
    g = dat.u32(h + 8) + 0x34 * int(sys.argv[3])
    ajs = dat.u32(g + 4)
    x28 = dat.u32(g + 0x28)
    k = int(sys.argv[4]) if len(sys.argv) > 4 else 0
    aj = dat.u32(ajs + 4 * k)
    print('anim %d at %x loopflag %s' % (k, aj, dat.d[x28 + k] if x28 else None))
    for i, a in enumerate(animjoint_walk(dat, aj)):
        ad = dat.u32(a + 8)
        if not ad: continue
        fl, end, fo = dat.u32(ad), dat.f32(ad + 4), dat.u32(ad + 8)
        types = []
        while fo:
            types.append('%d(len%d,sf%g)' % (dat.d[fo + 0xC], dat.u32(fo + 4), dat.f32(fo + 8)))
            fo = dat.u32(fo)
        print(' joint %d aobj flags %08x end %g tracks %s' % (i, fl, end, ' '.join(types)))


if __name__ == '__main__':
    if sys.argv[2] == 'anim':
        anim_cmd()
    else:
        main()
