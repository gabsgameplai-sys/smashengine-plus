#!/usr/bin/env python3
"""Call-level comparison of a stage's frames over time: Eden's draw log (the game) against ours (research/ultimate/graphics_fd_diff.md).

usage: fddiff.py --game EDEN_DRAWLOG --ours OUR_DRAWLOG [--matlog FILE] [--offset N] [--out REPORT.md] [--summary DIR] [--frame T]

Inputs (both kept outside the repo, they describe game data):
  EDEN_DRAWLOG  probes/switch NOTES.md "Draw log": `run_probe.py --headless --gpu` with EDEN_DRAWLOG / _EVERY / _DETAIL / _FROM / _TO set.
                Lines `D f= vs= vsb= fs= n= ... rt= rtaddr= dt= dw= [nrt= fmt= z= zaddr= df= cull= cm= bl= t0=/t4=... cb=]`, `K f= clk=`.
  OUR_DRAWLOG   the app's SM_DRAWLOG (engine/render/drawlog.h) with SM_DRAWLOG_EVERY / _FROM: `F t=`, `P t= s= rt= fmt= z= cl=`, `D t= s= k= n= ...`.
  MATLOG        stderr of an app run with SM_ULT_MATLOG= (empty: every material) and SM_ULT_TEXHASH=1 (--no-cache): `MAT mesh label nidx= ...`,
                `MATTEXN label TextureN name`, `TEXHASH hash path WxH` (the same FNV-1a of a texture's first 256 bytes as Eden's log).
Time: an Eden frame f is the match tick (f - offset); --offset defaults to the mean of (f - 60 x clk) over the `K` lines (the game's scene clock),
else 430 (research/ultimate/graphics.md round 19a). Our tick t is compared with the game frame nearest t + offset.

Draw classes (game): depth (no fragment shader), shadow (square target before the main pass), main (the full-size target with depth: the stage,
fighters, effects), lowres (the half-size target with depth: effects drawn at half resolution), post (targets without depth: bloom, tone map),
hud (the last full-size target's draws after the tone map). Ours: mesh / mesh2d (the stage's no-depth sets) in the full-size passes = main,
the 1024 x 1024 pass = shadow, vfx = main effects, post (the bloom chain), ui / img = hud.
Blend classes: opaque (off or One / Zero), alpha (SrcAlpha / InvSrcAlpha), premul (One / InvSrcAlpha), add (One or SrcAlpha / One), else the factors.
"""
import argparse, collections, json, os, re, statistics, sys

KV = re.compile(r'(\w+)=(\S+)')
GTEX = re.compile(r't(\d)=(\d+):(\d+)x(\d+)x\d+:(\w+):\w+:(\w+)')

# Maxwell blend factors (D3D and GL numbering) -> names; ours (gfx_pipeline.h GfxBlendFactor order)
MAXF = {1: 'Zero', 2: 'One', 3: 'SrcC', 4: 'InvSrcC', 5: 'SrcA', 6: 'InvSrcA', 7: 'DstA', 8: 'InvDstA', 9: 'DstC', 10: 'InvDstC', 11: 'SrcASat',
        0xE: 'Const', 0xF: 'InvConst', 0x4000: 'Zero', 0x4001: 'One', 0x4300: 'SrcC', 0x4301: 'InvSrcC', 0x4302: 'SrcA', 0x4303: 'InvSrcA',
        0x4304: 'DstA', 0x4305: 'InvDstA', 0x4306: 'DstC', 0x4307: 'InvDstC', 0x4308: 'SrcASat', 0xC001: 'Const', 0xC002: 'InvConst'}
OURF = ['Zero', 'One', 'SrcC', 'InvSrcC', 'DstC', 'InvDstC', 'SrcA', 'InvSrcA', 'DstA', 'InvDstA', 'Const', 'InvConst', 'SrcASat']


def bclass(src, dst):
    if src is None:
        return 'opaque'
    pair = (src, dst)
    if pair == ('One', 'Zero'):
        return 'opaque'
    if pair == ('SrcA', 'InvSrcA'):
        return 'alpha'
    if pair == ('One', 'InvSrcA'):
        return 'premul'
    if dst == 'One' and src in ('One', 'SrcA'):
        return 'add'
    return '%s/%s' % pair


def game_blend(bl):
    if not bl or bl == '0':
        return 'opaque'
    c = bl.split('/')[0].split(':')
    return bclass(MAXF.get(int(c[1], 16), c[1]), MAXF.get(int(c[2], 16), c[2]))


def our_blend(bl):
    if not bl or bl == '0':
        return 'opaque'
    c = bl.split('/')[0].split(':')
    f = lambda v: OURF[int(v)] if int(v) < len(OURF) else v
    return bclass(f(c[1]), f(c[2]))


# ---------------------------------------------------------------------------------------------------------------------------- parsing
def read_game(path):
    frames = collections.OrderedDict()
    clocks = {}
    for line in open(path, errors='replace'):
        if line.startswith('D '):
            d = dict(KV.findall(line.split(' t0=')[0].split(' t4=')[0]))
            f = int(d['f'])
            d['tex'] = [(int(m[0]), int(m[1]), int(m[2]), int(m[3]), m[4], m[5]) for m in GTEX.findall(line)]
            d['detail'] = 'bl=' in line
            frames.setdefault(f, []).append(d)
        elif line.startswith('K '):
            d = dict(KV.findall(line))
            clocks[int(d['f'])] = float(d['clk'])
    return frames, clocks


def read_ours(path):
    frames = collections.OrderedDict()
    passes = {}
    for line in open(path, errors='replace'):
        if line.startswith('D '):
            d = dict(KV.findall(line))
            frames.setdefault(int(d['t']), []).append(d)
        elif line.startswith('P '):
            d = dict(KV.findall(line))
            passes[(int(d['t']), int(d['s']))] = d
        elif line.startswith('F '):
            frames.setdefault(int(line.split('=')[1]), [])
    for t, ds in frames.items():
        for d in ds:
            d['pass'] = passes.get((t, int(d['s'])), {})
    return frames, passes


def read_matlog(path):
    by_n, texname, mattex = collections.defaultdict(list), {}, collections.defaultdict(list)
    if not path:
        return by_n, texname, mattex
    for line in open(path, errors='replace'):
        p = line.split()
        if line.startswith('MAT ') and len(p) > 4:
            n = int(p[3].split('=')[1])
            by_n[n].append((p[1], p[2], p[5].split('=')[1] if p[5].startswith('shader=') else ''))
        elif line.startswith('TEXHASH ') and len(p) >= 3:
            nm = os.path.basename(p[2]).replace('.nutexb', '')
            if p[2].startswith('fighter/'):
                nm = 'F:' + nm   # a fighter's own texture (the fighters are not this tool's subject: rows with one are marked)
            texname.setdefault(p[1], set()).add(nm)
        elif line.startswith('MATTEXN ') and len(p) >= 4:
            mattex[p[1]].append(p[3])
    # a hash several files share (blank or uniform first 256 bytes) names nothing
    texname = dict((h, next(iter(s)) if len(s) == 1 else '?') for h, s in texname.items())
    return by_n, texname, mattex


# ---------------------------------------------------------------------------------------------------------------------------- classes
def classify_game(ds):
    """Each draw gets d['cls']. The main target: the most-drawn full-size target with depth; hud: draws after the last full-size n=3 into a new target."""
    full = collections.Counter((d['rt'], d['rtaddr']) for d in ds if d['fs'] != '0' * 16 and d.get('zaddr', '1') != '0')
    if not full:
        return
    main_rt = max(full, key=lambda k: (int(k[0].split('x')[0]), full[k]))
    W, H = (int(v) for v in main_rt[0].split('x'))
    seen_main, after_main = False, False
    hud_addr = None
    for d in ds:
        w, h = (int(v) for v in d['rt'].split('x'))
        key = (d['rt'], d['rtaddr'])
        if d['fs'] == '0' * 16:
            d['cls'] = 'depth'
        elif key == main_rt:
            d['cls'] = 'main'
            seen_main = True
            if hud_addr:
                d['cls'] = 'hud'
        elif not seen_main and w == h:
            d['cls'] = 'shadow'
        elif (w, h) == (W // 2, H // 2) and d.get('dt') == '1' and int(d['n']) > 3:
            d['cls'] = 'lowres'
        elif hud_addr and d['rtaddr'] == hud_addr:
            d['cls'] = 'hud'
        elif seen_main and (w, h) == (W, H) and int(d['n']) == 3 and d['rtaddr'] != main_rt[1] and not hud_addr:
            d['cls'] = 'post'
            hud_addr = d['rtaddr']
        elif seen_main and (w, h) == (W, H) and hud_addr:
            d['cls'] = 'hud'
        else:
            d['cls'] = 'post'
        if d['cls'] == 'main' and int(d['n']) == 3:
            d['cls'] = 'post'   # a full-screen triangle into the scene (the half-size effects' composite)


def classify_ours(ds):
    for d in ds:
        k = d['k']
        rt = d['pass'].get('rt', '0x0')
        w, h = (int(v) for v in rt.split('x'))
        if k in ('mesh', 'mesh2d') and w == h:
            d['cls'] = 'shadow'
        elif k in ('mesh', 'mesh2d', 'vfx', 'clear'):
            d['cls'] = 'main'
        elif k == 'post':
            d['cls'] = 'post'
        else:
            d['cls'] = 'hud'


def gtex(d, texname):
    """A game draw's fragment textures by file name where the hash is known (else the size); empty on frames logged without detail."""
    names = []
    for st, tic, w, h, fmt, hh in d.get('tex', []):
        if st != 4:
            continue
        nm = texname.get(hh)
        names.append(nm if nm and nm != '?' else '%dx%d' % (w, h))
    return ','.join(names)


def gkey(d):
    """A game draw's identity across frames: class, fragment shader (8 hex), index count. Several draws of one key in a frame are counted."""
    return (d['cls'], d['fs'][:8], int(d['n']))


def okey(d):
    lbl = d.get('l', '')
    return (d['cls'], d['k'], int(d['n']), d.get('tx', '') if d['k'] == 'vfx' else '')


# ---------------------------------------------------------------------------------------------------------------------------- report
def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--game', required=True)
    ap.add_argument('--ours', required=True)
    ap.add_argument('--matlog')
    ap.add_argument('--offset', type=float)
    ap.add_argument('--out', help='the markdown report (stdout if left out)')
    ap.add_argument('--summary', help='a folder for per-frame summaries (JSON lines, one per side)')
    ap.add_argument('--frame', type=int, action='append', default=[], help='a tick to list in full (repeatable)')
    a = ap.parse_args()

    gf, clocks = read_game(a.game)
    of, _ = read_ours(a.ours)
    by_n, texname, mattex = read_matlog(a.matlog)
    if a.offset is not None:
        off = a.offset
    elif clocks:
        off = statistics.median(f - 60.0 * c for f, c in clocks.items())
    else:
        off = 430.0
    for ds in gf.values():
        classify_game(ds)
    for ds in of.values():
        classify_ours(ds)
    gticks = {f: f - off for f in gf}

    out = []
    P = out.append
    P('# Draw-call diff: game (Eden) vs ours\n')
    P('Game log `%s`: %d frames (%d..%d, ticks %.0f..%.0f), offset %.1f (%s). Ours `%s`: %d frames (ticks %d..%d).\n' % (
        os.path.basename(a.game), len(gf), min(gf), max(gf), min(gticks.values()), max(gticks.values()), off,
        'given' if a.offset is not None else ('scene clock, %d samples' % len(clocks) if clocks else 'default'), os.path.basename(a.ours), len(of),
        min(of) if of else 0, max(of) if of else 0))

    # pairs of samples
    gfr = sorted(gf)
    pairs = []
    for t in sorted(of):
        if not of[t]:
            continue
        f = min(gfr, key=lambda f: abs(gticks[f] - t))
        if abs(gticks[f] - t) <= 3:
            pairs.append((t, f))
    P('Paired samples (|tick difference| <= 3): %d.\n' % len(pairs))

    # pass structure (per class: draws per frame, min / median / max over time)
    def per_class(frames, sel):
        c = collections.defaultdict(list)
        for k in sel:
            cnt = collections.Counter(d['cls'] for d in frames[k])
            for cl in ('depth', 'shadow', 'main', 'lowres', 'post', 'hud'):
                c[cl].append(cnt.get(cl, 0))
        return c
    gc = per_class(gf, [f for _, f in pairs] or gfr)
    oc = per_class(of, [t for t, _ in pairs] or list(of))
    P('## Passes: draws per frame by class (min / median / max over the paired samples)\n')
    P('| class | game | ours |')
    P('|---|---|---|')
    for cl in ('depth', 'shadow', 'main', 'lowres', 'post', 'hud'):
        fm = lambda v: '%d / %d / %d' % (min(v), statistics.median(v), max(v)) if v else '-'
        P('| %s | %s | %s |' % (cl, fm(gc[cl]), fm(oc[cl])))
    P('')

    # timeline of the game's draw groups (class, fs, n: counted per frame) and whether ours draws that n in that class at the paired tick
    gcount = collections.defaultdict(dict)   # key -> frame -> count
    gstate = collections.defaultdict(collections.Counter)
    gtexs = collections.defaultdict(collections.Counter)
    for f in gfr:
        for d in gf[f]:
            if d['cls'] in ('main', 'lowres', 'shadow'):
                k = gkey(d)
                gcount[k][f] = gcount[k].get(f, 0) + 1
                if d['detail']:
                    gstate[k][(game_blend(d.get('bl')), d.get('dt'), d.get('dw'), d.get('cull', '?'))] += 1
                    gtexs[k][gtex(d, texname)] += 1
    opres = collections.defaultdict(set)
    ostate = collections.defaultdict(collections.Counter)
    on_by = collections.defaultdict(lambda: collections.defaultdict(int))   # (cls, n) -> tick -> count
    for t in of:
        for d in of[t]:
            if d['cls'] in ('main', 'shadow'):
                k = okey(d)
                opres[k].add(t)
                ostate[k][(our_blend(d.get('bl')), d.get('dt'), d.get('dw'), d.get('cull', '?'))] += 1
                on_by[(d['cls'], int(d['n']))][t] += 1
    pf = dict((f, t) for t, f in pairs)

    rows = []
    for k, fc in gcount.items():
        cl, fsh, n = k
        ocl = 'shadow' if cl == 'shadow' else 'main'
        gp = [f for f in fc if f in pf]
        got = [f for f in gp if on_by[(ocl, n)].get(pf[f], 0) >= 1]
        span = '%.0f-%.0f' % (min(gticks[f] for f in fc), max(gticks[f] for f in fc))
        frac = len(fc) / len(gfr)
        per = sorted(set(fc.values()))
        mat = by_n.get(n, [])
        lab = mat[0][1] if len(mat) == 1 else ('%s (+%d)' % (mat[0][1], len(mat) - 1) if mat else '')
        st = gstate[k].most_common(1)[0][0] if gstate[k] else None
        tex = '; '.join(t for t, _ in gtexs[k].most_common(2))
        fighter = 'F:' in tex
        rows.append((cl, fsh, n, tex, frac, span, len(gp), len(got), lab, st, per, fighter))

    def status(r):
        ng, ngot, fighter = r[6], r[7], r[11]
        s = 'no paired frame' if ng == 0 else 'MISSING' if ngot == 0 else ('partly (%d/%d)' % (ngot, ng)) if ngot < ng else 'drawn'
        return s + (' (fighter)' if fighter else '')
    P('## Game draw groups over time (main / lowres / shadow classes)\n')
    P('Key: class, fragment shader (8 hex), index count n; "x" = draws of the key per frame; textures = the most common sets (file names where the')
    P("texture hash is known, F: a fighter's, else the size). \"frames\" = the share of the game's sampled frames the key appears in (animated or")
    P('intermittent parts < 100 %), "ticks" its first and last match tick, "ours" = paired frames where our renderer draws a draw of the same n in the same')
    P('class / the paired frames the game draws it in.\n')
    P('| class | fs | n | x | textures | frames | ticks | ours | status | our material | game blend / dt dw / cull |')
    P('|---|---|---|---|---|---|---|---|---|---|---|')
    rank = lambda r: (r[11], 0 if status(r).startswith('MISSING') else 1 if status(r).startswith('partly') else 2, r[0], -r[2])
    rows.sort(key=rank)
    for r in rows:
        cl, fsh, n, tex, frac, span, ng, ngot, lab, st, per, fighter = r
        sts = '%s / %s%s / %s' % (st[0], st[1], st[2], st[3]) if st else '-'
        P('| %s | %s | %d | %s | %s | %.0f%% | %s | %d/%d | %s | %s | %s |' % (cl, fsh, n, '/'.join(map(str, per)), tex[:90] or '-', 100 * frac, span, ngot, ng,
                                                                       status(r), lab or '-', sts))
    P('')

    # the time dimension: keys that come and go (or change their count) over the sampled span, as tick runs, beside ours for the same n
    def runs(ticks, gap):
        out, start, prev = [], None, None
        for t in sorted(ticks):
            if start is None:
                start = prev = t
            elif t - prev > gap:
                out.append((start, prev))
                start = t
            prev = t
        if start is not None:
            out.append((start, prev))
        return out
    fstep = statistics.median([b - a for a, b in zip(gfr, gfr[1:])]) if len(gfr) > 1 else 1
    ostep = statistics.median([b - a for a, b in zip(sorted(of), sorted(of)[1:])]) if len(of) > 1 else 1
    P('## Draws that change over time (game keys present in < 98 % of the frames, or with a varying count)\n')
    P('| class | fs | n | count per frame | game tick runs | ours (same n, same class) tick runs |')
    P('|---|---|---|---|---|---|')
    for k, fc in sorted(gcount.items(), key=lambda kv: (kv[0][0], -kv[0][2])):
        per = sorted(set(fc.values()))
        if len(fc) >= 0.98 * len(gfr) and len(per) == 1:
            continue
        cl = 'shadow' if k[0] == 'shadow' else 'main'
        gr = runs([gticks[f] for f in fc], 2.5 * fstep)
        orr = runs([t for t, c in on_by[(cl, k[2])].items() if c > 0], 2.5 * ostep)
        fmt = lambda rs: ', '.join('%.0f-%.0f' % r for r in rs[:6]) + (' (+%d)' % (len(rs) - 6) if len(rs) > 6 else '') if rs else 'none'
        P('| %s | %s | %d | %s | %s | %s |' % (k[0], k[1], k[2], '/'.join(map(str, per)), fmt(gr), fmt(orr)))
    P('')

    # our draws with no game draw of that n in the class (extra / differently split)
    gn = collections.defaultdict(set)
    for k in gcount:
        gn['shadow' if k[0] == 'shadow' else 'main'].add(k[2])
    P('## Our draws with no game draw of the same index count\n')
    P('| class | kind | n | textures / label | frames | ours blend / dt dw |')
    P('|---|---|---|---|---|---|')
    for k, ts in sorted(opres.items(), key=lambda kv: (kv[0][0], kv[0][1], -kv[0][2])):
        cl, kind, n, tx = k
        if n in gn['shadow' if cl == 'shadow' else 'main']:
            continue
        st = ostate[k].most_common(1)[0][0]
        P('| %s | %s | %d | %s | %.0f%% | %s / %s%s |' % (cl, kind, n, tx or '-', 100 * len(ts) / max(1, len(of)), st[0], st[1], st[2]))
    P('')

    # state differences for matched groups (by n and class)
    P('## State differences of matched draws (blend class, depth test / write)\n')
    P('| class | n | game fs | our material | game | ours |')
    P('|---|---|---|---|---|---|')
    ost_by_n = collections.defaultdict(collections.Counter)
    for k, c in ostate.items():
        ost_by_n[('shadow' if k[0] == 'shadow' else 'main', k[2])].update(c)
    for r in rows:
        cl, fsh, n, tex, frac, span, ng, ngot, lab, st = r[:10]
        if not st or ngot == 0 or cl == 'shadow':
            continue
        o = ost_by_n.get(('main', n))
        if not o:
            continue
        os_ = o.most_common(1)[0][0]
        if (st[0], st[1], st[2]) != (os_[0], os_[1], os_[2]):
            P('| %s | %d | %s | %s | %s %s%s | %s %s%s |' % (cl, n, fsh, lab or '-', st[0], st[1], st[2], os_[0], os_[1], os_[2]))
    P('')

    # effects over time: the game's non-opaque main / lowres draws per sampled tick vs our vfx draws
    P('## Effects over time (non-opaque main + lowres draws per frame: game vs ours)\n')
    P('| tick | game draws (groups) | game lowres | ours vfx | ours translucent mesh |')
    P('|---|---|---|---|---|')
    dpairs = [(t, f) for t, f in pairs if gf[f] and gf[f][0]['detail']] or pairs   # (frames logged with their state)
    step = max(1, len(dpairs) // 24)
    for t, f in dpairs[::step]:
        gm = [d for d in gf[f] if d['cls'] == 'main' and d['detail'] and game_blend(d.get('bl')) != 'opaque']
        gl = [d for d in gf[f] if d['cls'] == 'lowres']
        ov = [d for d in of[t] if d['k'] == 'vfx']
        om = [d for d in of[t] if d['k'] in ('mesh', 'mesh2d') and our_blend(d.get('bl')) != 'opaque']
        P('| %d | %s | %d | %d | %d |' % (t, ('%d (%d)' % (len(gm), len(set(gkey(d) for d in gm)))) if gf[f][0]['detail'] else '(no detail)', len(gl), len(ov), len(om)))
    P('')

    for t in a.frame:
        if t not in of:
            continue
        det = [g for g in gfr if gf[g] and gf[g][0]['detail']] or gfr   # (the nearest frame logged with its state, else the nearest)
        f = min(det, key=lambda f: abs(gticks[f] - t))
        P('## Frame at tick %d (game frame %d, tick %.0f)\n' % (t, f, gticks[f]))
        P('Game:\n```')
        for i, d in enumerate(gf[f]):
            P('%3d %-6s %s n=%-6s %-9s %-6s d%s%s %s %s' % (i, d['cls'], d['fs'][:8], d['n'], d['rt'], game_blend(d.get('bl')) if d['detail'] else '-', d.get('dt'), d.get('dw'),
                                                    d.get('cull', ''), gtex(d, texname)[:80]))
        P('```\nOurs:\n```')
        for i, d in enumerate(of[t]):
            P('%3d %-6s %-6s n=%-6s %-9s %-6s d%s%s %s %s' % (i, d['cls'], d['k'], d['n'], d['pass'].get('rt', ''), our_blend(d.get('bl')), d.get('dt', '-'),
                                                    d.get('dw', '-'), d.get('tx', ''), d.get('l', '')))
        P('```\n')

    text = '\n'.join(out) + '\n'
    if a.out:
        open(a.out, 'w').write(text)
    else:
        sys.stdout.write(text)

    if a.summary:   # compact per-frame summaries: the draw keys of each frame as hashes of their identities, by class
        os.makedirs(a.summary, exist_ok=True)
        with open(os.path.join(a.summary, 'game_frames.jsonl'), 'w') as fo:
            for f in gfr:
                c = collections.Counter(d['cls'] for d in gf[f])
                fo.write(json.dumps({'frame': f, 'tick': round(gticks[f], 1), 'classes': c, 'keys': sorted(set('%s:%s:%d' % gkey(d) for d in gf[f]))}) + '\n')
        with open(os.path.join(a.summary, 'ours_frames.jsonl'), 'w') as fo:
            for t in of:
                c = collections.Counter(d['cls'] for d in of[t])
                fo.write(json.dumps({'tick': t, 'classes': c, 'keys': sorted(set('%s:%s:%d' % okey(d)[:3] for d in of[t]))}) + '\n')


if __name__ == '__main__':
    main()
