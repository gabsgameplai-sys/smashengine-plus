#!/usr/bin/env python3
"""The side-special sweep: every Ultimate fighter's side special with the stick toward and away from its facing, on the
ground and in the air, placed facing right and facing left, against the game's (Eden) answer. The playtest of
2026-12-30 (Terry, note 2) asked for it: "whether using one from the reverse side flips the fighter, since it may differ
per move".

  side_sweep.py [--fighters a,b] [-j N] [--bin SMSIDE]           our sim (tools/specials/smside.c) against the table
  side_sweep.py --record-eden OUTDIR [--fighters a,b] [-j N] [--keep]
                                                                  record the game's answer in Eden (probes/switch/run_probe.py
                                                                  --headless, one script a fighter) and write the table

Each case (smside.c's kCases, the probe script's schedule below): the fighter placed at x 0 facing +1 (_r) or -1 (_l),
an idle Fox at x 75; ground: 20 ticks later the special button with the stick full toward (f) or away from (b) the
placed facing; air: a full hop 20 ticks after the place, the same input 14 ticks after the jump's press. What is compared:
the status the fighter enters within 8 ticks of the input (`st`), its facing 5 and 30 ticks into it (`f5`, `f30`) and
which way it travelled over 40 ticks against the facing before the input (`dx`: f, b or 0 under 3 units); `f0` (the
facing before the input: the fighters that turn to the opponent by themselves have turned by then) and `sit` must agree
too, or the case did not start alike.

The game's answers are research/ultimate/side_specials.toml (written by --record-eden; the traces stay in OUTDIR and are
not part of the repo). KNOWN lists the cases whose difference is recorded as a divergence. Exit 1 on any other
difference, 77 without the game's data.
"""
import argparse
import concurrent.futures as cf
import json
import os
import re
import subprocess
import sys
import tomllib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools", "dev"))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import smdev_lib as L  # noqa: E402
from aerial_sweep import roster  # noqa: E402

TABLE = os.path.join(ROOT, "research", "ultimate", "side_specials.toml")
FIELDS = ("f0", "sit", "st", "f5", "f30", "dx")

# smside.c's schedule (keep the two alike)
CASES = [("ground_f_r", 1, False, 1), ("ground_b_r", 1, False, -1), ("air_f_r", 1, True, 1), ("air_b_r", 1, True, -1),
         ("ground_f_l", -1, False, 1), ("ground_b_l", -1, False, -1), ("air_f_l", -1, True, 1), ("air_b_l", -1, True, -1)]
CASE_TICKS, LEAD, JUMP_HOLD, AIR_GAP, DUMMY_X, START = 160, 20, 6, 14, 75, 300

# (fighter, case) -> the divergence that records the difference (research/ultimate/divergences.toml)
_OPEN = "ult.side-sweep.open"
_CARRY = "ult.side-sweep.carry"
KNOWN = {
    ("yoshi", "ground_b_r"): _OPEN, ("wario", "ground_f_l"): _OPEN,
    **{("wario", c): _OPEN for c in ("air_f_r", "air_b_r", "air_f_l", "air_b_l")},
    **{("lucas", c): _OPEN for c in ("air_f_r", "air_b_r", "air_f_l", "air_b_l")},
    ("gekkouga", "air_b_r"): _OPEN, ("gekkouga", "air_b_l"): _OPEN,
    ("pickel", "ground_b_l"): _OPEN, ("pickel", "air_b_l"): _OPEN,
    ("pacman", "air_b_r"): _CARRY, ("pacman", "air_b_l"): _CARRY,
    **{("bayonetta", c): _CARRY for c in ("air_b_r", "ground_f_l", "ground_b_l", "air_f_l", "air_b_l")},
}


def setup_ok(case, facts):
    """The case started as meant: the placed facing, on the ground or in the air. The probe's place keeps a status (Wario's bike
    carries him off the stage and the next case starts from the ledge; the Miis never leave the entry), so such cases are not
    the side special's answer and are left out of the table."""
    _, facing, air, _ = case
    return facts.get("f0") == facing and facts.get("sit") == ("a" if air else "g")


def script(kind):
    """The probe script of one fighter: the eight cases from tick START."""
    lines = [f"# side-special sweep (tools/side_sweep.py): {kind}, eight cases of {CASE_TICKS} ticks from {START}",
             f"#   probes/switch/run_probe.py --headless side_{kind}.txt side_{kind}.jsonl --ticks {START + CASE_TICKS * len(CASES) + 10}",
             f"fighters {kind} fox", "stage end", "items off", "dummy 1", ""]
    for i, (name, facing, air, toward) in enumerate(CASES):
        t = START + i * CASE_TICKS
        lines.append(f"place {t} 0 0 0 {facing}")
        lines.append(f"place {t} 1 {DUMMY_X} 0 -1")
    for i, (name, facing, air, toward) in enumerate(CASES):
        t = START + i * CASE_TICKS
        at = t + LEAD + (AIR_GAP if air else 0)
        if air:
            lines += [f"{t + LEAD} 0 X 0 0", f"{t + LEAD + JUMP_HOLD} 0 - 0 0"]
        lines += [f"{at} 0 B {facing * toward} 0", f"{at + 2} 0 - 0 0"]
    return "\n".join(lines) + "\n"


def facts_from_trace(path):
    """The eight cases' facts out of a game trace (the same rules as smside.c's run_case)."""
    rec = {}
    with open(path) as f:
        for line in f:
            try:
                d = json.loads(line)
            except ValueError:
                continue
            fs = [q for q in d.get("fighters", []) if q.get("port") == 0]
            if fs:
                rec[d["tick"]] = fs[0]
    out = {}
    for i, (name, facing, air, toward) in enumerate(CASES):
        t = START + i * CASE_TICKS
        at = t + LEAD + (AIR_GAP if air else 0)
        pre = rec.get(at - 1)
        if not pre:
            continue
        st0 = pre["state"]
        st, st_tick = -1, -1
        for k in range(at, at + 8):
            r = rec.get(k)
            if r and r["state"] != st0:
                st, st_tick = r["state"], k
                break
        f0 = int(pre["facing"])
        f5 = int(rec[st_tick + 5]["facing"]) if st_tick >= 0 and st_tick + 5 in rec else 0
        f30 = int(rec[st_tick + 30]["facing"]) if st_tick >= 0 and st_tick + 30 in rec else 0
        dx = "0"
        if st_tick >= 0 and st_tick + 40 in rec:
            d = (rec[st_tick + 40]["pos"][0] - rec[st_tick]["pos"][0]) * f0
            dx = "f" if d > 3 else "b" if d < -3 else "0"
        facts = {"f0": f0, "sit": "g" if pre.get("ground") else "a", "st": st, "f5": f5, "f30": f30, "dx": dx,
                 "name": rec[st_tick].get("state_name", "") if st_tick >= 0 else ""}
        if setup_ok(CASES[i], facts):
            out[name] = facts
    return out


CASE_RE = re.compile(r"^case (\S+) f0 ([+-]\d) sit (\w) st (-?\d+) (\S+) f5 ([+-]\d) f30 ([+-]\d) dx (\w)")


def facts_from_sim(binp, kind):
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0")
    r = subprocess.run([binp, "--p", kind], capture_output=True, text=True, env=env, timeout=600)
    if r.returncode == 77:
        return None, 77, ""
    out = {}
    for line in r.stdout.splitlines():
        m = CASE_RE.match(line)
        if m:
            out[m.group(1)] = {"f0": int(m.group(2)), "sit": m.group(3), "st": int(m.group(4)), "name": m.group(5), "f5": int(m.group(6)),
                               "f30": int(m.group(7)), "dx": m.group(8)}
    return out, r.returncode, r.stderr[-300:]


def load_table():
    if not os.path.exists(TABLE):
        return {}
    with open(TABLE, "rb") as f:
        return tomllib.load(f).get("fighter", {})


def write_table(tab):
    """research/ultimate/side_specials.toml: one table per fighter, one inline table per case."""
    out = ["# The game's side specials toward and away from the facing (tools/side_sweep.py --record-eden; Eden, Ultimate 13.0.2).",
           "# Per fighter and case (side_sweep.py's docstring): f0 the facing before the input, sit g / a, st the status entered,",
           "# f5 / f30 the facing 5 and 30 ticks into it, dx the way it travelled against f0 (f, b, 0), name the game's status name.",
           "# Tier 3 (measured on the game). Regenerate with --record-eden; don't edit by hand.", ""]
    for kind in sorted(tab):
        out.append(f"[fighter.{kind}]")
        for name, *_ in CASES:
            c = tab[kind].get(name)
            if not c:
                continue
            out.append(f'{name} = {{ f0 = {c["f0"]}, sit = "{c["sit"]}", st = {c["st"]}, f5 = {c["f5"]}, f30 = {c["f30"]}, dx = "{c["dx"]}", '
                       f'name = "{c.get("name", "")}" }}')
        out.append("")
    with open(TABLE, "w") as f:
        f.write("\n".join(out))


def record_eden(a, kinds):
    os.makedirs(a.record_eden, exist_ok=True)
    scripts = []
    for k in kinds:
        p = os.path.join(a.record_eden, f"side_{k}.txt")
        with open(p, "w") as f:
            f.write(script(k))
        scripts.append(p)
    groups = [scripts[i::a.j] for i in range(a.j)]
    probe = os.path.join(ROOT, "probes", "switch", "run_probe.py")

    def run(g):
        if not g:
            return 0
        log = os.path.join(a.record_eden, f"run_{os.path.basename(g[0])}.log")
        with open(log, "w") as lf:
            return subprocess.run([sys.executable, probe, "--headless", "--session", a.record_eden] + g, stdout=lf, stderr=subprocess.STDOUT,
                                  timeout=60 * 30 * len(g)).returncode

    with cf.ThreadPoolExecutor(max_workers=a.j) as ex:
        list(ex.map(run, groups))
    tab = load_table()
    missing = []
    for k in kinds:
        tr = os.path.join(a.record_eden, f"side_{k}.jsonl")
        f = facts_from_trace(tr) if os.path.exists(tr) else {}
        if len(f) < len(CASES):
            missing.append(k)
        if f:
            tab[k] = f
        if os.path.exists(tr) and not a.keep:
            os.remove(tr)   # (each trace is ~12 MB: only the table is kept unless --keep)
    write_table(tab)
    print(f"{TABLE}: {len(tab)} fighters" + (f"; no whole trace for {', '.join(missing)}" if missing else ""))
    return 1 if missing else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--fighters", help="a comma list instead of the roster")
    ap.add_argument("-j", type=int, default=3)
    ap.add_argument("--bin")
    ap.add_argument("--record-eden", metavar="OUTDIR")
    ap.add_argument("--keep", action="store_true", help="--record-eden: keep the traces (~12 MB a fighter)")
    a = ap.parse_args()
    kinds = a.fighters.split(",") if a.fighters else roster("ultimate")
    if a.record_eden:
        return record_eden(a, kinds)
    binp = a.bin or L.tool("smside")
    tab = load_table()
    if not tab:
        print(f"no table at {TABLE}: record it with --record-eden")
        return 1
    wrong, failed, known, unrec, cases = [], [], [], [], 0
    with cf.ThreadPoolExecutor(max_workers=a.j) as ex:
        for kind, (facts, rc, err) in zip(kinds, ex.map(lambda k: facts_from_sim(binp, k), kinds)):
            if rc == 77:
                print("ultimate: SKIP (no game data)")
                return 77
            if rc != 0 or facts is None:
                failed.append(f"{kind}: exit {rc} {err.strip()}")
                continue
            game = tab.get(kind)
            if not game:
                unrec.append(kind)   # (no case of it set up in the recording: the Miis never leave the entry in the probe)
                continue
            for case in CASES:
                name = case[0]
                g, s = game.get(name), facts.get(name)
                if not g or not s or not setup_ok(case, g):
                    continue
                cases += 1
                diff = [f"{fl} game {g[fl]} sim {s[fl]}" for fl in FIELDS if g[fl] != s[fl]]
                if not diff:
                    continue
                line = f"{kind} {name}: " + ", ".join(diff) + f" (game {g.get('name', '')}, sim {s.get('name', '')})"
                (known if (kind, name) in KNOWN else wrong).append(line + (f" [{KNOWN[(kind, name)]}]" if (kind, name) in KNOWN else ""))
    for line in wrong + failed:
        print(line)
    print(f"ultimate: {len(kinds)} fighters, {cases} cases, {len(wrong)} wrong, {len(known)} known (divergences), {len(failed)} failed"
          + (f"; not recorded: {', '.join(unrec)}" if unrec else ""))
    return 1 if wrong or failed else 0


if __name__ == "__main__":
    sys.exit(main())
