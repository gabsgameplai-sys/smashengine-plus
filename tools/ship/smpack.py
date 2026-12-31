#!/usr/bin/env python3
"""smpack.py — file packs (.smpack, engine/core/sm_filepack.h): a folder's files in one file, stored as they are.

  smpack.py build PACK FOLDER [NAME...]   the folder's files (every file under it, or the NAMEs given, relative to it) into PACK
  smpack.py list PACK                     the entries: size, time, name; then the count and the total
  smpack.py extract PACK FOLDER           the entries written out as loose files under FOLDER (their times kept)
  smpack.py verify PACK FOLDER            every entry's bytes equal to FOLDER's loose file of its name

The app reads "<folder>.smpack" in place of "<folder>/" when a file isn't there loose (smfile_read), so a pack built from
data_night/themes/weeb_trash/media is data_night/themes/weeb_trash/media.smpack. tools/ship/ship.py's slim step builds the bundles' packs with
write_pack; nothing in the repo is ever a pack.
"""
import os
import struct
import sys

MAGIC = b"SMPACK01"
HEADER = struct.Struct("<8sIIQ")      # magic, count, reserved, index bytes
ENTRY = struct.Struct("<QQqH")        # offset, size, mtime, name length (then the name)


def name_ok(name):
    if not name or name.startswith("/") or "\\" in name or len(name.encode("utf-8")) >= 1024:
        return False
    return all(p not in ("", ".", "..") for p in name.split("/"))


def write_pack(out, files):
    """files: (name, path) pairs. The pack written to out (through out.part, then renamed). Returns (count, bytes)."""
    items = sorted(((n.encode("utf-8"), n, p) for n, p in files), key=lambda t: t[0])
    for i, (b, n, _) in enumerate(items):
        if not name_ok(n):
            raise ValueError("smpack: not a pack name: %r" % n)
        if i and items[i - 1][0] == b:
            raise ValueError("smpack: %s twice" % n)
    ixn = sum(ENTRY.size + len(b) for b, _, _ in items)
    off = HEADER.size + ixn
    index = bytearray()
    sizes = []
    for b, n, p in items:
        st = os.stat(p)
        index += ENTRY.pack(off, st.st_size, int(st.st_mtime), len(b)) + b
        sizes.append(st.st_size)
        off += st.st_size
    tmp = out + ".part"
    with open(tmp, "wb") as f:
        f.write(HEADER.pack(MAGIC, len(items), 0, ixn))
        f.write(index)
        for (b, n, p), sz in zip(items, sizes):
            with open(p, "rb") as g:
                data = g.read()
            if len(data) != sz:
                raise IOError("smpack: %s changed while packing" % p)
            f.write(data)
    os.replace(tmp, out)
    return len(items), off


def read_index(pack):
    """[(name, offset, size, mtime)] in the pack's order; raises ValueError on a damaged pack."""
    total = os.path.getsize(pack)
    with open(pack, "rb") as f:
        h = f.read(HEADER.size)
        if len(h) != HEADER.size:
            raise ValueError("smpack: %s: too short" % pack)
        magic, n, _, ixn = HEADER.unpack(h)
        if magic != MAGIC or ixn > total - HEADER.size:
            raise ValueError("smpack: %s: not a pack" % pack)
        ix = f.read(ixn)
    out, at, prev = [], 0, None
    for _ in range(n):
        off, size, mtime, l = ENTRY.unpack_from(ix, at)
        at += ENTRY.size
        b = ix[at:at + l]
        at += l
        name = b.decode("utf-8")
        if len(b) != l or off + size > total or not name_ok(name) or (prev is not None and prev >= b):
            raise ValueError("smpack: %s: a damaged entry (%r)" % (pack, name))
        prev = b
        out.append((name, off, size, mtime))
    return out


def read_entry(pack, entry):
    with open(pack, "rb") as f:
        f.seek(entry[1])
        return f.read(entry[2])


def all_files(folder):
    out = []
    for d, dirs, files in os.walk(folder):
        dirs.sort()
        for x in sorted(files):
            p = os.path.join(d, x)
            out.append((os.path.relpath(p, folder).replace(os.sep, "/"), p))
    return out


def main():
    a = sys.argv[1:]
    if len(a) >= 3 and a[0] == "build":
        files = [(n, os.path.join(a[2], n)) for n in a[3:]] if len(a) > 3 else all_files(a[2])
        n, b = write_pack(a[1], files)
        print("%s: %d files, %d bytes" % (a[1], n, b))
    elif len(a) == 2 and a[0] == "list":
        ix = read_index(a[1])
        for name, off, size, mtime in ix:
            print("%10d %10d  %s" % (size, mtime, name))
        print("%d files, %d bytes of files" % (len(ix), sum(e[2] for e in ix)))
    elif len(a) == 3 and a[0] == "extract":
        for e in read_index(a[1]):
            p = os.path.join(a[2], *e[0].split("/"))
            os.makedirs(os.path.dirname(p), exist_ok=True)
            with open(p, "wb") as f:
                f.write(read_entry(a[1], e))
            os.utime(p, (e[3], e[3]))
    elif len(a) == 3 and a[0] == "verify":
        bad = 0
        ix = read_index(a[1])
        for e in ix:
            p = os.path.join(a[2], *e[0].split("/"))
            if not os.path.isfile(p) or open(p, "rb").read() != read_entry(a[1], e):
                print("differs: %s" % e[0])
                bad += 1
        print("%d entries, %d differ" % (len(ix), bad))
        sys.exit(1 if bad else 0)
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
