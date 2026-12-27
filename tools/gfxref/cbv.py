import struct, sys
# usage: cbv.py LOG FS_HASH FRAME N_INDEX STAGE BUF WORDS  : print words (comma list or a-b ranges) of buffer BUF (stage 0 vertex / 4 fragment) for the draw using FS_HASH with n=N_INDEX
log, fs, frame, n, stage, buf = sys.argv[1], sys.argv[2], int(sys.argv[3]), sys.argv[4], int(sys.argv[5]), int(sys.argv[6])
words = []
for t in sys.argv[7].split(','):
    if '-' in t:
        a, b = t.split('-')
        words += list(range(int(a), int(b) + 1))
    else:
        words.append(int(t))
cur = False
for l in open(log):
    if l.startswith('CBFS'):
        p = l.split()
        cur = p[1] == fs and (n == '*' or p[2] == 'n=' + n)
        continue
    if cur and l.startswith('CB '):
        h, w = l.split(':', 1)
        t = h.split()
        f, s, i = int(t[1][2:]), int(t[2][2:]), int(t[3][2:])
        if f != frame or s != stage or i != buf:
            continue
        v = [int(x, 16) for x in w.split()]
        print('c%d[%s]' % (buf, 's%d' % stage), ' '.join('%d:%.5g' % (k, struct.unpack('<f', struct.pack('<I', v[k]))[0]) for k in words if k < len(v)))
