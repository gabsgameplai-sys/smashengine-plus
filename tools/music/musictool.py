#!/usr/bin/env python3
"""The music tool's local server (tools/music/README.md; FRONTEND §3.12 "Song metadata").

Serves the page (tools/music/page/) and reads and writes the user content folder: the song library (songs.toml
and songs/), the night playlist (playlist.toml), the themes' theme.toml files, and game-track overrides. Python standard library only; bound to
127.0.0.1. It never plays anything: the page previews a song in the browser when you click play.

    python3 tools/music/musictool.py [--content DIR] [--port 8737] [--picks FILE] [--inventory DIR]
                                     [--smsong PATH] [--game-songs FILE] [--open [--themes | --pool]]

The content folder defaults to where the app reads themes from (theme.h theme_user_dir): the settings file's
`themes_dir`, else $SM_THEMES_DIR, else <import cache root>/themes ($SM_CACHE_DIR, else
<repo>/cache; %LOCALAPPDATA%/smashengine/cache on Windows).

Writes are atomic (a temporary file in the same folder, then os.replace). Imported audio is measured by the
engine's own code (smsong gain --store: the theme player's loudness normalisation, its gain kept in the import
cache by content hash). A file the engine decodes (WAV, Ogg Vorbis, MP3, no video) is copied as is; anything else
ffmpeg reads (a video, Opus, AAC, FLAC, ...) has its first audio stream converted to a stereo MP3 (libmp3lame VBR
quality 2) when ffmpeg and ffprobe are on PATH (--ffmpeg DIR names their folder).
"""
import argparse
import http.server
import json
import os
import re
import shutil
import socketserver
import subprocess
import sys
import tempfile
import tomllib
import unicodedata
import urllib.parse

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import themeedit  # noqa: E402  (the theme editor's half: tools/music/themeedit.py)
import musicpool  # noqa: E402  (the music page's half, the night playlist: tools/music/musicpool.py)

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SHELL_TXT = os.path.join(REPO, 'data', 'menu_music.txt')   # the high-level UI's own songs (app/audio.c menu_music, shellsong.h)
SHELL_DIR = os.path.join(REPO, 'data', 'menu_music')       # their files (gitignored), each one's art beside it as .jpg
PAGE = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'page')
SAMPLES = os.path.join(REPO, 'data', 'themes')   # the shipped themes: listed after the folder's, as the app and the
SAMPLE = 'sample:'                               # skin studio do, keyed "sample:<folder>" and edited in place
SAMPLES_NIGHT = os.path.join(REPO, 'data_night', 'themes')   # the night pack's (the night-only themes: FRONTEND "The night pack")
GAMES = ['ssb64', 'melee', 'brawl', 'sm4sh', 'ultimate']
GAME_LABELS = {'ssb64': 'SSB64', 'melee': 'Melee', 'brawl': 'Brawl', 'sm4sh': 'Smash 4', 'ultimate': 'Ultimate'}
AUDIO_EXT = ('.wav', '.ogg', '.opus', '.mp3')
IMAGE_EXT = ('.png', '.jpg', '.jpeg')
MAX_UPLOAD = 1 << 30   # (a music video can be large; the body is read into memory)
# What the engine decodes as is (au_clip.h): the container's extension and its audio codecs
NATIVE = {'.wav': ('pcm_s16le', 'pcm_s24le', 'pcm_s32le', 'pcm_f32le', 'pcm_u8'), '.ogg': ('vorbis',), '.opus': ('opus',), '.mp3': ('mp3',)}
FFMPEG = {'ffmpeg': shutil.which('ffmpeg'), 'ffprobe': shutil.which('ffprobe')}
SIPS = shutil.which('sips')   # macOS: decodes HEIC where ffmpeg can't
MAGICK = shutil.which('magick')   # ImageMagick, the last resort (its delegates: HEIC, AVIF, ...)
ART_MAX = 1024                # a converted image's longest side (the popup shows 256)
# the engine's limits (theme.h / fsession.h)
MAX_THEME_SONGS, MAX_LIB, MAX_STAGES, STR_MAX = 32, 256, 8, 63


# --- where things are --------------------------------------------------------------------------------------

def settings_path():
    if sys.platform == 'darwin':
        return os.path.expanduser('~/Library/Application Support/smashengine/frontend/settings.ini')
    if os.name == 'nt':
        return os.path.join(os.environ.get('APPDATA', '.'), 'smashengine', 'frontend', 'settings.ini')
    base = os.environ.get('XDG_DATA_HOME') or os.path.expanduser('~/.local/share')
    return os.path.join(base, 'smashengine', 'frontend', 'settings.ini')


def cache_root():
    env = os.environ.get('SM_CACHE_DIR')
    if env:
        return env
    if os.name == 'nt':
        return os.path.join(os.environ.get('LOCALAPPDATA', '.'), 'smashengine', 'cache')
    return os.path.join(REPO, 'cache')


def default_content():
    """The app's theme_user_dir: the setting, else $SM_THEMES_DIR, else <cache>/themes."""
    try:
        with open(settings_path(), encoding='utf-8') as f:
            for line in f:
                if line.startswith('themes_dir='):
                    v = line[len('themes_dir='):].strip()
                    if v:
                        return v
    except OSError:
        pass
    env = os.environ.get('SM_THEMES_DIR')
    if env:
        return env
    return os.path.join(cache_root(), 'themes')


def find_smsong():
    for b in ('build-fe', 'build'):
        p = os.path.join(REPO, b, 'smsong' + ('.exe' if os.name == 'nt' else ''))
        if os.path.isfile(p):
            return p
    return None


# --- small helpers -----------------------------------------------------------------------------------------

def image_size(path):
    """(width, height) of an image file (ffprobe, else sips), None when neither reads it."""
    if FFMPEG['ffprobe']:
        r = subprocess.run([FFMPEG['ffprobe'], '-v', 'error', '-select_streams', 'v:0', '-show_entries', 'stream=width,height',
                            '-of', 'csv=p=0:s=x', path], capture_output=True, text=True, timeout=60)
        m = re.match(r'(\d+)x(\d+)', r.stdout.strip())
        if m:
            return int(m.group(1)), int(m.group(2))
    if SIPS:
        r = subprocess.run([SIPS, '-g', 'pixelWidth', '-g', 'pixelHeight', path], capture_output=True, text=True, timeout=60)
        w, h = re.search(r'pixelWidth: (\d+)', r.stdout), re.search(r'pixelHeight: (\d+)', r.stdout)
        if w and h:
            return int(w.group(1)), int(h.group(1))
    return None


def atomic_write(path, data):
    d = os.path.dirname(path)
    os.makedirs(d, exist_ok=True)
    fd, tmp = tempfile.mkstemp(prefix='.' + os.path.basename(path) + '.', dir=d)
    try:
        with os.fdopen(fd, 'wb') as f:
            f.write(data if isinstance(data, bytes) else data.encode('utf-8'))
            f.flush()
            os.fsync(f.fileno())
        os.chmod(tmp, 0o644)   # (mkstemp makes it 0600)
        os.replace(tmp, path)
    except BaseException:
        try:
            os.unlink(tmp)
        except OSError:
            pass
        raise


def cut_utf8(s, n=STR_MAX):
    """One line, at most n UTF-8 bytes, cut on a character boundary."""
    s = ' '.join(str(s or '').split())
    b = s.encode('utf-8')[:n]
    return b.decode('utf-8', 'ignore')


def q(s):
    """A TOML string the engine's reader takes (its escapes are \\" and \\\\ only)."""
    return '"' + str(s).replace('\\', '\\\\').replace('"', '\\"') + '"'


def qnum(x):
    """A start in seconds as the engine's reader takes it: a plain number, at most 3 decimals."""
    t = ('%.3f' % float(x)).rstrip('0').rstrip('.')
    return t or '0'


def start_value(v, what='start'):
    """A start (or an end) from the page: seconds (a number, or "m:ss.s"), or None to clear it (empty, 0)."""
    if v is None or v == '':
        return None
    if isinstance(v, str):
        parts = v.strip().split(':')
        try:
            secs = 0.0
            for p in parts:
                secs = secs * 60 + float(p)
        except ValueError:
            raise ApiError('a%s %s is seconds or m:ss (e.g. 83.5 or 1:23.5)' % ('n' if what[0] in 'aeiou' else '', what))
    else:
        secs = float(v)
    if not 0 <= secs < 86400:
        raise ApiError('a%s %s is between 0 and 24 hours' % ('n' if what[0] in 'aeiou' else '', what))
    return secs or None


def set_times(s, body):
    """A song's start and end from a PATCH body (either may be left out; empty clears it), into s. The end must come
    after the start (the engine's parser checks it too); against the file's length it is smsong parse's check."""
    for k in ('start', 'end'):
        if k in body:
            v = start_value(body[k], k)
            if v is None:
                s.pop(k, None)
            else:
                s[k] = v
    if s.get('end') and s['end'] <= (s.get('start') or 0):
        raise ApiError('the end (%s) must come after the start (%s)' % (clock(s['end']), clock(s.get('start') or 0)))


def clock(t):
    """Seconds as m:ss.sss (the notes; the page shows the same)."""
    m = int(t // 60)
    return '%d:%06.3f' % (m, t - m * 60)


def qlist(items):
    return '[' + ', '.join(q(x) for x in items) + ']'


def slug(s, taken):
    t = unicodedata.normalize('NFKD', s).encode('ascii', 'ignore').decode().lower()
    t = re.sub(r'[^a-z0-9]+', '_', t).strip('_')[:40] or 'song'
    base, k = t, 2
    while t in taken:
        t = '%s_%d' % (base[:36], k)
        k += 1
    return t


def norm(s):
    return re.sub(r'[^a-z0-9]', '', s.lower())


def safe_rel(rel):
    """A relative path inside a folder: no absolute paths, no '..', no ':' (the engine refuses them)."""
    rel = rel.replace('\\', '/')
    if not rel or rel.startswith('/') or '..' in rel or ':' in rel:
        raise ValueError('a path inside the content folder: %r' % rel)
    return rel


class ApiError(Exception):
    def __init__(self, msg, code=400):
        super().__init__(msg)
        self.code = code


# --- the content folder ------------------------------------------------------------------------------------

class Content(themeedit.ThemeEditor, musicpool.MusicPool):
    def __init__(self, root, picks, inventory, smsong):
        self.root = os.path.abspath(root)
        self.picks = picks
        self.inventory = inventory
        self.smsong = smsong

    # songs.toml
    def lib_path(self):
        return os.path.join(self.root, 'songs.toml')

    def load_lib(self):
        p = self.lib_path()
        if not os.path.exists(p):
            return {'song': {}, 'track': {}}
        with open(p, 'rb') as f:
            d = tomllib.load(f)
        return {'song': dict(d.get('song', {})), 'track': dict(d.get('track', {}))}

    def save_lib(self, lib):
        out = ['# smashengine song library (FRONTEND §3.12 "Song metadata"). Written by tools/music/musictool.py;',
               '# hand edits are kept as values, comments are not.', 'version = 1', '']
        for sid in sorted(lib['song']):
            s = lib['song'][sid]
            out.append('[song.%s]' % sid)
            out.append('file = %s' % q(s['file']))
            for k in ('title', 'artist', 'art'):
                if s.get(k):
                    out.append('%s = %s' % (k, q(s[k])))
            if s.get('stages'):
                out.append('stages = %s' % qlist(s['stages'][:MAX_STAGES]))
            for k in ('start', 'end'):
                if s.get(k):
                    out.append('%s = %s' % (k, qnum(s[k])))
            for k in ('url', 'credit'):   # (the now-playing card's source link and credit line, FRONTEND §3.21: kept, not edited here)
                if s.get(k):
                    out.append('%s = %s' % (k, q(s[k])))
            if s.get('weight') is not None:   # the 2026-12-22 pool's keys: read and ignored by the engine, kept as written
                out.append('weight = %s' % musicpool.num(s['weight']))
            for k in ('day', 'night'):
                if k in s and not s[k]:
                    out.append('%s = false' % k)
            out.append('')
        for key in sorted(lib['track']):
            t = lib['track'][key]
            if not any(t.get(k) for k in ('title', 'artist', 'art', 'url', 'credit')):
                continue
            out.append('[track.%s]' % q(key))
            for k in ('title', 'artist', 'art', 'url', 'credit'):
                if t.get(k):
                    out.append('%s = %s' % (k, q(t[k])))
            out.append('')
        self.commit_lib('\n'.join(out) + '\n')

    def commit_lib(self, text):
        """Write songs.toml only if the engine parses it (smsong parse --lib: its keys, and each end within its file):
        a temporary file next to it, then os.replace. Without smsong, Python's TOML reader stands in."""
        path = self.lib_path()
        os.makedirs(self.root, exist_ok=True)
        fd, tmp = tempfile.mkstemp(prefix='.songs.toml.', dir=self.root)
        try:
            with os.fdopen(fd, 'wb') as f:
                f.write(text.encode('utf-8'))
                f.flush()
                os.fsync(f.fileno())
            if self.smsong:
                try:
                    r = subprocess.run([self.smsong, 'parse', '--lib', tmp], capture_output=True, text=True, timeout=60)
                    res = json.loads(r.stdout.strip().splitlines()[-1])
                except (ValueError, IndexError, OSError, subprocess.TimeoutExpired) as e:
                    res = {'ok': False, 'error': 'smsong parse failed: %s' % e}
                if not res.get('ok'):
                    raise ApiError('the engine would refuse this songs.toml: %s' % res.get('error', '?'))
            else:
                tomllib.loads(text)
            os.chmod(tmp, 0o644)
            os.replace(tmp, path)
        finally:
            if os.path.exists(tmp):
                os.unlink(tmp)

    # themes: the content folder's, then the samples (data/themes) as "sample:<folder>". Every theme's "song:" refs
    # are this folder's library (theme.h: the app gives the samples the user's library too).
    @staticmethod
    def scan_themes(base):
        if not os.path.isdir(base):
            return []
        return sorted(d for d in os.listdir(base) if not d.startswith('.') and os.path.isfile(os.path.join(base, d, 'theme.toml')))

    def theme_dirs(self):
        """Every theme the API edits (the content folder's and the shipped ones)."""
        return self.scan_themes(self.root) + [SAMPLE + d for d in self.scan_samples()]

    def scan_samples(self):
        """The shipped themes' folders: data/themes' and the night pack's (data_night/themes)."""
        return sorted(set(self.scan_themes(SAMPLES)) | set(self.scan_themes(SAMPLES_NIGHT)))

    def listed_themes(self):
        """The themes the pages list (2026-12-22, the player: only those of the shipped list): the shipped ones (data/themes), and a
        content-folder theme only where its folder is a shipped theme's. hidden_themes() names the others (never deleted here)."""
        shipped = self.scan_samples()
        return [d for d in self.scan_themes(self.root) if d in shipped] + [SAMPLE + d for d in shipped]

    def hidden_themes(self):
        shipped = set(self.scan_samples())
        return [d for d in self.scan_themes(self.root) if d not in shipped]

    def theme_path(self, folder):
        """A theme key's folder on disk."""
        if folder.startswith(SAMPLE):
            name = folder[len(SAMPLE):]
            base = SAMPLES_NIGHT if not os.path.isdir(os.path.join(SAMPLES, name)) and os.path.isdir(os.path.join(SAMPLES_NIGHT, name)) else SAMPLES
        else:
            name, base = folder, self.root
        if not re.fullmatch(r'[^/\\:]+', name) or name.startswith('.'):
            raise ApiError('bad theme folder %s' % folder)
        return os.path.join(base, name)

    def theme_text(self, folder):
        with open(os.path.join(self.theme_path(folder), 'theme.toml'), encoding='utf-8') as f:
            return f.read()

    def theme(self, folder):
        text = self.theme_text(folder)
        try:
            d = tomllib.loads(text)
        except tomllib.TOMLDecodeError as e:
            return {'folder': folder, 'error': str(e)}
        # (`songs`, a featured stage's `tracks` and a [[song]] block's `stages` no longer mean anything to the engine: not shown)
        t = {'folder': folder, 'sample': folder.startswith(SAMPLE), 'name': d.get('name', folder), 'menu_music': d.get('menu_music'),
             'featured': [{'stage': f.get('stage')} for f in d.get('featured', [])],
             'song': [dict(s) for s in d.get('song', [])], 'background': d.get('background')}
        return self.theme_detail(t, d, text)   # (the theme editor's view: themeedit.py)

    def write_theme(self, folder, top=None, songs=None):
        """Edit theme.toml in place: top-level keys (value None removes the key) and the [[song]] blocks (replaced as a whole
        when `songs` is given). The keys the engine reads and ignores since 2026-12-22 (`songs`, a featured stage's `tracks`; a
        stage's music is the song library's under every theme) go on the way."""
        path = os.path.join(self.theme_path(folder), 'theme.toml')
        top = dict(top or {}, victory=None, songs=None)   # (the retired victory pool: dropped when found, the engine rejects the key)
        lines = self.theme_text(folder).split('\n')
        h = next((i for i, l in enumerate(lines) if l.strip().startswith('[')), len(lines))
        head, rest = lines[:h], lines[h:]
        for key, val in top.items():
            pat = re.compile(r'^\s*%s\s*=' % re.escape(key))
            at = next((i for i, l in enumerate(head) if pat.match(l)), None)
            if val is None:
                if at is not None:
                    del head[at]
                continue
            line = '%s = %s' % (key, qlist(val) if isinstance(val, list) else q(val))
            if at is not None:
                head[at] = line
            else:
                end = len(head)
                while end > 0 and not head[end - 1].strip():
                    end -= 1
                head.insert(end, line)
        # the sections after the top: [[song]] ones dropped (rewritten below), the rest as they were
        sections, cur = [], None
        for l in rest:
            if l.strip().startswith('['):
                cur = [l]
                sections.append(cur)
            elif cur is not None:
                cur.append(l)
        kept = []
        for sec in sections:
            name = sec[0].strip().split('#')[0].strip()
            if songs is not None and name == '[[song]]':
                continue
            if name == '[[featured]]':
                sec = [l for l in sec if not re.match(r'^\s*tracks\s*=', l)]
            kept.append(sec)
        if songs is None:
            body = [l for sec in kept for l in sec]
        else:
            body = [l for sec in kept for l in sec]
            while body and not body[-1].strip():
                body.pop()
            for s in songs:
                if not s.get('file'):
                    continue
                body += ['', '[[song]]', 'file = %s' % q(s['file'])]
                for k in ('title', 'artist', 'art'):
                    if s.get(k):
                        body.append('%s = %s' % (k, q(s[k])))
                for k in ('start', 'end'):
                    if s.get(k):
                        body.append('%s = %s' % (k, qnum(s[k])))
        while head and not head[-1].strip():
            head.pop()
        text = '\n'.join(head + ([''] if body and body[0].strip() else []) + body).rstrip('\n') + '\n'
        self.commit_theme(path, text)   # (only when the engine's parser takes it: themeedit.py)

    # stages and game tracks
    def stages(self):
        out, seen = [], set()
        picked = self.picked()
        tsv = os.path.join(self.inventory, '_engine.tsv') if self.inventory else None
        if tsv and os.path.isfile(tsv):
            with open(tsv, encoding='utf-8') as f:
                for line in f:
                    p = line.rstrip('\n').split('\t')
                    if len(p) < 5 or p[0] not in GAMES:
                        continue
                    key = '%s:%s' % (p[0], norm(p[3]))
                    if key in seen:
                        continue
                    seen.add(key)
                    sid = p[2]
                    mine = {norm(x) for x in picked.get(p[0], set())}
                    out.append({'key': key, 'game': p[0], 'label': p[3].title(), 'id': sid, 'playable': p[4] == 'ok',
                                'picked': bool(mine & {norm(sid), norm(sid.split('_')[0]), norm(p[3])})})
        for g, ids in picked.items():   # picks the inventory's list lacks: by their ids
            for sid in sorted(ids):
                key = '%s:%s' % (g, norm(sid))
                if g in GAMES and not any(s['game'] == g and (norm(s['id']) == norm(sid) or s['key'] == key) for s in out):
                    out.append({'key': key, 'game': g, 'label': sid, 'id': sid, 'playable': None, 'picked': True})
        return out

    def load_picks(self):
        if not self.picks or not os.path.isfile(self.picks):
            return {}
        with open(self.picks, 'rb') as f:
            try:
                return tomllib.load(f)
            except tomllib.TOMLDecodeError:
                return {}

    def picked(self):
        d = self.load_picks()
        return {g: {s.lower() for s in d[g].get('stages', [])} for g in GAMES if isinstance(d.get(g), dict)}

    def inv_tracks(self, game):
        p = os.path.join(self.inventory, game + '.json') if self.inventory else None
        if not p or not os.path.isfile(p):
            return {}
        try:
            with open(p, encoding='utf-8') as f:
                return {t['id']: t for t in json.load(f).get('tracks', []) if 'id' in t}
        except (OSError, ValueError):
            return {}

    def game_tracks(self, lib):
        d, out = self.load_picks(), []
        for g in ('melee', 'brawl', 'sm4sh', 'ultimate'):   # the games whose audio plays a picked track (party.c own_tracks)
            st = d.get(g, {}).get('stage_tracks', {}) if isinstance(d.get(g), dict) else {}
            if not st:
                continue
            inv = self.inv_tracks(g)
            seen = []
            for stage, refs in st.items():
                for r in refs:
                    if ':' in r:
                        if r.split(':', 1)[0] != g:
                            continue
                        r = r.split(':', 1)[1]
                    if r not in seen:
                        seen.append(r)
            for tid in seen:
                key = '%s:%s' % (g, tid)
                it = inv.get(tid, {})
                ov = lib['track'].get(key, {})
                clip = it.get('clip')
                out.append({'key': key, 'game': g, 'id': tid, 'inv_title': it.get('title', ''),
                            'title': ov.get('title', ''), 'artist': ov.get('artist', ''), 'art': ov.get('art', ''),
                            'clip': ('/inv/' + clip) if clip and os.path.isfile(os.path.join(os.path.dirname(self.inventory), clip)) else ''})
        return out

    # A theme's menu music as one editable entry, wherever its title and artist live: the theme's own file (its [[song]] block,
    # kind "own"), a library song ("song:<id>", kind "song"), a game's track ("game:<game>:<id>", the library's [track] titles,
    # kind "track"), or the shell's own music (kind "shell", nothing to name). None without menu music.
    def menu_entry(self, t, lib, own):
        ref = t.get('menu_music')
        if not ref:
            return None
        if ref == 'shell':
            return {'kind': 'shell', 'key': ref, 'title': '', 'artist': '', 'art': '', 'clip': '', 'hint': "the high-level UI's own songs",
                    'songs': self.shell_songs()}
        if ref.startswith('song:'):
            sid = ref[5:]
            s = lib['song'].get(sid, {})
            f = s.get('file', '')
            return {'kind': 'song', 'key': sid, 'title': s.get('title', ''), 'artist': s.get('artist', ''), 'art': s.get('art', ''),
                    'clip': f if f and os.path.isfile(os.path.join(self.root, f)) else '', 'hint': sid, 'missing': sid not in lib['song']}
        if ref.startswith('game:'):
            key = ref[5:]
            g, _, tid = key.partition(':')
            it = self.inv_tracks(g).get(tid, {}) if g in GAMES else {}
            ov = lib['track'].get(key, {})
            clip = it.get('clip')
            return {'kind': 'track', 'key': key, 'title': ov.get('title', ''), 'artist': ov.get('artist', ''), 'art': ov.get('art', ''),
                    'inv': True, 'clip': ('/inv/' + clip) if clip and os.path.isfile(os.path.join(os.path.dirname(self.inventory), clip)) else '',
                    'hint': it.get('title', '') or tid, 'game': g}
        o = next((o for o in own if o['file'] == ref), None)   # the theme's own file
        return {'kind': 'own', 'key': ref, 'title': o['title'] if o else '', 'artist': o['artist'] if o else '',
                'art': o['art'] if o else '', 'clip': ref, 'hint': os.path.basename(ref), 'video': o is None}

    # The high-level UI's songs: data/menu_music.txt's groups ("<weight> <file> ...") and their "info <file> | title | artist | url |
    # licence" lines. A theme with menu_music = "shell" (the Default theme) plays them through its selects too.
    def shell_songs(self):
        try:
            lines = open(SHELL_TXT, encoding='utf-8').read().splitlines()
        except OSError:
            return []
        files, info = [], {}
        for ln in lines:
            w = ln.split()
            if not w or w[0].startswith('#'):
                continue
            if w[0] == 'info':
                f = [x.strip() for x in ln.split(None, 1)[1].split('|')] + [''] * 5
                info[f[0]] = f
            elif re.fullmatch(r'\d+(\.\d+)?', w[0]):
                files += [x for x in w[1:] if x not in files]
        out = []
        for fn in files:
            f = info.get(fn, [fn, '', '', '', ''])
            art = os.path.splitext(fn)[0] + '.jpg'
            out.append({'file': fn, 'title': f[1], 'artist': f[2], 'url': f[3], 'licence': f[4],
                        'present': os.path.isfile(os.path.join(SHELL_DIR, fn)),
                        'art': art if os.path.isfile(os.path.join(SHELL_DIR, art)) else ''})
        return out

    def patch_shell(self, body):
        """A high-level UI song's title and artist: its info line in data/menu_music.txt, rewritten in place (added below the
        last info line when it has none); comments and the groups are kept."""
        fn = body.get('file', '')
        if fn not in [x['file'] for x in self.shell_songs()]:
            raise ApiError('no high-level UI song %s' % fn, 404)
        clean = lambda v: cut_utf8(str(v)).replace('|', '/').replace('\n', ' ').strip()
        lines = open(SHELL_TXT, encoding='utf-8').read().splitlines()
        at, last = -1, -1
        for i, ln in enumerate(lines):
            w = ln.split()
            if w and w[0] == 'info':
                last = i
                if ln.split(None, 1)[1].split('|')[0].strip() == fn:
                    at = i
        f = ([x.strip() for x in lines[at].split(None, 1)[1].split('|')] + [''] * 5)[:5] if at >= 0 else [fn, '', '', '', '']
        if 'title' in body:
            f[1] = clean(body['title'])
        if 'artist' in body:
            f[2] = clean(body['artist'])
        new = 'info ' + f[0] + ' |' + ''.join(' %s |' % x if x else ' |' for x in f[1:4]) + (' ' + f[4] if f[4] else '')   # (the file's own spacing)
        if at >= 0:
            lines[at] = new
        else:
            lines.insert(last + 1 if last >= 0 else len(lines), new)
        with open(SHELL_TXT, 'w', encoding='utf-8') as out:
            out.write('\n'.join(lines) + '\n')
        return {'ok': True}

    @staticmethod
    def own_songs(t):
        """A theme's own files that are songs (its menu music, its [[song]] blocks), with their metadata."""
        own, meta = [], {s.get('file'): s for s in t.get('song', [])}
        for f in ([t['menu_music']] if t.get('menu_music') else []) + [s.get('file') for s in t['song']]:
            if not f or f.startswith('song:') or f in [o['file'] for o in own] or not f.lower().endswith(AUDIO_EXT):
                continue
            m = meta.get(f, {})
            own.append({'file': f, 'title': m.get('title', ''), 'artist': m.get('artist', ''), 'art': m.get('art', ''),
                        'start': m.get('start', 0), 'end': m.get('end', 0), 'menu': t.get('menu_music') == f})
        return own

    # the whole picture, for the page
    def state(self):
        errors = []
        try:
            lib = self.load_lib()
        except (OSError, tomllib.TOMLDecodeError) as e:
            errors.append('songs.toml: %s' % e)
            lib = {'song': {}, 'track': {}}
        themes = []
        for folder in self.listed_themes():
            try:
                t = self.theme(folder)
            except OSError as e:
                t = {'folder': folder, 'error': str(e)}
            if 'error' in t:
                errors.append('%s/theme.toml: %s' % (folder, t['error']))
            themes.append(t)
        songs = []
        try:
            night = self.load_playlist()
        except (OSError, tomllib.TOMLDecodeError) as e:
            errors.append('playlist.toml: %s' % e)
            night = []
        for sid, s in sorted(lib['song'].items()):
            ref = 'song:' + sid
            songs.append({'id': sid, 'file': s.get('file', ''), 'title': s.get('title', ''), 'artist': s.get('artist', ''),
                          'art': s.get('art', ''), 'night': sid in night, 'start': s.get('start', 0), 'end': s.get('end', 0),
                          'present': os.path.isfile(os.path.join(self.root, s.get('file', ''))),
                          'themes': {t['folder']: {'menu': t.get('menu_music') == ref} for t in themes if 'error' not in t}})
        for t in themes:
            if 'error' in t:
                continue
            t['own'] = self.own_songs(t)
            t['menu'] = self.menu_entry(t, lib, t['own'])
        return {'content': self.root, 'exists': os.path.isdir(self.root), 'songs': songs, 'themes': themes, 'hidden_themes': self.hidden_themes(),
                'stages': self.stages(), 'tracks': self.game_tracks(lib), 'errors': errors, 'smsong': bool(self.smsong), 'ffmpeg': bool(FFMPEG['ffmpeg'] and FFMPEG['ffprobe']),
                'limits': dict(themeedit.LIM, songs=MAX_THEME_SONGS, stages=MAX_STAGES),
                'presets': themeedit.presets(), 'labels': themeedit.labels(), 'sound_categories': themeedit.SOUND_CATEGORIES,
                'games': GAMES, 'max_upload_mb': MAX_UPLOAD >> 20}

    # --- edits --------------------------------------------------------------------------------------------

    def measure(self, path):
        """The engine's loudness measure (smsong gain --store); None without smsong."""
        if not self.smsong:
            return None
        r = subprocess.run([self.smsong, 'gain', '--store', path], capture_output=True, text=True, timeout=300,
                           env=dict(os.environ, SDL_AUDIO_DRIVER='dummy'))
        try:
            return json.loads(r.stdout.strip().splitlines()[-1])
        except (ValueError, IndexError):
            return {'error': (r.stderr or 'smsong failed').strip()}

    def thumbnail(self, src, streams, fmt, clip=None):
        """A PNG of the upload's picture, None without one: its embedded cover (an MP3's, M4A's or FLAC's attached
        picture), else a representative frame of its video (ffmpeg's thumbnail filter over the frames from a fifth of
        the way in, so not a fade-in's black). save_art then crops it 1:1 like any art. With a clip (start, end) the
        frame comes from inside it."""
        pics = [s for s in streams if s.get('codec_type') == 'video']
        cover = [s for s in pics if (s.get('disposition') or {}).get('attached_pic')]
        pick = cover[0] if cover else pics[0] if pics else None
        if not pick:
            return None
        cmd = [FFMPEG['ffmpeg'], '-nostdin', '-v', 'error', '-y']
        vf = []
        if not cover:
            try:
                dur = float(pick.get('duration') or fmt.get('duration') or 0)
            except ValueError:
                dur = 0
            if clip:
                lo, hi = clip[0], clip[1] if clip[1] is not None else max(dur, clip[0])
                cmd += ['-ss', '%.2f' % (lo + (hi - lo) * 0.2)]
            elif dur > 1:
                cmd += ['-ss', '%.2f' % (dur * 0.2)]
            vf = ['-vf', 'thumbnail=90']
        out = src + '.thumb.png'
        cmd += ['-i', src, '-map', '0:%d' % int(pick.get('index', 0)), '-frames:v', '1'] + vf + ['-c:v', 'png', '-f', 'image2', out]
        try:
            r = subprocess.run(cmd, capture_output=True, text=True, timeout=300)
            if r.returncode != 0 or not os.path.isfile(out) or not os.path.getsize(out):
                return None
            with open(out, 'rb') as f:
                return f.read()
        finally:
            if os.path.exists(out):
                os.unlink(out)

    def convert_audio(self, name, data, clip=None):
        """(data, ext, thumb): the upload as is when the engine decodes it, else its first audio stream as an MP3
        (ffmpeg); thumb is its picture as a PNG (thumbnail()), None without one or without ffmpeg. A clip (start, end
        or None; themeedit.clip_range) is cut out of it, always re-encoded (a WAV stays a 16-bit WAV, anything else
        becomes an MP3), the cut frame-accurate; the thumb comes from inside the clip."""
        ext = os.path.splitext(name)[1].lower()
        if clip and not (FFMPEG['ffmpeg'] and FFMPEG['ffprobe']):
            raise ApiError('install ffmpeg to clip %s' % name)
        if not (FFMPEG['ffmpeg'] and FFMPEG['ffprobe']):
            if ext in AUDIO_EXT:
                return data, ext, None
            raise ApiError('a song is a .wav, .ogg, .opus or .mp3 file (the engine decodes those); install ffmpeg to convert others')
        fd, src = tempfile.mkstemp(prefix='.convert-', suffix=ext or '.bin', dir=self.root)
        oext = '.wav' if clip and ext == '.wav' else '.mp3'
        dst = src + oext
        try:
            with os.fdopen(fd, 'wb') as f:
                f.write(data)
            r = subprocess.run([FFMPEG['ffprobe'], '-v', 'error', '-show_streams', '-show_format', '-of', 'json', src],
                               capture_output=True, text=True, timeout=120)
            info = json.loads(r.stdout or '{}') if r.returncode == 0 else {}
            streams = info.get('streams', [])
            audio = [s for s in streams if s.get('codec_type') == 'audio']
            if not audio:
                raise ApiError('%s: no audio stream ffmpeg can read' % name)
            thumb = self.thumbnail(src, streams, info.get('format') or {}, clip)
            # a picture attached to an MP3 (its cover) isn't a video
            video = [s for s in streams if s.get('codec_type') == 'video' and not (s.get('disposition') or {}).get('attached_pic')]
            if not clip and ext in NATIVE and not video and len(audio) == 1 and audio[0].get('codec_name') in NATIVE[ext]:
                return data, ext, thumb
            pre, post = themeedit.clip_args(clip)
            codec = ['-c:a', 'pcm_s16le'] if oext == '.wav' else ['-c:a', 'libmp3lame', '-q:a', '2']
            r = subprocess.run([FFMPEG['ffmpeg'], '-nostdin', '-v', 'error', '-y'] + pre + ['-i', src] + post +
                               ['-map', '0:a:0', '-vn', '-sn', '-dn', '-ac', '2'] + codec + [dst],
                               capture_output=True, text=True, timeout=600)
            if r.returncode != 0 or not os.path.isfile(dst):
                raise ApiError('%s: ffmpeg could not convert it: %s' % (name, (r.stderr or '').strip()[-300:]))
            with open(dst, 'rb') as f:
                return f.read(), oext, thumb
        finally:
            for t in (src, dst):
                if os.path.exists(t):
                    os.unlink(t)

    def add_song_audio(self, sid, name, data, clip=None):
        data, ext, thumb = self.convert_audio(name, data, clip)
        lib = self.load_lib()
        if len(lib['song']) >= MAX_LIB and sid not in lib['song']:
            raise ApiError('the library holds %d songs at most' % MAX_LIB)
        if not sid:
            sid = slug(os.path.splitext(name)[0], set(lib['song']))
        elif not re.fullmatch(r'[A-Za-z0-9_-]{1,40}', sid):
            raise ApiError('a song id is letters, digits, _ and - (40 at most)')
        rel = 'songs/%s%s' % (sid, ext)
        dst = os.path.join(self.root, rel)
        atomic_write(dst, data)
        m = self.measure(dst)
        if m and m.get('error'):
            os.unlink(dst)
            raise ApiError('%s: %s' % (name, m['error']))
        s = lib['song'].get(sid, {})
        old = s.get('file')
        if old and old != rel and os.path.isfile(os.path.join(self.root, old)) and old.startswith('songs/'):
            os.unlink(os.path.join(self.root, old))
        s['file'] = rel
        s.setdefault('title', cut_utf8(os.path.splitext(os.path.basename(name))[0].replace('_', ' ')))
        # its art from the upload's picture (a video's frame, an audio file's cover), unless it has art already
        if thumb and not (s.get('art') and os.path.isfile(os.path.join(self.root, s['art']))):
            try:
                s['art'] = self.save_art('songs/%s' % sid, 'cover.png', thumb)
            except ApiError:
                pass   # (a picture the converters can't read: no art, as before)
        lib['song'][sid] = s
        self.save_lib(lib)
        out = {'id': sid, 'file': rel, 'loudness': m, 'art': s.get('art', '')}
        if clip:
            out['notes'] = ['clipped to %s' % self.clip_note(clip, dst)]
        return out

    def convert_image(self, name, data):
        """(data, ext): album art, centre-cropped to a square of at most ART_MAX px. A square PNG or JPEG (by its bytes,
        whatever its name) within ART_MAX is kept as is; a JPEG stays a JPEG, anything else becomes a PNG. ffmpeg reads
        WebP, GIF, BMP, TIFF, AVIF, ... (an animation's or a video's first frame, an audio file's embedded cover); sips
        on macOS (HEIC) and then ImageMagick are the fallbacks."""
        png, jpg = data[:8] == b'\x89PNG\r\n\x1a\n', data[:3] == b'\xff\xd8\xff'
        if not (FFMPEG['ffmpeg'] or SIPS or MAGICK):
            if png or jpg:
                return data, '.png' if png else '.jpg'   # (nothing to crop with)
            raise ApiError('album art is a PNG or JPEG image; install ffmpeg to convert others')
        ext = os.path.splitext(name)[1].lower()
        out_ext = '.jpg' if jpg else '.png'
        fd, src = tempfile.mkstemp(prefix='.convert-', suffix=ext or '.bin', dir=self.root)
        dst = src + '.out' + out_ext
        try:
            with os.fdopen(fd, 'wb') as f:
                f.write(data)
            if png or jpg:
                wh = image_size(src)
                if wh and wh[0] == wh[1] and wh[0] <= ART_MAX:
                    return data, out_ext
            ok = False
            if FFMPEG['ffmpeg']:
                vf = "crop='min(iw,ih)':'min(iw,ih)',scale='min(%d,iw)':-2" % ART_MAX
                enc = ['-c:v', 'mjpeg', '-q:v', '2', '-pix_fmt', 'yuvj444p'] if jpg else ['-c:v', 'png']
                r = subprocess.run([FFMPEG['ffmpeg'], '-nostdin', '-v', 'error', '-y', '-i', src, '-map', '0:v:0', '-frames:v', '1',
                                    '-vf', vf] + enc + ['-f', 'image2', dst], capture_output=True, text=True, timeout=120)
                ok = r.returncode == 0 and os.path.isfile(dst) and os.path.getsize(dst) > 0
            if not ok and SIPS:
                wh = image_size(src)
                if wh:
                    m = min(wh)
                    r = subprocess.run([SIPS, '-s', 'format', 'jpeg' if jpg else 'png', '-c', str(m), str(m), '-Z', str(ART_MAX), src,
                                        '--out', dst], capture_output=True, text=True, timeout=120)
                    ok = r.returncode == 0 and os.path.isfile(dst) and os.path.getsize(dst) > 0
            if not ok and MAGICK:
                r = subprocess.run([MAGICK, src + '[0]', '-gravity', 'center', '-crop', '1:1', '+repage', '-resize', '%dx%d>' % (ART_MAX, ART_MAX),
                                    ('jpg:' if jpg else 'png:') + dst], capture_output=True, text=True, timeout=120)
                ok = r.returncode == 0 and os.path.isfile(dst) and os.path.getsize(dst) > 0
            if not ok:
                raise ApiError('%s: not an image ffmpeg, sips or ImageMagick can read' % name)
            with open(dst, 'rb') as f:
                return f.read(), out_ext
        finally:
            for t in (src, dst):
                if os.path.exists(t):
                    os.unlink(t)

    def save_art(self, rel_base, name, data, base=None):
        """The converted art at <base>/<rel_base>.<ext> (base: the content folder); its path relative to base."""
        base = base or self.root
        data, ext = self.convert_image(name, data)
        rel = safe_rel(rel_base + ext)
        for e in IMAGE_EXT:   # one art file per song
            other = os.path.join(base, rel_base + e)
            if e != ext and os.path.isfile(other):
                os.unlink(other)
        atomic_write(os.path.join(base, rel), data)
        return rel

    def song_art(self, sid, name, data):
        lib = self.load_lib()
        if sid not in lib['song']:
            raise ApiError('no song %s' % sid, 404)
        lib['song'][sid]['art'] = self.save_art('songs/%s' % sid, name, data)
        self.save_lib(lib)
        return {'id': sid, 'art': lib['song'][sid]['art']}

    def patch_song(self, sid, body):
        lib = self.load_lib()
        if sid not in lib['song']:
            raise ApiError('no song %s' % sid, 404)
        s = lib['song'][sid]
        for k in ('title', 'artist'):
            if k in body:
                s[k] = cut_utf8(body[k])
        if body.get('art') == '':
            s.pop('art', None)
        set_times(s, body)   # (`stages` is no longer edited: where a song plays is the night playlist, the music page's)
        lib['song'][sid] = s
        self.save_lib(lib)
        ref = 'song:' + sid
        for folder, want in (body.get('themes') or {}).items():
            if folder not in self.theme_dirs():
                raise ApiError('no theme %s' % folder, 404)
            t = self.theme(folder)
            if 'error' in t:
                raise ApiError('%s/theme.toml: %s' % (folder, t['error']))
            top = {}
            if 'menu' in want:   # (a theme's `songs` offer is gone since 2026-12-22: a match's songs are the night playlist's)
                if want['menu']:
                    top['menu_music'] = ref
                elif t.get('menu_music') == ref:
                    top['menu_music'] = None
            if top:
                self.write_theme(folder, top=top)
        return {'ok': True}

    def delete_song(self, sid):
        lib = self.load_lib()
        s = lib['song'].pop(sid, None)
        if s is None:
            raise ApiError('no song %s' % sid, 404)
        ref = 'song:' + sid
        for folder in self.theme_dirs():
            t = self.theme(folder)
            if 'error' in t:
                continue
            top = {}
            if t.get('menu_music') == ref:
                top['menu_music'] = None
            used = any(x.get('file') == ref for x in t['song'])
            if top or used:
                self.write_theme(folder, top=top, songs=[x for x in t['song'] if x.get('file') != ref] if used else None)
        self.drop_from_playlist(sid)
        self.save_lib(lib)
        for k in ('file', 'art'):   # the library's own copies
            rel = s.get(k, '')
            if rel.startswith('songs/') and os.path.isfile(os.path.join(self.root, rel)):
                os.unlink(os.path.join(self.root, rel))
        return {'ok': True}

    def patch_own(self, folder, body, art=None):
        """A theme's own file's metadata: its [[song]] block."""
        if folder not in self.theme_dirs():
            raise ApiError('no theme %s' % folder, 404)
        t = self.theme(folder)
        if 'error' in t:
            raise ApiError(t['error'])
        f = safe_rel(body.get('file', ''))
        songs = [dict(s) for s in t['song']]
        s = next((x for x in songs if x.get('file') == f), None)
        if s is None:
            if len(songs) >= MAX_THEME_SONGS:
                raise ApiError('%s: %d [[song]] blocks at most' % (folder, MAX_THEME_SONGS))
            s = {'file': f}
            songs.append(s)
        for k in ('title', 'artist'):
            if k in body:
                s[k] = cut_utf8(body[k])
        s.pop('stages', None)   # (a block's `stages` is ignored since 2026-12-22: where a song plays is songs.toml's)
        set_times(s, body)
        if art:
            name, data = art
            stem = re.sub(r'[^A-Za-z0-9_-]+', '_', os.path.splitext(os.path.basename(f))[0])
            s['art'] = self.save_art('art/%s' % stem, name, data, base=self.theme_path(folder))
        elif body.get('art') == '':
            s.pop('art', None)
        self.write_theme(folder, songs=songs)
        return {'ok': True, 'song': s}

    def patch_track(self, key, body, art=None):
        if not re.fullmatch(r'(%s):[^\s"\\:]{1,47}' % '|'.join(GAMES), key):
            raise ApiError('a track is <game>:<id>')
        lib = self.load_lib()
        t = lib['track'].get(key, {})
        for k in ('title', 'artist'):
            if k in body:
                t[k] = cut_utf8(body[k])
        if art:
            t['art'] = self.save_art('art/%s' % re.sub(r'[^A-Za-z0-9_-]+', '_', key), *art)
        elif body.get('art') == '':
            t.pop('art', None)
        lib['track'][key] = t
        self.save_lib(lib)
        return {'ok': True, 'track': t}

    def new_theme(self, body):
        return self.create_theme(body)   # (themeedit.py: empty, or a copy with `from`)


# --- the server ----------------------------------------------------------------------------------------------

MIME = {'.html': 'text/html; charset=utf-8', '.js': 'text/javascript; charset=utf-8', '.css': 'text/css; charset=utf-8',
        '.wav': 'audio/wav', '.ogg': 'audio/ogg', '.mp3': 'audio/mpeg', '.png': 'image/png', '.jpg': 'image/jpeg',
        '.jpeg': 'image/jpeg', '.webp': 'image/webp', '.opus': 'audio/ogg', '.json': 'application/json',
        '.mp4': 'video/mp4', '.m4v': 'video/mp4', '.mov': 'video/quicktime', '.webm': 'video/webm', '.mkv': 'video/x-matroska'}


def make_handler(content):
    class H(http.server.BaseHTTPRequestHandler):
        server_version = 'smashengine-music/1'

        def log_message(self, fmt, *args):
            sys.stderr.write('music: %s\n' % (fmt % args))

        def send(self, code, body, ctype='application/json'):
            b = body if isinstance(body, bytes) else json.dumps(body, ensure_ascii=False).encode('utf-8')
            self.send_response(code)
            self.send_header('Content-Type', ctype)
            self.send_header('Content-Length', str(len(b)))
            self.send_header('Cache-Control', 'no-store')
            self.send_header('Accept-Ranges', 'bytes')
            self.end_headers()
            self.wfile.write(b)

        def file(self, base, rel):
            try:
                rel = safe_rel(urllib.parse.unquote(rel))
            except ValueError:
                return self.send(400, {'error': 'bad path'})
            p = os.path.realpath(os.path.join(base, rel))
            if not p.startswith(os.path.realpath(base) + os.sep) or not os.path.isfile(p):
                return self.send(404, {'error': 'not found'})
            ext = os.path.splitext(p)[1].lower()
            ctype = MIME.get(ext, 'application/octet-stream')
            size = os.path.getsize(p)
            # a byte range (the page's <video> seeks with them: the clip dialog's in and out points)
            m = re.fullmatch(r'bytes=(\d*)-(\d*)', (self.headers.get('Range') or '').strip())
            if m and (m.group(1) or m.group(2)) and size:
                if m.group(1):
                    a, b = int(m.group(1)), min(int(m.group(2)) if m.group(2) else size - 1, size - 1)
                else:
                    a, b = max(0, size - int(m.group(2))), size - 1
                if a > b or a >= size:
                    self.send_response(416)
                    self.send_header('Content-Range', 'bytes */%d' % size)
                    self.send_header('Content-Length', '0')
                    self.end_headers()
                    return
                with open(p, 'rb') as f:
                    f.seek(a)
                    chunk = f.read(b - a + 1)
                self.send_response(206)
                self.send_header('Content-Type', ctype)
                self.send_header('Content-Range', 'bytes %d-%d/%d' % (a, b, size))
                self.send_header('Content-Length', str(len(chunk)))
                self.send_header('Accept-Ranges', 'bytes')
                self.send_header('Cache-Control', 'no-store')
                self.end_headers()
                self.wfile.write(chunk)
                return
            with open(p, 'rb') as f:
                self.send(200, f.read(), ctype)

        def body(self):
            n = int(self.headers.get('Content-Length') or 0)
            if n > MAX_UPLOAD:
                raise ApiError('too large (%d MB at most)' % (MAX_UPLOAD >> 20), 413)
            return self.rfile.read(n) if n else b''

        def json_body(self):
            b = self.body()
            try:
                return json.loads(b.decode('utf-8')) if b else {}
            except ValueError:
                raise ApiError('expected JSON')

        def same_origin(self):
            # only the page itself may write (a browser tab on another site can't post here)
            o = self.headers.get('Origin')
            return not o or urllib.parse.urlparse(o).hostname in ('127.0.0.1', 'localhost')

        def route(self, method):
            u = urllib.parse.urlparse(self.path)
            qs = urllib.parse.parse_qs(u.query)
            parts = [urllib.parse.unquote(x) for x in u.path.strip('/').split('/') if x]
            try:
                if method != 'GET' and not self.same_origin():
                    raise ApiError('cross-origin write refused', 403)
                if method == 'GET':
                    if not parts:
                        return self.file(PAGE, 'index.html')
                    if parts[0] == 'api' and parts[1:] == ['state']:
                        return self.send(200, content.state())
                    if parts == ['api', 'pool']:   # the music pool page (musicpool.py)
                        return self.send(200, content.pool())
                    if parts == ['pool']:
                        return self.file(PAGE, 'pool.html')
                    if parts[0] == 'media' and len(parts) > 2 and parts[1].startswith(SAMPLE):   # a sample theme's files
                        return self.file(content.theme_path(parts[1]), '/'.join(parts[2:]))
                    if parts[0] == 'media':
                        return self.file(content.root, '/'.join(parts[1:]))
                    if parts[0] == 'thumb' and len(parts) > 2:   # a theme video's (or image's) first frame
                        return self.send(200, content.thumb(parts[1], '/'.join(parts[2:])), 'image/jpeg')
                    if parts[0] == 'shellmedia' and len(parts) == 2:   # the high-level UI's songs and their art
                        return self.file(SHELL_DIR, parts[1])
                    if parts[0] == 'inv' and content.inventory:
                        return self.file(os.path.dirname(content.inventory), '/'.join(parts[1:]))
                    if len(parts) == 1:
                        return self.file(PAGE, parts[0])
                    raise ApiError('not found', 404)
                name = (qs.get('name') or [''])[0]
                # an import's in and out points (?start=&end=, seconds or m:ss.s): cut out of it by ffmpeg
                clip = themeedit.clip_range((qs.get('start') or [''])[0], (qs.get('end') or [''])[0], sys.modules[__name__])
                if parts[:2] == ['api', 'songs']:
                    sid = parts[2] if len(parts) > 2 else ''
                    if method == 'POST' and (len(parts) == 2 or parts[3:] == ['audio']):
                        return self.send(200, content.add_song_audio(sid, name, self.body(), clip))
                    if method == 'POST' and parts[3:] == ['art']:
                        return self.send(200, content.song_art(sid, name, self.body()))
                    if method == 'PATCH' and len(parts) == 3:
                        return self.send(200, content.patch_song(sid, self.json_body()))
                    if method == 'DELETE' and len(parts) == 3:
                        return self.send(200, content.delete_song(sid))
                if parts[:2] == ['api', 'themes']:
                    if method == 'POST' and len(parts) == 2:
                        return self.send(200, content.new_theme(self.json_body()))
                    # the theme editor (themeedit.py)
                    if method == 'PATCH' and len(parts) == 3:
                        return self.send(200, content.patch_theme(parts[2], self.json_body()))
                    if method == 'DELETE' and len(parts) == 3:
                        return self.send(200, content.delete_theme(parts[2]))
                    if method == 'POST' and parts[3:] == ['upload']:
                        return self.send(200, content.upload(parts[2], (qs.get('role') or [''])[0], name, self.body(), clip))
                    if method == 'POST' and parts[3:] == ['clip']:
                        return self.send(200, content.clip_file(parts[2], self.json_body()))
                    if method == 'DELETE' and parts[3:] == ['files']:
                        return self.send(200, content.delete_file(parts[2], (qs.get('path') or [''])[0]))
                    if method == 'PATCH' and parts[3:] == ['own']:
                        return self.send(200, content.patch_own(parts[2], self.json_body()))
                    if method == 'POST' and parts[3:] == ['own', 'art']:
                        return self.send(200, content.patch_own(parts[2], {'file': (qs.get('file') or [''])[0]}, (name, self.body())))
                if parts == ['api', 'playlist'] and method == 'PUT':   # the night playlist, whole (the music page)
                    return self.send(200, content.put_playlist(self.json_body()))
                if parts == ['api', 'shell'] and method == 'PATCH':
                    return self.send(200, content.patch_shell(self.json_body()))
                if parts[:2] == ['api', 'tracks'] and len(parts) >= 3:
                    if method == 'PATCH' and len(parts) == 3:
                        return self.send(200, content.patch_track(parts[2], self.json_body()))
                    if method == 'POST' and parts[3:] == ['art']:
                        return self.send(200, content.patch_track(parts[2], {}, (name, self.body())))
                raise ApiError('not found', 404)
            except ApiError as e:
                return self.send(e.code, {'error': str(e)})
            except (ValueError, OSError, tomllib.TOMLDecodeError) as e:
                return self.send(400, {'error': str(e)})

        def do_GET(self):
            self.route('GET')

        def do_POST(self):
            self.route('POST')

        def do_PATCH(self):
            self.route('PATCH')

        def do_PUT(self):
            self.route('PUT')

        def do_DELETE(self):
            self.route('DELETE')
    return H


class Server(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--content', help='the user content folder (default: where the app reads themes)')
    ap.add_argument('--port', type=int, default=8737)
    ap.add_argument('--picks', default=os.path.join(REPO, 'data', 'picks.toml'), help='the stage and track picks')
    ap.add_argument('--inventory', help="the inventory's data folder (default <cache>/inventory/data)")
    ap.add_argument('--smsong', help='the engine helper (default build-fe/smsong or build/smsong)')
    ap.add_argument('--ffmpeg', help='the folder holding ffmpeg and ffprobe (default: PATH) for converting videos and other codecs')
    ap.add_argument('--game-songs', help='the game songs\' odds (default data/music/game_songs.toml)')
    ap.add_argument('--open', action='store_true', help='open the page in the browser')
    ap.add_argument('--pool', action='store_true', help='with --open: the music page (pool.html: the night playlist, each stage\'s chances)')
    ap.add_argument('--themes', action='store_true', help='with --open: the theme editor (themes.html) rather than the songs')
    a = ap.parse_args()
    root = a.content or default_content()
    inv = a.inventory or os.path.join(cache_root(), 'inventory', 'data')
    smsong = a.smsong or find_smsong()
    if a.ffmpeg:
        for t in FFMPEG:
            FFMPEG[t] = shutil.which(t, path=a.ffmpeg)
    if not (FFMPEG['ffmpeg'] and FFMPEG['ffprobe']):
        print('music: ffmpeg/ffprobe not found: only WAV, Ogg Vorbis and MP3 files can be added', file=sys.stderr)
    if not smsong:
        print('music: smsong not built (cmake --build build-fe --target smsong): imports are not measured', file=sys.stderr)
    os.makedirs(root, exist_ok=True)
    content = Content(root, a.picks, inv if os.path.isdir(inv) else None, smsong)
    content.game_songs = a.game_songs
    srv = Server(('127.0.0.1', a.port), make_handler(content))
    url = 'http://127.0.0.1:%d/' % srv.server_address[1]
    print('music: %s (content %s); the theme editor: %sthemes.html; the music page (night playlist): %spool.html' % (url, root, url, url), flush=True)
    if a.open:
        import webbrowser
        webbrowser.open(url + ('themes.html' if a.themes else 'pool.html' if a.pool else ''))
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


themeedit.ThemeEditor.h = sys.modules[__name__]   # (its helpers are this module's: one ApiError)

if __name__ == '__main__':
    main()
