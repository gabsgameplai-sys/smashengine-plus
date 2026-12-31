"""Shared helpers for the stage and music inventory (tools/inventory/inventory.py; FRONTEND §3.16).

Every family module (inv_ssb64.py, inv_melee.py, inv_brawl.py, inv_sm4sh.py, inv_ult.py) fills one
Inv per source:

    inv = Inv('melee')
    inv.stage('battle', 'Battlefield', internal='GrNBa.dat', engine='melee:battle',
              image=inv.image('/work/.../icon.png', 'battle'), image_kind='icon', tracks=['battle'])
    clips = inv.clips('hps', [('battle', '/work/.../battle.hps')])       # {track id: sminv info}
    inv.track('battle', 'Battlefield', file='audio/battle.hps', fmt='hps', stages=['battle'],
              title_src='decomp lbaudio_ax.c hps_files', clip=clips.get('battle'))
    inv.gap('music', 'S1_music.sbk', 'sequenced (MIDI); the engine has no sequencer yet')
    inv.save()

Output (normally the cache; may be in the repo), under OUT = $SM_CACHE_DIR/inventory:
    data/<source>.json         the source's stages, tracks and gaps (inventory.py merges them into inventory.js)
    img/<source>/<name>.webp   preview images, at most 480x270, re-encoded
    audio/<source>/<id>.ogg    preview clips (sminv: 30 s, loudness-normalised, Opus 40 kbps)
    work/<source>/...          extracted inputs the families need (big files allowed; the cache drive)
Temp files go in TMP (/tmp/smashengine/inventory), kept small.

Ids: a stage's or track's id is unique within its source and stable across runs (the game's own internal
name where there is one: Melee "battle", Brawl "STGBATTLEFIELD", Ultimate "battlefield", a brstm's "X01");
lowercase is not required. Characters: anything but whitespace, '"', '\\' and ':' (':' separates
"<source>:<id>" when a pick refers to another source's track).
"""
import concurrent.futures
import hashlib
import json
import os
import re
import shutil
import subprocess
import time

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = os.environ.get('SMINV_OUT', os.path.expandvars('$SM_CACHE_DIR/inventory'))
WORK = os.path.join(OUT, 'work')
TMP = os.environ.get('SMINV_TMP', '/tmp/smashengine/inventory')
STUFF = os.path.expandvars('$SM_GAMEDATA_DIR')                      # read only
CACHE = os.path.expandvars('$SM_CACHE_DIR')                # the engine's import cache (read; packs' layers)
BUILD = os.environ.get('SMINV_BUILD', os.path.join(REPO, 'build-fe'))
SMINV = os.path.join(BUILD, 'sminv')
ARTDEC = os.path.join(BUILD, 'artdec')
ULTX = os.environ.get('ULTX') or next((p for p in (
    os.path.join(REPO, 'tools/import/ultimate/target/release/ultx'),
    os.path.join(os.path.expanduser('~'), 'sync/smashengine/tools/import/ultimate/target/release/ultx'))
    if os.path.exists(p)), 'ultx')
ENV = dict(os.environ, SDL_AUDIO_DRIVER='dummy', ULTX=ULTX)
JOBS = int(os.environ.get('SMINV_JOBS', '8'))

# id: (label, base game or None, kind)
SOURCES = {
    'ssb64': ('SSB64 (US)', None, 'game'),
    'melee': ('Melee (NTSC 1.02)', None, 'game'),
    'brawl': ('Brawl (NTSC-U rev 2)', None, 'game'),
    'sm4sh': ('Smash 4 (Wii U 1.1.7 + DLC)', None, 'game'),
    'ultimate': ('Ultimate (13.0.2)', None, 'game'),
}
ORDER = list(SOURCES)

STATUS = ('vanilla', 'new', 'replaces')
ID_RE = re.compile(r'^[^\s":\\]+$')


def run(args, **kw):
    """subprocess.run with the inventory's environment (dummy audio), never echoing key files."""
    kw.setdefault('env', ENV)
    return subprocess.run(args, **kw)


def safe_name(s):
    return re.sub(r'[^A-Za-z0-9_.-]', '_', s)


class Inv:
    def __init__(self, sid, notes=''):
        assert sid in SOURCES, sid
        self.sid = sid
        self.label, self.base, self.kind = SOURCES[sid]
        self.notes = notes
        self.stages, self.tracks, self.gaps = [], [], []
        self._sids, self._tids = set(), set()
        self.t0 = time.time()
        for d in ('img', 'audio'):
            os.makedirs(os.path.join(OUT, d, sid), exist_ok=True)
        os.makedirs(os.path.join(OUT, 'data'), exist_ok=True)
        os.makedirs(TMP, exist_ok=True)

    # --- records ---------------------------------------------------------------------------------

    def stage(self, sid, title, internal='', status='vanilla', replaces=None, engine=None, image=None,
              image_kind=None, tracks=(), series='', notes=''):
        """A stage. `engine`: "<game>:<engine stage name>" as `sminv stages` prints it ("melee:battle",
        "ssb64:6", "brawl:BATTLEFIELD") when this is a stage the engine's session lists (vanilla stages only;
        a pack's replacement plays as the vanilla stage, so leave it None there). `replaces`: the vanilla
        stage's "<source>:<id>". `tracks`: this source's track ids (or "<source>:<id>")."""
        assert ID_RE.match(sid), sid
        assert status in STATUS, status
        if sid in self._sids:
            raise ValueError('%s: duplicate stage id %s' % (self.sid, sid))
        self._sids.add(sid)
        self.stages.append({'id': sid, 'title': title or sid, 'internal': internal, 'status': status,
                            'replaces': replaces, 'engine': engine, 'image': image, 'image_kind': image_kind if image else None,
                            'tracks': list(tracks), 'series': series, 'notes': notes})
        return self.stages[-1]

    def track(self, tid, title, file='', fmt='', stages=(), status='vanilla', replaces=None, title_src='',
              clip=None, series='', notes=''):
        """A music track. `clip`: the info dict Inv.clips returned for it (duration, loop, clip path), or None.
        `fmt`: the file's format ("hps", "brstm", "idsp", "nus3audio", "ogg", "sequence", ...)."""
        assert ID_RE.match(tid), tid
        assert status in STATUS, status
        if tid in self._tids:
            raise ValueError('%s: duplicate track id %s' % (self.sid, tid))
        self._tids.add(tid)
        t = {'id': tid, 'title': title or '', 'file': file, 'format': fmt, 'stages': list(stages), 'status': status,
             'replaces': replaces, 'title_src': title_src, 'series': series, 'notes': notes,
             'seconds': None, 'loop': None, 'rate': None, 'channels': None, 'clip': None}
        if clip:
            if clip.get('seconds') and clip['seconds'] > 0:
                t['seconds'] = round(clip['seconds'], 2)
            r = clip.get('rate')
            if r and clip.get('loop_start', -1) >= 0 and clip.get('loop_end', -1) > clip['loop_start']:
                t['loop'] = [round(clip['loop_start'] / r, 3), round(clip['loop_end'] / r, 3)]
            t['rate'], t['channels'] = r, clip.get('channels')
            if clip.get('clip'):
                t['clip'] = os.path.relpath(clip['clip'], OUT)
            if not clip.get('ok', True) and clip.get('err'):
                t['notes'] = (t['notes'] + '; ' if t['notes'] else '') + 'decode: ' + clip['err']
        self.tracks.append(t)
        return t

    def gap(self, kind, what, reason):
        """Something missing: kind 'stage', 'music', 'title', 'image', 'clip', 'format'."""
        self.gaps.append({'kind': kind, 'what': what, 'reason': reason})

    # --- media ---------------------------------------------------------------------------------

    def image(self, src, name, size='480x270'):
        """Re-encode a decoded image (PNG, TGA, ...) into img/<source>/<name>.webp, fitted inside `size`
        (never enlarged). Returns its path relative to OUT, or None."""
        if not src or not os.path.exists(src):
            return None
        rel = os.path.join('img', self.sid, safe_name(name) + '.webp')
        dst = os.path.join(OUT, rel)
        r = run(['magick', src, '-resize', size + '>', '-quality', '82', dst], capture_output=True)
        if r.returncode != 0 or not os.path.exists(dst):
            return None
        return rel

    def clips(self, fmt, items, secs=30, start=0, reuse=True):
        """Decode and clip tracks: items [(track id, input path)] -> {track id: info} (see sminv.h: rate,
        channels, frames, loop_start, loop_end, seconds, clip, ok, err). FORMAT is a sminv format ("hps",
        "brstm", "idsp", "nus3audio", "ffmpeg"...). Runs JOBS sminv processes; an existing clip with a cached
        info is reused unless reuse=False (a cached failure is always retried)."""
        cache_p = os.path.join(OUT, 'data', '%s.clips.json' % self.sid)
        try:
            cache = json.load(open(cache_p))
        except (OSError, ValueError):
            cache = {}
        res, todo = {}, []
        for tid, path in items:
            out = os.path.join(OUT, 'audio', self.sid, self._clip_name(tid) + '.ogg')
            key = '%s|%s|%s' % (fmt, path, os.path.getsize(path) if os.path.exists(path) else -1)
            c = cache.get(tid)
            if reuse and c and c.get('ok') and c.get('key') == key and (not c.get('clip') or os.path.exists(c['clip'])):
                res[tid] = c
            else:
                todo.append((tid, path, out, key))
        if todo:
            chunks = [todo[i::JOBS] for i in range(JOBS) if todo[i::JOBS]]

            def work(chunk):
                inp = ''.join('%s\t%s\n' % (p, o) for _, p, o, _ in chunk)
                r = run([SMINV, '--secs', str(secs), '--start', str(start), 'clip-many', fmt], input=inp,
                        capture_output=True, text=True)
                by_in = {}
                for line in r.stdout.splitlines():
                    try:
                        d = json.loads(line)
                    except ValueError:
                        continue
                    by_in[d['in']] = d
                return [(tid, key, by_in.get(p, {'ok': False, 'err': 'no output (%s)' % r.stderr.strip()[-200:]}))
                        for tid, p, _, key in chunk]

            with concurrent.futures.ThreadPoolExecutor(len(chunks)) as ex:
                for part in ex.map(work, chunks):
                    for tid, key, d in part:
                        d['key'] = key
                        res[tid] = cache[tid] = d
            with open(cache_p, 'w') as f:
                json.dump(cache, f)
        return res

    def _clip_name(self, tid):
        """A clip's file name for a track id, unique case-insensitively (the cache volume folds case)."""
        if not hasattr(self, '_names'):
            self._names = {}
        n = safe_name(tid)
        if self._names.setdefault(n.lower(), tid) != tid:
            n += '_' + hashlib.sha1(tid.encode()).hexdigest()[:6]
        return n

    def save(self):
        with open(os.path.join(OUT, 'data', self.sid + '.json'), 'w') as f:
            json.dump({'source': self.sid, 'label': self.label, 'base': self.base, 'kind': self.kind, 'notes': self.notes,
                       'stages': self.stages, 'tracks': self.tracks, 'gaps': self.gaps,
                       'seconds': round(time.time() - self.t0, 1)}, f, indent=1, ensure_ascii=False)
        ni = sum(1 for s in self.stages if s['image'])
        nc = sum(1 for t in self.tracks if t['clip'])
        nt = sum(1 for t in self.tracks if t['title'])
        print('%s: %d stages (%d with art), %d tracks (%d titled, %d clips), %d gaps, %.0f s'
              % (self.sid, len(self.stages), ni, len(self.tracks), nt, nc, len(self.gaps), time.time() - self.t0), flush=True)


def ensure_dir(p):
    os.makedirs(p, exist_ok=True)
    return p


def copy_if_missing(src, dst):
    if not os.path.exists(dst):
        ensure_dir(os.path.dirname(dst))
        shutil.copyfile(src, dst)
    return dst
