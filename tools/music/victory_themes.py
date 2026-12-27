#!/usr/bin/env python3
"""victory_themes.py — each fighter's VICTORY THEME in every game: data/victory/themes.toml, and the themes rendered to WAVs.

    python3 tools/music/victory_themes.py [--no-render] [--games ssb64,melee,brawl,sm4sh,ultimate]

Writes data/victory/themes.toml (data only, in the repo) and, with the import cache's inventory extraction on hand
(tools/inventory: work/<game>/ in $SM_CACHE_DIR/inventory), renders every distinct theme with
`sminv --wav` (as decoded, no gain, no fade) to <cache>/victory_themes/<game>/<theme id>.wav and <game>/index.tsv. Never plays.

Where each game's mapping comes from (the table in the output says it again per game):
  ssb64    decomp mnVSResultsPlayWinBGM (mnvsresults.c): fighter kind -> nSYAudioBGMWin* (gmsound.h), sequences in S1_music.sbk (played by the engine's N64 sequence player)
  melee    decomp gm_1601.c ckind_victory_themes (fn_80160400): CharacterKind -> an index into lbaudio_ax.c hps_files (ff_*.hps)
  brawl    smashbros_sound.brsar's symbols snd_bgm_Zxx_F<NAME> -> strm/Zyy.brstm (`sminv brawl brsar`): per fighter symbol, many share a file
  sm4sh    content/sound/bgm/snd_bgm_Zxx_F_<Name>.nus3bank, one per fighter by name (the file name is the mapping); read from the .wua
  ultimate ui_bgm_db.prc `fighter_jingle` (ui_chara_id -> data_name), streams bgm_<data_name>.nus3audio
"""
import json, os, re, subprocess, sys, tomllib

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CACHE = os.path.expandvars('$SM_CACHE_DIR')
INV = os.path.join(CACHE, 'inventory', 'work')
OUT = os.path.join(CACHE, 'victory_themes')
SMINV = os.path.join(REPO, 'build-fe', 'sminv')
ULTX = os.path.join(REPO, 'tools/import/ultimate/target/release/ultx')
WUA = os.path.expandvars('$SM_GAMEDATA_DIR/smash_wiiu_dlc.wua')
ARC = os.path.expandvars('$SM_GAMEDATA_DIR/ultimate_work/romfs_patched/data.arc')
TMP = os.environ.get('VT_TMP', '/tmp/smashengine/victory_themes')

FIGHTERS = tomllib.load(open(os.path.join(REPO, 'data/fighters.toml'), 'rb'))['fighter']


def kinds(game):
    return {k: v[game]['kind'] for k, v in FIGHTERS.items() if game in v}


def sminv(args, stdin=None):
    r = subprocess.run([SMINV, '--wav', '--secs', '120'] + args, input=stdin, capture_output=True, text=True)
    return r.stdout


def render(game, jobs):
    """jobs: [(theme id, fmt-or-None, input path)] for `clip-many` formats; returns {id: info}."""
    d = os.path.join(OUT, game)
    os.makedirs(d, exist_ok=True)
    info = {}
    byfmt = {}
    for tid, fmt, path in jobs:
        byfmt.setdefault(fmt, []).append((tid, path))
    for fmt, items in byfmt.items():
        if fmt == 'sm4sh':   # lines: title<TAB>path<TAB>out, from the .wua
            stdin = ''.join('%s\t%s\t%s\n' % (p[0], p[1], os.path.join(d, tid + '.wav')) for tid, p in items)
            out = sminv(['sm4sh', 'clips', WUA], stdin)
            for (tid, p) in items:
                for line in out.splitlines():
                    j = json.loads(line)
                    if j['in'] == '%s:%s' % p: info[tid] = j
        else:
            stdin = ''.join('%s\t%s\n' % (p, os.path.join(d, tid + '.wav')) for tid, p in items)
            out = sminv(['clip-many', fmt], stdin)
            byin = {json.loads(l)['in']: json.loads(l) for l in out.splitlines()}
            for tid, p in items: info[tid] = byin.get(p, {'ok': False, 'err': 'no output'})
    return info


def secs(j):
    return round(j['frames'] / j['rate'], 2) if j and j.get('rate') and j.get('frames', -1) > 0 else None


def loop(j):
    if j and j.get('rate') and j.get('loop_start', -1) >= 0 and j.get('loop_end', -1) > j['loop_start']:
        return [round(j['loop_start'] / j['rate'], 3), round(j['loop_end'] / j['rate'], 3)]
    return None


# --- the games ----------------------------------------------------------------------------------------------

def ssb64():
    # ~/decomps/ssb64 src/mn/mnvsmode/mnvsresults.c mnVSResultsPlayWinBGM (played at results tic 120); ids in src/gm/gmsound.h
    T = {'WinDefault': (11, 'Victory Fanfare (default)'), 'WinMario': (12, 'Mario Victory'), 'WinMetroid': (13, 'Samus Victory'),
         'WinDonkey': (14, 'Donkey Kong Victory'), 'WinKirby': (15, 'Kirby Victory'), 'WinFox': (16, 'Fox Victory'),
         'WinMother': (17, 'Ness Victory'), 'WinYoshi': (18, 'Yoshi Victory'), 'WinFZero': (19, 'Captain Falcon Victory'),
         'WinPMonsters': (20, 'Pokemon Victory'), 'WinZelda': (21, 'Link Victory')}
    M = {'mario': 'WinMario', 'luigi': 'WinMario', 'fox': 'WinFox', 'donkey': 'WinDonkey', 'samus': 'WinMetroid', 'link': 'WinZelda',
         'yoshi': 'WinYoshi', 'captain': 'WinFZero', 'pikachu': 'WinPMonsters', 'purin': 'WinPMonsters', 'kirby': 'WinKirby', 'ness': 'WinMother'}
    # the jingles' lengths: the engine's N64 sequence player (engine/audio/n64seq.c; audio_ssb64_music --ids 11..21), the same 5.6-8.2 s the
    # mupen64plus captures show (tools/music/n64seq_cmp.py); a jingle has no loop: its sequence ends
    SECS = {'WinDefault': 4.13, 'WinMario': 6.54, 'WinMetroid': 5.48, 'WinDonkey': 6.71, 'WinKirby': 3.67, 'WinFox': 5.63, 'WinMother': 6.73,
            'WinYoshi': 8.22, 'WinFZero': 4.73, 'WinPMonsters': 6.83, 'WinZelda': 7.34}
    themes = {t: dict(title=n, bgm_id=i, source='S1_music.sbk sequence %d (nSYAudioBGM%s)' % (i, t), seconds=SECS[t]) for t, (i, n) in T.items()}
    return dict(decode='the music is sequenced (compressed MIDI in S1_music.sbk over the N64 instrument bank B1_sounds1): the engine plays it with its N64 sequence player (engine/audio/n64seq.c, games/ssb64/ssb64_audio_music.c); AuGame.play_song takes the theme ids below ("WinMario", "Results"). Not rendered to WAV by this tool: audio_ssb64_music --ids N --out DIR renders any BGM',
                ref='ssb64 src/mn/mnvsmode/mnvsresults.c:mnVSResultsPlayWinBGM; src/gm/gmsound.h:gmMusicID',
                themes=themes, map={f: M.get(k, 'WinDefault') for f, k in kinds('ssb64').items()}, default='WinDefault', guess=[])


def melee():
    HPS = ['1p_qk', 'akaneia', 'baloon', 'bigblue', 'castle', 'continue', 'corneria', 'docmari', 'ending', 'famidemo', 'ff_1p01', 'ff_1p02',
           'ff_bad', 'ff_dk', 'ff_emb', 'ff_flat', 'ff_fox', 'ff_fzero', 'ff_good', 'ff_ice', 'ff_kirby', 'ff_link', 'ff_mario', 'ff_nes',
           'ff_poke', 'ff_samus', 'ff_step1', 'ff_step2', 'ff_step3', 'ff_yoshi']   # lbaudio_ax.c hps_files, in order
    # gm_1601.c ckind_victory_themes: CharacterKind -> theme id (an hps_files index)
    CK = {'captain': 17, 'donkey': 13, 'fox': 16, 'gamewatch': 15, 'kirby': 20, 'koopa': 22, 'link': 21, 'luigi': 22, 'mario': 22, 'mars': 14,
          'mewtwo': 24, 'ness': 23, 'peach': 22, 'pikachu': 24, 'popo': 19, 'purin': 24, 'samus': 25, 'yoshi': 29, 'zelda': 21, 'seak': 21,
          'falco': 16, 'clink': 21, 'drmario': 22, 'emblem': 14, 'pichu': 24, 'ganon': 21}
    NAME = {'ff_dk': 'Donkey Kong Fanfare', 'ff_emb': 'Fire Emblem Fanfare', 'ff_flat': 'Game & Watch Fanfare', 'ff_fox': 'Star Fox Fanfare',
            'ff_fzero': 'F-Zero Fanfare', 'ff_ice': 'Ice Climbers Fanfare', 'ff_kirby': 'Kirby Fanfare', 'ff_link': 'Legend of Zelda Fanfare',
            'ff_mario': 'Super Mario Fanfare', 'ff_nes': 'Earthbound Fanfare', 'ff_poke': 'Pokemon Fanfare', 'ff_samus': 'Metroid Fanfare',
            'ff_yoshi': 'Yoshi Fanfare'}
    ks = kinds('melee'); m = {}
    for f, k in ks.items():
        k2 = {'nana': 'popo', 'gkoopa': 'koopa'}.get(k, k)   # (Nana plays with Popo; Giga Bowser is Bowser's: a form, never a winner of its own)
        if k2 in CK: m[f] = HPS[CK[k2]]
    used = sorted(set(m.values()))
    themes = {t: dict(title=NAME[t], hps=t + '.hps', hps_index=HPS.index(t), source='disc audio/%s.hps' % t) for t in used}
    return dict(decode='hps (the engine decodes it: melee_audio stage music path); rendered by `sminv clip hps`',
                ref='melee gm_1601.c:ckind_victory_themes / fn_80160400 (called from gmresult.c with the winner\'s CharacterKind); lbaudio_ax.c:hps_files',
                themes=themes, map=m, default=None, guess=[],
                note='no theme (fn_80160400 returns -1): Master/Crazy Hand, the wireframes and Sandbag')


def brawl():
    br = sminv(['brawl', 'brsar', os.path.join(INV, 'brawl/disc/sound/smashbros_sound.brsar')])   # id<TAB>symbol<TAB>file<TAB>vol
    sym = {}
    for l in br.splitlines():
        p = l.split('\t')
        if len(p) >= 3 and re.match(r'snd_bgm_Z\d+_F', p[1]): sym[p[1][len('snd_bgm_'):]] = p[2]
    S = {'mario': 'Z01_FMARIO', 'donkey': 'Z02_FDONKEY', 'link': 'Z03_FLINK', 'samus': 'Z04_FSAMUS', 'yoshi': 'Z05_FYOSSY', 'kirby': 'Z06_FKIRBY',
         'fox': 'Z07_FFOX', 'pikachu': 'Z08_FPIKACHU', 'luigi': 'Z09_FLUIGI', 'captain': 'Z10_FCAPTAIN', 'ness': 'Z11_FNESS', 'koopa': 'Z12_FKUOPA',
         'peach': 'Z13_FPEACH', 'zelda': 'Z14_FZELDA', 'sheik': 'Z15_FSHEIK', 'popo': 'Z16_FICHICLIMBER', 'marth': 'Z17_FMARTH',
         'gamewatch': 'Z18_FGAMEWATCH', 'falco': 'Z19_FFALCO', 'ganon': 'Z20_FGANON', 'wario': 'Z21_FWARIO', 'metaknight': 'Z22_FMETAKNIGHT',
         'pit': 'Z23_FPITT', 'szerosuit': 'Z24_FZEROSAMUS', 'pikmin': 'Z25_FPIKMIN', 'lucas': 'Z26_FLUCAS', 'diddy': 'Z27_FDIDDY',
         'poketrainer': 'Z28_FPOKETRAINER', 'dedede': 'Z32_FDEDEDE', 'lucario': 'Z33_FLICARIO', 'ike': 'Z34_FIKE', 'robot': 'Z35_FROBOT',
         'purin': 'Z37_FPURIN', 'toonlink': 'Z41_FTOONLINK', 'snake': 'Z46_FSNAKE', 'sonic': 'Z47_FSONIC'}
    # no symbol for these: the forms play their parent's, and Wolf has none in the archive (Fox's is a GUESS)
    ALIAS = {'nana': 'popo', 'pokezenigame': 'poketrainer', 'pokefushigisou': 'poketrainer', 'pokelizardon': 'poketrainer', 'wolf': 'fox'}
    guess = ['wolf', 'squirtle', 'ivysaur', 'charizard']
    m, files = {}, {}
    for f, k in kinds('brawl').items():
        k2 = ALIAS.get(k, k)
        if k2 in S and S[k2] in sym:
            fn = sym[S[k2]]                      # strm/Z01.brstm
            tid = os.path.basename(fn)[:-len('.brstm')]
            files[tid] = fn
            m[f] = tid
    themes = {}
    for tid, fn in sorted(files.items()):
        who = sorted(s for s, f in sym.items() if f == fn)
        themes[tid] = dict(file=fn, symbols=who, source='disc sound/%s (smashbros_sound.brsar symbols %s)' % (fn, ', '.join(who)))
    return dict(decode='brstm (the engine decodes it: brawl_audio stage music path); rendered by `sminv clip brstm`',
                ref='smashbros_sound.brsar symbol table (`sminv brawl brsar`): snd_bgm_Z##_F<NAME> -> strm file (many symbols share one file)',
                themes=themes, map=m, default=None, guess=guess,
                note='no theme: Giga Bowser, Wario-Man, the alloys (forms/enemies). Wolf has no symbol in the archive (Fox\'s is a guess); the Pokemon Trainer\'s three Pokemon share the trainer\'s Z28 symbol')


def sm4sh():
    heads = {}
    for l in open(os.path.join(INV, 'sm4sh/bgm_heads.jsonl')):
        j = json.loads(l)
        mm = re.search(r'snd_bgm_(Z\d+_F_\w+)\.nus3bank', j['path'])
        if mm: heads[mm.group(1)] = (j['title'], j['path'], j)
    N = {'mario': 'Mario', 'donkey': 'Donkey', 'link': 'Link', 'samus': 'Samus', 'yoshi': 'Yoshi', 'kirby': 'Kirby', 'fox': 'Fox', 'pikachu': 'Pikachu',
         'luigi': 'Luigi', 'captain': 'Captain', 'ness': 'Ness', 'koopa': 'Koopa', 'peach': 'Peach', 'zelda': 'Zelda', 'sheik': 'Sheik', 'marth': 'Marth',
         'gamewatch': 'GameWatch', 'falco': 'Falco', 'ganon': 'Ganon', 'wario': 'Wario', 'metaknight': 'Metaknight', 'pit': 'Pit', 'szerosuit': 'ZeroSamus',
         'pikmin': 'Pikmin', 'diddy': 'Diddy', 'dedede': 'Dedede', 'lucario': 'Lucario', 'ike': 'Ike', 'robot': 'Robot', 'purin': 'Purin',
         'toonlink': 'ToonLink', 'sonic': 'Sonic', 'lizardon': 'Lizardon', 'mariod': 'MarioD', 'lucina': 'Lucina', 'pitb': 'PitB', 'rosetta': 'Rosetta',
         'wiifit': 'Wiifit', 'littlemac': 'Littlemac', 'murabito': 'Murabito', 'palutena': 'Palutena', 'reflet': 'Reflet', 'duckhunt': 'Duckhunt',
         'koopajr': 'Koopajr', 'shulk': 'Shulk', 'gekkouga': 'Gekkouga', 'pacman': 'Pacman', 'rockman': 'Rockman', 'mewtwo': 'Mewtwo', 'ryu': 'Ryu',
         'lucas': 'Lucas', 'roy': 'Roy', 'cloud': 'Cloud', 'bayonetta': 'Bayonetta', 'kamui': 'Kamui', 'miifighter': 'MiiFighter',
         'miiswordsman': 'MiiFighter', 'miigunner': 'MiiFighter'}
    ALIAS = {'warioman': 'wario', 'koopag': 'koopa', 'littlemacg': 'littlemac', 'lucariom': 'lucario', 'miienemyf': 'miifighter',
             'miienemys': 'miifighter', 'miienemyg': 'miifighter'}
    byname = {k.split('_F_', 1)[1].lower(): k for k in heads}
    m = {}
    for f, k in kinds('sm4sh').items():
        k2 = ALIAS.get(k, k)
        n = N.get(k2)
        if n and n.lower() in byname: m[f] = byname[n.lower()]
    themes = {t: dict(title='Victory fanfare (%s)' % t.split('_F_', 1)[1], file=heads[t][1], source='.wua ' + heads[t][1]) for t in sorted(set(m.values()))}
    return dict(decode='nus3bank/idsp (the engine decodes it: sm4sh_audio stage music path); rendered by `sminv sm4sh clips`',
                ref='content/sound/bgm/snd_bgm_Z##_F_<Name>.nus3bank: the file name is the mapping (one per fighter; the three Mii types share Z00_F_MiiFighter)',
                themes=themes, map=m, default=None, guess=[],
                note='forms and enemies use their parent\'s: Wario-Man, Giga Bowser, Giga Mac, Mega Lucario, the Fighting Mii Team. Ice Climbers, Pokemon Trainer and Wolf are not in Smash 4',
                _heads=heads)


def ultimate():
    os.makedirs(TMP, exist_ok=True)
    dbp = os.path.join(TMP, 'ui/param/database/ui_bgm_db.prc')
    if not os.path.exists(dbp):
        subprocess.run([ULTX, 'extract-many', ARC, TMP], input='ui/param/database/ui_bgm_db.prc\n', capture_output=True, text=True)
    out = subprocess.run([SMINV, 'ult', 'prc-json', dbp, os.path.join(CACHE, 'ultimate/labels')], capture_output=True, text=True).stdout
    jingle = {r['ui_chara_id'][len('ui_chara_'):]: r['data_name'] for r in json.loads(out)['fighter_jingle']}
    ALIAS = {'popo': 'ice_climber', 'koopag': 'koopa', 'eflame': 'flame_only', 'elight': 'light_only', 'nana': 'ice_climber'}
    m = {}
    for f, k in kinds('ultimate').items():
        k2 = ALIAS.get(k, k)
        if k2 in jingle: m[f] = jingle[k2]
    themes = {t: dict(title='Victory fanfare (%s)' % t.split('_f_', 1)[1], stream='/sound/bgm/bgm_%s.nus3audio' % t, source='data.arc sound/bgm/bgm_%s.nus3audio' % t)
              for t in sorted(set(m.values()))}
    return dict(decode='nus3audio/opus (the engine decodes it: ult_audio stage music path); rendered by `sminv clip nus3audio`',
                ref='ui_bgm_db.prc table fighter_jingle (ui_chara_id -> data_name); streams sound/bgm/bgm_<data_name>.nus3audio',
                themes=themes, map=m, default=None, guess=[],
                note='in the table: Dark Samus plays Ridley\'s (z94) and Daisy Peach\'s; Chrom Lucina\'s; Ken Ryu\'s; Richter Simon\'s; Wolf Fox\'s; Joker\'s z97a is his P5 theme (z97b, z97c are his other costumes\' themes, not in the table). Not in the table: Giga Bowser, the Fighting Mii Team (forms)',
                _jingle=jingle)


RESULTS = {   # the RESULTS THEME: the music after the jingle, for the rest of the results screen
    'ssb64': dict(id='Results', bgm_id=22, title='VS Mode Results', source='S1_music.sbk sequence 22 (nSYAudioBGMResults)',
                  start='when the winner jingle\'s sequence player stops (ssb64 mnvsresults.c:mnVSResultsAudioThreadUpdate polls gSYAudioCSPlayers[0]->state == AL_STOPPED, then syAudioPlayBGM(0, nSYAudioBGMResults))',
                  loop='the sequence loops by its own loop events (S1_music.sbk sequence 22; engine/audio/n64seq.c n64seq_loop_info): from 0.28 s to 35.39 s of the sequence',
                  seconds=35.39, loop_seconds=[0.28, 35.39]),
    'melee': dict(none=True, source='gmresult.c plays only fn_80160400\'s theme (lbAudioAx_80023F28, unless the match was cancelled); no other BGM call in the results'),
    'brawl': dict(id='X08', title='Results Display Screen', file='strm/X08.brstm', symbol='X08_VSRESULT', source='disc sound/strm/X08.brstm (snd_bgm_X08_VSRESULT)',
                  start='after the jingle (sequencing in the game\'s code is not available: UNVERIFIED, taken from the wiki)'),
    'sm4sh': dict(id='CRS24_VS_Result', title='Results Display Screen', path='content/sound/bgm/snd_bgm_CRS24_VS_Result.nus3bank',
                  source='.wua content/sound/bgm/snd_bgm_CRS24_VS_Result.nus3bank', start='after the jingle (UNVERIFIED sequencing, from the wiki)'),
    'ultimate': dict(id='crs24_vs_result', title='Results Screen - Super Smash Bros. for 3DS / Wii U', stream='/sound/bgm/bgm_crs24_vs_result.nus3audio',
                     source='data.arc sound/bgm/bgm_crs24_vs_result.nus3audio', start='after the jingle (UNVERIFIED sequencing, from the wiki)',
                     note='the same 52.26 s track and loop points as Smash 4\'s (the wiki: Ultimate reuses it)'),
}

AFTER = {   # what the data and the wiki (ssbwiki.com/Victory_theme) say, with the verdict
    'ssb64': dict(verified='the mapping, the jingle-then-results sequencing (the sequence player stops, then BGM 22) and the lengths are from the decomp and the engine\'s sequence player (checked against mupen64plus captures of the Fox, Mario and Pokemon jingles)'),
    'melee': dict(verified='no results theme: gmresult.c starts only the fighter\'s victory theme (decomp)'),
    'brawl': dict(verified='Meta Knight has his own file (Z22); Wolf has no symbol in the archive, the wiki says Fox\'s',
                  unverified='the jingle-then-X08 sequencing is the wiki\'s (no Brawl decomp)'),
    'sm4sh': dict(verified='Cloud\'s Z85 stream loops (7.904 s to the end); CRS24_VS_Result is the results theme by name',
                  unverified='that Cloud\'s loop replaces the results theme, and the sequencing, are the wiki\'s'),
    'ultimate': dict(verified='Cloud (z85), Joker (z97a/b/c) and Sephiroth (zz05) streams carry loop points; Kazuya\'s zz07 is a 5.7 s mono stream of silence (no music); crs24_vs_result equals Smash 4\'s track and loop',
                     unverified='Sephiroth\'s stream is a drone with flame sounds that loops (a data fact), but how the game ends it, which Joker costume plays z97b/z97c (the jingle table lists only z97a), and the sequencing are not in the data we read'),
}

GAMES = {'ssb64': ssb64, 'melee': melee, 'brawl': brawl, 'sm4sh': sm4sh, 'ultimate': ultimate}


def toml_str(s): return '"' + str(s).replace('\\', '\\\\').replace('"', '\\"') + '"'


def main():
    only = ([a for a in sys.argv if a.startswith('--games=')] or [''])[0][8:].split(',') if any(a.startswith('--games=') for a in sys.argv) else list(GAMES)
    norender = '--no-render' in sys.argv
    res = {g: GAMES[g]() for g in only}
    for g, r in res.items():
        jobs = []
        if g == 'melee': jobs = [(t, 'hps', os.path.join(INV, 'melee/audio', v['hps'])) for t, v in r['themes'].items()]
        if g == 'brawl': jobs = [(t, 'brstm', os.path.join(INV, 'brawl/disc/sound', v['file'])) for t, v in r['themes'].items()]
        if g == 'sm4sh': jobs = [(t, 'sm4sh', (r['_heads'][t][0], r['_heads'][t][1])) for t in r['themes']]
        if g == 'ultimate': jobs = [(t, 'nus3audio', os.path.join(INV, 'ultimate/stream:/sound/bgm/bgm_%s.nus3audio' % t)) for t in r['themes']]
        R = dict(RESULTS[g]); r['results'] = R
        rj = None
        if g == 'brawl': rj = ('results', 'brstm', os.path.join(INV, 'brawl/disc/sound', R['file']))
        if g == 'sm4sh':
            hd = [json.loads(l) for l in open(os.path.join(INV, 'sm4sh/bgm_heads.jsonl'))]
            h = next(x for x in hd if x['path'] == R['path'])
            rj = ('results', 'sm4sh', (h['title'], h['path']))
        if g == 'ultimate': rj = ('results', 'nus3audio', os.path.join(INV, 'ultimate/stream:/sound/bgm/bgm_%s.nus3audio' % R['id']))
        if rj: jobs.append(rj)
        info = {} if norender or not jobs else render(g, jobs)
        r['_info'] = info
        r['results_info'] = info.pop('results', None)
        # a theme that loops (its stream has loop points) plays on instead of the results theme; a silent stream is no theme at all
        r['loops'] = sorted(f for f, t in r['map'].items() if loop(info.get(t)))
        r['silent'] = []
        for f, t in r['map'].items():
            wp = os.path.join(OUT, g, t + '.wav')
            if info.get(t) and os.path.exists(wp):
                import wave, array
                w = wave.open(wp); a = array.array('h'); a.frombytes(w.readframes(w.getnframes()))
                if max(map(abs, a), default=0) < 64: r['silent'].append(f)
        if info:
            with open(os.path.join(OUT, g, 'index.tsv'), 'w') as f:
                f.write('theme\tfighters\tseconds\tloop_start\tloop_end\tok\n')
                R = r['results']; rj = r.get('results_info')
                if rj and rj.get('rate'):
                    lp = loop(rj) or ['', '']
                    f.write('results (%s)\t\t%s\t%s\t%s\t%s\n' % (R['id'], secs(rj) or '', lp[0], lp[1], rj.get('ok')))
                for t in r['themes']:
                    fs = ','.join(sorted(k for k, v in r['map'].items() if v == t)); j = info.get(t, {}); lp = loop(j) or ['', '']
                    f.write('%s\t%s\t%s\t%s\t%s\t%s\n' % (t, fs, secs(j) or '', lp[0], lp[1], j.get('ok')))
    if '--toml' in sys.argv or True:
        L = ['# themes.toml — each fighter\'s VICTORY THEME in every game (tools/music/victory_themes.py writes it). Data only: no audio.',
             '#',
             '# [<game>]              decode: how the engine can load the audio; ref: where the mapping comes from; note: exceptions; default: the theme',
             '#                       played for a fighter with no entry (absent: none plays); guess: fighters whose mapping is a guess',
             '# [<game>.theme.<id>]  one distinct theme: its title, where its file lives (source) and, once rendered, seconds and loop (seconds)',
             '# [<game>.fighter]      fighter id (data/fighters.toml) = theme id. A fighter absent here has none (forms are mapped to their parent\'s',
             '#                       theme where the game gives one: see the game\'s note); a mixed-game match uses the WINNER\'s own game.',
             '', 'version = 1', '']
        for g, r in res.items():
            L += ['[%s]' % g, 'decode = %s' % toml_str(r['decode']), 'ref = %s' % toml_str(r['ref'])]
            if r.get('note'): L.append('note = %s' % toml_str(r['note']))
            if r.get('default'): L.append('default = %s' % toml_str(r['default']))
            if r['guess']: L.append('guess = [%s]' % ', '.join(toml_str(x) for x in r['guess']))
            L.append('')
            for t, v in r['themes'].items():
                L.append('[%s.theme.%s]' % (g, t))
                for k, x in v.items():
                    L.append('%s = %s' % (k, ('[%s]' % ', '.join(toml_str(y) for y in x)) if isinstance(x, list) else (str(x) if isinstance(x, (int, float)) else toml_str(x))))
                j = r['_info'].get(t)
                if j and secs(j): L.append('seconds = %s' % secs(j))
                if j and loop(j): L.append('loop = [%s, %s]' % tuple(loop(j)))
                L.append('')
            R = r['results']; rj = r.get('results_info')
            L.append('[%s.results]' % g)
            if R.get('none'): L.append('none = true')
            for k in ('id', 'title', 'bgm_id', 'file', 'path', 'stream', 'symbol', 'source', 'start', 'loop', 'note'):
                if k in R: L.append('%s = %s' % (k, str(R[k]) if isinstance(R[k], int) else toml_str(R[k])))
            if 'seconds' in R: L.append('seconds = %s' % R['seconds'])   # (a sequence's: its own player's numbers, not a render's)
            if 'loop_seconds' in R: L.append('loop_seconds = [%s, %s]' % tuple(R['loop_seconds']))
            if rj and secs(rj): L.append('seconds = %s' % secs(rj))
            if rj and loop(rj): L.append('loop_seconds = [%s, %s]' % tuple(loop(rj)))
            if rj and not rj.get('ok', True): L.append('render_error = %s' % toml_str(rj.get('err', '')))
            L.append('')
            AFT = AFTER.get(g, {})
            L.append('[%s.after]' % g)
            L.append('# fighters whose own theme LOOPS (loop points in its stream), so the game plays it on instead of the results theme: computed from the streams (UNVERIFIED how the game decides; the wiki agrees)')
            L.append('loops_replace_results = [%s]' % ', '.join(toml_str(x) for x in r['loops']))
            L.append('# fighters whose theme stream is silent (no music; the announcer only)')
            L.append('silent = [%s]' % ', '.join(toml_str(x) for x in r['silent']))
            for k, v in AFT.items(): L.append('%s = %s' % (k, toml_str(v)))
            L.append('')
            L.append('[%s.fighter]' % g)
            for f in FIGHTERS:
                if f in r['map']: L.append('%s = %s' % (f, toml_str(r['map'][f])))
            L.append('')
        open(os.path.join(REPO, 'data/victory/themes.toml'), 'w').write('\n'.join(L))
    for g, r in res.items():
        none = [f for f in FIGHTERS if g in FIGHTERS[f] and f not in r['map']]
        print(g, len(r['themes']), 'themes,', len(r['map']), 'fighters mapped;', len(none), 'without:', ' '.join(none))


main()
