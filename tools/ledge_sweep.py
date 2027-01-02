#!/usr/bin/env python3
"""The ledge sweep: every game's fighters at every game's ledges in a mixed match (xgamesim --inputs ledgefight;
docs/FUZZ.md "The ledge sweep"). Asked for after an SSB64 fighter on Brawl's Battlefield could no longer catch one of
the stage's ledges (the other was fine), seen in a player's match of 2026-12-31.

  ledge_sweep.py [--stages GAME:STAGE,..] [--fighters GAME:F,..] [--guards GAME:F,..] [--ticks N] [--seeds N]
                 [--smoke] [-j N] [--bin XGAMESIM] [-v]

Each fighter (default every game's roster, tools/spawn_sweep.py's) goes for one of the stage's two outer ledges, each in turn,
catches it and leaves it every way (climb, attack, roll, jump, drop, away) while a guard of another game (the next game's
Mario, round the five) stands by it hitting whoever is there, and every third period goes for the ledge itself (one catch
against a holder: occupancy and trumps across games). Findings:
  afar   a fighter whose game reports it holding a ledge while far from it for 40 ticks: an occupancy never let go, which
         keeps every other game's fighter off that ledge for good;
  side   a ledge the fighter never caught though it spent 30 ticks or more falling by it, facing it, free in the air;
  again  a ledge the fighter caught before that it didn't catch again in 75 ticks falling by it, facing it, free in the air,
         since (the 45 ticks after leaving a ledge aside: each game's regrab wait), with the state it left the last one in;
  two    two games' fighters on one ledge; stuck: one state for 20 s (xgamesim's own checks).
Coverage (listed, not failures): left / right, a ledge the fighter was never by (the sweep's simple pads don't bring
every fighter back to every ledge).
Exit 1 on a finding, 77 without the games' data.
"""
import argparse
import concurrent.futures as cf
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
sys.path.insert(0, os.path.join(ROOT, "tools", "dev"))
import smdev_lib as L  # noqa: E402
from spawn_sweep import GAMES, roster  # noqa: E402

STAGES = ["ssb64:pupupu", "melee:battle", "brawl:BATTLEFIELD", "sm4sh:BattleField_f", "ultimate:battle_field",
          "melee:last", "brawl:FINAL", "ultimate:fd"]
SMOKE_STAGES = ["brawl:BATTLEFIELD", "ultimate:battle_field"]
SMOKE_FIGHTERS = ["ssb64:mario", "ssb64:fox", "melee:marth", "brawl:marth", "sm4sh:marth", "ultimate:marth", "ultimate:pichu"]

NEAR_MIN = 30   # ticks falling by a ledge, facing it, before a ledge never caught counts as one the fighter can't take
CATCH = re.compile(r"^  (\S+): .* ledge catches \((\d+) ticks held; (\d+) left, (\d+) right; (\d+), (\d+) ticks by them\)")


def guard_for(fighter, guards):
    g = fighter.split(":", 1)[0]
    if guards:
        others = [x for x in guards if not x.startswith(g + ":")]
        return others[sum(map(ord, fighter)) % len(others)] if others else guards[0]
    return f"{GAMES[(GAMES.index(g) + 1) % len(GAMES)]}:mario"


def run(binp, stage, fighter, guard, ticks, seeds):
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0")
    cmd = [binp, "--stage", stage, "--p", fighter, "--p", guard, "--inputs", "ledgefight", "--stocks", "99", "--ticks", str(ticks),
           "--fuzz", str(seeds)]
    r = subprocess.run(cmd, capture_output=True, text=True, env=env, timeout=3600)
    return stage, fighter, guard, r.returncode, r.stdout + r.stderr


def judge(stage, fighter, guard, rc, out):
    finds, cov = [], []
    if "bad --p" in out or "bad --stage" in out:
        return None, [f"{stage} {fighter}: not in this build"]
    catches = {}
    for line in out.splitlines():
        m = CATCH.match(line)
        if m:
            catches.setdefault(m.group(1), tuple(int(m.group(k)) for k in (3, 4, 5, 6)))
        if "holds a ledge from afar" in line:
            finds.append(f"afar  {stage} {fighter} (guard {guard}): {line.strip()}")
        elif "two games' fighters on ledge" in line:
            finds.append(f"two   {stage} {fighter} (guard {guard}): {line.strip()}")
        elif "stuck in state" in line:
            finds.append(f"stuck {stage} {fighter} (guard {guard}): {line.strip()}")
        elif "not caught again" in line:
            finds.append(f"again {stage} {fighter} (guard {guard}): {line.strip()}")
        elif line.startswith("  the ") and " ledge, caught " in line and finds and finds[-1].startswith("again"):
            finds[-1] += " --" + line.strip()[3:]
    left, right, near_l, near_r = catches.get(fighter, (0, 0, 0, 0))
    for side, got, near in (("left", left, near_l), ("right", right, near_r)):
        if got:
            continue
        if near >= NEAR_MIN:
            finds.append(f"side  {stage} {fighter} (guard {guard}): the {side} ledge never caught in {near} ticks falling by it "
                         f"({left} left, {right} right)")
        else:
            cov.append(f"{side:5} {stage} {fighter}: never by the {side} ledge to catch it ({near} ticks)")
    return finds, cov


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--stages")
    ap.add_argument("--fighters")
    ap.add_argument("--guards", help="a comma list of guards (each fighter gets one of another game)")
    ap.add_argument("--ticks", type=int, default=6000)
    ap.add_argument("--seeds", type=int, default=1)
    ap.add_argument("--smoke", action="store_true", help="the ctest's sample")
    ap.add_argument("-j", type=int, default=3)
    ap.add_argument("-v", action="store_true")
    ap.add_argument("--bin")
    a = ap.parse_args()
    binp = a.bin or L.tool("xgamesim")
    st = a.stages.split(",") if a.stages else SMOKE_STAGES if a.smoke else STAGES
    fighters = a.fighters.split(",") if a.fighters else SMOKE_FIGHTERS if a.smoke else [f for g in GAMES for f in roster(g)]
    guards = a.guards.split(",") if a.guards else None
    jobs = [(s, f, guard_for(f, guards)) for s in st for f in fighters]
    finds, cov, skipped = [], [], 0
    with cf.ThreadPoolExecutor(max_workers=a.j) as ex:
        for stage, fighter, guard, rc, out in ex.map(lambda j: run(binp, j[0], j[1], j[2], a.ticks, a.seeds), jobs):
            if rc == 77:
                skipped += 1
                continue
            f, c = judge(stage, fighter, guard, rc, out)
            if f is None:
                cov += c
                continue
            finds += f
            cov += c
            if a.v:
                print(f"{stage} {fighter} (guard {guard}): rc {rc}, {len(f)} findings")
    if skipped == len(jobs):
        print("ledge_sweep: SKIP (no game data)")
        return 77
    for line in cov:
        print("coverage", line)
    for line in finds:
        print(line)
    print(f"ledge_sweep: {len(jobs) - skipped} matches, {len(finds)} findings, {len(cov)} coverage notes")
    return 1 if finds else 0


if __name__ == "__main__":
    sys.exit(main())
