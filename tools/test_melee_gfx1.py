#!/usr/bin/env python3
"""Melee presentation regressions from the owner's playtest notes of 2026-11-21 (PB-M-GFX1), on the sim's effect
events and traces. SKIPs (passes) without the disc, the traces or the build.

    tools/test_melee_gfx1.py [--build DIR]

- Young Link's bomb blows up with the common explosion: efSync_Spawn(0x40E) at the bomb (itlinkbomb.c:it_8029F69C ->
  it_80272A60), world-placed, the tick it explodes in his hand in specials_clink_lw (449).
- Falco's blaster flashes at the muzzle every shot (itfoxblaster.c:it_802ADF10, efSync_Spawn(1166)).
- Dr. Mario's taunt makes its pill (tests/melee/specials_drmario_appeal.txt): the trace matches and the item is there.
- Young Link's fire arrow keeps burning where it sticks (PB-X-MELEE): itlinkarrow.c:it_802A9458's efSync_Spawn(0x448, gobj,
  jobj, &(0, 0, 5)) on the arrow's root at each stick of specials_clink_n (161, 298, 421, 529); Link's arrow has none.
- Young Link drawing the bow with a bomb in hand (tests/melee_gfx/gfx_clink_items.txt, its trace): the script's ItemVisible 0
  hands the hand's joints back to the animation at once (ftAnim_80070CC4), so the arrow nocked the same frame (503) starts
  at the thumb of the animation's pose (PB-X-MELEE). The bomb thrown down from a jump leaves the hand at 605 where the
  game's does (PB-M-LINK): the hand pose lies on the animation skeleton's joints, which keep their other channels, and
  ftAnim_800707B0 copies them whole onto the drawn hand. The whole trace matches.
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


def run(sim, name, tmp, script_dir="tests/melee"):
    script = os.path.join(ROOT, script_dir, name + ".txt")
    trace = os.path.join(TR, name + ".exp.jsonl")
    out, fx = os.path.join(tmp, name + ".jsonl"), os.path.join(tmp, name + ".fx")
    subprocess.run([sim, "--iso", ISO, "--inputs", script, "--trace", trace, "--out", out, "--fx-out", fx],
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True)
    rows = [json.loads(l) for l in open(fx)]
    return trace, out, rows


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", default=os.path.join(ROOT, "build"))
    a = ap.parse_args()
    sim = os.path.join(a.build, "meleesim")
    need = [ISO, sim] + [os.path.join(TR, n + ".exp.jsonl") for n in
                         ("specials_clink_lw", "specials_falco_laser", "specials_drmario_appeal", "specials_clink_n",
                          "specials_link_n")] + [os.path.join(TR, "gfx_clink_items.exp.jsonl")]
    missing = [p for p in need if not os.path.exists(p)]
    if missing:
        print("SKIP: missing " + ", ".join(missing))
        return 0
    fails = []
    with tempfile.TemporaryDirectory() as tmp:
        _, _, rows = run(sim, "specials_clink_lw", tmp)
        if not any(r["gfx"] == 0x40E and r["tick"] == 449 for r in rows):
            fails.append("specials_clink_lw: no explosion 0x40E at tick 449")
        _, _, rows = run(sim, "specials_falco_laser", tmp)
        if not any(r["gfx"] == 1166 for r in rows):
            fails.append("specials_falco_laser: no muzzle blast 1166")
        trace, out, _ = run(sim, "specials_drmario_appeal", tmp)
        r = subprocess.run([sys.executable, os.path.join(ROOT, "tools/tracediff.py"), "--game", "melee", "--strict", trace, out],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if r.returncode != 0:
            fails.append("specials_drmario_appeal: trace differs")
        pill = [json.loads(l) for l in open(out)]
        if not any(i.get("kind") == 49 and i.get("state") == 2 for t in pill if t["tick"] == 131 for i in t.get("items", [])):
            fails.append("specials_drmario_appeal: no taunt pill (kind 49, state 2) at tick 131")
        _, _, rows = run(sim, "specials_clink_n", tmp)
        fire = sorted(r["tick"] for r in rows if r["gfx"] == 0x448 and r["spawn"] == 7 and r["pos"] == [0, 0, 5])
        if fire != [161, 298, 421, 529]:
            fails.append("specials_clink_n: the stuck fire arrow's 0x448 at %s, not 161, 298, 421, 529" % fire)
        _, _, rows = run(sim, "specials_link_n", tmp)
        if any(r["gfx"] == 0x448 for r in rows):
            fails.append("specials_link_n: Link's arrow made the fire arrow's 0x448")
        trace, out, _ = run(sim, "gfx_clink_items", tmp, "tests/melee_gfx")
        r = subprocess.run([sys.executable, os.path.join(ROOT, "tools/tracediff.py"), "--game", "melee", "--strict",
                            trace, out], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if r.returncode != 0:
            fails.append("gfx_clink_items: trace differs (the arrow nocked with the bomb hidden, 503; the bomb thrown, 605)")
    for f in fails:
        print("FAIL " + f)
    print("PASS" if not fails else "%d failure(s)" % len(fails))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
