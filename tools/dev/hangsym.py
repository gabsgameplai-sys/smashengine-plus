#!/usr/bin/env python3
"""hangsym.py — name the frames of a log's "hang:" stacks (engine/frontend/app/hangwatch.h).

    tools/dev/hangsym.py LOG EXE [--nm NM] [--module NAME]

A Windows log gives each frame as module+offset only. This reads the exe's symbol table with nm (llvm-nm or a
mingw nm: `--nm`), adds the image base from its PE header to each offset of that module and prints every
"hang:" line again with the nearest symbol after each of the module's frames. Other modules' frames (the
system's DLLs, the driver's) are left as they are. Works for a macOS or Linux binary too (no image base then:
the offsets are the symbols' addresses).
"""
import argparse
import bisect
import re
import struct
import subprocess
import sys


def image_base(path):
    with open(path, "rb") as f:
        b = f.read(4096)
    if b[:2] != b"MZ":
        return 0
    pe = struct.unpack_from("<I", b, 0x3C)[0]
    magic = struct.unpack_from("<H", b, pe + 24)[0]
    return struct.unpack_from("<Q", b, pe + 24 + 24)[0] if magic == 0x20B else struct.unpack_from("<I", b, pe + 24 + 28)[0]


def symbols(path, nm):
    out = subprocess.run([nm, "--defined-only", path], capture_output=True, text=True, check=True).stdout
    syms = []
    for line in out.splitlines():
        p = line.split()
        if len(p) >= 3 and p[1].lower() in ("t", "w"):
            try:
                syms.append((int(p[0], 16), p[2]))
            except ValueError:
                pass
    syms.sort()
    return syms


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("log")
    ap.add_argument("exe")
    ap.add_argument("--nm", default="nm")
    ap.add_argument("--module", default=None, help="the module name in the log (default: the exe's file name)")
    a = ap.parse_args()
    mod = a.module or re.split(r"[\\/]", a.exe)[-1]
    base = image_base(a.exe)
    syms = symbols(a.exe, a.nm)
    addrs = [s[0] for s in syms]
    pat = re.compile(re.escape(mod) + r"\+0x([0-9a-fA-F]+)")

    def name(m):
        addr = base + int(m.group(1), 16)
        i = bisect.bisect_right(addrs, addr) - 1
        if i < 0:
            return m.group(0)
        return "%s(%s+%d)" % (m.group(0), syms[i][1], addr - syms[i][0])

    with open(a.log, errors="replace") as f:
        for line in f:
            if "hang:" in line:
                sys.stdout.write(pat.sub(name, line))


if __name__ == "__main__":
    main()
