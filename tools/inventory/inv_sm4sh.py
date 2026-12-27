#!/usr/bin/env python3
"""The inventory's Smash 4 family: Smash 4 (Wii U 1.1.7 + DLC .wua)
(tools/inventory/inventory.py runs main(); FRONTEND §3.16).

Smash 4 (the .wua through `sminv sm4sh ...`, the engine's sm4sh_disc / sm4sh_fs readers):
  stages   every stage/melee/<folder> of the resource tree; display names are melee.msbt's
           MmelStageN_<folder> (claim sm4sh.ui.stage-names); an Ω form (stage/end/<folder>) is noted on its
           stage, not listed twice; preview art ui/replace/stage/stage_11_<folder>.nut (1024x512), else stage_10.
  music    every content/sound/bgm/snd_bgm_*.nus3bank (base + update; the DLC title holds no songs): titles from
           param/ui/ui_sound_db.bin (BGM id -> "SOUND<n>") and ui/message/sound.msbt (MsndN_ title, MsndS_
           source game; claim sm4sh.ui.sound-db), the BGM id <-> file by bgm_property.mpb's total samples (claim
           sm4sh.audio.bgm-file), stages from bgm_mymusic.mmb's lists (claim sm4sh.audio.mymusic-stages), duration
           and loop from the IDSP header, a 30 s clip decoded from the image.

    python3 tools/inventory/inv_sm4sh.py [--sources sm4sh]
"""
import argparse
import collections
import concurrent.futures
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from inv_common import (BUILD, JOBS, ARTDEC, OUT, SMINV, STUFF, TMP, WORK, Inv, ensure_dir, run,  # noqa: E402
                        safe_name)

WUA = os.path.join(STUFF, 'smash_wiiu_dlc.wua')
W4 = os.path.join(WORK, 'sm4sh')
FS = os.path.join(W4, 'fs')            # resource files read out of the .wua (data/ paths)
T4 = os.path.join(TMP, 'sm4sh')

# Each Smash 4 stage's My Music list (bgm_mymusic.mmb index). Lists 0..46 are the base game's stages in the
# game's internal stage order, 85..93 the DLC's; matched by content (each list's songs against the stage),
# End_f 2 and BattleField_f 0 as Sm4shExplorer's BGMStageDB says (claim sm4sh.audio.mymusic-stages).
STAGE_LIST = {
    'BattleField_f': 0, 'BattleFieldL_f': 1, 'End_f': 2, 'MarioU': 3, 'Galaxy': 4, 'XDolpic': 5, 'MarioKart': 6,
    'XKart': 7, 'XMansion': 8, 'DKReturns': 9, '64Jungle': 10, 'Skyward': 11, 'XOldin': 12, 'DxShrine': 13,
    'Metroid': 14, 'XNorfair': 15, 'XFzero': 16, 'YoshiU': 17, 'DxYorster': 18, 'Cave': 19, 'XHalberd': 20,
    'Assault': 21, 'XStarfox': 22, 'Kalos': 23, 'XStadium': 24, 'DxOnett': 25, 'Colloseum_f': 26, 'XEmblem': 27,
    'Gw3': 28, 'Angeland': 29, 'XPalutena': 30, 'Gamer': 31, 'PikminU': 32, 'Village2': 33, 'XVillage': 34,
    'WiiFit': 35, 'PunchOut': 36, 'PunchOut2': 37, 'XenoBlade': 38, 'DuckHunt': 39, 'XDonkey': 40, 'Wrecking': 41,
    'Pilotwings': 42, 'Wufu': 43, 'Windyhill': 44, 'Wily': 45, 'Pacland': 46,
    'Miiverse': 85, 'StreetFighter_f': 86, 'Pupupuland64_f': 87, 'PeachCastle64_f': 88, 'Hyrule64_f': 89,
    'XPirates_f': 90, 'MarioMaker_f': 91, 'Midgar_f': 92, 'Umbra_f': 93,
}
# Folders whose message label isn't their own name.
MSG_NAME = {'BattleFieldL_f': 'BattleField_l', 'DxShrine': 'Temple'}
# Folders the game ships but doesn't offer (no name in the messages, no select art, no My Music list).
LEFTOVER = {'3DLand': 'Super Mario 3D Land (the 3DS version\'s stage; not offered on Wii U)',
            'Default': 'a default/test stage folder', 'XMarioPast': 'Mario Bros. (Brawl; not offered on Wii U)'}
ENGINE = {'End_f': 'sm4sh:End_f', 'BattleField_f': 'sm4sh:BattleField_f'}


def sminv(args, inp=None, env=None):
    e = dict(os.environ, SDL_AUDIO_DRIVER='dummy')
    if env:
        e.update(env)
    r = subprocess.run([SMINV] + args, input=inp, capture_output=True, text=True, env=e)
    return r.stdout


def cached(path, make):
    if not os.path.exists(path):
        ensure_dir(os.path.dirname(path))
        out = make()
        with open(path + '.part', 'w') as f:
            f.write(out)
        os.replace(path + '.part', path)
    return open(path).read()


def fs_get(paths):
    """Resource files out of the .wua into FS (kept: the cache drive)."""
    want = [p for p in paths if not os.path.exists(os.path.join(FS, p))]
    if want:
        sminv(['sm4sh', 'fs-get', WUA, FS], '\n'.join(want) + '\n')
    return {p: os.path.join(FS, p) for p in paths if os.path.exists(os.path.join(FS, p))}


# --- message and param readers ---------------------------------------------------------------------

def msbt(path):
    """{label: text} of a Wii U MSBT (MsgStdBn: LBL1 labels, TXT2 UTF-16 texts)."""
    b = open(path, 'rb').read()
    if b[:8] != b'MsgStdBn':
        return {}
    E = '>' if b[8:10] == b'\xfe\xff' else '<'
    nsec = struct.unpack(E + 'H', b[0xE:0x10])[0]
    o, labels, texts = 0x20, {}, []
    for _ in range(nsec):
        mag, size = b[o:o + 4], struct.unpack(E + 'I', b[o + 4:o + 8])[0]
        d = b[o + 0x10:o + 0x10 + size]
        if mag == b'LBL1':
            for i in range(struct.unpack(E + 'I', d[:4])[0]):
                cnt, p = struct.unpack(E + 'II', d[4 + 8 * i:12 + 8 * i])
                for _ in range(cnt):
                    n = d[p]
                    labels[struct.unpack(E + 'I', d[p + 1 + n:p + 5 + n])[0]] = d[p + 1:p + 1 + n].decode('ascii', 'replace')
                    p += 5 + n
        elif mag == b'TXT2':
            n = struct.unpack(E + 'I', d[:4])[0]
            offs = list(struct.unpack(E + '%dI' % n, d[4:4 + 4 * n])) + [size]
            for i in range(n):
                t = d[offs[i]:offs[i + 1]].decode('utf-16-be' if E == '>' else 'utf-16-le', 'replace')
                texts.append(re.sub(r'\x0e.*?\x00', '', t.split('\x00')[0] if t.endswith('\x00') else t).replace('\x00', ''))
        o = (o + 0x10 + size + 15) & ~15
    return {labels.get(i, '#%d' % i): t.strip() for i, t in enumerate(texts)}


def params(path):
    """A Smash 4 PARAM file (claim sm4sh.fmt.param) as a list of groups: a group is a list of entries."""
    b = open(path, 'rb').read()
    o, groups = 8, [[0, []]]
    sz = {1: ('b', 1), 2: ('B', 1), 3: ('>h', 2), 4: ('>H', 2), 5: ('>i', 4), 6: ('>I', 4), 7: ('>f', 4)}
    while o < len(b):
        t = b[o]
        o += 1
        if t in sz:
            f, n = sz[t]
            groups[-1][1].append(struct.unpack(f, b[o:o + n])[0])
            o += n
        elif t == 8:
            n = struct.unpack('>i', b[o:o + 4])[0]
            groups[-1][1].append(b[o + 4:o + 4 + n].split(b'\0')[0].decode('latin1'))
            o += 4 + n
        elif t == 0x20:
            groups.append([struct.unpack('>i', b[o:o + 4])[0], []])
            o += 4
        else:
            break
    out = []
    for cnt, vals in groups:
        per = len(vals) // cnt if cnt else 0
        out.append([vals[i * per:(i + 1) * per] for i in range(cnt)] if cnt else vals)
    return out


def mmb_lists(path):
    """{list: [(bgm id, index, sub-index, rarity)]} of a bgm_mymusic.mmb."""
    res = {}
    for line in sminv(['sm4sh', 'mmb', path]).splitlines():
        d = json.loads(line)
        res[d['list']] = [tuple(e) for e in d['entries']]
    return res


def mpb_entries(path):
    return [json.loads(line) for line in sminv(['sm4sh', 'mpb', path]).splitlines()]


def decode_nut(nut, tag):
    """The first image of a .nut as a temporary PNG path (TMP), or None."""
    out = ensure_dir(os.path.join(T4, 'dec', tag))
    r = subprocess.run([ARTDEC, 'nut', nut, out], capture_output=True, text=True)
    for line in r.stdout.splitlines():
        p = line.split()
        if len(p) >= 4:
            return os.path.join(out, p[0])
    return None


def file_md5(path):
    h = hashlib.md5()
    with open(path, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest()


# --- Smash 4 -------------------------------------------------------------------------------------

def sm4sh_tables():
    """Everything Smash 4 needs: resource listing, names, sound db, BGM files."""
    ensure_dir(W4)
    fs_tsv = cached(os.path.join(W4, 'fs.tsv'), lambda: sminv(['sm4sh', 'fs-ls', WUA]))
    files = {}
    for line in fs_tsv.splitlines():
        p = line.split('\t')
        if len(p) >= 2:
            files[p[0]] = int(p[1])
    heads = [json.loads(x) for x in cached(os.path.join(W4, 'bgm_heads.jsonl'),
                                           lambda: sminv(['sm4sh', 'bgm-heads', WUA])).splitlines()]
    got = fs_get(['ui/message/sound.msbt', 'ui/message/melee.msbt', 'param/ui/ui_sound_db.bin',
                  'sound/config/bgm_mymusic.mmb', 'sound/config/bgm_property.mpb'])
    smsg = msbt(got['ui/message/sound.msbt'])
    mmsg = msbt(got['ui/message/melee.msbt'])
    sdb = params(got['param/ui/ui_sound_db.bin'])[3]   # one entry per sound test row: [row, BGM id, ..., 'SOUND<n>', ...]
    label = {}
    for e in sdb:
        lab = next((v for v in e if isinstance(v, str) and v.startswith('SOUND')), None)
        if lab:
            label.setdefault(e[1], lab)
    mpb = mpb_entries(got['sound/config/bgm_property.mpb'])
    lists = mmb_lists(got['sound/config/bgm_mymusic.mmb'])
    # BGM id <-> file by total samples; ties (a song shipped twice: the Super Mario Maker "SMMLink" copies,
    # the fighters' victory fanfares that share a length) pair in order, both sorted.
    by_s_bgm, by_s_file = collections.defaultdict(list), collections.defaultdict(list)
    for e in mpb:
        by_s_bgm[e['samples']].append(e['bgm'])
    for h in heads:
        by_s_file[h['samples']].append(h['path'])
    file_bgm, tied = {}, set()
    for s, paths in by_s_file.items():
        bgms = sorted(by_s_bgm.get(s, []))
        paths = sorted(paths)
        for p, b in zip(paths, bgms):
            file_bgm[p] = b
            if len(paths) > 1 or len(bgms) > 1:
                tied.add(p)
    return dict(files=files, heads=heads, smsg=smsg, mmsg=mmsg, label=label, mpb=mpb, lists=lists,
                file_bgm=file_bgm, tied=tied)


def track_id(path):
    return os.path.basename(path)[len('snd_bgm_'):-len('.nus3bank')] if os.path.basename(path).startswith('snd_bgm_') \
        else os.path.basename(path).rsplit('.', 1)[0]


def fallback_title(tid):
    m = re.match(r'Z\d+_F_(\w+)$', tid)
    if m:
        return 'Victory fanfare (%s)' % m.group(1), 'file name (a fighter\'s victory theme)'
    return tid, 'file name (no title in the sound test tables)'


def wua_clips(inv, items, kind='sm4sh'):
    """Clips decoded straight from the .wua: items [(track id, title, path)] -> {track id: info}."""
    cache_p = os.path.join(OUT, 'data', '%s.clips.json' % inv.sid)
    try:
        cache = json.load(open(cache_p))
    except (OSError, ValueError):
        cache = {}
    res, todo = {}, []
    for tid, title, path, size in items:
        out = os.path.join(OUT, 'audio', inv.sid, safe_name(tid) + '.ogg')
        key = 'wua|%s|%s|%d' % (title, path, size)
        c = cache.get(tid)
        if c and c.get('key') == key and (not c.get('clip') or os.path.exists(c['clip'])):
            res[tid] = c
        else:
            todo.append((tid, '%s\t%s\t%s\n' % (title, path, out), '%s:%s' % (title, path), key))
    if todo:
        chunks = [todo[i::JOBS] for i in range(JOBS) if todo[i::JOBS]]

        def work(chunk):
            got = {}
            for line in sminv(['sm4sh', 'clips', WUA], ''.join(c[1] for c in chunk)).splitlines():
                try:
                    d = json.loads(line)
                except ValueError:
                    continue
                got[d['in']] = d
            return [(tid, key, got.get(name, {'ok': False, 'err': 'no output'})) for tid, _, name, key in chunk]

        with concurrent.futures.ThreadPoolExecutor(len(chunks)) as ex:
            for part in ex.map(work, chunks):
                for tid, key, d in part:
                    d['key'] = key
                    res[tid] = cache[tid] = d
        with open(cache_p, 'w') as f:
            json.dump(cache, f)
    return res


def stage_art(inv, folder, files, root_files=None, root=None):
    """The stage's preview (stage_11, else stage_10, else stage_12): img path, kind."""
    names = [folder] + ([MSG_NAME[folder]] if folder in MSG_NAME else [])
    for k, kind in (('stage_11', 'preview'), ('stage_10', 'icon'), ('stage_12', 'preview')):
        for d in ('ui/replace/stage', 'ui/replace/append/stage'):   # append: the DLC stages' (update)
            for n in names:
                p = '%s/%s/%s_%s.nut' % (d, k, k, n)
                src = None
                if root and os.path.exists(os.path.join(root, p)):
                    src = os.path.join(root, p)
                elif root is None and p in files:
                    src = fs_get([p]).get(p)
                if src:
                    png = decode_nut(src, '%s_%s_%s' % (inv.sid, k, n))
                    img = inv.image(png, folder) if png else None
                    if img:
                        return img, kind
    return None, None


def do_sm4sh(tb):
    inv = Inv('sm4sh', notes='Wii U 1.1.7 + DLC (.wua) through the engine\'s readers. Stages: stage/melee folders; an '
                             'Ω form is noted on its stage. Titles from the sound test tables (ui_sound_db + sound.msbt). '
                             'Clips decoded from the loose IDSP banks.')
    files = tb['files']
    # --- music
    track_stages = collections.defaultdict(list)
    bgm_file = {b: p for p, b in tb['file_bgm'].items()}
    stage_tracks = {}
    folders = sorted({p.split('/')[2] for p in files if p.startswith('stage/melee/') and p.count('/') >= 3})
    for f in folders:
        lst = STAGE_LIST.get(f)
        ids = []
        for bgm, _idx, _sub, _rar in tb['lists'].get(lst, []) if lst is not None else []:
            p = bgm_file.get(bgm)
            if p and track_id(p) not in ids:
                ids.append(track_id(p))
                track_stages[track_id(p)].append(f)
        stage_tracks[f] = ids
    items = [(track_id(h['path']), h['title'], h['path'], h['size']) for h in tb['heads']]
    clips = wua_clips(inv, items)
    titled = {}
    for h in tb['heads']:
        lab = tb['label'].get(tb['file_bgm'].get(h['path']))
        t = tb['smsg'].get('MsndN_' + lab, '') if lab else ''
        m = re.match(r'^([A-Z]+\d+)_', track_id(h['path']))
        if t and m:
            titled.setdefault(m.group(1), t)
    for h in sorted(tb['heads'], key=lambda h: track_id(h['path'])):
        tid = track_id(h['path'])
        bgm = tb['file_bgm'].get(h['path'])
        lab = tb['label'].get(bgm)
        title = tb['smsg'].get('MsndN_' + lab, '') if lab else ''
        series = tb['smsg'].get('MsndS_' + lab, '') if lab else ''
        src = 'ui_sound_db.bin %s + sound.msbt MsndN_%s' % ('BGM %d' % bgm if bgm is not None else '', lab) if title else ''
        if not title:
            # a variant of a titled song (A45a_..._SMMLink: Super Mario Maker's copy; SF01b_..._Pinch: the
            # low-health version) takes that song's title
            m = re.match(r'^([A-Z]+\d+)[a-z]_', tid)
            base = titled.get(m.group(1)) if m else None
            if base:
                title, src = base + (' (Super Mario Maker)' if 'SMMLink' in tid else ' (pinch)' if 'Pinch' in tid else ' (variant)'), \
                    'the title of %s\'s base song' % m.group(1)
            else:
                title, src = fallback_title(tid)
                if not src.startswith('file name (a fighter'):
                    inv.gap('title', tid, 'no sound-test row for BGM %s; title from the file name' % bgm)
        notes = []
        if h['path'] in tb['tied']:
            notes.append('BGM id matched among files of equal length (paired in order)')
        if h['title'] == 'update':
            notes.append('from the 1.1.7 update (DLC song or patch)')
        c = dict(clips.get(tid) or {})
        if not c.get('frames') or c.get('frames', -1) < 0:   # header facts even when the clip failed
            c.update(rate=h['rate'], channels=h['channels'], frames=h['samples'], seconds=h['samples'] / h['rate'])
        if h.get('loop_end', 0) > h.get('loop_start', 0):
            c['loop_start'], c['loop_end'] = h['loop_start'], h['loop_end']
        inv.track(tid, title, file='content/sound/bgm/' + os.path.basename(h['path']), fmt='idsp',
                  stages=track_stages.get(tid, []), title_src=src, clip=c, series=series, notes='; '.join(notes))
        if not c.get('clip'):
            inv.gap('clip', tid, c.get('err') or 'no clip')
    # --- stages
    fs_get([p for p in files if re.match(r'ui/replace/(append/)?stage/stage_1[01]/', p) and p.endswith('.nut')])
    for f in folders:
        title = tb['mmsg'].get('MmelStageN_' + MSG_NAME.get(f, f), '')
        notes = []
        if f in LEFTOVER:
            notes.append('leftover: ' + LEFTOVER[f])
        if any(p.startswith('stage/end/%s/' % f) for p in files):
            notes.append('has an Ω form (stage/end/%s)' % f)
        if f not in STAGE_LIST and f not in LEFTOVER:
            notes.append('no My Music list known')
        img, kind = stage_art(inv, f, files)
        if not img:
            inv.gap('image', f, 'no ui/replace/stage art for this folder')
        if not title:
            title = LEFTOVER.get(f, f).split(' (')[0]
            inv.gap('title', f, 'no MmelStageN_ label; title from the folder')
        inv.stage(f, title, internal='stage/melee/' + f, engine=ENGINE.get(f), image=img, image_kind=kind,
                  tracks=stage_tracks.get(f, []), notes='; '.join(notes))
    others = sorted({p.split('/')[2] for p in files if p.startswith('stage/other/') and p.count('/') >= 3})
    inv.gap('stage', 'stage/other', 'mode stages not listed (not versus stages): ' + ', '.join(others))
    inv.save()
    return inv


def main(sources=None):
    sources = sources or ['sm4sh']
    ensure_dir(T4)
    if 'sm4sh' in sources:
        do_sm4sh(sm4sh_tables())
    shutil.rmtree(os.path.join(T4, 'dec'), ignore_errors=True)


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('--sources', default='sm4sh')
    a = ap.parse_args()
    main(a.sources.split(','))
