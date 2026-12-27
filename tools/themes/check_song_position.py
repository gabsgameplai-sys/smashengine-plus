#!/usr/bin/env python3
"""check_song_position.py: where in a song a rendered WAV is playing it, second by second.

    python3 tools/themes/check_song_position.py RENDER.wav SONG.ogg [--from S] [--to S] [--step S]

Both files are decoded to mono 4 kHz (ffmpeg), reduced to a 50 Hz loudness envelope, and each 1 s window of the render is matched
against every offset of the song by normalised correlation. A song that plays through without a break shows the same offset
(song position minus render time) in every window; a restart or a jump shows as a step. Prints one line per window and a verdict:
the spread of the offsets (milliseconds). Python 3 standard library and the ffmpeg binary; used by the theme music's
select -> LOADING -> match check (--audio-wav of a run with the menu song going on into the match)."""
import argparse
import array
import math
import subprocess
import sys

RATE = 4000
HOP = 80   # 50 Hz envelope


def envelope(path):
    raw = subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-i", path, "-vn", "-ac", "1", "-ar", str(RATE), "-f", "f32le", "-"],
                         stdout=subprocess.PIPE, check=True).stdout
    a = array.array("f")
    a.frombytes(raw)
    return [sum(abs(v) for v in a[i:i + HOP]) / HOP for i in range(0, len(a) - HOP, HOP)]


def best(win, song):
    n = len(win)
    mw = sum(win) / n
    w0 = [v - mw for v in win]
    nw = math.sqrt(sum(v * v for v in w0)) or 1e-9
    # prefix sums of the song's envelope and its square, for each offset's mean and norm
    ps, pq = [0.0], [0.0]
    for v in song:
        ps.append(ps[-1] + v)
        pq.append(pq[-1] + v * v)
    top, at = -2.0, 0
    for o in range(0, len(song) - n):
        ms = (ps[o + n] - ps[o]) / n
        ns = math.sqrt(max(1e-12, pq[o + n] - pq[o] - n * ms * ms))
        c = sum(w0[i] * song[o + i] for i in range(n)) / (nw * ns)
        if c > top:
            top, at = c, o
    return at, top


def corr_at(win, song, o):
    n = len(win)
    seg = song[o:o + n]
    if len(seg) < n:
        return -1.0
    mw, ms = sum(win) / n, sum(seg) / n
    num = sum((win[i] - mw) * (seg[i] - ms) for i in range(n))
    den = math.sqrt(sum((v - mw) ** 2 for v in win) * sum((v - ms) ** 2 for v in seg)) or 1e-9
    return num / den


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("render")
    ap.add_argument("song")
    ap.add_argument("--from", dest="t0", type=float, default=0.5)
    ap.add_argument("--to", dest="t1", type=float, default=1e9)
    ap.add_argument("--step", type=float, default=1.0)
    ap.add_argument("--offset", type=float, default=0.0, help="the offset (song position minus render time) the song should have, in seconds")
    a = ap.parse_args()
    r, s = envelope(a.render), envelope(a.song)
    fps = RATE / HOP
    offs = []
    t = a.t0
    while t + 1.0 <= min(a.t1, len(r) / fps):
        i = int(t * fps)
        win = r[i:i + int(fps)]
        pos, c = best(win, s)
        want = int(round((t + a.offset) * fps))
        cw = corr_at(win, s, want) if want >= 0 else -1.0
        # a window where the song is clearly the loudest thing and found elsewhere is a jump; one the other sounds cover (a low best
        # correlation) says nothing
        if c >= 0.97:
            offs.append(pos / fps - t)
        print("render %6.2f s  best match: song %7.2f s (offset %+7.2f s, correlation %.2f)   at the expected place (offset %+.2f s): correlation %.2f"
              % (t, pos / fps, pos / fps - t, c, a.offset, cw))
        t += a.step
    if offs:
        spread = (max(offs) - min(offs)) * 1000
        print("%d windows where the song stands out (correlation >= 0.97): offsets spread %.0f ms (%s)" % (len(offs), spread, "continuous" if spread < 60 else "A JUMP OR A RESTART"))
        sys.exit(0 if spread < 60 else 1)


if __name__ == "__main__":
    main()
