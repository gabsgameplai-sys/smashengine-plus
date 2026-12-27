"""SSB64 ROM reader for the inventory: the relocatable file table, VPK0 decompression, relocations and libultra
Sprites decoded to RGBA, and a PNG writer. Pure Python (the engine's ROM reader is vanilla-sized and in C).

ref: ssb64 src/lb/lbreloc.c lbRelocLoadAndRelocFile, src/sys/dma.c syDmaDecodeVpk0, include/PR/sp.h;
engine: ssb64_model.c sprite_decode.
"""
import os
import struct
import zlib


def write_png(path, w, h, rgba):
    raw = b''.join(b'\0' + bytes(rgba[y * w * 4:(y + 1) * w * 4]) for y in range(h))

    def chunk(t, d):
        c = struct.pack('>I', len(d)) + t + d
        return c + struct.pack('>I', zlib.crc32(t + d) & 0xFFFFFFFF)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0))
                + chunk(b'IDAT', zlib.compress(raw, 6)) + chunk(b'IEND', b''))


# ================================================================================================
# SSB64 ROM
# ================================================================================================

TABLE = 0x1AC870
VBASE = 0x10000000   # arena addresses (anything non-zero and recognisable)


def vpk0(src, pos):
    """ref: ssb64 src/sys/dma.c syDmaDecodeVpk0 (engine: ssb64_rom.c vpk0_decode)."""
    st = {'temp': 0, 'bits': 0, 'pos': pos}

    def bits(n):
        if st['bits'] < n:
            st['temp'] = ((st['temp'] << 16) | (src[st['pos']] << 8) | src[st['pos'] + 1]) & 0xFFFFFFFFFFFF
            st['pos'] += 2
            st['bits'] += 16
        st['bits'] -= n
        return (st['temp'] >> st['bits']) & ((1 << n) - 1)
    assert src[pos:pos + 4] == b'vpk0'
    size = struct.unpack_from('>I', src, pos + 4)[0]
    st['pos'] = pos + 8
    method = bits(8)

    def tree():
        stack = []
        while True:
            if bits(1):
                if len(stack) < 2:
                    break
                r = stack.pop()
                l_ = stack.pop()
                stack.append((l_, r))
            else:
                stack.append(bits(8))
        return stack[0]

    def read(t):
        while isinstance(t, tuple):
            t = t[1] if bits(1) else t[0]
        return bits(t) if t else 0
    offs, lens = tree(), tree()
    out = bytearray()
    while len(out) < size:
        if not bits(1):
            out.append(bits(8))
            continue
        if method:
            extra = 0
            v = read(offs)
            if v <= 2:
                extra = v + 1
                v = read(offs)
            start = len(out) - v * 4 - extra + 8
        else:
            start = len(out) - read(offs)
        n = read(lens)
        for i in range(n):
            out.append(out[start + i])
    return bytes(out[:size])


class Rom:
    def __init__(self, path):
        self.d = open(path, 'rb').read()
        n = 0
        while True:   # the terminating entry: an offset and four zero fields
            w, a, b, c, e = struct.unpack_from('>IHHHH', self.d, TABLE + n * 12)
            if a == b == c == e == 0 and n > 0x100:
                break
            n += 1
        self.nfiles = n
        self.base = TABLE + (n + 1) * 12
        self.reset()

    def reset(self):
        self.arena = bytearray()
        self.loaded = {}

    def entry(self, i):
        w, ri, cw, re_, dw = struct.unpack_from('>IHHHH', self.d, TABLE + i * 12)
        return w >> 31, w & 0x7FFFFFFF, ri, cw, re_, dw

    def load(self, fid):
        if fid in self.loaded:
            return self.loaded[fid]
        comp, off, ri, cw, re_, dw = self.entry(fid)
        size = dw * 4
        rom = self.base + off
        data = bytearray(vpk0(self.d, rom) if comp else self.d[rom:rom + size])
        data += bytes(size - len(data)) if len(data) < size else b''
        while len(self.arena) % 16:
            self.arena.append(0)
        va = VBASE + len(self.arena)
        self.loaded[fid] = va
        at = len(self.arena)
        self.arena += data
        r = ri
        while r != 0xFFFF:
            p = at + r * 4
            r, tw = struct.unpack_from('>HH', self.arena, p)
            struct.pack_into('>I', self.arena, p, va + tw * 4)
        ids = rom + cw * 4
        r = re_
        while r != 0xFFFF:
            p = at + r * 4
            r, tw = struct.unpack_from('>HH', self.arena, p)
            other = struct.unpack_from('>H', self.d, ids)[0]
            ids += 2
            ov = self.load(other)
            struct.pack_into('>I', self.arena, p, ov + tw * 4)
        return va

    def u8(self, v):
        return self.arena[v - VBASE]

    def u16(self, v):
        return struct.unpack_from('>H', self.arena, v - VBASE)[0]

    def s16(self, v):
        return struct.unpack_from('>h', self.arena, v - VBASE)[0]

    def u32(self, v):
        return struct.unpack_from('>I', self.arena, v - VBASE)[0]

    def valid(self, v, n=4):
        return VBASE <= v and v - VBASE + n <= len(self.arena)


def _rgba16(c):
    return (((c >> 11) & 31) * 255 // 31, ((c >> 6) & 31) * 255 // 31, ((c >> 1) & 31) * 255 // 31, 255 if c & 1 else 0)


def _texel(fmt, siz, raw):
    if fmt == 0:   # RGBA
        if siz == 3:
            return (raw >> 24) & 255, (raw >> 16) & 255, (raw >> 8) & 255, raw & 255
        return _rgba16(raw)
    if fmt == 3:   # IA
        if siz == 0:
            i = ((raw >> 1) & 7) * 255 // 7
            return i, i, i, 255 if raw & 1 else 0
        if siz == 1:
            i = (raw >> 4) * 17
            return i, i, i, (raw & 15) * 17
        return raw >> 8, raw >> 8, raw >> 8, raw & 255
    i = raw * 17 if siz == 0 else raw & 255   # I
    return i, i, i, i


def decode_sprite(rom, v, lut=None):
    """A libultra Sprite at arena address v -> (w, h, rgba) (engine: ssb64_model.c sprite_decode:
    bitmaps laid left to right, wrapping at the sprite's width; odd rows TMEM-swizzled)."""
    if not rom.valid(v, 0x44):
        return None
    w, h = rom.s16(v + 4), rom.s16(v + 6)
    nb = rom.s16(v + 0x28)
    fmt, siz = rom.u8(v + 0x30), rom.u8(v + 0x31)
    lut = lut if lut is not None else rom.u32(v + 0x20)
    bm = rom.u32(v + 0x34)
    if not (0 < w <= 1024 and 0 < h <= 1024 and 0 < nb <= 512) or fmt > 4 or siz > 3 or not rom.valid(bm, 16):
        return None
    if fmt == 2 and not rom.valid(lut, 2):
        return None
    out = bytearray(w * h * 4)
    bitsz = 4 << siz
    x = y = 0
    for i in range(nb):
        b = bm + i * 16
        if not rom.valid(b, 16):
            return None
        bw, bwi, bs, bt = rom.s16(b), rom.s16(b + 2), rom.s16(b + 4), rom.s16(b + 6)
        buf, bh = rom.u32(b + 8), rom.s16(b + 12)
        if bw <= 0 or bh <= 0 or not buf:
            continue
        stride = (bwi * bitsz + 7) // 8
        addr = buf + bt * stride + ((bs * bitsz) >> 3)
        if not rom.valid(addr, stride * bh):
            return None
        for yy in range(bh):
            if y + yy >= h:
                break
            for xx in range(bw):
                if x + xx >= w:
                    break
                bit = xx * bitsz
                off = bit >> 3
                if yy & 1:
                    off ^= 8 if siz == 3 else 4
                a = addr + yy * stride + off
                if siz == 0:
                    raw = (rom.u8(a) >> (0 if bit & 4 else 4)) & 15
                elif siz == 1:
                    raw = rom.u8(a)
                elif siz == 2:
                    raw = rom.u16(a)
                else:
                    raw = rom.u32(a)
                px = _rgba16(rom.u16(lut + raw * 2)) if fmt == 2 else _texel(fmt, siz, raw)
                o = ((y + yy) * w + x + xx) * 4
                out[o:o + 4] = bytes(px)
        x += bw
        if x >= w:
            x = 0
            y += bh
    return w, h, bytes(out)
