#!/usr/bin/env python3
"""Ultimate-family stages and music for the inventory (tools/inventory/inventory.py; FRONTEND §3.16):
vanilla Ultimate 13.0.2.

Vanilla (claims ult.inv.*, research/ultimate/claims.toml):
  stages  ui/param/database/ui_stage_db.prc db_root rows with a stage_place_id (Random has none); the
          name is msg_name.msbt "nam_stg1_<name_id>", the preview ui/replace/stage/stage_2/stage_2_<name_id
          lowercased>.bntx (512x256; stage_3/4 are the Battlefield and Omega forms, stage_0/1 the icons).
  music   ui_bgm_db.prc db_root rows: ui_bgm_id -> stream_set_id -> stream_set.info0 -> assigned_info.stream_id ->
          stream_property.data_name0 -> stream:/sound/bgm/bgm_<data_name0>.nus3audio (one Namco OPUS entry; the
          engine's Opus reader decodes it: sminv format "nus3audio"). Title msg_bgm.msbt "bgm_title_<name_id>",
          game ui_gametitle_db name_id -> msg_title.msbt "tit_<name_id>". A stage's tracks are the members of
          its bgm_set_id playlist (the list named by that hash in ui_bgm_db: what My Music shows for it).
    python3 tools/inventory/inv_ult.py [--sources ultimate]
"""
import argparse
import glob
import json
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from inv_common import (CACHE, ARTDEC, SMINV, STUFF, TMP, ULTX, WORK, Inv, ensure_dir, run)  # noqa: E402

ARC = os.environ.get('ULT_ARC', os.path.join(STUFF, 'ultimate_work/romfs_patched/data.arc'))
ARC_CACHE = os.path.join(CACHE, 'ultimate/arc')          # the engine's own extraction (read only here)
LABELS = os.path.join(CACHE, 'ultimate/labels')
VW = os.path.join(WORK, 'ultimate')                      # vanilla files extracted for the inventory
UTMP = ensure_dir(os.path.join(TMP, 'ult'))
# --- small readers --------------------------------------------------------------------------------

def msbt(path):
    """{label: text} of an MSBT (LBL1 + TXT2, UTF-16; control tags dropped)."""
    try:
        b = open(path, 'rb').read()
    except OSError:
        return {}
    if b[:8] != b'MsgStdBn':
        return {}
    e = '>' if b[8:10] == b'\xfe\xff' else '<'
    nsec = struct.unpack(e + 'H', b[0xE:0x10])[0]
    o, labels, texts = 0x20, {}, []
    for _ in range(nsec):
        if o + 16 > len(b):
            break
        mg = b[o:o + 4]
        sz = struct.unpack(e + 'I', b[o + 4:o + 8])[0]
        d = o + 16
        if mg == b'LBL1':
            n = struct.unpack(e + 'I', b[d:d + 4])[0]
            for i in range(n):
                cnt, off = struct.unpack(e + 'II', b[d + 4 + 8 * i:d + 12 + 8 * i])
                p = d + off
                for _ in range(cnt):
                    ln = b[p]
                    labels[b[p + 1:p + 1 + ln].decode('ascii', 'replace')] = struct.unpack(e + 'I', b[p + 1 + ln:p + 5 + ln])[0]
                    p += 5 + ln
        elif mg == b'TXT2':
            n = struct.unpack(e + 'I', b[d:d + 4])[0]
            offs = [struct.unpack(e + 'I', b[d + 4 + 4 * i:d + 8 + 4 * i])[0] for i in range(n)] + [sz]
            for i in range(n):
                raw = b[d + offs[i]:d + offs[i + 1]]
                out, j = [], 0
                while j + 1 < len(raw):
                    c = struct.unpack(e + 'H', raw[j:j + 2])[0]
                    if c == 0:
                        break
                    if c == 0xE:
                        j += 8 + struct.unpack(e + 'H', raw[j + 6:j + 8])[0]
                        continue
                    if c == 0xF:
                        j += 6
                        continue
                    out.append(chr(c))
                    j += 2
                texts.append(''.join(out))
        o = d + ((sz + 15) & ~15)
    return {k: clean(texts[v]) for k, v in labels.items() if v < len(texts)}


def hash40_hex(s):
    import zlib
    return '0x%010x' % ((len(s) << 32) | zlib.crc32(s.encode()))


def clean(s):
    return ' '.join(s.replace('\r', ' ').replace('\n', ' ').split())


def prc(path):
    r = run([SMINV, 'ult', 'prc-json', path, LABELS], capture_output=True, text=True)
    if r.returncode != 0:
        return None
    return json.loads(r.stdout)


def arc_extract(paths):
    """Extract data.arc paths into VW: files already there are kept, files the engine's own extraction cache
    holds are hard-linked from it (same volume), the rest go through `ultx extract-many`."""
    want = []
    for p in paths:
        dst = os.path.join(VW, p)
        if os.path.exists(dst):
            continue
        c = os.path.join(ARC_CACHE, p.replace('stream:/', 'stream/'))
        if os.path.isfile(c):
            ensure_dir(os.path.dirname(dst))
            try:
                os.link(c, dst)
                continue
            except OSError:
                pass
        want.append(p)
    if want:
        ensure_dir(VW)
        run([ULTX, 'extract-many', ARC, VW], input='\n'.join(want) + '\n', capture_output=True, text=True)


def bntx_png(path, tag):
    """The first texture of a .bntx as a PNG in TMP (None if it doesn't decode)."""
    if not path or not os.path.exists(path):
        return None
    d = ensure_dir(os.path.join(UTMP, 'dec', tag))
    for f in glob.glob(os.path.join(d, '*.png')):
        os.remove(f)
    r = run([ARTDEC, 'bntx', path, d], capture_output=True, text=True)
    for line in r.stdout.splitlines():
        p = line.split()
        if p:
            return os.path.join(d, p[0])
    return None


def pretty(s):
    return ' '.join(w.capitalize() for w in re.split(r'[_\s]+', s) if w)


def sid_of(s, prefix):
    return s[len(prefix):] if s.startswith(prefix) else s


# --- the vanilla tables -------------------------------------------------------------------------------

class Base:
    """Vanilla Ultimate's databases and text, what the packs are compared with."""

    def __init__(self):
        db = 'ui/param/database/'
        arc_extract([db + 'ui_stage_db.prc', db + 'ui_bgm_db.prc', db + 'ui_gametitle_db.prc', db + 'ui_series_db.prc',
                     'ui/message/msg_bgm.msbt', 'ui/message/msg_name.msbt', 'ui/message/msg_title.msbt'])
        self.stage_db = prc(os.path.join(VW, db + 'ui_stage_db.prc'))
        self.bgm_db = prc(os.path.join(VW, db + 'ui_bgm_db.prc'))
        self.gt_db = prc(os.path.join(VW, db + 'ui_gametitle_db.prc'))
        self.msg_bgm = msbt(os.path.join(VW, 'ui/message/msg_bgm.msbt'))
        self.msg_name = msbt(os.path.join(VW, 'ui/message/msg_name.msbt'))
        self.msg_title = msbt(os.path.join(VW, 'ui/message/msg_title.msbt'))
        self.stages = [r for r in self.stage_db['db_root'] if str(r.get('stage_place_id', '0x0000000000')) != '0x0000000000']
        self.place = {r['stage_place_id']: r for r in self.stages}
        self.tracks = bgm_tracks(self.bgm_db)
        self.data_names = {t['data']: t['id'] for t in self.tracks if t['data']}
        # vanilla song files: every stream_property name (all extracted by do_vanilla / on demand)
        self.stream_files = {'bgm_%s.nus3audio' % d for d in self.data_names}
        for r in self.stages:   # places unlabelled in ParamLabels come back as hashes: index by hash40 too
            self.place.setdefault(r['stage_place_id'], r)

    def place_row(self, place):
        return self.place.get(place) or self.place.get(hash40_hex(place))

    def gametitle(self, gid, gt_db=None, msg_title=None):
        rows = (gt_db or self.gt_db)['db_root']
        t = msg_title or self.msg_title
        for r in rows:
            if r['ui_gametitle_id'] == gid:
                return t.get('tit_' + r['name_id'], '')
        return ''

    def stage_name(self, row, msg=None):
        m = msg or self.msg_name
        return m.get('nam_stg1_' + row['name_id']) or m.get('nam_stg2_' + row['name_id']) or pretty(row['name_id'])


def bgm_tracks(bgm):
    """ui_bgm_db rows with their stream's data name: [{id, bgm_id, name_id, data, gametitle, record}]."""
    ss = {r['stream_set_id']: r for r in bgm.get('stream_set', [])}
    ai = {r['info_id']: r for r in bgm.get('assigned_info', [])}
    sp = {r['stream_id']: r for r in bgm.get('stream_property', [])}
    out = []
    for r in bgm.get('db_root', []):
        s = ss.get(r.get('stream_set_id'))
        a = ai.get(s.get('info0')) if s else None
        p = sp.get(a.get('stream_id')) if a else None
        out.append({'id': sid_of(r['ui_bgm_id'], 'ui_bgm_'), 'bgm_id': r['ui_bgm_id'], 'name_id': str(r.get('name_id', '')),
                    'data': p.get('data_name0', '') if p else '', 'gametitle': r.get('ui_gametitle_id', ''),
                    'record': sid_of(str(r.get('record_type', '')), 'record_'),
                    'end_point': p.get('end_point', '') if p else ''})
    return out


def playlists(bgm):
    """{bgm_set hash label: [ui_bgm_id]} (lists of structs keyed by ui_bgm_id with order/incidence)."""
    out = {}
    for k, v in bgm.items():
        if k in ('db_root', 'stream_set', 'assigned_info', 'stream_property', 'stage_bgm', 'fighter_jingle'):
            continue
        if isinstance(v, list) and v and isinstance(v[0], dict) and 'ui_bgm_id' in v[0]:
            out[k] = [r['ui_bgm_id'] for r in v]
    return out


def art_path(rep, name_id):
    return 'ui/%s/stage/stage_2/stage_2_%s.bntx' % (rep, name_id.lower())


def stream_path(data):
    return 'stream:/sound/bgm/bgm_%s.nus3audio' % data


# --- vanilla ----------------------------------------------------------------------------------------

def do_vanilla(base):
    inv = Inv('ultimate', notes='13.0.2 data.arc through ultx. Stages: ui_stage_db rows with a stage place; names from '
                                'msg_name, previews stage_2 (512x256). Music: every ui_bgm_db row, titles from msg_bgm '
                                '(bgm_title_<name_id>), games from msg_title; a stage\'s tracks are its bgm_set playlist '
                                '(My Music\'s list). Clips decode the nus3audio Opus with the engine\'s reader.')
    lists = playlists(base.bgm_db)
    # extraction: every song, every stage's preview
    arc_extract([stream_path(t['data']) for t in base.tracks if t['data']]
                + [art_path(rep, r['name_id']) for r in base.stages for rep in ('replace', 'replace_patch')])
    by_bgm = {t['bgm_id']: t for t in base.tracks}
    stage_of = {}
    for r in base.stages:
        sid = sid_of(r['ui_stage_id'], 'ui_stage_')
        members = list(dict.fromkeys(by_bgm[b]['id'] for b in lists.get(r.get('bgm_set_id', ''), []) if b in by_bgm))
        for m in members:
            stage_of.setdefault(m, []).append(sid)
        art = next((bntx_png(os.path.join(VW, art_path(rep, r['name_id'])), 'v') for rep in ('replace_patch', 'replace')
                    if os.path.exists(os.path.join(VW, art_path(rep, r['name_id'])))), None)
        img = inv.image(art, sid) if art else None
        if not img:
            inv.gap('image', sid, 'no stage_2 preview')
        notes = 'place %s, playlist %s (setting %s)' % (r['stage_place_id'], r.get('bgm_set_id'), r.get('bgm_setting_no'))
        if not r.get('can_select'):
            notes += '; not on the stage select (can_select false)'
        if r.get('is_dlc'):
            notes += '; DLC'
        inv.stage(sid, base.stage_name(r), internal=r['stage_place_id'], engine='ultimate:fd' if sid == 'end' else None,
                  image=img, image_kind='preview' if img else None, tracks=members,
                  series=pretty(sid_of(r.get('ui_series_id', ''), 'ui_series_')), notes=notes)
    # music
    items, seen = [], set()
    for t in base.tracks:
        if t['data'] and t['data'] not in seen:
            seen.add(t['data'])
            items.append((t['data'], os.path.join(VW, stream_path(t['data']))))
    clips = inv.clips('nus3audio', items)
    for t in base.tracks:
        title = base.msg_bgm.get('bgm_title_' + t['name_id'], '')
        src = 'msg_bgm.msbt bgm_title_%s' % t['name_id']
        if not title:
            inv.gap('title', t['id'], 'no bgm_title_%s in msg_bgm (named from its stream)' % t['name_id'])
            title, src = (pretty(re.sub(r'^[a-z]*\d+[a-z]?_', '', t['data'])) if t['data'] else ''), 'stream name'
        c = clips.get(t['data']) if t['data'] else None
        if not t['data']:
            inv.gap('music', t['id'], 'no stream (stream_set without a stream property)')
        notes = 'record %s' % t['record'] if t['record'] else ''
        inv.track(t['id'], title, file=stream_path(t['data']) if t['data'] else '', fmt='nus3audio',
                  stages=list(dict.fromkeys(stage_of.get(t['id'], []))), title_src=src if title else '',
                  clip=c, series=base.gametitle(t['gametitle']), notes=notes)
    inv.save()


def main(sources=None):
    sources = list(sources or ['ultimate'])
    base = Base()
    if 'ultimate' in sources:
        do_vanilla(base)


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('--sources', default='ultimate')
    main(ap.parse_args().sources.split(','))
