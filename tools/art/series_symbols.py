#!/usr/bin/env python3
"""series_symbols.py — the FIGHTER SERIES SYMBOLS of every game: data/series.toml, and the symbols extracted to PNGs in the import cache.

    python3 tools/art/series_symbols.py [--no-extract] [--games ssb64,melee,brawl,sm4sh,ultimate]

Writes data/series.toml (data only, in the repo) and, from the user's game files, <cache>/series_symbols/<game>/<series id>[_<variant>].png
(as decoded, alpha kept; the symbols are white or one colour on transparent: the games tint them). Never plays or opens anything.
Needs the built `sminv` and `artdec` (build-fe), `ultx` (tools/import/ultimate) and the games in $SM_GAMEDATA_DIR.

Where the symbols live (the table in the output says it again per game):
  ssb64     reloc file 20 "FTEmblemSprites" (decomp tools/relocFileDescriptions.us.txt): ten 64x48 sprites. Fighter -> emblem: the decomp's
            emblem tables (mn/mnplayers/mnplayers1ptraining.c mnPlayers1PTrainingMakeNameAndEmblem: nFTKind -> llFTEmblemSprites*Sprite).
  melee     IfAll.usd's DmgMrk texture animation (decomp if/ifstatus.c ifStatus_802F61FC: the damage meter's mark, frame gm_80168B34(ckind)):
            sixteen 80x64 I4 images in one TexAnim image table. Which image a character shows is that animation's keyframes (not decoded here).
  brawl     info/Info_en.brres MenSelchrMark.01..20 (48x48). No fighter table read (no Brawl decomp).
  sm4sh     ui/replace/mark/mark_00|30|60/mark_<series>.nut (+ mark_70, + append/mark for the DLC series): 128 / 256 px, red / white / black-on-white.
  ultimate  ui/replace/series/series_0|1/series_<series>.bntx (+ ui/replace_patch/series for the DLC ones): 256 / 512 px white; the series list
            and each fighter's series are the game's own: ui_series_db.prc, ui_chara_db.prc (ui_series_id).
"""
import json, os, re, shutil, subprocess, sys, tomllib
import xml.etree.ElementTree as ET

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CACHE = os.path.expandvars('$SM_CACHE_DIR')
OUT = os.path.join(CACHE, 'series_symbols')
SMINV = os.path.join(REPO, 'build-fe', 'sminv')
ARTDEC = os.path.join(REPO, 'build-fe', 'artdec')
ULTX = os.path.join(REPO, 'tools/import/ultimate/target/release/ultx')
STUFF = os.path.expandvars('$SM_GAMEDATA_DIR')
ARC = STUFF + '/ultimate_work/romfs_patched/data.arc'
WUA = STUFF + '/smash_wiiu_dlc.wua'
MELEE_ISO = STUFF + '/melee_usa.iso'
BRAWL_ISO = STUFF + '/brawl_rev2.iso'
SSB64_ROM = STUFF + '/smash_64.z64'
LABELS = os.path.join(CACHE, 'ultimate/labels')
TMP = os.environ.get('SS_TMP', '/tmp/smashengine/series_symbols')

FIGHTERS = tomllib.load(open(os.path.join(REPO, 'data/fighters.toml'), 'rb'))['fighter']

# The canonical series (Ultimate's ui_series_db ids) and how to say them.
NAMES = {
    'mario': 'Super Mario', 'donkeykong': 'Donkey Kong', 'zelda': 'The Legend of Zelda', 'metroid': 'Metroid', 'yoshi': 'Yoshi', 'kirby': 'Kirby',
    'starfox': 'Star Fox', 'pokemon': 'Pokemon', 'mother': 'EarthBound / Mother', 'fzero': 'F-Zero', 'iceclimber': 'Ice Climber', 'fireemblem': 'Fire Emblem',
    'gamewatch': 'Game & Watch', 'palutena': 'Kid Icarus', 'wario': 'Wario', 'metalgear': 'Metal Gear', 'sonic': 'Sonic the Hedgehog', 'pikmin': 'Pikmin',
    'famicomrobot': 'R.O.B.', 'doubutsu': 'Animal Crossing', 'rockman': 'Mega Man', 'wiifit': 'Wii Fit', 'punchout': 'Punch-Out!!', 'pacman': 'Pac-Man',
    'xenoblade': 'Xenoblade Chronicles', 'duckhunt': 'Duck Hunt', 'streetfighter': 'Street Fighter', 'finalfantasy': 'Final Fantasy', 'bayonetta': 'Bayonetta',
    'splatoon': 'Splatoon', 'castlevania': 'Castlevania', 'mii': 'Mii', 'smashbros': 'Super Smash Bros.', 'etc': 'Other', 'persona': 'Persona',
    'dragonquest': 'Dragon Quest', 'banjokazooie': 'Banjo-Kazooie', 'fatalfury': 'Fatal Fury', 'arms': 'ARMS', 'minecraft': 'Minecraft', 'tekken': 'Tekken',
    'kingdomhearts': 'Kingdom Hearts', 'plankton': 'Plankton', 'touch': 'Touch! Generations', 'rhythm': 'Rhythm Heaven', 'nintendogs': 'Nintendogs',
    'miiplaza': 'StreetPass Mii Plaza', 'tomodachi': 'Tomodachi Life', 'wreckingcrew': 'Wrecking Crew', 'wuhuisland': 'Wuhu Island', 'miiverse': 'Miiverse',
    'lightplane': 'Pilotwings', 'balloonfight': 'Balloon Fight', 'mariokart': 'Mario Kart', 'none': 'None (the ellipsis)', 'mymusic': 'My Music',
    'masterhand': 'Master Hand', 'crazyhand': 'Crazy Hand',
}

# Fighters with no row in Ultimate's ui_chara_db under their own name: the row they stand for (or None: no series).
ULT_ALIAS = {'ice_climbers': 'ice_climber', 'nana': 'ice_climber', 'pokemon_trainer': 'ptrainer', 'master_hand': 'masterhand', 'crazy_hand': 'crazyhand',
             'wario_man': 'wario', 'giga_mac': 'littlemac', 'mega_lucario': 'lucario', 'giga_bowser': 'koopag'}
NO_SERIES = {'male_wireframe', 'female_wireframe', 'sandbag', 'red_alloy', 'blue_alloy', 'yellow_alloy', 'green_alloy'}
FORM_OF = {'nana': 'ice_climbers', 'wario_man': 'wario', 'giga_mac': 'little_mac', 'mega_lucario': 'lucario', 'giga_bowser': 'bowser'}


def sh(args, **kw):
    return subprocess.run(args, capture_output=True, text=True, **kw)


def kinds(game):
    return {k: v[game]['kind'] for k, v in FIGHTERS.items() if game in v}


def put(game, name, src):
    d = os.path.join(OUT, game)
    os.makedirs(d, exist_ok=True)
    shutil.copyfile(src, os.path.join(d, name + '.png'))


# --- Ultimate -------------------------------------------------------------------------------------

def ultimate(extract):
    t = os.path.join(TMP, 'ult')
    os.makedirs(t, exist_ok=True)
    db = {}
    for f in ('ui_series_db', 'ui_chara_db'):
        prc = os.path.join(t, f + '.prc')
        if not os.path.exists(prc):
            sh([ULTX, 'extract', ARC, 'ui/param/database/%s.prc' % f, prc])
        sh([ULTX, 'prc2xml', prc, os.path.join(LABELS, 'ParamLabels.csv'), os.path.join(t, f + '.xml')])
        root = ET.parse(os.path.join(t, f + '.xml')).getroot().find("list[@hash='db_root']")
        db[f] = [{c.get('hash'): (c.text or '') for c in s} for s in root]
    series = [dict(id=r['ui_series_id'][len('ui_series_'):], order=int(r['disp_order']), dlc=r['is_dlc'] == 'true', patch=r['is_patch'] == 'true') for r in db['ui_series_db']]
    chara = {r['ui_chara_id'][len('ui_chara_'):]: r['ui_series_id'][len('ui_series_'):] or 'none' for r in db['ui_chara_db']}
    have = {}
    if extract:
        want = []
        for s in series:
            for k in (0, 1):
                want += ['ui/replace/series/series_%d/series_%d_%s.bntx' % (k, k, s['id']), 'ui/replace_patch/series/series_%d/series_%d_%s.bntx' % (k, k, s['id'])]
        ex = os.path.join(t, 'ex')
        sh([ULTX, 'extract-many', ARC, ex], input='\n'.join(want) + '\n')
        for s in series:
            for k in (0, 1):
                for sub in ('ui/replace/series/series_%d' % k, 'ui/replace_patch/series/series_%d' % k):
                    p = os.path.join(ex, sub, 'series_%d_%s.bntx' % (k, s['id']))
                    if not os.path.exists(p): continue
                    d = os.path.join(t, 'png', 'series_%d_%s' % (k, s['id']))
                    os.makedirs(d, exist_ok=True)
                    sh([ARTDEC, 'bntx', p, d])
                    if os.path.exists(os.path.join(d, '0.png')):
                        put('ultimate', '%s_%d' % (s['id'], k), os.path.join(d, '0.png'))
    for s in series:
        have[s['id']] = [k for k in (0, 1) if os.path.exists(os.path.join(OUT, 'ultimate', '%s_%d.png' % (s['id'], k)))]
    fmap = {}
    for f, k in kinds('ultimate').items():
        c = ULT_ALIAS.get(f, k)
        s = chara.get(c)
        if s and s != 'none': fmap[f] = s
    for f in ('ice_climbers', 'nana', 'pokemon_trainer', 'master_hand', 'crazy_hand', 'wario_man', 'giga_mac', 'mega_lucario'):
        pass
    symbols = {s['id']: dict(variants=have[s['id']], file='ui/replace%s/series/series_<n>/series_<n>_%s.bntx' % ('_patch' if s['patch'] and s['dlc'] else '', s['id']))
               for s in series if have[s['id']]}
    return dict(series=series, chara=chara, fmap=fmap, symbols=symbols,
                variants={0: '256x256 white on transparent (series_0)', 1: '512x512 white on transparent (series_1)'},
                source='data.arc ui/param/database/ui_series_db.prc (series list, disp_order) and ui_chara_db.prc (each fighter\'s ui_series_id): game data',
                files='data.arc ui/replace/series/series_0|1/series_<n>_<series>.bntx, DLC series under ui/replace_patch/series/series_0|1/')


# --- Smash 4 --------------------------------------------------------------------------------------

def sm4sh(extract):
    t = os.path.join(TMP, 'sm4sh')
    fsd = os.path.join(t, 'fs')
    names = set()
    if extract:
        r = sh([SMINV, 'sm4sh', 'fs-ls', WUA, 'ui/replace/'])
        want = [l.split('\t')[0] for l in r.stdout.splitlines() if re.match(r'ui/replace/(append/)?mark/mark_(00|30|60|70)/', l)]
        os.makedirs(fsd, exist_ok=True)
        sh([SMINV, 'sm4sh', 'fs-get', WUA, fsd], input='\n'.join(want) + '\n')
    other = set()
    for root, _, fs in os.walk(fsd):
        for f in fs:
            m = re.match(r'mark_(\d\d)_(.+)\.nut$', f)
            if not m: continue
            var, sid = m.groups()
            d = os.path.join(t, 'png', f[:-4])
            os.makedirs(d, exist_ok=True)
            sh([ARTDEC, 'nut', os.path.join(root, f), d])
            pngs = sorted(x for x in os.listdir(d) if x.endswith('.png'))
            if pngs:
                if sid in NAMES: put('sm4sh', '%s_%s' % (sid, var), os.path.join(d, pngs[0]))
                else: other.add(sid)
    have = {}
    for f in os.listdir(os.path.join(OUT, 'sm4sh')):
        sid, var = f[:-4].rsplit('_', 1)
        have.setdefault(sid, []).append(var)
    return dict(symbols={s: dict(variants=sorted(v)) for s, v in sorted(have.items())}, other=sorted(other),
                variants={'00': '128x128 red on transparent', '30': '256x256 red on transparent', '60': '256x256 black with a white outline', '70': 'Pokemon / Super Smash Bros. only'},
                files='.wua content ui/replace/mark/mark_00|30|60|70/mark_<nn>_<series>.nut, the DLC series under ui/replace/append/mark/')


# --- Brawl ----------------------------------------------------------------------------------------

BRAWL_ORDER = ['', 'mario', 'donkeykong', 'zelda', 'metroid', 'yoshi', 'kirby', 'starfox', 'pokemon', 'fzero', 'mother', 'iceclimber', 'wario', 'palutena',
               'pikmin', 'fireemblem', 'famicomrobot', 'metalgear', 'gamewatch', 'sonic', 'smashbros']


def brawl(extract):
    t = os.path.join(TMP, 'brawl')
    os.makedirs(t, exist_ok=True)
    if extract:
        sh([SMINV, 'brawl', 'extract', BRAWL_ISO, t], input='info/Info_en.brres\n')
        sh([ARTDEC, 'brawl-tex', os.path.join(t, 'info/Info_en.brres'), os.path.join(t, 'png')])
    have = {}
    for i, sid in enumerate(BRAWL_ORDER):
        p = os.path.join(t, 'png', 'MenSelchrMark.%02d.png' % i)
        if sid and os.path.exists(p):
            put('brawl', sid, p)
            have[sid] = dict(texture='MenSelchrMark.%02d' % i)
    return dict(symbols=have, files='disc info/Info_en.brres textures MenSelchrMark.01..20 (48x48, white on transparent)')


# --- Melee ----------------------------------------------------------------------------------------

MELEE_ORDER = ['fzero', 'donkeykong', 'starfox', 'gamewatch', 'kirby', 'mario', 'fireemblem', 'pokemon', 'mother', 'iceclimber', 'metroid', 'yoshi', 'zelda',
               'smashbros', 'masterhand', 'crazyhand']


def melee(extract):
    t = os.path.join(TMP, 'melee')
    os.makedirs(os.path.join(t, 'png'), exist_ok=True)
    if extract:
        sh([SMINV, 'melee', 'extract', MELEE_ISO, t], input='IfAll.usd\n')
        sh([ARTDEC, 'melee-tex', os.path.join(t, 'IfAll.usd'), os.path.join(t, 'png')])
    have = {}
    for i, sid in enumerate(MELEE_ORDER):
        p = os.path.join(t, 'png', '006364_%03d.png' % i)
        if os.path.exists(p):
            put('melee', sid, p)
            have[sid] = dict(texture='IfAll.usd TexAnim 0x6364 image %d' % i)
    return dict(symbols=have, files='IfAll.usd: the DmgMrk texture animation\'s image table (TexAnim at data offset 0x6364), 16 images 80x64 I4 (white on transparent)')


# --- SSB64 ----------------------------------------------------------------------------------------

SSB64_ORDER = ['mario', 'donkeykong', 'metroid', 'starfox', 'kirby', 'zelda', 'yoshi', 'fzero', 'pokemon', 'mother']
# the decomp: mnPlayers1PTrainingMakeNameAndEmblem's emblem_offsets, indexed by nFTKind
SSB64_EMBLEM = {'mario': 'mario', 'fox': 'starfox', 'donkey': 'donkeykong', 'samus': 'metroid', 'luigi': 'mario', 'link': 'zelda', 'yoshi': 'yoshi',
                'captain': 'fzero', 'kirby': 'kirby', 'pikachu': 'pokemon', 'purin': 'pokemon', 'ness': 'mother'}


def ssb64(extract):
    sys.path.insert(0, os.path.join(REPO, 'tools/inventory'))
    from n64rom import Rom, write_png, decode_sprite
    import inv_ssb64
    t = os.path.join(TMP, 'ssb64')
    os.makedirs(t, exist_ok=True)
    have = {}
    if extract:
        rom = Rom(SSB64_ROM)
        rom.reset()
        f = rom.load(20)
        sp = inv_ssb64.sprites_in(rom, f, rom.entry(20)[5] * 4)
        for i, v in enumerate(sp[:len(SSB64_ORDER)]):
            r = decode_sprite(rom, v)
            if r:
                w, h, px = r
                p = os.path.join(t, 'e%02d.png' % i)
                write_png(p, w, h, px)
                put('ssb64', SSB64_ORDER[i], p)
    for i, sid in enumerate(SSB64_ORDER):
        if os.path.exists(os.path.join(OUT, 'ssb64', sid + '.png')):
            have[sid] = dict(sprite=i)
    return dict(symbols=have, files='reloc file 20 FTEmblemSprites (the ROM\'s file table), ten 64x48 sprites, grey (the game tints them by the player\'s colour)')


GAMES = {'ssb64': ssb64, 'melee': melee, 'brawl': brawl, 'sm4sh': sm4sh, 'ultimate': ultimate}


def q(s): return '"' + str(s).replace('\\', '\\\\').replace('"', '\\"') + '"'


def main():
    extract = '--no-extract' not in sys.argv
    games = list(GAMES)
    if '--games' in sys.argv: games = sys.argv[sys.argv.index('--games') + 1].split(',')
    res = {g: GAMES[g](extract) for g in games}
    if 'ultimate' not in res: raise SystemExit('the series table needs ultimate')
    ult = res['ultimate']
    base = dict(ult['fmap'])   # fighter -> series (the game's own data in Ultimate; the other games' fighters share it)

    # per game: fighter -> series, where it came from
    maps = {}
    for g in games:
        m, src, guess = {}, '', []
        for f, k in kinds(g).items():
            if f in NO_SERIES: continue
            if g == 'ssb64':
                if k in SSB64_EMBLEM: m[f] = SSB64_EMBLEM[k]
                continue
            s = base.get(f)
            if s is None and f in ULT_ALIAS: s = ult['chara'].get(ULT_ALIAS[f])
            if s is None: continue
            m[f] = s
            if g in ('melee', 'brawl', 'sm4sh') and (f in FORM_OF or f in ULT_ALIAS): guess.append(f)
        if g == 'melee':
            for f in ('master_hand', 'crazy_hand'):
                if f in kinds(g): m[f] = f.replace('_', '')
        maps[g] = (m, guess)
    srcs = {
        'ssb64': 'game data (decomp): mnPlayers1PTrainingMakeNameAndEmblem\'s emblem_offsets by nFTKind (mn/mnplayers/mnplayers1ptraining.c, 1pgame, 1pbonus, vs); the in-game damage meter reads FTSprites.emblem per fighter (if/ifcommon.c ifCommonPlayerDamageInitInterface)',
        'melee': 'INFERRED: the fighter\'s series from Ultimate\'s ui_chara_db; the symbol a Melee character shows is the DmgMrk TexAnim frame gm_80168B34(ckind) (gm/gm_1601.c) whose keyframes were not decoded; the wiki and the visual match agree',
        'brawl': 'INFERRED: the fighter\'s series from Ultimate\'s ui_chara_db (no Brawl decomp; the MenSelchrMark index per fighter was not read from the menu tables)',
        'sm4sh': 'INFERRED: the series from Ultimate\'s ui_chara_db; Smash 4\'s own tables are param/ui/ui_character_db.bin and ui_mark_db.bin (not decoded)',
        'ultimate': 'game data: ui_chara_db.prc ui_series_id (and ui_series_db.prc for the list)',
    }
    out = []
    w = out.append
    w('''# series.toml — the fighter SERIES SYMBOLS of every game (tools/art/series_symbols.py writes it; the PNGs live in the import cache, never in the repo).
#
# [series.<id>]            the canonical series (ids are Ultimate's ui_series_db names): `name`, `order` (Ultimate's disp_order, where it has one:
#                          the order its character select groups them), `dlc` (a DLC series in Ultimate)
# [<game>]                 per game: `source` (where the fighter -> series table comes from and how sure that is), `files` (where the symbols live in the game)
# [<game>.symbol.<id>]     the symbol the game has for that series: `variants` (which designs exist: Ultimate series_0 = 256 px, series_1 = 512 px; Smash 4
#                          mark_00 red 128 px, 30, 60 black on white 256 px; Brawl / Melee / SSB64 have one), and the game's own texture or sprite id
# [<game>.fighter]         canonical fighter id (data/fighters.toml) -> series id; a fighter not listed has no symbol in that game
# [<game>.guess]           `fighters`: entries of the table above that are an inference (a form, or a game whose own table was not decoded) rather than that game's data
#
# The extracted PNGs: <cache>/series_symbols/<game>/<series id>[_<variant>].png, alpha kept, as stored (white or one colour: the games tint them).
''')
    allser = sorted({s for g in res for s in res[g]['symbols']} | set(base.values()))
    order = {s['id']: s['order'] for s in ult['series']}
    for s in sorted(allser, key=lambda x: (order.get(x, 999) < 0, order.get(x, 999) if order.get(x, 999) >= 0 else 999, x)):
        w('[series.%s]' % s)
        w('name = %s' % q(NAMES.get(s, s)))
        if order.get(s, -1) >= 0: w('order = %d' % order[s])
        if any(x['id'] == s and x['dlc'] for x in ult['series']): w('dlc = true')
        w('')
    for g in games:
        r = res[g]
        w('[%s]' % g)
        w('source = %s' % q(r.get('source', srcs[g])))
        w('files = %s' % q(r['files']))
        if 'variants' in r:
            w('variants = { %s }' % ', '.join('%s = %s' % (q(k), q(v)) for k, v in r['variants'].items()))
        if r.get('other'): w('other_marks = [%s]   # (UI marks that are not series: discs, equipment, figures, money, ...)' % ', '.join(q(x) for x in r['other']))
        w('')
        for s, d in r['symbols'].items():
            w('[%s.symbol.%s]' % (g, s))
            for k, v in d.items():
                w('%s = %s' % (k, ('[%s]' % ', '.join(q(x) if isinstance(x, str) else str(x) for x in v)) if isinstance(v, list) else q(v) if isinstance(v, str) else v))
            w('')
        m, guess = maps[g]
        w('[%s.fighter]' % g)
        for f in sorted(m): w('%s = %s' % (f, q(m[f])))
        w('')
        if guess:
            w('[%s.guess]' % g)
            w('fighters = [%s]' % ', '.join(q(x) for x in sorted(guess)))
            w('')
    p = os.path.join(REPO, 'data/series.toml')
    open(p, 'w').write('\n'.join(out))
    tomllib.load(open(p, 'rb'))
    for g in games:
        print(g, len(res[g]['symbols']), 'symbols;', len(maps[g][0]), 'fighters mapped')


main()
