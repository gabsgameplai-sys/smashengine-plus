#!/usr/bin/env python3
"""The KO sweep: every game's fighters x every game's stages x each KO kind, one KO must take one stock and the fighter come back
(smfuzz --ko-sweep: tools/fuzz/xg_ko.inc; docs/FUZZ.md "The KO sweep"). The playtests of 2026-12-24 and 2026-12-31 asked for it after a
Smash 4 and then an Ultimate star KO took every stock of a player at once.

  ko_sweep.py [GAME ...] [--stages GAME:STAGE,..] [--fighters GAME:F,..] [--kinds side,bottom,star,screen] [--attacker GAME:F]
              [--smoke] [-j N] [--bin SMFUZZ] [--known FILE] [--plan-only] [-v]

GAME (default all five) picks the stages swept: each game's stages (every stage is offered in a mixed match). On each stage, every
fighter of every game (tools/spawn_sweep.py's roster) is KO'd once per kind, by --attacker (default ultimate:mario, the C-stick up
smash; Smash 4's Mario when the victim is the attacker's fighter) for the top KOs. A KO of each kind of each fighter on
each stage is a line of the plan: the whole sweep is long (some 20 000 KOs); --kinds and --stages cut it. The fighters rotate over the
stages (--fighters-per-stage N, default all): with N each stage KOs N of the roster, a different N on the next stage.
--smoke is the ctest's sample (a stage of each game, each game's Mario and a few others, every kind).
Known findings (--known, default tests/xgame/ko_known.txt: "CHECK GAME:STAGE GAME:FIGHTER KIND  why", * for any) are listed apart and
don't fail. noko and kind (a hit that missed, a top KO the game blasted) are coverage, not stock bugs: listed, never a failure.
Exit 1 on any other finding, 77 without the games' data.
"""
import argparse
import concurrent.futures as cf
import fnmatch
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
sys.path.insert(0, os.path.join(ROOT, "tools", "dev"))
import smdev_lib as L  # noqa: E402
from spawn_sweep import GAMES, roster, stages  # noqa: E402

KINDS = ["side", "bottom", "star", "screen"]
COVERAGE = {"noko", "kind"}
SMOKE_STAGES = ["ssb64:castle", "melee:battle", "brawl:FINAL", "sm4sh:End_f", "ultimate:fd", "ultimate:smashville"]
SMOKE_FIGHTERS = ["ssb64:mario", "ssb64:ness", "melee:mario", "melee:popo", "brawl:mario", "sm4sh:mario", "ultimate:mario", "ultimate:cloud"]


def plan(stage_list, fighters, kinds, attacker, per_stage):
    out = []
    for si, st in enumerate(stage_list):
        pick = fighters
        if per_stage and per_stage < len(fighters):
            o = (si * per_stage) % len(fighters)
            pick = (fighters[o:] + fighters[:o])[:per_stage]
        for fi, f in enumerate(pick):
            atk = attacker if f != attacker else "sm4sh:mario" if attacker == "ultimate:mario" else "ultimate:mario"   # (not a fighter on itself)
            for k in kinds:
                out.append(f"{st}#{f}#{k} {st} {1 + si * 7 + fi} {k} {f}@1 {atk}@0\n")
    return out


def load_known(path):
    out = []
    if path and os.path.exists(path):
        for line in open(path):
            parts = line.split("#", 1)[0].split(None, 4)
            if len(parts) >= 4:
                out.append(tuple(parts[:4]))
    return out


def is_known(known, check, stage, fighter, kind):
    return any(fnmatch.fnmatchcase(check, c) and fnmatch.fnmatchcase(stage, s) and fnmatch.fnmatchcase(fighter, f) and fnmatch.fnmatchcase(kind, k)
               for c, s, f, k in known)


def run_shard(binp, lines):
    with tempfile.NamedTemporaryFile("w", suffix=".plan", delete=False) as f:
        f.write("".join(lines))
        name = f.name
    try:
        env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0")
        r = subprocess.run([binp, "--ko-sweep", name], capture_output=True, text=True, env=env, timeout=4 * 3600)
        return r.returncode, r.stdout, r.stderr[-600:]
    finally:
        os.unlink(name)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("games", nargs="*", default=GAMES)
    ap.add_argument("--stages")
    ap.add_argument("--fighters")
    ap.add_argument("--kinds", default=",".join(KINDS))
    ap.add_argument("--attacker", default="ultimate:mario")
    ap.add_argument("--fighters-per-stage", type=int, default=0)
    ap.add_argument("--smoke", action="store_true")
    ap.add_argument("--known", default=os.path.join(ROOT, "tests", "xgame", "ko_known.txt"))
    ap.add_argument("--plan-only", action="store_true")
    ap.add_argument("-j", type=int, default=3)
    ap.add_argument("-v", action="store_true")
    ap.add_argument("--bin")
    a = ap.parse_args()
    binp = a.bin or L.tool("smfuzz")
    if a.smoke:
        st, fighters = SMOKE_STAGES, SMOKE_FIGHTERS
    else:
        st = a.stages.split(",") if a.stages else [s for g in a.games for s in stages(binp, g)]
        fighters = a.fighters.split(",") if a.fighters else [f for g in GAMES for f in roster(g)]
    lines = plan(st, fighters, a.kinds.split(","), a.attacker, a.fighters_per_stage)
    if a.plan_only:
        sys.stdout.write("".join(lines))
        return 0
    known = load_known(a.known)
    nsh = max(1, min(a.j * 4, len(lines)))
    shards = [lines[i::nsh] for i in range(nsh)]
    found, kn, cov, failed, kos, skipped = [], [], [], [], 0, 0
    by_check = {}
    with cf.ThreadPoolExecutor(max_workers=a.j) as ex:
        for rc, out, err in ex.map(lambda sh: run_shard(binp, sh), shards):
            if rc == 77:
                skipped += 1
                continue
            if rc != 0:
                failed.append(f"smfuzz exit {rc}: {err.strip()}")
            for line in out.splitlines():
                if not line.startswith("K\t"):
                    continue
                _, mid, port, fighter, checks, what = line.split("\t", 5)
                kos += 1
                stage, _, kind = mid.split("#")
                row = f"{stage} {fighter} {kind}: {checks}  {what}"
                if a.v:
                    print(row)
                if checks == "ok":
                    continue
                cs = checks.split(",")
                new = [c for c in cs if c not in COVERAGE and not is_known(known, c, stage, fighter, kind)]
                (found if new else cov if all(c in COVERAGE for c in cs) else kn).append(row)
                for c in new:
                    by_check.setdefault(c, set()).add(stage)
    if skipped == len(shards):
        print("ko_sweep: SKIP (no game data)")
        return 77
    for r in sorted(found):
        print("FINDING", r)
    for r in sorted(kn) if a.v else []:
        print("known  ", r)
    for r in sorted(cov) if a.v else []:
        print("coverage", r)
    for f in failed:
        print("FAILED", f)
    print(f"ko_sweep: {len(st)} stages, {len(lines)} KOs asked, {kos} run; {len(found)} findings, {len(kn)} known, {len(cov)} coverage gaps (noko/kind)")
    for c, ss in sorted(by_check.items()):
        print(f"  {c}: {len(ss)} stages: {', '.join(sorted(ss)[:12])}{' ...' if len(ss) > 12 else ''}")
    return 1 if found or failed else 0


if __name__ == "__main__":
    sys.exit(main())
