#!/usr/bin/env python3
"""Compare the game's sound requests with ours, tick by tick (docs/porting/effects-lessons.md).

    tools/ult_sndcmp.py GAME.log OURS.sfx.jsonl [--shift N] [--ports 0,1] [--names NAMES.txt] [--all]

GAME.log   the probe's `<out>.log` of a run with `run_probe.py --soundlog` (lines `snd {json}`, plugin/src/soundlog.rs)
OURS       `ultimatesim ... --sfx-out FILE` (one JSON line per sound event, ult_sound.h)
Both sides are reduced to (tick, port, label hash40 masked to 40 bits). The game's rows are the module's play calls
(play_se, play_se_no3d, play_se_pos, play_status_se, play_sequence, play_step*, play_landing_se*, play_down_se,
play_fly_voice, play_takeout_se); its play_hit_se / play_damage_se calls are listed apart (the hit's label is chosen
inside the game and arrives as a nested play_se). The game's tick is the probe's last started record when the call ran,
so the offset to ours is searched over -3..3 (or --shift). Rows: both / GAME ONLY / OURS ONLY / EARLY, LATE (+-3 ticks).
--names takes `hash name` lines (any listing of labels) to print names; ours carries its own names.
"""
import argparse
import collections
import json
import sys
import zlib

PLAY = {"play_se", "play_se_no3d", "play_se_pos", "play_status_se", "play_sequence", "play_step", "play_step_flippable",
        "play_landing_se", "play_landing_se_registered", "play_down_se", "play_fly_voice", "play_takeout_se"}
M40 = 0xFF_FFFF_FFFF


def h40(name):
    return (zlib.crc32(name.encode()) | (len(name) << 32)) & M40


def load_game(path, ports):
    plays, hits, others = [], [], []
    for line in open(path, errors="replace"):
        if not line.startswith("snd "):
            continue
        try:
            r = json.loads(line[4:])
        except ValueError:
            continue
        if ports is not None and r["port"] not in ports:
            continue
        if r["op"] in PLAY:
            h = int(r["a"][0], 16) & M40
            if r["op"] == "play_se_pos":
                pass
            plays.append((r["t"], r["port"], h, r["op"]))
        elif r["op"] in ("play_hit_se", "play_damage_se"):
            hits.append(r)
        else:
            others.append(r)
    # the wrappers (play_landing_se, play_step ...) end in a nested play_se of the same label: keep the outer row only
    outer = {(t, p, h) for t, p, h, op in plays if op not in ("play_se", "play_sequence")}
    plays = [r for r in plays if r[3] not in ("play_se", "play_sequence") or (r[0], r[1], r[2]) not in outer]
    seen, keep = set(), []
    for r in plays:   # play_step_flippable and play_step both log the one step
        if r[3] in ("play_step", "play_step_flippable") and (r[0], r[1]) in seen:
            continue
        if r[3] in ("play_step", "play_step_flippable"):
            seen.add((r[0], r[1]))
        keep.append(r)
    plays = keep
    # a play_hit_se's own label is the play_se the victim makes on the same tick
    for r in hits:
        if r["op"] == "play_hit_se":
            r["label"] = [h for t, p, h, op in plays if t == r["t"] and p == r["port"] and op == "play_se"]
    return plays, hits, others


def load_ours(path, ports):
    plays, hits = [], []
    for line in open(path):
        r = json.loads(line)
        if ports is not None and r["port"] not in ports:
            continue
        if r["type"] == "play":
            plays.append((r["tick"], r["port"], int(r["label"], 16) & M40, r.get("name", "")))
        elif r["type"] == "hit":
            hits.append(r)
            if r.get("name"):
                plays.append((r["tick"], r["port"], h40(r["name"]), r["name"]))
    return plays, hits


def match(g, o, shift, names):
    """pair the rows with an equal (port, hash) within +-3 ticks after shifting ours; returns the rows"""
    og = collections.defaultdict(list)
    for t, p, h, n in o:
        og[(p, h)].append(t + shift)
    out = []
    used = set()
    for t, p, h, op in sorted(g):
        best = None
        for j, to in enumerate(og.get((p, h), [])):
            if (p, h, j) in used:
                continue
            if abs(to - t) <= 3 and (best is None or abs(to - t) < abs(og[(p, h)][best] - t)):
                best = j
        if best is None:
            out.append(("GAME ONLY", t, p, h, op, ""))
        else:
            used.add((p, h, best))
            d = og[(p, h)][best] - t
            out.append(("both" if d == 0 else ("EARLY" if d < 0 else "LATE") + " %+d" % d, t, p, h, op, ""))
    for (p, h), ts in og.items():
        for j, to in enumerate(ts):
            if (p, h, j) not in used:
                out.append(("OURS ONLY", to, p, h, "", ""))
    return sorted(out, key=lambda r: (r[1], r[2]))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("game")
    ap.add_argument("ours")
    ap.add_argument("--shift", type=int)
    ap.add_argument("--ports")
    ap.add_argument("--names")
    ap.add_argument("--all", action="store_true", help="print the matching rows too")
    a = ap.parse_args()
    ports = [int(x) for x in a.ports.split(",")] if a.ports else None
    names = {}
    if a.names:
        for l in open(a.names):
            w = l.split()
            if len(w) >= 2:
                try:
                    names[int(w[0], 16) & M40] = w[1]
                except ValueError:
                    pass
    g, ghits, _ = load_game(a.game, ports)
    o, ohits = load_ours(a.ours, ports)
    for t, p, h, n in o:
        if n and not n.startswith("0x"):
            names.setdefault(h, n)
    best = None
    for s in ([a.shift] if a.shift is not None else range(-3, 4)):
        rows = match(g, o, s, names)
        n = sum(1 for r in rows if r[0] == "both")
        if best is None or n > best[0]:
            best = (n, s, rows)
    n, s, rows = best
    cnt = collections.Counter(r[0].split()[0] for r in rows)
    print("shift %+d: %s; game plays %d, ours %d; game hit-sound calls %d, ours hit events %d" % (s, dict(cnt), len(g), len(o), len(ghits), len(ohits)))
    for kind, t, p, h, op, _ in rows:
        if kind == "both" and not a.all:
            continue
        print("%-10s t=%-5d port %d  %#012x %-34s %s" % (kind, t, p, h, names.get(h, ""), op))
    for r in ghits:
        ad = r.get("ad")
        extra = ("level %s int %s ad %s" % (r.get("level"), r.get("int"), ",".join(ad[:3] + ad[14:20]))) if ad else " ".join(map(str, r.get("a", [])))
        print("GAME %-14s t=%-5d port %d %s label %s" % (r["op"], r["t"], r["port"], extra, [hex(x) for x in r.get("label", [])]))
    for r in ohits:
        print("OURS hit           t=%-5d port %d attr %s level %s %s %#012x" % (r["tick"], r["port"], r["attr"], r["level"], r.get("name", ""), h40(r.get("name", "")) if r.get("name") else 0))


if __name__ == "__main__":
    main()
