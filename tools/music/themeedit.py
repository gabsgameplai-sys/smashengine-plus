"""The theme editor's half of the music tool's server (tools/music/README.md "Theme editor"; data/themes/README.md).

Everything a theme.toml says, edited from the page tools/music/page/themes.html: create (empty or as a copy), the
display name, delete (content-folder themes only: moved to <content>/.trash), the background (a preset or an
uploaded image or video), random_art, the menu music, [[featured]] stages, [fallbacks], the [sounds] map and
[[costume]] rules. A stage's music is the song library's under every theme (FRONTEND §3.12 "The music pool"): the
`songs` offer and a featured stage's `tracks`, which the engine reads and ignores since 2026-12-22, go on any write. [[props]] and [[song]] blocks are kept as
written ([[song]] metadata is the songs page's). Uploads are converted with ffmpeg to what the engine plays.

Every write goes through ThemeEditor.commit_theme: the new text is written next to theme.toml, run through the
engine's own parser (`smsong parse`, theme_parse) and only then moved over the old file (os.replace), so a theme
that doesn't parse never lands. Without smsong, Python's TOML reader stands in (and the page says so).

A mixin of musictool.Content: its helpers (ApiError, q, qlist, atomic_write, FFMPEG, ...) are musictool's,
reached through `self.h` (the musictool module), so both files share one ApiError.
"""
import json
import os
import re
import shutil
import subprocess
import tempfile
import time
import tomllib

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
BG_DIR = os.path.join(REPO, 'data', 'css', 'bg')
LABELS = os.path.join(REPO, 'data', 'skins', 'labels.toml')
# The theme names (fsession.h kThemeBgNames) and the data/css/bg presets they stand for (cssview.c kThemeBg). Only
# these five: the background preset is part of the synced content table (a u8), so another name would be a wire change.
PRESETS = [('default', '10_flame_tunnel'), ('rainbow', 'rainbow'), ('night', '10_flame_tunnel_violet'),
           ('sunset', '10_flame_tunnel_sky_dawn'), ('grid', 'grid'), ('flag', 'flag_dark')]
SOUND_CATEGORIES = ['hit', 'voice', 'step', 'sfx', 'all']   # themesnd.h; or "<game>:<id>"
GAMES = ['ssb64', 'melee', 'brawl', 'sm4sh', 'ultimate']
AUDIO_EXT = ('.wav', '.ogg', '.mp3')
IMAGE_EXT = ('.png', '.jpg', '.jpeg')
VIDEO_EXT = ('.mp4', '.m4v', '.mov', '.webm', '.mkv')
# The engine's limits (theme.h, fsession.h, app/video.h)
LIM = {'name': 47, 'featured': 8, 'sounds': 32, 'fallbacks': 16, 'costume': 8,
       'tags': 12, 'files': 64, 'path': 127}
VIDEO_CODECS = ('h264', 'hevc', 'vp8', 'vp9', 'av1')   # what app/video.c plays
# What an upload keeps as it is: H.264 8-bit 4:2:0 within its role's size (the cheapest to decode, hardware everywhere);
# anything else (HEVC, VP9, AV1, 10-bit, larger) is converted, so a theme never makes the app decode more than it shows
VIDEO_KEEP_CODECS, VIDEO_KEEP_PIX = ('h264',), ('yuv420p', 'yuvj420p')
VIDEO_AUDIO = ('aac', 'aac_latm', 'mp3', 'opus', 'vorbis', 'flac', 'pcm_s16le', 'pcm_s16be', 'pcm_s24le', 'pcm_s32le',
               'pcm_f32le', 'pcm_u8', 'pcm_alaw', 'pcm_mulaw')
VIDEO_MAX_BYTES, VIDEO_MAX_W, VIDEO_MAX_H, VIDEO_MAX_SECONDS = 256 << 20, 3840, 2160, 600.0
# What an upload becomes, by role: the longest sides a picture or video is scaled down to (never up)
ROLE_SIZE = {'background': (1920, 1080), 'random_art': (640, 360), 'still': (1920, 1080), 'clip': (1920, 1080)}
ART_LOOP_HINT = 10.0   # a random_art video longer than this gets a note (a short loop works best)
CLIP_MIN = 0.1         # the shortest clip an import or a re-export takes (seconds)
COSTUME_MODES = ('natural', 'bold', 'force')


def kind(path):
    e = os.path.splitext(path)[1].lower()
    return 'audio' if e in AUDIO_EXT else 'image' if e in IMAGE_EXT else 'video' if e in VIDEO_EXT else 'other'


def presets():
    """The five presets with a few colours of their .bgp (a swatch for the page) and its first comment line."""
    out = []
    for name, preset in PRESETS:
        cols, desc = {}, ''
        try:
            with open(os.path.join(BG_DIR, preset + '.bgp'), encoding='utf-8') as f:
                for line in f:
                    s = line.strip()
                    if s.startswith('#'):
                        if not desc:
                            desc = s.lstrip('# ').strip()
                        continue
                    m = re.match(r'(\w+)\s*=\s*(#[0-9a-fA-F]{6})', s)
                    if m:
                        cols[m.group(1)] = m.group(2)
        except OSError:
            pass
        out.append({'name': name, 'preset': preset, 'desc': desc,
                    'colors': [cols.get(k) for k in ('bg0', 'bg1', 'ink1', 'ink2', 'accent') if cols.get(k)]})
    return out


def labels():
    """data/skins/labels.toml: the costume rules' groups and parts ("skin", "clothing.top")."""
    try:
        with open(LABELS, 'rb') as f:
            d = tomllib.load(f)
    except (OSError, tomllib.TOMLDecodeError):
        return {'groups': [], 'parts': []}
    groups, parts = [], []
    for g, v in d.items():
        sub = [p for p, pv in v.items() if isinstance(pv, dict)] if isinstance(v, dict) else []
        if not sub:   # ([classes] and the like: keyword tables, not labels)
            continue
        groups.append(g)
        parts += ['%s.%s' % (g, p) for p in sub]
    return {'groups': groups, 'parts': parts}


def tag_ok(t):
    """A costume tag as theme.c costume_tag_ok takes it: a group, "group.*" or "group.part"."""
    return bool(re.fullmatch(r'[a-z_]+(\.([a-z_]+|\*))?', t or '')) and len(t) < 24


def sound_key_ok(k):
    if k in SOUND_CATEGORIES:
        return True
    m = re.fullmatch(r'(%s):(0[xX][0-9a-fA-F]+|[0-9]+)' % '|'.join(GAMES), k or '')
    return bool(m)


def stage_ok(s):
    return bool(re.fullmatch(r'(%s):[A-Za-z0-9_.-]{1,40}' % '|'.join(GAMES), s or ''))


def safe_name(name, fallback='file'):
    """An upload's file name as the engine's TOML subset and paths take it: letters, digits, _ and -."""
    stem = os.path.splitext(os.path.basename(name or ''))[0]
    stem = re.sub(r'[^A-Za-z0-9_-]+', '_', stem).strip('_')[:40]
    return stem or fallback


def clip_range(start, end, H):
    """An import's in and out points (seconds, or "m:ss.s" strings) as (start, end) for ffmpeg, end None for the file's
    end; None when neither is given (the whole file). Refused when the range is empty or backwards."""
    s = H.start_value(start) if start not in (None, '') else None
    e = H.start_value(end) if end not in (None, '') else None
    if s is None and e is None:
        return None
    s = s or 0.0
    if e is not None and e - s < CLIP_MIN:
        raise H.ApiError('a clip ends after it starts (%.2f s at least)' % CLIP_MIN)
    return (s, e)


def clip_args(clip):
    """ffmpeg's options for a clip around its -i: (before, after). -ss before the input seeks, and since the output is
    re-encoded ffmpeg decodes from the keyframe before it and drops the frames up to the in point (accurate_seek, its
    default), so the cut is frame-accurate, not snapped to a keyframe; -t after it is the length."""
    if not clip:
        return [], []
    s, e = clip
    return (['-ss', '%.3f' % s] if s > 0 else []), (['-t', '%.3f' % (e - s)] if e is not None else [])


# --- theme.toml as head lines and sections ------------------------------------------------------------------

class Doc:
    """A theme.toml split into its top-level lines and its tables, each with the comment lines right above its
    header. Edits replace whole tables or top-level keys; everything else stays as written."""

    def __init__(self, text):
        lines = text.replace('\r\n', '\n').split('\n')
        heads = [i for i, l in enumerate(lines) if l.strip().startswith('[')]
        starts = []
        for h in heads:   # the comment block right above a header belongs to it
            s = h
            while s > 0 and lines[s - 1].strip().startswith('#') and (not starts or s - 1 >= starts[-1][1] + 1):
                s -= 1
            starts.append((s, h))
        first = starts[0][0] if starts else len(lines)
        self.head = lines[:first]
        self.sections = []
        for k, (s, h) in enumerate(starts):
            end = starts[k + 1][0] if k + 1 < len(starts) else len(lines)
            self.sections.append(lines[s:end])

    @staticmethod
    def header(sec):
        for l in sec:
            t = l.strip()
            if t.startswith('['):
                t = t.split('#')[0].strip()
                arr = t.startswith('[[')
                return t.strip('[]').strip(), arr
        return '', False

    def names(self, name):
        return [i for i, s in enumerate(self.sections) if self.header(s)[0] == name]

    def set_top(self, key, val, q, qlist):
        pat = re.compile(r'^\s*%s\s*=' % re.escape(key))
        at = next((i for i, l in enumerate(self.head) if pat.match(l)), None)
        if val is None or val == [] or val == '':
            if at is not None:
                del self.head[at]
            return
        line = '%s = %s' % (key, qlist(val) if isinstance(val, list) else q(val))
        if at is not None:
            m = re.match(r'^(\s*%s\s*=\s*(?:"(?:[^"\\]|\\.)*"|\[[^\]]*\]))(\s+#.*)$' % re.escape(key), self.head[at])
            self.head[at] = line + (m.group(2) if m else '')   # (an end-of-line comment is kept)
        else:
            end = len(self.head)
            while end > 0 and not self.head[end - 1].strip():
                end -= 1
            self.head.insert(end, line)

    def replace(self, name, new_secs, keep=None):
        """Every table called `name` replaced by new_secs (lists of lines), where the first one was (else at the end,
        before any [[song]] blocks). keep(i, old_lines) -> the old lines to keep for the i-th new one, or None."""
        idx = self.names(name)
        old = [self.sections[i] for i in idx]
        out = []
        for i, sec in enumerate(new_secs):
            k = keep(i, old[i]) if keep and i < len(old) else None
            out.append(k if k is not None else sec)
        if idx:
            at = idx[0]
            for i in reversed(idx):
                del self.sections[i]
        else:
            songs = self.names('song')
            at = songs[0] if songs else len(self.sections)
        self.sections[at:at] = out

    def text(self):
        head = list(self.head)
        while head and not head[-1].strip():
            head.pop()
        parts = ['\n'.join(head)] if head else []
        for s in self.sections:
            s = list(s)
            while s and not s[-1].strip():
                s.pop()
            while s and not s[0].strip():
                s.pop(0)
            if s:
                parts.append('\n'.join(s))
        return '\n\n'.join(parts).rstrip('\n') + '\n'


def section_value(lines, name):
    """A table's values as Python's TOML reader sees them (None when it can't)."""
    try:
        d = tomllib.loads('\n'.join(lines))
    except tomllib.TOMLDecodeError:
        return None
    v = d.get(name)
    return v[0] if isinstance(v, list) and v else v


def norm_costume(c):
    return {'targets': list(c.get('targets', [])), 'color': str(c.get('color', '')).lower(),
            'mode': c.get('mode') or 'natural', 'keep_shading': c.get('keep_shading', True) is not False,
            'exclude': list(c.get('exclude', []))}


def norm_featured(f):
    return {'stage': f.get('stage', '')}


# --- the editor -----------------------------------------------------------------------------------------------

class ThemeEditor:
    h = None   # the musictool module (set there)
    _thumbs = {}
    _checks = {}

    # validation and the atomic write
    def engine_parse(self, path):
        """smsong parse on a file: its JSON ({ok, error, ...}), None without smsong."""
        if not self.smsong:
            return None
        try:
            r = subprocess.run([self.smsong, 'parse', path], capture_output=True, text=True, timeout=30)
            return json.loads(r.stdout.strip().splitlines()[-1])
        except (ValueError, IndexError, OSError, subprocess.TimeoutExpired) as e:
            return {'ok': False, 'error': 'smsong parse failed: %s' % e}

    def theme_check(self, folder):
        """The engine's verdict on a theme's theme.toml (cached by its mtime and size)."""
        p = os.path.join(self.theme_path(folder), 'theme.toml')
        try:
            st = os.stat(p)
        except OSError as e:
            return {'ok': False, 'error': str(e)}
        key = (p, st.st_mtime_ns, st.st_size)
        if key not in self._checks:
            self._checks[key] = self.engine_parse(p)
        return self._checks[key]

    def commit_theme(self, path, text):
        """Write theme.toml only if the engine parses it: a temporary file next to it, smsong parse, os.replace."""
        H = self.h
        d = os.path.dirname(path)
        os.makedirs(d, exist_ok=True)
        fd, tmp = tempfile.mkstemp(prefix='.theme.toml.', dir=d)
        try:
            with os.fdopen(fd, 'wb') as f:
                f.write(text.encode('utf-8'))
                f.flush()
                os.fsync(f.fileno())
            r = self.engine_parse(tmp)
            if r is None:
                try:
                    tomllib.loads(text)
                except tomllib.TOMLDecodeError as e:
                    raise H.ApiError('theme.toml would not parse: %s' % e)
            elif not r.get('ok'):
                raise H.ApiError('the engine would refuse this theme.toml: %s' % r.get('error', '?'))
            os.chmod(tmp, 0o644)
            os.replace(tmp, path)
        finally:
            if os.path.exists(tmp):
                os.unlink(tmp)

    # what the page shows of a theme beyond musictool's summary
    def theme_detail(self, t, d, text):
        folder = t['folder']
        base = self.theme_path(folder)
        t.update({'random_art': d.get('random_art'), 'sounds': dict(d.get('sounds', {})),
                  'fallbacks': {k: list(v) for k, v in d.get('fallbacks', {}).items()},
                  'costume': [norm_costume(c) for c in (d.get('costume') if isinstance(d.get('costume'), list) else [d['costume']] if isinstance(d.get('costume'), dict) else [])],
                  'props': [dict(p) for p in d.get('props', [])], 'text': text, 'check': self.theme_check(folder)})
        bg = d.get('background') or 'default'
        t['bg_kind'] = kind(bg) if kind(bg) in ('image', 'video') else 'preset'
        files = []
        refs = self.theme_refs(d)
        for root, dirs, names in os.walk(base):
            dirs[:] = [x for x in dirs if not x.startswith('.')]
            for n in sorted(names):
                if n.startswith('.') or (root == base and n == 'theme.toml'):
                    continue
                rel = os.path.relpath(os.path.join(root, n), base).replace(os.sep, '/')
                try:
                    size = os.path.getsize(os.path.join(root, n))
                except OSError:
                    size = 0
                files.append({'path': rel, 'kind': kind(rel), 'size': size, 'used': rel in refs})
        t['files'] = sorted(files, key=lambda x: x['path'])
        present = {f['path'] for f in files}
        t['missing'] = sorted(r for r in refs if not r.startswith('song:') and r not in present)
        return t

    @staticmethod
    def theme_refs(d):
        """Every file a definition names (paths and "song:" refs)."""
        refs = set()
        for k in ('background', 'random_art', 'menu_music'):
            v = d.get(k)
            if isinstance(v, str) and (kind(v) != 'other' or v.startswith('song:')):
                refs.add(v)
        refs.update(d.get('sounds', {}).values())
        for k, v in d.get('fallbacks', {}).items():
            refs.add(k)
            refs.update(v)
        for s in d.get('song', []):
            refs.update(x for x in (s.get('file'), s.get('art')) if x)
        return refs

    # --- create, rename, delete -------------------------------------------------------------------------------

    def create_theme(self, body):
        H = self.h
        name = H.cut_utf8(body.get('name', ''), LIM['name'])
        if not name:
            raise H.ApiError('a theme needs a name')
        os.makedirs(self.root, exist_ok=True)
        folder = H.slug(name, set(os.listdir(self.root)))
        dst = os.path.join(self.root, folder)
        src = body.get('from')
        if src:
            if src not in self.theme_dirs():
                raise H.ApiError('no theme %s' % src, 404)
            sdir = self.theme_path(src)
            tmp = tempfile.mkdtemp(prefix='.new-', dir=self.root)
            try:
                shutil.copytree(sdir, os.path.join(tmp, 't'), ignore=shutil.ignore_patterns('.*'))
                doc = Doc(self.theme_text(src))
                doc.set_top('name', name, H.q, H.qlist)
                self.commit_theme(os.path.join(tmp, 't', 'theme.toml'), doc.text())
                os.replace(os.path.join(tmp, 't'), dst)
            finally:
                shutil.rmtree(tmp, ignore_errors=True)
        else:
            text = '# %s (made with tools/music\'s theme editor; data/themes/README.md has the format)\nname = %s\nbackground = "default"\n' % (
                name.replace('\n', ' '), H.q(name))
            self.commit_theme(os.path.join(dst, 'theme.toml'), text)
        return {'folder': folder}

    def delete_theme(self, folder):
        """A content-folder theme moved to <content>/.trash/<folder>-<time> (the app skips dot folders); samples
        are the repo's and never deleted here."""
        H = self.h
        if folder.startswith(H.SAMPLE):
            raise H.ApiError('a sample theme (data/themes) is not deleted from here', 403)
        if folder not in self.theme_dirs():
            raise H.ApiError('no theme %s' % folder, 404)
        trash = os.path.join(self.root, '.trash')
        os.makedirs(trash, exist_ok=True)
        dst = os.path.join(trash, '%s-%s' % (folder, time.strftime('%Y%m%d-%H%M%S')))
        os.replace(self.theme_path(folder), dst)
        return {'ok': True, 'trash': os.path.relpath(dst, self.root)}

    # --- one PATCH: any of the theme's keys ------------------------------------------------------------------

    def files_in(self, folder):
        base = self.theme_path(folder)
        out = set()
        for root, dirs, names in os.walk(base):
            dirs[:] = [x for x in dirs if not x.startswith('.')]
            for n in names:
                if not n.startswith('.'):
                    out.add(os.path.relpath(os.path.join(root, n), base).replace(os.sep, '/'))
        return out

    def check_ref(self, folder, ref, kinds, what):
        """A file the definition will name: a path in the theme's folder of one of `kinds`, or a library song."""
        H = self.h
        if not isinstance(ref, str) or not ref:
            raise H.ApiError('%s: a file' % what)
        if ref.startswith('song:'):
            if 'audio' not in kinds:
                raise H.ApiError('%s: a library song only goes where a sound does' % what)
            if not re.fullmatch(r'song:[A-Za-z0-9_-]{1,47}', ref):
                raise H.ApiError('%s: a bad library ref %s' % (what, ref))
            return ref
        try:
            H.safe_rel(ref)
        except ValueError:
            raise H.ApiError('%s: %s is not a path inside the theme\'s folder' % (what, ref))
        if len(ref.encode('utf-8')) > LIM['path'] or '"' in ref or '\\' in ref or '\n' in ref:
            raise H.ApiError('%s: %s is not a path the engine takes' % (what, ref))
        if kind(ref) not in kinds:
            raise H.ApiError('%s: %s is not %s' % (what, ref, ' or '.join(kinds)))
        return ref

    def patch_theme(self, folder, body):
        H = self.h
        if folder not in self.theme_dirs():
            raise H.ApiError('no theme %s' % folder, 404)
        text = self.theme_text(folder)
        try:
            cur = tomllib.loads(text)
        except tomllib.TOMLDecodeError as e:
            raise H.ApiError('%s/theme.toml: %s' % (folder, e))
        doc = Doc(text)
        q, qlist = H.q, H.qlist
        doc.set_top('victory', None, q, qlist)   # (the retired victory pool: dropped when found, the engine rejects the key)
        doc.set_top('songs', None, q, qlist)     # (the `songs` offer: read and ignored by the engine since 2026-12-22)
        if 'name' in body:
            name = H.cut_utf8(body['name'], LIM['name'])
            if not name:
                raise H.ApiError('a theme needs a name')
            doc.set_top('name', name, q, qlist)
        if 'background' in body:
            bg = body['background'] or 'default'
            if bg not in [p[0] for p in PRESETS]:
                self.check_ref(folder, bg, ('image', 'video'), 'background')
            doc.set_top('background', bg, q, qlist)
        if 'random_art' in body:
            v = body['random_art']
            doc.set_top('random_art', self.check_ref(folder, v, ('image', 'video'), 'random_art') if v else None, q, qlist)
        if 'menu_music' in body:
            v = body['menu_music']
            doc.set_top('menu_music', self.check_ref(folder, v, ('audio', 'video'), 'menu_music') if v else None, q, qlist)
        if 'songs' in body or any('tracks' in f for f in body.get('featured') or []):
            raise H.ApiError('a theme no longer offers songs or featured tracks: a stage plays the song library\'s songs (songs.toml `stages`) '
                             'under every theme, and a weird theme\'s set stage its `music`')
        if 'featured' in body:
            feats = []
            for f in body['featured'] or []:
                st = (f.get('stage') or '').strip()
                if not stage_ok(st):
                    raise H.ApiError('a featured stage is "<game>:<stage>" (%s): %r' % (', '.join(GAMES), st))
                feats.append({'stage': st})
            if len(feats) > LIM['featured']:
                raise H.ApiError('%d featured stages at most' % LIM['featured'])
            old = [norm_featured(x) for x in cur.get('featured', [])]
            secs = [['[[featured]]', 'stage = %s' % q(f['stage'])] for f in feats]
            doc.replace('featured', secs, lambda i, o: [x for x in o if not re.match(r'^\s*tracks\s*=', x)] if i < len(old) and old[i] == feats[i] else None)
        if 'sounds' in body:
            snd = {}
            for k, v in (body['sounds'] or {}).items():
                k = k.strip()
                if not sound_key_ok(k):
                    raise H.ApiError('a sound key is %s or "<game>:<id>": %r' % (', '.join(SOUND_CATEGORIES), k))
                snd[k] = self.check_ref(folder, v, ('audio',), 'sounds')
                if snd[k].startswith('song:'):
                    raise H.ApiError('sounds: a file of the theme (not a library song)')
            if len(snd) > LIM['sounds']:
                raise H.ApiError('%d sounds at most' % LIM['sounds'])
            keep = (lambda i, o: o) if dict(cur.get('sounds', {})) == snd else None
            secs = [['[sounds]'] + ['%s = %s' % (k if k in SOUND_CATEGORIES else q(k), q(v)) for k, v in snd.items()]] if snd else []
            doc.replace('sounds', secs, keep)
        if 'fallbacks' in body:
            fb = {}
            for vid, lst in (body['fallbacks'] or {}).items():
                self.check_ref(folder, vid, ('video',), 'fallbacks')
                lst = [x for x in lst or [] if x]
                st = [x for x in lst if kind(x) == 'image']
                au = [x for x in lst if kind(x) == 'audio']
                if len(st) > 1 or len(au) > 1 or len(st) + len(au) != len(lst):
                    raise H.ApiError('%s: a fallback is one image and/or one sound' % vid)
                for x in lst:
                    self.check_ref(folder, x, ('image', 'audio'), 'fallbacks')
                if lst:
                    fb[vid] = st + au
            if len(fb) > LIM['fallbacks']:
                raise H.ApiError('%d fallbacks at most' % LIM['fallbacks'])
            keep = (lambda i, o: o) if {k: list(v) for k, v in cur.get('fallbacks', {}).items()} == fb else None
            secs = [['[fallbacks]'] + ['%s = %s' % (q(k), qlist(v)) for k, v in fb.items()]] if fb else []
            doc.replace('fallbacks', secs, keep)
        if 'costume' in body:
            rules = []
            for c in body['costume'] or []:
                tg = [x.strip() for x in c.get('targets') or [] if x.strip()]
                ex = [x.strip() for x in c.get('exclude') or [] if x.strip()]
                if not tg:
                    raise H.ApiError('a costume rule needs targets')
                for x in tg + ex:
                    if not tag_ok(x):
                        raise H.ApiError('a costume tag is a group ("skin"), "group.*" or "group.part": %r' % x)
                if len(tg) > LIM['tags'] or len(ex) > LIM['tags']:
                    raise H.ApiError('%d targets (and excludes) at most' % LIM['tags'])
                col = (c.get('color') or '').strip().lower()
                if not re.fullmatch(r'#[0-9a-f]{6}', col):
                    raise H.ApiError('a costume colour is "#rrggbb"')
                mode = c.get('mode') or 'natural'
                if mode not in COSTUME_MODES:
                    raise H.ApiError('mode is natural, bold or force')
                rules.append({'targets': tg, 'color': col, 'mode': mode, 'keep_shading': c.get('keep_shading', True) is not False, 'exclude': ex})
            if len(rules) > LIM['costume']:
                raise H.ApiError('%d costume rules at most' % LIM['costume'])
            old = [norm_costume(section_value(doc.sections[i], 'costume') or {}) for i in doc.names('costume')]

            def fmt(r):
                out = ['[[costume]]', 'targets = %s' % qlist(r['targets']), 'color = %s' % q(r['color']), 'mode = %s' % q(r['mode'])]
                if not r['keep_shading']:
                    out.append('keep_shading = false')
                if r['exclude']:
                    out.append('exclude = %s' % qlist(r['exclude']))
                return out
            doc.replace('costume', [fmt(r) for r in rules], lambda i, o: o if i < len(old) and old[i] == rules[i] else None)
        path = os.path.join(self.theme_path(folder), 'theme.toml')
        self.commit_theme(path, doc.text())
        return {'ok': True}

    # --- uploads -------------------------------------------------------------------------------------------

    def probe(self, path):
        H = self.h
        r = subprocess.run([H.FFMPEG['ffprobe'], '-v', 'error', '-show_streams', '-show_format', '-of', 'json', path],
                           capture_output=True, text=True, timeout=120)
        return json.loads(r.stdout or '{}') if r.returncode == 0 else {}

    def unique(self, base, stem, ext):
        n, k = stem + ext, 2
        while os.path.exists(os.path.join(base, n)):
            n = '%s_%d%s' % (stem, k, ext)
            k += 1
        return n

    def convert_picture(self, src, dst, box, jpeg):
        """An image (or a video's frame) scaled into box (never up), as PNG or JPEG. False when ffmpeg can't."""
        H = self.h
        vf = "scale='min(%d,iw)':'min(%d,ih)':force_original_aspect_ratio=decrease" % box
        enc = ['-c:v', 'mjpeg', '-q:v', '3', '-pix_fmt', 'yuvj420p'] if jpeg else ['-c:v', 'png']
        r = subprocess.run([H.FFMPEG['ffmpeg'], '-nostdin', '-v', 'error', '-y', '-i', src, '-map', '0:v:0', '-frames:v', '1',
                            '-vf', vf] + enc + ['-f', 'image2', dst], capture_output=True, text=True, timeout=120)
        return r.returncode == 0 and os.path.isfile(dst) and os.path.getsize(dst) > 0

    def video_ok(self, info, ext, box=(VIDEO_MAX_W, VIDEO_MAX_H)):
        """Whether an upload is kept as it is: a container and sound the engine plays (app/video.c), H.264 8-bit 4:2:0
        (VIDEO_KEEP_*), within box (the role's size) and the length limit."""
        v = [s for s in info.get('streams', []) if s.get('codec_type') == 'video' and not (s.get('disposition') or {}).get('attached_pic')]
        a = [s for s in info.get('streams', []) if s.get('codec_type') == 'audio']
        if ext not in VIDEO_EXT or not v or v[0].get('codec_name') not in VIDEO_KEEP_CODECS or v[0].get('pix_fmt') not in VIDEO_KEEP_PIX:
            return False
        if any(s.get('codec_name') not in VIDEO_AUDIO for s in a):
            return False
        try:
            dur = float((info.get('format') or {}).get('duration') or 0)
        except ValueError:
            dur = 0
        return int(v[0].get('width') or 0) <= box[0] and int(v[0].get('height') or 0) <= box[1] and dur <= VIDEO_MAX_SECONDS

    def upload(self, folder, role, name, data, clip=None, apply=True):
        """An upload into the theme's folder, converted for its role:
          background, random_art  an image (scaled down to fit, PNG or JPEG) or a video (kept when the engine plays
                                  it as H.264 within the role's size, else H.264 MP4 scaled to fit, muted); a video gets its first frame as a JPEG still and that
                                  becomes its [fallbacks] still; the theme's key is set.
          audio                   a sound: WAV, OGG, MP3 as they are, anything else ffmpeg reads as MP3 (the song
                                  tool's conversion); measured by the engine (smsong gain --store).
          clip                    a sound or a video for the menu music or a weird theme's set-stage music (a
                                  video kept or made H.264 + AAC MP4, its still and its sound as MP3 its fallbacks).
          still                   an image for a [fallbacks] still.
        clip (start, end or None; clip_range) cuts a sound or a video to that range in the file written: always
        re-encoded (as the conversion above), frame-accurate. Its still and sound fallbacks come from the cut file.
        The definition is changed only for background and random_art (and a clip's [fallbacks]); the page sets the
        rest. apply=False changes nothing in it (clip_file swaps the references itself)."""
        H = self.h
        if folder not in self.theme_dirs():
            raise H.ApiError('no theme %s' % folder, 404)
        if role not in ('background', 'random_art', 'audio', 'clip', 'still'):
            raise H.ApiError('role: background, random_art, audio, clip or still')
        if not data:
            raise H.ApiError('an empty upload')
        base = self.theme_path(folder)
        ext = os.path.splitext(name)[1].lower()
        stem = safe_name(name, role)
        have_ff = bool(H.FFMPEG['ffmpeg'] and H.FFMPEG['ffprobe'])
        res = {'notes': []}
        if clip and not have_ff:
            raise H.ApiError('install ffmpeg to clip %s' % name)
        if clip and role == 'still':
            clip = None
        if role == 'clip' and have_ff and ext not in AUDIO_EXT and not self.has_picture(base, ext, data):
            role = 'audio'   # (a clip without a picture: FLAC, Opus, M4A ... a sound)
        if role == 'audio' or (role == 'clip' and (ext in AUDIO_EXT or not have_ff)):
            if role == 'clip' and not have_ff and ext in VIDEO_EXT:
                return self.store_plain(base, stem, ext, data, res)
            out, oext, _thumb = self.convert_audio(name, data, clip)
            fn = self.unique(base, stem, oext)
            H.atomic_write(os.path.join(base, fn), out)
            m = self.measure(os.path.join(base, fn))
            if m and m.get('error'):
                os.unlink(os.path.join(base, fn))
                raise H.ApiError('%s: %s' % (name, m['error']))
            res.update({'file': fn, 'loudness': m})
            if clip:
                res['notes'].append('clipped to %s' % self.clip_note(clip, os.path.join(base, fn)))
            if role == 'clip' or role == 'audio':
                return res
        if not have_ff:   # nothing to convert with: the engine's own formats only, as they are
            if ext not in IMAGE_EXT + VIDEO_EXT:
                raise H.ApiError('install ffmpeg to convert %s (without it: PNG, JPEG or an MP4/WebM the engine plays)' % (ext or name))
            self.store_plain(base, stem, ext, data, res)
            return self.apply_visual(folder, role, res) if apply else res
        work = tempfile.mkdtemp(prefix='.upload-', dir=base)
        try:
            src = os.path.join(work, 'in' + (ext or '.bin'))
            with open(src, 'wb') as f:
                f.write(data)
            info = self.probe(src)
            streams = info.get('streams', [])
            vids = [s for s in streams if s.get('codec_type') == 'video']
            if not vids:
                raise H.ApiError('%s: no picture ffmpeg can read' % name)
            try:
                dur = float((info.get('format') or {}).get('duration') or 0)
            except ValueError:
                dur = 0
            fmt_name = (info.get('format') or {}).get('format_name', '')
            # a picture: an image file (PNG, JPEG, WebP, HEIC, a still GIF ...), not a clip (an animated GIF is a video)
            still_image = ext in IMAGE_EXT or 'image2' in fmt_name or fmt_name.endswith('_pipe') or dur <= 0.2 or \
                int(vids[0].get('nb_frames') or 0) == 1
            box = ROLE_SIZE.get(role, ROLE_SIZE['background'])
            if role == 'still' or still_image:
                clip = None   # (a picture has no time to cut)
                if role == 'clip':
                    raise H.ApiError('%s: a clip is a sound or a video' % name)
                jpeg = data[:3] == b'\xff\xd8\xff' or ext in ('.jpg', '.jpeg')
                w, h = int(vids[0].get('width') or 0), int(vids[0].get('height') or 0)
                if ext in IMAGE_EXT and 0 < w <= box[0] and 0 < h <= box[1] and (data[:8] == b'\x89PNG\r\n\x1a\n' or data[:3] == b'\xff\xd8\xff'):
                    fn = self.unique(base, stem, '.jpg' if jpeg else '.png')
                    H.atomic_write(os.path.join(base, fn), data)
                else:
                    out = os.path.join(work, 'out' + ('.jpg' if jpeg else '.png'))
                    if not self.convert_picture(src, out, box, jpeg):
                        raise H.ApiError('%s: ffmpeg could not convert the image' % name)
                    fn = self.unique(base, stem, '.jpg' if jpeg else '.png')
                    shutil.move(out, os.path.join(base, fn))
                    res['notes'].append('converted to %s (at most %dx%d)' % (fn, box[0], box[1]))
                res['file'] = fn
                return self.apply_visual(folder, role, res) if apply and role in ('background', 'random_art') else res
            # a video
            muted = role in ('background', 'random_art')
            if not clip and self.video_ok(info, ext, box) and len(data) <= VIDEO_MAX_BYTES:
                fn = self.unique(base, stem, ext)
                H.atomic_write(os.path.join(base, fn), data)
                res['notes'].append('kept as it is (the engine plays it)')
            else:
                out = os.path.join(work, 'out.mp4')
                vf = "scale='min(%d,iw)':'min(%d,ih)':force_original_aspect_ratio=decrease,scale=trunc(iw/2)*2:trunc(ih/2)*2" % box
                pre, post = clip_args(clip)
                cut = min(clip[1] - clip[0], VIDEO_MAX_SECONDS) if clip and clip[1] is not None else VIDEO_MAX_SECONDS
                cmd = [H.FFMPEG['ffmpeg'], '-nostdin', '-v', 'error', '-y'] + pre + ['-i', src, '-map', '0:v:0', '-t', '%.3f' % cut,
                       '-vf', vf, '-c:v', 'libx264', '-preset', 'medium', '-crf', '28' if role == 'random_art' else '23',
                       '-pix_fmt', 'yuv420p', '-movflags', '+faststart']
                has_audio = any(s.get('codec_type') == 'audio' for s in streams)
                if muted or not has_audio:
                    cmd += ['-an']
                else:
                    cmd += ['-map', '0:a:0', '-c:a', 'aac', '-b:a', '160k', '-ac', '2']
                r = subprocess.run(cmd + [out], capture_output=True, text=True, timeout=1800)
                if r.returncode != 0 or not os.path.isfile(out):
                    raise H.ApiError('%s: ffmpeg could not convert it: %s' % (name, (r.stderr or '').strip()[-300:]))
                if os.path.getsize(out) > VIDEO_MAX_BYTES:
                    raise H.ApiError('%s: %d MB after conversion (the engine plays %d MB at most)' % (name, os.path.getsize(out) >> 20, VIDEO_MAX_BYTES >> 20))
                fn = self.unique(base, stem, '.mp4')
                shutil.move(out, os.path.join(base, fn))
                res['notes'].append('converted to H.264 MP4%s (at most %dx%d)' % (', muted' if muted or not has_audio else ' with AAC sound', box[0], box[1]))
                if clip:
                    dur = self.duration(os.path.join(base, fn))
                    res['notes'].append('clipped to %s' % self.clip_note(clip, os.path.join(base, fn)))
                elif dur > VIDEO_MAX_SECONDS:
                    res['notes'].append('cut to %d s (the engine plays %d s at most)' % (VIDEO_MAX_SECONDS, VIDEO_MAX_SECONDS))
            res['file'] = fn
            if role == 'random_art' and dur > ART_LOOP_HINT:
                res['notes'].append('%.0f s long: a short loop (a few seconds) works best on the Random button' % dur)
            # its still: the first frame, a JPEG next to it
            still = self.unique(base, os.path.splitext(fn)[0], '.jpg')
            if self.convert_picture(os.path.join(base, fn), os.path.join(base, still), ROLE_SIZE['random_art'] if role == 'random_art' else ROLE_SIZE['still'], True):
                res['still'] = still
            # a clip's sound, as its audio fallback (from the written file: the cut one)
            if role == 'clip' and any(s.get('codec_type') == 'audio' for s in streams):
                snd = self.unique(base, os.path.splitext(fn)[0], '.mp3')
                r = subprocess.run([H.FFMPEG['ffmpeg'], '-nostdin', '-v', 'error', '-y', '-i', os.path.join(base, fn), '-map', '0:a:0', '-vn',
                                    '-ac', '2', '-c:a', 'libmp3lame', '-q:a', '4', os.path.join(base, snd)], capture_output=True, text=True, timeout=600)
                if r.returncode == 0 and os.path.isfile(os.path.join(base, snd)):
                    res['sound'] = snd
                    self.measure(os.path.join(base, snd))
            return self.apply_visual(folder, role, res) if apply else res
        finally:
            shutil.rmtree(work, ignore_errors=True)

    def duration(self, path):
        try:
            return float((self.probe(path).get('format') or {}).get('duration') or 0)
        except (ValueError, OSError, subprocess.TimeoutExpired):
            return 0.0

    def clip_note(self, clip, path):
        s, e = clip
        H = self.h
        return '%s to %s (%.2f s)' % (H.clock(s), H.clock(e) if e is not None else 'the end', self.duration(path))

    def clip_file(self, folder, body):
        """An existing sound or video of the theme cut to a range: re-exported to a new file (<name>_clip...) as an
        upload of its role would be (a background or random_art video muted and scaled, a clip H.264 + AAC with its
        still and sound, a sound as the songs page converts it), then every reference to the old file in theme.toml
        points at the new one, its [fallbacks] the new file's. The old file stays (unused: the Files list deletes it)."""
        H = self.h
        if folder not in self.theme_dirs():
            raise H.ApiError('no theme %s' % folder, 404)
        rel = H.safe_rel(body.get('file') or '')
        k = kind(rel)
        if k not in ('audio', 'video'):
            raise H.ApiError('%s: only a sound or a video is clipped' % rel)
        clip = clip_range(body.get('start'), body.get('end'), H)
        if not clip:
            raise H.ApiError('a clip needs an in or an out point')
        if not (H.FFMPEG['ffmpeg'] and H.FFMPEG['ffprobe']):
            raise H.ApiError('install ffmpeg to clip %s' % rel)
        p = os.path.join(self.theme_path(folder), rel)
        if not os.path.isfile(p):
            raise H.ApiError('no file %s' % rel, 404)
        d = tomllib.loads(self.theme_text(folder))
        role = 'background' if d.get('background') == rel else 'random_art' if d.get('random_art') == rel else 'clip' if k == 'video' else 'audio'
        with open(p, 'rb') as f:
            data = f.read()
        stem = safe_name(os.path.basename(rel), 'clip')
        res = self.upload(folder, role, stem + '_clip' + os.path.splitext(rel)[1].lower(), data, clip, apply=False)
        new = res['file']
        # the old file's fallbacks become the new one's (a video's: its own still and sound, from the cut)
        fb = {kk: list(v) for kk, v in d.get('fallbacks', {}).items()}
        old_fb = fb.pop(rel, None)
        if kind(new) == 'video' and (res.get('still') or res.get('sound')):
            fb[new] = [x for x in (res.get('still'), res.get('sound')) if x]
        elif kind(new) == 'video' and old_fb:
            fb[new] = old_fb
        if fb != {kk: list(v) for kk, v in d.get('fallbacks', {}).items()}:
            self.patch_theme(folder, {'fallbacks': fb})
        # then every other mention: a quoted path is a whole value (check_ref refuses quotes and backslashes in one)
        text = self.theme_text(folder)
        swapped = re.sub(r'"%s"' % re.escape(rel), H.q(new), text)
        if swapped != text:
            self.commit_theme(os.path.join(self.theme_path(folder), 'theme.toml'), swapped)
        res['replaced'] = rel
        res['notes'].append('%s now names %s; %s is kept (unused: Files deletes it)' % ('theme.toml', new, rel))
        return res

    def has_picture(self, base, ext, data):
        """Whether an upload has a video stream (not an audio file's attached cover)."""
        fd, src = tempfile.mkstemp(prefix='.probe-', suffix=ext or '.bin', dir=base)
        try:
            with os.fdopen(fd, 'wb') as f:
                f.write(data)
            return any(s.get('codec_type') == 'video' and not (s.get('disposition') or {}).get('attached_pic')
                       for s in self.probe(src).get('streams', []))
        finally:
            os.unlink(src)

    def store_plain(self, base, stem, ext, data, res):
        fn = self.unique(base, stem, ext)
        self.h.atomic_write(os.path.join(base, fn), data)
        res['file'] = fn
        res['notes'].append('copied as it is (no ffmpeg to check or convert it)')
        return res

    def apply_visual(self, folder, role, res):
        """Background and random_art take the upload at once; a video's still (and a clip's sound) become its
        [fallbacks], keeping what was there for the other half."""
        if role not in ('background', 'random_art', 'clip'):
            return res
        fn = res['file']
        body = {}
        if role in ('background', 'random_art'):
            body[role] = fn
        if kind(fn) == 'video' and (res.get('still') or res.get('sound')):
            fb = dict(tomllib.loads(self.theme_text(folder)).get('fallbacks', {}))
            fb[fn] = [x for x in (res.get('still'), res.get('sound')) if x]
            body['fallbacks'] = fb
        if body:
            self.patch_theme(folder, body)
        return res

    def delete_file(self, folder, rel):
        """A file of the theme's folder that the definition doesn't name."""
        H = self.h
        if folder not in self.theme_dirs():
            raise H.ApiError('no theme %s' % folder, 404)
        rel = H.safe_rel(rel)
        d = tomllib.loads(self.theme_text(folder))
        if rel in self.theme_refs(d):
            raise H.ApiError('%s is in use: take it out of the theme first' % rel)
        p = os.path.join(self.theme_path(folder), rel)
        if os.path.basename(rel) == 'theme.toml' or not os.path.isfile(p):
            raise H.ApiError('no file %s' % rel, 404)
        os.unlink(p)
        return {'ok': True}

    def thumb(self, folder, rel):
        """A JPEG of a video's (or image's) first frame, 480 px wide at most (cached by mtime and size)."""
        H = self.h
        rel = H.safe_rel(rel)
        p = os.path.join(self.theme_path(folder), rel)
        if not os.path.isfile(p) or not H.FFMPEG['ffmpeg']:
            raise H.ApiError('no thumbnail', 404)
        st = os.stat(p)
        key = (p, st.st_mtime_ns, st.st_size)
        if key not in self._thumbs:
            fd, out = tempfile.mkstemp(suffix='.jpg')
            os.close(fd)
            try:
                ok = self.convert_picture(p, out, (480, 270), True)
                with open(out, 'rb') as f:
                    self._thumbs[key] = f.read() if ok else b''
            finally:
                os.unlink(out)
        if not self._thumbs[key]:
            raise H.ApiError('no thumbnail', 404)
        return self._thumbs[key]
