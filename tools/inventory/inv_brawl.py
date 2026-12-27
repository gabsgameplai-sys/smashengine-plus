#!/usr/bin/env python3
"""Brawl's stages and music (NTSC-U rev 2)
(tools/inventory; FRONTEND §3.16). inventory.py calls main(sources).

Brawl (the extracted game folder, through `sminv brawl`):
  - stages: stage/melee/STG*.pac grouped into the game's stages (variants and Lylat Cruise's scenery files
    with their stage); names from the stage select's name textures (MenSelmapFrontStname.<menu id>, read by
    eye: kBrawlStages below), previews MenSelmapPrevbase.<menu id> from menu2/sc_selmap_en.pac.
  - music: every sound/strm/*.brstm; its brsar stream sounds (smashbros_sound.brsar), titles from
    sound/bgmdata/snd_bgm_title.dat (u32 at +0x10 of each 0x30-byte row) into info2/info_en.pac's
    MiscData[140] string table (claim brawl.sound.bgm-titles), stages from snd_bgm.dat's My Music lists
    (claim brawl.sound.mymusic-lists).
"""
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import inv_common as C  # noqa: E402

ISO = os.environ.get('BRAWL_ISO', os.path.expandvars('$SM_CACHE_DIR/brawl_extract'))   # the extracted game folder
WB = os.path.join(C.WORK, 'brawl')
DISC = os.path.join(WB, 'disc')
TMPD = os.path.join(C.TMP, 'brawl')

# The Brawl stages: id, title (the stage select's name texture), stage-select menu id (its preview and
# name textures), My Music lists, the disc files (STG<x>.pac), the engine's name when the session lists it.
# Lists: snd_bgm.dat list k -> stage (claim brawl.sound.mymusic-lists).
kBrawlStages = [
    ('BATTLEFIELD', 'Battlefield', 1, [0], ['BATTLEFIELD'], 'BATTLEFIELD'),
    ('FINAL', 'Final Destination', 2, [1], ['FINAL'], 'FINAL'),
    ('DOLPIC', 'Delfino Plaza', 3, [2], ['DOLPIC'], None),
    ('MANSION', "Luigi's Mansion", 4, [3], ['MANSION'], None),
    ('MARIOPAST', 'Mushroomy Kingdom', 5, [4, 5], ['MARIOPAST_00', 'MARIOPAST_01'], None),
    ('KART', 'Mario Circuit', 6, [6], ['KART'], None),
    ('DONKEY', '75 m', 7, [7], ['DONKEY'], None),
    ('JUNGLE', 'Rumble Falls', 8, [8], ['JUNGLE'], None),
    ('PIRATES', 'Pirate Ship', 9, [9], ['PIRATES'], None),
    ('OLDIN', 'Bridge of Eldin', 10, [10], ['OLDIN'], None),
    ('NORFAIR', 'Norfair', 11, [11], ['NORFAIR'], 'NORFAIR'),
    ('ORPHEON', 'Frigate Orpheon', 12, [12], ['ORPHEON'], None),
    ('CRAYON', "Yoshi's Island", 13, [13], ['CRAYON'], 'CRAYON'),
    ('HALBERD', 'Halberd', 14, [14], ['HALBERD'], None),
    ('STARFOX', 'Lylat Cruise', 15, [15], ['STARFOX_GDIFF', 'STARFOX_ASTEROID', 'STARFOX_BATTLESHIP', 'STARFOX_CORNERIA',
                                           'STARFOX_SPACE'], 'STARFOX_GDIFF'),
    ('STADIUM', 'Pokémon Stadium 2', 16, [16], ['STADIUM_en'], 'STADIUM_en'),
    ('TENGAN', 'Spear Pillar', 17, [17], ['TENGAN_1', 'TENGAN_2', 'TENGAN_3'], None),
    ('FZERO', 'Port Town Aero Dive', 18, [18], ['FZERO'], None),
    ('ICE', 'Summit', 19, [19], ['ICE'], None),
    ('GW', 'Flat Zone 2', 20, [20], ['GW', 'GW_en'], None),
    ('EMBLEM', 'Castle Siege', 21, [21], ['EMBLEM', 'EMBLEM_00', 'EMBLEM_01', 'EMBLEM_02'], None),
    ('MADEIN', 'WarioWare, Inc.', 22, [22], ['MADEIN_en'], None),
    ('EARTH', 'Distant Planet', 23, [23], ['EARTH'], None),
    ('PALUTENA', 'Skyworld', 24, [24], ['PALUTENA'], None),
    ('FAMICOM', 'Mario Bros.', 25, [25], ['FAMICOM'], None),
    ('NEWPORK', 'New Pork City', 26, [26], ['NEWPORK_en'], None),
    ('VILLAGE', 'Smashville', 27, [27], ['VILLAGE_00_en', 'VILLAGE_01_en', 'VILLAGE_02_en', 'VILLAGE_03_en', 'VILLAGE_04_en'],
     'VILLAGE_00_en'),
    ('METALGEAR', 'Shadow Moses Island', 28, [28], ['METALGEAR_00', 'METALGEAR_01', 'METALGEAR_02'], None),
    ('GREENHILL', 'Green Hill Zone', 29, [29], ['GREENHILL'], 'GREENHILL'),
    ('PICTCHAT', 'PictoChat', 30, [30], ['PICTCHAT_en'], None),
    ('PLANKTON', 'Hanenbow', 31, [31], ['PLANKTON'], 'PLANKTON'),
    ('DXSHRINE', 'Temple', 50, [32], ['DXSHRINE'], None),
    ('DXYORSTER', "Yoshi's Island (Melee)", 51, [33], ['DXYORSTER'], None),
    ('DXGARDEN', 'Jungle Japes', 52, [34], ['DXGARDEN'], None),
    ('DXONETT', 'Onett', 53, [35], ['DXONETT', 'DXONETT_en'], None),
    ('DXGREENS', 'Green Greens', 54, [36], ['DXGREENS'], None),
    ('DXRCRUISE', 'Rainbow Cruise', 55, [38], ['DXRCRUISE'], None),
    ('DXCORNERIA', 'Corneria', 56, [39], ['DXCORNERIA'], None),
    ('DXBIGBLUE', 'Big Blue', 57, [40], ['DXBIGBLUE'], None),
    ('DXZEBES', 'Brinstar', 58, [41], ['DXZEBES'], None),
    ('DXPSTADIUM', 'Pokémon Stadium', 59, [37], ['DXPSTADIUM_en'], 'DXPSTADIUM_en'),
    # mode stages (no stage-select entry)
    ('HOMERUN', 'Home-Run Contest', None, [], ['HOMERUN', 'HOMERUN_en'], None),
    ('TARGET', 'Target Smash!! (Lv. 1-5)', None, [], ['TARGETLV1', 'TARGETLV2', 'TARGETLv3', 'TARGETLv4', 'TARGETLv5'], None),
    ('HEAL', 'All-Star Rest Area', None, [], ['HEAL'], None),
    ('EDIT', 'Stage Builder', None, [], ['EDIT_0', 'EDIT_1', 'EDIT_2'], None),
    ('RESULT', 'Results screen', None, [], ['RESULT_en'], None),
    ('CHARAROLL', 'Character roll (STGCHARAROLL)', None, [], ['CHARAROLL'], None),
    ('CONFIGTEST', 'Controls test (STGCONFIGTEST)', None, [], ['CONFIGTEST'], None),
    ('ONLINETRAINING', 'Online practice stage', None, [], ['ONLINETRAINING'], None),
]
MENU_LIST = 42   # snd_bgm.dat's menus list

def sminv(*args, **kw):
    kw.setdefault('capture_output', True)
    kw.setdefault('text', True)
    return C.run([C.SMINV, 'brawl'] + list(args), **kw)


def msbin_strings(path):
    """A MiscData message table: u32 offsets (the first is the table's size) then UTF-8 strings."""
    b = open(path, 'rb').read()
    n = struct.unpack('>I', b[:4])[0] // 4
    offs = [struct.unpack('>I', b[4 * i:4 * i + 4])[0] for i in range(n)] + [len(b)]
    return [b[offs[i]:offs[i + 1]].split(b'\0')[0].decode('utf-8', 'replace').strip() for i in range(n)]


def arc_dump(pac, outdir):
    if not os.path.isdir(outdir):
        sminv('arc', pac, outdir)
    return outdir


def selmap_textures(pac, outdir):
    """{(kind, menu id): png} for MenSelmapPrevbase / MenSelmapIcon / MenSelmapFrontStname."""
    if not os.path.isdir(outdir) or not os.listdir(outdir):
        C.ensure_dir(outdir)
        C.run([C.ARTDEC, 'brawl-tex', pac, outdir], capture_output=True)
    res = {}
    for f in os.listdir(outdir):
        m = re.match(r'(MenSelmapPrevbase|MenSelmapIcon|MenSelmapFrontStname)\.(\d+)\.png$', f)
        if m:
            res[(m.group(1), int(m.group(2)))] = os.path.join(outdir, f)
    return res


def prep_vanilla():
    C.ensure_dir(DISC)
    C.ensure_dir(TMPD)
    walk = os.path.join(WB, 'walk.tsv')
    if not os.path.exists(walk):
        r = sminv('walk', ISO)
        open(walk, 'w').write(r.stdout)
    files = [l.split('\t')[0] for l in open(walk) if l.strip()]
    want = [f for f in files if f.startswith('sound/strm/')] + [
        'sound/bgmdata/snd_bgm.dat', 'sound/bgmdata/snd_bgm_title.dat', 'sound/smashbros_sound.brsar',
        'menu2/sc_selmap_en.pac', 'info2/info_en.pac']
    todo = [f for f in want if not os.path.exists(os.path.join(DISC, f))]
    if todo:
        sminv('extract', ISO, DISC, input=''.join(f + '\n' for f in todo))
    return files


def brawl_music_tables():
    """(sounds {brsar id: (name, file)}, by_file {file stem: [brsar ids]}, titles {brsar id: title},
    lists {brsar id: [list]})."""
    r = sminv('brsar', os.path.join(DISC, 'sound/smashbros_sound.brsar'))
    sounds, by_file = {}, {}
    for line in r.stdout.splitlines():
        i, name, fp, _vol = line.split('\t')
        stem = os.path.splitext(os.path.basename(fp))[0]
        sounds[int(i)] = (name, stem)
        by_file.setdefault(stem, []).append(int(i))
    info = arc_dump(os.path.join(DISC, 'info2/info_en.pac'), os.path.join(WB, 'x/info_en'))
    strings = msbin_strings(os.path.join(info, '6_1_140.bin'))
    t = open(os.path.join(DISC, 'sound/bgmdata/snd_bgm_title.dat'), 'rb').read()
    titles = {}
    for o in range(0x20, len(t) - 0x2F, 0x30):
        sid, ti = struct.unpack('>I12xi', t[o:o + 20])
        if sid and 0 <= ti < len(strings) and strings[ti]:
            titles[sid] = strings[ti]
    lists = {}
    r = sminv('bgmlists', os.path.join(DISC, 'sound/bgmdata/snd_bgm.dat'))
    for line in r.stdout.splitlines():
        li, sid, _f = (int(x) for x in line.split('\t'))
        lists.setdefault(sid, []).append(li)
    return sounds, by_file, titles, lists


def do_brawl():
    inv = C.Inv('brawl', notes='The NTSC-U rev 2 game folder. Stages: stage/melee/STG*.pac grouped by stage; names from the stage '
                'select (read by eye), previews from menu2/sc_selmap_en.pac. Music: sound/strm/*.brstm; titles from '
                'snd_bgm_title.dat + info2/info_en.pac (the My Music titles), else the sound archive\'s symbol; stages from '
                'snd_bgm.dat\'s My Music lists.')
    files = prep_vanilla()
    stg = {os.path.basename(f)[3:-4].upper(): f for f in files if f.startswith('stage/melee/STG')}
    tex = selmap_textures(os.path.join(DISC, 'menu2/sc_selmap_en.pac'), os.path.join(WB, 'x/selmap'))
    sounds, by_file, titles, lists = brawl_music_tables()
    list_stage = {}
    for sid_, _t, _m, ls, _f, _e in kBrawlStages:
        for li in ls:
            list_stage[li] = sid_
    # tracks
    strm = sorted(f for f in files if f.startswith('sound/strm/') and f.endswith('.brstm'))
    items = [(os.path.basename(f)[:-6], os.path.join(DISC, f)) for f in strm]
    clips = inv.clips('brstm', items)
    stage_tracks = {}
    for stem, path in items:
        ids = by_file.get(stem, [])
        title, src = '', ''
        for i in ids:
            if i in titles:
                title, src = titles[i], 'My Music titles (snd_bgm_title.dat, info_en.pac MiscData[140])'
                break
        if not title and ids:
            title, src = sounds[ids[0]][0].replace('snd_bgm_', ''), 'sound archive symbol'
        sts, series = [], ''
        for i in ids:
            for li in lists.get(i, []):
                if li in list_stage and list_stage[li] not in sts:
                    sts.append(list_stage[li])
                if li == MENU_LIST:
                    series = 'menus'
        if not ids:
            inv.gap('title', 'sound/strm/%s.brstm' % stem, 'no sound in the sound archive plays it')
        for s in sts:
            stage_tracks.setdefault(s, []).append(stem)
        notes = ''
        if ids:
            notes = 'sounds: ' + ', '.join(sounds[i][0] for i in ids[:4]) + (' ...' if len(ids) > 4 else '')
        inv.track(stem, title, file='sound/strm/%s.brstm' % stem, fmt='brstm', stages=sts, title_src=src,
                  clip=clips.get(stem), series=series, notes=notes)
    # stages
    seen = set()
    for sid_, title, menu, _ls, fl, eng in kBrawlStages:
        have = [f for f in fl if f.upper() in stg]
        if not have:
            inv.gap('stage', sid_, 'no STG file on the disc')
            continue
        seen.update(f.upper() for f in have)
        img = kind = None
        if menu is not None:
            p = tex.get(('MenSelmapPrevbase', menu))
            kind = 'preview'
            if not p:
                p, kind = tex.get(('MenSelmapIcon', menu)), 'icon'
            img = inv.image(p, sid_) if p else None
        inv.stage(sid_, title, internal=', '.join(stg[f.upper()] for f in have), engine='brawl:' + eng if eng else None,
                  image=img, image_kind=kind, tracks=stage_tracks.get(sid_, []),
                  series='versus' if menu is not None else 'mode', notes='')
    for k, f in sorted(stg.items()):
        if k not in seen:
            inv.gap('stage', f, 'not grouped into a stage (unknown file)')
    inv.save()
    return {'titles_by_file': {s: next((titles[i] for i in by_file.get(s, []) if i in titles), '') for s, _ in items},
            'files': {s: p for s, p in items}, 'sounds': sounds, 'by_file': by_file}


def main(sources=None):
    sources = sources or ['brawl']
    if 'brawl' in sources:
        do_brawl()


if __name__ == '__main__':
    main(sys.argv[1].split(',') if len(sys.argv) > 1 else None)
