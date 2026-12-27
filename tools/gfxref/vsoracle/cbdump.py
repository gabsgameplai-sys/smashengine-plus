import sys, struct
# cbdump.py LOG FS [FRAME|*] [BUFS e.g. 0.10,0.9,4.10] [MAXW]: per matching draw, the VA lines (instance 0 only) and the listed buffers as floats
log, fs = sys.argv[1], sys.argv[2]
fr = sys.argv[3] if len(sys.argv) > 3 else '*'
bufs = sys.argv[4].split(',') if len(sys.argv) > 4 else ['0.10']
maxw = int(sys.argv[5]) if len(sys.argv) > 5 else 64
cur = False
def fl(h):
    v = struct.unpack('<f', struct.pack('<I', int(h, 16)))[0]
    return ('%.4g' % v) if abs(v) < 1e7 and (v == 0 or abs(v) > 1e-6) else '0x' + h
for l in open(log, errors='replace'):
    if l.startswith('CBFS'):
        p = l.split()
        cur = p[1].startswith(fs)
        if cur: n = p[2]
        continue
    if not cur: continue
    if l.startswith('VA '):
        h, w = l.split(':', 1)
        t = dict(x.split('=') for x in h.split()[1:])
        if fr != '*' and t['f'] != fr: continue
        first = w.split('|')[0].split()
        print('  VA f=%s a=%s inst=%s:' % (t['f'], t['a'], t['inst']), ' '.join(fl(x) for x in first))
    elif l.startswith('CB '):
        h, w = l.split(':', 1)
        t = dict(x.split('=') for x in h.split()[1:])
        if fr != '*' and t['f'] != fr: continue
        key = '%s.%s' % (t['s'], t['i'])
        if key not in bufs: continue
        ws = w.split()[:maxw]
        print('  CB f=%s %s %s:' % (t['f'], n, key), ' '.join('%d:%s' % (k, fl(x)) for k, x in enumerate(ws) if x != '00000000'))
