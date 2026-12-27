#!/usr/bin/env python3
"""Writes the S4-11 Cemu input scripts (tests/sm4sh/ryu_*.txt and pikmin_*.txt): Ryu's jab / tilt hold-window sweep, the jab
series timing variants, tilts at 100 percent; Olimar's grab reach (the dash stops 1..31 units from Fox), dash grab, throws, pummel
and smashes. Record them (one Cemu, under the lock):
  python3 probes/cemu/run_probe.py --batch OUTDIR --systrace auto tests/sm4sh/ryu_*.txt tests/sm4sh/pikmin_*.txt
The distances come from the sim's dash (Ryu: release at 356 stops ~11 units short of Fox at x=60; Olimar: release at 362 stops 13.3
short, 1.47 units a tick of run); the recorded traces give the real ones.
"""
import os
import sys

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../tests/sm4sh")


def write(name, title, ticks, lines, who="ryu", pct=None):
    head = [f"# {title}", f"#   probes/cemu/run_probe.py tests/sm4sh/{name}.txt out.jsonl --ticks {ticks}",
            "# Recorded for S4-11 (research/sm4sh/status_log.md); the generator is tools/sm4/gen_ryu_pikmin.py.",
            f"fighters {who} fox", "stage end", "items off", "dummy 1"]
    if pct:
        head.append(f"percent 1 {pct}")
    head.append("")
    body = [f"{t} 0 {b} {sx} {sy}" for (t, b, sx, sy) in sorted(lines)]
    with open(os.path.join(OUT, name + ".txt"), "w") as f:
        f.write("\n".join(head + body) + "\n")


def ryu_run(rel=356):
    return [(300, "-", 1, 0), (rel, "-", 0, 0)]


P = 396  # the first press (the dash has stopped)


def hold(name, n, stick=(0, 0), pct=None, what="jab"):
    sx, sy = stick
    ls = ryu_run()
    if stick != (0, 0):
        ls.append((P - 2, "-", sx, sy))
    ls += [(P, "A", sx, sy), (P + n, "-", 0, 0)]
    write(name, f"Ryu holds the attack button {n} ticks ({what}) at a standing Fox, Final Destination, {'percent 100' if pct else 'no damage'}.",
          480, ls, pct=pct)


def main():
    for n in (1, 2, 3, 4, 5, 6, 8):
        hold(f"ryu_hold_jab_{n}", n)
    for kind, st in (("ftilt", (0.5, 0)), ("utilt", (0, 0.5)), ("dtilt", (0, -0.5))):
        for n in (3, 5, 7):
            hold(f"ryu_hold_{kind}_{n}", n, st, what=kind)
    hold("ryu_pct_ftilt_3", 3, (0.5, 0), 100, "ftilt")
    hold("ryu_pct_ftilt_7", 7, (0.5, 0), 100, "ftilt")
    hold("ryu_pct_utilt_7", 7, (0, 0.5), 100, "utilt")
    # the jab series: first tap at P, the second d2 ticks later, the third d3 after that (each a one-tick press)
    series = {"d2_5": (5, 23), "d2_7": (7, 23), "d2_9": (9, 23), "d2_12": (12, 23), "d2_16": (16, 23),
              "d3_14": (9, 14), "d3_18": (9, 18), "d3_30": (9, 30)}
    for tag, (d2, d3) in series.items():
        ls = ryu_run() + [(P, "A", 0, 0), (P + 1, "-", 0, 0), (P + d2, "A", 0, 0), (P + d2 + 1, "-", 0, 0),
                          (P + d2 + d3, "A", 0, 0), (P + d2 + d3 + 1, "-", 0, 0)]
        write(f"ryu_series_{tag}", f"Ryu's jab series: taps {d2} and then {d3} ticks apart.", 500, ls)
    # a held second press, and a second press with the stick forward
    ls = ryu_run() + [(P, "A", 0, 0), (P + 1, "-", 0, 0), (P + 9, "A", 0, 0), (P + 17, "-", 0, 0)]
    write("ryu_series_hold2", "Ryu's jab series: the second press is held 8 ticks.", 500, ls)
    ls = ryu_run() + [(P, "A", 0, 0), (P + 1, "-", 0, 0), (P + 9, "A", 0.5, 0), (P + 10, "-", 0, 0)]
    write("ryu_series_fwd2", "Ryu's jab series: the second press with the stick forward (0.5).", 500, ls)

    # Olimar: the dash stops d units from Fox (release T); then Z at 396
    for T in (350, 353, 356, 359, 362, 365, 368, 370):
        ls = [(300, "-", 1, 0), (T, "-", 0, 0), (396, "Z", 0, 0), (397, "-", 0, 0)]
        write(f"pikmin_reach_{T}", f"Olimar grabs a standing Fox after a dash released at {T} (stops about {13.3 + 1.47 * (362 - T):.0f} units short of him).",
              520, ls, who="pikmin")
    # the dash grab: Z while running
    for z in (366, 372, 377):
        ls = [(300, "-", 1, 0), (z, "Z", 1, 0), (z + 1, "-", 0, 0)]
        write(f"pikmin_dgrab_{z}", f"Olimar presses grab at tick {z} of a run at a standing Fox (the dash grab).", 520, ls, who="pikmin")
    base = [(300, "-", 1, 0), (362, "-", 0, 0), (390, "Z", 0, 0), (391, "-", 0, 0)]
    for tag, st in (("f", (1, 0)), ("b", (-1, 0)), ("hi", (0, 1)), ("lw", (0, -1))):
        ls = base + [(440, "-", *st), (441, "-", 0, 0)]
        write(f"pikmin_throw_{tag}", f"Olimar grabs Fox (13 units) and throws {tag}.", 520, ls, who="pikmin")
    for tag, st in (("f", (1, 0)), ("lw", (0, -1))):
        ls = base + [(440, "-", *st), (441, "-", 0, 0)]
        write(f"pikmin_throw_{tag}_p100", f"Olimar grabs Fox (13 units, 100 percent) and throws {tag}.", 520, ls, who="pikmin", pct=100)
    ls = base + [(440, "A", 0, 0), (441, "-", 0, 0), (452, "A", 0, 0), (453, "-", 0, 0), (464, "A", 0, 0), (465, "-", 0, 0),
                 (490, "-", 1, 0), (491, "-", 0, 0)]
    write("pikmin_pummel", "Olimar grabs Fox (13 units), pummels three times and throws forward.", 540, ls, who="pikmin")
    for tag, st in (("f", (1, 0)), ("hi", (0, 1)), ("lw", (0, -1))):
        ls = [(300, "-", 1, 0), (362, "-", 0, 0), (390, "A", *st), (410, "-", 0, 0)]
        write(f"pikmin_smash_{tag}", f"Olimar's {tag} smash at a standing Fox 13 units away.", 520, ls, who="pikmin")


if __name__ == "__main__":
    main()
    print(sorted(f for f in os.listdir(OUT) if f.startswith(("ryu_", "pikmin_"))).__len__(), "scripts")
