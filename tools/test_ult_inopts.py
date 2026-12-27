#!/usr/bin/env python3
"""test_ult_inopts.py ULTIMATESIM: Ultimate's buffer options and the short-hop multiplier lab parameter (research/ui/controls_plan.md §4.5).

Each option is run on a recorded scenario with ultimatesim's --input-opts (port 1 = the recorded fighter), and checked against the same run at the
game's defaults:
- buffer frames: 10 (the game's own) gives a byte-identical run; a jump pressed 6 ticks before a roll's cancel (input_buffer_mario_0, X at 1422,
  JUMP_SQUAT at 1429) is taken with 7 or more and lost with 6 or fewer;
- hold buffer off: the inputs held through Up B's landing lag (upb_landing_hold_mario: the stick up, X, A, B, the stick up again) do nothing at the
  lag's end (claim ult.input.held-landing, Smash 4's sm4sh.input.no-held-buffer), while the held shield (ctl_shield_tap_mario, claim
  ult.input.held-guard) is the same run as with it on;
- short-hop macro off: the jump + A short hops of ctl_aerial_mario become full hops with the same aerial (its direction from the stick on the last
  squat tick, claim ult.input.squat-aerial-dir), the jump cancels of ctl_jumpcancel_mario (the jump button let go in the squat) stay short hops
  and run as with it on;
- `ult.attack.mini_jump_mul` (sm_params.def): the short-hop neutral air of hits_air_nair deals 8.568 at its default 0.85 and 10.08 at 1.

Needs the user's extracted game data (ULTX, the arc cache) and the traces (SM_TRACES, default <repo>/build-sim/ultimate); exits 77 (skipped)
without them."""
import json
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
fails = 0


def check(cond, what):
    global fails
    print(("ok   " if cond else "FAIL ") + what)
    if not cond:
        fails += 1


def load(path):
    """tick -> (state name, y, motion, port 1's percent) for port 0."""
    out = {}
    for line in open(path):
        if not line.startswith("{"):
            continue
        d = json.loads(line)
        f = d["fighters"][0]
        other = d["fighters"][1]["percent"] if len(d["fighters"]) > 1 else 0.0
        out[d["tick"]] = (f.get("state_name") or str(f.get("state")), f["pos"][1], f.get("x", {}).get("ultimate", {}).get("motion"), other)
    return out


def runs(rec, a, b):
    """[(state, first tick, last tick, peak y)] over a .. b."""
    r = []
    for t in range(a, b + 1):
        if t not in rec:
            continue
        s, y = rec[t][0], rec[t][1]
        if r and r[-1][0] == s:
            r[-1][2], r[-1][3] = t, max(r[-1][3], y)
        else:
            r.append([s, t, t, y])
    return r


def main():
    if len(sys.argv) < 2:
        print("usage: test_ult_inopts.py ULTIMATESIM", file=sys.stderr)
        return 2
    sim = sys.argv[1]
    traces = os.environ.get("SM_TRACES", os.path.join(ROOT, "build-sim"))
    if os.path.basename(traces.rstrip("/")) != "ultimate":
        traces = os.path.join(traces, "ultimate")
    if not os.environ.get("ULTX") or not os.path.isdir(traces):
        print("SKIP: needs ULTX and the Ultimate traces (SM_TRACES)")
        return 77
    with tempfile.TemporaryDirectory() as tmp:
        n = [0]

        def run(scen, opts="", ticks=None, env=None, sub="", tsub=None):
            trace = os.path.join(traces, sub if tsub is None else tsub, scen + ".jsonl")
            inputs = os.path.join(ROOT, "tests", "ultimate", sub, scen + ".txt")
            if not os.path.exists(trace) or not os.path.exists(inputs):
                return None
            n[0] += 1
            out = os.path.join(tmp, f"{scen}_{n[0]}.jsonl")
            cmd = [sim, "--inputs", inputs, "--trace", trace, "--out", out]
            if ticks:
                cmd += ["--ticks", str(ticks)]
            if opts:
                cmd += ["--input-opts", "P1:" + opts]
            r = subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True, env=dict(os.environ, **(env or {})))
            if not os.path.exists(out):
                check(False, f"{scen} {opts}: ultimatesim exited {r.returncode}: {r.stderr[-300:]}")
                return None
            return out

        def same(a, b):
            return a and b and open(a, "rb").read() == open(b, "rb").read()

        # --- buffer frames ---
        base = run("input_buffer_mario_0", ticks=1500)
        if base:
            check(same(base, run("input_buffer_mario_0", "buffer=10", 1500)), "buffer=10 is the game's own (a byte-identical run)")
            for b, taken in ((0, True), (7, True), (6, False), (3, False), (1, False)):
                f = base if b == 0 else run("input_buffer_mario_0", f"buffer={b}", 1500)
                rec = load(f)
                got = rec.get(1429, ("",))[0] == "JUMP_SQUAT"
                none = not any(rec.get(t, ("",))[0] == "JUMP_SQUAT" for t in range(1400, 1500))
                check(got if taken else none, f"buffer={b or 'default'}: the jump pressed 6 ticks before the roll's cancel is {'taken' if taken else 'lost'}")
        else:
            print("SKIP buffer: no input_buffer_mario_0")

        # --- hold buffer ---
        on = run("upb_landing_hold_mario")
        if on:
            check(same(on, run("upb_landing_hold_mario", "hold=on")), "hold=on is the game's own (a byte-identical run)")
            off = load(run("upb_landing_hold_mario", "hold=off"))
            d = load(on)
            for land in (438, 698, 958, 1218, 1478):   # (each trial's LANDING_FALL_SPECIAL: the held input's action at its end, 30 ticks in)
                a = [s for s, *_ in runs(d, land, land + 60)]
                b = [s for s, *_ in runs(off, land, land + 60)]
                check(len(a) >= 2 and a[1] != "WAIT", f"hold on: the input held through the landing at {land} acts at the lag's end ({a[:2]})")
                check(b[:2] == [a[0], "WAIT"] and len(b) == 2, f"hold off: it does nothing ({b})")
        else:
            print("SKIP hold: no upb_landing_hold_mario")
        g0 = run("ctl_shield_tap_mario", sub="controls")
        if g0:
            g1 = run("ctl_shield_tap_mario", "hold=off", sub="controls")
            a, b = load(g0), load(g1)
            check([v[0] for _, v in sorted(a.items())] == [v[0] for _, v in sorted(b.items())], "hold off: the held shield and the tapped ones are as with it on (ult.input.held-guard)")
        else:
            print("SKIP held guard: no controls/ctl_shield_tap_mario")

        # --- short-hop macro ---
        m0 = run("ctl_aerial_mario", ticks=1440, sub="controls")
        if m0:
            check(same(m0, run("ctl_aerial_mario", "shorthop=on", 1440, sub="controls")), "shorthop=on is the game's own (a byte-identical run)")
            a, b = load(m0), load(run("ctl_aerial_mario", "shorthop=off", 1440, sub="controls"))
            for t0 in range(400, 1301, 150):   # (jump held 12 ticks with A on the press tick; the stick moved in the squat)
                ra, rb = runs(a, t0, t0 + 70), runs(b, t0, t0 + 70)
                ia = next((r for r in ra if r[0] not in ("WAIT", "JUMP_SQUAT")), None)
                ib = next((r for r in rb if r[0] not in ("WAIT", "JUMP_SQUAT")), None)
                ok = ia and ib and ia[1] == ib[1] and a[ia[1]][2] == b[ib[1]][2] and ia[3] < 20.0 and ib[3] > 30.0
                check(ok, f"shorthop off, trial {t0}: the same aerial at the take-off ({ia and a[ia[1]][2]} / {ib and b[ib[1]][2]}), short hop {ia and round(ia[3], 2)} -> full hop {ib and round(ib[3], 2)}")
        else:
            print("SKIP macro: no controls/ctl_aerial_mario")
        j0 = run("ctl_jumpcancel_mario", sub="controls")
        if j0:
            check(same(j0, run("ctl_jumpcancel_mario", "shorthop=off", sub="controls")), "shorthop off: the attack-start jump cancels (the jump let go in the squat) run as with it on")
        else:
            print("SKIP jump cancels: no controls/ctl_jumpcancel_mario")

        # --- the short-hop aerial multiplier, a lab parameter ---
        lua = {"ULT_LUA": "all", "ULT_LUA_SPECIALS": "all"}   # (as tools/suite.sh runs hits_*)
        h0 = run("hits_air_nair", env=lua, tsub="hits/b")
        if h0:
            h1 = run("hits_air_nair", env=dict(lua, SM_PARAM_OVERRIDE="ult.attack.mini_jump_mul=1"), tsub="hits/b")
            p0 = max(v[3] for v in load(h0).values())
            p1 = max(v[3] for v in load(h1).values()) if h1 else -1
            check(abs(p0 - 8.568) < 1e-3, f"ult.attack.mini_jump_mul at its default 0.85: the short-hop neutral air deals {p0}")
            check(abs(p1 - 10.08) < 1e-3, f"ult.attack.mini_jump_mul = 1: it deals {p1}")
        else:
            print("SKIP multiplier: no hits_air_nair")
    print("test_ult_inopts: " + ("ok" if not fails else f"{fails} failed"))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
