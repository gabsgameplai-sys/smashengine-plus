#!/usr/bin/env python3
"""Reader for the filtered Eden draw log (fd_fifo_filter.py). Yields frames: {f, clk, draws:[{kv..., cb:{(stage,idx):id}, va:[...]}], cam}.
CB contents are in Log.cb[id] (list of u32)."""
import gzip, struct, re, sys, pickle, os
KV = re.compile(r'(\w+)=(\S+)')


def f32(x):
    return struct.unpack('<f', struct.pack('<I', x))[0]


class Log:
    def __init__(self, path, want_fs=None, keep_va=False):
        self.cb = {}
        self.frames = {}
        cur = None
        last_d = {}
        op = gzip.open if path.endswith('.gz') else open
        for l in op(path, 'rt', errors='replace'):
            c = l[:2]
            if c == 'D ':
                kv = dict(KV.findall(l))
                f = int(kv['f'])
                fr = self.frames.setdefault(f, {'f': f, 'clk': None, 'draws': [], 'cam': None})
                kv['fs'] = kv.get('fs', '0')
                kv['cb'] = {}
                kv['raw'] = l if want_fs is None else None
                fr['draws'].append(kv)
                cur = kv
            elif c == 'K ':
                kv = dict(KV.findall(l))
                self.frames.setdefault(int(kv['f']), {'f': int(kv['f']), 'clk': None, 'draws': [], 'cam': None})['clk'] = float(kv['clk'])
            elif l.startswith('CAM'):
                h, w = l.split(':', 1)
                f = int(h.split('=')[1])
                self.frames.setdefault(f, {'f': f, 'clk': None, 'draws': [], 'cam': None})['cam'] = [f32(int(x, 16)) for x in w.split()]
            elif l.startswith('CBR '):
                t = l.split()
                if cur is not None:
                    cur['cb'][(int(t[2][2:]), int(t[3][2:]))] = int(t[5][1:])
            elif l.startswith('CB '):
                h, w = l.split(':', 1)
                t = h.split()
                i = int(t[5][1:])
                self.cb[i] = w
                if cur is not None:
                    cur['cb'][(int(t[2][2:]), int(t[3][2:]))] = i
            elif keep_va and l.startswith('VA ') and cur is not None:
                cur.setdefault('va', []).append(l)

    def words(self, i):
        w = self.cb[i]
        if isinstance(w, str):
            w = self.cb[i] = [int(x, 16) for x in w.split()]
        return w

    def fl(self, i):
        return [f32(x) for x in self.words(i)]

    def tick0(self):
        """frame of match tick 0 from the scene clock lines (median of f - 60 clk)."""
        v = sorted(f - 60 * fr['clk'] for f, fr in self.frames.items() if fr['clk'] is not None and fr['clk'] > 1)
        return v[len(v) // 2] if v else None


def load(path):
    pk = path + '.fd.pkl'
    if os.path.exists(pk) and os.path.getmtime(pk) > os.path.getmtime(path):
        return pickle.load(open(pk, 'rb'))
    L = Log(path)
    pickle.dump(L, open(pk, 'wb'))
    return L


if __name__ == '__main__':
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import fd_dl as dl
    L = dl.load(sys.argv[1])
    fs = sorted(L.frames)
    print('frames', len(fs), fs[0], fs[-1], 'cbs', len(L.cb), 'tick0', L.tick0())
