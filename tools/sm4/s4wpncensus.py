#!/usr/bin/env python3
"""Census of Smash 4's weapons' own sounds and effects (PB-S4-WPNFX).

Runs the recorded scenarios (tests/sm4sh/{sp,nrm,hits,pk}_*.txt with a trace in $SM_TRACES/sm4sh, and tests/sm4sh/smoke) through the
sm4shsim_fx build with --sfx-out and --fx-out and counts, per weapon ("<owner>/<folder>"): the scenarios that spawn
it, the sound plays its sound script emitted (by tone name) and the effect requests its effect script derived (by emitter
set; "model-only" and "no-entry" are requests the effect layer cannot play).

  tools/sm4/s4wpncensus.py [--build build] [--out /tmp/smashengine/wpnfx/cen] [--jobs 8] [--json FILE] [--only REGEX]
  tools/sm4/s4wpncensus.py --sweep    also every fighter's specials, smashes, tilts, aerials, jab and grab from generated
                                      scripts (on the match flow of hits/hits_jab.jsonl; the entrance is part of each run)
  tools/sm4/s4wpncensus.py --read DIR            (aggregate an earlier run's files)

Needs the game's data ($SM4SH_IMG) and the traces ($SM_TRACES). Reads game data; writes only under --out.
"""
import argparse, collections, concurrent.futures as cf, glob, json, os, re, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

FIGHTERS = """miiswordsman miigunner mario donkey link samus yoshi kirby fox pikachu luigi captain ness peach koopa zelda sheik marth gamewatch ganon
falco wario metaknight pit szerosuit pikmin diddy dedede ike lucario robot toonlink lizardon sonic purin mariod lucina pitb rosetta wiifit
littlemac murabito palutena reflet duckhunt koopajr shulk gekkouga pacman rockman mewtwo ryu lucas roy cloud bayonetta kamui""".split()

# move -> [(tick, buttons, stick x, stick y[, c-stick x, c-stick y])] from tick 300 (the entrance is over); one move per script
MOVES = {
    "n": [(300, "B", 0, 0), (303, "-", 0, 0)],
    "n_hold": [(300, "B", 0, 0), (420, "-", 0, 0)],
    "n_air": [(300, "X", 0, 0), (302, "-", 0, 0), (312, "B", 0, 0), (315, "-", 0, 0)],
    "n_air_hold": [(300, "X", 0, 0), (302, "-", 0, 0), (312, "B", 0, 0), (400, "-", 0, 0)],
    "s": [(300, "B", 1, 0), (303, "-", 0, 0)],
    "s_air": [(300, "X", 0, 0), (302, "-", 0, 0), (312, "B", 1, 0), (315, "-", 0, 0)],
    "hi": [(300, "B", 0, 1), (303, "-", 0, 0)],
    "hi_air": [(300, "X", 0, 0), (302, "-", 0, 0), (312, "B", 0, 1), (315, "-", 0, 0)],
    "lw": [(300, "B", 0, -1), (303, "-", 0, 0)],
    "lw_hold": [(300, "B", 0, -1), (400, "-", 0, 0)],
    "lw_air": [(300, "X", 0, 0), (302, "-", 0, 0), (312, "B", 0, -1), (315, "-", 0, 0)],
    "jab": [(300, "A", 0, 0), (303, "-", 0, 0), (312, "A", 0, 0), (315, "-", 0, 0), (324, "A", 0, 0), (327, "-", 0, 0)],
    "ftilt": [(300, "A", 1, 0), (303, "-", 0, 0)],
    "fsmash": [(300, "-", 0, 0, 1, 0), (306, "-", 0, 0)],
    "usmash": [(300, "-", 0, 0, 0, 1), (306, "-", 0, 0)],
    "dsmash": [(300, "-", 0, 0, 0, -1), (306, "-", 0, 0)],
    "nair": [(300, "X", 0, 0), (302, "-", 0, 0), (312, "A", 0, 0), (315, "-", 0, 0)],
    "fair": [(300, "X", 0, 0), (302, "-", 0, 0), (312, "A", 1, 0), (315, "-", 0, 0)],
    "uair": [(300, "X", 0, 0), (302, "-", 0, 0), (312, "A", 0, 1), (315, "-", 0, 0)],
    "dair": [(300, "X", 0, 0), (302, "-", 0, 0), (312, "A", 0, -1), (315, "-", 0, 0)],
    "grab": [(300, "Z", 0, 0), (303, "-", 0, 0)],
}


def gen_sweep(out):
    os.makedirs(out, exist_ok=True)
    names = []
    for f in FIGHTERS:
        for m, ev in MOVES.items():
            n = f"sw_{f}_{m}"
            with open(f"{out}/{n}.txt", "w") as fh:
                fh.write(f"fighters {f} fox\nstage end\nitems off\ndummy 1\n\n")
                for e in ev:
                    fh.write(f"{e[0]} 0 {e[1]} {e[2]} {e[3]}" + (f" {e[4]} {e[5]}" if len(e) > 4 else "") + "\n")
            names.append(n)
    return names


def run_one(a):
    binp, out, name, traces = a
    sweep = name.startswith("sw_")
    smoke = name.startswith("smoke_")   # tests/sm4sh/smoke: inputs only, on the match flow of their `# base:` trace
    if smoke:
        inp = f"{ROOT}/tests/sm4sh/smoke/{name[6:]}.txt"
        m = re.search(r"(?m)^# base: *(\S+)", open(inp).read())
        tr = f"{traces}/sm4sh/{m.group(1)}" if m else ""
    else:
        tr = f"{traces}/sm4sh/hits/hits_jab.jsonl" if sweep else f"{traces}/sm4sh/{name}.jsonl"
        inp = f"{out}/{name}.txt" if sweep else f"{ROOT}/tests/sm4sh/{name}.txt"
    if not os.path.exists(tr):
        return
    cmd = [binp, "--inputs", inp, "--trace", tr, "--out", "/dev/null", "--sfx-out", f"{out}/{name}.sfx", "--fx-out", f"{out}/{name}.fx"]
    if sweep:
        cmd += ["--ticks", "720"]
    if smoke:
        cmd += ["--ticks", "560"]
    subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=300)


def aggregate(d):
    W = collections.defaultdict(lambda: dict(scen=set(), snd=collections.Counter(), fx=collections.Counter(), spawns=0))
    for f in glob.glob(d + "/*.sfx"):
        n = os.path.basename(f)[:-4]
        for l in open(f):
            e = json.loads(l)
            w = e.get("weapon")
            if w and e["type"] == "play":
                W[w]["snd"][e.get("name") or e["id"]] += 1
                W[w]["scen"].add(n)
    for f in glob.glob(d + "/*.fx"):
        n = os.path.basename(f)[:-3]
        for l in open(f):
            e = json.loads(l)
            w = e["weapon"]
            if e["kind"] == "spawn":
                W[w]["spawns"] += 1
                W[w]["scen"].add(n)
            else:
                key = e["set"] or ("model-only:" + e["model"] if e["model"] else "no-entry:" + e["id"])
                W[w]["fx"][key] += 1
    return W


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", default=f"{ROOT}/build")
    ap.add_argument("--out", default="/tmp/smashengine/wpnfx/cen")
    ap.add_argument("--jobs", type=int, default=8)
    ap.add_argument("--json")
    ap.add_argument("--only", default="")
    ap.add_argument("--read")
    ap.add_argument("--sweep", action="store_true")
    a = ap.parse_args()
    d = a.read or a.out
    if not a.read:
        os.makedirs(d, exist_ok=True)
        traces = os.environ.get("SM_TRACES") or sys.exit("SM_TRACES is not set")
        names = sorted(os.path.basename(p)[:-4] for p in glob.glob(f"{ROOT}/tests/sm4sh/*.txt")
                       if re.match(r"(sp|nrm|hits|pk)_", os.path.basename(p)) and re.search(a.only, os.path.basename(p)))
        names += sorted("smoke_" + os.path.basename(p)[:-4] for p in glob.glob(f"{ROOT}/tests/sm4sh/smoke/*.txt")
                        if re.search(a.only, os.path.basename(p)))
        if a.sweep:
            names += [n for n in gen_sweep(d) if re.search(a.only, n)]
        with cf.ThreadPoolExecutor(a.jobs) as ex:
            list(ex.map(run_one, [(f"{a.build}/sm4shsim_fx", d, n, traces) for n in names]))
    W = aggregate(d)
    print(f"{'weapon':32} {'scen':>4} {'sound plays':>11}  {'fx requests':>11}  notes")
    rows = {}
    for w, v in sorted(W.items()):
        ns, nf = sum(v["snd"].values()), sum(v["fx"].values())
        bad = sum(c for k, c in v["fx"].items() if k.startswith(("model-only", "no-entry")))
        print(f"{w:32} {len(v['scen']):>4} {ns:>11}  {nf:>11}  " + (f"{bad} unplayable" if bad else ""))
        rows[w] = dict(scenarios=len(v["scen"]), sounds=dict(v["snd"]), fx=dict(v["fx"]))
    if a.json:
        json.dump(rows, open(a.json, "w"), indent=1, sort_keys=True)


if __name__ == "__main__":
    main()
