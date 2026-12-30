#!/usr/bin/env python3
"""The same song in several games, and the music's titles: writes data/music/track_equiv.toml from the stage and music
inventory's records (FRONTEND §3.12 "Picked tracks by day", "Song metadata", §3.16). The engine reads the table at run time, so a
player's machine never needs the inventory: a picked track of a game the player doesn't have plays from a game that has the same
song, and the music display, its credit card, the stage-track popup and smsong pool name every track the matches can play by its
title, not its code.

    python3 tools/inventory/track_equiv.py                    # $SM_CACHE_DIR/inventory/data -> data/music/track_equiv.toml
    python3 tools/inventory/track_equiv.py --report           # also print every match made and every candidate rejected
    python3 tools/inventory/track_equiv.py --check            # exit 1 when the file on disk differs from what would be written

Input: the inventory's records, <data>/<game>.json for melee, brawl, sm4sh and ultimate (tools/inventory/inventory.py writes
them from the user's own files): each track's `id`, `title`, `title_src` and `loop` (its loop start and end in seconds, read
from the file's header), each stage's `tracks`. And data/picks.toml: every track it names (`tracks`, `stage_tracks`) and every
song of the stages it lists (the game's own per-stage music, the inventory's stage `tracks`) gets its title in the table even when
no other game has it; SSB64's too (<data>/ssb64.json), though no later game names its tracks after it, so it is in no song.

Titles. A title the inventory took from a code (Brawl's sound archive symbols, "R03_ELECTRO"; Smash 4's file names where its sound test has no title; Ultimate's
stream names) is not a title: the track takes the title of another game's copy of the same song when one has a real one
("Electroplankton"), else it has none in the table and the engine shows its id. `--report` lists those left as codes.

The rules. Strict: a missed match only drops a pick on a machine without its game; a wrong one plays another song.
  - Titles are compared normalised: accents folded, lower case, "&" as "and", apostrophes dropped, punctuation as spaces,
    "Ver.2" / "Ver. 2" / "Version 2" as "ver 2" (an arrangement's number stays part of the title: "Chill" is not "Chill
    Ver. 2"). A "(...)" or " - ..." part naming a series or source game ("(Super Mario Bros.)", " - Star Fox 64") is dropped;
    a version mark ("(Melee)", "(Brawl)", "(for 3DS / Wii U)": the Smash game the track was taken from) is kept aside.
  - The audio: two tracks whose loops (end minus start) are as long, within 0.1 s, or one twice the other within 0.2 s
    (a file holding the loop twice), are taken to be the same recording; loops of other lengths are different recordings,
    whatever the titles say. A track without a loop (a jingle) has no say.
  - Codes. Smash 4 and Ultimate keep Brawl's track code ("I09") as their id's first part ("I09_GX_ShotgunKiss"), and
    Ultimate keeps Smash 4's whole id in lower case ("i09_gx_shotgunkiss"). A code or id match is the same song when the
    audio agrees, or the titles are equal and the audio has no say. Different loops reject it (codes are reused: Brawl's
    S04 is Snake's "Yell 'Dead Cell'", Smash 4's a Mega Man medley).
  - Melee's tracks have no codes; the later games keep them under W codes, often retitled ("Great Bay" is Ultimate's
    "Overworld Theme - The Legend of Zelda (Melee)"). A W-coded or "(Melee)"-marked track is a Melee track's when the audio
    agrees and the titles share a word (or the Melee id is part of the later id: "w36_zld_greatbay"), or, without loops,
    when it is marked "(Melee)" and the titles are equal. Only one Melee track may take it.
  - Equal titles in two games with no code or audio link are not matched (a new arrangement keeps its name: Brawl's
    "Mute City" is not Melee's).
  - Matches join into songs, one track per game at most: a match that would put two tracks of one game in a song is
    rejected and listed.
"""
import argparse
import json
import os
import re
import sys
import tomllib
import unicodedata

GAMES = ['melee', 'brawl', 'sm4sh', 'ultimate']   # the order the table lists a song's tracks in
REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
MARKS = {'melee': 'melee', 'brawl': 'brawl', 'for 3ds wii u': 'sm4sh', 'for wii u': 'sm4sh'}   # a version mark -> its game
STOP = {'the', 'of', 'a', 'an', 'and', 'theme', 'main', 'ver', 'stage', 'alt', 'in', 'on', 'to', 'from', 'for', 'super', 'smash',
        'bros', 'melee', 'brawl', 'mode', 'type'} | {str(i) for i in range(10)}
LOOP_EQ, LOOP_TWICE = 0.1, 0.2


def fold(s):
    s = unicodedata.normalize('NFKD', s).encode('ascii', 'ignore').decode().lower()
    s = s.replace('&', ' and ').replace("'", '')
    s = re.sub(r'\bver(sion)?\s*\.?\s*(\d+)', r' ver \2', s)
    return ' '.join(w for w in re.split(r'[^a-z0-9]+', s) if w)


def squash(s):
    return fold(s).replace(' ', '')


def parts(title):
    """The title's main text and its qualifiers: "(...)" groups and " - ..." tails."""
    quals = re.findall(r'\(([^()]*)\)', title)
    main = re.sub(r'\([^()]*\)', ' ', title)
    if ' - ' in main:
        head, *tails = main.split(' - ')
        quals += tails
        main = head
    return main, quals


class Track:
    def __init__(self, game, rec, series_names):
        self.game, self.id = game, rec['id']
        self.title = unicodedata.normalize('NFC', (rec.get('title') or '').strip()).replace('\u2019', "'")
        self.series = rec.get('series') or ''
        lp = rec.get('loop')
        self.loop = (lp[1] - lp[0]) if lp and len(lp) == 2 and lp[1] - lp[0] > 1.0 else None
        main, quals = parts(self.title)
        self.mark = None
        kept = []
        for q in quals:
            f = fold(q)
            if f in MARKS:
                self.mark = MARKS[f]
            elif squash(q) and (squash(q) == squash(self.series) or squash(q) in series_names):
                pass   # a series or source game: dropped
            else:
                kept.append(f)
        self.core = ' '.join([fold(main)] + kept).strip()
        self.words = set(self.core.split()) - STOP
        self.code = self.id.split('_')[0].lower()

    def key(self):
        return '%s:%s' % (self.game, self.id)

    def __str__(self):
        return '%s "%s"' % (self.key(), self.title)


TITLED = GAMES + ['ssb64']   # the games whose tracks the table titles (SSB64's in no song)


def code_title(rec):
    """The inventory's title is a code, not a name: Brawl's sound archive symbol, Smash 4's file name where its sound test
    tables have none, Ultimate's stream name ("3dl Smb Theme Part1")."""
    src = rec.get('title_src') or ''
    return src in ('sound archive symbol', 'file name (no title in the sound test tables)', 'stream name')


def load(data):
    """Every game's tracks (by game), and every stage's songs (by (game, stage id))."""
    recs, stages = {}, {}
    for g in TITLED:
        path = os.path.join(data, g + '.json')
        if g == 'ssb64' and not os.path.exists(path):
            recs[g] = []
            continue
        with open(path, encoding='utf-8') as f:
            d = json.load(f)
        recs[g] = [t for t in d['tracks'] if t.get('id') and t.get('title')]
        for s in d.get('stages', []):
            stages[(g, s.get('id'))] = [t if isinstance(t, str) else t.get('id') for t in s.get('tracks', [])]
    series = {squash(t['series']) for g in GAMES for t in recs[g] if t.get('series')}
    tracks = {g: [Track(g, t, series) for t in recs[g]] for g in TITLED}
    for g in TITLED:
        for t, r in zip(tracks[g], recs[g]):
            t.coded = code_title(r)
    return tracks, stages


def same_audio(a, b):
    """True / False by the loops' lengths; None when either has none."""
    if a.loop is None or b.loop is None:
        return None
    return abs(a.loop - b.loop) <= LOOP_EQ or abs(2 * a.loop - b.loop) <= LOOP_TWICE or abs(a.loop - 2 * b.loop) <= LOOP_TWICE


def loops(a, b):
    return 'loops %.2f / %.2f s' % (a.loop, b.loop)


def decide_code(kind, a, b):
    sa = same_audio(a, b)
    if sa is False:
        return False, 'the %s matches, the audio differs (%s)' % (kind, loops(a, b))
    if sa:
        return True, 'the %s and the audio (%s)%s' % (kind, loops(a, b), '' if a.core == b.core else ', retitled')
    if a.core == b.core:
        return True, 'the %s and the title (no loops)' % kind
    return False, 'the %s matches, the titles differ and there are no loops' % kind


def decide_melee(m, t):
    sa = same_audio(m, t)
    if sa is False:
        return False, 'the audio differs (%s)' % loops(m, t)
    if sa:
        if m.core == t.core or (m.words & t.words) or m.id.lower() in t.id.lower().split('_')[-1]:
            return True, 'the audio (%s) and the title' % loops(m, t)
        return False, 'the audio agrees (%s) but the titles share no word' % loops(m, t)
    if t.mark == 'melee' and m.core == t.core:
        return True, 'the title with the (Melee) mark (no loops)'
    return False, 'no loops and no (Melee)-marked equal title'


def candidates(tracks):
    """Every pair worth deciding on: (kind, older game's track, newer game's track), kind "id", "code" or "melee"."""
    out = []
    ult = {t.id.lower(): t for t in tracks['ultimate']}
    for t in tracks['sm4sh']:   # Ultimate keeps Smash 4's id
        u = ult.get(t.id.lower())
        if u:
            out.append(('id', t, u))
    by_code = {}
    for g in ('sm4sh', 'ultimate'):
        for t in tracks[g]:
            by_code.setdefault(t.code, []).append(t)
    for b in tracks['brawl']:   # Smash 4 and Ultimate keep Brawl's code
        for t in by_code.get(b.id.lower(), []):
            out.append(('code', b, t))
    later = [t for g in ('brawl', 'sm4sh', 'ultimate') for t in tracks[g] if t.code.startswith('w') or t.mark == 'melee']
    for m in tracks['melee']:
        for t in later:
            if same_audio(m, t) or (t.mark == 'melee' and m.core == t.core):
                out.append(('melee', m, t))
    return out


def build(tracks):
    cands = candidates(tracks)
    order = {'id': 0, 'code': 1, 'melee': 2}
    cands.sort(key=lambda c: (order[c[0]], c[1].key(), c[2].key()))
    accepted, made, rejected = [], [], []
    for kind, a, b in cands:
        ok, why = decide_melee(a, b) if kind == 'melee' else decide_code(kind, a, b)
        (accepted if ok else rejected).append((kind, a, b, why))
    # a later track only one Melee track may take
    takers = {}
    for kind, a, b, why in accepted:
        if kind == 'melee':
            takers.setdefault(b.key(), []).append(a)
    keep = []
    for kind, a, b, why in accepted:
        if kind == 'melee' and len(takers[b.key()]) > 1:
            rejected.append((kind, a, b, 'more than one Melee track would take it (%s)' % ', '.join(x.id for x in takers[b.key()])))
        else:
            keep.append((kind, a, b, why))
    parent, members = {}, {}

    def find(k):
        while parent.get(k, k) != k:
            k = parent[k]
        return k

    for kind, a, b, why in keep:
        ra, rb = find(a.key()), find(b.key())
        if ra != rb:
            ma, mb = members.get(ra, {a.game: a}), members.get(rb, {b.game: b})
            clash = set(ma) & set(mb)
            if clash:
                rejected.append((kind, a, b, 'it would put two %s tracks in one song (%s)' % (
                    '/'.join(sorted(clash)), ', '.join(x.id for g in sorted(clash) for x in (ma[g], mb[g])))))
                continue
            parent[rb] = ra
            members[ra] = {**ma, **mb}
            members.pop(rb, None)
        made.append((kind, a, b, why))
    songs = [m for m in members.values() if len(m) > 1]
    songs.sort(key=lambda m: [m[g].key() if g in m else '~' for g in GAMES])
    return songs, made, rejected


def picks_tracks(path, stages=None):
    """Every track data/picks.toml names (`tracks`, `stage_tracks`), then the songs of the stages it lists (the inventory's
    stage `tracks`: the game's own music there), as (game, id)."""
    if not os.path.exists(path):
        return []
    with open(path, 'rb') as f:
        p = tomllib.load(f)
    out = []
    for g in TITLED:
        src = p.get(g, {})
        out += [(g, t) for t in src.get('tracks', [])]
        out += [(g, r) for refs in src.get('stage_tracks', {}).values() for r in refs if ':' not in r]
        out += [(g, r.split(':', 1)[1]) for refs in src.get('stage_tracks', {}).values() for r in refs if r.startswith(g + ':')]
        for sid in src.get('stages', []):
            out += [(g, t) for t in (stages or {}).get((g, sid), [])]
    return out


def q(s):
    return '"' + s.replace('\\', '\\\\').replace('"', '\\"') + '"'


def title39(s):
    """The title as the engine keeps it (SONG_TEXT: 39 bytes, cut on a code point boundary)."""
    b = s.encode('utf-8')
    if len(b) <= 39:
        return s
    return b[:39].decode('utf-8', 'ignore').rstrip()


BASES = {}   # (game, code stem) -> the titled track of that stem (song_title's variants), filled by render


def song_title(t, m):
    """A track's title for the table: its own, or (its own a code) the newest other copy's real one, else its base song's (a
    lettered variant of a titled track of its game: "sf12b_sf2_guile_2_pinch" is "sf12a_sf2_guile_2"'s hurry-up version,
    titled as Ultimate titles its sf04b, "Ken Stage Type B"); "" none."""
    if not t.coded:
        return t.title
    for g in reversed(GAMES):
        o = m.get(g) if m else None
        if o and o is not t and not o.coded:
            return o.title
    c = t.id.split('_')[0]
    if len(c) > 2 and c[-1].isalpha() and c[-2].isdigit():
        b = BASES.get((t.game, c[:-1].lower()))
        if b:
            return b.title
    return ''


def render(songs, tracks, picks, coded=None):
    """The table's text; `coded` gets the (game, id) of every picked or stage track left without a title (its id shows)."""
    index = {(g, t.id): t for g in TITLED for t in tracks[g]}
    BASES.clear()
    for g in TITLED:
        for t in sorted(tracks[g], key=lambda t: t.id):
            c = t.id.split('_')[0].lower()
            stem = c[:-1] if len(c) > 2 and c[-1] == 'a' and c[-2].isdigit() else c
            if not t.coded and (c == stem or (g, stem) not in BASES):
                BASES.setdefault((g, stem), t)
    song_of = {(t.game, t.id): m for m in songs for t in m.values()}
    lines = [
        '# The same song in several games, and the titles of the tracks the matches play (FRONTEND §3.12 "Picked tracks by day",',
        '# "Song metadata"): written by tools/inventory/track_equiv.py from the stage and music inventory\'s records (its rules are',
        '# there); edit the tool, not this file. [[song]]: its tracks, "<game>:<id>" (the ids data/picks.toml uses), and each one\'s',
        '# title ("" none: the engine shows the id). A song with one track only gives that track its title (a picked track, a',
        '# stage\'s own song).',
        '',
        'version = 1',
    ]
    for m in songs:
        ts = [m[g] for g in GAMES if g in m]
        lines += ['', '[[song]]', 'tracks = [%s]' % ', '.join(q(t.key()) for t in ts),
                  'titles = [%s]' % ', '.join(q(title39(song_title(t, m))) for t in ts)]
    done = set()
    for g, i in picks:
        t = index.get((g, i))
        if not t or (g, i) in done:
            continue
        done.add((g, i))
        title = song_title(t, song_of.get((g, i)))
        if not title and coded is not None:
            coded.append((g, i, t.title))
        if (g, i) in song_of or not title:
            continue
        lines += ['', '[[song]]', 'tracks = [%s]' % q(t.key()), 'titles = [%s]' % q(title39(title))]
    return '\n'.join(lines) + '\n'


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--data', default=os.path.expandvars('$SM_CACHE_DIR/inventory/data'), help="the inventory's records")
    ap.add_argument('--picks', default=os.path.join(REPO, 'data', 'picks.toml'))
    ap.add_argument('--out', default=os.path.join(REPO, 'data', 'music', 'track_equiv.toml'))
    ap.add_argument('--report', action='store_true', help='print the matches and the rejected candidates')
    ap.add_argument('--check', action='store_true', help="don't write; exit 1 when the file differs")
    a = ap.parse_args()
    tracks, stages = load(a.data)
    songs, made, rejected = build(tracks)
    coded = []
    text = render(songs, tracks, picks_tracks(a.picks, stages), coded)
    if a.report:
        for kind, x, y, why in made:
            print('match   %-6s %-60s %-60s %s' % (kind, x, y, why))
        for kind, x, y, why in rejected:
            print('reject  %-6s %-60s %-60s %s' % (kind, x, y, why))
        for g, i, t in coded:
            print('code    %s:%s (the inventory has only "%s": no source names it)' % (g, i, t))
    print('%d picked or stage tracks keep their code (no source has a name; --report lists them)' % len(coded), file=sys.stderr)
    print('%d songs in more than one game (%d matches, %d rejected)' % (len(songs), len(made), len(rejected)), file=sys.stderr)
    if a.check:
        old = open(a.out, encoding='utf-8').read() if os.path.exists(a.out) else ''
        if old != text:
            print('%s is out of date' % a.out, file=sys.stderr)
            return 1
        return 0
    os.makedirs(os.path.dirname(a.out), exist_ok=True)
    with open(a.out, 'w', encoding='utf-8') as f:
        f.write(text)
    print('wrote %s' % a.out, file=sys.stderr)
    return 0


if __name__ == '__main__':
    sys.exit(main())
