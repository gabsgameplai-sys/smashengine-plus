#!/usr/bin/env python3
"""The suits' detail templates and examples (data/suits/details/; data/suits/README.md).

Each decal slot gets a template_<slot>.png at the slot's fixed size: a magenta (#FF00FF) background, which the engine
treats as see-through, with faint guide lines and labels drawn in a slightly darker magenta (also see-through, so a
template left as it is shows nothing). The examples show the scale: a black tie on a white shirt front, a red bow
tie, three white buttons, a belt with a buckle, a shirt cuff with a cufflink.

The folder is the player's: this script writes only the files named here, and never overwrites one that exists
unless --force is given.  Usage: make_details.py [--out DIR] [--force]
"""
import argparse
import math
import os
import struct
import zlib

KEY = (255, 0, 255)
GUIDE = (176, 52, 176)   # within the engine's key (R, B >= 170, G <= 70, R and B within 40): see-through, but visible to the eye

# slot -> (width, height): the engine's suit_decal_size
SIZES = {
    "shirt_front": (512, 512),
    "shirt_back": (512, 512),
    "pants_front": (512, 512),
    "cuff": (512, 128),
    "belt": (512, 128),
    "skirt_hem": (512, 128),
}

# a 5x7 font (the engine's eye_text glyphs), for the guides' labels
FONT = {
    'A': ".###.#...##...#######...##...##...#", 'B': "####.#...##...#####.#...##...#####.", 'C': ".###.#...##....#....#....#...#.###.",
    'D': "###..#..#.#...##...##...##..#.###..", 'E': "######....#....####.#....#....#####", 'F': "######....#....####.#....#....#....",
    'G': ".###.#...##....#.####...##...#.####", 'H': "#...##...##...#######...##...##...#", 'I': ".###...#....#....#....#....#...###.",
    'K': "#...##..#.#.#..##...#.#..#..#.#...#", 'L': "#....#....#....#....#....#....#####", 'M': "#...###.###.#.##.#.##...##...##...#",
    'N': "#...##...###..##.#.##..###...##...#", 'O': ".###.#...##...##...##...##...#.###.", 'P': "####.#...##...#####.#....#....#....",
    'R': "####.#...##...#####.#.#..#..#.#...#", 'S': ".#####....#.....###.....#....#####.", 'T': "#####..#....#....#....#....#....#..",
    'U': "#...##...##...##...##...##...#.###.", 'V': "#...##...##...##...##...#.#.#...#..", 'W': "#...##...##...##.#.##.#.###.###...#",
    'X': "#...##...#.#.#...#...#.#.#...##...#", 'Y': "#...##...#.#.#...#....#....#....#..", 'Z': "#####....#...#...#...#...#....#####",
    '-': "...............#####...............", '/': "....#....#...#...#...#...#....#....", '(': "...#...#...#....#....#.....#.....#.",
    ')': ".#.....#.....#....#....#...#...#...",
}


class Img:
    def __init__(self, w, h, c=KEY):
        self.w, self.h = w, h
        self.px = [list(c) for _ in range(w * h)]

    def put(self, x, y, c):
        x, y = int(x), int(y)
        if 0 <= x < self.w and 0 <= y < self.h:
            self.px[y * self.w + x] = list(c)

    def rect(self, x0, y0, x1, y1, c):
        for y in range(max(0, int(y0)), min(self.h, int(y1))):
            for x in range(max(0, int(x0)), min(self.w, int(x1))):
                self.px[y * self.w + x] = list(c)

    def hline(self, y, c, dash=0, x0=0, x1=None):
        for x in range(x0, self.w if x1 is None else x1):
            if not dash or (x // dash) % 2 == 0:
                self.put(x, y, c)
                self.put(x, y + 1, c)

    def vline(self, x, c, dash=0, y0=0, y1=None):
        for y in range(y0, self.h if y1 is None else y1):
            if not dash or (y // dash) % 2 == 0:
                self.put(x, y, c)
                self.put(x + 1, y, c)

    def circle(self, cx, cy, r, c, ring=0):
        for y in range(int(cy - r) - 1, int(cy + r) + 2):
            for x in range(int(cx - r) - 1, int(cx + r) + 2):
                d = math.hypot(x - cx, y - cy)
                if d <= r and (not ring or d >= r - ring):
                    self.put(x, y, c)

    def poly(self, pts, c):
        ys = [p[1] for p in pts]
        for y in range(max(0, int(min(ys))), min(self.h, int(max(ys)) + 1)):
            xs = []
            n = len(pts)
            for i in range(n):
                (x0, y0), (x1, y1) = pts[i], pts[(i + 1) % n]
                if (y0 <= y + 0.5 < y1) or (y1 <= y + 0.5 < y0):
                    xs.append(x0 + (y + 0.5 - y0) * (x1 - x0) / (y1 - y0))
            xs.sort()
            for i in range(0, len(xs) - 1, 2):
                for x in range(int(math.ceil(xs[i] - 0.5)), int(math.floor(xs[i + 1] - 0.5)) + 1):
                    self.put(x, y, c)

    def text(self, x, y, s, c, scale=2):
        for ch in s.upper():
            g = FONT.get(ch)
            if g:
                for r in range(7):
                    for col in range(5):
                        if g[r * 5 + col] == '#':
                            self.rect(x + col * scale, y + r * scale, x + (col + 1) * scale, y + (r + 1) * scale, c)
            x += 6 * scale

    def png(self, path):
        raw = b''.join(b'\x00' + bytes(v for p in self.px[y * self.w:(y + 1) * self.w] for v in p) for y in range(self.h))
        def chunk(t, d):
            return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
        data = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', self.w, self.h, 8, 2, 0, 0, 0))
        data += chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b'')
        with open(path, 'wb') as f:
            f.write(data)


def template(slot):
    w, h = SIZES[slot]
    im = Img(w, h)
    g = GUIDE
    for x in (0, w - 2):
        im.vline(x, g)
    for y in (0, h - 2):
        im.hline(y, g)
    if slot in ("shirt_front", "shirt_back"):
        im.vline(w // 2, g, dash=8)                      # the centre (the button line in front)
        im.circle(w // 2, 26, 14, g, ring=3)             # the neck point
        im.hline(40, g, dash=12)                         # the shoulder line
        im.hline(h - 14, g, dash=12)                     # the belt line
        im.text(8, 48, "SHOULDER", g)
        im.text(w - 8 - 8 * 12, 48, "SHOULDER", g)
        im.text(w // 2 + 22, 18, "COLLAR", g)
        im.text(w // 2 + 10, h // 2, "CENTRE", g)
        im.text(8, h - 34, "BELT", g)
        im.text(8, h // 2 - 8, "BACK" if slot == "shirt_back" else "FRONT", g, 3)
    elif slot == "pants_front":
        im.vline(w // 2, g, dash=8)                      # between the legs
        im.vline(w // 4, g, dash=4)                      # each leg's middle
        im.vline(3 * w // 4, g, dash=4)
        im.hline(int(h * 0.45), g, dash=12)              # the knees
        im.text(8, 10, "WAIST", g)
        im.text(8, int(h * 0.45) + 8, "KNEES", g)
        im.text(8, h - 26, "ANKLES", g)
        im.text(w // 4 - 30, h // 4, "RIGHT", g)
        im.text(3 * w // 4 - 24, h // 4, "LEFT", g)
    elif slot == "cuff":
        im.vline(w // 2, g, dash=6)                      # the top of the wrist
        im.text(8, 8, "TOWARD THE ELBOW", g)
        im.text(8, h - 24, "SLEEVE EDGE", g)
        im.text(w // 2 + 8, h // 2 - 7, "TOP", g)
        im.text(8, h // 2 - 7, "UNDER", g)
    elif slot == "belt":
        im.vline(w // 2, g, dash=6)                      # the front (the buckle)
        im.vline(w // 4, g, dash=3)                      # the sides
        im.vline(3 * w // 4, g, dash=3)
        im.text(w // 2 + 8, h // 2 - 7, "FRONT", g)
        im.text(8, h // 2 - 7, "BACK", g)
        im.text(w - 8 - 4 * 12, h // 2 - 7, "BACK", g)
    elif slot == "skirt_hem":
        im.vline(w // 2, g, dash=6)
        im.text(w // 2 + 8, 10, "FRONT", g)
        im.text(8, h - 24, "HEM", g)
    return im


def tie_black():
    im = Img(512, 512)
    white, black, grey = (245, 245, 245), (14, 14, 16), (60, 60, 66)
    im.poly([(176, 0), (336, 0), (256, 300)], white)            # the shirt's V
    im.poly([(232, 18), (280, 18), (270, 52), (242, 52)], black)  # the knot
    im.poly([(242, 52), (270, 52), (292, 330), (256, 372), (220, 330)], black)   # the blade
    im.poly([(246, 60), (252, 60), (262, 300), (256, 306)], grey)  # a faint sheen
    return im


def bowtie_red():
    im = Img(512, 512)
    red, dark, white = (205, 22, 30), (120, 10, 16), (245, 245, 245)
    im.poly([(206, 0), (306, 0), (256, 70)], white)             # the collar's gap
    im.poly([(186, 14), (246, 34), (246, 54), (186, 74)], red)  # the left wing
    im.poly([(326, 14), (266, 34), (266, 54), (326, 74)], red)  # the right wing
    im.rect(242, 28, 270, 60, dark)                             # the knot
    return im


def buttons_white():
    im = Img(512, 512)
    for y in (150, 260, 370):
        im.circle(256, y, 15, (245, 245, 245))
        im.circle(256, y, 15, (190, 190, 196), ring=2)
        for dx, dy in ((-4, -4), (4, -4), (-4, 4), (4, 4)):
            im.circle(256 + dx, y + dy, 1.6, (150, 150, 156))
    return im


def belt_buckle():
    im = Img(512, 128)
    brown, gold, dark = (70, 42, 24), (220, 180, 70), (150, 115, 35)
    im.rect(0, 30, 512, 98, brown)
    im.rect(226, 20, 286, 108, gold)
    im.rect(238, 34, 274, 94, brown)
    im.rect(252, 30, 260, 98, dark)
    return im


def cuff_white():
    im = Img(512, 128)
    white, gold = (240, 240, 240), (225, 185, 60)
    im.rect(0, 64, 512, 128, white)
    im.circle(256, 96, 12, gold)
    return im


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    here = os.path.dirname(os.path.abspath(__file__))
    ap.add_argument('--out', default=os.path.normpath(os.path.join(here, '..', '..', 'data', 'suits', 'details')))
    ap.add_argument('--force', action='store_true', help='overwrite the files this script makes')
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    files = {"template_%s.png" % s: (lambda s=s: template(s)) for s in SIZES}
    files.update({"tie_black.png": tie_black, "bowtie_red.png": bowtie_red, "buttons_white.png": buttons_white,
                  "belt_buckle.png": belt_buckle, "cuff_white.png": cuff_white})
    for name, make in files.items():
        p = os.path.join(a.out, name)
        if os.path.exists(p) and not a.force:
            print("kept", p)
            continue
        make().png(p)
        print("wrote", p)


if __name__ == '__main__':
    main()
