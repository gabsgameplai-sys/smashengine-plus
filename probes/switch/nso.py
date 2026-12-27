#!/usr/bin/env python3
"""Research helper for the Ultimate executable: decompress an NSO and list its dynamic symbols.

    nso.py image <main NSO> <out.bin>     flat memory image (text|rodata|data at their offsets, bss zeroed)
    nso.py syms  <main NSO> [pattern]     "offset size type name" for every defined dynamic symbol

Offsets are relative to the module base, which is what Skyline's `getRegionAddress(Text)` and
`nn::ro::LookupSymbol` minus the base give at runtime. The dump lives outside the repo
(probes/switch/NOTES.md); nothing this prints is game data beyond names and offsets.
Needs the `lz4` package (probes/switch/run_probe.py documents the venv).
"""
import fnmatch
import struct
import sys

import lz4.block


def load(path):
    raw = open(path, "rb").read()
    assert raw[:4] == b"NSO0", "not an NSO"
    flags = struct.unpack_from("<I", raw, 0x0C)[0]
    segs = []
    for i, hdr in enumerate((0x10, 0x20, 0x30)):
        foff, moff, size = struct.unpack_from("<III", raw, hdr)
        csize = struct.unpack_from("<I", raw, 0x60 + 4 * i)[0]
        data = raw[foff:foff + csize]
        if flags & (1 << i):
            data = lz4.block.decompress(data, uncompressed_size=size)
        segs.append((moff, size, data))
    bss = struct.unpack_from("<I", raw, 0x3C)[0]
    end = segs[2][0] + segs[2][1] + bss
    img = bytearray(end)
    for moff, size, data in segs:
        img[moff:moff + size] = data
    return img, segs


def dynsyms(img, segs):
    # MOD0 header: text+4 holds the offset of MOD0 from the module base.
    mod0 = struct.unpack_from("<I", img, 4)[0]
    assert img[mod0:mod0 + 4] == b"MOD0"
    dyn = mod0 + struct.unpack_from("<i", img, mod0 + 4)[0]
    tags = {}
    off = dyn
    while True:
        tag, val = struct.unpack_from("<qQ", img, off)
        off += 16
        if tag == 0:
            break
        tags[tag] = val
    strtab, symtab, strsz = tags[5], tags[6], tags[10]
    # DT_GNU_HASH / DT_HASH give the count; symtab ends where strtab begins in these modules.
    n = (strtab - symtab) // 24 if strtab > symtab else 0
    out = []
    for i in range(n):
        name_off, info, other, shndx, value, size = struct.unpack_from("<IBBHQQ", img, symtab + 24 * i)
        if shndx == 0 or value == 0:
            continue
        end = img.index(b"\0", strtab + name_off)
        out.append((value, size, info & 0xF, img[strtab + name_off:end].decode("latin-1")))
    return out


def main():
    cmd, path = sys.argv[1], sys.argv[2]
    img, segs = load(path)
    if cmd == "image":
        open(sys.argv[3], "wb").write(img)
        for name, (moff, size, _) in zip(("text", "rodata", "data"), segs):
            print(f"{name} 0x{moff:08X} size 0x{size:08X}")
    elif cmd == "syms":
        pat = sys.argv[3] if len(sys.argv) > 3 else "*"
        for value, size, typ, name in sorted(dynsyms(img, segs)):
            if fnmatch.fnmatchcase(name, pat):
                print(f"0x{value:08X} {size:6d} {'FUNC' if typ == 2 else 'OBJ ' if typ == 1 else typ} {name}")
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
