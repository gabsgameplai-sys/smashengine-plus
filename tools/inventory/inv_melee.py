#!/usr/bin/env python3
"""The inventory's Melee family: Melee NTSC 1.02 ('melee'), FRONTEND §3.16.

    python3 tools/inventory/inv_melee.py [--sources melee]

Melee (the disc, read through `sminv melee`, the engine's GameCube image reader):
  - stages: every Gr*.dat the decomp's gr modules load (gr/forward.h GrKind), with the stage select's icon
    where the stage has one (MnSlMap.usd: the 64x56 icon TexAnims; mnstagesel.c's table gives each VS stage
    its icon number x9: stacked icons alternate between two TexAnims at frame x9/2 + 2, the two large icons
    and the five special ones have their own; claim melee.ui.sss-icons);
  - music: every audio/*.hps (lbaudio_ax.c hps_files), titled from the file name, the stages that play it
    from each stage file's grGroundParam rows (the stage's own StKind row: main and alternate song), and
    a 30 s clip decoded by the engine's .hps reader (melee_audio.h melee_hps_*).
"""
import argparse
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from inv_common import OUT, SMINV, STUFF, TMP, Inv, ensure_dir, run  # noqa: E402

MELEE_ISO = os.path.join(STUFF, 'melee_usa.iso')
WORK_MELEE = os.path.join(OUT, 'work', 'melee')
ARTDEC = os.path.join(os.path.dirname(SMINV), 'artdec')

# --- vanilla stages: (GrKind, id = the gr module's name, file, title, StKind or None, kind) -------------------
# ref: melee src/melee/gr/forward.h GrKind / StKind, gr/gr*.c (the files), the stage select's names.
VS, ADV, SOLO, OTHER = 'vs', 'adventure', '1p', 'other'
T = [('tmario', 'TMr', 'Mario'), ('tcaptain', 'TCa', 'Captain Falcon'), ('tclink', 'TCl', 'Young Link'),
     ('tdonkey', 'TDk', 'Donkey Kong'), ('tdrmario', 'TDr', 'Dr. Mario'), ('tfalco', 'TFc', 'Falco'), ('tfox', 'TFx', 'Fox'),
     ('ticeclimber', 'TIc', 'Ice Climbers'), ('tkirby', 'TKb', 'Kirby'), ('tkoopa', 'TKp', 'Bowser'), ('tlink', 'TLk', 'Link'),
     ('tluigi', 'TLg', 'Luigi'), ('tmars', 'TMs', 'Marth'), ('tmewtwo', 'TMt', 'Mewtwo'), ('tness', 'TNs', 'Ness'),
     ('tpeach', 'TPe', 'Peach'), ('tpichu', 'TPc', 'Pichu'), ('tpikachu', 'TPk', 'Pikachu'), ('tpurin', 'TPr', 'Jigglypuff'),
     ('tsamus', 'TSs', 'Samus'), ('tseak', 'TSk', 'Sheik'), ('tyoshi', 'TYs', 'Yoshi'), ('tzelda', 'TZd', 'Zelda'),
     ('tgamewatch', 'TGw', 'Mr. Game & Watch'), ('temblem', 'TFe', 'Roy'), ('tganon', 'TGn', 'Ganondorf')]
STAGES = [
    (0x01, 'test', 'GrTe.dat', 'Test Stage', 0x01, OTHER),
    (0x02, 'castle', 'GrCs.dat', "Princess Peach's Castle", 0x04, VS),
    (0x03, 'rcruise', 'GrRc.dat', 'Rainbow Cruise', 0x0B, VS),
    (0x04, 'kongo', 'GrKg.dat', 'Kongo Jungle', 0x05, VS),
    (0x05, 'garden', 'GrGd.dat', 'Jungle Japes', 0x0C, VS),
    (0x06, 'greatbay', 'GrGb.dat', 'Great Bay', 0x0D, VS),
    (0x07, 'shrine', 'GrSh.dat', 'Temple', 0x0E, VS),
    (0x08, 'zebes', 'GrZe.dat', 'Brinstar', 0x06, VS),
    (0x09, 'kraid', 'GrKr.dat', 'Brinstar Depths', 0x0F, VS),
    (0x0A, 'story', 'GrSt.dat', "Yoshi's Story", 0x08, VS),
    (0x0B, 'yorster', 'GrYt.dat', "Yoshi's Island", 0x10, VS),
    (0x0C, 'izumi', 'GrIz.dat', 'Fountain of Dreams', 0x02, VS),
    (0x0D, 'greens', 'GrGr.dat', 'Green Greens', 0x11, VS),
    (0x0E, 'corneria', 'GrCn.dat', 'Corneria', 0x07, VS),
    (0x0F, 'venom', 'GrVe.dat', 'Venom', 0x16, VS),
    (0x10, 'pstadium', 'GrPs.dat', 'Pokémon Stadium', 0x03, VS),
    (0x11, 'pura', 'GrPu.dat', 'Poké Floats', 0x17, VS),
    (0x12, 'mutecity', 'GrMc.dat', 'Mute City', 0x0A, VS),
    (0x13, 'bigblue', 'GrBb.dat', 'Big Blue', 0x18, VS),
    (0x14, 'onett', 'GrOt.dat', 'Onett', 0x09, VS),
    (0x15, 'fourside', 'GrFs.dat', 'Fourside', 0x12, VS),
    (0x16, 'icemt', 'GrIm.dat', 'Icicle Mountain', 0x19, VS),
    (0x18, 'inishie1', 'GrI1.dat', 'Mushroom Kingdom', 0x13, VS),
    (0x19, 'inishie2', 'GrI2.dat', 'Mushroom Kingdom II', 0x14, VS),
    (0x1B, 'flatzone', 'GrFz.dat', 'Flat Zone', 0x1B, VS),
    (0x1C, 'oldpupupu', 'GrOp.dat', 'Dream Land (N64)', 0x1C, VS),
    (0x1D, 'oldyoshi', 'GrOy.dat', "Yoshi's Island (N64)", 0x1D, VS),
    (0x1E, 'oldkongo', 'GrOk.dat', 'Kongo Jungle (N64)', 0x1E, VS),
    (0x1F, 'kinokoroute', 'GrNKr.dat', 'Mushroom Kingdom (Adventure)', None, ADV),
    (0x20, 'shrineroute', 'GrNSr.dat', 'Underground Maze', None, ADV),
    (0x21, 'zebesroute', 'GrNZr.dat', 'Brinstar Escape Shaft', None, ADV),
    (0x22, 'bigblueroute', 'GrNBr.dat', 'F-Zero Grand Prix', None, ADV),
    (0x24, 'battle', 'GrNBa.dat', 'Battlefield', 0x1F, VS),
    (0x25, 'last', 'GrNLa.dat', 'Final Destination', 0x20, VS),
    (0x26, 'figureget', 'GrNFg.dat', 'Trophy Collector (Lottery)', None, OTHER),
    (0x27, 'pushon', 'GrNPo.dat', 'Race to the Finish', None, SOLO),
] + [(0x28 + i, k, 'Gr%s.dat' % f, 'Break the Targets: %s' % n, None, SOLO) for i, (k, f, n) in enumerate(T)] + [
    (0x42, 'heal', 'GrHe.dat', 'All-Star Rest Area', None, SOLO),
    (0x43, 'homerun', 'GrHr.dat', 'Home-Run Stadium', None, SOLO),
    (0x44, 'figure1', 'GrEF1.dat', 'Trophy Tussle 1 (Goomba)', None, SOLO),
    (0x45, 'figure2', 'GrEF2.dat', 'Trophy Tussle 2 (Entei)', None, SOLO),
    (0x46, 'figure3', 'GrEF3.dat', "Trophy Tussle 3 (Majora's Mask)", None, SOLO),
]
ENGINE = {'last', 'battle', 'story', 'oldpupupu', 'izumi', 'pstadium', 'kongo', 'pura', 'corneria', 'garden'}   # assetcache.c kMeleeStages
KIND_NOTE = {VS: 'VS stage (on the stage select)', ADV: 'Adventure-mode stage (not on the stage select)',
             SOLO: '1-player / event stage (not on the stage select)', OTHER: 'not a playable stage (menu or test)'}
EXTRA_FILES = {'pstadium': 'GrPs.usd, GrPs1-4.dat (the four transformations)', 'corneria': 'GrCn.usd',
               'onett': 'GrOt.usd', 'venom': 'GrVe.usd', 'homerun': 'GrHr.usd'}

# The vanilla stage select's icon number per StKind (mnstagesel.c mnStageSel_803F06D0: x9, stkind), and where
# each number's image is in MnSlMap.usd: stacked icons alternate TexAnims (even x9 / odd x9, frame x9/2 + 2), the
# large pair (0x16, 0x17) and the special five (0x18..0x1C) are their own TexAnims (frame x9 - 0x16 + 2 and
# x9 - 0x16). The TexAnim offsets are the 1.02 disc's (checked by eye against the images).
SSS_X9 = {0x04: 0x00, 0x0B: 0x01, 0x05: 0x02, 0x0C: 0x03, 0x0D: 0x04, 0x0E: 0x05, 0x08: 0x08, 0x10: 0x09,
          0x02: 0x0A, 0x11: 0x0B, 0x07: 0x0C, 0x16: 0x0D, 0x06: 0x06, 0x0F: 0x07, 0x09: 0x12, 0x12: 0x13,
          0x0A: 0x10, 0x18: 0x11, 0x03: 0x0E, 0x17: 0x0F, 0x13: 0x14, 0x14: 0x15, 0x19: 0x16, 0x1B: 0x17,
          0x1F: 0x18, 0x20: 0x19, 0x1C: 0x1A, 0x1D: 0x1B, 0x1E: 0x1C}
SSS_EVEN, SSS_ODD, SSS_LARGE, SSS_SPECIAL = '0969ec', '096834', '097ef8', '097770'


def sss_icon_file(x9):
    if x9 < 0x16:
        return '%s_%03d.png' % (SSS_ODD if x9 & 1 else SSS_EVEN, x9 // 2 + 2)
    if x9 < 0x18:
        return '%s_%03d.png' % (SSS_LARGE, x9 - 0x16 + 2)
    return '%s_%03d.png' % (SSS_SPECIAL, x9 - 0x16)


# Songs that serve several uses: named after the VS stage they are the main song of.
TITLE_FIX = {'sp_zako': 'Battlefield', 'sp_end': 'Final Destination'}


# --- helpers ----------------------------------------------------------------------------------------

def sminv(*args, stdin=None):
    r = run([SMINV, 'melee'] + list(args), input=stdin, capture_output=True, text=True)
    if r.returncode != 0:
        print('sminv melee %s: %s' % (args[0], r.stderr.strip()[-300:]), file=sys.stderr)
    return r.stdout


def listing(iso, cache):
    """{path: (size, hash)} for every file on a disc, cached under work/ by the image's size and mtime."""
    st = os.stat(iso)
    key = '%d-%d' % (st.st_size, int(st.st_mtime))
    p = cache + '.ls'
    if os.path.exists(p):
        lines = open(p, encoding='utf-8', errors='replace').read().splitlines()
        if lines and lines[0] == key:
            return {a: (int(b), c) for a, b, c in (l.split('\t') for l in lines[1:])}
    out = sminv('ls', iso)
    with open(p, 'w', encoding='utf-8') as f:
        f.write(key + '\n' + out)
    return {a: (int(b), c) for a, b, c in (l.split('\t') for l in out.splitlines() if l.count('\t') == 2)}


def extract(iso, paths, dest):
    ensure_dir(dest)
    sminv('extract', iso, dest, stdin=''.join(p + '\n' for p in paths))
    return {p: os.path.join(dest, p) for p in paths if os.path.exists(os.path.join(dest, p))}


def ground(iso, files):
    """{file: [(stkind, main, alt, rule, chance)]} from grGroundParam."""
    rows = {}
    for line in sminv('ground', iso, *files).splitlines():
        f, *v = line.split('\t')
        rows.setdefault(f, []).append(tuple(int(x) for x in v))
    return rows


def hps_names():
    return [l.split('\t')[1] for l in sminv('hps-names').splitlines()]


def decode_tex(path, outdir):
    """artdec melee-tex: {png basename: path}."""
    ensure_dir(outdir)
    r = run([ARTDEC, 'melee-tex', path, outdir], capture_output=True, text=True)
    out = {}
    for l in r.stdout.splitlines():
        v = l.split()
        if len(v) >= 3:
            out[v[0]] = os.path.join(outdir, v[0])
            decode_tex.size[out[v[0]]] = (int(v[1]), int(v[2]))
    return out


decode_tex.size = {}


def tid_of(file):
    """A track id from an .hps file name: its stem, spaces and quotes made '_'."""
    s = os.path.splitext(os.path.basename(file))[0]
    return re.sub(r'[\s"\\:]+', '_', s).strip('_')


# --- the sources --------------------------------------------------------------------------------------

def do_melee():
    inv = Inv('melee', notes='The NTSC 1.02 disc through the engine\'s readers (sminv melee). Stage titles from the '
              'decomp\'s GrKind comments and the stage select; icons from MnSlMap.usd; song titles from the '
              'file names; stage music from each stage\'s grGroundParam row (main, alternate).')
    files = listing(MELEE_ISO, os.path.join(ensure_dir(WORK_MELEE), 'disc'))
    got = extract(MELEE_ISO, ['MnSlMap.usd'], WORK_MELEE)
    tex = decode_tex(got['MnSlMap.usd'], os.path.join(WORK_MELEE, 'mnslmap')) if 'MnSlMap.usd' in got else {}
    rows = ground(MELEE_ISO, [s[2] for s in STAGES if s[2] in files])
    names = hps_names()
    song_stages = {}
    for gk, sid, file, title, stk, kind in STAGES:
        if file not in files:
            inv.gap('stage', sid, '%s is not on the disc' % file)
            continue
        r = rows.get(file, [])
        own = [x for x in r if stk is not None and x[0] == stk] or r
        songs = []
        for _stk, main, alt, _rule, _ch in own:
            for s in (main, alt):
                if 0 <= s < len(names) and names[s] not in songs:
                    songs.append(names[s])
        for s in songs:
            song_stages.setdefault(s, []).append(sid)
        img = None
        if stk in SSS_X9 and SSS_X9[stk] is not None:
            png = tex.get(sss_icon_file(SSS_X9[stk]))
            img = inv.image(png, sid) if png else None
            if not img:
                inv.gap('image', sid, 'no icon decoded at %s' % sss_icon_file(SSS_X9[stk]))
        note = KIND_NOTE[kind] + ('; also ' + EXTRA_FILES[sid] if sid in EXTRA_FILES else '')
        alt = [x for x in own if x[2] >= 0]
        if alt:
            note += '; alternate song rule %d, chance %d' % (alt[0][3], alt[0][4])
        inv.stage(sid, title, internal='%s (GrKind 0x%02X)' % (file, gk), engine='melee:' + sid if sid in ENGINE else None,
                  image=img, image_kind='icon' if img else None, tracks=songs, series=kind, notes=note)
    inv.gap('stage', 'akaneia, icetop', 'GrKind 0x1A (Akaneia) and 0x17 (Ice Top) have no stage file on the disc')
    # music
    hps = sorted(p for p in files if p.startswith('audio/') and p.endswith('.hps') and p.count('/') == 1)
    paths = extract(MELEE_ISO, hps, WORK_MELEE)
    clips = inv.clips('hps', [(tid_of(p), paths[p]) for p in hps if p in paths])
    for p in hps:
        tid = tid_of(p)
        base = os.path.basename(p)
        title, src = tid.replace('_', ' '), 'file name'
        if tid in TITLE_FIX:
            title, src = TITLE_FIX[tid], 'the stage it plays on'
        else:
            inv.gap('title', tid, 'no title source on the disc; titled from the file name')
        inv.track(tid, title, file=p, fmt='hps', stages=song_stages.get(tid, []), title_src=src, clip=clips.get(tid),
                  notes='hps_files #%d' % names.index(tid) if tid in names else 'not in hps_files')
    for s in names:
        if 'audio/%s.hps' % s not in files:
            inv.gap('music', s, 'in hps_files but not on the disc')
    inv.save()


def main(sources=None):
    sources = set(sources or ['melee'])
    ensure_dir(os.path.join(TMP, 'melee'))
    if 'melee' in sources:
        do_melee()


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('--sources', default='melee')
    main(ap.parse_args().sources.split(','))
