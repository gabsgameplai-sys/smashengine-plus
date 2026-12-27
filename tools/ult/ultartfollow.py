#!/usr/bin/env python3
"""ultartfollow.py: which articles follow their owner's motion (docs/porting/ult-effects/FORMAT.md, claim ult.model.motion-follow-article).

    tools/ult/ultartfollow.py [FIGHTER ...] [--traces DIR] [--every N] [--min N]

Reads the recorded Ultimate traces (SM_TRACES or <repo>/build-sim/ultimate, sp_<fighter>_*.jsonl) and, for every article row the probe lists
(items owned by a fighter port), counts the records where the article plays its owner's motion while visible, and how often "visible" equals
"its motion is the owner's" (the whip's rule: 99.6 % over Simon's recordings). An article near 100 % that the sim does not make is a candidate
for ult_vfx_models.c kFollow (check that its place is the owner's too). The probe's kind names are not reliable (the whip is listed as
"buddy_bomb"): read the kind number. Exit status 0; the table is the result.
"""
import argparse
import collections
import glob
import json
import os

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("fighters", nargs="*")
    ap.add_argument("--traces", default=os.environ.get("SM_TRACES", os.path.join(ROOT, "build-sim")))
    ap.add_argument("--every", type=int, default=3, help="read every Nth record (default 3)")
    ap.add_argument("--min", type=int, default=5, help="list articles with at least this many same-motion visible records")
    a = ap.parse_args()
    d = a.traces if os.path.basename(a.traces.rstrip("/")) == "ultimate" else os.path.join(a.traces, "ultimate")
    pats = ["sp_%s_*.jsonl" % f for f in a.fighters] or ["sp_*.jsonl"]
    files = sorted({p for pat in pats for p in glob.glob(os.path.join(d, pat))})
    stat = collections.defaultdict(lambda: [0, 0, 0, set()])
    for f in files:
        with open(f) as fh:
            for i, line in enumerate(fh):
                if i % a.every:
                    continue
                r = json.loads(line)
                fs = r.get("fighters") or []
                for it in r.get("items") or []:
                    o = it.get("owner")
                    if o is None or o >= len(fs):
                        continue
                    u = it.get("x", {}).get("ultimate", {})
                    fm = fs[o].get("x", {}).get("ultimate", {}).get("motion")
                    if not fm or "motion" not in u:
                        continue
                    s = stat[(fs[o].get("char"), it.get("kind"), it.get("kind_name"))]
                    same, vis = u["motion"] == fm, bool(u.get("visible"))
                    s[0] += 1
                    s[1] += same and vis
                    s[2] += same == vis
                    s[3].add(os.path.basename(f))
    print("%-12s %5s %-24s %8s %8s %7s %5s" % ("owner", "kind", "probe name", "records", "followed", "agrees", "scen"))
    for k, s in sorted(stat.items(), key=lambda kv: -kv[1][1]):
        if s[1] >= a.min:
            print("%-12s %5s %-24s %8d %8d %6.1f%% %5d" % (k[0], k[1], k[2], s[0], s[1], 100.0 * s[2] / s[0], len(s[3])))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
