#!/usr/bin/env python3
"""The common-from-bytecode diagnostic (research/sm4sh/common_audit.md): run a scenario on the C port and again with
SM4SH_COMMON_MSC naming some statuses, and say where the second run stops agreeing with the first.

    tools/sm4sh_common_shadow.py SCENARIO [--statuses all|LIST ...] [--sim BIN] [--trace-dir DIR] [--out DIR] [--player N]

Each --statuses value is one run (`all`, `0`, `0,1`, `0x16-0x17`); default: `all` and every status the C run goes through, one by one.
Per run: ticks where the fighter's status / motion / position / energy0 differ from the C run (and from the game's trace), the first of
them, the MSC's instructions a tick (--msc-profile), and the natives the run could not bind (the sim's own report, by status). Read-only:
the sim's default path is unchanged and nothing here touches the game. A research aid (claim sm4sh.common.experiment).
"""
import argparse
import collections
import json
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def run(sim, scen, trace, out, env, ticks=None):
    cmd = [sim, "--inputs", os.path.join(ROOT, "tests", "sm4sh", scen + ".txt"), "--trace", trace, "--out", out, "--msc-profile"]
    e = dict(os.environ)
    e.update(env)
    p = subprocess.run(cmd, capture_output=True, text=True, env=e)
    prof = re.search(r"msc-profile: (\d+) runs over (\d+) ticks: (\d+) instructions \((\d+) a tick, max (\d+) a run\), (\d+) native calls", p.stderr)
    ub = collections.OrderedDict()
    for m in re.finditer(r"common-msc unbound: status 0x(\w+) sys 0x(\w+) selector 0x(\w+) calls (\d+)", p.stderr):
        ub[(int(m.group(1), 16), int(m.group(2), 16), int(m.group(3), 16))] = int(m.group(4))
    return p.returncode, prof, ub, p.stderr


def load(path):
    out = []
    for ln in open(path):
        ln = ln.strip()
        if ln.startswith("{"):
            try:   # (a NaN the run made is written as nan / -nan / inf: JSON has none; Python reads NaN and Infinity)
                out.append(json.loads(re.sub(r"(?<![\w\"])-?nan(?![\w\"])", "NaN", re.sub(r"(?<![\w\"])(-?)inf(?![\w\"])", r"\1Infinity", ln))))
            except ValueError:
                break
    return out


def vec_diff(a, b):
    return max((abs(x - y) for x, y in zip(a, b)), default=0.0)


def compare(a, b, player):
    """First differing tick and the count, per field family, between two traces (the fighter `player`)."""
    res = {k: [None, 0] for k in ("status", "motion", "pos", "energy0")}
    for ra, rb in zip(a, b):
        fa, fb = ra["fighters"][player], rb["fighters"][player]
        t = ra["tick"]
        d = {
            "status": fa["state"] != fb["state"],
            "motion": fa.get("x", {}).get("sm4sh.motion") != fb.get("x", {}).get("sm4sh.motion"),
            "pos": not vec_diff(fa["pos"], fb["pos"]) <= 0.01,   # (a NaN differs)
            "energy0": not vec_diff(fa["vel"]["energy0"], fb["vel"]["energy0"]) <= 0.005,
        }
        for k, v in d.items():
            if v:
                res[k][1] += 1
                if res[k][0] is None:
                    res[k][0] = t
    return res


def statuses_of(trace, player):
    seen = collections.OrderedDict()
    for r in trace:
        seen[r["fighters"][player]["state"]] = 1
    return [s for s in seen if 0 <= s < 0x152]


def fmt(res):
    return "; ".join("%s %s x%d" % (k, "-" if v[0] is None else "t%d" % v[0], v[1]) for k, v in res.items())


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("scenario")
    ap.add_argument("--statuses", action="append")
    ap.add_argument("--sim", default=os.environ.get("SM4_BUILD", os.path.join(ROOT, "build")) + "/sm4shsim")
    ap.add_argument("--trace-dir", default=os.path.join(os.environ.get("SM_TRACES") or os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "build-sim"), "sm4sh"))
    ap.add_argument("--out", default="/tmp/smashengine/common_shadow")
    ap.add_argument("--player", type=int, default=0)
    ap.add_argument("--unbound", action="store_true", help="list each run's unbound natives")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    trace = os.path.join(a.trace_dir, a.scenario + ".jsonl")
    base_out = os.path.join(a.out, a.scenario + ".c.jsonl")
    rc, prof, ub, err = run(a.sim, a.scenario, trace, base_out, {})
    base = load(base_out)
    game = load(trace)
    print("%s player %d: %d ticks. C port vs game: %s" % (a.scenario, a.player, len(base), fmt(compare(game, base, a.player))))
    if prof:
        print("  C run: %s instructions a tick, %s native calls" % (prof.group(4), prof.group(6)))
    runs = a.statuses or (["all"] + [str(s) for s in statuses_of(base, a.player)])
    for st in runs:
        o = os.path.join(a.out, "%s.%s.jsonl" % (a.scenario, st.replace(",", "_")))
        rc, prof, ub, err = run(a.sim, a.scenario, trace, o, {"SM4SH_COMMON_MSC": st})
        t = load(o)
        n = min(len(t), len(base))
        if rc != 0 or n < len(base):
            print("  [%s] sim stopped (rc %d) after %d of %d ticks" % (st, rc, len(t), len(base)))
        print("  [%s] vs C run: %s" % (st, fmt(compare(base[:n], t[:n], a.player))))
        print("  [%s] vs game: %s" % (st, fmt(compare(game[:n], t[:n], a.player))))
        if prof:
            print("  [%s] %s instructions a tick (max %s a run), %s native calls a tick-total %s; unbound natives %d (%d calls)" % (
                st, prof.group(4), prof.group(5), "-", prof.group(6), len(ub), sum(ub.values())))
        if a.unbound:
            for (s, i, sel), n_ in sorted(ub.items()):
                print("      status 0x%x sys 0x%x selector 0x%x: %d" % (s, i, sel, n_))


if __name__ == "__main__":
    main()
