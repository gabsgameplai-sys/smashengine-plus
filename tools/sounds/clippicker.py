#!/usr/bin/env python3
"""Clip picker: choose the sound(s) each fighter makes when it is selected on the character select screen.

For every fighter of every game this decodes a list of candidate clips (the fighter's voice lines, its moves' sound
effects, shared hit sounds, a home stage's sounds, and the announcer's name call) to small MP3 files in the cache
folder, writes one self-contained HTML page next to them and serves it, so the clips are heard in your own browser
(nothing here plays a sound). The picks, each with a start offset, go to data/css/select_sounds.toml (format at the
top of that file).

  python3 tools/sounds/clippicker.py build            # extract (once), encode, write <cache>/clippicker/index.html
  python3 tools/sounds/clippicker.py serve            # http://127.0.0.1:8750/  (the page's "Save" writes the TOML)
  python3 tools/sounds/clippicker.py build --games melee,brawl --rebuild

The page also works opened from the folder as a file (no server): "Download TOML" then saves the picks; with the
server the "Save to repo" button writes data/css/select_sounds.toml atomically.

Where the clips come from (each game's own data, through the engine's decoders; nothing is played):
  all       <cache>/<game>/sysaudio/names/<fighter>.wav: the announcer's name call, the pick "name".
  ssb64     <cache>/ssb64/sysaudio/fgm/fgm_<id>.wav (sysaudio's render of every FGM script); a fighter's are the
            nSYAudioVoice<Fighter>* (voices) and nSYAudioFGM<Fighter>* (effects) ids of the decomp's gm/gmsound.h
            (~/decomps/ssb64); the stage ids it names (Sector, Jungle, Hyrule ...) are the home stage's.
  melee     build-fe/sysaudio --fighters: every sound id of the fighter's bank (audio/us/<fighter>.ssm) and of the stage
            banks, rendered through the .sem script (name sfx_<id>, id = bank * 10000 + index). The size variants
            (+1 / +2 ids: the Super and Poison Mushroom's pitch -350 / +450 cents of the same sound) are left out.
  brawl     the RSAR's snd_vc_* (voices, snd_vc_select_*), snd_se_<fighter>_*, snd_se_stage_<stage>_*.
  sm4sh     the tones of fighter/<name>/sound/snd_vc_* and snd_se_*.nus3bank, stage/*/*/sound/sound*.nus3bank.
  ultimate  the entries of sound/bank/fighter_voice/vc_<name>_c<NN> and sound/bank/fighter/se_<name>_c<NN>.
  moves     build-fe/sndaudit --sounds: every sound a fighter's moves (jab ... specials, walk, dash, jump) play, with
            its bank: the shared effects among them are exported (sysaudio --wanted) and added.

A clip id in the picks file is "<game>:<name>" as ui_sounds.toml names a game's sound (FRONTEND 3.19), or "name"
for the announcer's call of the fighter.
"""
import argparse
import array
import concurrent.futures
import hashlib
import http.server
import json
import math
import os
import re
import shutil
import socketserver
import struct
import subprocess
import sys
import tempfile
import tomllib
import wave
import glob

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
GAMES = [('ssb64', 'SSB64'), ('melee', 'Melee'), ('brawl', 'Brawl'), ('sm4sh', 'Smash 4'), ('ultimate', 'Ultimate')]
GAME_KEYS = [g for g, _ in GAMES]
PICKS_DEFAULT = os.path.join(REPO, 'data', 'css', 'select_sounds.toml')
CATS = ['name', 'voice', 'attack', 'special', 'movement', 'hit', 'stage', 'other']
CAP = {'voice': 30, 'attack': 14, 'special': 14, 'movement': 10, 'hit': 8, 'stage': 10, 'other': 8}   # candidates per fighter
STAGE_PER_FIGHTER = 2       # home stages with sounds shown
STAGE_CLIPS = 6             # per stage
MAX_SECONDS = 6.0           # a longer clip is cut
STAGE_MAX_SECONDS = 4.0     # stage sounds: short ones only
KEY_RE = re.compile(r'^[A-Za-z0-9_\-]+$')
ID_RE = re.compile(r'^(name|[a-z0-9]+:[A-Za-z0-9_.\-]+)$')
MAX_PICKS = 16
AT_MAX = 20.0


def cache_root():
    d = os.environ.get('SM_CACHE_DIR')
    if d:
        return d
    return os.path.join(REPO, 'cache')


def out_dir():
    return os.path.join(cache_root(), 'clippicker')


def atomic_write(path, data):
    d = os.path.dirname(path)
    os.makedirs(d, exist_ok=True)
    fd, tmp = tempfile.mkstemp(dir=d, prefix='.tmp_', suffix='.part')
    try:
        with os.fdopen(fd, 'wb') as f:
            f.write(data if isinstance(data, bytes) else data.encode('utf-8'))
        os.replace(tmp, path)
    except BaseException:
        if os.path.exists(tmp):
            os.unlink(tmp)
        raise


# --- reading the engine's extraction ----------------------------------------------------------------------------

def read_tsv(path):
    rows = []
    if not os.path.isfile(path):
        return rows
    with open(path, encoding='utf-8', errors='replace') as f:
        head = f.readline().rstrip('\n').split('\t')
        for line in f:
            parts = line.rstrip('\n').split('\t')
            if len(parts) == len(head):
                rows.append(dict(zip(head, parts)))
    return rows


def roster(game):
    """[{id, name, kind, name_wav}] from sysaudio's names/index.tsv (the fighters the engine offers), in the
    character select's order (data/css/roster_order.txt) where it names them."""
    base = os.path.join(cache_root(), game, 'sysaudio', 'names')
    out = []
    for r in read_tsv(os.path.join(base, 'index.tsv')):
        wav = os.path.join(base, r['fighter'] + '.wav')
        out.append({'id': r['fighter'], 'name': r['name'], 'kind': r['kind'], 'name_wav': wav if os.path.isfile(wav) else None})
    order = {}
    try:
        with open(os.path.join(REPO, 'data', 'css', 'roster_order.txt'), encoding='utf-8') as f:
            for line in f:
                if line.startswith('#') or ':' not in line:
                    continue
                for fid in line.split(':', 1)[1].split():
                    order.setdefault(fid, len(order))
    except OSError:
        pass
    out.sort(key=lambda r: (order.get(r['id'], 10**6), r['name']))
    return out


class Raw:
    """One game's extracted clips (sysaudio --fighters): rows by group and by lower-case name."""

    def __init__(self, root, game):
        self.root = os.path.join(root, game)
        self.rows = read_tsv(os.path.join(self.root, 'index.tsv'))
        self.by_group = {}
        self.by_name = {}
        for r in self.rows:
            r['path'] = os.path.join(self.root, r['group'], r['name'] + '.wav')
            r['dur'] = int(r['frames']) / float(r['rate'])
            self.by_group.setdefault(r['group'], []).append(r)
            self.by_name.setdefault(r['name'].lower(), r)


# --- naming and ranking ---------------------------------------------------------------------------------------------

# (pattern on the lower-case name, tag, score): the first match wins. The score orders the voice candidates and
# decides which fit under the cap; the select screen wants a call or a line, not a pain grunt.
RULES = [
    (r'select', 'select', 100),
    (r'(?<![a-z])win(?!k)|victory', 'win', 95),
    (r'appeal|taunt|appear|entry|entrance', 'taunt', 90),
    (r'final', 'final smash', 85),
    (r'ouen|cheer|public', 'cheer', 70),
    (r'cliff|guard|escape|passive|heavy', 'reaction', 15),
    (r'attack|smash|special|swing|spin|throw|catch|shoot|charge', 'attack', 60),
    (r'knockout|dead|ko\b|fura|sleep|damage|fly|ottotto|passive|heavy|swim|cliff|missfoot|jump|land|escape|down', 'reaction', 15),
]
RULES = [(re.compile(p), t, s) for p, t, s in RULES]


def rank(name):
    low = name.lower()
    for rx, tag, score in RULES:
        if rx.search(low):
            return tag, score
    if re.search(r'_\d{2,3}$', low):
        return 'line', 50
    return 'line', 40


# a sound effect's category from its name
SFX_RULES = [
    ('special', re.compile(r'special|spec_|final|_sp\d|spcl|smashappeal')),
    ('movement', re.compile(r'jump|land|dash|step|foot|walk|run|brake|guard|shield|escape|turn|slip|cliff|ladder|squat|wait|swim|fall|down|passive')),
    ('attack', re.compile(r'swing|attack|smash|slash|punch|kick|hit|jab|tilt|throw|catch|grab|air|slap|bite|spin|shoot|fire|blade|sword|ms\d')),
]
MOVE_CAT = {'nspecial': 'special', 'sspecial': 'special', 'uspecial': 'special', 'dspecial': 'special', 'walk': 'movement', 'dash': 'movement',
            'jump': 'movement', 'djump': 'movement', 'shield': 'movement'}


def sfx_cat(name, moves=()):
    """The category of a sound effect: from the moves that play it, else from its name."""
    ms = set(moves)
    if any(m in MOVE_CAT and MOVE_CAT[m] == 'special' for m in ms):
        return 'special'
    if any(m not in MOVE_CAT and not m.startswith('taunt') for m in ms):
        return 'attack'
    if any(m in MOVE_CAT for m in ms):
        return 'movement'
    low = name.lower()
    for cat, rx in SFX_RULES:
        if rx.search(low):
            return cat
    return 'other'


def pretty(name, fighter_tokens):
    """A readable label: the id with the game's fighter prefix dropped."""
    s = re.sub(r'^(snd_vc_|vc_|snd_se_|se_)', '', name, flags=re.I)
    for t in fighter_tokens:
        s = re.sub(r'^(select_|ouen_)?' + re.escape(t) + r'_?', lambda m: m.group(1) or '', s, flags=re.I)
    return s.strip('_') or name


# --- the moves' sounds (sndaudit --sounds) -----------------------------------------------------------------------------

def read_moves_sounds(path):
    """{game: {fighter: {name: (set of moves, voice)}}}, the sound as its game's clip name (None where it has none)."""
    out = {}
    if not path or not os.path.isfile(path):
        return out
    with open(path, encoding='utf-8', errors='replace') as f:
        for line in f:
            p = line.rstrip('\n').split('\t')
            if len(p) != 7:
                continue
            game, fighter, _c, move, voice, nm, bank = p
            name = sound_name(game, nm)
            if not name:
                continue
            d = out.setdefault(game, {}).setdefault(fighter, {})
            e = d.setdefault(name, [set(), False, bank])
            e[0].add(move)
            e[1] = e[1] or voice == '1'
    return out


def sound_name(game, nm):
    """The clip name behind sndaudit's description of a play."""
    if game == 'ssb64':
        m = re.match(r'fgm (\d+)$', nm)
        return 'fgm_%03d' % int(m.group(1)) if m else None
    if game == 'melee':
        m = re.match(r'sfx (\d+)$', nm)
        return 'sfx_%d' % int(m.group(1)) if m and int(m.group(1)) > 0 else None
    if game == 'brawl':
        m = re.match(r'-?\d+ (snd_\S+)$', nm, re.I)
        return m.group(1) if m else None
    m = re.match(r'(?:seq \w+ -> |\w{8,10} )(\S+)$', nm)
    return m.group(1) if m else None


# --- Melee: the size variants -------------------------------------------------------------------------------------------

def melee_sem():
    """smash2.sem from the import cache (the SMC1 container's payload), parsed enough to read the scripts."""
    files = glob.glob(os.path.join(cache_root(), 'melee', 'sound', 'audio_us_smash2.sem.*.smc'))
    if not files:
        return None
    raw = open(files[0], 'rb').read()
    n = struct.unpack_from('<I', raw, 0x20)[0]
    if raw[:4] != b'SMC1' or n > len(raw):
        return None
    sem = raw[-n:]
    be = lambda o: struct.unpack_from('>I', sem, o)[0]
    o = 0
    o += 4 + 4 * be(o)
    o += 4 + 4 * be(o)
    nb = be(o)
    bstart = [be(o + 4 + 4 * i) for i in range(nb)]
    o += 4 + 4 * nb
    ns = be(o)
    sptr = [be(o + 4 + 4 * i) for i in range(ns)]
    return sem, be, bstart, sptr


def _wait(t, w):
    if t == 0:
        return w & 0xFFFFFF
    if t in (6, 7, 8, 9, 10, 11, 16, 17, 18, 19):
        return (w >> 8) & 0xFFFF
    if t in (12, 13):
        return (w >> 16) & 0xFF
    return 0


def melee_plays(S, sid):
    """[(sample id, pitch cents at its start)], loops: what the sound's script plays (axdriver.c's commands 1, 12, 13)."""
    sem, be, bstart, sptr = S
    bank, idx = divmod(sid, 10000)
    if bank >= len(bstart):
        return None, False
    k = bstart[bank] + idx
    if k >= len(sptr):
        return None, False
    pc = sptr[k] // 4
    pitch, plays, pend, loops = 0, [], None, False
    s16 = lambda v: struct.unpack('>h', struct.pack('>H', v & 0xFFFF))[0]
    for _ in range(300):
        if 4 * pc + 4 > len(sem):
            break
        w = be(4 * pc)
        ty = w >> 24
        size = _wait(ty, w)
        if size and pend is not None:
            plays.append((pend, pitch))
            pend = None
        if ty == 1:
            pend = w & 0xFFFF
        elif ty in (2, 3):
            loops = True
        elif ty == 12:
            pitch = s16(w)
        elif ty == 13:
            pitch = max(-0x2A30, min(0x960, pitch + s16(w)))
        elif ty in (14, 15):
            if pend is not None:
                plays.append((pend, pitch))
            break
        pc += 1
    return plays, loops


def melee_size_variants(S, ids):
    """The ids that are a size-modified copy of another: Player_AdjustSFXIDForSizeModifier adds 1 (Super Mushroom) or
    2 (Poison Mushroom) to a sound's id, and the copies are the same script with the pitch -350 / +450 cents."""
    ids = set(ids)
    bad = set()
    if not S:
        return bad
    plays = {i: melee_plays(S, i) for i in ids}
    for i in ids:
        pl, lp = plays[i]
        if not pl:
            continue
        for back, delta in ((1, -350), (2, 450)):
            o = plays.get(i - back)
            if o and o[0] and len(o[0]) == len(pl) and o[1] == lp and all(a[0] == b[0] and b[1] + delta == a[1] for a, b in zip(pl, o[0])):
                bad.add(i)
    return bad


# --- candidate collection per game ---------------------------------------------------------------------------------------

# Home stages by fighter id: lower-case words looked for in a game's stage names (the first two stages that match)
HOME = {
    'mario': ['castle', 'kart', 'mariopast', 'marioU'], 'luigi': ['mansion', 'castle'], 'peach': ['castle'], 'bowser': ['castle'],
    'dr_mario': ['castle', 'mariopast'], 'bowser_jr': ['kart'], 'rosalina': ['galaxy'], 'daisy': ['castle'], 'wario': ['madein', 'gamer'],
    'donkey_kong': ['kongo', 'jungle', 'dkreturns'], 'diddy_kong': ['jungle', 'kongo', 'dkreturns'], 'king_k_rool': ['jungle'],
    'link': ['hyrule', 'skyward', 'greatbay'], 'zelda': ['hyrule', 'skyward'], 'sheik': ['hyrule', 'skyward'], 'ganondorf': ['hyrule', 'skyward'],
    'young_link': ['hyrule', 'greatbay'], 'toon_link': ['hyrule', 'skyward'],
    'samus': ['zebes', 'norfair', 'metroid'], 'zero_suit_samus': ['zebes', 'metroid'], 'dark_samus': ['zebes', 'norfair'], 'ridley': ['zebes', 'norfair'],
    'yoshi': ['yorster', 'yoshi'], 'kirby': ['greens', 'pupupu', 'halberd'], 'meta_knight': ['halberd', 'greens', 'pupupu'],
    'king_dedede': ['pupupu', 'greens', 'halberd'],
    'fox': ['corneria', 'starfox', 'venom'], 'falco': ['corneria', 'starfox', 'venom'], 'wolf': ['corneria', 'starfox', 'venom'],
    'pikachu': ['pstadium', 'stadium'], 'jigglypuff': ['pstadium', 'stadium'], 'pichu': ['pstadium', 'stadium'], 'mewtwo': ['pstadium', 'stadium'],
    'pokemon_trainer': ['pstadium', 'stadium'], 'squirtle': ['pstadium', 'stadium'], 'ivysaur': ['pstadium', 'stadium'],
    'charizard': ['pstadium', 'stadium'], 'lucario': ['pstadium', 'stadium', 'kalos'], 'greninja': ['kalos', 'stadium'],
    'captain_falcon': ['mutecity', 'fzero', 'bigblue'], 'ness': ['onett', 'fourside', 'newpork'], 'lucas': ['newpork', 'onett'],
    'ice_climbers': ['icicle', 'ice'], 'marth': ['emblem', 'castle'], 'roy': ['emblem'], 'ike': ['emblem'], 'lucina': ['emblem'],
    'chrom': ['emblem'], 'robin': ['emblem'], 'corrin': ['emblem'], 'mr_game_and_watch': ['gw', 'flat'],
    'snake': ['metalgear', 'shadow'], 'olimar': ['pikmin', 'distant'], 'pit': ['skyworld', 'palutena'], 'dark_pit': ['skyworld', 'palutena'],
    'palutena': ['palutena', 'skyworld'], 'sonic': ['greenhill', 'windyhill'], 'little_mac': ['punchout'], 'wii_fit_trainer': ['wiifit'],
    'mega_man': ['wily'], 'ryu': ['streetfighter', 'suzaku'], 'ken': ['streetfighter', 'suzaku'], 'cloud': ['midgar'], 'bayonetta': ['umbra'],
    'duck_hunt': ['duckhunt'], 'villager': ['village'], 'isabelle': ['village'], 'pac_man': ['pacland'], 'rob': ['pilotwings'],
}


def stage_clips(rows):
    """Up to STAGE_CLIPS short sounds of a stage's group, spread over it (by name)."""
    rows = [r for r in rows if 0.25 <= r['dur'] <= STAGE_MAX_SECONDS and float(r['peak']) > 0.02]
    rows.sort(key=lambda r: r['name'])
    if len(rows) <= STAGE_CLIPS:
        return rows
    return [rows[int(i * len(rows) / STAGE_CLIPS)] for i in range(STAGE_CLIPS)]


def home_stages(fid, groups, strip):
    """The stage groups a fighter's home stages match: [(display name, group)]."""
    out = []
    for kw in HOME.get(fid, []):
        for g in sorted(groups):
            if kw.lower() in g.lower() and g not in [x[1] for x in out]:
                out.append((strip(g), g))
    return out[:STAGE_PER_FIGHTER]


def mk(game, name, label, cat, tag, row_or_path, score, hash_=None, **extra):
    path = row_or_path['path'] if isinstance(row_or_path, dict) else row_or_path
    if hash_ is None and isinstance(row_or_path, dict):
        hash_ = row_or_path.get('hash')
    c = {'id': '%s:%s' % (game, name), 'label': label, 'cat': cat, 'tag': tag, 'raw': path, 'name': name, 'score': score, 'hash': hash_}
    c.update(extra)
    return c


def ssb64_enum():
    """nSYAudio* names of gmFGMVoiceID in the decomp, by value (REGION_US branch)."""
    path = os.path.expanduser('~/decomps/ssb64/src/gm/gmsound.h')
    if not os.path.isfile(path):
        return None
    text = open(path, encoding='utf-8', errors='replace').read()
    i = text.index('typedef enum gmFGMVoiceID')
    body = text[i:text.index('}', i)]
    names, stack = [], []
    for line in body.split('\n')[1:]:
        s = re.sub(r'//.*', '', line).strip()
        if s.startswith('#if'):
            stack.append(s.startswith('#if defined(REGION_US)') or s.startswith('#ifdef REGION_US') or s.startswith('#if 1'))
            continue
        if s.startswith('#else'):
            if stack:
                stack[-1] = not stack[-1]
            continue
        if s.startswith('#endif'):
            if stack:
                stack.pop()
            continue
        if stack and not all(stack):
            continue
        s = s.rstrip(',').strip()
        if s.startswith('nSY'):
            names.append(s)
    return names


SSB64_STAGE = {'fox': ['Sector'], 'donkey_kong': ['Jungle'], 'link': ['Hyrule'], 'kirby': ['Pupupu'], 'yoshi': ['Yoster'], 'pikachu': ['Yamabuki'],
               'mario': ['Inishie'], 'jigglypuff': ['Yamabuki']}
SSB64_HITS = ['PunchS', 'PunchM', 'PunchL', 'KickM', 'KickL', 'SlashM', 'SlashL', 'ShockM']


def camel_label(s):
    return re.sub(r'(?<=[a-z0-9])(?=[A-Z])', ' ', s).strip().lower()


def collect_ssb64(fighters, ctx):
    enum = ssb64_enum()
    root = os.path.join(cache_root(), 'ssb64', 'sysaudio', 'fgm')
    mv = ctx['moves'].get('ssb64', {})
    res = {}
    if enum is None:
        ctx['notes'].append('ssb64: ~/decomps/ssb64 missing: no voice names, only the name call')
        return res
    index = {n: i for i, n in enumerate(enum)}

    def wav(i):
        p = os.path.join(root, 'fgm_%03d.wav' % i)
        return p if os.path.isfile(p) else None

    def md5(p):
        return hashlib.md5(open(p, 'rb').read()).hexdigest()
    for f in fighters:
        tok = f['kind'].capitalize()      # kSSB64Chars names: mario, donkey, captain, purin ...
        clips, seen = [], set()
        for n, i in index.items():
            m = re.match(r'nSYAudio(Voice|FGM)(.+)$', n)
            if not m or not wav(i):
                continue
            kind, rest = m.groups()
            if kind == 'Voice':
                if rest.startswith('Public' + tok):
                    label, cat, tag, score = 'crowd chant', 'voice', 'cheer', 70
                elif rest.startswith(tok) and not rest.startswith('Announce'):
                    label = camel_label(rest[len(tok):]) or rest
                    tag, score = rank(rest)
                    cat = 'voice'
                else:
                    continue
            elif rest.startswith(tok) and not rest.startswith('Unk'):
                label = camel_label(rest[len(tok):]) or rest
                cat, tag, score = sfx_cat(rest), 'effect', 40
            else:
                continue
            seen.add(i)
            clips.append(mk('ssb64', 'fgm_%03d' % i, label, cat, tag, wav(i), score, md5(wav(i))))
        for name, (moves, voice, _bank) in mv.get(f['id'], {}).items():     # what the moves play (shared effects)
            i = int(name.split('_')[1])
            if i in seen or not wav(i) or voice:
                continue
            seen.add(i)
            label = camel_label(enum[i][len('nSYAudioFGM'):]) if i < len(enum) and enum[i].startswith('nSYAudioFGM') else name
            clips.append(mk('ssb64', name, label, sfx_cat(label, moves), 'moves: ' + ','.join(sorted(moves))[:30], wav(i), 55, md5(wav(i))))
        for hn in SSB64_HITS:
            n = 'nSYAudioFGM' + hn
            if n in index and wav(index[n]) and index[n] not in seen:
                clips.append(mk('ssb64', 'fgm_%03d' % index[n], 'hit ' + camel_label(hn), 'hit', 'hit', wav(index[n]), 50, md5(wav(index[n]))))
        for kw in SSB64_STAGE.get(f['id'], []):
            for n, i in index.items():
                if n.startswith('nSYAudioFGM') and kw in n and wav(i):
                    clips.append(mk('ssb64', 'fgm_%03d' % i, camel_label(n[11:]), 'stage', 'stage', wav(i), 50, md5(wav(i)), stage=kw))
        res[f['id']] = clips
    return res


MELEE_BANK = {
    'mario': 'mario', 'fox': 'fox', 'captain': 'captain', 'donkey': 'dk', 'kirby': 'kirby', 'koopa': 'koopa', 'link': 'link',
    'seak': 'zs', 'ness': 'ness', 'peach': 'peach', 'popo': 'ice', 'pikachu': 'pikachu', 'samus': 'samus', 'yoshi': 'yoshi',
    'purin': 'purin', 'mewtwo': 'mewtwo', 'luigi': 'luigi', 'mars': 'mars', 'zelda': 'zs', 'clink': 'clink', 'drmario': 'drmario',
    'falco': 'falco', 'pichu': 'pichu', 'gamewatch': 'gw', 'ganon': 'ganon', 'emblem': 'emblem',
}


def collect_melee(fighters, ctx):
    raw = ctx['raw']['melee']
    mv = ctx['moves'].get('melee', {})
    S = melee_sem()
    if not S:
        ctx['notes'].append('melee: smash2.sem not in the import cache: the size variants (pitch +/-) are not removed')
    ids = [int(r['name'].split('_')[1]) for r in raw.rows]
    variants = melee_size_variants(S, ids)
    ctx['melee_variants'] = len(variants)
    stage_groups = {g: rows for g, rows in raw.by_group.items() if g.startswith('stage_')}
    res = {}
    for f in fighters:
        ssm = MELEE_BANK.get(f['kind'])
        rows = raw.by_group.get('bank_' + ssm, []) if ssm else []
        harvested = mv.get(f['id'], {})
        clips, seen = [], set()

        def add(row, label, cat, tag, score):
            sid = int(row['name'].split('_')[1])
            if sid in variants or sid in seen:
                return
            seen.add(sid)
            clips.append(mk('melee', row['name'], label, cat, tag, row, score))
        for name, (moves, voice, _b) in harvested.items():
            row = raw.by_name.get(name.lower())
            if not row or int(row['name'].split('_')[1]) in variants:
                continue
            if voice:
                add(row, 'voice: ' + ', '.join(sorted(moves)[:3]), 'voice', 'voice', 90 if any(m.startswith('taunt') for m in moves) else 70)
            else:
                add(row, 'sound %s: %s' % (int(row['name'].split('_')[1]) % 10000, ','.join(sorted(moves)[:3])), sfx_cat(name, moves), 'moves', 60)
        sid_of = lambda r: int(r['name'].split('_')[1])
        vids = [sid_of(row) for name, (_m, v, _b) in harvested.items() if v for row in [raw.by_name.get(name.lower())] if row]
        lo, hi = (min(vids) - 12, max(vids) + 12) if vids else (0, -1)
        rest = [r for r in rows if r['dur'] <= 2.5 and sid_of(r) not in variants and sid_of(r) not in seen]
        rest.sort(key=sid_of)
        near = [r for r in rest if lo <= sid_of(r) <= hi]      # in among the voices the moves play: probably voices too
        far = [r for r in rest if not lo <= sid_of(r) <= hi]
        for r in near[:CAP['voice'] - 8]:
            add(r, 'voice? bank sound %d' % (sid_of(r) % 10000), 'voice', 'probable', 25)
        step = max(1, len(far) // CAP['other'])
        for r in far[::step][:CAP['other']]:
            add(r, 'bank sound %d' % (sid_of(r) % 10000), 'other', 'bank', 20)
        for disp, g in home_stages(f['id'], [g for g in stage_groups], lambda g: g[6:]):
            for r in stage_clips(stage_groups[g]):
                clips.append(mk('melee', r['name'], '%s: sound %d' % (disp, int(r['name'].split('_')[1]) % 10000), 'stage', 'stage', r, 30, stage=disp))
        res[f['id']] = clips
    return res


BRAWL_ALIAS = {
    'donkey': ['donkeykong', 'donkey'], 'popo': ['popo', 'iceclimber'], 'nana': ['nana', 'iceclimber'], 'gamewatch': ['gamewatch', 'gw'],
    'ganon': ['ganondorf', 'ganon'], 'koopa': ['koopa'], 'poketrainer': ['poketrainer'], 'pokelizardon': ['lizardon', 'pokelizardon'],
    'pokezenigame': ['zenigame', 'pokezenigame'], 'pokefushigisou': ['fushigisou', 'pokefushigisou'], 'captain': ['captain'],
    'pikmin': ['pikmin'], 'szerosuit': ['szerosuit'], 'samus': ['samus'], 'sheik': ['sheik', 'shiek'], 'purin': ['purin'],
}


def merge_hash(pool):
    """Exact repeats (the same PCM under another name) collapse to the better-ranked one; the others are mentioned."""
    by_hash, kept = {}, []
    for c in sorted(pool, key=lambda c: (-c['score'], c['id'])):
        h = c.get('hash')
        if h and (c['cat'], h) in by_hash:
            by_hash[(c['cat'], h)].setdefault('same', []).append(c['id'].split(':', 1)[-1])
            continue
        if h:
            by_hash[(c['cat'], h)] = c
        kept.append(c)
    return kept


def shared_row(raw, name):
    return raw.by_name.get(name.lower())


def collect_brawl(fighters, ctx):
    raw = ctx['raw']['brawl']
    mv = ctx['moves'].get('brawl', {})
    by_tok = {}
    for r in raw.rows:
        nm = r['name']
        m = re.match(r'snd_vc_(select|ouen)_([A-Za-z0-9]+)', nm, re.I)
        if m:
            by_tok.setdefault(m.group(2).lower(), []).append((m.group(1).lower(), r))
            continue
        m = re.match(r'snd_vc_([A-Za-z0-9]+)', nm, re.I)
        if m:
            by_tok.setdefault(m.group(1).lower(), []).append(('vc', r))
    se_tok = {}
    for r in raw.rows:
        if r['group'].startswith('se_'):
            se_tok.setdefault(r['group'][3:], []).append(r)
    stage_groups = {g: rows for g, rows in raw.by_group.items() if g.startswith('stage_')}
    ctx['brawl_tokens_used'] = set()
    res = {}
    for f in fighters:
        toks = [t.lower() for t in BRAWL_ALIAS.get(f['kind'], [f['kind']])]
        ctx['brawl_tokens_used'].update(toks)
        clips, names = [], set()
        for t in toks:
            for kind, r in by_tok.get(t, []):
                nm = r['name']
                tag, score = rank(nm)
                if kind == 'select':
                    tag, score = 'select', 100
                elif kind == 'ouen':
                    tag, score = 'cheer', 70
                clips.append(mk('brawl', nm, pretty(nm, toks), 'voice', tag, r, score))
        harvested = mv.get(f['id'], {})
        for t in toks:
            for r in se_tok.get(t, []):
                nm = r['name']
                moves = harvested.get(nm, [set()])[0]
                if nm.lower() in names or r['dur'] > 4:
                    continue
                names.add(nm.lower())
                clips.append(mk('brawl', nm, pretty(nm, toks), sfx_cat(nm, moves), 'moves' if moves else 'effect', r, 60 if moves else 40))
        for nm, (moves, voice, _b) in harvested.items():     # the shared effects the moves play
            r = raw.by_name.get(nm.lower())
            if voice or not r or nm.lower() in names or r['dur'] > 4:
                continue
            names.add(nm.lower())
            clips.append(mk('brawl', r['name'], pretty(r['name'], toks), sfx_cat(nm, moves), 'moves: ' + ','.join(sorted(moves))[:30], r, 55))
        for disp, g in home_stages(f['id'], list(stage_groups), lambda g: g[6:]):
            for r in stage_clips(stage_groups[g]):
                clips.append(mk('brawl', r['name'], disp + ': ' + re.sub(r'^snd_se_stage_', '', r['name'], flags=re.I), 'stage', 'stage', r, 30, stage=disp))
        clips.extend(common_hits('brawl', ctx))
        res[f['id']] = clips
    return res


def common_hits(game, ctx):
    """The game's common hit sounds, from sysaudio's own extraction of its common bank (shared by every fighter)."""
    spec = {'brawl': ('common', 'snd_se_common_%s'), 'sm4sh': ('snd_se_joucyu', 'snd_se_common_%s'), 'ultimate': ('se_common', 'se_common_%s')}[game]
    out = []
    for kind in ('punch_hit_s', 'punch_hit_m', 'punch_hit_l', 'kick_hit_m', 'kick_hit_l', 'sword_hit_m', 'sword_hit_l', 'Electric_hit_m'):
        base = spec[1] % kind
        d = os.path.join(cache_root(), game, 'sysaudio', spec[0])
        for cand in (base, base.lower()):
            p = os.path.join(d, cand + '.wav')
            if os.path.isfile(p):
                out.append(mk(game, cand, 'hit ' + kind.replace('_hit', '').replace('_', ' ').lower(), 'hit', 'hit', p, 50,
                              hashlib.md5(open(p, 'rb').read()).hexdigest()))
                break
    return out


def collect_group_bank(game, fighters, ctx, token_of, stage_of):
    """Smash 4 and Ultimate: groups of the form <prefix><token>[_cNN][_ouen], one per bank; clips collapse by name."""
    raw = ctx['raw'][game]
    mv = ctx['moves'].get(game, {})
    by_kind = {}
    stage_groups = {}
    for g, rows in raw.by_group.items():
        k, variant, kind = token_of(g)
        if k is not None:
            by_kind.setdefault(k, []).append((variant, kind, rows))
        s = stage_of(g)
        if s:
            stage_groups[g] = (s, rows)
    res = {}
    for f in fighters:
        seen, clips = set(), []
        harvested = mv.get(f['id'], {})
        for variant, kind, rows in sorted(by_kind.get(f['kind'], []), key=lambda t: (t[1], t[0])):
            for r in rows:
                nm = r['name']
                if nm.lower() in seen or r['dur'] > 4.5 and kind == 'se':
                    continue
                seen.add(nm.lower())
                lab = pretty(nm, [f['kind']])
                if re.search(r'_c\d\d', r['group']):
                    lab += ' [' + re.search(r'_c\d\d', r['group']).group(0)[1:] + ']'
                if kind == 'vc':
                    tag, score = rank(nm)
                    if variant.endswith('ouen'):
                        tag, score = 'cheer', 70
                    clips.append(mk(game, nm, lab, 'voice', tag, r, score))
                else:
                    moves = harvested.get(nm, [set()])[0]
                    clips.append(mk(game, nm, lab, sfx_cat(nm, moves), 'moves' if moves else 'effect', r, 60 if moves else 40))
        for nm, (moves, voice, _b) in harvested.items():     # the shared effects the moves play
            r = raw.by_name.get(nm.lower())
            if voice or not r or nm.lower() in seen or r['dur'] > 4.5:
                continue
            seen.add(nm.lower())
            clips.append(mk(game, r['name'], pretty(r['name'], [f['kind']]), sfx_cat(nm, moves), 'moves: ' + ','.join(sorted(moves))[:30], r, 55))
        sg = {g: v for g, v in stage_groups.items()}
        for disp, g in home_stages(f['id'], [v[0] for v in sg.values()], lambda g: g):
            rows = [r for gg, (s, rr) in sg.items() if s == g for r in rr]
            for r in stage_clips(rows):
                clips.append(mk(game, r['name'], disp + ': ' + r['name'], 'stage', 'stage', r, 30, stage=disp))
        if game != 'ultimate' or True:
            clips.extend(common_hits(game, ctx))
        res[f['id']] = clips
    return res


def collect_sm4sh(fighters, ctx):
    def token_of(group):
        m = re.match(r'snd_(vc|se)_([A-Za-z0-9]+?)((?:_common)?(?:_c\d\d)?(?:_ouen)?)$', group)
        if not m:
            return None, '', ''
        return m.group(2).lower(), m.group(3), m.group(1)

    def stage_of(group):
        m = re.match(r'stage_(.+?)(_add)?$', group)
        return m.group(1) if m else None
    return collect_group_bank('sm4sh', fighters, ctx, token_of, stage_of)


def collect_ultimate(fighters, ctx):
    def token_of(group):
        m = re.match(r'(vc|se)_([a-z0-9]+)_c(\d\d)$', group)
        if not m:
            return None, '', ''
        return m.group(2), 'c' + m.group(3), m.group(1)
    return collect_group_bank('ultimate', fighters, ctx, token_of, lambda g: None)


COLLECT = {'ssb64': collect_ssb64, 'melee': collect_melee, 'brawl': collect_brawl, 'sm4sh': collect_sm4sh, 'ultimate': collect_ultimate}


# --- encoding and checks ----------------------------------------------------------------------------------------------

def wav_stats(path):
    """(seconds, peak 0..1, rms 0..1, active seconds) of a 16-bit WAV, from every 4th sample."""
    with wave.open(path, 'rb') as w:
        n, ch, rate = w.getnframes(), w.getnchannels(), w.getframerate()
        data = array.array('h')
        data.frombytes(w.readframes(n))
    if ch == 2:
        data = data[0::2]
    if not len(data):
        return 0.0, 0.0, 0.0, 0.0
    sub = data[::4]
    peak = max(max(sub), -min(sub)) / 32768.0
    rms = (sum(x * x for x in sub) / len(sub)) ** 0.5 / 32768.0
    win = max(1, rate // 100)     # 10 ms windows
    thr = max(0.01 * 32768, 0.02 * peak * 32768)
    act = 0
    for i in range(0, len(data) - win, win):
        if max(data[i:i + win:4]) > thr or -min(data[i:i + win:4]) > thr:
            act += 1
    return len(data) / float(rate), peak, rms, act / 100.0


def encode(ffmpeg, src, dst, peak, maxsec):
    gain = 0.7 / peak if peak > 0.01 else 1.0
    gain = max(0.25, min(gain, 12.0))
    af = 'silenceremove=start_periods=1:start_threshold=-55dB:start_silence=0.02,volume=%.3f,alimiter=limit=0.95' % gain
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    tmp = dst + '.part.mp3'
    r = subprocess.run([ffmpeg, '-hide_banner', '-loglevel', 'error', '-y', '-i', src, '-t', '%.2f' % maxsec, '-ac', '1', '-ar', '32000',
                        '-af', af, '-c:a', 'libmp3lame', '-q:a', '6', tmp], capture_output=True)
    if r.returncode != 0 or not os.path.isfile(tmp):
        if os.path.isfile(tmp):
            os.unlink(tmp)
        return False
    ok = subprocess.run([ffmpeg, '-v', 'error', '-i', tmp, '-f', 'null', '-'], capture_output=True).returncode == 0   # (decodes)
    if not ok:
        os.unlink(tmp)
        return False
    os.replace(tmp, dst)
    return True


def safe_name(s):
    return re.sub(r'[^A-Za-z0-9_.\-]', '_', s)


def build_game(game, ctx, rebuild):
    fighters = roster(game)
    cands = COLLECT[game](fighters, ctx) if game in COLLECT else {}
    jobs, result = [], {}
    for f in fighters:
        clips = []
        if f['name_wav']:
            clips.append({'id': 'name', 'label': "Announcer's name call", 'cat': 'name', 'raw': f['name_wav'], 'tag': 'announcer', 'score': 1000, 'hash': None,
                          'rel': 'audio/%s/name_%s.mp3' % (game, safe_name(f['id']))})
        pool = [c for c in cands.get(f['id'], []) if os.path.isfile(c['raw'])]
        for c in pool:
            c['rel'] = 'audio/%s/%s.mp3' % (game, safe_name(c['id'].split(':', 1)[-1]))
        kept = []
        bycat = {}
        for c in merge_hash(pool):
            bycat.setdefault(c['cat'], []).append(c)
        for cat in CATS:
            lst = sorted(bycat.get(cat, []), key=lambda c: (-c['score'], c['id']))
            if cat == 'stage':     # keep each stage's clips together
                lst = sorted(bycat.get(cat, []), key=lambda c: (c.get('stage', ''), c['id']))
            kept.extend(lst[:CAP.get(cat, 8)])
        clips.extend(kept)
        for c in clips:
            jobs.append((c, os.path.join(ctx['out'], c['rel']), rebuild, STAGE_MAX_SECONDS if c['cat'] == 'stage' else MAX_SECONDS))
        result[f['id']] = {'id': f['id'], 'name': f['name'], 'clips': clips}
    return [result[f['id']] for f in fighters], jobs


def process(job, ffmpeg, cache):
    c, dst, rebuild, maxsec = job
    key = c['raw']
    if key in cache:
        return c, cache[key], None
    try:
        dur, peak, rms, act = wav_stats(c['raw'])
    except Exception as e:      # an unreadable WAV
        return c, None, 'unreadable: %s' % e
    if act < 0.04:
        return c, None, 'silent'
    if rebuild or not os.path.isfile(dst):
        if not encode(ffmpeg, c['raw'], dst, peak, maxsec):
            return c, None, 'ffmpeg failed'
    st = {'dur': round(min(dur, maxsec), 2), 'peak': round(peak, 3), 'rms': round(rms, 3), 'act': round(act, 2)}
    cache[key] = st
    return c, st, None


def run_tool(cmd, log):
    print('+', ' '.join(cmd), flush=True)
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if log:
        open(log, 'a').write(r.stdout or '')
    if r.returncode != 0:
        sys.stderr.write((r.stdout or '')[-2000:])
        raise SystemExit('%s failed (%d)' % (cmd[0], r.returncode))
    return r.stdout


def write_wanted(path, moves):
    """The shared sounds the moves play, for sysaudio --wanted: game, bank, name."""
    seen = set()
    with open(path, 'w') as f:
        for game, fighters in moves.items():
            for fighter, names in fighters.items():
                for name, (_m, voice, bank) in names.items():
                    if (game, bank, name) in seen or voice or game == 'ssb64':
                        continue
                    seen.add((game, bank, name))
                    f.write('%s\t%s\t%s\n' % (game, bank or '-', name))


def cmd_build(args):
    out = out_dir()
    raw = os.path.join(out, 'raw')
    sounds = os.path.join(out, 'sounds.tsv')
    wanted = os.path.join(out, 'wanted.tsv')
    games = [g for g in args.games.split(',') if g in GAME_KEYS]
    bindir = args.bin_dir or os.path.join(REPO, 'build-fe')
    ffmpeg = shutil.which('ffmpeg') or '/opt/homebrew/bin/ffmpeg'
    if not os.path.exists(ffmpeg):
        raise SystemExit('ffmpeg not found (needed for the MP3s)')
    os.makedirs(out, exist_ok=True)
    log = os.path.join(out, 'extract.log')
    if args.extract or not os.path.isfile(sounds):
        tool = os.path.join(bindir, 'sndaudit')
        if not os.path.exists(tool):
            raise SystemExit('%s missing: cmake --build build-fe --target sndaudit' % tool)
        if os.path.isfile(sounds):
            os.unlink(sounds)
        run_tool([tool, '--games', ','.join(games), '--sounds', sounds], log)
    moves = read_moves_sounds(sounds)
    write_wanted(wanted, moves)
    need = [g for g in games if g in ('melee', 'brawl', 'sm4sh', 'ultimate') and (args.extract or not os.path.isfile(os.path.join(raw, g, 'index.tsv')))]
    if need:
        tool = os.path.join(bindir, 'sysaudio')
        if not os.path.exists(tool):
            raise SystemExit('%s missing: cmake --build build-fe --target sysaudio' % tool)
        for g in need:
            shutil.rmtree(os.path.join(raw, g), ignore_errors=True)
        run_tool([tool, '--fighters', raw, '--wanted', wanted, '--games', ','.join(need)], log)
    for g in games:     # the fgm renders and name calls come from a plain sysaudio run
        if not os.path.isdir(os.path.join(cache_root(), g, 'sysaudio', 'names')):
            raise SystemExit('%s: no sysaudio extraction (run build-fe/sysaudio once)' % g)
    # where a Smash 4 / Ultimate clip lives (its bank), for the engine's own extraction of the picks (selpicksx.h)
    srcs = {}
    for g in ('sm4sh', 'ultimate'):
        for r in read_tsv(os.path.join(raw, g, 'index.tsv')) if os.path.isfile(os.path.join(raw, g, 'index.tsv')) else []:
            if r.get('bank', '-') != '-':
                srcs.setdefault((g, r['name'].lower()), (r['name'], r['bank']))
    if srcs:
        atomic_write(os.path.join(out, 'sources.tsv'), ''.join('%s\t%s\t%s\n' % (g, n, b) for (g, _k), (n, b) in sorted(srcs.items())))
    ctx = {'raw': {g: Raw(raw, g) for g in GAME_KEYS if os.path.isfile(os.path.join(raw, g, 'index.tsv'))}, 'out': out, 'moves': moves, 'notes': []}
    manifest_games, all_jobs = [], []
    for g in games:
        fl, jobs = build_game(g, ctx, args.rebuild)
        manifest_games.append({'key': g, 'label': dict(GAMES)[g], 'fighters': fl})
        all_jobs.extend(jobs)
    print('%d clips to check/encode' % len(all_jobs), flush=True)
    dropped, cache = {}, {}
    # (one worker per distinct file: a clip several fighters list is encoded once)
    first = {}
    for j in all_jobs:
        first.setdefault(j[1], j)
    done_stats = {}
    with concurrent.futures.ThreadPoolExecutor(max_workers=max(2, (os.cpu_count() or 4) - 1)) as ex:
        n = 0
        for dst, res in zip(first.keys(), ex.map(lambda j: process(j, ffmpeg, {}), first.values())):
            n += 1
            done_stats[dst] = (res[1], res[2])
            if n % 1000 == 0:
                print('  %d/%d' % (n, len(first)), flush=True)
    for c, dst, _r, _m in all_jobs:
        st, err = done_stats[dst]
        if st is None:
            c['drop'] = err
            dropped[err] = dropped.get(err, 0) + 1
        else:
            c.update(st)
    total = {}
    nclips = set()
    for gm in manifest_games:
        n = 0
        for f in gm['fighters']:
            keep = []
            for c in f['clips']:
                if c.get('drop'):
                    continue
                keep.append({k: c[k] for k in ('id', 'label', 'cat', 'tag', 'rel', 'dur', 'peak', 'rms') if k in c} | ({'same': c['same'][:6]} if c.get('same') else {}) |
                            ({'stage': c['stage']} if c.get('stage') else {}))
                nclips.add(c['rel'])
            f['clips'] = keep
            n += len(keep)
        total[gm['key']] = (len(gm['fighters']), n)
    picks = load_picks(args.picks)
    page = open(os.path.join(HERE, 'page', 'index.html'), encoding='utf-8').read()
    data = json.dumps({'games': manifest_games, 'picks': picks, 'cats': CATS}, separators=(',', ':')).replace('</', '<\\/')
    atomic_write(os.path.join(out, 'index.html'), page.replace('/*MANIFEST*/null', data))
    atomic_write(os.path.join(out, 'manifest.json'), json.dumps({'games': manifest_games}, separators=(',', ':')))
    live = {os.path.join(out, r) for r in nclips}
    for d, _, fs in os.walk(os.path.join(out, 'audio')):     # clips no longer candidates
        for fn in fs:
            if os.path.join(d, fn) not in live:
                os.unlink(os.path.join(d, fn))
    if not args.keep_raw:
        shutil.rmtree(raw, ignore_errors=True)
    for k, (nf, nc) in total.items():
        print('%-9s %3d fighters, %5d clip entries' % (k, nf, nc))
    print('%d distinct audio files' % len(nclips))
    if dropped:
        print('dropped:', dropped)
    if 'melee_variants' in ctx:
        print('melee: %d size-variant ids left out' % ctx['melee_variants'])
    for n in ctx['notes']:
        print('note:', n)
    size = sum(os.path.getsize(os.path.join(d, f)) for d, _, fs in os.walk(out) for f in fs)
    print('%s: %.1f MB' % (out, size / 1048576.0))


# --- the picks file -----------------------------------------------------------------------------------------------

def norm_entry(e):
    """One pick as {id, at, gain, pitch}: version 1 had bare ids (at = 0)."""
    if isinstance(e, str):
        return {'id': e, 'at': 0.0, 'gain': 1.0, 'pitch': 0.0}
    if not isinstance(e, dict) or not isinstance(e.get('id'), str):
        raise ValueError('bad pick %r' % (e,))
    out = {'id': e['id']}
    for k, lo, hi, dflt in (('at', 0.0, AT_MAX, 0.0), ('gain', 0.0, 1.0, 1.0), ('pitch', -24.0, 24.0, 0.0)):
        v = e.get(k, dflt)
        if isinstance(v, bool) or not isinstance(v, (int, float)) or not math.isfinite(v) or v < lo or v > hi:
            raise ValueError('bad %s %r' % (k, v))
        out[k] = round(float(v), 3)
    return out


def load_picks(path):
    """{game: {fighter: [{id, at, gain, pitch}]}} from a version 1 or 2 file."""
    try:
        with open(path, 'rb') as f:
            t = tomllib.load(f)
    except (OSError, tomllib.TOMLDecodeError):
        return {}
    out = {}
    for g in GAME_KEYS:
        tbl = t.get(g)
        if not isinstance(tbl, dict):
            continue
        for k, v in tbl.items():
            try:
                if isinstance(v, list):                       # version 1: fighter = ["id", ...]
                    ents = [norm_entry(x) for x in v]
                elif isinstance(v, dict) and isinstance(v.get('sounds'), list):
                    ents = [norm_entry(x) for x in v['sounds']]
                else:
                    continue
            except ValueError:
                continue
            if ents:
                out.setdefault(g, {})[k] = ents
    return out


def header_of(path):
    """The comment block at the top of the existing file (kept on save)."""
    try:
        lines = []
        with open(path, encoding='utf-8') as f:
            for line in f:
                if line.startswith('#') or not line.strip():
                    lines.append(line)
                else:
                    break
        return ''.join(lines).rstrip('\n') + '\n\n' if lines else ''
    except OSError:
        return ''


def num(x):
    s = ('%.3f' % x).rstrip('0').rstrip('.')
    return s if '.' in s else s + '.0'


def top_keys_of(path):
    """The file's top-level settings (source, victory_start: selpicks.h), kept on save."""
    try:
        with open(path, 'rb') as f:
            t = tomllib.load(f)
    except (OSError, tomllib.TOMLDecodeError):
        return {}
    return {k: t[k] for k in ('source', 'victory_start') if isinstance(t.get(k), str) and re.match(r'^[a-z_]+$', t[k])}


def toml_text(picks, header='', keys=None):
    out = [header] if header else []
    out.append('version = 2\n')
    for k, v in (keys or {}).items():
        out.append('%s = "%s"\n' % (k, v))
    for g in GAME_KEYS:
        tbl = {k: v for k, v in (picks.get(g) or {}).items() if v}
        for k in sorted(tbl):
            out.append('\n[%s.%s]\nsounds = [\n' % (g, k))
            for e in tbl[k]:
                parts = ['id = "%s"' % e['id'], 'at = %s' % num(e['at'])]
                if e['gain'] != 1.0:
                    parts.append('gain = %s' % num(e['gain']))
                if e['pitch'] != 0.0:
                    parts.append('pitch = %s' % num(e['pitch']))
                out.append('  { %s },\n' % ', '.join(parts))
            out.append(']\n')
    return ''.join(out)


def validate_picks(obj):
    if not isinstance(obj, dict):
        raise ValueError('picks must be an object')
    clean = {}
    for g, tbl in obj.items():
        if g not in GAME_KEYS or not isinstance(tbl, dict):
            raise ValueError('unknown game %r' % g)
        clean[g] = {}
        for k, v in tbl.items():
            if not KEY_RE.match(k) or not isinstance(v, list) or len(v) > MAX_PICKS:
                raise ValueError('bad fighter %r' % k)
            ents = []
            for x in v:
                e = norm_entry(x)
                if not ID_RE.match(e['id']) or len(e['id']) > 120:
                    raise ValueError('bad clip id %r' % (e['id'],))
                ents.append(e)
            clean[g][k] = ents
    return clean


# --- the server -------------------------------------------------------------------------------------------------------

def make_handler(root, picks_path):
    class H(http.server.BaseHTTPRequestHandler):
        server_version = 'clippicker'

        def log_message(self, *a):
            pass

        def send_bytes(self, code, data, ctype, extra=None):
            self.send_response(code)
            self.send_header('Content-Type', ctype)
            self.send_header('Content-Length', str(len(data)))
            self.send_header('Cache-Control', 'no-store')
            for k, v in (extra or {}).items():
                self.send_header(k, v)
            self.end_headers()
            if self.command != 'HEAD':
                self.wfile.write(data)

        def do_HEAD(self):
            self.do_GET()

        def do_GET(self):
            p = self.path.split('?', 1)[0]
            if p == '/api/picks':
                return self.send_bytes(200, json.dumps(load_picks(picks_path)).encode(), 'application/json')
            if p == '/':
                p = '/index.html'
            rel = os.path.normpath(p.lstrip('/'))
            full = os.path.join(root, rel)
            if rel.startswith('..') or not os.path.realpath(full).startswith(os.path.realpath(root) + os.sep) or not os.path.isfile(full):
                return self.send_bytes(404, b'not found', 'text/plain')
            ctype = {'.html': 'text/html; charset=utf-8', '.mp3': 'audio/mpeg', '.json': 'application/json'}.get(os.path.splitext(full)[1], 'application/octet-stream')
            data = open(full, 'rb').read()
            rng = self.headers.get('Range')
            m = re.match(r'bytes=(\d*)-(\d*)$', rng or '')
            if m and (m.group(1) or m.group(2)):
                a = int(m.group(1)) if m.group(1) else max(0, len(data) - int(m.group(2)))
                b = int(m.group(2)) if m.group(1) and m.group(2) else len(data) - 1
                b = min(b, len(data) - 1)
                if a > b:
                    return self.send_bytes(416, b'', 'text/plain', {'Content-Range': 'bytes */%d' % len(data)})
                return self.send_bytes(206, data[a:b + 1], ctype, {'Content-Range': 'bytes %d-%d/%d' % (a, b, len(data)), 'Accept-Ranges': 'bytes'})
            self.send_bytes(200, data, ctype, {'Accept-Ranges': 'bytes'})

        def do_POST(self):
            if self.path != '/api/picks':
                return self.send_bytes(404, b'not found', 'text/plain')
            origin = self.headers.get('Origin')
            if origin and not re.match(r'^https?://(127\.0\.0\.1|localhost)(:\d+)?$', origin):
                return self.send_bytes(403, b'bad origin', 'text/plain')
            try:
                n = int(self.headers.get('Content-Length', '0'))
                if n <= 0 or n > 1 << 20:
                    raise ValueError('bad size')
                picks = validate_picks(json.loads(self.rfile.read(n)))
                text = toml_text(picks, header_of(picks_path), top_keys_of(picks_path))
                back = tomllib.loads(text)
                assert back.get('version') == 2
            except (ValueError, json.JSONDecodeError, tomllib.TOMLDecodeError, AssertionError) as e:
                return self.send_bytes(400, str(e).encode(), 'text/plain')
            atomic_write(picks_path, text)
            self.send_bytes(200, json.dumps({'ok': True, 'path': picks_path, 'fighters': sum(len(v) for v in picks.values())}).encode(), 'application/json')

    return H


class Server(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True


def cmd_serve(args):
    root = out_dir()
    if not os.path.isfile(os.path.join(root, 'index.html')):
        raise SystemExit('no page yet: run "clippicker.py build" first')
    srv = Server(('127.0.0.1', args.port), make_handler(root, args.picks))
    print('http://127.0.0.1:%d/   (picks: %s; Ctrl-C stops)' % (args.port, args.picks), flush=True)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    sub = ap.add_subparsers(dest='cmd', required=True)
    b = sub.add_parser('build', help='extract, encode, write the page')
    b.add_argument('--games', default=','.join(GAME_KEYS))
    b.add_argument('--picks', default=PICKS_DEFAULT)
    b.add_argument('--bin-dir', help='where sysaudio and sndaudit are built (default build-fe)')
    b.add_argument('--extract', action='store_true', help='run the engine tools again even if their output exists')
    b.add_argument('--rebuild', action='store_true', help='encode every clip again')
    b.add_argument('--keep-raw', action='store_true', help='keep the extracted WAVs (large)')
    b.set_defaults(fn=cmd_build)
    s = sub.add_parser('serve', help='serve the page; its Save button writes the picks file')
    s.add_argument('--port', type=int, default=8750)
    s.add_argument('--picks', default=PICKS_DEFAULT)
    s.set_defaults(fn=cmd_serve)
    args = ap.parse_args()
    args.fn(args)


if __name__ == '__main__':
    main()
