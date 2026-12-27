#!/usr/bin/env python3
"""Compare the sounds our Melee sim emitted (meleesim --sfx-out) with the ones the game played
(a Dolphin trace's per-tick "sfx" list, probes/TRACE.md §2.5), tick by tick.

    tools/sfxdiff.py EXPECTED.jsonl OURS.sfx.jsonl [--from T] [--to T] [-v]

A play matches when both have it on the same tick with the same id and owner port. Random picks
(our MSFX_F_RANDOM plays: the smash voice, 0x26, the damage voices, the sword clank) are drawn from
another stream than the game's HSD_Randi, so they match on (tick, port, track) instead, and the
report counts how many also drew the same id. Sounds our sim doesn't make by design are listed
apart, not as misses: the interface's (the countdown, via if_*), the crowd's (channels 5 and 6)
and the ones the trace can't attribute to a fighter.

Exit status 0 when every play of the game's that our sim is responsible for matched and we played
nothing extra.
"""
import argparse
import json
import sys
from collections import defaultdict


def load_trace(path):
    plays, stops = defaultdict(list), defaultdict(list)
    for line in open(path):
        r = json.loads(line)
        t = r["tick"]
        for s in r.get("sfx", []):
            if s["type"] == "play":
                plays[t].append(s)
            else:
                stops[t].append(s)
    return plays, stops


def load_ours(path):
    plays, stops, bgm = defaultdict(list), defaultdict(list), []
    for line in open(path):
        r = json.loads(line)
        if r["type"] == "play":
            plays[r["tick"]].append(r)
        elif r["type"] == "stop":
            stops[r["tick"]].append(r)
        else:
            bgm.append(r)
    return plays, stops, bgm


RANDOM = 1 << 5


def not_ours(s):
    """Plays the game makes that the sim doesn't emit by design."""
    via = s.get("via", [])
    if s.get("channel") in (5, 6):
        return "crowd"
    if any(v.startswith("if_") or v.startswith("un_") for v in via[:2]):
        return "interface"
    if s.get("port") is None and not any(v.startswith(("lbColl_", "ft", "Item_", "it_")) for v in via):
        return "unattributed"
    return None


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("expected")
    ap.add_argument("ours")
    ap.add_argument("--from", dest="t0", type=int, default=0)
    ap.add_argument("--to", dest="t1", type=int, default=1 << 30)
    ap.add_argument("-v", action="store_true")
    a = ap.parse_args()
    gp, gs = load_trace(a.expected)
    op, os_, bgm = load_ours(a.ours)
    ticks = sorted(t for t in set(gp) | set(op) if a.t0 <= t <= a.t1)
    matched = random_matched = random_same = 0
    missing, extra, skipped = [], [], defaultdict(int)
    for t in ticks:
        game = []
        for s in gp.get(t, []):
            why = not_ours(s)
            if why:
                skipped[why] += 1
            else:
                game.append(s)
        ours = list(op.get(t, []))
        # exact matches first
        for s in list(game):
            port = s.get("port")
            for o in ours:
                if o["id"] == s["id"] and (port is None or o["port"] == port):
                    ours.remove(o)
                    game.remove(s)
                    matched += 1
                    break
        # random picks: same owner and track
        for s in list(game):
            port = s.get("port")
            # our per-owner tracks are the base (0x1E, ...); the game's is base + 2 * port + sub
            base = s["track"] - 2 * (port or 0) - s.get("sub", 0) if s["track"] >= 0x1E else s["track"]
            for o in ours:
                if (o["flags"] & RANDOM) and o["port"] == port and o["track"] == base:
                    ours.remove(o)
                    game.remove(s)
                    random_matched += 1
                    random_same += o["id"] == s["id"]
                    break
        missing += [(t, s) for s in game]
        extra += [(t, o) for o in ours]
    ok = not missing and not extra
    total = matched + random_matched + len(missing)
    print(f"{a.expected}: {matched + random_matched}/{total} of the game's fighter sounds matched "
          f"({matched} exact, {random_matched} random picks by owner and track, {random_same} of them the same id); "
          f"{len(missing)} missing, {len(extra)} extra; not ours by design: "
          + (", ".join(f"{k} {v}" for k, v in sorted(skipped.items())) or "none"))
    for t, s in missing:
        via = " < ".join(v.split("+")[0] for v in s.get("via", [])[:3])
        print(f"  missing t{t}: id {s['id']} port {s.get('port')} track {s['track']}  ({via})")
    for t, o in extra:
        print(f"  extra   t{t}: id {o['id']} port {o['port']} track {o['track']} flags {o['flags']}")
    if a.v:
        for t in sorted(gs):
            for s in gs[t]:
                print(f"  game stop t{t}: {s['type']} track {s.get('track')} ids {s['ids']}")
        for t in sorted(os_):
            for s in os_[t]:
                print(f"  our stop  t{t}: port {s['port']} mask {s['mask']:#x} flags {s['flags']}")
        for b in bgm:
            print(f"  music: roll {b['roll']} -> {b['song']}")
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
