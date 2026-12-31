#!/usr/bin/env python3
"""theme_media.py: what the theme importers (mlg_import.py, dmca_import.py) share: running ffmpeg, a picture's size, writing a PNG,
the box of a picture's visible pixels, trimming a screenshot's bars and stray edges, and converting a song to audio-only Ogg Vorbis.
Python 3 standard library plus the ffmpeg and ffprobe binaries."""
import array
import collections
import os
import subprocess
import sys

RATE = 48000
FFMPEG = os.environ.get("FFMPEG", "ffmpeg")


def run(args, data=None):
    p = subprocess.run([FFMPEG, "-nostdin", "-v", "error", "-y"] + args, input=data, stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE)
    if p.returncode:
        raise RuntimeError("ffmpeg %s: %s" % (" ".join(args[:6]), p.stderr.decode(errors="replace")[:300]))
    return p.stdout


def probe_size(path):
    p = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries", "stream=width,height",
                        "-of", "csv=p=0:s=x", path], stdout=subprocess.PIPE)
    w, h = p.stdout.decode().strip().split("x")[:2]   # (an AVIF's line carries a trailing field)
    return int(w), int(h)


def write_png(path, rgba, w, h, vf=None):
    tmp = path + ".part.png"
    a = ["-f", "rawvideo", "-pix_fmt", "rgba", "-s", "%dx%d" % (w, h), "-i", "-"]
    if vf:
        a += ["-vf", vf]
    run(a + ["-frames:v", "1", "-pix_fmt", "rgba", "-f", "image2", "-c:v", "png", tmp], bytes(rgba))
    os.replace(tmp, path)


def alpha_bbox(rgba, w, h, thr=8):
    rows = [y for y in range(h) if max(rgba[y * w * 4 + 3:(y + 1) * w * 4:4]) > thr]
    if not rows:
        return 0, 0, w, h
    cols = [x for x in range(w) if max(rgba[3 + 4 * x::4 * w]) > thr]
    return cols[0], rows[0], cols[-1] + 1, rows[-1] + 1


# ---- a screenshot's bars and stray edges ----------------------------------------------------------------------------------
class _Img:
    """RGBA bytes with line accessors: a line is a row or a column as four channel slices."""

    def __init__(self, rgba, w, h):
        self.p, self.w, self.h = rgba, w, h

    def row(self, y):
        b = self.p[y * self.w * 4:(y + 1) * self.w * 4]
        return [b[c::4] for c in range(4)]

    def col(self, x):
        return [self.p[x * 4 + c::4 * self.w] for c in range(4)]


def _flat(ch, tol):
    """A line whose every channel (colour and alpha) varies by at most tol: a bar of one colour, or nothing at all."""
    return all(max(c) - min(c) <= tol for c in ch)


def _mode(ch):
    """The line's commonest colour (channels quantised to 8 levels), the share of pixels in it, and that colour."""
    n = len(ch[0])
    q = collections.Counter(zip(*[bytes(v >> 3 for v in c) for c in ch]))
    k, cnt = q.most_common(1)[0]
    return cnt / n, tuple(v << 3 for v in k)


def trim_box(rgba, w, h, tol=14, stray_depth=8, stray_share=0.97, stray_gap=48):
    """The box (x0, y0, x1, y1) of a screenshot or logo without its letterbox bars and stray edges.
    1. From each side in turn: lines of one flat colour (a bar, a plain margin, transparent padding) go, up to the first line
       with anything in it. Text pages keep their whitespace between lines: only the outside is trimmed.
    2. Then up to `stray_depth` lines at each side that are almost one colour (stray_share of the line) and a different colour
       from the line a few pixels further in (a few pixels of another element, a window's edge, a scroll bar) go.
    Never trims below a quarter of a side. Returns the whole picture when it is all one colour."""
    im = _Img(rgba, w, h)
    x0, y0, x1, y1 = 0, 0, w, h
    guard_w, guard_h = max(8, w // 4), max(8, h // 4)
    while y1 - y0 > guard_h and _flat(im.row(y0), tol):
        y0 += 1
    while y1 - y0 > guard_h and _flat(im.row(y1 - 1), tol):
        y1 -= 1
    while x1 - x0 > guard_w and _flat(im.col(x0), tol):
        x0 += 1
    while x1 - x0 > guard_w and _flat(im.col(x1 - 1), tol):
        x1 -= 1

    def stray(line_at, a, step, limit):
        """How many lines to drop from side `a` going inward (step +1 / -1)."""
        n = 0
        while n < stray_depth and limit > stray_gap:
            sh, col = _mode(line_at(a + step * n))
            ish, icol = _mode(line_at(a + step * (n + stray_gap // 4)))
            if sh >= stray_share and (max(abs(u - v) for u, v in zip(col, icol)) > 40 or ish < 0.5 and sh >= 0.99):
                n += 1
            else:
                break
        return n
    for _ in range(2):   # a bar can hide a stray line, and a stray line another bar: twice
        y0 += stray(im.row, y0, 1, y1 - y0)
        y1 -= stray(im.row, y1 - 1, -1, y1 - y0)
        x0 += stray(im.col, x0, 1, x1 - x0)
        x1 -= stray(im.col, x1 - 1, -1, x1 - x0)
        while y1 - y0 > guard_h and _flat(im.row(y0), tol):
            y0 += 1
        while y1 - y0 > guard_h and _flat(im.row(y1 - 1), tol):
            y1 -= 1
        while x1 - x0 > guard_w and _flat(im.col(x0), tol):
            x0 += 1
        while x1 - x0 > guard_w and _flat(im.col(x1 - 1), tol):
            x1 -= 1
    return x0, y0, x1, y1


def import_picture(sp, op, max_side, name=None):
    """sp (png, jpg, webp, avif: whatever ffmpeg decodes) -> op: a PNG of its visible part, trimmed, the long side at most max_side,
    alpha kept. Returns (source size, kept size, output size)."""
    w, h = probe_size(sp)
    rgba = run(["-i", sp, "-frames:v", "1", "-f", "rawvideo", "-pix_fmt", "rgba", "-"])
    ax0, ay0, ax1, ay1 = alpha_bbox(rgba, w, h)
    x0, y0, x1, y1 = trim_box(rgba, w, h)
    x0, y0, x1, y1 = max(x0, ax0), max(y0, ay0), min(x1, ax1), min(y1, ay1)
    if x1 - x0 < 2 or y1 - y0 < 2:
        x0, y0, x1, y1 = 0, 0, w, h
    cw, ch = x1 - x0, y1 - y0
    vf = "crop=%d:%d:%d:%d" % (cw, ch, x0, y0)
    ow, oh = cw, ch
    if max(cw, ch) > max_side:
        k = max_side / max(cw, ch)
        ow, oh = max(2, round(cw * k)), max(2, round(ch * k))
        vf += ",scale=%d:%d:flags=lanczos" % (ow, oh)
    tmp = op + ".part.png"
    run(["-i", sp, "-vf", vf + ",format=rgba", "-frames:v", "1", "-f", "image2", "-c:v", "png", tmp])
    os.replace(tmp, op)
    return (w, h), (cw, ch), (ow, oh)


def video_art(sp, op, side=720):
    """A song's album art from its video: a representative frame (ffmpeg's thumbnail filter over the frames from a fifth of the
    way in, past a fade-in's black, as tools/music/musictool.py picks an upload's), centre-cropped square, at most `side` px, as a
    JPEG. False when the file has no picture stream (an audio-only download)."""
    def probe(entries):
        return subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries", entries, "-of", "csv=p=0", sp],
                              stdout=subprocess.PIPE).stdout.decode().strip()
    if not probe("stream=index"):
        return False
    try:
        dur = float(probe("format=duration"))
    except ValueError:
        dur = 0.0
    tmp = op + ".part.jpg"
    ss = ["-ss", "%.2f" % (dur * 0.2)] if dur > 1 else []
    run(ss + ["-i", sp, "-map", "0:v:0", "-frames:v", "1", "-vf",
              "thumbnail=90,crop='min(iw,ih)':'min(iw,ih)',scale='min(%d,iw)':-2" % side,
              "-c:v", "mjpeg", "-q:v", "2", "-pix_fmt", "yuvj444p", "-map_metadata", "-1", "-f", "image2", tmp])
    os.replace(tmp, op)
    return True


def music_to_ogg(sp, op, bitrate="192k", gain_db=0.0, start=0.0):
    """Audio only (-vn: a video's picture never reaches the encoder), stereo 48 kHz Ogg Vorbis, no tags or chapters.
    gain_db (not 0): a level change applied before the encoder. start (not 0): seconds cut from the source's start."""
    tmp = op + ".part.ogg"
    af = ["-af", "volume=%.3fdB" % gain_db] if gain_db else []
    run((["-ss", "%.3f" % start] if start else []) + ["-i", sp, "-vn", "-map", "0:a:0"] + af + ["-ac", "2", "-ar", str(RATE), "-c:a", "vorbis", "-strict", "-2", "-b:a", bitrate,
         "-map_metadata", "-1", "-map_chapters", "-1", "-fflags", "+bitexact", tmp])
    os.replace(tmp, op)
