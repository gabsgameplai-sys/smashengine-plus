#!/usr/bin/env python3
"""The match-start sweep: idle players on every stage, in the entrances and the first seconds after GO, must not be KO'd, fall,
be launched, take damage or end in the air (smfuzz --spawn-sweep: tools/fuzz/xg_spawn.inc; docs/FUZZ.md "The match-start sweep").
The playtest of 2026-12-30 asked for it after SSB64's Mario fell through Ultimate's Final Destination as he came in.

  spawn_sweep.py [GAME ...] [--stages GAME:STAGE,..] [--fighters GAME:F,..] [--configs all|4] [--smoke] [-j N] [--bin SMFUZZ]
                 [--known FILE] [--plan-only] [-v]

GAME (default all five) picks the stages swept: each game's stages, each also the mixed match's (every stage is offered in a
mixed match). The matches on each stage:
  - every fighter of every game (forms on, partners and the Trainer's other Pokemon left out: their pick brings them), four a
    match at ports 1-4: the stage's own game's fighters together (a same-game match), the other games' mixed (a cross-game
    match), the groups rotated stage by stage so each fighter starts at every port, facing both ways, over a game's stages
    (--every-port: at every port on every stage);
  - the player configurations (--configs all, the default): 2, 3 and 4 players at every choice of ports (11 configurations;
    the stage's game picks the start points by count and order: Ultimate swaps a 1v1's two, Brawl draws them), with every
    SSB64 fighter and each other game's Mario, rotated through the ports.
--smoke is the ctest's sample (a stage of each game and the note's Final Destination, a few fighters). Known findings
(--known, default tests/xgame/spawn_known.txt: "CHECK GAME:STAGE GAME:FIGHTER  why", * for any) are listed apart and don't fail.
Exit 1 on any other finding, 77 without the games' data.
"""
import argparse
import concurrent.futures as cf
import fnmatch
import os
import subprocess
import sys
import tempfile
import tomllib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools", "dev"))
import smdev_lib as L  # noqa: E402

GAMES = ["ssb64", "melee", "brawl", "sm4sh", "ultimate"]
# 2, 3 and 4 players at every choice of the four ports
CONFIGS = [c for n in (2, 3, 4) for c in __import__("itertools").combinations(range(4), n)]
SMOKE_STAGES = ["ssb64:castle", "melee:battle", "brawl:FINAL", "sm4sh:End_f", "ultimate:fd", "ultimate:battlefield"]
SMOKE_FIGHTERS = ["ssb64:mario", "ssb64:captain", "ssb64:ness", "melee:mario", "melee:popo", "brawl:mario", "brawl:popo", "sm4sh:mario",
                  "ultimate:mario", "ultimate:edge"]


def roster(game):
    """Every playable pick of the game, forms included and partners left out (aerial_sweep.py's roster)."""
    with open(os.path.join(ROOT, "data", "fighters.toml"), "rb") as f:
        m = tomllib.load(f)["fighter"]
    partners = {e[game].get("partner") for e in m.values() if isinstance(e.get(game), dict)}
    out = []
    for e in m.values():
        g = e.get(game)
        if not isinstance(g, dict) or "kind" not in g:
            continue
        if e.get("playable", True) is False or g["kind"] in partners or g.get("status") == "broken":
            continue
        if game == "brawl" and g["kind"] == "poketrainer":
            continue
        if g["kind"] not in out:
            out.append(g["kind"])
    return [f"{game}:{k}" for k in out]


def stages(binp, game):
    r = subprocess.run([binp, "--list-stages", game], capture_output=True, text=True)
    return [f"{game}:{s.strip()}" for s in r.stdout.splitlines() if s.strip()]


def interleave(lists):
    """Round robin over the lists (the cross-game groups: a fighter of each game where there are)."""
    out, i = [], 0
    while any(i < len(x) for x in lists):
        out += [x[i] for x in lists if i < len(x)]
        i += 1
    return out


def plan(stage_list, fighters, configs, reps, every_port=False):
    """The matches: (id, stage, seed, [(fighter, port)])."""
    out = []
    for si, st in enumerate(stage_list):
        sg = st.split(":", 1)[0]
        own = [f for f in fighters if f.startswith(sg + ":")]
        others = interleave([[f for f in fighters if f.startswith(g + ":")] for g in GAMES if g != sg])
        seq = own + others   # (the own game's groups first: same-game matches; then the mixed ones)
        rot = si % 4
        for gi in range(0, len(seq), 4):
            grp = seq[gi:gi + 4]
            if len(grp) < 4 and len(seq) >= 4:
                grp += seq[:4 - len(grp)]   # (fill the last match)
            if len(grp) < 2 and len(seq) >= 2:
                grp.append(seq[0] if grp[0] != seq[0] else seq[1])
            for k in range(4 if every_port else 1):
                ports = [(j + k + rot) % 4 for j in range(len(grp))]
                out.append((f"{st}#f{gi // 4}r{k}", st, 1 + gi + k, list(zip(grp, ports))))
        if not configs:
            continue
        for ci, cfg in enumerate(CONFIGS):
            n = len(cfg)
            for gi in range(0, len(reps), n):
                grp = reps[gi:gi + n]
                if len(grp) < n:
                    grp += reps[:n - len(grp)]
                off = ci + si
                ports = [cfg[(j + off) % n] for j in range(n)]
                out.append((f"{st}#c{''.join(str(p + 1) for p in cfg)}g{gi // n}", st, 100 + ci * 7 + gi, list(zip(grp, ports))))
    return out


def load_known(path):
    out = []
    if not path or not os.path.exists(path):
        return out
    for line in open(path):
        line = line.split("#", 1)[0].strip()
        if not line:
            continue
        parts = line.split(None, 3)
        if len(parts) >= 3:
            out.append((parts[0], parts[1], parts[2]))
    return out


def is_known(known, check, stage, fighter):
    return any(fnmatch.fnmatchcase(check, c) and fnmatch.fnmatchcase(stage, s) and fnmatch.fnmatchcase(fighter, f) for c, s, f in known)


def run_shard(binp, lines, after):
    with tempfile.NamedTemporaryFile("w", suffix=".plan", delete=False) as f:
        f.write("".join(lines))
        name = f.name
    try:
        env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0")
        r = subprocess.run([binp, "--spawn-sweep", name, "--after", str(after)], capture_output=True, text=True, env=env, timeout=7200)
        return r.returncode, r.stdout, r.stderr[-600:]
    finally:
        os.unlink(name)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("games", nargs="*", default=GAMES)
    ap.add_argument("--stages", help="a comma list of GAME:STAGE instead of the games' stages")
    ap.add_argument("--fighters", help="a comma list of GAME:FIGHTER instead of every game's roster")
    ap.add_argument("--configs", default="all", choices=["all", "4"], help="all: the 2-4 player configurations too; 4: ports 1-4 only")
    ap.add_argument("--every-port", action="store_true", help="each fighter at every port on every stage (four times the matches)")
    ap.add_argument("--smoke", action="store_true", help="the ctest's sample")
    ap.add_argument("--after", type=int, default=300, help="idle ticks after GO (default 300)")
    ap.add_argument("--known", default=os.path.join(ROOT, "tests", "xgame", "spawn_known.txt"))
    ap.add_argument("--plan-only", action="store_true", help="print the plan and exit")
    ap.add_argument("-j", type=int, default=3)
    ap.add_argument("-v", action="store_true", help="every player's line, not only the findings")
    ap.add_argument("--bin")
    a = ap.parse_args()
    binp = a.bin or L.tool("smfuzz")
    if a.smoke:
        st = SMOKE_STAGES
        fighters = SMOKE_FIGHTERS
        reps = ["ssb64:mario", "ssb64:captain", "melee:mario", "brawl:mario", "sm4sh:mario", "ultimate:mario"]
    else:
        st = a.stages.split(",") if a.stages else [s for g in a.games for s in stages(binp, g)]
        fighters = a.fighters.split(",") if a.fighters else [f for g in GAMES for f in roster(g)]
        reps = [f for f in fighters if f.startswith("ssb64:")] + [f"{g}:mario" for g in GAMES[1:]]
        if a.fighters:
            reps = fighters
    matches = plan(st, fighters, a.configs == "all", reps, a.every_port or a.smoke)
    lines = [f"{mid} {stg} {seed} {' '.join(f'{f}@{p}' for f, p in pl)}\n" for mid, stg, seed, pl in matches]
    if a.plan_only:
        sys.stdout.write("".join(lines))
        return 0
    known = load_known(a.known)
    nsh = max(1, min(a.j * 4, len(lines)))
    shards = [lines[i::nsh] for i in range(nsh)]
    found, kn, failed, players, skipped = [], [], [], 0, 0
    by_check = {}
    with cf.ThreadPoolExecutor(max_workers=a.j) as ex:
        for rc, out, err in ex.map(lambda sh: run_shard(binp, sh, a.after), shards):
            if rc == 77:
                skipped += 1
                continue
            if rc not in (0,):
                failed.append(f"smfuzz exit {rc}: {err.strip()}")
            for line in out.splitlines():
                if not line.startswith("R\t"):
                    continue
                _, mid, port, fighter, checks, what = line.split("\t", 5)
                players += 1
                stage = mid.split("#", 1)[0]
                if a.v:
                    print(f"{mid} p{int(port) + 1} {fighter}: {checks} {what}")
                if checks == "ok":
                    continue
                cs = checks.split(",")
                new = [c for c in cs if not is_known(known, c, stage, fighter)]
                row = f"{mid} p{int(port) + 1} {fighter}: {checks}  {what}"
                (found if new else kn).append(row)
                for c in new:
                    by_check.setdefault(c, set()).add(stage)
    if skipped == len(shards):
        print("spawn_sweep: SKIP (no game data)")
        return 77
    for r in sorted(found):
        print("FINDING", r)
    if a.v:
        for r in sorted(kn):
            print("known  ", r)
    for f in failed:
        print("FAILED", f)
    print(f"spawn_sweep: {len(st)} stages, {len(lines)} matches, {players} players; {len(found)} findings, {len(kn)} known")
    for c, ss in sorted(by_check.items()):
        print(f"  {c}: {len(ss)} stages: {', '.join(sorted(ss)[:12])}{' ...' if len(ss) > 12 else ''}")
    return 1 if found or failed else 0


if __name__ == "__main__":
    sys.exit(main())
