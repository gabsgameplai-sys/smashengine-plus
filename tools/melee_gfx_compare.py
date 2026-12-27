#!/usr/bin/env python3
"""Compare our Melee match render with Dolphin's frame of the same scenario and tick.

    tools/melee_gfx_compare.py --frames DOLPHIN_DIR --ours OURS_DIR --ticks T1,T2,... --out OUT_DIR [--name NAME]

Inputs:
  - DOLPHIN_DIR: probes/dolphin/run_probe.py --frames T1,T2,... --frames-out DOLPHIN_DIR: tick_<T>.png,
    the frame the game drew right after tick T's logic (the state trace line T describes), 640x480;
  - OURS_DIR: engine/frontend/tools/meleegfx output (ours_<tick>.png, 640x528 at the game's camera
    aspect, which the game's XFB copy squeezes into 480 lines) for the same scenario and ticks.

Writes OUT_DIR/<name>_<tick>.png: ours | Dolphin | |difference| x 4, each scaled to 320x240, and
prints per tick a perceptual score: SSIM of luma (8x8 windows) and the mean colour difference
(0..255) over the picture outside the HUD (the bottom band of stock icons and percents, which
we don't draw). Pure Python (zlib only), no third-party modules.
"""
import argparse
import os
import struct
import sys
import zlib

W, H = 320, 240          # comparison size (both pictures cover the game camera's 1.2173 aspect)
HUD = (0.0, 0.72, 1.0, 1.0)   # x0, y0, x1, y1 fractions left out of the score (percents, stocks)


def png_read(path):
    data = open(path, "rb").read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path}: not a PNG")
    pos, idat, w = 8, [], 0
    while pos < len(data):
        n, typ = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + n]
        if typ == b"IHDR":
            w, h, depth, ctype = struct.unpack(">IIBB", body[:10])
            if depth != 8 or ctype not in (2, 6):
                raise ValueError(f"{path}: unsupported PNG (depth {depth}, colour type {ctype})")
            bpp = 3 if ctype == 2 else 4
        elif typ == b"IDAT":
            idat.append(body)
        elif typ == b"IEND":
            break
        pos += 12 + n
    raw = zlib.decompress(b"".join(idat))
    stride = w * bpp
    out = bytearray(h * stride)
    prev = bytearray(stride)
    i = 0
    for y in range(h):
        f = raw[i]
        line = bytearray(raw[i + 1:i + 1 + stride])
        i += 1 + stride
        if f == 1:
            for x in range(bpp, stride):
                line[x] = (line[x] + line[x - bpp]) & 255
        elif f == 2:
            for x in range(stride):
                line[x] = (line[x] + prev[x]) & 255
        elif f == 3:
            for x in range(stride):
                a = line[x - bpp] if x >= bpp else 0
                line[x] = (line[x] + ((a + prev[x]) >> 1)) & 255
        elif f == 4:
            for x in range(stride):
                a = line[x - bpp] if x >= bpp else 0
                b = prev[x]
                c = prev[x - bpp] if x >= bpp else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        out[y * stride:(y + 1) * stride] = line
        prev = line
    # to RGB triples
    if bpp == 4:
        rgb = bytearray(w * h * 3)
        rgb[0::3], rgb[1::3], rgb[2::3] = out[0::4], out[1::4], out[2::4]
        out = rgb
    return w, h, out


def png_write(path, w, h, rgb):
    raw = b"".join(b"\x00" + bytes(rgb[y * w * 3:(y + 1) * w * 3]) for y in range(h))

    def chunk(t, b):
        return struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b) & 0xFFFFFFFF)
    open(path, "wb").write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
                           chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def resize(w, h, rgb, nw, nh):
    """Box-filter resample to nw x nh."""
    out = bytearray(nw * nh * 3)
    for y in range(nh):
        y0, y1 = y * h // nh, max(y * h // nh + 1, (y + 1) * h // nh)
        for x in range(nw):
            x0, x1 = x * w // nw, max(x * w // nw + 1, (x + 1) * w // nw)
            s = [0, 0, 0]
            for yy in range(y0, y1):
                row = yy * w * 3
                for xx in range(x0, x1):
                    p = row + xx * 3
                    s[0] += rgb[p]; s[1] += rgb[p + 1]; s[2] += rgb[p + 2]
            n = (y1 - y0) * (x1 - x0)
            o = (y * nw + x) * 3
            out[o], out[o + 1], out[o + 2] = s[0] // n, s[1] // n, s[2] // n
    return out


def in_hud(x, y):
    return HUD[0] * W <= x < HUD[2] * W and HUD[1] * H <= y < HUD[3] * H


def score(a, b):
    """(SSIM of luma over 8x8 windows outside the HUD, mean |colour difference| outside the HUD)."""
    la = [0.299 * a[i] + 0.587 * a[i + 1] + 0.114 * a[i + 2] for i in range(0, len(a), 3)]
    lb = [0.299 * b[i] + 0.587 * b[i + 1] + 0.114 * b[i + 2] for i in range(0, len(b), 3)]
    c1, c2 = (0.01 * 255) ** 2, (0.03 * 255) ** 2
    ss, nw = 0.0, 0
    for by in range(0, H - 7, 8):
        for bx in range(0, W - 7, 8):
            if in_hud(bx + 4, by + 4):
                continue
            xs = [la[(by + j) * W + bx + i] for j in range(8) for i in range(8)]
            ys = [lb[(by + j) * W + bx + i] for j in range(8) for i in range(8)]
            mx, my = sum(xs) / 64, sum(ys) / 64
            vx = sum((v - mx) ** 2 for v in xs) / 63
            vy = sum((v - my) ** 2 for v in ys) / 63
            cxy = sum((xs[k] - mx) * (ys[k] - my) for k in range(64)) / 63
            ss += ((2 * mx * my + c1) * (2 * cxy + c2)) / ((mx * mx + my * my + c1) * (vx + vy + c2))
            nw += 1
    d, n = 0, 0
    for y in range(H):
        for x in range(W):
            if in_hud(x, y):
                continue
            p = (y * W + x) * 3
            d += abs(a[p] - b[p]) + abs(a[p + 1] - b[p + 1]) + abs(a[p + 2] - b[p + 2])
            n += 3
    return ss / max(nw, 1), d / max(n, 1)


def load_scaled(path, cache={}):
    if path not in cache:
        w, h, rgb = png_read(path)
        cache[path] = resize(w, h, rgb, W, H)
    return cache[path]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--frames", required=True)
    ap.add_argument("--ours", required=True)
    ap.add_argument("--ticks", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--name", default="cmp")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    rows = []
    for t in [int(x) for x in a.ticks.split(",")]:
        ours = os.path.join(a.ours, f"ours_{t:05d}.png")
        dp = os.path.join(a.frames, f"tick_{t}.png")
        if not os.path.exists(ours) or not os.path.exists(dp):
            print(f"tick {t}: missing ({'no render' if not os.path.exists(ours) else 'no Dolphin frame'})")
            continue
        oa = load_scaled(ours)
        db = load_scaled(dp)
        s, m = score(oa, db)
        side = bytearray(W * 3 * H * 3)
        for y in range(H):
            for x in range(W):
                p = (y * W + x) * 3
                for k in range(3):
                    side[(y * W * 3 + x) * 3 + k] = oa[p + k]
                    side[(y * W * 3 + W + x) * 3 + k] = db[p + k]
                    side[(y * W * 3 + 2 * W + x) * 3 + k] = min(255, abs(oa[p + k] - db[p + k]) * 4)
        path = os.path.join(a.out, f"{a.name}_{t:05d}.png")
        png_write(path, W * 3, H, side)
        rows.append((t, s, m))
        print(f"tick {t}: ssim {s:.3f} mean diff {m:.1f} -> {path}")
    if rows:
        print(f"{a.name}: mean ssim {sum(r[1] for r in rows) / len(rows):.3f}, mean diff "
              f"{sum(r[2] for r in rows) / len(rows):.1f} over {len(rows)} ticks")


if __name__ == "__main__":
    sys.exit(main())
