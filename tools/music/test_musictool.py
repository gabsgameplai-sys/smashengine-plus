#!/usr/bin/env python3
"""tools_musictool: the music tool's theme editor (themeedit.py) and its theme writes, without a server or a browser.

Everything runs on a temporary content folder (and a temporary import cache): creating, copying, renaming and
deleting themes, every key a theme.toml takes, the edits that keep a rule's comments, the refusals (Python's and the
engine's: `smsong parse`, $SMSONG or build-fe/build), uploads converted with ffmpeg (SKIPped without it), and the
songs page's write path going through the same engine check (a song's start and end: the end after the start and within its file, songs.toml checked by `smsong parse --lib`), and clipping (an import's in and out points, a theme
file's re-export: the cut's length within two frames, its first frame the in point's, not a keyframe's). Nothing plays.

    SMSONG=build/smsong python3 tools/music/test_musictool.py
"""
import os
import shutil
import subprocess
import sys
import tempfile
import tomllib
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
TMP = tempfile.mkdtemp(prefix='musictool_test.', dir='/tmp/smashengine' if os.path.isdir('/tmp/smashengine') else None)
os.environ['SM_CACHE_DIR'] = os.path.join(TMP, 'cache')   # (the gains smsong stores land here)
import musictool  # noqa: E402
import musicpool  # noqa: E402

SMSONG = os.environ.get('SMSONG') or musictool.find_smsong()
FF = bool(musictool.FFMPEG['ffmpeg'] and musictool.FFMPEG['ffprobe'])


def ffmpeg(*args):
    subprocess.run([musictool.FFMPEG['ffmpeg'], '-v', 'error', '-y'] + list(args), check=True)


class ThemeEditorTest(unittest.TestCase):
    def setUp(self):
        self.root = tempfile.mkdtemp(dir=TMP)
        self.c = musictool.Content(self.root, None, None, SMSONG)

    def text(self, folder):
        with open(os.path.join(self.root, folder, 'theme.toml'), encoding='utf-8') as f:
            return f.read()

    def parse(self, folder):
        return tomllib.loads(self.text(folder))

    def test_create_copy_rename_delete(self):
        f = self.c.create_theme({'name': 'Arcade Night'})['folder']
        self.assertEqual(f, 'arcade_night')
        self.assertEqual(self.parse(f), {'name': 'Arcade Night', 'background': 'default'})
        self.c.patch_theme(f, {'name': 'Arcade "Night"'})
        self.assertEqual(self.parse(f)['name'], 'Arcade "Night"')
        cp = self.c.create_theme({'name': 'Copy', 'from': 'sample:default'})['folder']
        self.assertEqual(self.parse(cp)['background'], 'default')
        self.assertEqual(self.parse(cp)['name'], 'Copy')
        r = self.c.delete_theme(cp)
        self.assertTrue(os.path.isdir(os.path.join(self.root, r['trash'])))
        self.assertNotIn(cp, self.c.theme_dirs())
        with self.assertRaises(musictool.ApiError):
            self.c.delete_theme('sample:default')   # (the repo's, never deleted here)

    def test_every_key(self):
        f = self.c.create_theme({'name': 'All'})['folder']
        d = os.path.join(self.root, f)
        for n in ('a.wav', 'b.ogg', 'v.mp4', 'v.jpg', 'r.png'):
            open(os.path.join(d, n), 'wb').close()
        self.c.patch_theme(f, {'background': 'v.mp4', 'random_art': 'r.png', 'menu_music': 'b.ogg',
                               'featured': [{'stage': 'melee:battlefield'}, {'stage': 'ssb64:dreamland'}],
                               'sounds': {'hit': 'a.wav', 'melee:12034': 'b.ogg'}, 'fallbacks': {'v.mp4': ['v.jpg', 'a.wav']},
                               'costume': [{'targets': ['skin', 'clothing.top'], 'color': '#2F6BFF', 'mode': 'force', 'keep_shading': False, 'exclude': ['eye.*']}]})
        t = self.parse(f)
        self.assertEqual(t['background'], 'v.mp4')
        self.assertEqual(t['featured'], [{'stage': 'melee:battlefield'}, {'stage': 'ssb64:dreamland'}])
        self.assertEqual(t['sounds'], {'hit': 'a.wav', 'melee:12034': 'b.ogg'})
        self.assertEqual(t['fallbacks'], {'v.mp4': ['v.jpg', 'a.wav']})
        self.assertEqual(t['costume'], [{'targets': ['skin', 'clothing.top'], 'color': '#2f6bff', 'mode': 'force', 'keep_shading': False, 'exclude': ['eye.*']}])
        if SMSONG:
            self.assertTrue(self.c.engine_parse(os.path.join(d, 'theme.toml'))['ok'])
        st = self.c.theme(f)
        self.assertEqual(st['bg_kind'], 'video')
        self.assertTrue(all(x['used'] for x in st['files']))
        # emptied again: the tables go
        self.c.patch_theme(f, {'background': 'grid', 'random_art': '', 'menu_music': '', 'featured': [], 'sounds': {},
                               'fallbacks': {}, 'costume': []})
        self.assertEqual(self.parse(f), {'name': 'All', 'background': 'grid'})
        self.c.delete_file(f, 'v.mp4')
        self.assertFalse(os.path.exists(os.path.join(d, 'v.mp4')))

    def test_refusals(self):
        f = self.c.create_theme({'name': 'R'})['folder']
        before = self.text(f)
        for body in ({'background': 'sparkles'}, {'background': 'x.wav'},
                     {'featured': [{'stage': 'melee:fd', 'tracks': ['a.wav']}]}, {'songs': ['song:x']}, {'featured': [{'stage': 'n64:fd'}]},
                     {'sounds': {'boom': 'a.wav'}}, {'sounds': {'hit': 'song:x'}}, {'fallbacks': {'v.mp4': ['a.png', 'b.png']}},
                     {'costume': [{'targets': ['Skin!'], 'color': '#000000'}]}, {'costume': [{'targets': ['skin'], 'color': 'blue'}]},
                     {'costume': [{'targets': [], 'color': '#000000'}]}, {'menu_music': '../x.wav'}, {'name': ''}):
            with self.assertRaises(musictool.ApiError, msg=str(body)):
                self.c.patch_theme(f, body)
        self.assertEqual(self.text(f), before)   # (nothing landed)
        with self.assertRaises(musictool.ApiError):
            self.c.delete_file(f, 'theme.toml')

    @unittest.skipUnless(SMSONG, 'no smsong (build it: cmake --build build --target smsong)')
    def test_engine_refuses(self):
        f = self.c.create_theme({'name': 'E'})['folder']
        p = os.path.join(self.root, f, 'theme.toml')
        before = self.text(f)
        # text Python's TOML reader takes but the engine doesn't (an unknown key): never written
        with self.assertRaises(musictool.ApiError) as e:
            self.c.commit_theme(p, 'name = "E"\nbogus = "x"\n')
        self.assertIn('engine', str(e.exception))
        self.assertEqual(self.text(f), before)
        self.assertEqual([n for n in os.listdir(os.path.dirname(p)) if n.startswith('.')], [])   # (no temporary left)

    def test_comments_kept(self):
        f = self.c.create_theme({'name': 'C'})['folder']
        p = os.path.join(self.root, f, 'theme.toml')
        with open(p, 'w', encoding='utf-8') as fh:
            fh.write('# head comment\nname = "C"\nbackground = "night"   # the night preset\n\n# pink clothes\n[[costume]]\n'
                     'targets = ["clothing"]   # (only clothes)\ncolor = "#ff70c0"\n\n[[props]]\nkind = "sunglasses"\n')
        self.c.patch_theme(f, {'background': 'sunset', 'costume': [{'targets': ['clothing'], 'color': '#ff70c0', 'mode': 'natural'},
                                                                    {'targets': ['hair'], 'color': '#00ff00', 'mode': 'bold'}]})
        t = self.text(f)
        self.assertIn('# head comment', t)
        self.assertIn('background = "sunset"   # the night preset', t)
        self.assertIn('# pink clothes\n[[costume]]\ntargets = ["clothing"]   # (only clothes)', t)   # (the unchanged rule as written)
        self.assertIn('[[props]]\nkind = "sunglasses"', t)
        self.assertEqual(len(tomllib.loads(t)['costume']), 2)

    def test_songs_page_writes_checked(self):
        # the songs page's own path (write_theme) goes through the same engine check
        f = self.c.create_theme({'name': 'S'})['folder']
        self.c.write_theme(f, top={'menu_music': 'song:a'})
        self.assertEqual(self.parse(f)['menu_music'], 'song:a')

    def test_stage_music_keys_dropped(self):
        # the keys the engine reads and ignores since 2026-12-22 (`songs`, a featured stage's `tracks`, a [[song]] block's `stages`)
        # go on the next write, from either page; the rest stays as written
        f = self.c.create_theme({'name': 'Old'})['folder']
        d = os.path.join(self.root, f)
        open(os.path.join(d, 'a.wav'), 'wb').close()
        with open(os.path.join(d, 'theme.toml'), 'w', encoding='utf-8') as fh:
            fh.write('name = "Old"\nsongs = ["song:x", "a.wav"]\n\n[[featured]]   # first\nstage = "melee:battlefield"\ntracks = ["a.wav"]\n\n'
                     '[[song]]\nfile = "a.wav"\ntitle = "A"\nstages = ["melee:battlefield"]\n')
        if SMSONG:
            self.assertTrue(self.c.engine_parse(os.path.join(d, 'theme.toml'))['ok'])   # (the engine still reads it: ignored, not refused)
        self.c.patch_own(f, {'file': 'a.wav', 'title': 'A2', 'stages': ['melee:battlefield']})
        t = self.parse(f)
        self.assertEqual((t.get('songs'), t['featured'], t['song']), (None, [{'stage': 'melee:battlefield'}], [{'file': 'a.wav', 'title': 'A2'}]))
        self.assertIn('[[featured]]   # first', self.text(f))
        with self.assertRaises(musictool.ApiError):
            self.c.patch_theme(f, {'songs': ['a.wav']})
        self.c.patch_theme(f, {'featured': [{'stage': 'melee:battlefield'}, {'stage': 'ssb64:dreamland'}]})
        self.assertNotIn('tracks', self.text(f))

    def test_listed_themes(self):
        # the pages list the shipped themes only (a content-folder theme where its folder is a shipped one's); the others are named
        # in hidden_themes, never deleted; the API still edits them
        a = self.c.create_theme({'name': 'Mine'})['folder']
        os.makedirs(os.path.join(self.root, 'default'))
        with open(os.path.join(self.root, 'default', 'theme.toml'), 'w') as fh:
            fh.write('name = "Default (mine)"\nbackground = "night"\n')
        st = self.c.state()
        folders = [t['folder'] for t in st['themes']]
        self.assertNotIn(a, folders)
        self.assertIn('default', folders)
        self.assertIn('sample:default', folders)
        self.assertTrue(all(t['folder'] == 'default' or t['folder'].startswith(musictool.SAMPLE) for t in st['themes']))
        self.assertEqual(st['hidden_themes'], [a])
        self.assertTrue(os.path.isfile(os.path.join(self.root, a, 'theme.toml')))
        self.c.patch_theme(a, {'background': 'grid'})
        self.assertEqual(self.parse(a)['background'], 'grid')
        # a song's themes: the menu music only (the `songs` offer is gone)
        self.c.save_lib({'song': {'x': {'file': 'songs/x.wav'}}, 'track': {}})
        self.c.patch_song('x', {'themes': {a: {'include': True, 'menu': True}}})
        self.assertEqual((self.parse(a).get('songs'), self.parse(a)['menu_music']), (None, 'song:x'))
        s = next(x for x in self.c.state()['songs'] if x['id'] == 'x')
        self.assertEqual(s['themes']['default'], {'menu': False})

    def lib_text(self):
        with open(self.c.lib_path(), encoding='utf-8') as fh:
            return fh.read()

    def tone(self, rel, secs=2.0):
        """A silent 16-bit WAV of secs seconds (Python's wave module) at root/rel."""
        import wave
        p = os.path.join(self.root, rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with wave.open(p, 'wb') as w:
            w.setnchannels(1)
            w.setsampwidth(2)
            w.setframerate(8000)
            w.writeframes(b'\0\0' * int(8000 * secs))
        return p

    def test_song_end(self):
        # a library song's start and end (songs.toml), written as seconds, read back by the page's state
        self.tone('songs/tone.wav')
        self.c.save_lib({'song': {'tone': {'file': 'songs/tone.wav', 'title': 'Tone'}}, 'track': {}})
        self.c.patch_song('tone', {'start': '0:00.5', 'end': '1.75'})
        with open(self.c.lib_path(), 'rb') as fh:
            lib = tomllib.load(fh)
        self.assertEqual((lib['song']['tone']['start'], lib['song']['tone']['end']), (0.5, 1.75))
        s = next(x for x in self.c.state()['songs'] if x['id'] == 'tone')
        self.assertEqual((s['start'], s['end']), (0.5, 1.75))
        before = self.lib_text()
        for body in ({'end': '0.5'}, {'end': '0:00.2'}, {'start': '1.75'}, {'end': 'soon'}):   # (at or before the start; not a time)
            with self.assertRaises(musictool.ApiError, msg=str(body)):
                self.c.patch_song('tone', body)
        if SMSONG:   # past the file (2 s): the engine's check (smsong parse --lib) refuses it at its line
            with self.assertRaises(musictool.ApiError) as e:
                self.c.patch_song('tone', {'end': '2.5'})
            self.assertIn('past the end', str(e.exception))
            self.assertIn('line', str(e.exception))
        self.assertEqual(self.lib_text(), before)   # (nothing landed)
        self.assertEqual([n for n in os.listdir(self.root) if n.startswith('.songs')], [])   # (no temporary left)
        self.c.patch_song('tone', {'end': ''})   # cleared: to the file's end again
        with open(self.c.lib_path(), 'rb') as fh:
            self.assertNotIn('end', tomllib.load(fh)['song']['tone'])
        # a theme's own file: its [[song]] block, checked by smsong parse (the end against the file next to it)
        f = self.c.create_theme({'name': 'End'})['folder']
        self.tone(os.path.join(f, 'menu.wav'))
        self.c.write_theme(f, top={'menu_music': 'menu.wav'})
        self.c.patch_own(f, {'file': 'menu.wav', 'start': '0.25', 'end': '1.5'})
        self.assertEqual(self.parse(f)['song'], [{'file': 'menu.wav', 'start': 0.25, 'end': 1.5}])
        own = self.c.own_songs(self.c.theme(f))   # (a content-folder theme: not listed, still edited)
        self.assertEqual((own[0]['start'], own[0]['end']), (0.25, 1.5))
        before = self.text(f)
        with self.assertRaises(musictool.ApiError):
            self.c.patch_own(f, {'file': 'menu.wav', 'end': '0.1'})
        if SMSONG:
            with self.assertRaises(musictool.ApiError) as e:
                self.c.patch_own(f, {'file': 'menu.wav', 'end': '3'})
            self.assertIn('past the end', str(e.exception))
            # and the engine alone: an end before its start, at its line
            p = os.path.join(self.root, f, 'theme.toml')
            with self.assertRaises(musictool.ApiError) as e:
                self.c.commit_theme(p, 'name = "End"\nmenu_music = "menu.wav"\n\n[[song]]\nfile = "menu.wav"\nstart = 1\nend = 0.5\n')
            self.assertIn('line 7', str(e.exception))
        self.assertEqual(self.text(f), before)

    def test_retired_victory_key_dropped(self):
        # a theme.toml still carrying the retired `victory` key loses it on the next write
        f = self.c.create_theme({'name': 'V'})['folder']
        p = os.path.join(self.root, f, 'theme.toml')
        with open(p, 'a') as fh:
            fh.write('victory = ["song:a"]\n')
        self.assertNotIn('victory', self.c.theme(f))
        self.c.write_theme(f, top={'menu_music': 'song:a'})
        self.assertNotIn('victory', self.parse(f))

    @unittest.skipUnless(FF, 'no ffmpeg')
    def test_uploads(self):
        src = os.path.join(TMP, 'in')
        os.makedirs(src, exist_ok=True)
        ffmpeg('-f', 'lavfi', '-i', 'testsrc2=s=640x360:r=25', '-f', 'lavfi', '-i', 'sine=f=440:d=2', '-t', '2', '-c:v', 'mpeg4', '-c:a', 'mp2', os.path.join(src, 'clip.avi'))
        ffmpeg('-f', 'lavfi', '-i', 'testsrc2=s=200x100:r=10', '-t', '1', os.path.join(src, 'anim.gif'))
        ffmpeg('-f', 'lavfi', '-i', 'testsrc2=s=2400x1200', '-frames:v', '1', os.path.join(src, 'big.bmp'))
        ffmpeg('-f', 'lavfi', '-i', 'sine=f=440:d=1', os.path.join(src, 's.flac'))
        f = self.c.create_theme({'name': 'U'})['folder']
        def rd(n):
            with open(os.path.join(src, n), 'rb') as fh:
                return fh.read()
        r = self.c.upload(f, 'background', 'clip.avi', rd('clip.avi'))
        self.assertEqual((r['file'], r['still']), ('clip.mp4', 'clip.jpg'))
        t = self.parse(f)
        self.assertEqual(t['background'], 'clip.mp4')
        self.assertEqual(t['fallbacks']['clip.mp4'], ['clip.jpg'])
        info = self.c.probe(os.path.join(self.root, f, 'clip.mp4'))
        self.assertEqual([s['codec_name'] for s in info['streams']], ['h264'])   # (muted)
        r = self.c.upload(f, 'random_art', 'anim.gif', rd('anim.gif'))
        self.assertEqual(self.parse(f)['random_art'], 'anim.mp4')
        r = self.c.upload(f, 'still', 'big.bmp', rd('big.bmp'))
        self.assertTrue(r['file'].endswith('.png'))
        self.assertLessEqual(max(musictool.image_size(os.path.join(self.root, f, r['file']))), 1920)
        r = self.c.upload(f, 'clip', 's.flac', rd('s.flac'))
        self.assertEqual(r['file'], 's.mp3')
        r = self.c.upload(f, 'clip', 'clip.avi', rd('clip.avi'))   # (a video: H.264 + AAC, its still and sound as fallbacks)
        self.assertEqual(r['file'], 'clip_2.mp4')
        self.assertEqual(self.parse(f)['fallbacks']['clip_2.mp4'], [r['still'], r['sound']])
        self.assertTrue(self.c.thumb(f, 'clip.mp4')[:3] == b'\xff\xd8\xff')
        if SMSONG:
            self.assertEqual(subprocess.run([SMSONG, 'check', self.root], capture_output=True).returncode, 0)


@unittest.skipUnless(FF, 'no ffmpeg')
class ClipTest(unittest.TestCase):
    """The in and out points of an import, and the re-export of a theme's file: ffmpeg cuts the range out of the written
    file, re-encoded, frame-accurately (not snapped to a keyframe)."""
    FPS = 25

    @classmethod
    def setUpClass(cls):
        cls.src = os.path.join(TMP, 'clipsrc')
        os.makedirs(cls.src, exist_ok=True)
        # 4 s whose brightness counts the frames (frame n: luma 2n), a keyframe only every 2 s, and a tone
        ffmpeg('-f', 'lavfi', '-i', "nullsrc=s=64x64:r=%d,geq=lum='2*N':cb=128:cr=128" % cls.FPS, '-f', 'lavfi', '-i', 'sine=f=440:d=4',
               '-t', '4', '-c:v', 'libx264', '-g', '50', '-keyint_min', '50', '-sc_threshold', '0', '-pix_fmt', 'yuv420p', '-c:a', 'aac',
               os.path.join(cls.src, 'count.mp4'))
        ffmpeg('-f', 'lavfi', '-i', 'sine=f=330:d=4', os.path.join(cls.src, 'tone.wav'))
        ffmpeg('-f', 'lavfi', '-i', 'sine=f=330:d=4', '-c:a', 'libmp3lame', os.path.join(cls.src, 'tone.mp3'))

    def setUp(self):
        self.root = tempfile.mkdtemp(dir=TMP)
        self.c = musictool.Content(self.root, None, None, SMSONG)
        self.f = self.c.create_theme({'name': 'Clips'})['folder']
        self.base = os.path.join(self.root, self.f)

    def rd(self, n):
        with open(os.path.join(self.src, n), 'rb') as fh:
            return fh.read()

    def dur(self, p):
        return self.c.duration(p)

    def first_luma(self, p):
        """The mean luma (Y as coded, not range-converted) of a video's (or an image's) first frame, scaled to 64x64."""
        r = subprocess.run([musictool.FFMPEG['ffmpeg'], '-v', 'error', '-i', p, '-frames:v', '1', '-vf', 'scale=64:64', '-f', 'rawvideo',
                            '-pix_fmt', 'yuv420p', '-'], capture_output=True, check=True)
        y = r.stdout[:64 * 64]
        return sum(y) / max(1, len(y))

    def parse(self):
        with open(os.path.join(self.base, 'theme.toml'), 'rb') as fh:
            return tomllib.load(fh)

    def test_range_parsing(self):
        def cr(a, b):
            return musictool.themeedit.clip_range(a, b, musictool)
        self.assertIsNone(cr('', ''))
        self.assertEqual(cr('1:02.5', '70'), (62.5, 70.0))
        self.assertEqual(cr('', '3'), (0.0, 3.0))
        self.assertEqual(cr('2', ''), (2.0, None))
        for a, b in (('3', '2'), ('2', '2.05'), ('x', '3')):
            with self.assertRaises(musictool.ApiError):
                cr(a, b)

    def test_video_import_cut(self):
        frame = 1.0 / self.FPS
        r = self.c.upload(self.f, 'clip', 'count.mp4', self.rd('count.mp4'), (1.0, 2.5))   # (a video)
        out = os.path.join(self.base, r['file'])
        self.assertAlmostEqual(self.dur(out), 1.5, delta=2 * frame)
        # the first frame is frame 25 (luma 50), not the keyframe before it (frame 0, luma 0)
        self.assertAlmostEqual(self.first_luma(out), 2 * 25, delta=3)
        self.assertTrue(any('clipped' in n for n in r['notes']))
        # its fallbacks come from the cut: the sound as long, the still its first frame
        self.assertAlmostEqual(self.dur(os.path.join(self.base, r['sound'])), 1.5, delta=0.1)
        self.assertAlmostEqual(self.first_luma(os.path.join(self.base, r['still'])), (50 - 16) * 255 / 219, delta=4)   # (a full-range JPEG)
        self.assertEqual(self.parse()['fallbacks'][r['file']], [r['still'], r['sound']])
        # a background (muted) from 3 s to the end
        r = self.c.upload(self.f, 'background', 'count.mp4', self.rd('count.mp4'), (3.0, None))
        out = os.path.join(self.base, r['file'])
        self.assertAlmostEqual(self.dur(out), 1.0, delta=2 * frame)
        self.assertAlmostEqual(self.first_luma(out), 2 * 75, delta=3)
        self.assertEqual([s['codec_type'] for s in self.c.probe(out)['streams']], ['video'])
        self.assertEqual(self.parse()['background'], r['file'])

    def test_sound_import_cut(self):
        r = self.c.upload(self.f, 'audio', 'tone.wav', self.rd('tone.wav'), (0.5, 1.75))
        self.assertTrue(r['file'].endswith('.wav'))
        self.assertAlmostEqual(self.dur(os.path.join(self.base, r['file'])), 1.25, delta=0.01)
        r = self.c.upload(self.f, 'clip', 'tone.mp3', self.rd('tone.mp3'), (1.0, 3.0))
        self.assertAlmostEqual(self.dur(os.path.join(self.base, r['file'])), 2.0, delta=0.08)
        # the songs page: a music video's sound, cut
        s = self.c.add_song_audio('', 'count.mp4', self.rd('count.mp4'), (0.4, 2.4))
        self.assertAlmostEqual(self.dur(os.path.join(self.root, s['file'])), 2.0, delta=0.08)

    def test_codecs(self):
        # kept only as H.264 8-bit 4:2:0 within the role's size; VP9 (or HEVC, AV1) and a larger H.264 become H.264 that fits
        ffmpeg('-f', 'lavfi', '-i', 'testsrc=s=64x64:r=25', '-t', '1', '-c:v', 'libvpx-vp9', os.path.join(TMP, 'vp9.webm'))
        ffmpeg('-f', 'lavfi', '-i', 'testsrc=s=1280x720:r=25', '-t', '1', '-c:v', 'libx264', '-pix_fmt', 'yuv420p', os.path.join(TMP, 'big.mp4'))
        def vstream(fn):
            return [x for x in self.c.probe(os.path.join(self.base, fn))['streams'] if x['codec_type'] == 'video'][0]
        with open(os.path.join(TMP, 'vp9.webm'), 'rb') as fh:
            r = self.c.upload(self.f, 'background', 'vp9.webm', fh.read())
        self.assertTrue(r['file'].endswith('.mp4'))
        self.assertEqual(vstream(r['file'])['codec_name'], 'h264')
        with open(os.path.join(TMP, 'big.mp4'), 'rb') as fh:
            r = self.c.upload(self.f, 'random_art', 'big.mp4', fh.read())
        v = vstream(r['file'])
        self.assertEqual((v['codec_name'], int(v['width']), int(v['height'])), ('h264', 640, 360))
        r = self.c.upload(self.f, 'clip', 'count.mp4', self.rd('count.mp4'))
        self.assertTrue(any('kept as it is' in n for n in r['notes']))

    def test_reexport(self):
        frame = 1.0 / self.FPS
        r = self.c.upload(self.f, 'clip', 'count.mp4', self.rd('count.mp4'))   # (kept as it is: the engine plays it)
        old = r['file']
        self.c.patch_theme(self.f, {'menu_music': old})
        r = self.c.clip_file(self.f, {'file': old, 'start': '0:02', 'end': '3.2'})
        new = r['file']
        self.assertNotEqual(new, old)
        out = os.path.join(self.base, new)
        self.assertAlmostEqual(self.dur(out), 1.2, delta=2 * frame)
        self.assertAlmostEqual(self.first_luma(out), 2 * 50, delta=3)
        t = self.parse()
        self.assertEqual(t['menu_music'], new)
        self.assertNotIn(old, t['fallbacks'])
        self.assertEqual(t['fallbacks'][new], [r['still'], r['sound']])
        self.assertTrue(os.path.isfile(os.path.join(self.base, old)))   # (kept, unused: Files deletes it)
        files = {x['path']: x['used'] for x in self.c.theme(self.f)['files']}
        self.assertFalse(files[old])
        self.c.delete_file(self.f, old)
        # a background keeps its role: muted, and the key swapped
        r = self.c.upload(self.f, 'background', 'count.mp4', self.rd('count.mp4'))
        r2 = self.c.clip_file(self.f, {'file': r['file'], 'start': 1, 'end': 2})
        self.assertEqual(self.parse()['background'], r2['file'])
        self.assertEqual([s['codec_type'] for s in self.c.probe(os.path.join(self.base, r2['file']))['streams']], ['video'])
        with self.assertRaises(musictool.ApiError):
            self.c.clip_file(self.f, {'file': r2['file']})   # (no range)
        if SMSONG:
            self.assertTrue(self.c.engine_parse(os.path.join(self.base, 'theme.toml'))['ok'])


class PoolTest(unittest.TestCase):
    """The music page (musicpool.py; FRONTEND §3.12 "Music (2026-12-23)"): its playlist writes (playlist.toml, checked by smsong parse
    --playlist), an old songs.toml's pool keys kept as written and meaning nothing, and its numbers against the engine's (smsong pool:
    party_music_pool) and the rule written out (musicpool.chances) for every stage, with an empty playlist and with songs on it."""
    WAV = b'RIFF$\x00\x00\x00WAVEfmt \x10\x00\x00\x00\x01\x00\x01\x00\x44\xac\x00\x00\x88\x58\x01\x00\x02\x00\x10\x00data\x00\x00\x00\x00'
    LIB = ('version = 1\n\n[song.alpha]\nfile = "songs/alpha.wav"\ntitle = "Alpha"\nstages = ["melee:battlefield"]\nweight = 3\nday = false\n\n'
           '[song.beta]\nfile = "songs/beta.wav"\ntitle = "Beta"\nstages = ["melee:battlefield", "melee:finaldest"]\n\n'
           '[song.gamma]\nfile = "songs/gamma.wav"\ntitle = "Gamma"\n')

    def setUp(self):
        self.root = tempfile.mkdtemp(dir=TMP)
        os.makedirs(os.path.join(self.root, 'songs'))
        for n in ('alpha', 'beta', 'gamma'):
            with open(os.path.join(self.root, 'songs', n + '.wav'), 'wb') as f:
                f.write(self.WAV)
        with open(os.path.join(self.root, 'songs.toml'), 'w') as f:
            f.write(self.LIB)
        self.gs = os.path.join(self.root, 'game_songs.toml')
        shutil.copy(os.path.join(musictool.REPO, 'data', 'music', 'game_songs.toml'), self.gs)
        self.c = musictool.Content(self.root, os.path.join(musictool.REPO, 'data', 'picks.toml'), None, SMSONG)
        self.c.game_songs = self.gs

    def lib(self):
        with open(os.path.join(self.root, 'songs.toml'), 'rb') as f:
            return tomllib.load(f)['song']

    def written(self):
        with open(os.path.join(self.root, 'playlist.toml'), 'rb') as f:
            return tomllib.load(f)['night']

    def test_playlist_writes(self):
        self.assertEqual(self.c.load_playlist(), [])
        self.c.put_playlist({'night': ['beta', 'alpha']})
        self.assertEqual(self.written(), ['beta', 'alpha'])
        self.c.put_playlist({'night': ['alpha', 'gamma', 'beta']})   # (reordered, one added)
        self.assertEqual(self.c.load_playlist(), ['alpha', 'gamma', 'beta'])
        for bad in ({'night': ['alpha', 'alpha']}, {'night': ['nope']}, {'night': 'alpha'}, {'night': ['a b']}, {'night': ['s%d' % i for i in range(33)]}):
            with self.assertRaises(musictool.ApiError):
                self.c.put_playlist(bad)
        self.assertEqual(self.written(), ['alpha', 'gamma', 'beta'], 'a refused write leaves the file as it was')
        if SMSONG:
            r = subprocess.run([SMSONG, 'parse', '--playlist', os.path.join(self.root, 'playlist.toml')], capture_output=True, text=True)
            self.assertIn('"night": ["alpha", "gamma", "beta"]', r.stdout)
        self.c.delete_song('gamma')   # (a song leaving the library leaves the playlist)
        self.assertEqual(self.written(), ['alpha', 'beta'])
        self.c.put_playlist({'night': []})
        self.assertEqual(self.written(), [])

    def test_old_keys_kept(self):
        """songs.toml's pool keys of 2026-12-22 (stages, weight, day, night) are written back as they were (the engine ignores them);
        the songs page no longer edits a song's stages."""
        self.c.patch_song('beta', {'artist': 'B', 'stages': ['melee:pstadium']})
        lib = self.lib()
        self.assertEqual((lib['alpha']['weight'], lib['alpha']['day'], lib['alpha']['stages']), (3, False, ['melee:battlefield']))
        self.assertEqual((lib['beta']['artist'], lib['beta']['stages']), ('B', ['melee:battlefield', 'melee:finaldest']))
        st = self.c.state()
        self.assertNotIn('stages', st['songs'][0])
        self.c.put_playlist({'night': ['beta']})
        self.assertEqual({x['id']: x['night'] for x in self.c.state()['songs']}, {'alpha': False, 'beta': True, 'gamma': False})

    def pool(self):
        if not SMSONG:
            self.skipTest('smsong not built')
        try:
            return self.c.pool()
        except musictool.ApiError as e:   # (no game data on this machine: no stages to show)
            self.skipTest('smsong pool: %s' % e)

    def check_engine(self, d):
        """The page's numbers are smsong's, and the rule written out in musicpool.chances gives the same for every stage."""
        n = len(d['playlist'])
        for s in d['stages']:
            game = [c for c in s['candidates'] if c['kind'] in ('game', 'own')]
            picks = [c for c in s['candidates'] if c['kind'] == 'pick']
            play = [c for c in s['candidates'] if c['kind'] not in ('game', 'own', 'pick')]
            self.assertEqual(len(play), n, '%s:%s: the playlist at night' % (s['game'], s['id']))
            self.assertEqual(s['candidates'][:len(game)], game, 'the game\'s first')
            self.assertTrue(all(c['ref'].startswith(s['game'] + ':') for c in picks), 'the stage\'s own game\'s picks only')
            shares = [c['share'] for c in game]
            for mode in ('day', 'night'):
                want = musicpool.chances(shares, n, mode == 'night', len(picks))
                got = [c[mode + '_ppm'] for c in game] + [c[mode + '_ppm'] for c in (play if mode == 'night' else picks)]
                self.assertEqual(got, want, '%s:%s %s' % (s['game'], s['id'], mode))
                self.assertTrue(999000 <= sum(got) <= 1000000)
            self.assertTrue(all(c['day_ppm'] == 0 for c in play), 'no playlist song by day')
            self.assertTrue(all(c['night_ppm'] == 0 for c in picks), 'no picked track at night')

    def test_matches_engine(self):
        d = self.pool()
        bf = [s for s in d['stages'] if (s['game'], s['id']) == ('melee', 'battle')]
        if not bf:
            self.skipTest('no Melee Battlefield on offer here')
        self.assertEqual(d['playlist'], [])
        self.check_engine(d)
        # an empty playlist: the game's alone at night (Melee's 88 / 12; the songs' old `stages` mean nothing); by day half of it,
        # the other half Melee's picked tracks (data/picks.toml [melee].tracks), each as likely
        with open(os.path.join(musictool.REPO, 'data', 'picks.toml'), 'rb') as f:
            mpicks = ['melee:' + t for t in tomllib.load(f)['melee']['tracks']]
        cands = bf[0]['candidates']
        refs = [(c['kind'], c['ref'], c['share'], c['day_ppm'], c['night_ppm']) for c in cands if c['kind'] == 'game']
        self.assertEqual(sorted(refs), [('game', 'hyaku', 120, 60000, 120000), ('game', 'sp_zako', 880, 440000, 880000)])
        self.assertEqual([c['ref'] for c in cands if c['kind'] == 'pick'], mpicks)
        self.assertTrue(all(c['day_ppm'] == 500000 // len(mpicks) for c in cands if c['kind'] == 'pick'))
        self.c.put_playlist({'night': ['gamma', 'alpha']})
        d = self.pool()
        self.assertEqual(d['playlist'], ['song:gamma', 'song:alpha'])
        self.assertEqual(d['night'], ['gamma', 'alpha'])
        self.check_engine(d)
        bf = [s for s in d['stages'] if (s['game'], s['id']) == ('melee', 'battle')][0]
        night = {c['ref']: c['night_ppm'] for c in bf['candidates'] if c['kind'] != 'pick'}
        self.assertEqual(night, {'sp_zako': 440000, 'hyaku': 60000, 'song:gamma': 250000, 'song:alpha': 250000})
        day = {c['ref']: c['day_ppm'] for c in bf['candidates'] if c['kind'] != 'pick'}
        self.assertEqual(day, {'sp_zako': 440000, 'hyaku': 60000, 'song:gamma': 0, 'song:alpha': 0})

    def test_one_pool_and_weird_stages(self):
        """No theme to choose (every normal theme draws alike), and the weird themes' set stages apart, read from the shipped
        theme.toml files (their `stage`, `stage_alt` and `music`)."""
        d = self.pool()
        self.assertNotIn('themes', d)
        weird = {w['folder']: w for w in d['weird']}
        shipped = {}
        for folder in sorted(set(musictool.Content.scan_themes(musictool.SAMPLES)) | set(musictool.Content.scan_themes(musictool.SAMPLES_NIGHT))):   # (data/themes' and the night pack's)
            base = musictool.SAMPLES if os.path.isdir(os.path.join(musictool.SAMPLES, folder)) else musictool.SAMPLES_NIGHT
            with open(os.path.join(base, folder, 'theme.toml'), 'rb') as f:
                t = tomllib.load(f)
            if t.get('stage') and t.get('music'):
                shipped[musictool.SAMPLE + folder] = t
        self.assertEqual(set(weird), set(shipped))
        for k, t in shipped.items():
            self.assertEqual(weird[k]['stages'], [t['stage']] + t.get('stage_alt', []))
            self.assertEqual([s['ref'] for s in weird[k]['songs']], t['music'])


if __name__ == '__main__':
    try:
        unittest.main(verbosity=2)
    finally:
        shutil.rmtree(TMP, ignore_errors=True)
