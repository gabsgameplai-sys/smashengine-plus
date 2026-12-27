#!/usr/bin/env python3
"""Melee regressions from PB-M-ROY (the open Melee items of 2026-11-22), on the sim's effect events and traces. SKIPs
(passes) without the disc, the traces or the build.

    tools/test_melee_roy.py [--build DIR]

- Roy's and Marth's neutral-B sweep: ftmars.c:ftMs_SpecialN_801365A8 (accessory4_cb, set when End starts) spawns
  efSync 0x511 (Roy; 0x4F2 Marth) on the root joint the tick End begins (specials_roy_n, specials_marth_n_tap). The red
  crescent the notes asked for is this effect, not 0x3FD (the ground dust under it).
- Kirby's copy of the move has none (the callback switches on the fighter's own kind).
- The Ice Climbers riding Poke Floats (tests/melee_gfx/gfx_ic_pura.txt): every fighter field (poses, hurtboxes and ECBs
  included) matches the Dolphin trace strictly through tick 1479 since PB-M-LINK ported the leg IK and TopN's slope
  tilt (ft_80089B08, melee_leg_ik); the playtest's "Nana falls through the floats" never showed against it. The items
  are left out: Popo's ice block spawns against a turned balloon's sloped wall (divergence melee.ic.ice-block-turned-float),
  and the 1% Popo takes at 1480 (after the block's path has parted from the game's) is not checked.
The entrance stand's normals (GX_VA_NBT) are checked by melee_entry_fx.
"""
import argparse
import json
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ISO = os.path.expandvars("$SM_GAMEDATA_DIR/melee_usa.iso")
TR = os.environ.get("SM_TRACES", os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "build-sim")) + "/melee/specials"


def load(path):
    # (a game trace prints a NaN speed as nan)
    return [json.loads(l.replace("nan", "NaN")) for l in open(path)]


def run(sim, name, tmp, script_dir="tests/melee"):
    script = os.path.join(ROOT, script_dir, name + ".txt")
    trace = os.path.join(TR, name + ".exp.jsonl")
    out, fx = os.path.join(tmp, name + ".jsonl"), os.path.join(tmp, name + ".fx")
    subprocess.run([sim, "--iso", ISO, "--inputs", script, "--trace", trace, "--out", out, "--fx-out", fx],
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True)
    return trace, out, [json.loads(l) for l in open(fx)]


def end_tick(out):
    for t in load(out):
        if t["fighters"][0]["state_name"].startswith("SpecialNEnd"):
            return t["tick"]
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", default=os.path.join(ROOT, "build"))
    a = ap.parse_args()
    sim = os.path.join(a.build, "meleesim")
    names = ("specials_roy_n", "specials_marth_n_tap", "specials_kirby_copy_emblem", "gfx_ic_pura")
    need = [ISO, sim] + [os.path.join(TR, n + ".exp.jsonl") for n in names]
    missing = [p for p in need if not os.path.exists(p)]
    if missing:
        print("SKIP: missing " + ", ".join(missing))
        return 0
    fails = []
    with tempfile.TemporaryDirectory() as tmp:
        for name, gfx in (("specials_roy_n", 0x511), ("specials_marth_n_tap", 0x4F2)):
            _, out, rows = run(sim, name, tmp)
            t = end_tick(out)
            hit = [r for r in rows if r["gfx"] == gfx]
            if t is None or [(r["tick"], r["entity"], r["joint"]) for r in hit] != [(t, 0, 0)]:
                fails.append("%s: the sweep %#x on the root at End's first tick %s, got %s" %
                             (name, gfx, t, [(r["tick"], r["entity"], r["joint"]) for r in hit]))
        _, _, rows = run(sim, "specials_kirby_copy_emblem", tmp)
        if any(r["gfx"] in (0x4F2, 0x4F3, 0x511, 0x512) for r in rows):
            fails.append("specials_kirby_copy_emblem: Kirby's copy made Marth's / Roy's sweep")
        trace, out, _ = run(sim, "gfx_ic_pura", tmp, "tests/melee_gfx")
        r = subprocess.run([sys.executable, os.path.join(ROOT, "tools/tracediff.py"), "--game", "melee", "--strict",
                            "--ignore", "items.*", "--to-tick", "1479", trace, out],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if r.returncode != 0:
            fails.append("gfx_ic_pura: the climbers' and Fox's records differ through tick 1479 (the leg IK and TopN's "
                         "slope tilt on the balloons)")
    for f in fails:
        print("FAIL " + f)
    print("PASS" if not fails else "%d failure(s)" % len(fails))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
