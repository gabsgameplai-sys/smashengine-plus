import struct, sys, collections
# usage: cbf.py LOG FS_HASH FRAME [idx list for c9 | c10 ranges]  : fragment (s=4) constant buffers of the draws using FS_HASH at FRAME
# prints, per draw (n=index count), buffer 9 words 0..N and buffer 10 words listed
log, fs, frame = sys.argv[1], sys.argv[2], int(sys.argv[3])
c9n = int(sys.argv[4]) if len(sys.argv) > 4 else 40
c10 = [int(x) for x in sys.argv[5].split(',')] if len(sys.argv) > 5 else [212, 213]
cur = None
for l in open(log):
    if l.startswith('CBFS'):
        p = l.split()
        cur = (p[1], p[2]) if p[1] == fs else None
        continue
    if cur and l.startswith('CB '):
        h, w = l.split(':', 1)
        t = h.split()
        f, s, i = int(t[1][2:]), int(t[2][2:]), int(t[3][2:])
        if f != frame or s != 4:
            continue
        v = [int(x, 16) for x in w.split()]
        fl = [struct.unpack('<f', struct.pack('<I', x))[0] for x in v]
        if i == 9:
            print(cur[1], 'c9 floats:', ' '.join('%d:%.4g' % (k, fl[k]) for k in range(min(c9n, len(fl))) if v[k] != 0))
        if i == 10:
            print(cur[1], 'c10:', ' '.join('%d:%.4g' % (k, fl[k]) for k in c10))
