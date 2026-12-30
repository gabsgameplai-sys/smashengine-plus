#!/usr/bin/env python3
"""dmca_import.py: fills the Downward Spiral DMCA theme's media folder from the player's own files.

    python3 tools/themes/dmca_import.py SRC [--out DIR] [--force]

SRC is a folder holding images/ and music/. DIR defaults to data_night/themes/downward_spiral_dmca/media (gitignored: nothing converted
here is ever committed). Python 3 standard library plus the ffmpeg and ffprobe binaries. Idempotent: a finished output is kept
(--force redoes everything).

  images/  every .png .jpg .jpeg .webp .avif in SRC/images is taken (add more any time and run it again), so the owner's own
           pictures join the ones that fall into the spiral. Each becomes img/<name>.png: letterbox bars, plain margins and stray
           screenshot edges trimmed (theme_media.trim_box), the long side at most 640 px (a headline stays legible when its picture is
           big on screen), transparency kept. The name is the file's, lower case, letters and digits only.
  music/   the two songs below, audio only, Ogg Vorbis, no tags (a video's picture is dropped before the encoder).
"""
import argparse
import collections
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from theme_media import import_picture, music_to_ogg, video_art  # noqa: E402

MAX_SIDE = 640
EXT = (".png", ".jpg", ".jpeg", ".webp", ".avif")

# output name -> (source file, title, artist). Titles and artists are from the .info.json beside each file: "DMCA" is /v/ the
# Musical IV (uploaded by Lo-Ping; the video credits "Written by Anon, edited and sung by kiwimannen"), "Dust Devil" is
# D-Code's, the [adult swim] 2001 theme (uploaded by Cartoon Central, whose title names D-Code).
MUSIC = collections.OrderedDict([
    ("dmca", ("qvM6Mg0VtO0.mkv", "DMCA", "Lo-Ping — /v/ the Musical IV")),
    ("dust_devil", ("enjV3AR5Wag.webm", "Dust Devil", "D-Code — [adult swim], 2001")),
])


def clean_name(fn):
    stem = os.path.splitext(fn)[0].lower()
    out, last = [], "_"
    for ch in stem:
        c = ch if ch.isascii() and ch.isalnum() else "_"
        if c == "_" and last == "_":
            continue
        out.append(c)
        last = c
    return "".join(out).strip("_") or "picture"


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("src", help="the folder with images/ and music/")
    ap.add_argument("--out", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "data_night", "themes",
                                                  "downward_spiral_dmca", "media"))
    ap.add_argument("--force", action="store_true", help="redo outputs that exist")
    a = ap.parse_args()
    out = os.path.abspath(a.out)
    if not os.path.isdir(a.src):
        sys.exit("not a folder: " + a.src)
    missing, taken = [], set()
    imgdir = os.path.join(a.src, "images")
    os.makedirs(os.path.join(out, "img"), exist_ok=True)
    files = sorted(f for f in os.listdir(imgdir) if f.lower().endswith(EXT)) if os.path.isdir(imgdir) else []
    if not files:
        missing.append("images/ (no pictures)")
    for fn in files:
        name = clean_name(fn)
        k = name
        n = 2
        while k in taken:
            k, n = "%s_%d" % (name, n), n + 1
        taken.add(k)
        op = os.path.join(out, "img", k + ".png")
        if os.path.exists(op) and not a.force:
            continue
        try:
            src_sz, kept, final = import_picture(os.path.join(imgdir, fn), op, MAX_SIDE)
            print("img %-40s %4dx%-4d -> trimmed %4dx%-4d -> %3dx%d" % (k[:40], src_sz[0], src_sz[1], kept[0], kept[1], final[0], final[1]))
        except RuntimeError as e:
            missing.append("images/%s (unreadable: %s)" % (fn, str(e)[:80]))
    os.makedirs(os.path.join(out, "music"), exist_ok=True)
    for name, (fn, _t, _a) in MUSIC.items():
        sp = os.path.join(a.src, "music", fn)
        op = os.path.join(out, "music", name + ".ogg")
        if not os.path.exists(sp):
            missing.append("music/" + fn)
            continue
        # the song's album art (theme.toml's [[song]] art): a frame of its video, when the download is one
        ap_ = os.path.join(out, "img", "song_" + name + ".jpg")
        if (not os.path.exists(ap_) or a.force) and os.path.exists(sp):
            os.makedirs(os.path.dirname(ap_), exist_ok=True)
            try:
                if video_art(sp, ap_):
                    print("art %s" % name)
            except RuntimeError as e:
                missing.append("music/%s art (%s)" % (fn, str(e)[:80]))
        if os.path.exists(op) and not a.force:
            continue
        try:
            music_to_ogg(sp, op)
            print("music %s (%.1f MB)" % (name, os.path.getsize(op) / 1e6))
        except RuntimeError as e:
            missing.append("music/%s (unreadable: %s)" % (fn, str(e)[:80]))
    if missing:
        print("\nskipped:")
        for m in missing:
            print("  " + m)


if __name__ == "__main__":
    main()
