#!/usr/bin/env python3
"""benchsum.py: one line per screen from a run's stutter CSV ($SM_STUTTER_CSV), with run.sh's CPU and RSS samples.

  benchsum.py NAME.csv [NAME.rss] [--where match] [--skip N]

Per `where` (css, match, ...): frames, fps (frames over their summed time), frame-time p50 / p95 / p99 / max, the sim's
ms per tick (tick_ms over ticks), render and swap ms per frame (means), and the frames over 1.5 refreshes (25 ms); then the game's speed (game time over wall time) and the ticks a frame.
--skip N leaves out each screen's first N frames (the warm-up: a screen's first frames build its programs and uploads).
With NAME.rss: the peak RSS and the app's CPU over the run (% of one core; jiffies at 100 Hz) and the machine's.
"""
import csv
import sys


def pct(v, p):
    if not v:
        return 0.0
    v = sorted(v)
    return v[min(len(v) - 1, int(p / 100.0 * len(v)))]


args = sys.argv[1:]
where_only, skip = None, 0
if "--where" in args:
    i = args.index("--where"); where_only = args[i + 1]; del args[i:i + 2]
if "--skip" in args:
    i = args.index("--skip"); skip = int(args[i + 1]); del args[i:i + 2]
rows = list(csv.DictReader(open(args[0])))
by = {}
for r in rows:
    by.setdefault(r["where"], []).append(r)
for w, rs in by.items():
    if where_only and w != where_only:
        continue
    rs = rs[skip:]
    if not rs:
        continue
    dt = [float(r["dt_ms"]) for r in rs]
    ticks = sum(int(r["ticks"]) for r in rs)
    tick_ms = sum(float(r["tick_ms"]) for r in rs)
    print(f"{w:10s} frames {len(rs):6d}  fps {1000.0 * len(rs) / max(sum(dt), 1e-9):6.1f}  "
          f"frame ms p50 {pct(dt, 50):6.1f} p95 {pct(dt, 95):6.1f} p99 {pct(dt, 99):6.1f} max {max(dt):7.1f}  "
          f"sim ms/tick {tick_ms / max(ticks, 1):6.2f} (worst {max(float(r['tick_max_ms']) for r in rs):6.1f})  "
          f"render {sum(float(r['render']) for r in rs) / len(rs):6.2f}  swap {sum(float(r['swap']) for r in rs) / len(rs):6.2f}  "
          f"ticks {ticks}  >25ms {sum(1 for d in dt if d > 25.0)}")
    # the game's speed against the wall (1.00: real time; ticks over the frames' summed time at 60 a second) and ticks a drawn frame
    tpf = {}
    for r in rs:
        k = min(int(r["ticks"]), 4)
        tpf[k] = tpf.get(k, 0) + 1
    print(f"{'':10s} speed {ticks / 60.0 / max(sum(dt) / 1000.0, 1e-9):5.2f}  ticks a frame " +
          " ".join(f"{k}{'+' if k == 4 else ''}: {100.0 * n / len(rs):.0f}%" for k, n in sorted(tpf.items())))
if len(args) > 1:
    s = [l.split() for l in open(args[1]) if len(l.split()) >= 8]
    if len(s) >= 2:
        t0, t1 = float(s[0][0]), float(s[-1][0])
        app = (int(s[-1][3]) - int(s[0][3])) / 100.0
        busy = int(s[-1][5]) - int(s[0][5]); tot = int(s[-1][6]) - int(s[0][6])
        print(f"rss peak {max(int(x[2]) for x in s) / 1024:.0f} MB  app CPU {100 * app / max(t1 - t0, 1e-9):.0f}% of a core  "
              f"machine {100 * busy / max(tot, 1):.0f}% busy over {t1 - t0:.0f} s")
