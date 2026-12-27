#!/usr/bin/env python3
"""test_ult_tether.py ULTIMATESIM: the Ultimate air tethers' rope (PB-U-TETHER3, claims ult.tether.rope-model and ult.tether.reach-rhombus). The suite
leaves the hanging fighter's place out (tools/suite.sh: the rope is a fitted stand-in, divergence ult.tether.rope), so this guards it another way: for
each recorded tether the place's RMS distance from the game's over the game's AIR_LASSO_REACH / _HANG / _REWIND records must stay under a bound (the
stand-in before PB-U-TETHER3 was 8.5 .. 17.5 units off), and the statuses that decide where the fighter ends up (the hang's catch, the ledge wait) must
come when the bound says.

Needs the user's extracted game data (ULTX, the arc cache) and the traces (SM_TRACES, default <repo>/build-sim/ultimate); exits 77 (skipped)
without them."""
import json
import math
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# (scenario, RMS bound in units over the game's tether records, [(tick, status the sim must show)])
CHECKS = [
    ("sp_samus_tether", 7.0, [(583, "CLIFF_WAIT")]),
    ("sp_szerosuit_tether", 7.5, [(585, "CLIFF_WAIT")]),
    ("sp_lucas_tether_a", 8.5, [(584, "CLIFF_WAIT")]),
    ("sp_lucas_tether_b", 7.0, [(590, "CLIFF_WAIT")]),
    ("sp_jack_tether", 6.5, [(598, "CLIFF_WAIT")]),
    ("sp_shizue_tether_s", 7.5, [(662, "CLIFF_WAIT")]),
    # Ivysaur's vine (hang_dist 20): she hangs the whole air_lasso_data frame, no catch out of the hang (the stand-in caught at 484)
    ("sp_pfushigisou_tether", 6.5, [(580, "AIR_LASSO_HANG"), (600, "CLIFF_WAIT")]),
    # the reaching hang rhombus (map_coll_data_air_lasso): Min Min's catch at the hang's first check, Byleth's three records early (ult.tether.byleth)
    ("sp_tantan_tether", 1.0, [(462, "CLIFF_CATCH_MOVE"), (464, "CLIFF_CATCH"), (483, "CLIFF_WAIT")]),
    ("sp_master_tether", 10.0, [(464, "CLIFF_CATCH"), (490, "CLIFF_WAIT")]),
]
ENV = {"ULT_LUA": "all", "ULT_LUA_SPECIALS": "all"}   # (as tools/suite.sh runs the sp_* tether scenarios)
TETHER = ("AIR_LASSO_REACH", "AIR_LASSO_HANG", "AIR_LASSO_REWIND")


def load(path):
    out = {}
    for line in open(path):
        if not line.startswith("{"):
            continue
        d = json.loads(line)
        f = d["fighters"][0]
        out[d["tick"]] = (f.get("state_name"), f.get("state"), f["pos"][0], f["pos"][1])
    return out


def main():
    if len(sys.argv) < 2:
        print("usage: test_ult_tether.py ULTIMATESIM", file=sys.stderr)
        return 2
    sim = sys.argv[1]
    traces = os.environ.get("SM_TRACES", os.path.join(ROOT, "build-sim"))
    if os.path.basename(traces.rstrip("/")) != "ultimate":
        traces = os.path.join(traces, "ultimate")
    if not os.environ.get("ULTX") or not os.path.isdir(traces):
        print("SKIP: needs ULTX and the Ultimate traces (SM_TRACES)")
        return 77
    fails = 0
    with tempfile.TemporaryDirectory() as tmp:
        for scen, bound, statuses in CHECKS:
            trace = os.path.join(traces, scen + ".jsonl")
            inputs = os.path.join(ROOT, "tests", "ultimate", scen + ".txt")
            if not os.path.exists(trace) or not os.path.exists(inputs):
                print(f"SKIP {scen}: no trace or inputs")
                continue
            out = os.path.join(tmp, scen + ".jsonl")
            r = subprocess.run([sim, "--inputs", inputs, "--trace", trace, "--out", out], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True,
                               env=dict(os.environ, **ENV))
            if not os.path.exists(out):
                print(f"FAIL {scen}: ultimatesim exited {r.returncode}: {r.stderr[-300:]}")
                fails += 1
                continue
            g, s = load(trace), load(out)
            ticks = [t for t in sorted(g) if g[t][0] in TETHER and t in s]
            err = [math.hypot(g[t][2] - s[t][2], g[t][3] - s[t][3]) for t in ticks]
            rms = math.sqrt(sum(e * e for e in err) / len(err)) if err else float("inf")
            ok = rms <= bound
            # the sim's own names: the state number of the game's record whose name is the one wanted
            names = {}
            for t in g:
                if g[t][0]:
                    names.setdefault(g[t][0], g[t][1])
            bad = [(t, n) for t, n in statuses if t not in s or s[t][1] != names.get(n, -1)]
            print(f"{'ok  ' if ok and not bad else 'FAIL'} {scen}: rope place rms {rms:.2f} over {len(err)} records (bound {bound})"
                  + (f"; status not as the game's: {bad}" if bad else ""))
            if not ok or bad:
                fails += 1
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
