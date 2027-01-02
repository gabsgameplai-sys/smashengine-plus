#!/usr/bin/env python3
"""Per-tick, per-draw comparison of EFFECT draws in world space: Eden's draw log (the game) against ours (docs/porting/ult-effects/drawdiff.md).

  fxdrawdiff.py extract RAW_EDEN_LOG --out ROWS.jsonl.gz [--fs-list FILE]
  fxdrawdiff.py world ROWS.jsonl.gz --vsdir DIR [--spv DIR]
  fxdrawdiff.py diff --game ROWS.jsonl.gz --ours OUR_DRAWLOG --texhash APP_LOG [--trace GAME.jsonl] [--from A --to B | --moves name:A-B,...]
                     [--shift 221] [--out REPORT.md] [--json FILE] [--ignore name,...]
  fxdrawdiff.py roster FILE.json ... [--out ROSTER.md]
  fxdrawdiff.py demo SCENARIO > DEMO          (a tests/ultimate input script as the app's SM_DEMO_SCRIPT lines; tools/gfxref/fxdrawrec.sh records both sides)
  fxdrawdiff.py selftest

The game side. `probes/switch/run_probe.py --headless --gpu --no-fast --eden-set Core/use_speed_limit=true --eden-set Core/speed_limit=25` with
EDEN_DRAWLOG=<raw> EDEN_DRAWLOG_EVERY=1 EDEN_DRAWLOG_DETAIL=1 EDEN_DRAWLOG_TFROM=<tick> EDEN_DRAWLOG_TTO=<tick> EDEN_DRAWLOG_FS=<the effect fragment
hashes> EDEN_DRAWLOG_NINST=32 EDEN_DRAWLOG_NVERT=96 (probes/switch/NOTES.md "Draw log"). An effect draw is one whose vertex stage binds the emitter
block (constant buffer 9, 2048 bytes) and the set block (buffer 10, 256 bytes): buffer 9 words 4..11 name the emitter, buffer 10 holds the set
colours (0..7), the emitter clock (8), the request size (13..15) and the set matrix (16..27). `extract` keeps only those draws (a raw log is
gigabytes) and names the fragment shaders of effect draws that were logged without buffers (add them to the list and record again). `world` runs
each draw's own vertex program (the SPIR-V Eden dumped, decompiled and built by tools/gfxref/vsoracle) on its logged buffers and attributes and
inverts the camera: world-space corners of up to 32 particles, or of a model's first vertices, and the program's outputs (the vertex colour).
The decompiled programs and binaries are game-derived: DIR may be inside or outside the repo.
The game drops rendered frames when the emulator is late, so a frame is not a tick: the tick of a frame is 60 x the scene clock (`K` lines; an effect that follows a moving fighter is at its place of that trace tick).

Ours. SM_DRAWLOG=<file> SM_DRAWLOG_EVERY=1 SM_DRAWLOG_FROM / _TO (ticks since GO) on a `--quick` run with SM_DEMO_SCRIPT (engine/render/drawlog.h):
`W` lines (the fighters) and `E` lines (each emitter's triangles in world space, tagged by the adapter with set, emitter, age, origin, textures).
`--texhash`: any app log with SM_ULT_TEXHASH=1 (names the game's bound textures by content hash, as fddiff.py does).

The diff pairs, per tick, game draws with ours by emitter name, then by the nearest world centre, and reports per emitter: lifetime (first / last
tick each side), centre distance, extent ratio, particle count, blend / depth state, colour; and what either side draws alone. `roster` groups
the discrepancies of several moves into classes. Nothing here reads game files; the inputs describe game data and may live inside or outside the repo.
"""
import argparse, collections, gzip, json, math, os, re, statistics, struct, subprocess, sys, threading

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fddiff   # the stage tool's parsers and classes (blend classes, texture fields)

HERE = os.path.dirname(os.path.abspath(__file__))


def fl(h):
    return struct.unpack('<f', struct.pack('<I', int(h, 16)))[0]


def words(hexs):
    return [hexs[i:i + 8] for i in range(0, len(hexs), 8)]


def opengz(path, mode='rt'):
    return gzip.open(path, mode) if path.endswith('.gz') else open(path, mode)


# ------------------------------------------------------------------------------------------------------------------------------ extract
def is_effect(cb):
    return '0.9:2048,' in cb and '0.10:256,' in cb


def extract(a):
    known = set()
    if a.fs_list and os.path.exists(a.fs_list):
        known = set(l.strip() for l in open(a.fs_list) if l.strip())
    out = opengz(a.out, 'wt')
    nd = ne = 0
    nocb = collections.Counter()
    cur = None

    def flush():
        nonlocal cur
        if cur is not None:
            out.write(json.dumps(cur, separators=(',', ':')) + '\n')
        cur = None

    block = False
    for line in open(a.raw, errors='replace'):
        c = line[0]
        if c == 'D' and line[1] == ' ':
            flush()
            block = False
            nd += 1
            m = re.search(r' cb=(\S+)', line)
            if not m or not is_effect(m.group(1)):
                continue
            d = dict(fddiff.KV.findall(line.split(' t0=')[0].split(' t4=')[0].split(' cb=')[0]))
            cur = {'f': int(d['f']), 'vsb': d['vsb'], 'fs': d['fs'], 'n': int(d['n']), 'idx': int(d['idx']), 'inst': int(d['inst']), 'dt': int(d['dt']),
                   'dw': int(d['dw']), 'df': d.get('df'), 'cull': d.get('cull'), 'cm': d.get('cm'), 'bl': d.get('bl'),
                   'tex': [[int(t[0]), int(t[2]), int(t[3]), t[5]] for t in fddiff.GTEX.findall(line)], 'va': [], 'cb': {}}
            ne += 1
        elif c == 'C' and line.startswith('CBFS'):
            block = cur is not None
        elif c == 'V' and line.startswith('VR ') and block:
            t = dict(x.split('=') for x in line.split()[1:])
            cur['vr'] = [int(t['first']), int(t['count'])]
        elif c == 'V' and line.startswith('VA ') and block:
            h, w = line.split(':', 1)
            t = dict(x.split('=') for x in h.split()[1:])
            cur['va'].append({'a': int(t['a']), 'inst': int(t['inst']), 'size': int(t['size']), 'type': int(t['type']),
                              'r': [''.join(r.split()) for r in w.split('|') if r.strip()]})
        elif c == 'C' and line.startswith('CB ') and block:
            h, w = line.split(':', 1)
            t = dict(x.split('=') for x in h.split()[1:])
            if t['s'] not in ('0', '4'):
                continue
            ws = w.split()
            while ws and ws[-1] == '00000000':
                ws.pop()
            cur['cb']['%s.%s' % (t['s'], t['i'])] = ''.join(ws)
        elif c == 'K':
            d = dict(fddiff.KV.findall(line))
            out.write(json.dumps({'K': int(d['f']), 'clk': float(d['clk'])}) + '\n')
        if c == 'D' and cur is not None and cur['fs'] not in known and known:
            nocb[cur['fs']] += 1
    flush()
    out.close()
    print('extract: %d draws, %d effect draws -> %s' % (nd, ne, a.out))
    if not known:
        fs = collections.Counter()
        for r in rows_of(a.out):
            if 'K' not in r and not r['cb']:
                fs[r['fs']] += 1
        nocb = fs
    if nocb:
        print('NEWFS ' + ','.join(sorted(nocb)))
        print('  (effect draws logged without constant buffers: %s; add the hashes to EDEN_DRAWLOG_FS and record again)' %
              ', '.join('%s x%d' % (k[:8], v) for k, v in nocb.most_common()))
    return 0


def rows_of(path):
    with opengz(path) as f:
        for line in f:
            yield json.loads(line)


# ------------------------------------------------------------------------------------------------------------------------------ world
def half(h):
    return struct.unpack('<e', struct.pack('<H', h))[0]


def decode_attr(rec, size, typ):
    """One vertex attribute record (four little-endian words as hex) -> 4 floats. Maxwell's size / type enums (the sizes the effect programs use)."""
    raw = b''.join(struct.pack('<I', int(rec[i:i + 8], 16)) for i in range(0, min(len(rec), 32), 8)).ljust(16, b'\0')
    comps = {1: (4, 32), 2: (3, 32), 4: (2, 32), 0x12: (1, 32), 3: (4, 16), 5: (3, 16), 0xF: (2, 16), 0x1B: (1, 16), 0xA: (4, 8), 0x13: (3, 8),
             0x18: (2, 8), 0x1D: (1, 8)}.get(size, (4, 32))
    n, bits = comps
    v = []
    for k in range(n):
        if bits == 32:
            u = struct.unpack_from('<I', raw, 4 * k)[0]
            v.append(struct.unpack_from('<f', raw, 4 * k)[0] if typ == 7 else (struct.unpack_from('<i', raw, 4 * k)[0] if typ in (1, 3, 6) else u))
        elif bits == 16:
            u = struct.unpack_from('<H', raw, 2 * k)[0]
            s = struct.unpack_from('<h', raw, 2 * k)[0]
            v.append(half(u) if typ == 7 else s / 32767.0 if typ == 1 else u / 65535.0 if typ == 2 else float(s if typ in (3, 6) else u))
        else:
            u = raw[k]
            s = struct.unpack_from('<b', raw, k)[0]
            v.append(s / 127.0 if typ == 1 else u / 255.0 if typ == 2 else float(s if typ in (3, 6) else u))
    v = [float(x) for x in v] + [0.0, 0.0, 0.0, 1.0][len(v):]
    return v[:4]


def inv4(M):
    n = 4
    A = [list(M[i]) + [1.0 if i == j else 0.0 for j in range(n)] for i in range(n)]
    for c in range(n):
        p = max(range(c, n), key=lambda r: abs(A[r][c]))
        if abs(A[p][c]) < 1e-12:
            return None
        A[c], A[p] = A[p], A[c]
        d = A[c][c]
        A[c] = [x / d for x in A[c]]
        for r in range(n):
            if r != c and A[r][c]:
                f = A[r][c]
                A[r] = [x - f * y for x, y in zip(A[r], A[c])]
    return [row[n:] for row in A]


def build_vs(vsb, vsdir, spvdir):
    """The draw's vertex program as a binary (tools/gfxref/vsoracle): DIR/<hash>.bin and the constant buffers it reads. None when it cannot be built."""
    binp, cpp = os.path.join(vsdir, vsb + '.bin'), os.path.join(vsdir, vsb + '.cpp')
    if not os.path.exists(binp):
        spv = next((q for q in (os.path.join(os.path.expanduser(x), '01006a800016e000_%s.spv' % vsb) for x in spvdir.split(',')) if os.path.exists(q)), None)
        if not spv:
            return None, None
        glsl = os.path.join(vsdir, vsb + '.glsl')
        H = os.path.join(HERE, 'vsoracle')
        try:
            with open(glsl, 'w') as f:
                subprocess.run(['spirv-cross', '--vulkan-semantics', spv], stdout=f, check=True)
            subprocess.run([sys.executable, os.path.join(H, 'glsl2c.py'), glsl, cpp], check=True)
            subprocess.run(['c++', '-O1', '-std=c++17', '-w', '-I' + H, '-o', binp, os.path.join(H, 'harness.cpp'), cpp], check=True)
        except (subprocess.CalledProcessError, OSError) as e:
            print('world: cannot build %s: %s' % (vsb, e), file=sys.stderr)
            return None, None
    cbs = sorted(set(int(m) for m in re.findall(r'CB\[(\d+)\]', open(cpp).read())))
    return binp, cbs


def draw_input(r, cbs, last, maxinst, maxvert):
    """The harness lines of one draw: the buffers its program reads (only those that changed), then instance x vertex evaluations. Returns (lines, n instances, n vertices)."""
    L = []
    for i in cbs:
        h = r['cb'].get('0.%d' % i, '')
        if last.get(i) != h:
            last[i] = h
            L.append('CB %d %s' % (i, ' '.join(words(h))))
    inst = [v for v in r['va'] if v['inst']]
    perv = [v for v in r['va'] if not v['inst']]
    ni = max(1, min(r['inst'] or 1, maxinst, min([len(v['r']) for v in inst] or [1])))
    if perv:   # (the records are the draw's own vertices, spread over its range: the `VR` line)
        nv = max(1, min(maxvert if ni == 1 else 24, min(len(v['r']) for v in perv)))
        if 'vr' not in r:   # (a log from before the range line: the records may run past the model)
            nv = min(nv, r['n'] if not r['idx'] else max(3, r['n'] * 2 // 3))
    else:
        nv = min(r['n'], 4) if r['n'] <= 4 else min(r['n'], maxvert)
    for i in range(ni):
        for v in inst:
            L.append('A %d %s' % (v['a'], ' '.join('%.9g' % x for x in decode_attr(v['r'][i], v['size'], v['type']))))
        # (several instances: 24 of the logged vertices each, taken across the whole logged range. The first 24 are the first quarter of the model: a second
        # particle's flash star then read a fifth of its extent, a `size-big` row that was the tool's: SYS_FLAME impactflash1)
        nrec = min(len(v['r']) for v in perv) if perv else nv
        for k in range(nv):
            L.append('X %d %d' % (k, i))
            for v in perv:
                L.append('V %d %s' % (v['a'], ' '.join('%.9g' % x for x in decode_attr(v['r'][k * nrec // nv if ni > 1 else k], v['size'], v['type']))))
            L.append('E')
    return L, ni, nv


def world_of(r, pts, ni, nv):
    """pts: ni x nv evaluated vertices [(clip4, outs)] -> the draw's world geometry."""
    c8 = [fl(x) for x in words(r['cb'].get('0.8', ''))]
    c8 += [0.0] * (48 - len(c8))
    inv = inv4([c8[32 + 4 * k: 36 + 4 * k] for k in range(4)])
    if inv is None:
        return None
    W = []
    for clip, _ in pts:
        w = [sum(inv[a][b] * clip[b] for b in range(4)) for a in range(4)]
        if abs(w[3]) < 1e-12 or any(math.isnan(x) or math.isinf(x) for x in w):
            W.append(None)
        else:
            W.append([w[0] / w[3], w[1] / w[3], w[2] / w[3]])
    per = []
    allp = []
    edges = []
    for i in range(ni):
        Q = W[i * nv:(i + 1) * nv]
        if nv == 4 and all(q is not None for q in Q):   # a sprite's quad: its two edges from corner 0 (lengths, and the first particle's directions)
            e1, e2 = [Q[1][k] - Q[0][k] for k in range(3)], [Q[2][k] - Q[0][k] for k in range(3)]
            l1, l2 = math.sqrt(sum(x * x for x in e1)), math.sqrt(sum(x * x for x in e2))
            if l1 > 1e-6 and l2 > 1e-6:
                edges.append([round(l1, 4), round(l2, 4)] + ([round(x / l1, 3) for x in e1] + [round(x / l2, 3) for x in e2] if not edges else []))
        P = [p for p in Q if p is not None]
        if not P:
            continue
        c = [sum(p[k] for p in P) / len(P) for k in range(3)]
        rad = max(math.sqrt(sum((p[k] - c[k]) ** 2 for k in range(3))) for p in P)
        if rad < 1e-6:
            continue   # (a particle the program collapsed: dead or not born)
        per.append([round(x, 4) for x in c] + [round(rad, 4)])
        allp += P
    if not allp:
        return {'n': 0}
    lo = [min(p[k] for p in allp) for k in range(3)]
    hi = [max(p[k] for p in allp) for k in range(3)]
    c = [sum(p[k] for p in allp) / len(allp) for k in range(3)]
    outs = [[0.0] * 4 for _ in range(8)]
    for _, o in pts:
        for k in range(8):
            for j in range(4):
                outs[k][j] += o[k][j] / len(pts)
    # (each output's range over the evaluated vertices: a model's texture coordinates as its sampler sees them, to tell whether they leave 0 .. 1)
    olo = [[min(o[k][j] for _, o in pts) for j in range(4)] for k in range(8)]
    ohi = [[max(o[k][j] for _, o in pts) for j in range(4)] for k in range(8)]
    return {'n': len(per), 'c': [round(x, 4) for x in c], 'lo': [round(x, 4) for x in lo], 'hi': [round(x, 4) for x in hi], 'pi': per[:32], 'pe': edges[:32],
            'o': [[round(x, 4) for x in o] for o in outs], 'olo': [[round(x, 4) for x in o] for o in olo], 'ohi': [[round(x, 4) for x in o] for o in ohi]}


def world(a):
    rows = list(rows_of(a.rows))
    os.makedirs(a.vsdir, exist_ok=True)
    by_vs = collections.defaultdict(list)
    for k, r in enumerate(rows):
        if 'K' not in r and r['cb'] and r['va'] is not None:
            by_vs[r['vsb']].append(k)
    done = miss = 0
    for vsb, ks in by_vs.items():
        binp, cbs = build_vs(vsb, a.vsdir, a.spv)
        if not binp:
            miss += len(ks)
            print('world: no vertex program for %s (%d draws): dump the shaders (run_probe.py --dump-shaders) into %s' % (vsb, len(ks), a.spv), file=sys.stderr)
            continue
        proc = subprocess.Popen([binp], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        shapes = []
        last = {}

        def feed():
            for k in ks:
                L, ni, nv = draw_input(rows[k], cbs, last, a.max_inst, a.max_vert)
                shapes.append((k, ni, nv))
                proc.stdin.write('\n'.join(L) + '\n')
            proc.stdin.close()
        th = threading.Thread(target=feed)
        th.start()
        outl = proc.stdout.read().splitlines()
        th.join()
        proc.wait()
        pos = 0
        for k, ni, nv in shapes:
            pts = []
            for l in outl[pos:pos + ni * nv]:
                seg = l[2:].split('|')
                try:
                    clip = [float(x) for x in seg[0].split()]
                    outs = [[float(x) for x in s.split()] for s in seg[1:9]]
                except ValueError:
                    clip, outs = [0.0, 0.0, 0.0, 0.0], [[0.0] * 4] * 8
                pts.append((clip, outs))
            pos += ni * nv
            if len(pts) == ni * nv:
                w = world_of(rows[k], pts, ni, nv)
                if w is not None:
                    rows[k]['w'] = w
                    done += 1
    tmp = a.rows + '.tmp'
    with (gzip.open(tmp, 'wt') if a.rows.endswith('.gz') else open(tmp, 'w')) as f:
        for r in rows:
            if a.strip and 'K' not in r:   # (the world rows no longer need the raw buffers: keep the set block, the emitter's name and the fragment gain)
                r['cb'] = {k: v for k, v in r['cb'].items() if k in ('0.9', '0.10', '4.16')}
                if '0.9' in r['cb']:
                    r['cb']['0.9'] = r['cb']['0.9'][:8 * 12]
                r['va'] = [dict(v, r=v['r'][:4]) for v in r['va']]
            f.write(json.dumps(r, separators=(',', ':')) + '\n')
    os.replace(tmp, a.rows)
    print('world: %d draws evaluated with %d vertex programs, %d without a program' % (done, len(by_vs), miss))
    return 0


# ------------------------------------------------------------------------------------------------------------------------------ diff: reading
def emitter_name(r):
    ws = words(r['cb'].get('0.9', ''))[4:12]
    b = b''.join(struct.pack('<I', int(x, 16)) for x in ws)
    s = b.split(b'\0')[0].decode('ascii', 'replace')
    return s if s and all(32 < ord(ch) < 127 for ch in s) else '?'


def tex_names(path):
    names = {}
    if not path:
        return names
    for p in path.split(','):
        for l in open(p, errors='replace'):
            if l.startswith('TEXHASH '):
                q = l.split()
                nm = q[2].split(':')[-1] if q[2].startswith('bntx:') else os.path.basename(q[2]).replace('.nutexb', '')
                names.setdefault(q[1], set()).add(nm)
    return {h: '|'.join(sorted(s)[:3]) for h, s in names.items()}   # (a hash several files share, a blank first block, names them all)


def frame_ticks(rows, shift):
    """frame -> tick from the K lines: tick = round(60 x clock) + shift. Other passes' clocks (hundreds of ticks off the run of the rest) are dropped;
    a frame without a clock takes its neighbour's step."""
    ks = sorted((r['K'], int(round(60.0 * r['clk']))) for r in rows if 'K' in r)
    if not ks:
        return {}
    med = statistics.median(t - f for f, t in ks)
    good = [(f, t) for f, t in ks if abs((t - f) - med) < 120]
    ft = {}
    for f, t in good:
        ft[f] = t + shift
    return ft


def hash40(name):
    import zlib
    return (len(name) << 32) | (zlib.crc32(name.lower().encode()) & 0xFFFFFFFF)


def read_sets(path):
    """`EFFSET pkg handle hash set emitter:tex|tex ...` lines of an app log (SM_ULT_TEXHASH=1): hash40 -> [(pkg, handle, {emitter: texture names})]."""
    sets = collections.defaultdict(list)
    for p in (path or '').split(','):
        if not p:
            continue
        for l in open(p, errors='replace'):
            if l.startswith('EFFSET '):
                q = l.split()
                if len(q) < 4 or not all(c in '0123456789abcdefABCDEF' for c in q[3]):
                    continue   # (a handle with no name, Ridley's 53rd: its fields shift left and it names no effect)
                sets[int(q[3], 16)].append((q[1], q[2], {x.split(':')[0]: set(t for t in x.split(':')[1].split('|') if t) for x in q[4:] if ':' in x}))
    return sets


def read_fxl(path, sets):
    """The game's effect requests (run_probe.py --fxlog: `fxl {json}` lines of <trace>.log): [(tick, handle name, emitter names, json)]."""
    reqs = []
    if not path or not os.path.exists(path):
        return reqs
    for l in open(path, errors='replace'):
        if not l.startswith('fxl {'):
            continue
        j = json.loads(l[4:])
        if not j.get('op', '').startswith('req') or 'hash' not in j:
            continue
        h = int(j['hash'], 16)
        ems, nm = {}, j['hash']
        for pkg, handle, e in sets.get(h, []):
            nm = handle
            for k, v in e.items():
                ems.setdefault(k, set()).update(v)
        reqs.append((j['t'], nm, ems, j))
    return reqs


def attribute(d, reqs):
    """The request a game draw belongs to: one whose set has an emitter of this name, made the tick before the draw's clock began (the game applies a
    request on the tick after its log tick); else the latest earlier one with such an emitter (a loop's clock starts over)."""
    rate = d['rate'] if d['rate'] > 0 else 1.0
    birth = d['tick'] - d['clock'] / rate
    best, bk = None, None
    for t, nm, ems, j in reqs:
        if d['name'] not in ems or t >= d['tick'] + 1:
            continue
        dd = abs(t + 1 - birth)
        ntex = sum(1 for g in d['tex'] if set(g.split('|')) & ems[d['name']])
        size_ok = abs(j.get('size', 1.0) - d['size'][0]) < 2e-3 * max(1.0, abs(d['size'][0]))
        # (in time, then the request's size in the set block, then the most textures in common, then the nearest)
        key = (0 if dd <= 2.5 else 1, 0 if size_ok else 1, -ntex, dd if dd <= 2.5 else -t)
        if bk is None or key < bk:
            best, bk = (t, nm), key
    if best:
        return best[1], best[0]
    return '?', -1


def read_game(path, texname, shift, ignore, reqs=()):
    rows = list(rows_of(path))
    ft = frame_ticks(rows, shift)
    draws = []
    nframes = collections.Counter()
    for r in rows:
        if 'K' in r or not r['cb']:
            continue
        f = r['f']
        if f not in ft:
            near = [g for g in ft if abs(g - f) <= 2]
            if not near:
                continue
            g = min(near, key=lambda g: abs(g - f))
            ft[f] = ft[g] + (f - g)
        c10 = [fl(x) for x in words(r['cb'].get('0.10', ''))]
        c10 += [0.0] * (48 - len(c10))
        c16 = [fl(x) for x in words(r['cb'].get('4.16', ''))] + [0.0]
        name = emitter_name(r)
        tex = [texname.get(t[3], '%dx%d' % (t[1], t[2])) for t in r['tex'] if t[0] == 4]
        T = [c10[19], c10[23], c10[27]]
        sc = [math.sqrt(c10[16 + k] ** 2 + c10[20 + k] ** 2 + c10[24 + k] ** 2) for k in range(3)]
        w = r.get('w') or {}
        d = {'tick': ft[f], 'f': f, 'name': name, 'fs': r['fs'][:8], 'vsb': r['vsb'][:8], 'n': r['n'], 'inst': r['inst'], 'tex': tex,
             'blend': fddiff.game_blend(r['bl']), 'blraw': r['bl'], 'dt': r['dt'], 'dw': r['dw'], 'cull': r['cull'], 'col0': c10[0:4], 'col1': c10[4:8], 'clock': c10[8], 'rate': c10[10],
             'size': c10[13:16], 'T': T, 'sc': sc, 'M': [[c10[16 + 4 * r + k] / (sc[k] if sc[k] > 1e-9 else 1.0) for r in range(3)] for k in range(3)], 'gain': c16[0], 'sprite': not r['idx'] and r['n'] <= 4,
             'c': w.get('c') or T, 'lo': w.get('lo'), 'hi': w.get('hi'), 'pi': w.get('pi') or [], 'wn': w.get('n', -1), 'o': w.get('o')}
        d['set'], d['req'] = attribute(d, reqs)
        draws.append(d)
        nframes[name] += 1
    ticks = sorted(set(ft.values()))
    return draws, ticks


def kv_line(line):
    return dict(m.split('=', 1) for m in line.split()[1:] if '=' in m)


def read_ours(path, shift):
    """Our log: ticks since GO + shift = the game's trace ticks. Returns (emitter draws, ticks logged, world lines)."""
    draws, ticks, worldl = [], set(), {}
    cur = {}
    for line in open(path, errors='replace'):
        if line.startswith('W '):
            d = kv_line(line)
            t = int(d['t']) + shift
            ticks.add(t)
            worldl[t] = {k: [float(x) for x in v.split(',')] for k, v in d.items() if k[0] == 'f' and k[1:].isdigit()}
        elif line.startswith('E '):
            d = kv_line(line)
            if d.get('set', '_')[0] == '_':
                continue
            t = int(d['t']) + shift
            ticks.add(t)   # (a log without fighter lines, a stage alone: its emitter lines carry the ticks)
            key = (t, d['set'], d['em'], d.get('org', ''), d.get('age', ''))
            bb = [float(x) for x in d['bb'].split(',')]
            n = int(d['n'])
            c = [float(x) for x in d['c'].split(',')]
            q = [[float(x) for x in s.split(',')] for s in d.get('q', '').split(';') if s]
            st = {'blend': ('alpha', 'add', 'sub', 'sub')[int(d['bl'])] if int(d['bl']) < 4 else d['bl'], 'dt': int(d['fl'], 16) & 1, 'dw': (int(d['fl'], 16) >> 1) & 1,
                  'pc': [float(x) for x in d['pc'].split(',')], 'ec': [float(x) for x in d['ec'].split(',')], 'ek': [float(x) for x in d['ek'].split(',')],
                  'pg': int(d['pg']), 'n': n}
            e = cur.get(key)
            if e is None:
                e = cur[key] = {'tick': t, 'set': d['set'], 'name': d['em'], 'age': int(d.get('age', 0)), 'pkg': d.get('pkg', '?'), 'up': int(d.get('up', 0)),
                                'art': int(d.get('art', 0)), 'size': float(d.get('size', 1)), 'ax': d.get('ax', '-'), 'rp': max(1, int(d.get('rp', 1))), 'org': [float(x) for x in d['org'].split(',')] if 'org' in d else None,
                                'tex': [x for x in d.get('tex', '').split(',') if x and x != '-'], 'lo': bb[:3], 'hi': bb[3:], 'n': 0, 'csum': [0.0, 0.0, 0.0],
                                'states': [], 'q': []}
                draws.append(e)
            e['lo'] = [min(e['lo'][k], bb[k]) for k in range(3)]
            e['hi'] = [max(e['hi'][k], bb[3 + k]) for k in range(3)]
            for k in range(3):
                e['csum'][k] += c[k] * n
            e['n'] += n
            e['states'].append(st)
            if not e['q']:
                e['q'] = q
        elif line.startswith('F '):
            pass
    for e in draws:
        e['c'] = [x / e['n'] for x in e['csum']]
        s0 = max(e['states'], key=lambda s: s['n'])
        e['blend'], e['dt'], e['dw'] = s0['blend'], s0['dt'], s0['dw']
        e['pc'] = s0['pc']
    return draws, sorted(ticks), worldl


def read_trace(path):
    """The game's trace (run_probe's jsonl): tick -> {port: (x, y, z, facing, state)}."""
    out = {}
    if not path:
        return out
    for line in open(path):
        if not line.startswith('{'):
            continue
        j = json.loads(line)
        out[j['tick']] = {f['port']: (f['pos'][0], f['pos'][1], f['pos'][2] if len(f['pos']) > 2 else 0.0, f.get('facing', 0), f.get('state', 0)) for f in j.get('fighters', [])}
    return out


# ------------------------------------------------------------------------------------------------------------------------------ diff: matching
def extent(lo, hi):
    return math.sqrt(sum((hi[k] - lo[k]) ** 2 for k in range(3))) if lo and hi else 0.0


def dist(a, b):
    return math.sqrt(sum((a[k] - b[k]) ** 2 for k in range(3)))


def merge_game(ds):
    """Game draws of one emitter name on one tick that belong to one instance (the same set matrix translation): one row, bounds united.
    (A set draws an emitter once per blend pass or sub-mesh; two requests of one set differ by their matrices.)"""
    groups = {}
    for d in ds:
        key = (d['set'], d['name'], d['req'], tuple(round(x, 2) for x in d['T']), round(d['clock'], 2))
        g = groups.get(key)
        if g is None:
            g = groups[key] = dict(d, draws=1, pi=list(d['pi']))
        else:
            g['draws'] += 1
            if d['lo'] and g['lo']:
                g['lo'] = [min(g['lo'][k], d['lo'][k]) for k in range(3)]
                g['hi'] = [max(g['hi'][k], d['hi'][k]) for k in range(3)]
            g['inst'] += d['inst']
            g['pi'] += d['pi']
    return list(groups.values())


def match_tick(G, O):
    """Pairs of (game row, our row) for one tick: the same emitter name, nearest centres first. Returns (pairs, game alone, ours alone)."""
    cand = []
    for i, g in enumerate(G):
        for j, o in enumerate(O):
            if g['name'] == o['name'] and (g['set'] == o['set'] or g['set'] == '?'):
                cand.append((dist(g['c'], o['c']), i, j))
    cand.sort()
    ug, uo, pairs = set(), set(), []
    for dd, i, j in cand:
        if i in ug or j in uo:
            continue
        ug.add(i)
        uo.add(j)
        pairs.append((G[i], O[j], dd))
    return pairs, [g for i, g in enumerate(G) if i not in ug], [o for j, o in enumerate(O) if j not in uo]


def runs(ticks):
    ticks = sorted(set(ticks))
    out = []
    for t in ticks:
        if out and t - out[-1][1] <= 2:
            out[-1][1] = t
        else:
            out.append([t, t])
    return out


def fmt_runs(ticks):
    return ' '.join('%d' % a if a == b else '%d-%d' % (a, b) for a, b in runs(ticks)) or '-'


def med(v):
    return statistics.median(v) if v else 0.0


TH = {'pos_abs': 1.0, 'pos_rel': 0.2, 'size_lo': 0.75, 'size_hi': 1.33, 'life': 2, 'count_lo': 0.6, 'count_hi': 1.67, 'col': 0.25}


def compare(game, ours, lo, hi, gticks, oticks, ignore):
    """One move's window [lo, hi] -> a list of emitter records with their discrepancies."""
    byg, byo = collections.defaultdict(list), collections.defaultdict(list)
    for d in game:
        if lo <= d['tick'] <= hi and d['name'] not in ignore and d['wn'] != 0:
            byg[d['tick']].append(d)
    for d in ours:
        if lo <= d['tick'] <= hi and d['name'] not in ignore:
            byo[d['tick']].append(d)
    gt = set(t for t in gticks if lo <= t <= hi)
    ot = set(t for t in oticks if lo <= t <= hi)
    em = {}

    osets = collections.defaultdict(set)
    for L in byo.values():
        for o in L:
            osets[o['name']].add(o['set'])

    def rec(st, name):
        if st == '?' and len(osets.get(name, ())) == 1:   # (a game draw no request names: ours of that emitter name, when only one set of ours has it)
            st = next(iter(osets[name]))
        return em.setdefault((st, name), {'name': name, 'set': st, 'gticks': [], 'oticks': [], 'pairs': [], 'g': None, 'o': None})
    for t in sorted(gt | ot):
        G = merge_game(byg.get(t, []))
        O = byo.get(t, [])
        for g in G:
            e = rec(g['set'], g['name'])
            e['gticks'].append(t)
            e['g'] = e['g'] or g
        for o in O:
            e = rec(o['set'], o['name'])
            e['oticks'].append(t)
            e['o'] = e['o'] or o
        if t in gt and t in ot:
            pairs, _, _ = match_tick(G, O)
            for g, o, dd in pairs:
                rec(o['set'], o['name'])['pairs'].append((t, g, o, dd))
    out = []
    for (st, name), e in sorted(em.items(), key=lambda kv: (min(kv[1]['gticks'] + kv[1]['oticks']), kv[0])):
        g0, o0 = e['g'], e['o']
        r = {'name': name, 'set': st, 'game_ticks': fmt_runs(e['gticks']), 'our_ticks': fmt_runs(e['oticks']), 'disc': [],
             'path': ('art' if o0['art'] else 'ptcl' if o0['up'] else 'old') if o0 else '-', 'pkg': o0['pkg'] if o0 else '-',
             'kind': ('sprite' if g0['sprite'] else 'mesh') if g0 else '-', 'fs': g0['fs'] if g0 else '-', 'gtex': ','.join(g0['tex']) if g0 else '',
             'gblend': g0['blend'] if g0 else '-'}

        def disc(kind, text, mag, ticks=''):
            r['disc'].append({'kind': kind, 'text': text, 'mag': mag, 'ticks': ticks})
        if not e['oticks']:
            disc('missing', 'the game draws it (%s, %s, %s), ours never does' % (r['kind'], r['gblend'], r['gtex']), len(e['gticks']), r['game_ticks'])
            out.append(r)
            continue
        if not e['gticks']:
            disc('extra', 'ours draws it, the game never does', len(e['oticks']), r['our_ticks'])
            out.append(r)
            continue
        # lifetime: ticks of the window where both sides were sampled
        # (a side that did not sample a tick may have drawn the emitter on it: the game's first / last tick is known to within its dropped frames)
        both = gt & ot
        gs, os_ = sorted(set(e['gticks'])), sorted(set(e['oticks']))
        if gs and os_ and set(gs) & both and set(os_) & both:
            def edge(ticks, sampled, lo_, hi_):   # the earliest tick it may have begun on, the latest it may have ended on
                a, b = ticks[0], ticks[-1]
                while a - 1 >= lo_ and (a - 1) not in sampled:
                    a -= 1
                while b + 1 <= hi_ and (b + 1) not in sampled:
                    b += 1
                return a, b
            g_lo, g_hi = edge(gs, gt, lo, hi)
            o_lo, o_hi = edge(os_, ot, lo, hi)
            if os_[0] - gs[0] >= TH['life']:
                disc('late', 'starts %d ticks after the game (%d vs %d)' % (os_[0] - gs[0], os_[0], gs[0]), os_[0] - gs[0])
            elif g_lo - os_[0] >= TH['life'] and gs[0] - o_lo >= TH['life']:
                disc('early', 'starts %d ticks before the game (%d vs %d)' % (g_lo - os_[0], os_[0], gs[0]), g_lo - os_[0])
            if os_[-1] - g_hi >= TH['life'] and o_lo <= hi:
                disc('life-long', 'lasts %d ticks longer than the game (%d vs %d)' % (os_[-1] - g_hi, os_[-1], gs[-1]), os_[-1] - g_hi)
            elif gs[-1] - o_hi >= TH['life']:
                disc('life-short', 'ends %d ticks before the game (%d vs %d)' % (gs[-1] - o_hi, os_[-1], gs[-1]), gs[-1] - o_hi)
            gs, os_ = sorted(set(gs) & both), sorted(set(os_) & both)
            gap_g = len(set(range(gs[0], gs[-1] + 1)) & both) - len(gs)
            gap_o = len(set(range(os_[0], os_[-1] + 1)) & both) - len(os_)
            if abs(gap_g - gap_o) > max(2, 0.25 * len(gs)):
                disc('gaps', 'drawn on %d of its span\'s ticks, the game on %d' % (len(os_), len(gs)), abs(gap_g - gap_o))
        elif gs or os_:
            disc('life-apart', 'never on the same ticks (game %s, ours %s)' % (r['game_ticks'], r['our_ticks']), len(gs) + len(os_))
        P = e['pairs']
        if P:
            dd = [p[3] for p in P]
            ge = [extent(p[1]['lo'], p[1]['hi']) for p in P]
            oe = [extent(p[2]['lo'], p[2]['hi']) for p in P]
            ratio = [o / g for g, o in zip(ge, oe) if g > 1e-3 and o > 1e-3]
            ext = med(ge)
            mdd = med(dd)
            r['dpos'] = round(mdd, 2)
            r['gext'] = round(ext, 2)
            if mdd > max(TH['pos_abs'], TH['pos_rel'] * ext):
                worst = max(P, key=lambda p: p[3])
                dv = [worst[2]['c'][k] - worst[1]['c'][k] for k in range(3)]
                disc('pos', 'centre %.1f off (median; extent %.1f); at %d ours - game = (%.1f, %.1f, %.1f)' % (mdd, ext, worst[0], dv[0], dv[1], dv[2]), mdd,
                     fmt_runs([p[0] for p in P if p[3] > max(TH['pos_abs'], TH['pos_rel'] * ext)]))
            if ratio:
                mr = med(ratio)
                r['size'] = round(mr, 2)
                if mr > TH['size_hi']:
                    disc('size-big', 'extent %.2f x the game\'s (%.1f vs %.1f)' % (mr, med(oe), ext), mr)
                elif mr < TH['size_lo']:
                    disc('size-small', 'extent %.2f x the game\'s (%.1f vs %.1f)' % (mr, med(oe), ext), mr)
            # the particles' own size (the first quads each side): half-diagonals
            gq = [q[3] for p in P for q in p[1]['pi'][:8]] if g0['sprite'] else []
            oq = [q[3] for p in P for q in p[2]['q'][:8]] if g0['sprite'] else []
            if gq and oq and med(gq) > 1e-3:
                qr = med(oq) / med(gq)
                r['psize'] = round(qr, 2)
                if not (TH['size_lo'] <= qr <= TH['size_hi']):
                    disc('psize-big' if qr > 1 else 'psize-small', 'a particle %.2f x the game\'s (half-diagonal %.2f vs %.2f)' % (qr, med(oq), med(gq)), qr)
            if g0['sprite']:
                cr = [(p[2]['n'] / 6.0 / p[2]['rp']) / p[1]['inst'] for p in P if p[1]['inst'] > 0]
                if cr:
                    mc = med(cr)
                    r['count'] = round(mc, 2)
                    if not (TH['count_lo'] <= mc <= TH['count_hi']):
                        disc('count-many' if mc > 1 else 'count-few', '%.2f x the game\'s particles (median %g vs %g)' % (mc, med([p[2]['n'] / 6.0 / p[2]['rp'] for p in P]), med([p[1]['inst'] for p in P])), mc)
            gb, ob = collections.Counter(p[1]['blend'] for p in P).most_common(1)[0][0], collections.Counter(p[2]['blend'] for p in P).most_common(1)[0][0]
            if gb != ob and not (gb == 'premul' and ob == 'alpha'):
                disc('blend', 'blend %s, the game %s' % (ob, gb), 1)
            gz, oz = collections.Counter(p[1]['dt'] for p in P).most_common(1)[0][0], collections.Counter(p[2]['dt'] for p in P).most_common(1)[0][0]
            if gz != oz:
                disc('depth', 'depth test %d, the game %d' % (oz, gz), 1)
            # colour: the vertex program's colour output (the first whose alpha is in 0..1 and that is not a uv) against our mean vertex colour
            ga = [game_alpha(p[1]) for p in P]
            ga = [x for x in ga if x is not None]
            oa = [p[2]['pc'][3] for p in P]
            if ga:
                r['galpha'], r['oalpha'] = round(med(ga), 3), round(med(oa), 3)
        out.append(r)
    return out


def game_alpha(g):
    return None   # (set by --colour-out once a program's colour output is identified; see drawdiff.md)


def align_check(trace, worldl, lo, hi):
    """Our fighters against the game's on the window's ticks: max distance per port (ours' f<N> is the game's port N: fxdrawrec.sh starts the --quick
    match with the script's fighters in its own order)."""
    worst = {}
    for t in range(lo, hi + 1):
        if t not in trace or t not in worldl:
            continue
        gp = trace[t]
        op = worldl[t]
        n = len(gp)
        for port, (x, y, z, fc, st) in gp.items():
            o = op.get('f%d' % port)
            if o is None:
                continue
            d = math.hypot(o[0] - x, o[1] - y)
            if d > worst.get(port, (0, 0))[0]:
                worst[port] = (d, t)
    return worst


def diff(a):
    texname = tex_names(a.texhash)
    ignore = set(x for x in (a.ignore or '').split(',') if x)
    reqs = read_fxl(a.trace + '.log' if a.trace else None, read_sets(a.texhash))
    game, gticks = read_game(a.game, texname, a.clock_shift, ignore, reqs)
    ours, oticks, worldl = read_ours(a.ours, a.shift)
    trace = read_trace(a.trace)
    if not a.keep_stage:   # the stage's own sets: emitters the game draws on (nearly) every logged frame
        cnt = collections.Counter()
        for t in set(d['tick'] for d in game):
            pass
        per = collections.defaultdict(set)
        for d in game:
            per[d['name']].add(d['tick'])
        ng = len(set(d['tick'] for d in game))
        stage = set(n for n, s in per.items() if len(s) >= 0.9 * ng and ng >= 30)
        ignore |= stage
    if a.detail:   # every draw of the named emitters, tick by tick, both sides
        want = [x.split('/') for x in a.detail.split(',')]
        lo, hi = a.frm if a.frm is not None else 0, a.to if a.to is not None else 1 << 30
        rows = []
        for d in game:
            if lo <= d['tick'] <= hi and any(d['name'] == w[-1] and (len(w) == 1 or d['set'] == w[0]) for w in want):
                rows.append((d['tick'], 0, 'game %-22s %-14s c (%7.2f %7.2f %7.2f) ext %6.2f inst %3d n %4d clock %5.1f size %.3g T (%.2f %.2f %.2f) sc (%.2f %.2f %.2f) ax %s col0 (%.2f %.2f %.2f %.2f) %s dt%d dw%d cull %s fs %s p0 %s tex %s' % (
                    d['set'], d['name'], d['c'][0], d['c'][1], d['c'][2], extent(d['lo'], d['hi']), d['inst'], d['n'], d['clock'], d['size'][0], d['T'][0], d['T'][1], d['T'][2],
                    d['sc'][0], d['sc'][1], d['sc'][2], ' '.join('(%.2f %.2f %.2f)' % tuple(c) for c in d['M']), d['col0'][0], d['col0'][1], d['col0'][2], d['col0'][3], d['blend'], d['dt'], d['dw'], d['cull'], d['fs'],
                    ' '.join('%.2f' % x for x in d['pi'][0]) if d['pi'] else '-', ','.join(d['tex']))))
        for d in ours:
            if lo <= d['tick'] <= hi and any(d['name'] == w[-1] and (len(w) == 1 or d['set'] == w[0]) for w in want):
                rows.append((d['tick'], 1, 'ours %-22s %-14s c (%7.2f %7.2f %7.2f) ext %6.2f quads %3d age %3d size %.3g org (%.2f %.2f %.2f) ax %s %s dt%d dw%d %s col (%.2f %.2f %.2f %.2f) q0 %s tex %s' % (
                    d['set'], d['name'], d['c'][0], d['c'][1], d['c'][2], extent(d['lo'], d['hi']), d['n'] // 6, d['age'], d['size'], d['org'][0], d['org'][1], d['org'][2], d['ax'],
                    d['blend'], d['dt'], d['dw'], ('art' if d['art'] else 'ptcl' if d['up'] else 'old'), d['pc'][0], d['pc'][1], d['pc'][2], d['pc'][3],
                    ' '.join('%.2f' % x for x in d['q'][0]) if d['q'] else '-', ','.join(d['tex']))))
        for t, _, l in sorted(rows):
            tr = trace.get(t, {})
            print('%4d %s' % (t, l))
        return 0
    moves = []
    if a.moves:
        for m in a.moves.split(','):
            nm, r = m.split(':')
            lo, hi = r.split('-')
            moves.append((nm, int(lo), int(hi)))
    else:
        lo = a.frm if a.frm is not None else max(min(gticks or [0]), min(oticks or [0]))
        hi = a.to if a.to is not None else min(max(gticks or [0]), max(oticks or [0]))
        moves.append((a.name or 'move', lo, hi))
    out = []
    P = out.append
    P('# Effect draw diff: game (Eden) vs ours\n')
    P('Game `%s`: %d effect draws on %d ticks (%d..%d). Ours `%s`: %d emitter draws on %d ticks (%d..%d). Stage emitters left out: %s.\n' % (
        os.path.basename(a.game), len(game), len(gticks), min(gticks or [0]), max(gticks or [0]), os.path.basename(a.ours), len(ours), len(oticks),
        min(oticks or [0]), max(oticks or [0]), ', '.join(sorted(ignore)) or 'none'))
    allj = []
    for nm, lo, hi in moves:
        recs = compare(game, ours, lo, hi, gticks, oticks, ignore)
        gsamp = len([t for t in gticks if lo <= t <= hi])
        P('## %s (ticks %d-%d; the game sampled on %d of %d)\n' % (nm, lo, hi, gsamp, hi - lo + 1))
        if trace:
            w = align_check(trace, worldl, lo, hi)
            P('Fighters, ours against the game\'s trace: ' + ', '.join('port %d max %.2f units (tick %d)' % (p, d, t) for p, (d, t) in sorted(w.items())) + '.\n')
        P('| set / emitter | path | game: kind, blend, ticks | ours: ticks | centre off | extent x | particle x | count x | discrepancies |')
        P('|---|---|---|---|---|---|---|---|---|')
        nd = 0
        for r in recs:
            ds = '; '.join('**%s**: %s%s' % (d['kind'], d['text'], (' [' + d['ticks'] + ']') if d['ticks'] else '') for d in r['disc']) or 'ok'
            nd += len(r['disc'])
            P('| %s / %s | %s | %s %s, %s | %s | %s | %s | %s | %s | %s |' % (r['set'], r['name'], r['path'], r['kind'], r['gblend'], r['game_ticks'], r['our_ticks'],
              r.get('dpos', ''), r.get('size', ''), r.get('psize', ''), r.get('count', ''), ds))
        P('\n%d emitters, %d discrepancies.\n' % (len(recs), nd))
        allj.append({'move': nm, 'from': lo, 'to': hi, 'emitters': recs})
    text = '\n'.join(out) + '\n'
    if a.out:
        open(a.out, 'w').write(text)
    else:
        sys.stdout.write(text)
    if a.json:
        json.dump(allj, open(a.json, 'w'), indent=1)
    return 0


# ------------------------------------------------------------------------------------------------------------------------------ roster
def class_of(r, d):
    """A discrepancy's class: its kind, how ours drew the emitter (the record's particle evaluator, the earlier fitted draws, a weapon's), and what the game's draw is."""
    return (d['kind'], r['path'], r['kind'])


def roster(a):
    classes = collections.defaultdict(list)
    total = collections.Counter()
    for path in a.files:
        label = os.path.basename(path).replace('.json', '')
        for mv in json.load(open(path)):
            for r in mv['emitters']:
                total[label] += 1
                for d in r['disc']:
                    classes[class_of(r, d)].append((label, mv['move'], r, d))
    out = []
    P = out.append
    P('# Effect draw discrepancy classes\n')
    P('Inputs: %s.\n' % ', '.join('%s (%d emitters)' % kv for kv in sorted(total.items())))
    P('| class (kind / our path / game draw) | emitters | moves | per input | median magnitude | examples |')
    P('|---|---|---|---|---|---|')
    for key, L in sorted(classes.items(), key=lambda kv: -len(kv[1])):
        per = collections.Counter(l[0] for l in L)
        ex = ', '.join('%s:%s/%s' % (l[1], l[2]['set'].split('/')[0], l[2]['name']) for l in L[:4])
        P('| %s / %s / %s | %d | %d | %s | %.2f | %s |' % (key[0], key[1], key[2], len(L), len(set((l[0], l[1]) for l in L)), ', '.join('%s %d' % kv for kv in sorted(per.items())),
                                                         med([l[3]['mag'] for l in L]), ex))
    text = '\n'.join(out) + '\n'
    if a.out:
        open(a.out, 'w').write(text)
    else:
        sys.stdout.write(text)
    return 0


def demo(a):
    """A scenario's input lines as SM_DEMO_SCRIPT lines: ticks since GO (221 before it on Final Destination), the script's ports (fxdrawrec.sh's --quick
    match puts --fighter, the script's port 0, where the game's port 0 stands: R5-ULT-FX found the old swap mirrored every effect), sticks in the pad's units."""
    for l in open(a.scenario):
        p = l.split()
        if len(p) >= 5 and p[0].isdigit():
            t = max(0, int(p[0]) - a.shift)
            cx = int(round(float(p[5]) * 127)) if len(p) > 5 else 0
            cy = int(round(float(p[6]) * 127)) if len(p) > 6 else 0
            print(t, int(p[1]), p[2], int(round(float(p[3]) * 127)), int(round(float(p[4]) * 127)), cx, cy)
        elif p and p[0] == 'percent':
            print(p[0], int(p[1]), p[2])
    return 0


# ------------------------------------------------------------------------------------------------------------------------------ self-test
def selftest(a):
    """A small recorded pair (tools/gfxref/fxdrawdiff_test/: synthetic rows in the two logs' formats, no game data): the parsers, the frame -> tick
    map, the matching and each discrepancy kind."""
    d = os.path.join(HERE, 'fxdrawdiff_test')
    ns = argparse.Namespace(game=os.path.join(d, 'game.jsonl.gz'), ours=os.path.join(d, 'ours.dl.txt'), texhash=os.path.join(d, 'texhash.txt'), trace=None, frm=None, to=None,
                            moves='a:100-120', shift=0, clock_shift=0, out=os.path.join(d, 'out.md.tmp'), json=os.path.join(d, 'out.json.tmp'), ignore='', keep_stage=True,
                            name=None, detail=None)
    diff(ns)
    got = json.load(open(ns.json))
    want = json.load(open(os.path.join(d, 'want.json')))
    kinds = {r['set'] + '/' + r['name']: sorted(x['kind'] for x in r['disc']) for r in got[0]['emitters']}
    os.remove(ns.out)
    os.remove(ns.json)
    ok = kinds == want
    # the attribute decoder and the matrix inverse
    v = decode_attr('3f800000400000004040000040800000', 1, 7)
    ok = ok and v == [1.0, 2.0, 3.0, 4.0] and decode_attr('80007fff', 0xF, 1)[:2] == [1.0, -32768 / 32767.0]
    M = [[1, 0, 0, 2], [0, 2, 0, 0], [0, 0, 1, -3], [0, 0, 0, 1]]
    I = inv4(M)
    ok = ok and all(abs(sum(M[i][k] * I[k][j] for k in range(4)) - (1.0 if i == j else 0.0)) < 1e-9 for i in range(4) for j in range(4))
    if not ok:
        print('fxdrawdiff selftest: FAILED\n got  %s\n want %s' % (json.dumps(kinds, sort_keys=True), json.dumps(want, sort_keys=True)))
        return 1
    print('fxdrawdiff selftest: ok (%d emitters, %d discrepancy kinds)' % (len(kinds), len(set(k for v in kinds.values() for k in v))))
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest='cmd', required=True)
    p = sub.add_parser('extract')
    p.add_argument('raw')
    p.add_argument('--out', required=True)
    p.add_argument('--fs-list')
    p = sub.add_parser('world')
    p.add_argument('rows')
    p.add_argument('--vsdir', required=True)
    p.add_argument('--spv', default='~/.local/share/eden/dump', help='the folder(s) of Eden\'s SPIR-V dumps, comma separated (a slot run with --dump-shaders writes into its own profile)')
    p.add_argument('--max-inst', type=int, default=32)
    p.add_argument('--max-vert', type=int, default=96)
    p.add_argument('--strip', action='store_true', help='drop the raw buffers the diff does not read (a tenth of the size)')
    p = sub.add_parser('diff')
    p.add_argument('--game', required=True)
    p.add_argument('--ours', required=True)
    p.add_argument('--texhash')
    p.add_argument('--trace')
    p.add_argument('--from', dest='frm', type=int)
    p.add_argument('--to', type=int)
    p.add_argument('--moves', help='name:A-B,... windows in the game\'s trace ticks')
    p.add_argument('--name')
    p.add_argument('--shift', type=int, default=221, help='our ticks since GO + shift = the game\'s trace ticks (221 on Final Destination)')
    p.add_argument('--clock-shift', type=int, default=0, help='trace tick = round(60 x scene clock) + this (0: a followed effect is at its fighter\'s place of that tick)')
    p.add_argument('--ignore')
    p.add_argument('--keep-stage', action='store_true')
    p.add_argument('--out')
    p.add_argument('--json')
    p.add_argument('--detail', help='[SET/]EMITTER,...: list every draw of these emitters on both sides, tick by tick (with --from / --to)')
    p = sub.add_parser('roster')
    p.add_argument('files', nargs='+')
    p.add_argument('--out')
    sub.add_parser('selftest')
    p = sub.add_parser('demo')
    p.add_argument('scenario')
    p.add_argument('--shift', type=int, default=221)
    a = ap.parse_args()
    return {'extract': extract, 'world': world, 'diff': diff, 'roster': roster, 'selftest': selftest, 'demo': demo}[a.cmd](a)


if __name__ == '__main__':
    sys.exit(main())
