#!/usr/bin/env python3
"""menu_music_import.py: writes the shell's own songs (data/menu_music.txt) from the player's own files.

    python3 tools/themes/menu_music_import.py SRC [--out DIR] [--force]

SRC is the folder holding the player's song files (the names in SONGS below). DIR defaults to data/menu_music (gitignored: nothing
converted here is ever committed). Each song becomes audio-only Ogg Vorbis (stereo, 48 kHz, no tags or chapters), levelled to the
-20 dBFS in au_clip.h's loudness measure (the peak held under -1 dBFS), so the four songs sit together and, as heard through the app,
beside the games' own menu tracks (tuned by rendering both: the games' tracks come out near -26.5 dBFS, a song at -18 near -24.7). A file SRC lacks is listed at the end and skipped; the app then plays the rest.
Each song's album art goes beside it, <name>.jpg (launcher.ogg: launcher.jpg; engine/frontend/app/shellsong.h), a frame of the source
video picked as the themes' song art is (theme_media.video_art); a source without a picture stream gets none (the display keeps its
placeholder).
Idempotent: a finished output (song or art) is kept (--force redoes it). Python 3 standard library plus the ffmpeg and ffprobe binaries.
"""
import argparse
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from theme_media import music_to_ogg, video_art  # noqa: E402
from mlg_import import decode_pcm, frame_power, loudness_db, peak_of  # noqa: E402  (the same measure au_clip_loudness makes)

TARGET_DB = -20.0   # 2 dB under au_clip.h's AU_CLIP_TARGET_DB (the games' tracks reach that, then the music bus)
PEAK_CEILING = 0.89  # AU_CLIP_PEAK_CEILING

# output name -> (source file, what it is[, seconds cut from its start]). The names are the ones data/menu_music.txt lists.
SONGS = [
    ("launcher.ogg", "ufQ1t81Kdjw.mkv", "Project M 3.02 launcher music (the main song)"),
    ("steel_plant.ogg", "iHhBt5d_pzk.mkv", "Steel Plant bump"),
    ("tubes.ogg", "sK-OstmTAqs.mkv", "A Series of Tubes bump"),
    ("try_it.ogg", "Wvlm4fc8Hks.mkv", "We'd Like To See You Try bump"),
    ("door.ogg", "N1F3VOhpJvE.mkv", "day song"),
    ("awakening.ogg", "PWmAxDSJ3qA.webm", "day song", 2.0),   # (its first 2 s are a slow fade in)
]


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("src")
    ap.add_argument("--out", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "data", "menu_music"))
    ap.add_argument("--force", action="store_true")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    missing = []
    for name, fn, what, *cut in SONGS:
        start = cut[0] if cut else 0.0
        sp, op = os.path.join(a.src, fn), os.path.join(a.out, name)
        if not os.path.exists(sp):
            missing.append(fn)
            continue
        art = os.path.splitext(op)[0] + ".jpg"
        if not os.path.exists(art) or a.force:
            try:
                if video_art(sp, art):
                    print("%-16s art %s (%.0f kB)" % (name, os.path.basename(art), os.path.getsize(art) / 1e3))
            except RuntimeError as e:
                print("%-16s no art: %s" % (name, str(e)[:80]))
        if os.path.exists(op) and not a.force:
            continue
        try:
            pcm = decode_pcm(sp)
            if start:
                pcm = pcm[int(start * 48000) * 2:]   # (measured as it will play)
            frames = len(pcm) // 2
            ld, pk = loudness_db(frame_power(pcm), frames), peak_of(pcm)
            gain = 10.0 ** ((TARGET_DB - ld) / 20.0)
            if pk * gain > PEAK_CEILING:
                gain = PEAK_CEILING / pk
            gdb = 20.0 * math.log10(gain)
            music_to_ogg(sp, op, "192k", gdb, start)
            print("%-16s %6.1f s  %.1f dBFS peak %.2f -> gain %+.1f dB  (%.1f MB)  %s" % (name, frames / 48000.0, ld, pk, gdb, os.path.getsize(op) / 1e6, what))
        except RuntimeError as e:
            missing.append("%s (unreadable: %s)" % (fn, str(e)[:80]))
    if missing:
        print("not imported:")
        for m in missing:
            print("  " + m)


if __name__ == "__main__":
    main()
