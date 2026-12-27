#!/usr/bin/env python3
"""ticklock_report.py: did both sides of a verify session consume the router's table, tick for tick? (docs/PLAYTEST.md §10)

A session started with `smdev verify ... --lock-logs` leaves, in its folder, router.jsonl (the router's table: one "row"
event per match tick, with the pads it fixed for each side), emu.lock.log (a line per tick the emulator's probe took) and
engine.lock.log (the same for our app). This compares every logged line with the table's row for its (epoch, tick) and
for its side, and prints what it finds: the ticks each side took, how many were fixed by whom, any that differ from the
table, the two sides' pads for the same ticks, and the follower's row ages (the lock's added latency).

    tools/ticklock_report.py SESSION_DIR [--port N]      exit 0 when every non-stale line equals the table's

The log line format is padlock.h's pllock_log_row; the table's, padrouter.c's lock_row.
"""
import argparse
import json
import os
import re
import sys

LINE = re.compile(r"t=([\d.]+) k=(\d+) e=(\d+) (\w+) rtt=([\d.]+) age=(\d+)((?: p\d=\S+){4})$")


def pad_str(p):
    return "-" if p is None else ",".join(str(x) for x in p)


def parse_log(path):
    """[{t, k, e, how, rtt, age, pads: [str x4]}] in the order the side took them."""
    out = []
    for line in open(path, errors="replace"):
        m = LINE.match(line.strip())
        if not m:
            continue
        pads = [x.split("=", 1)[1] for x in m.group(7).split()]
        out.append(dict(t=float(m.group(1)), k=int(m.group(2)), e=int(m.group(3)), how=m.group(4), rtt=float(m.group(5)),
                        age=int(m.group(6)), pads=pads))
    return out


def router_events(path):
    out = []
    for line in open(path, errors="replace"):
        try:
            out.append(json.loads(line))
        except ValueError:
            pass
    return out


def rows_of(events):
    """{(epoch, tick): row event} of the router's table."""
    return {(e["e"], e["k"]): e for e in events if e.get("ev") == "row"}


def table_side(row, side):
    return [pad_str(p) for p in row["engine" if side == "engine" else "emu"]]


def compare(rows, log, side):
    """(ticks, equal, stale, live, missing, differing[:5]) of one side's log against the table."""
    n = eq = stale = live = missing = 0
    bad = []
    for l in log:
        n += 1
        row = rows.get((l["e"], l["k"]))
        if row is None:
            missing += 1
        elif l["how"] == "STALE":
            stale += 1
        elif l["how"] == "LIVE":
            live += 1
        elif l["pads"] == table_side(row, side):
            eq += 1
        else:
            bad.append((l["e"], l["k"], l["pads"], table_side(row, side)))
    return n, eq, stale, live, missing, bad


def pct(v, q):
    return v[min(len(v) - 1, int(len(v) * q))] if v else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("session")
    a = ap.parse_args()
    ev = router_events(os.path.join(a.session, "router.jsonl"))
    rows = rows_of(ev)
    if not rows:
        print(f"{a.session}: no tick-lock rows in router.jsonl (a session without the lock, or one that never reached a match)")
        return 1
    ok = True
    logs = {}
    for side, name in (("emu", "emu.lock.log"), ("engine", "engine.lock.log")):
        path = os.path.join(a.session, name)
        if not os.path.exists(path):
            print(f"{side}: no {name} (run the session with --lock-logs)")
            continue
        logs[side] = parse_log(path)
        n, eq, stale, live, missing, bad = compare(rows, logs[side], side)
        first = sum(1 for l in logs[side] if l["how"] == "FIRST")
        ages = sorted(l["age"] for l in logs[side] if l["how"] == "FOLLOW")
        rtts = sorted(l["rtt"] for l in logs[side] if l["how"] == "FIRST" and l["rtt"] < 3000)
        print(f"{side}: {n} ticks, {eq} equal to the table's row, {len(bad)} differ, {stale} live (stale), {live} without the router, "
              f"{missing} not in the table; fixed here {first}, followed {len(ages)}")
        if rtts:
            print(f"   leader's answer: median {pct(rtts, 0.5):.0f} us, 99% {pct(rtts, 0.99):.0f} us (holds, the pacing, excluded)")
        if ages:
            print(f"   follower's row age: median {pct(ages, 0.5) / 1000:.2f} ms, 95% {pct(ages, 0.95) / 1000:.2f} ms, "
                  f"max {ages[-1] / 1000:.2f} ms")
        for b in bad[:5]:
            print(f"   differs: epoch {b[0]} tick {b[1]}: logged {b[2]} table {b[3]}")
        ok &= not bad and not missing
    if len(logs) == 2:
        em = {(l["e"], l["k"]): l for l in logs["emu"]}
        same = diff = 0
        for l in logs["engine"]:
            o = em.get((l["e"], l["k"]))
            row = rows.get((l["e"], l["k"]))
            if o is None or row is None or "STALE" in (l["how"], o["how"]) or "LIVE" in (l["how"], o["how"]):
                continue
            # in mirror mode both sides are live, so the same pads; elsewhere the side that is not live is neutral
            if row["mode"] == "mirror":
                same += l["pads"] == o["pads"]
                diff += l["pads"] != o["pads"]
        both = len(set(em) & {(l["e"], l["k"]) for l in logs["engine"]})
        print(f"ticks both sides took: {both}; of those in mirror mode {same + diff}: identical pads on both sides {same}, different {diff}")
        ok &= diff == 0
    lost = [e for e in ev if e.get("ev") == "lockhold_timeout"]
    stale = [e for e in ev if e.get("ev") == "stale"]
    print(f"router: {len(rows)} rows; {len(lost)} lock losses (a hold ran out), {len(stale)} stale rows" +
          "".join(f"\n   {e['t']:.1f} s: {e['side']} waited {e['waited_ms']:.0f} ms at tick {e['k']} (the other at {e['other_k']})" for e in lost))
    for e in ev:
        if e.get("ev") == "lockstats":
            print("router totals: " + e["text"])
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
