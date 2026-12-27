#!/usr/bin/env python3
"""test_sm4sh_ctlin.py SM4SHSIM: Smash 4's A + B smash option (research/ui/controls_plan.md §4.4).

Runs the sim-only script tests/sm4sh/controls/opt_ab_mario.txt with sm4shsim's --input-opts (port 1 = Mario) and checks the status each
trial starts: A and B on one tick are the forward smash (the down smash with the stick down) at the default and with the option on (the
game's own, claim sm4sh.input.ab-smash), the neutral (down) special with it off; B a tick before A is the special either way. The option
spelt out at its default gives a byte-identical run.

Needs the traces (SM_TRACES, default <repo>/build-sim) and the Smash 4 image (SM4SH_IMG); exits 77 (skipped) without them."""
import json
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ATTACK_S4_START, ATTACK_LW4_START = 0x2B, 0x2E
fails = 0


def check(cond, what):
    global fails
    print(("ok   " if cond else "FAIL ") + what)
    if not cond:
        fails += 1


def statuses(path):
    out = {}
    for line in open(path):
        if line.startswith("{"):
            d = json.loads(line)
            out[d["tick"]] = d["fighters"][0].get("state")
    return out


def entered(rec, t0, n=30):
    seq, prev = [], None
    for t in range(t0, t0 + n):
        s = rec.get(t)
        if s is not None and s != prev:
            seq.append(s)
            prev = s
    return seq


def main():
    if len(sys.argv) < 2:
        print("usage: test_sm4sh_ctlin.py SM4SHSIM", file=sys.stderr)
        return 2
    sim = sys.argv[1]
    traces = os.environ.get("SM_TRACES", os.path.join(ROOT, "build-sim"))
    if os.path.basename(traces.rstrip("/")) != "sm4sh":
        traces = os.path.join(traces, "sm4sh")
    base = os.path.join(traces, "hits", "hits_jab.jsonl")
    img = os.environ.get("SM4SH_IMG", os.path.expandvars("$SM_GAMEDATA_DIR/smash_wiiu_dlc.wua"))
    if not os.path.exists(base) or not os.path.exists(img):
        print("SKIP: needs the Smash 4 traces (SM_TRACES) and image (SM4SH_IMG)")
        return 77
    script = os.path.join(ROOT, "tests", "sm4sh", "controls", "opt_ab_mario.txt")
    with tempfile.TemporaryDirectory() as tmp:
        n = [0]

        def run(opts=""):
            n[0] += 1
            out = os.path.join(tmp, f"run{n[0]}.jsonl")
            cmd = [sim, "--img", img, "--inputs", script, "--trace", base, "--out", out, "--ticks", "480"]
            if opts:
                cmd += ["--input-opts", "P1:" + opts]
            r = subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
            if not os.path.exists(out):
                check(False, f"{opts or 'defaults'}: sm4shsim exited {r.returncode}: {r.stderr[-300:]}")
                return None
            return out

        outs = {o: run(o) for o in ("", "ab_smash=on", "ab_smash=off")}
        if any(v is None for v in outs.values()):
            return 1
        for o in ("", "ab_smash=on"):
            rec = statuses(outs[o])
            label = o or "default"
            check(ATTACK_S4_START in entered(rec, 320), f"{label}: A + B with the stick neutral is the forward smash")
            check(ATTACK_LW4_START in entered(rec, 385), f"{label}: A + B with the stick down is the down smash")
            seq = entered(rec, 445)
            check(ATTACK_S4_START not in seq and any(x >= 0x100 for x in seq), f"{label}: B a tick before A is no smash ({seq[:3]})")
        rec = statuses(outs["ab_smash=off"])
        seq = entered(rec, 320)
        check(ATTACK_S4_START not in seq and any(x >= 0x100 for x in seq), f"off: A + B with the stick neutral is no smash ({seq[:3]})")
        seq = entered(rec, 385)
        check(ATTACK_LW4_START not in seq and any(x >= 0x100 for x in seq), f"off: A + B with the stick down is no down smash ({seq[:3]})")
        check(open(outs[""], "rb").read() == open(outs["ab_smash=on"], "rb").read(), "ab_smash=on: byte-identical to the defaults")
    print(f"{'FAIL' if fails else 'ok'}: {fails} failed")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
