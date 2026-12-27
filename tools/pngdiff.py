#!/usr/bin/env python3
"""pngdiff.py A.png B.png [--mask x0,y0,x1,y1]... [--out diff.png] [--thresh 8]

Pixel statistics between two same-size 8-bit PNGs (stdlib only: zlib + struct; PIL is not installed here).
Reports: size, fraction of identical pixels, mean absolute difference per channel (RGB), count of pixels whose largest
channel difference exceeds --thresh (default 8), the max channel difference, and the bounding box of those pixels.
--mask excludes a rectangle (pixel coordinates, x1/y1 exclusive) from every statistic (e.g. the home page's revision text);
--out writes an amplified difference image (diff x4, black = identical).
Exit status 0 always (it is a report, not a test); `--exact` exits 1 unless every unmasked pixel is identical.
"""
import struct
import sys
import zlib


def read_png(path):
    data = open(path, 'rb').read()
    if data[:8] != b'\x89PNG\r\n\x1a\n':
        raise SystemExit('%s: not a PNG' % path)
    pos, idat, ihdr = 8, [], None
    while pos < len(data):
        n, typ = struct.unpack('>I4s', data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + n]
        pos += 12 + n
        if typ == b'IHDR':
            ihdr = struct.unpack('>IIBBBBB', body)
        elif typ == b'IDAT':
            idat.append(body)
    w, h, depth, ctype, _, _, interlace = ihdr
    if depth != 8 or ctype not in (2, 6) or interlace:
        raise SystemExit('%s: only 8-bit RGB/RGBA non-interlaced PNGs (got depth %d type %d)' % (path, depth, ctype))
    bpp = 3 if ctype == 2 else 4
    raw = zlib.decompress(b''.join(idat))
    stride = w * bpp
    out = bytearray(h * stride)
    prev = bytearray(stride)
    p = 0
    for y in range(h):
        f = raw[p]
        line = bytearray(raw[p + 1:p + 1 + stride])
        p += 1 + stride
        if f == 1:
            for i in range(bpp, stride):
                line[i] = (line[i] + line[i - bpp]) & 255
        elif f == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 255
        elif f == 3:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                line[i] = (line[i] + ((a + prev[i]) >> 1)) & 255
        elif f == 4:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                b = prev[i]
                c = prev[i - bpp] if i >= bpp else 0
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                pr = a if pa <= pb and pa <= pc else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 255
        out[y * stride:(y + 1) * stride] = line
        prev = line
    return w, h, bpp, out


def write_png(path, w, h, rgb):
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        raw += rgb[y * w * 3:(y + 1) * w * 3]

    def chunk(t, b):
        c = struct.pack('>I', len(b)) + t + b
        return c + struct.pack('>I', zlib.crc32(t + b) & 0xFFFFFFFF)

    open(path, 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
                           chunk(b'IDAT', zlib.compress(bytes(raw), 6)) + chunk(b'IEND', b''))


def main(argv):
    files, masks, out, thresh, exact = [], [], None, 8, False
    i = 1
    while i < len(argv):
        a = argv[i]
        if a == '--mask':
            masks.append(tuple(int(v) for v in argv[i + 1].split(',')))
            i += 1
        elif a == '--out':
            out = argv[i + 1]
            i += 1
        elif a == '--thresh':
            thresh = int(argv[i + 1])
            i += 1
        elif a == '--exact':
            exact = True
        else:
            files.append(a)
        i += 1
    if len(files) != 2:
        raise SystemExit(__doc__)
    wa, ha, ba, A = read_png(files[0])
    wb, hb, bb, B = read_png(files[1])
    if (wa, ha) != (wb, hb):
        raise SystemExit('size differs: %dx%d vs %dx%d' % (wa, ha, wb, hb))
    w, h = wa, ha
    same = total = over = mx = 0
    sums = [0, 0, 0]
    bbox = [w, h, -1, -1]
    diffimg = bytearray(w * h * 3) if out else None
    for y in range(h):
        mrects = [m for m in masks if m[1] <= y < m[3]]
        for x in range(w):
            if any(m[0] <= x < m[2] for m in mrects):
                continue
            ia, ib = (y * w + x) * ba, (y * w + x) * bb
            d0 = abs(A[ia] - B[ib])
            d1 = abs(A[ia + 1] - B[ib + 1])
            d2 = abs(A[ia + 2] - B[ib + 2])
            m = d0 if d0 > d1 else d1
            m = m if m > d2 else d2
            total += 1
            if m == 0:
                same += 1
            else:
                sums[0] += d0
                sums[1] += d1
                sums[2] += d2
                if m > mx:
                    mx = m
                if m > thresh:
                    over += 1
                    bbox = [min(bbox[0], x), min(bbox[1], y), max(bbox[2], x), max(bbox[3], y)]
            if diffimg is not None:
                j = (y * w + x) * 3
                diffimg[j], diffimg[j + 1], diffimg[j + 2] = min(255, d0 * 4), min(255, d1 * 4), min(255, d2 * 4)
    mean = sum(sums) / (3.0 * total) if total else 0
    print('%dx%d  compared %d px (masked %d)' % (w, h, total, w * h - total))
    print('identical: %d (%.4f%%)  mean abs diff %.4f  differing by > %d: %d (%.4f%%)  max %d' %
          (same, 100.0 * same / total if total else 100.0, mean, thresh, over, 100.0 * over / total if total else 0, mx))
    if over:
        print('bbox of > %d pixels: x %d..%d  y %d..%d' % (thresh, bbox[0], bbox[2], bbox[1], bbox[3]))
    if out:
        write_png(out, w, h, diffimg)
    if exact and same != total:
        sys.exit(1)


main(sys.argv)
