#!/usr/bin/env python3
"""brawl_enemy_runs.py: the Subspace enemies' status runs, the game's next to ours.

    brawl_enemy_runs.py GAME.jsonl [OURS.log] [--kind K] [--seq N] [--from F] [--to F]

GAME.jsonl is the Dolphin probe's adventure trace (probes/dolphin/run_probe.py --adventure ... --out GAME.jsonl: one line per game frame in
the level, its "enemies" with status, motion, position, facing and hit points). OURS.log is the app's stderr with SM_ENEMY_LOG=1 (lines
"enemy E kind K: status S (motion M) at T, x X facing F"). Both are cut into runs (an enemy in one status for d frames / ticks) and printed
per kind and status: count, shortest / median / longest run, the share of 1-frame runs; then, with --seq N, each enemy's first N runs
as "status x frames". The two setups differ (a level's placement and its player against our debug spawn), so this pairs statistics,
not frames: a status the game holds for 60 frames that ours leaves after 1 shows at once.
"""
import argparse, collections, json, re, statistics, sys

OURS_RE = re.compile(r"^enemy (\d+) kind (\d+): status (\d+) \(motion ([^)]*)\) at (\d+), x (-?[\d.]+) facing (\w+)")


def game_runs(path, lo, hi):
    """{(kind, enemy task): [(status, start frame, frames, motion, x at start, facing)]} from the probe's adventure trace."""
    runs = collections.defaultdict(list)
    last = {}
    for line in open(path):
        r = json.loads(line)
        f = r["frame"]
        if f < lo or f > hi:
            continue
        seen = set()
        for e in r["enemies"]:
            if "kind" not in e:   # (an enemy's weapon row, BRAWL_PROBE_EMWEAPONS)
                continue
            key = (e["kind"], e["task"])
            seen.add(key)
            cur = runs[key]
            if key in last and cur and cur[-1][0] == e["status"] and last[key] == f - 1:
                cur[-1][2] += 1
            else:
                cur.append([e["status"], f, 1, e["motion"], round(e["pos"][0], 1), "right" if e["lr"] > 0 else "left"])
            last[key] = f
    return runs


def ours_runs(path, lo, hi):
    runs = collections.defaultdict(list)
    for line in open(path, errors="replace"):
        m = OURS_RE.match(line)
        if not m:
            continue
        ent, kind, st, mot, t, x, fc = m.groups()
        t = int(t)
        if t < lo or t > hi:
            continue
        key = (int(kind), int(ent))
        cur = runs[key]
        if cur:
            cur[-1][2] = t - cur[-1][1]
        cur.append([int(st), t, None, mot, float(x), fc])
    for cur in runs.values():   # (the last status of each enemy has no end: left out of the durations)
        if cur and cur[-1][2] is None:
            cur.pop()
    return runs


def table(name, runs, kind):
    by = collections.defaultdict(list)
    for (k, _), cur in runs.items():
        if kind is not None and k != kind:
            continue
        for st, _, d, *_ in cur:
            if d:
                by[(k, st)].append(d)
    print(f"== {name}: {sum(1 for k in runs if kind is None or k[0] == kind)} enemies")
    print(f"{'kind':>4} {'status':>6} {'n':>4} {'min':>5} {'med':>6} {'max':>5} {'1-frame':>7}")
    for (k, st), ds in sorted(by.items()):
        print(f"{k:>4} {st:>6} {len(ds):>4} {min(ds):>5} {statistics.median(ds):>6g} {max(ds):>5} {sum(d == 1 for d in ds):>7}")


def seqs(name, runs, kind, n):
    for (k, ent), cur in sorted(runs.items()):
        if kind is not None and k != kind:
            continue
        s = " ".join(f"{st}x{d}" for st, _, d, *_ in cur[:n])
        print(f"{name} kind {k} enemy {ent} (from {cur[0][1] if cur else '-'}, x {cur[0][4] if cur else '-'}): {s}")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("game")
    ap.add_argument("ours", nargs="?")
    ap.add_argument("--kind", type=int)
    ap.add_argument("--seq", type=int, default=0, help="print each enemy's first N runs")
    ap.add_argument("--from", dest="lo", type=int, default=0)
    ap.add_argument("--to", dest="hi", type=int, default=1 << 30)
    a = ap.parse_args()
    g = game_runs(a.game, a.lo, a.hi)
    table("game", g, a.kind)
    if a.seq:
        seqs("game", g, a.kind, a.seq)
    if a.ours:
        o = ours_runs(a.ours, 0, 1 << 30)
        table("ours", o, a.kind)
        if a.seq:
            seqs("ours", o, a.kind, a.seq)


if __name__ == "__main__":
    sys.exit(main())
