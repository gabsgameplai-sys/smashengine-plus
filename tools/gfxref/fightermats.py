"""A fighter's draws in Eden's draw log, one row per material: fragment program, texture names, and the fragment constant buffers.
(research/ultimate/graphics.md, PB-GFX-MARIO.)

usage: fightermats.py LOG OURS.err [--frame F] [--c9 N] [--c10 a,b,c] [--c11 a,b,c] [--prefix mario]

LOG:      EDEN_DRAWLOG file taken with EDEN_DRAWLOG_DETAIL=1 or 2 (texture hashes) and EDEN_DRAWLOG_FS=<the fighter's fragment hashes>
          (the constant buffers; the hashes come from a first boot without it: the fighter's draws are the ones that bind its textures).
OURS.err: stderr of our app with SM_ULT_TEXHASH=1 SM_ULT_MATLOG= (empty: every mesh): TEXHASH lines name the bound textures,
          MAT / MATVEC lines give our material per mesh (index count) for the comparison with the game's buffer.
A game draw is matched to our mesh by (index count, texture hashes of its colour map). Prints, per draw of the frame: our mesh and material,
the fragment hash, the textures by file name, and c9 (the material's own buffer) as the nonzero floats, c10 and c11 (the scene's) at the words asked for.
"""
import re, struct, sys, collections


def f32(x):
    return struct.unpack('<f', struct.pack('<I', x))[0]


def parse_log(path, frame=None):
    """-> {frame: [draw dict]}; a draw has fs, n, textures [hash], and cb {(stage, index): [words]} when logged"""
    frames = collections.defaultdict(list)
    cur = None
    for l in open(path):
        if l.startswith('D '):
            m = dict(re.findall(r'(\w+)=(\S+)', l))
            if frame is not None and int(m['f']) != frame:
                cur = None
                continue
            d = {'f': int(m['f']), 'fs': m['fs'], 'vs': m['vs'], 'n': int(m['n']), 'tex': re.findall(r't\d+=\d+:\w+:\d+:\w+:(\w+)', l), 'cb': {}, 'line': l}
            frames[d['f']].append(d)
            cur = None
        elif l.startswith('CBFS'):
            p = l.split()
            cur = (p[1], int(p[2][2:]))
        elif cur and l.startswith('CB '):
            h, w = l.split(':', 1)
            t = h.split()
            f, s, i = int(t[1][2:]), int(t[2][2:]), int(t[3][2:])
            for d in reversed(frames[f]):
                if d['fs'] == cur[0] and d['n'] == cur[1] and (s, i) not in d['cb']:
                    d['cb'][(s, i)] = [int(x, 16) for x in w.split()]
                    break
    return frames


def parse_ours(path):
    texname, mats, vecs = {}, {}, collections.defaultdict(dict)
    for l in open(path, errors='replace'):
        if l.startswith('TEXHASH'):
            p = l.split()
            texname[p[1]] = p[2].split('/')[-1].replace('.nutexb', '')
        elif l.startswith('MAT '):
            p = l.split()
            nidx = int(re.search(r'nidx=(\d+)', l).group(1))
            mats.setdefault(nidx, []).append((p[1], p[2], re.search(r'shader=(\S+)', l).group(1)))
        elif l.startswith('MATVEC'):
            p = l.split()
            vecs[p[1]][p[2]] = [float(x) for x in p[3:]]
    return texname, mats, vecs


def main():
    a = sys.argv[1:]
    log, ours = a[0], a[1]
    opt = {'--frame': None, '--c9': '40', '--c10': '48,49,50,196,197,198,205', '--c11': '19,40,41,42,43,52,53,54,56,57,58,60,67,76,77,78,92,93,94,95,103,104,105,106', '--prefix': ''}
    for k in opt:
        if k in a:
            opt[k] = a[a.index(k) + 1]
    texname, mats, vecs = parse_ours(ours)
    frames = parse_log(log, int(opt['--frame']) if opt['--frame'] else None)
    f = int(opt['--frame']) if opt['--frame'] else max(frames)
    seen = set()
    for d in frames[f]:
        names = [texname.get(h) for h in d['tex']]
        if not any(n and opt['--prefix'] in n for n in names) or d['fs'] == '0' * 16:
            continue
        key = (d['fs'], d['n'], tuple(d['tex']))
        if key in seen:
            continue
        seen.add(key)
        cand = [m for m in mats.get(d['n'], [])]
        print('fs=%s n=%d  ours=%s' % (d['fs'], d['n'], ' | '.join('%s/%s' % (m[0].replace('_VIS_O_OBJShape', ''), m[1][:24]) for m in cand[:4])))
        print('   tex:', ' '.join(n for n in names if n))
        c9 = d['cb'].get((4, 9))
        if c9:
            fl = [f32(x) for x in c9]
            print('   c9:', ' '.join('%d:%.4g' % (k, fl[k]) for k in range(int(opt['--c9'])) if c9[k]))
            print('   c9 uint flags:', ' '.join('%d:%d' % (k, c9[k]) for k in (16, 17, 18, 19, 29, 30, 31) if c9[k] < 16))
        for nm, key2 in (('c10', (4, 10)), ('c11', (4, 11))):
            w = d['cb'].get(key2)
            if w:
                idx = [int(x) for x in opt['--' + nm].split(',')]
                print('   %s:' % nm, ' '.join('%d:%.5g' % (k, f32(w[k])) for k in idx if k < len(w)))
        for m in cand[:1]:
            v = vecs.get(m[1])
            if v:
                print('   our CVs:', ' '.join('%s=%s' % (k, ','.join('%.3g' % x for x in val)) for k, val in sorted(v.items()) if k in ('CV3', 'CV8', 'CV11', 'CV13', 'CV14', 'CV30', 'CV47', 'CF8', 'CF9')))


if __name__ == '__main__':
    main()
