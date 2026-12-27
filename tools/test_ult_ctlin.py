#!/usr/bin/env python3
"""test_ult_ctlin.py ULTIMATESIM: Ultimate's tap jump, stick sensitivity and A + B smash options (research/ui/controls_plan.md §4.5).

Runs the sim-only scripts tests/ultimate/controls/opt_input_mario.txt and opt_ledge_flick_mario.txt with ultimatesim's --input-opts (port 1 =
Mario) and checks the status each trial starts:
- stick sensitivity (claim ult.input.stick-sensitivity): A pressed k ticks after the stick went down is the down smash for k < 4 at the
  default and medium, k < 5 at high, k < 3 at low; A pressed k ticks into a dash is the forward smash for k < 6 / 7 / 5;
- tap jump (ult.input.tap-jump-option): the stick flicked up jumps with it on, not with it off; at the ledge the flick is CliffJump either way;
- A + B smash (ult.input.smash-chord, ult.input.ab-smash-option): A and B on one tick are the forward smash (the down smash with the stick down)
  with it on, the neutral (down) special with it off;
- the defaults: every option set to the game's own value gives a byte-identical run, on these scripts and on the recorded ctl_aerial_mario.

Needs the user's extracted game data (ULTX) and the traces (SM_TRACES, default <repo>/build-sim) for the harness's set-up; exits 77 (skipped)
without them."""
import json
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
fails = 0

# FIGHTER_STATUS_KIND_* (lua_const.rs)
ATTACK_DASH, ATTACK_S4_START, ATTACK_LW3, ATTACK_LW4_START = 0x29, 0x2D, 0x2C, 0x30


def check(cond, what):
    global fails
    print(("ok   " if cond else "FAIL ") + what)
    if not cond:
        fails += 1


def statuses(path):
    """tick -> (status number, status name) of port 0."""
    out = {}
    for line in open(path):
        if not line.startswith("{"):
            continue
        d = json.loads(line)
        f = d["fighters"][0]
        out[d["tick"]] = (f.get("state"), f.get("state_name") or "")
    return out


def first_new(rec, t0, n=40):
    """The statuses entered in t0 .. t0 + n after the first (the trial's Wait / Squat / Dash), as a list of (number, name)."""
    seen, prev = [], None
    for t in range(t0, t0 + n):
        s = rec.get(t)
        if s is None:
            continue
        if s != prev:
            seen.append(s)
            prev = s
    return seen


def has(seq, num=None, name=None):
    return any((num is not None and s[0] == num) or (name and s[1] == name) for s in seq)


def main():
    if len(sys.argv) < 2:
        print("usage: test_ult_ctlin.py ULTIMATESIM", file=sys.stderr)
        return 2
    sim = sys.argv[1]
    traces = os.environ.get("SM_TRACES", os.path.join(ROOT, "build-sim"))
    if os.path.basename(traces.rstrip("/")) != "ultimate":
        traces = os.path.join(traces, "ultimate")
    setup = os.path.join(traces, "controls", "ctl_aerial_mario.jsonl")
    ledge = os.path.join(traces, "ledge", "ledge_jump.jsonl")
    if not os.environ.get("ULTX") or not os.path.exists(setup) or not os.path.exists(ledge):
        print("SKIP: needs ULTX and the Ultimate traces (SM_TRACES)")
        return 77
    ctl = os.path.join(ROOT, "tests", "ultimate", "controls")
    with tempfile.TemporaryDirectory() as tmp:
        n = [0]

        def run(script, trace, opts=""):
            n[0] += 1
            out = os.path.join(tmp, f"run{n[0]}.jsonl")
            cmd = [sim, "--inputs", script, "--trace", trace, "--out", out]
            if opts:
                cmd += ["--input-opts", "P1:" + opts]
            r = subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
            if not os.path.exists(out):
                check(False, f"{os.path.basename(script)} {opts}: ultimatesim exited {r.returncode}: {r.stderr[-300:]}")
                return None, None
            return out, statuses(out)

        script = os.path.join(ctl, "opt_input_mario.txt")
        base_out, base = run(script, setup)
        if base is None:
            return 1
        down = {2: 400, 3: 550, 4: 700, 5: 850}
        dash = {4: 1000, 5: 1150, 6: 1300, 7: 1450}
        for sens, lw4, s4 in (("", 4, 6), ("medium", 4, 6), ("high", 5, 7), ("low", 3, 5)):
            rec = base if not sens else run(script, setup, "sensitivity=" + sens)[1]
            if rec is None:
                continue
            label = sens or "default"
            for k, t in down.items():
                seq = first_new(rec, t)
                want = ATTACK_LW4_START if k < lw4 else ATTACK_LW3
                check(has(seq, want), f"sensitivity {label}: A {k} ticks after the stick went down is {'the down smash' if k < lw4 else 'the down tilt'}")
            for k, t in dash.items():
                seq = first_new(rec, t)
                want = ATTACK_S4_START if k < s4 else ATTACK_DASH
                check(has(seq, want), f"sensitivity {label}: A {k} ticks into a dash is {'the forward smash' if k < s4 else 'the dash attack'}")
        # tap jump
        check(has(first_new(base, 1600), name="JUMP_SQUAT"), "tap jump default: the stick flicked up jumps")
        off = run(script, setup, "tapjump=off")[1]
        if off is not None:
            check(not has(first_new(off, 1600), name="JUMP_SQUAT") and not has(first_new(off, 1600), name="JUMP"),
                  "tap jump off: the stick flicked up does not jump")
        lscript = os.path.join(ctl, "opt_ledge_flick_mario.txt")
        for o in ("", "tapjump=off"):
            rec = run(lscript, ledge, o)[1]
            if rec is not None:
                seq = first_new(rec, 440, 20)
                check(has(seq, name="CLIFF_JUMP1"), f"ledge, tap jump {'off' if o else 'default'}: the flick up is the ledge jump (CLIFF_JUMP1)")
        # A + B smash
        check(has(first_new(base, 1750), ATTACK_S4_START), "A + B default: the forward smash")
        check(has(first_new(base, 1900), ATTACK_LW4_START), "A + B default, the stick down: the down smash")
        off = run(script, setup, "ab_smash=off")[1]
        if off is not None:
            seq = first_new(off, 1750)
            check(not has(seq, ATTACK_S4_START) and len(seq) > 1 and seq[1][0] >= 0x1D0, f"A + B off: no smash, the special ({seq[:3]})")
            seq = first_new(off, 1900)
            check(not has(seq, ATTACK_LW4_START), "A + B off, the stick down: no down smash")
        # the defaults spelt out are the game's own, byte for byte
        same = run(script, setup, "tapjump=on,ab_smash=on,sensitivity=medium")[0]
        check(same is not None and open(same, "rb").read() == open(base_out, "rb").read(), "tapjump=on,ab_smash=on,sensitivity=medium: byte-identical to the defaults")
        rec_in = os.path.join(ctl, "ctl_aerial_mario.txt")
        a = run(rec_in, setup)[0]
        b = run(rec_in, setup, "tapjump=on,ab_smash=on,sensitivity=medium")[0]
        check(a is not None and b is not None and open(a, "rb").read() == open(b, "rb").read(), "ctl_aerial_mario: the defaults spelt out are byte-identical")
    print(f"{'FAIL' if fails else 'ok'}: {fails} failed")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
