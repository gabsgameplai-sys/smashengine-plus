#!/usr/bin/env python3
"""netsoak.py: a long rollback session's logs, one table per match (research/perf/rollback_pacing.md "NET-SOAK").

    netsoak.py summary NAME=LOG [NAME=LOG ...] [--hitch-ms 50] [--json OUT]

Each LOG is one peer's app log (its --log-dir file or its captured output) from the same room; NAME labels it (studio, win,
laptop). Per match (counted by each log's `match start:` lines, so every peer's n-th match is the same match) it prints:

  - load: per peer, LOADING's length, when its own side was ready (assets, models, programs, effects and sound: the `match start:`
    line), how long it then waited for the room's ready frames, and whose ready frame came last as that peer saw it;
  - play: per peer, from its `netpace:` lines (every 10 s of a match): frame-time p99 and max, slow frames, stalls and whom they
    waited on (and how many of those while that peer said it was in a long frame: its hitch, not the network), rollbacks and the
    deepest, the worst resim, the highest ping and jitter;
  - hitches: each peer's frames over --hitch-ms in the match with their cause (the stutter log's HITCH lines), and the gaps
    (the `GAP waiting for streams` lines: a stall of 1 s or more).

A stall is put down to a peer's hitch when that peer logged a HITCH within the stall's ticks (or said it was busy); to the
network otherwise. The app writes the lines this reads with no environment set (the netpace lines in every room); the bots,
sequences and themes that make a soak are the app's dev options (--bot, $SM_BOT_SEQ, $SM_BOT_STAGES, $SM_BOT_FIGHT,
$SM_THEME_AT; docs in rollback_pacing.md).
"""
import json
import re
import sys

MATCH_START = re.compile(r"match start: (\d+) ms after the stage was drawn \(LOADING at least \d+ ticks; waited (\d+) ms for the room's ready frames\)"
                         r" \| here: assets at (\d+) ms, models at (\d+) ms \((\d+) of (\d+)\), programs at (\d+) ms \((\d+) built, (\d+) ms compiling\)"
                         r"(?:, effects and sound at (\d+) ms, all at (\d+) ms(?: \(programs still building\))? \| ready frames seen: (.*))?")
NETPACE = re.compile(r"netpace: ([\d.]+) s, (\d+) frames: interval p50 ([\d.]+) p95 ([\d.]+) p99 ([\d.]+) max ([\d.]+) ms; on-time frames repeating a tick (\d+), "
                     r"skipping one (\d+); slow frames (\d+), paused (\d+); holds (\d+), ticks given back (\d+), stalls (\d+); rollbacks (\d+) \((\d+) ticks, deepest (\d+)\), "
                     r"resim max ([\d.]+) ms")
PEERS = re.compile(r"P(\d) waited on (\d+) \(busy (\d+)\), ping (\d+) jitter (\d+) ms")
HITCH = re.compile(r"HITCH: frame took ([\d.]+) ms .* at tick (\d+) \[(\w+)\]: (.*)")
GAP = re.compile(r"GAP waiting for streams ([0-9a-f]+) since ([\d.]+) s at tick (\d+)")
READY = re.compile(r"P(\d)( \(here\))? (\d+) ms( \(the last\))?")


def parse(path):
    """The log's matches: a list of dicts (the load, then the play until the next match's LOADING)."""
    matches = []
    cur = None
    pre_hitches = []   # (hitches during a LOADING: they belong to the next match's load)
    for line in open(path, errors="replace"):
        m = MATCH_START.search(line)
        if m:
            g = m.groups()
            cur = {"load_ms": int(g[0]), "waited_ms": int(g[1]), "assets_ms": int(g[2]), "models_ms": int(g[3]), "programs_ms": int(g[6]),
                   "programs": int(g[7]), "compile_ms": int(g[8]), "present_ms": int(g[9]) if g[9] else None, "own_ms": int(g[10]) if g[10] else None,
                   "ready": {}, "last": None, "netpace": [], "hitches": [], "load_hitches": pre_hitches, "gaps": []}
            pre_hitches = []
            if g[11]:
                for r in READY.finditer(g[11]):
                    cur["ready"][int(r.group(1))] = int(r.group(3))
                    if r.group(4):
                        cur["last"] = int(r.group(1))
            matches.append(cur)
            continue
        m = NETPACE.search(line)
        if m and cur is not None:
            g = m.groups()
            cur["netpace"].append({"secs": float(g[0]), "frames": int(g[1]), "p99": float(g[4]), "max": float(g[5]), "judder": int(g[6]) + int(g[7]),
                                   "slow": int(g[8]), "paused": int(g[9]), "stalls": int(g[12]), "rollbacks": int(g[13]), "resim_ticks": int(g[14]),
                                   "deepest": int(g[15]), "resim_max": float(g[16]), "peers": {}})
            continue
        if "netpace:   peers:" in line and cur is not None and cur["netpace"]:
            for p in PEERS.finditer(line):
                cur["netpace"][-1]["peers"][int(p.group(1))] = {"wait": int(p.group(2)), "busy": int(p.group(3)), "ping": int(p.group(4)),
                                                                "jitter": int(p.group(5))}
            continue
        m = HITCH.search(line)
        if m:
            h = {"ms": float(m.group(1)), "tick": int(m.group(2)), "where": m.group(3), "cause": m.group(4).strip()}
            if h["where"] == "match" and cur is not None:
                cur["hitches"].append(h)
            elif h["where"] == "loading":
                pre_hitches.append(h)
            continue
        m = GAP.search(line)
        if m and cur is not None:
            cur["gaps"].append({"who": int(m.group(1), 16), "secs": float(m.group(2)), "tick": int(m.group(3))})
    return matches


def play(m):
    np_ = m["netpace"]
    out = {"frames": sum(w["frames"] for w in np_), "p99": max((w["p99"] for w in np_), default=0.0), "max": max((w["max"] for w in np_), default=0.0),
           "slow": sum(w["slow"] for w in np_), "judder": sum(w["judder"] for w in np_), "stalls": sum(w["stalls"] for w in np_),
           "rollbacks": sum(w["rollbacks"] for w in np_), "deepest": max((w["deepest"] for w in np_), default=0),
           "resim_max": max((w["resim_max"] for w in np_), default=0.0), "peers": {}}
    for w in np_:
        for p, v in w["peers"].items():
            o = out["peers"].setdefault(p, {"wait": 0, "busy": 0, "ping": 0, "jitter": 0})
            o["wait"] += v["wait"]
            o["busy"] += v["busy"]
            o["ping"] = max(o["ping"], v["ping"])
            o["jitter"] = max(o["jitter"], v["jitter"])
    return out


def main(argv):
    hitch_ms = 50.0
    jout = None
    peers = []
    i = 0
    while i < len(argv):
        a = argv[i]
        if a == "--hitch-ms":
            hitch_ms = float(argv[i + 1]); i += 2; continue
        if a == "--json":
            jout = argv[i + 1]; i += 2; continue
        name, _, path = a.partition("=")
        peers.append((name, parse(path)))
        i += 1
    n = max((len(ms) for _, ms in peers), default=0)
    report = []
    for k in range(n):
        print(f"== match {k + 1}")
        row = {"match": k + 1, "peers": {}}
        for name, ms in peers:
            if k >= len(ms):
                print(f"  {name}: (no match start)")
                continue
            m = ms[k]
            pl = play(m)
            own = m["own_ms"] if m["own_ms"] is not None else max(m["assets_ms"], m["models_ms"], m["programs_ms"])
            last = f"P{m['last']}" if m["last"] is not None else "?"
            rd = ", ".join(f"P{p} {t}" for p, t in sorted(m["ready"].items()))
            print(f"  {name}: load {m['load_ms']} ms; ready here at {own} (assets {m['assets_ms']}, models {m['models_ms']}, programs {m['programs_ms']}"
                  f" [{m['programs']} built, {m['compile_ms']} ms compiling], effects+sound {m['present_ms']}); waited {m['waited_ms']} for the room;"
                  f" ready frames seen: {rd or 'none'} (last {last})")
            lh = [h for h in m["load_hitches"] if h["ms"] >= hitch_ms]
            if lh:
                worst = max(lh, key=lambda h: h["ms"])
                print(f"    loading hitches >= {hitch_ms:.0f} ms: {len(lh)}, worst {worst['ms']:.0f} ms: {worst['cause'][:110]}")
            pw = "; ".join(f"P{p} waited on {v['wait']} (busy {v['busy']}) ping {v['ping']} jitter {v['jitter']}" for p, v in sorted(pl["peers"].items()))
            print(f"    play: {pl['frames']} frames, p99 {pl['p99']:.1f} max {pl['max']:.1f} ms, slow {pl['slow']}, judder {pl['judder']}, stalls {pl['stalls']};"
                  f" rollbacks {pl['rollbacks']} (deepest {pl['deepest']}), resim max {pl['resim_max']:.2f} ms; {pw}")
            mh = [h for h in m["hitches"] if h["ms"] >= hitch_ms]
            for h in sorted(mh, key=lambda h: -h["ms"])[:5]:
                print(f"    hitch {h['ms']:.0f} ms at tick {h['tick']}: {h['cause'][:120]}")
            for g in m["gaps"]:
                print(f"    GAP on streams {g['who']:02x} at tick {g['tick']} ({g['secs']:.1f} s)")
            row["peers"][name] = {"load_ms": m["load_ms"], "own_ms": own, "waited_ms": m["waited_ms"], "programs_ms": m["programs_ms"],
                                  "models_ms": m["models_ms"], "assets_ms": m["assets_ms"], "last": m["last"], "ready": m["ready"], "play": pl,
                                  "hitches": mh, "load_hitches": lh, "gaps": m["gaps"]}
        report.append(row)
    if jout:
        json.dump(report, open(jout, "w"), indent=1)


if __name__ == "__main__":
    if len(sys.argv) < 3 or sys.argv[1] != "summary":
        sys.exit(__doc__)
    main(sys.argv[2:])
