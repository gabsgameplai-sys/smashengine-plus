#!/usr/bin/env python3
"""test_ult_formats.py ULTIMATESIM: format-level rules of the Ultimate effect / motion data checked on the sim's own trace (ultimatesim --out) for
recorded scenarios, one row per rule (PB-E-MT and later per-fighter effect passes; docs/porting/ult-effects/FORMAT.md lists the rules).

  holder-clip: a victim's motion line with no animation file plays the holder's clip of the same hash (Mewtwo's Confusion: the victim's
               mewtwo_thrown is d05specialscapture of Mewtwo's list; claim ult.motion.holder-clip). Checked as the victim's motion_end and a
               hurtbox that moves with the clip.

Needs the user's extracted game data (ULTX) and the traces (SM_TRACES, default <repo>/build-sim/ultimate); exits 77 (skipped) without them."""
import json
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# (scenario, port, first tick, last tick, field, expected, claim): field "motion_end" (x.ultimate.motion_end equals expected over the window),
# "hurtbox_moves" (hurtbox 2's point a moves by more than `expected` between the window's first and last tick, relative to the fighter)
CHECKS = [
    ("sp_mewtwo_confusion_hit", 1, 337, 362, "motion_end", 27.0, "ult.motion.holder-clip"),
    ("sp_mewtwo_confusion_hit", 1, 337, 355, "hurtbox_moves", 3.0, "ult.motion.holder-clip"),
]


def main():
    if len(sys.argv) < 2:
        print("usage: test_ult_formats.py ULTIMATESIM", file=sys.stderr)
        return 2
    sim = sys.argv[1]
    traces = os.environ.get("SM_TRACES", os.path.join(ROOT, "build-sim"))
    if os.path.basename(traces.rstrip("/")) != "ultimate":
        traces = os.path.join(traces, "ultimate")
    if not os.environ.get("ULTX") or not os.path.isdir(traces):
        print("SKIP: needs ULTX and the Ultimate traces (SM_TRACES)")
        return 77
    fails = 0
    ran = {}
    with tempfile.TemporaryDirectory() as tmp:
        for scen, port, t0, t1, field, want, claim in CHECKS:
            trace = os.path.join(traces, scen + ".jsonl")
            inputs = os.path.join(ROOT, "tests", "ultimate", scen + ".txt")
            if not os.path.exists(trace) or not os.path.exists(inputs):
                print(f"SKIP {scen}: no trace or inputs")
                continue
            if scen not in ran:
                out = os.path.join(tmp, scen + ".jsonl")
                r = subprocess.run([sim, "--inputs", inputs, "--trace", trace, "--out", out], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
                if not os.path.exists(out):
                    print(f"FAIL {scen}: ultimatesim exited {r.returncode}: {r.stderr[-300:]}")
                    fails += 1
                    continue
                rows = {}
                for line in open(out):
                    d = json.loads(line)
                    rows[d["tick"]] = d
                ran[scen] = rows
            rows = ran[scen]

            def fighter(t):
                d = rows.get(t)
                f = [x for x in d["fighters"] if x["port"] == port] if d else []
                return f[0] if f else None

            if field == "motion_end":
                bad = [t for t in range(t0, t1 + 1) if not fighter(t) or fighter(t)["x"]["ultimate"].get("motion_end") != want]
                ok = not bad
                detail = f"first bad tick {bad[0]}: {fighter(bad[0]) and fighter(bad[0])['x']['ultimate'].get('motion_end')}" if bad else ""
            else:
                a, b = fighter(t0), fighter(t1)
                ok = False
                detail = "no hurtboxes"
                if a and b and len(a["hurtboxes"]) > 2 and len(b["hurtboxes"]) > 2:
                    pa = [a["hurtboxes"][2]["a"][k] - a["pos"][k] for k in range(2)]
                    pb = [b["hurtboxes"][2]["a"][k] - b["pos"][k] for k in range(2)]
                    dist = ((pa[0] - pb[0]) ** 2 + (pa[1] - pb[1]) ** 2) ** 0.5
                    ok = dist > want
                    detail = f"moved {dist:.2f}"
            print(f"{'ok  ' if ok else 'FAIL'} {scen} p{port} {field} {t0}..{t1} ({claim}) {detail}")
            if not ok:
                fails += 1
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
