#!/usr/bin/env python3
"""import_victory_songs.py — the victory screen's songs from a folder of your own files (FRONTEND §3.10 "The default and its songs").

    python3 tools/music/import_victory_songs.py FOLDER [--content DIR] [--prefix victory] [--dry-run]

Every audio or video file in FOLDER (anything ffmpeg reads: .mkv, .webm, .mp4, .opus, .mp3, ...) becomes a song of the song library
(songs.toml in the user content folder, FRONTEND §3.12 "Song metadata"), id `<prefix>_<file name>`: its first audio stream converted to a
stereo MP3 (songs/<id>.mp3) the way the music tool converts an upload (musictool.py convert_audio), its art a frame of the video (or the
<name>.jpg beside it). The night victory screen's default variation, the wire close-up, plays one of the songs whose id starts
`victory_` per match (data_night/victory/night/variations.toml: `jingle = "song:victory_*"`; nightvar.h).

The credits (FRONTEND §3.21): where a `<name>.info.json` lies beside a file (a video page's metadata), its title, artist (else its
uploader) and page URL become the song's title, artist, `url` and `credit` line, so the now-playing card names them while the song plays.
Without one the title is the file's name and, when the name is an 11-character video id, the url is that video's page. Everything goes into
the content folder, never into the repository. Running it again updates the songs it made (the same ids) and keeps the rest of the library.
Nothing is played.
"""
import argparse
import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import musictool  # noqa: E402  (the music tool's content folder: conversion, art, songs.toml)

MEDIA_EXT = ('.mkv', '.webm', '.mp4', '.m4a', '.mov', '.opus', '.ogg', '.mp3', '.wav', '.flac', '.aac')
VIDEO_ID = re.compile(r'[A-Za-z0-9_-]{11}')


def info_for(folder, stem):
    """The .info.json beside the file (its own name), {} without one."""
    p = os.path.join(folder, stem + '.info.json')
    try:
        with open(p, encoding='utf-8') as f:
            d = json.load(f)
        return d if isinstance(d, dict) else {}
    except (OSError, ValueError):
        return {}


def credit_fields(stem, info):
    """(title, artist, url, credit line) for the song: from the metadata where there is some."""
    title = info.get('track') or info.get('title') or stem
    uploader = info.get('uploader') or info.get('channel') or ''
    artist = info.get('artist') or info.get('creator') or ''   # (an uploader isn't the artist: it goes in the credit line)
    url = info.get('webpage_url') or ''
    if not url and VIDEO_ID.fullmatch(stem):
        url = 'https://www.youtube.com/watch?v=%s' % stem
    if not url.startswith(('http://', 'https://')):
        url = ''
    credit = 'Uploaded by %s' % uploader if uploader else ''
    lic = info.get('license')
    if lic:
        credit = (credit + '; ' if credit else '') + 'licence: %s' % lic
    return (musictool.cut_utf8(title), musictool.cut_utf8(artist), url[:199],
            musictool.cut_utf8(credit, 111))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('folder', help='the folder holding the songs (audio or video files, optional <name>.info.json beside each)')
    ap.add_argument('--content', default=None, help='the user content folder (default: where the app reads themes, as musictool.py)')
    ap.add_argument('--prefix', default='victory', help='the songs\' id prefix (default victory: the wire close-up plays song:victory_*)')
    ap.add_argument('--smsong', default=None, help='the engine helper that checks songs.toml (default build-fe/smsong when built)')
    ap.add_argument('--dry-run', action='store_true', help='say what would be imported, write nothing')
    args = ap.parse_args()

    folder = os.path.abspath(args.folder)
    if not os.path.isdir(folder):
        sys.exit('%s: not a folder' % folder)
    if not re.fullmatch(r'[a-z0-9_]{1,20}', args.prefix):
        sys.exit('--prefix: lower-case letters, digits and _ (20 at most)')
    if not (musictool.FFMPEG['ffmpeg'] and musictool.FFMPEG['ffprobe']):
        sys.exit('ffmpeg and ffprobe are needed on PATH (the songs are converted to MP3)')
    content = musictool.Content(args.content or musictool.default_content(), None, None, args.smsong or musictool.find_smsong())
    files = sorted(f for f in os.listdir(folder)
                   if os.path.splitext(f)[1].lower() in MEDIA_EXT and not f.startswith('.') and os.path.isfile(os.path.join(folder, f)))
    if not files:
        sys.exit('%s: no audio or video files' % folder)
    print('content folder: %s' % content.root)
    done = []
    for name in files:
        stem = os.path.splitext(name)[0]
        sid = '%s_%s' % (args.prefix, musictool.slug(stem, set()))[:40]
        info = info_for(folder, stem)
        title, artist, url, credit = credit_fields(stem, info)
        print('%s -> song:%s  "%s" / "%s"%s%s' % (name, sid, title, artist or '-', '  ' + url if url else '',
                                                  '' if info else '  (no .info.json: title from the file name)'))
        if args.dry_run:
            continue
        with open(os.path.join(folder, name), 'rb') as f:
            data = f.read()
        try:
            r = content.add_song_audio(sid, name, data)
        except musictool.ApiError as e:
            print('  FAILED: %s' % e)
            continue
        lib = content.load_lib()
        s = lib['song'][sid]
        s['title'], s['artist'] = title, artist
        for k, v in (('url', url), ('credit', credit)):
            if v:
                s[k] = v
            else:
                s.pop(k, None)
        jpg = os.path.join(folder, stem + '.jpg')
        if not s.get('art') and os.path.isfile(jpg):   # (no frame from the file: the picture beside it)
            with open(jpg, 'rb') as f:
                s['art'] = content.save_art('songs/%s' % sid, stem + '.jpg', f.read())
        content.save_lib(lib)
        lo = (r.get('loudness') or {})
        print('  %s (%s)%s' % (r['file'], 'art ' + s['art'] if s.get('art') else 'no art',
                               '  loudness %.1f dB, %.0f s' % (lo.get('loudness_db', 0), lo.get('seconds', 0)) if lo and not lo.get('error') else ''))
        done.append(sid)
    if not args.dry_run:
        print('%d song(s) in %s; the wire close-up plays one per match (song:%s_*)' % (len(done), content.lib_path(), args.prefix))


if __name__ == '__main__':
    main()
