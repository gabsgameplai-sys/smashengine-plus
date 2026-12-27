#!/usr/bin/env python3
"""Writes the S4-18 Cemu input scripts for Olimar (tests/sm4sh/pikmin_pivot_*.txt): the pivot grab, Z in the run's turn.
Fox stands at x = 60 and Olimar starts at -60, so the pivot (which faces away from the run) cannot reach him: the recordings give the
statuses, the motions, the article's flight and the timing (CatchTurn, status 0x38, motion 0x74). Record with
  python3 probes/cemu/run_probe.py --batch OUTDIR --systrace auto tests/sm4sh/pikmin_pivot_*.txt
"""
import os

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../tests/sm4sh")


def write(name, title, ticks, lines):
    head = [f"# {title}", f"#   probes/cemu/run_probe.py tests/sm4sh/{name}.txt out.jsonl --ticks {ticks}",
            "# Recorded for S4-18 (research/sm4sh/status_log.md); the generator is tools/sm4/gen_pikmin_s418.py.",
            "fighters pikmin fox", "stage end", "items off", "dummy 1", ""]
    body = [f"{t} 0 {b} {sx} {sy}" for (t, b, sx, sy) in sorted(lines)]
    with open(os.path.join(OUT, name + ".txt"), "w") as f:
        f.write("\n".join(head + body) + "\n")


def ryu_third_jab():
    """The window start of Ryu's third jab (S4-11 left it between 12 and 16 ticks into the second jab): the first tap at 396, the second
    9 ticks later (the second jab starts at 411, the tick after the first jab's 15), the third d3 ticks after the second, a one-tick press
    each. d3 = 16 .. 22 presses 10 .. 16 ticks into the second jab (the recorded d3_14, d3_18, d3_30 are in tests/sm4sh/ryu_series_d3_*)."""
    P = 396
    for d3 in (16, 17, 19, 20, 21, 22):
        ls = [(300, "-", 1, 0), (356, "-", 0, 0), (P, "A", 0, 0), (P + 1, "-", 0, 0), (P + 9, "A", 0, 0), (P + 10, "-", 0, 0),
              (P + 9 + d3, "A", 0, 0), (P + 10 + d3, "-", 0, 0)]
        head = [f"# Ryu's jab series: taps 9 and then {d3} ticks apart (the third jab's window start, S4-18).",
                f"#   probes/cemu/run_probe.py tests/sm4sh/ryu_series_d3_{d3}.txt out.jsonl --ticks 500",
                "# Recorded for S4-18 (research/sm4sh/status_log.md); the generator is tools/sm4/gen_pikmin_s418.py.",
                "fighters ryu fox", "stage end", "items off", "dummy 1", ""]
        body = [f"{t} 0 {b} {sx} {sy}" for (t, b, sx, sy) in sorted(ls)]
        with open(os.path.join(OUT, f"ryu_series_d3_{d3}.txt"), "w") as f:
            f.write("\n".join(head + body) + "\n")


def main():
    ryu_third_jab()
    # run right from 300; at 345 the stick goes back (the run's turn), Z k ticks later
    for k in (1, 3, 6):
        ls = [(300, "-", 1, 0), (345, "-", -1, 0), (345 + k, "Z", -1, 0), (345 + k + 1, "-", 0, 0)]
        write(f"pikmin_pivot_{k}", f"Olimar runs right, flips the stick at 345 and presses grab {k} ticks later (the pivot grab).", 470, ls)


if __name__ == "__main__":
    main()
    print("scripts written")
