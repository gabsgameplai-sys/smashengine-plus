#!/usr/bin/env python3
"""Compare the game's effect requests with ours, tick by tick (docs/porting/ultimate.md section J, "Comparing with the game").

    tools/ult_fxcmp.py GAME.log OURS.fx.jsonl [--shift N] [--ports 0,1] [--names NAMES.txt] [--all]

GAME.log   the probe's `<out>.log` of a run with `run_probe.py --fxlog` (lines `fxl {json}`, plugin/src/fxlog.rs)
OURS       `ultimatesim ... --fx-out FILE` (one JSON line per effect-script command, ult_vfx_life_log)
Both sides are reduced to (tick, port, effect hash): the game's req / req_on_joint / req_follow / req_attach_ground /
req_time* / req_emit; ours the start commands of the fighters' effect scripts. The game's tick is the probe's last
started record when the call ran: the offset to ours is found by trying shifts -3..3 (or --shift). Rows:
  both       the same hash at the same tick (after the shift)
  GAME ONLY  the game requested it, our script walk did not
  OURS ONLY  we start it, the game did not
  EARLY/LATE the same hash starts within +-3 ticks of one another (the delta is printed)
--names takes `hash name` lines (ulteffecttool list output, or the output of this script's --dump-names) to print
names for game-only hashes. Game hashes are masked to 40 bits (the Hash40: crc32 | len << 32).
"""
import argparse
import collections
import json
import sys

START_OPS = {"req", "req_on_joint", "req_follow", "req_attach_ground", "req_time", "req_time_follow", "req_emit", "req_continual"}


def load_game(path, ports):
    out = []
    for line in open(path, errors="replace"):
        if not line.startswith("fxl "):
            continue
        try:
            r = json.loads(line[4:])
        except ValueError:
            continue
        if ports is not None and r["port"] not in ports:
            continue
        out.append(r)
    return out


def load_ours(path, ports):
    out = []
    for line in open(path):
        try:
            r = json.loads(line)
        except ValueError:
            continue
        r["port"] = r["ent"] if r["ent"] < 2 else -1   # (weapons: the game logs them as port -1)
        if ports is not None and r["port"] not in ports:
            continue
        out.append(r)
    return out


def hnum(s):
    return int(s, 16) & 0xFFFFFFFFFF


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("game")
    ap.add_argument("ours")
    ap.add_argument("--shift", type=int, default=None, help="game tick = our tick + SHIFT (default: the best of -3..3)")
    ap.add_argument("--ports", default="0,1")
    ap.add_argument("--names")
    ap.add_argument("--ticks", help="A-B: only the game ticks in this range")
    ap.add_argument("--ops", action="store_true", help="also list the game's kills")
    args = ap.parse_args()
    ports = {int(p) for p in args.ports.split(",")} if args.ports else None
    names = {}
    if args.names:
        for l in open(args.names):
            p = l.split(None, 1)
            if len(p) == 2:
                try:
                    names[hnum(p[0])] = p[1].strip()
                except ValueError:
                    pass
    g = [r for r in load_game(args.game, ports) if r["op"] in START_OPS]
    o = [r for r in load_ours(args.ours, ports) if r["op"] == "start"]
    for r in o:
        names[hnum(r["hash"])] = r["name"]
    gk = collections.Counter((r["t"], r["port"], hnum(r["hash"])) for r in g)
    ok_ = collections.Counter((r["t"], r["port"], hnum(r["hash"])) for r in o)

    def score(sh):
        return sum(min(c, ok_.get((t - sh, p, h), 0)) for (t, p, h), c in gk.items())

    best = max(range(-3, 4), key=score) if args.shift is None else args.shift
    print("shift (game tick - our tick): %d   matching starts %d of game %d / ours %d" % (best, score(best), len(g), len(o)))
    lo, hi = (None, None)
    if args.ticks:
        lo, hi = (int(x) for x in args.ticks.split("-"))
    rows = []
    og = collections.Counter({(t + best, p, h): c for (t, p, h), c in ok_.items()})
    gg = collections.Counter(gk)
    both = collections.Counter()
    for k in list(gg):
        m = min(gg[k], og.get(k, 0))
        if m:
            both[k] = m
            gg[k] -= m
            og[k] -= m
    gg += collections.Counter()
    og += collections.Counter()
    # pair the leftovers by hash within 3 ticks
    near = []
    for (t, p, h), c in list(gg.items()):
        for d in (1, -1, 2, -2, 3, -3):
            k = (t + d, p, h)
            while gg[(t, p, h)] > 0 and og.get(k, 0) > 0:
                gg[(t, p, h)] -= 1
                og[k] -= 1
                near.append((t, p, h, d))
    for (t, p, h), c in sorted(both.items()):
        rows.append((t, p, "both", h, ""))
    for t, p, h, d in near:
        rows.append((t, p, "LATE" if d > 0 else "EARLY", h, "ours %+d ticks from the game's" % d))
    for (t, p, h), c in gg.items():
        for _ in range(c):
            rows.append((t, p, "GAME ONLY", h, ""))
    for (t, p, h), c in og.items():
        for _ in range(c):
            rows.append((t, p, "OURS ONLY", h, ""))
    rows.sort()
    cnt = collections.Counter()
    for t, p, kind, h, note in rows:
        if lo is not None and not lo <= t <= hi:
            continue
        cnt[kind] += 1
        print("t%-5d port %d  %-9s %#012x %-28s %s" % (t, p, kind, h, names.get(h, "?"), note))
    print("summary:", dict(cnt))
    if args.ops:
        for r in load_game(args.game, ports):
            if r["op"] not in START_OPS:
                print("t%-5d port %d  %s %s" % (r["t"], r["port"], r["op"], {k: v for k, v in r.items() if k not in ("t", "n", "op", "port")}))


if __name__ == "__main__":
    main()
