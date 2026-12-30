"""The music page's half of the music tool (tools/music/README.md "Music"; FRONTEND §3.12 "Music (2026-12-23)").

A match's music, every normal theme alike: a coin between the stage's game music (its picked tracks, data/picks.toml stage_tracks,
by the game's odds in data/music/game_songs.toml, else the game's own pick) and, by day, one of the stage's game's picked tracks
(data/picks.toml [<game>].tracks), at night one song of the night playlist, each as likely. Nothing on that side: the game music. A weird theme's set stage plays the theme's own `music` instead, listed apart (read only:
theme.toml's).

The page edits the playlist (playlist.toml beside songs.toml in the content folder: add, remove and reorder any library song) and
shows, per stage on offer, its game tracks with their chance by day and at night. The engine is the truth: the numbers are `smsong
pool`'s (party_music_pool, the function a match draws with). `chances` below is the rule written out once more (the page's tests
check it against smsong's numbers).

songs.toml's `stages`, `weight`, `day` and `night` (the per-stage pool of 2026-12-22) are read and ignored by the engine; the songs
page keeps them as written and no longer edits them. game_songs.toml's `weight`, `day`, `night` and "*" keys likewise.
"""
import json
import os
import re
import subprocess
import tomllib

PLAYLIST_MAX = 32     # THEME_MAX_PLAYLIST
ID_RE = r'[A-Za-z0-9_\-]{1,47}'
PLAYLIST_HEADER = """# The night playlist (FRONTEND §3.12 "Music (2026-12-23)"): at night a match plays one of these songs half the time (each as
# likely), the stage's own game music the other half; by day the game's picked tracks take this half (data/picks.toml). Library song ids (songs.toml), in order.
# Written by tools/music/musictool.py's music page (/pool.html); hand edits are kept as values, comments are not."""


def chances(game_shares, nplay, night, npicks=0):
    """Each candidate's chance in millionths (party_music_pool): the game's tracks (their shares in thousandths; all 0 equal; a
    stage without picked tracks has one, the game's own pick), then the playlist's nplay songs at night or the game's npicks
    picked tracks by day."""
    ws = list(game_shares) if any(game_shares) else [1] * len(game_shares)
    total = sum(ws)
    np_ = nplay if night else npicks
    game = 500000 if np_ else 1000000
    return [game * w // total for w in ws] + ([500000 // np_] * np_ if np_ else [])


def num(x):
    t = ('%.3f' % float(x)).rstrip('0').rstrip('.')
    return t or '0'


class MusicPool:
    """Mixed into musictool.Content (self.root, self.picks, self.smsong, self.load_lib)."""
    game_songs = None   # data/music/game_songs.toml (musictool's --game-songs)

    def game_songs_path(self):
        return self.game_songs or os.path.join(self.h.REPO, 'data', 'music', 'game_songs.toml')

    # the night playlist (playlist.toml)
    def playlist_path(self):
        return os.path.join(self.root, 'playlist.toml')

    def load_playlist(self):
        p = self.playlist_path()
        if not os.path.exists(p):
            return []
        with open(p, 'rb') as f:
            return [x for x in tomllib.load(f).get('night', []) if isinstance(x, str)]

    def save_playlist(self, ids):
        """Write playlist.toml only if the engine parses it (smsong parse --playlist): a temporary file next to it, then os.replace."""
        lines = [PLAYLIST_HEADER, 'version = 1', 'night = [']
        lines += ['  %s,' % self.h.q(i) for i in ids]
        lines.append(']')
        text = '\n'.join(lines) + '\n'
        path = self.playlist_path()
        os.makedirs(self.root, exist_ok=True)
        tmp = path + '.check'
        self.h.atomic_write(tmp, text)
        try:
            if self.smsong:
                r = subprocess.run([self.smsong, 'parse', '--playlist', tmp], capture_output=True, text=True, timeout=60)
                try:
                    res = json.loads(r.stdout.strip().splitlines()[-1])
                except (ValueError, IndexError):
                    res = {'ok': False, 'error': r.stderr.strip() or 'smsong parse failed'}
                if not res.get('ok'):
                    raise self.h.ApiError('the engine would refuse this playlist.toml: %s' % res.get('error', '?'))
            else:
                tomllib.loads(text)
            os.replace(tmp, path)
        finally:
            if os.path.exists(tmp):
                os.unlink(tmp)

    def put_playlist(self, body):
        """The whole playlist, in order (the page adds, removes and reorders by sending it): library songs, once each."""
        ids = body.get('night')
        if not isinstance(ids, list) or not all(isinstance(i, str) and re.fullmatch(ID_RE, i) for i in ids):
            raise self.h.ApiError('night is a list of song ids')
        if len(set(ids)) != len(ids):
            raise self.h.ApiError('a song is in the playlist once')
        if len(ids) > PLAYLIST_MAX:
            raise self.h.ApiError('the playlist holds %d songs at most' % PLAYLIST_MAX)
        lib = self.load_lib()['song']
        missing = [i for i in ids if i not in lib]
        if missing:
            raise self.h.ApiError('not in the library: %s' % ', '.join(missing), 404)
        self.save_playlist(ids)
        return {'ok': True, 'night': ids}

    def drop_from_playlist(self, sid):
        """A song leaving the library leaves the playlist too."""
        ids = self.load_playlist()
        if sid in ids:
            self.save_playlist([i for i in ids if i != sid])

    def pool(self):
        """smsong pool's view (the playlist as the room carries it, every stage's candidates and chances), the playlist as written
        and the library to add from; the weird themes' set stages apart."""
        if not self.smsong:
            raise self.h.ApiError('the music page needs the engine helper: cmake --build build-fe --target smsong', 503)
        # (every normal theme draws alike; the Default is the room's theme here)
        cmd = [self.smsong, 'pool', '--content', self.root, '--picks', self.picks, '--game-songs', self.game_songs_path(), '--theme', 'Default']
        env = dict(os.environ, SDL_AUDIO_DRIVER='dummy')
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=300, env=env)
        if r.returncode:
            raise self.h.ApiError('smsong pool failed: %s' % (r.stderr.strip().splitlines() or ['?'])[-1], 500)
        d = json.loads(r.stdout)
        lib = self.load_lib()['song']
        d['library'] = [{'id': sid, 'title': s.get('title', ''), 'artist': s.get('artist', ''),
                         'present': os.path.isfile(os.path.join(self.root, s.get('file', '')))} for sid, s in sorted(lib.items())]
        d['night'] = self.load_playlist()   # (as written: an id the library lacks shows, flagged)
        d['weird'] = self.weird_stages(lib)
        d['game_songs'] = self.game_songs_path()
        d['playlist_file'] = self.playlist_path()
        return d

    def weird_stages(self, lib):
        """The listed themes with a set stage and its own music (theme.toml `stage`, `stage_alt`, `music`: MLG, Downward Spiral DMCA,
        WEEB TRASH): each one's stages and songs, as written (one is drawn per match, evenly; party_weird_track)."""
        out = []
        for folder in self.listed_themes():
            try:
                with open(os.path.join(self.theme_path(folder), 'theme.toml'), 'rb') as f:
                    d = tomllib.load(f)
            except (OSError, tomllib.TOMLDecodeError):
                continue
            if not d.get('stage') or not d.get('music'):
                continue
            meta = {s.get('file'): s for s in d.get('song', [])}
            songs = []
            for ref in d['music']:
                if ref == 'menu':
                    songs.append({'ref': 'menu', 'title': "the menus' own song, going on", 'artist': ''})
                    continue
                m = dict(lib.get(ref[5:], {})) if ref.startswith('song:') else {}
                m.update({k: v for k, v in meta.get(ref, {}).items() if v})
                songs.append({'ref': ref, 'title': m.get('title', ''), 'artist': m.get('artist', '')})
            out.append({'folder': folder, 'name': d.get('name', folder), 'night_only': bool(d.get('night_only')),
                        'stages': [d['stage']] + list(d.get('stage_alt', [])), 'songs': songs})
        return out
