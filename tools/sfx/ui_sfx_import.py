#!/usr/bin/env python3
"""ui_sfx_import.py: fills the high-level UI's sound folder (data/ui_sfx/media/, gitignored) from the player's own WAV files.

    python3 tools/sfx/ui_sfx_import.py SRC [--out DIR] [--force]

data/ui_sfx.toml names the files (`file = "UI_29.wav"`); SRC is a folder holding them. Each is written as 16-bit mono PCM WAV (a stereo
file is mixed down, an 8 or 24-bit one converted; the sample rate is kept: the app resamples to its output when it plays). A file SRC lacks
is listed and skipped (that event is then silent). Idempotent: a finished output is kept (--force redoes it).
Python 3 standard library only.
"""
import argparse
import os
import re
import struct
import sys
import wave

HERE = os.path.dirname(os.path.abspath(__file__))


def names(toml):
    with open(toml, encoding="utf-8") as f:
        return sorted(set(re.findall(r'^file\s*=\s*"([^"/\\]+)"', f.read(), re.M)))


def convert(src, dst):
    with wave.open(src) as w:
        ch, width, rate, n = w.getnchannels(), w.getsampwidth(), w.getframerate(), w.getnframes()
        raw = w.readframes(n)
    if width == 1:
        s = [(b - 128) << 8 for b in raw]
    elif width == 2:
        s = list(struct.unpack("<%dh" % (len(raw) // 2), raw))
    elif width == 3:
        s = [int.from_bytes(raw[i:i + 3], "little", signed=True) >> 8 for i in range(0, len(raw), 3)]
    else:
        raise ValueError("unsupported sample width %d" % width)
    if ch > 1:
        s = [sum(s[i:i + ch]) // ch for i in range(0, len(s) - ch + 1, ch)]
    with wave.open(dst, "wb") as o:
        o.setnchannels(1), o.setsampwidth(2), o.setframerate(rate)
        o.writeframes(struct.pack("<%dh" % len(s), *[max(-32768, min(32767, v)) for v in s]))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("src")
    ap.add_argument("--out", default=os.path.join(HERE, "..", "..", "data", "ui_sfx", "media"))
    ap.add_argument("--force", action="store_true")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    missing = []
    for f in names(os.path.join(a.out, "..", "..", "ui_sfx.toml")):
        src, dst = os.path.join(a.src, f), os.path.join(a.out, f)
        if os.path.exists(dst) and not a.force:
            continue
        if not os.path.exists(src):
            missing.append(f)
            continue
        convert(src, dst)
        print("wrote", dst)
    if missing:
        print("not in SRC (those events stay silent):", ", ".join(missing))
    return 0


if __name__ == "__main__":
    sys.exit(main())
