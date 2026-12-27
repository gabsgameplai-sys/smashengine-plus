#!/usr/bin/env python3
"""ultwin: the --ignore-ticks windows that cover a scenario's remaining differences (from the tracediff report that
tools/ult/ultdiff / ultfit leave next to the run), so a window is written from the data and not by hand.

    tools/ult/ultwin.py SCENARIO [--to-tick] [--fields PATTERN,...]

prints one suite.sh DIFFX line: `--ignore-ticks 'field:from-to'` for each differing field (player prefix and list indexes
folded to *, contiguous ticks merged), or with --to-tick `--to-tick N` for the last tick before the first difference.
The window is only a transcription of what differs: name its cause in a divergence entry."""
import os, re, subprocess, sys

ROOT = os.path.realpath(os.path.join(os.path.dirname(os.path.realpath(__file__)), "..", ".."))


def report_path(scen):
    import hashlib
    h = hashlib.md5(ROOT.encode()).hexdigest()[:8]
    return "/tmp/smashengine/ultdiff/%s/ultimate/%s.diff" % (h, scen)


def fold(key):
    key = re.sub(r"^p\d+\.", "", key)
    return ".".join("*" if p.isdigit() else p for p in key.split("."))


def read(path):
    ticks = {}
    cur = None
    for line in open(path):
        m = re.match(r"tick (\d+):", line)
        if m:
            cur = int(m.group(1))
            continue
        m = re.match(r"\s+(\S+):\s+expected", line)
        if m and cur is not None:
            ticks.setdefault(fold(m.group(1)), set()).add(cur)
    return ticks


def merge(ts, gap=0):
    out = []
    for t in sorted(ts):
        if out and t <= out[-1][1] + 1 + gap:
            out[-1][1] = t
        else:
            out.append([t, t])
    return out


def main():
    scen = sys.argv[1]
    path = report_path(scen)
    ticks = read(path)
    if not ticks:
        print("# no differences")
        return
    if "--to-tick" in sys.argv:
        print("--to-tick %d" % (min(min(v) for v in ticks.values()) - 1))
        return
    pats = sys.argv[sys.argv.index("--fields") + 1].split(",") if "--fields" in sys.argv else None
    parts = []
    for f in sorted(ticks):
        if pats and not any(re.fullmatch(p.replace("*", ".*"), f) for p in pats):
            continue
        for a, b in merge(ticks[f]):
            parts.append("--ignore-ticks '%s:%d-%d'" % (f, a, b))
    print(" ".join(parts))


if __name__ == "__main__":
    main()
