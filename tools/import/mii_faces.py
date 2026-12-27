#!/usr/bin/env python3
"""Make the Mii fighters' face assets from renders of the Mii fighters that you supply.

    tools/import/mii_faces.py SRC_DIR [--out DIR]

SRC_DIR holds one front-view render of each Mii fighter per game (the head and hair on a transparent background, the
shirt below the chin), named  SSB4_Mii_<Class>_Mii.png  and  SSBU_Mii_<Class>_Mii.png  with Class Brawler, Gunner or
Swordfighter (case ignored; any of the six may be missing). Python 3 standard library and ffmpeg only.

For each image it writes, in DIR (default <cache>/mii_faces/, the cache being $SM_CACHE_DIR):
    <game>_<class>.face   the face asset the engine reads (engine/render/miihead.c): the cropped face and hair as RGBA with
                          the shirt and the background removed, the hair and skin colours, and the head's measures
    <game>_<class>.png    the same image, to look at
The images are your own files: nothing from them belongs in the repository, and this tool never writes outside DIR.
The engine draws the face as a flat textured quad on the Mii's head bone and the hair colour as a half sphere behind it;
without these files it draws its plain head.

.face layout (little endian): "MIIF", u32 version (1), u32 w, u32 h, u8[4] hair rgb+pad, u8[4] skin rgb+pad,
f32 head_cx, head_w, head_top, head_chin (pixels in the crop: the cranium's centre and width, its top row, the chin's
row), then w * h * 4 bytes of straight-alpha RGBA, rows top to bottom.
"""
import os
import re
import struct
import subprocess
import sys
import zlib

NAME = re.compile(r"^(SSB4|SSBU)_Mii_(Brawler|Gunner|Swordfighter)_Mii\.png$", re.I)


def decode(path):
    p = subprocess.run(["ffmpeg", "-v", "error", "-i", path, "-f", "rawvideo", "-pix_fmt", "rgba", "-"],
                       capture_output=True, check=True)
    n = len(p.stdout) // 4
    side = int(round(n ** 0.5))
    if side * side != n:
        raise ValueError("not square")
    return side, bytearray(p.stdout)


def med(vals):
    vals = sorted(vals)
    return vals[len(vals) // 2]


def median_rgb(px, size, x0, x1, y0, y1):
    ch = [[], [], []]
    for y in range(y0, y1):
        for x in range(x0, x1):
            o = (y * size + x) * 4
            if px[o + 3] > 200:
                for k in range(3):
                    ch[k].append(px[o + k])
    return tuple(med(c) for c in ch)


def dist(px, o, c):
    return (px[o] - c[0]) ** 2 + (px[o + 1] - c[1]) ** 2 + (px[o + 2] - c[2]) ** 2


def png(path, w, h, rgba):
    raw = b"".join(b"\0" + bytes(rgba[y * w * 4:(y + 1) * w * 4]) for y in range(h))

    def chunk(t, d):
        c = struct.pack(">I", len(d)) + t + d
        return c + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) +
                chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def process(src, dst_base):
    size, px = decode(src)
    s = size / 512.0   # (the measures below are for 512 px renders)

    def at(v):
        return int(v * s)

    opaque = [y for y in range(size) if any(px[(y * size + x) * 4 + 3] > 128 for x in range(0, size, 2))]
    if not opaque:
        raise ValueError("empty image")
    top = opaque[0]
    shirt = median_rgb(px, size, at(240), at(272), at(490), at(508))
    skin = median_rgb(px, size, at(240), at(272), at(385), at(398))
    hair_rows = max(4, int((size * 0.9 - top) * 0.12))
    hair = median_rgb(px, size, 0, size, top, top + hair_rows)
    # the chin: down the middle, the last row nearer the skin than the shirt
    cx = size // 2
    chin = at(385)   # (below the mouth, on skin)
    for y in range(at(385), size):
        o = (y * size + cx) * 4
        dark = px[o] + px[o + 1] + px[o + 2] < 270   # (the nose's and the mouth's lines)
        if px[o + 3] < 128 or (not dark and dist(px, o, shirt) < dist(px, o, skin)):
            break
        chin = y
    # the shirt: from just above the chin down, whatever is nearer the shirt than the skin or the hair
    for y in range(chin - at(25), size):
        for x in range(size):
            o = (y * size + x) * 4
            if px[o + 3] and dist(px, o, shirt) < min(dist(px, o, skin), dist(px, o, hair)):
                px[o + 3] = 0
    # the shirt's antialiased edge (alpha under 250, not the hair's colour) below the chin
    for y in range(chin - at(10), size):
        for x in range(size):
            o = (y * size + x) * 4
            if 0 < px[o + 3] < 250 and dist(px, o, hair) > 60 * 60:
                px[o + 3] = 0
    # the extents; the cranium's (above the chin) for the head's measures
    xs_all, ys_all, xs_head = [], [], []
    for y in range(top, size):
        row = [x for x in range(size) if px[(y * size + x) * 4 + 3] > 16]
        if not row:
            continue
        xs_all += [row[0], row[-1]]
        ys_all.append(y)
        if y <= chin:
            xs_head += [row[0], row[-1]]
    x0, x1, y0, y1 = max(0, min(xs_all) - 2), min(size, max(xs_all) + 3), max(0, top - 2), min(size, ys_all[-1] + 3)
    w, h = x1 - x0, y1 - y0
    out = bytearray(w * h * 4)
    for y in range(h):
        for x in range(w):
            o = ((y0 + y) * size + x0 + x) * 4
            d = (y * w + x) * 4
            if px[o + 3] < 8:
                out[d:d + 3] = bytes(hair)   # (no white fringe where the filter blends)
            else:
                out[d:d + 4] = px[o:o + 4]
    hx0, hx1 = min(xs_head), max(xs_head)
    head = (((hx0 + hx1) / 2.0 - x0), float(hx1 - hx0 + 1), float(top - y0), float(chin - y0))
    with open(dst_base + ".face", "wb") as f:
        f.write(b"MIIF" + struct.pack("<III", 1, w, h) + bytes(hair) + b"\0" + bytes(skin) + b"\0" + struct.pack("<4f", *head))
        f.write(bytes(out))
    png(dst_base + ".png", w, h, out)
    return w, h, hair, skin, head


def main():
    args = [a for a in sys.argv[1:]]
    out = None
    if "--out" in args:
        i = args.index("--out")
        out = args[i + 1]
        del args[i:i + 2]
    if len(args) != 1 or args[0] in ("-h", "--help"):
        print(__doc__)
        return 2
    if out is None:
        cache = os.environ.get("SM_CACHE_DIR")
        if not cache:
            print("give --out DIR or set SM_CACHE_DIR")
            return 2
        out = os.path.join(cache, "mii_faces")
    os.makedirs(out, exist_ok=True)
    n = 0
    for name in sorted(os.listdir(args[0])):
        m = NAME.match(name)
        if not m:
            continue
        base = os.path.join(out, "%s_%s" % (m.group(1).lower(), m.group(2).lower()))
        try:
            w, h, hair, skin, head = process(os.path.join(args[0], name), base)
        except (ValueError, OSError, subprocess.CalledProcessError) as e:
            print("%s: skipped (%s)" % (name, e))
            continue
        print("%s -> %s.face  %dx%d  hair %s skin %s  head cx %.0f w %.0f top %.0f chin %.0f" % ((name, base, w, h, hair, skin) + head))
        n += 1
    print("%d face assets in %s" % (n, out))
    return 0 if n else 1


if __name__ == "__main__":
    sys.exit(main())
