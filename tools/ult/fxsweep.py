#!/usr/bin/env python3
"""fxsweep.py: Ultimate's every-move effects sweep (docs/porting/fx-sweep.md "Ultimate"; research/ultimate/fx_sweep.md is its report).

    tools/ult/fxsweep.py gen    [FIGHTER ...]            the scenarios: one per fighter, one window per move
    tools/ult/fxsweep.py run    [FIGHTER ...] [--game-only | --ours-only] [--force]
    tools/ult/fxsweep.py diff   [FIGHTER ...]            level 1: per-move request diff + our presentation checks
    tools/ult/fxsweep.py census                          level 2: the effect sets' renderer features, supported or not
    tools/ult/fxsweep.py report [--md research/ultimate/fx_sweep.md]
    tools/ult/fxsweep.py moves  FIGHTER [--move M]       one fighter's (or move's) rows, readable

Everything is written under OUT ($SM_CACHE_DIR/fxsweep/ultimate, or --out): the game's logs and traces are game data and never
enter the repo. Every step is resumable: a fighter whose output exists is skipped (`--force` redoes it).

The scenario. One input script per fighter (OUT/scen/<fighter>.txt; Final Destination, items off, Mario as a neutral dummy on
port 1) with one WINDOW per move: at the window's first tick both fighters are put back on their marks (`place`, standing,
facing each other, 14 units apart; 8 for the grab and throws) and both percents set to 0 (`percent`), then the move's inputs
follow 12 ticks later. A window is 150 ticks for a ground or air normal, 300 for a special, 180 for a grab / throw and 210 for
a taunt, so one game boot (about 15 s) records a whole move list (about 6000 ticks, 25 s in the probe's trace mode) where one
boot per move would take 30 times as long. OUT/scen/<fighter>.json lists the windows (move, first tick, input tick, end).
Moves: jab (three presses), the three tilts, dash attack, the three smashes, the five aerials, the four specials on the
ground and in the air, grab + pummel, the four throws, the three taunts.

run. The game: probes/switch/run_probe.py --headless --fxlog --soundlog (an isolated slot, the null renderer: no window,
nothing audible), one Eden at a time from this tool -> OUT/game/<fighter>.jsonl and .jsonl.log (`fxl` / `snd` lines).
Ours: build/ultimatesim (ULT_LUA unset, as the app) --fx-out --fx-live --sfx-out on the game's trace -> OUT/ours/<fighter>.fx.jsonl,
.se.jsonl. Both sides receive the same inputs and the same place / percent resets, so a move that drifts apart in one
window starts equal in the next.

diff (level 1). Per window and per side: every effect start (the game's req* calls; our adapter's `start` rows), keyed by
(port, hash): matched (same hash on the same port within +-3 ticks of the usual one-tick shift), wrong (matched but the
joint, offset, rotation or size differ beyond tolerances), missing (game only), ours-only. The ends: the game's kill_kind /
detach_kind / end_kind by hash against ours (kill_kind / detach rows). Our presentation checks per started effect: resolved
(its set is in a package: the row's name is not empty), drew (the draw list had triangles or a model op tagged with its set
and owner in its life; `--fx-live`), its lifetime (first / last tick alive), follow (the instance table's flag against the
request kind: req_follow / req_on_joint), stuck (alive past the window's end) and the endless-sound check (a loop sound
started in the window that the game stopped and ours did not). OUT/diff/<fighter>.json.

census (level 2). For every effect set any move requested: `ulteffecttool PKG raw` record words of each emitter, reduced to
the features the renderer needs (emitter type, blend, texture count / animation, stripe / trail, model / mesh emitter, child
emitters, fields, distortion / refraction, soft particles ...), each marked supported / partial / unsupported by our
renderer (the table FEATURES below, read off engine/games/ultimate/ult_vfx*.c). OUT/census.json.

report. Groups every failing move by cause (missing request kinds, unresolved sets, sets that never draw, stuck effects,
endless sounds, wrong transforms, unsupported features) ranked by the number of moves, plus per-fighter counts.
"""
import argparse
import collections
import gzip
import json
import os
import subprocess
import sys
import time
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CACHE = os.path.expandvars("$SM_CACHE_DIR")
DEF_OUT = os.path.join(CACHE, "fxsweep", "ultimate")

# The roster (the probe's fighter names). Giga Bowser (koopag) and the Miis are not playable from the probe's demo route.
ROSTER = ("mario donkey link samus samusd yoshi kirby fox pikachu luigi ness captain purin peach daisy koopa popo sheik zelda mariod pichu "
          "falco marth lucina younglink ganon mewtwo roy chrom gamewatch metaknight pit pitb szerosuit wario snake ike pzenigame pfushigisou "
          "plizardon diddy lucas sonic dedede pikmin lucario robot toonlink wolf murabito rockman wiifit rosetta littlemac gekkouga palutena "
          "pacman reflet shulk koopajr duckhunt ryu ken cloud kamui bayonetta inkling ridley simon richter krool shizue gaogaen packun jack "
          "brave buddy dolly master tantan pickel edge eflame elight demon trail").split()
BODIES = {"popo", "eflame", "elight", "rosetta", "pzenigame", "pfushigisou", "plizardon"}
DUMMY = "mario"
LEAD = 300          # the first window's first tick (the match's GO is about 221 on Final Destination)
INPUT_AT = 12       # the move's inputs from the window's start
GAP = 7.0           # each fighter's distance from the centre (14 apart)
GRAB_GAP = 4.0

# move -> (window length, [(offset from the input tick, buttons, sx, sy)]); port 0 stands right of the dummy facing left, so
# "forward" is stick x -1
NORMAL, SPECIAL, GRAB, TAUNT = 150, 300, 180, 210
MOVES = [
    ("jab", NORMAL, [(0, "A", 0, 0), (2, "-", 0, 0), (8, "A", 0, 0), (10, "-", 0, 0), (16, "A", 0, 0), (18, "-", 0, 0)]),
    ("ftilt", NORMAL, [(-4, "-", -0.5, 0), (0, "A", -0.5, 0), (2, "-", 0, 0)]),
    ("utilt", NORMAL, [(-4, "-", 0, 0.5), (0, "A", 0, 0.5), (2, "-", 0, 0)]),
    ("dtilt", NORMAL, [(-4, "-", 0, -0.5), (0, "A", 0, -0.5), (2, "-", 0, 0)]),
    ("dash", NORMAL, [(0, "-", -1, 0), (8, "A", -1, 0), (10, "-", 0, 0)]),
    ("fsmash", NORMAL, [(0, "A", -1, 0), (2, "-", 0, 0)]),
    ("usmash", NORMAL, [(0, "A", 0, 1), (2, "-", 0, 0)]),
    ("dsmash", NORMAL, [(0, "A", 0, -1), (2, "-", 0, 0)]),
    ("nair", NORMAL, [(0, "X", 0, 0), (2, "-", 0, 0), (6, "A", 0, 0), (8, "-", 0, 0)]),
    ("fair", NORMAL, [(0, "X", 0, 0), (2, "-", 0, 0), (6, "A", -1, 0), (8, "-", 0, 0)]),
    ("bair", NORMAL, [(0, "X", 0, 0), (2, "-", 0, 0), (6, "A", 1, 0), (8, "-", 0, 0)]),
    ("uair", NORMAL, [(0, "X", 0, 0), (2, "-", 0, 0), (6, "A", 0, 1), (8, "-", 0, 0)]),
    ("dair", NORMAL, [(0, "X", 0, 0), (2, "-", 0, 0), (6, "A", 0, -1), (8, "-", 0, 0)]),
    ("nb", SPECIAL, [(0, "B", 0, 0), (2, "-", 0, 0)]),
    ("sb", SPECIAL, [(0, "B", -1, 0), (2, "-", 0, 0)]),
    ("ub", SPECIAL, [(0, "B", 0, 1), (2, "-", 0, 0)]),
    ("db", SPECIAL, [(0, "B", 0, -1), (2, "-", 0, 0)]),
    ("nb_air", SPECIAL, [(0, "X", 0, 0), (2, "-", 0, 0), (8, "B", 0, 0), (10, "-", 0, 0)]),
    ("sb_air", SPECIAL, [(0, "X", 0, 0), (2, "-", 0, 0), (8, "B", -1, 0), (10, "-", 0, 0)]),
    ("ub_air", SPECIAL, [(0, "X", 0, 0), (2, "-", 0, 0), (8, "B", 0, 1), (10, "-", 0, 0)]),
    ("db_air", SPECIAL, [(0, "X", 0, 0), (2, "-", 0, 0), (8, "B", 0, -1), (10, "-", 0, 0)]),
    ("pummel", GRAB, [(0, "Z", 0, 0), (2, "-", 0, 0), (24, "A", 0, 0), (26, "-", 0, 0)]),
    ("fthrow", GRAB, [(0, "Z", 0, 0), (2, "-", 0, 0), (24, "-", -1, 0), (30, "-", 0, 0)]),
    ("bthrow", GRAB, [(0, "Z", 0, 0), (2, "-", 0, 0), (24, "-", 1, 0), (30, "-", 0, 0)]),
    ("uthrow", GRAB, [(0, "Z", 0, 0), (2, "-", 0, 0), (24, "-", 0, 1), (30, "-", 0, 0)]),
    ("dthrow", GRAB, [(0, "Z", 0, 0), (2, "-", 0, 0), (24, "-", 0, -1), (30, "-", 0, 0)]),
    ("taunt_u", TAUNT, [(0, "u", 0, 0), (2, "-", 0, 0)]),
    ("taunt_s", TAUNT, [(0, "l", 0, 0), (2, "-", 0, 0)]),
    ("taunt_d", TAUNT, [(0, "d", 0, 0), (2, "-", 0, 0)]),
]
MOVE_GROUP = {m: ("special" if w == SPECIAL else "grab" if w == GRAB else "taunt" if w == TAUNT else
                  "aerial" if m.endswith("air") else "ground") for m, w, _ in MOVES}


def windows():
    out, t = [], LEAD
    for name, length, _ in MOVES:
        out.append({"move": name, "start": t, "input": t + INPUT_AT, "end": t + length})
        t += length
    return out, t + 30


def gen_one(fighter, out):
    wins, total = windows()
    lines = ["# fxsweep (tools/ult/fxsweep.py gen): %s, every move in its own window, both fighters re-placed and set to 0%% before each." % fighter,
             "#   probes/switch/run_probe.py --headless --fxlog --soundlog THIS out.jsonl --ticks %d" % total,
             "fighters %s %s" % (fighter, DUMMY), "stage end", "items off", "dummy 1"]
    if fighter in BODIES:
        lines.append("#! bodies")
    ev = []
    for (name, _, inputs), w in zip(MOVES, wins):
        gap = GRAB_GAP if MOVE_GROUP[name] == "grab" else GAP
        lines.append("place %d 0 %g 0 -1" % (w["start"], gap))
        lines.append("place %d 1 %g 0 1" % (w["start"], -gap))
        lines.append("percent 0 0 %d" % w["start"])
        lines.append("percent 1 0 %d" % w["start"])
        for off, b, sx, sy in inputs:
            ev.append((w["input"] + off, b, sx, sy))
    lines.append("")
    for t, b, sx, sy in sorted(ev, key=lambda e: e[0]):
        lines.append("%d 0 %s %g %g" % (t, b, sx, sy))
    os.makedirs(os.path.join(out, "scen"), exist_ok=True)
    with open(os.path.join(out, "scen", fighter + ".txt"), "w") as f:
        f.write("\n".join(lines) + "\n")
    with open(os.path.join(out, "scen", fighter + ".json"), "w") as f:
        json.dump({"fighter": fighter, "ticks": total, "windows": wins}, f)


def fighters_arg(a):
    return a.fighters or ROSTER


# ------------------------------------------------------------------------------------------------------------------------------- run
def run_game(fighter, out, force):
    scen = os.path.join(out, "scen", fighter + ".txt")
    dst = os.path.join(out, "game", fighter + ".jsonl")
    if not force and os.path.exists(dst + ".log") and os.path.exists(dst + ".done"):
        return "skip"
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_AUDIODRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", QT_QPA_PLATFORM="offscreen")
    t0 = time.time()
    ticks = json.load(open(os.path.join(out, "scen", fighter + ".json")))["ticks"]
    r = subprocess.run([sys.executable, os.path.join(ROOT, "probes", "switch", "run_probe.py"), "--headless", "--fxlog", "--soundlog", "--ticks", str(ticks), scen, dst],
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=env, cwd=ROOT)
    dt = time.time() - t0
    with open(dst + ".out", "w") as f:
        f.write(r.stdout)
    ok = r.returncode == 0 and os.path.exists(dst + ".log") and any(l.startswith("fxl ") for l in open(dst + ".log", errors="replace"))
    if ok:
        with open(dst + ".done", "w") as f:
            f.write("%.1f\n" % dt)
    return "ok %.0fs" % dt if ok else "FAILED rc=%d (%s.out)" % (r.returncode, dst)


def states_of(trace, pos=None):
    """The fighters' status per tick as runs [first tick, status name] per port (the window's desync check); with `pos` (a dict) also each
    port's place per tick, {port: [[tick, x, y], ...]} at 0.01 (a hit row's victim apart from the game's: fxsweep diff's "apart")."""
    out = {}
    with (gzip.open if trace.endswith(".gz") else open)(trace, "rt") as f:
        for line in f:
            if '"fighters"' not in line:
                continue
            r = json.loads(line)
            for fi in r.get("fighters", []):
                st = fi.get("state")   # (the number: our trace names fewer statuses than the probe)
                runs = out.setdefault(str(fi.get("port")), [])
                if not runs or runs[-1][1] != st:
                    runs.append([r["tick"], st])
                if pos is not None and fi.get("pos"):
                    pos.setdefault(str(fi.get("port")), []).append([r["tick"], round(fi["pos"][0], 2), round(fi["pos"][1], 2)])
    return out


def run_ours(fighter, out, force, sim):
    scen = os.path.join(out, "scen", fighter + ".txt")
    trace = os.path.join(out, "game", fighter + ".jsonl")
    fxp = os.path.join(out, "ours", fighter + ".fx.jsonl")
    sep = os.path.join(out, "ours", fighter + ".se.jsonl")
    stp = os.path.join(out, "states", fighter + ".json")
    if not os.path.exists(trace + ".done"):
        return "no game run"
    if not force and os.path.exists(fxp + ".done") and os.path.exists(stp):
        return "skip"
    os.makedirs(os.path.dirname(fxp), exist_ok=True)
    os.makedirs(os.path.dirname(stp), exist_ok=True)
    tmp = None
    if not os.path.exists(trace) and os.path.exists(trace + ".gz"):   # (kept compressed after the first pass; a re-run unpacks it)
        tmp = trace + ".tmp"
        with gzip.open(trace + ".gz", "rb") as fi, open(tmp, "wb") as fo:
            fo.write(fi.read())
    env = {k: v for k, v in os.environ.items() if not k.startswith("ULT_LUA")}   # (the app's default: the interpreter on, ult_lua.c env_selected)
    env.update(SDL_AUDIO_DRIVER="dummy")
    exe = os.path.expanduser("~/emulator_codebases/dumps/ultimate_13.0.2/exefs/main")   # (the curl field's table: probes/switch/NOTES.md's dump)
    if "SM_ULT_EXEFS" not in env and os.path.exists(exe):
        env["SM_ULT_EXEFS"] = exe
    ours_trace = os.path.join(out, "ours", fighter + ".trace.jsonl")
    t0 = time.time()
    r = subprocess.run([sim, "--inputs", scen, "--trace", tmp or trace, "--fx-out", fxp, "--fx-live", "--sfx-out", sep, "--out", ours_trace],
                       stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True, env=env)
    dt = time.time() - t0
    if r.returncode != 0:
        with open(fxp + ".err", "w") as f:
            f.write(r.stderr)
        if tmp:
            os.remove(tmp)
        return "FAILED rc=%d (%s.err)" % (r.returncode, fxp)
    gpos, opos = {}, {}
    with open(stp, "w") as f:
        json.dump({"game": states_of(tmp or trace, gpos), "ours": states_of(ours_trace, opos), "pos": {"game": gpos, "ours": opos}}, f)
    os.remove(ours_trace)
    if tmp:
        os.remove(tmp)
    else:   # (the game's trace is about 45 MB a fighter: kept compressed)
        with open(trace, "rb") as fi, gzip.open(trace + ".gz", "wb", compresslevel=3) as fo:
            fo.write(fi.read())
        os.remove(trace)
    with open(fxp + ".done", "w") as f:
        f.write("%.1f\n" % dt)
    return "ok %.0fs" % dt


def disk_free_gb(path):
    st = os.statvfs(path)
    return st.f_bavail * st.f_frsize / 1e9


def cmd_run(a):
    for f in fighters_arg(a):
        if not os.path.exists(os.path.join(a.out, "scen", f + ".txt")):
            gen_one(f, a.out)
        if disk_free_gb(a.out) < 20:
            print("fxsweep: less than 20 GB free on %s, stopping" % a.out)
            return 1
        g = run_game(f, a.out, a.force) if not a.ours_only else "-"
        o = run_ours(f, a.out, a.force, a.sim) if not a.game_only else "-"
        print("%-12s game %-28s ours %s" % (f, g, o), flush=True)
    return 0


# ------------------------------------------------------------------------------------------------------------------------------ diff
START_OPS = {"req", "req_on_joint", "req_follow", "req_attach_ground", "req_time", "req_time_follow", "req_emit", "req_continual"}
GAME_END_OPS = {"kill_kind", "detach_kind", "end_kind"}
OUR_END_OPS = {"kill_kind", "detach"}
NULL_HASH = 0x0425cbfc4f   # `null`: the game's no-effect placeholder
TICK_TOL = 3               # a start matches within +-3 ticks (after the one-record shift: ours t - 1 = the game's t)
POS_TOL, ROT_TOL, SIZE_TOL = 1.0, 10.0, 0.10
SWEAT_HASH = 0x0d7e9e369e  # SYS_HIT_SWEAT: a roll of the game's effect RNG per hit (claim ult.vfx.hit-sweat), matched against our "chance" rows
STUCK_LIFE = 120           # an instance alive past its window's end and at least this many ticks is stuck (a short one started near the end is not)


def h40(name):
    return (zlib.crc32(name.lower().encode()) | (len(name) << 32)) & 0xFFFFFFFFFF


def eff_names(out, pkgs):
    """hash -> handle name for the packages (ulteffecttool list, cached in OUT/names)."""
    names = {}
    d = os.path.join(out, "names")
    os.makedirs(d, exist_ok=True)
    for p in pkgs:
        fp = os.path.join(d, p + ".txt")
        if not os.path.exists(fp):
            r = subprocess.run([os.path.join(ROOT, "build", "ulteffecttool"), p, "list"], capture_output=True, text=True)
            with open(fp, "w") as f:
                for line in r.stdout.splitlines():
                    w = line.split()
                    if len(w) >= 3 and w[2].startswith("0x"):
                        f.write("%s %s %s\n" % (w[2], w[1], w[-1]))
        for line in open(fp):
            h, n, _ = line.split()
            names[int(h, 16) & 0xFFFFFFFFFF] = n
    return names


def load_game(log):
    starts, ends, plays, stops = [], [], [], []
    for line in open(log, errors="replace"):
        if line.startswith("fxl {"):
            try:
                r = json.loads(line[4:])
            except ValueError:
                continue
            op = r.get("op")
            h = int(r.get("hash", "0x0"), 16) & 0xFFFFFFFFFF
            if op in START_OPS and h and h != NULL_HASH:
                starts.append(dict(t=r["t"], port=r.get("port", -1), hash=h, op=op, joint=int(r.get("joint", "0x0"), 16),
                                   pos=r.get("pos"), rot=r.get("rot"), size=r.get("size")))
            elif op in GAME_END_OPS and h:
                ends.append(dict(t=r["t"], port=r.get("port", -1), hash=h, op=op))
        elif line.startswith("snd {"):
            try:
                r = json.loads(line[4:])
            except ValueError:
                continue
            if r.get("op") == "stop_se" and r.get("a"):
                stops.append(dict(t=r["t"], port=r.get("port", -1), label=int(r["a"][0], 16) & 0xFFFFFFFFFF))
    return starts, ends, stops


def load_ours(fxp):
    starts, ends, inst, drawn = [], [], {}, collections.defaultdict(set)
    live_prev, live_age = {}, {}
    for line in open(fxp):
        if not line.startswith("{"):
            continue
        r = json.loads(line)
        op = r.get("op")
        if op == "live":
            # (one instance across ticks: same set and owner, seen the tick before, its age the same or up to two more: an effect's clock stands
            # in its owner's hitlag, so birth = t - age moves while it stands and cannot key it)
            used = set()
            for name, ent, age, end, follow in r["i"]:
                lp = live_prev[(name, ent)] = [k for k in live_prev.get((name, ent), []) if inst[k][1] >= r["t"] - 1]
                cand = [k for k in lp if k not in used and inst[k][1] == r["t"] - 1 and 0 <= age - live_age[k] <= 2]
                cand.sort(key=lambda k: live_age[k] - age)   # (an advancing clock first)
                if cand:
                    k = cand[0]
                    v = inst[k]
                    v[1] = r["t"]
                    v[2] |= follow
                else:
                    k, n2 = (name, ent, r["t"] - age), 0
                    while k in inst:
                        n2 += 1
                        k = (name, ent, r["t"] - age, n2)   # (a second instance born on the same tick)
                    inst[k] = [r["t"], r["t"], follow, end]
                    live_prev.setdefault((name, ent), []).append(k)
                live_age[k] = age
                used.add(k)
        elif op == "drawn":
            for st, em, ent, tris, models in r["d"]:
                if tris or models:
                    drawn[(st.upper(), ent)].add(r["t"])
        elif op in ("start", "chance"):
            h = int(r.get("hash", "0x0"), 16) & 0xFFFFFFFFFF
            if h:
                starts.append(dict(chance=op == "chance", t=r["t"] - 1, ent=r.get("ent", -1), hash=h, name=r.get("name", ""), src=r.get("src", ""),
                                   joint=int(r.get("joint", "0x0"), 16) & 0xFFFFFFFFFF, pos=r.get("pos"), rot=r.get("rot"), size=r.get("size"), ofs=r.get("ofs"), rk=r.get("rk"), roll=r.get("roll"), rr=r.get("rr")))
        elif op in OUR_END_OPS:
            h = int(r.get("hash", "0x0"), 16) & 0xFFFFFFFFFF
            if h:
                ends.append(dict(t=r["t"] - 1, ent=r.get("ent", -1), hash=h, op=op))
    by_name = collections.defaultdict(list)
    for k, v in inst.items():
        by_name[k[0].upper()].append((k[1], k[2], v))
    return starts, ends, by_name, drawn


def find_inst(inst, o):
    """Our instance (first tick, last tick, follow, end) started by start row o: same set (the live table names it by its handle, a hit's row
    in lower case), owner (the table's is -1 for most) and birth the tick after the row's."""
    return [v for ent, birth, v in inst.get(o["name"].upper(), []) if ent in (o["ent"], -1) and abs(birth - (o["t"] + 1)) <= 1]


def load_our_sounds(sep):
    plays, stops = [], []
    for line in open(sep):
        if not line.startswith("{"):
            continue
        r = json.loads(line)
        lab = int(r.get("label", "0x0"), 16) & 0xFFFFFFFFFF
        if r.get("type") == "play" and lab:
            plays.append(dict(t=r["tick"] - 1, port=r.get("port"), label=lab, name=r.get("name", "")))
        elif r.get("type") == "stop" and lab:
            stops.append(dict(t=r["tick"] - 1, port=r.get("port"), label=lab))
    return plays, stops


def port_class(p, nf):
    return p if 0 <= p < nf else -1


def ang_diff(a, b):
    d = abs((a - b + 180.0) % 360.0 - 180.0)
    return d


def rot_close(g, o, radians, roll=False, rr=None):
    """Within ROT_TOL per axis (or as the other Euler angles of the same turn). roll: our row's z is the hit set's roll (claim ult.vfx.hit-rotz-roll), a draw
    of the hit whose game counterpart is its effect RNG: x and y are compared, z only by its range [0, 2 pi) (360 degrees), as the place's random offset.
    rr: the request's random ranges (a placed EFFECT's, an EFFECT_FOLLOW_RND's: claims ult.vfx.effect-frame-flag, ult.vfx.follow-rnd-range): each angle within
    half its range of ours, which logs the request's own numbers."""
    if g is None or o is None:
        return True
    gd = [x * 57.29578 for x in g] if radians else list(g)
    if rr and any(rr[3:]):
        return all(ang_diff(x, y) <= ROT_TOL + 0.5 * r for x, y, r in zip(gd, o, rr[3:]))
    if roll:
        return all(ang_diff(x, y) <= ROT_TOL for x, y in zip(gd[:2], o[:2])) and -1e-3 <= gd[2] < 360.001 and -1e-3 <= o[2] < 360.001
    if all(ang_diff(x, y) <= ROT_TOL for x, y in zip(gd, o)):
        return True
    alt = [gd[0] + 180.0, 180.0 - gd[1], gd[2] + 180.0]   # (the same turn as other Euler angles)
    return all(ang_diff(x, y) <= ROT_TOL for x, y in zip(alt, o))


def rand_box(name):
    """A hit set's random place offset range per axis (claim ult.vfx.hit-rand-ofs: battle_object.prc's (rush_)hit_effect_rand_ofs, by the hit's attribute;
    here by the set it picks): none for the cut and sting sets, 7 7 0 for the rush set, 2 2 0 for the others."""
    n = name.upper()
    if n.startswith("SYS_HIT_CUT") or n.startswith("SYS_HIT_STING"):
        return (0.0, 0.0, 0.0)
    return (7.0, 7.0, 0.0) if n.startswith("SYS_HIT_RUSH") else (2.0, 2.0, 0.0)


def pos_close(g, o):
    """The place within POS_TOL; for our hit set rows that log their random offset ("ofs"), the game's place against our CONTACT (pos - ofs) inside the random
    offset's box: the game's draw comes from an RNG the sim does not keep, so the two draws are compared only by their range (claim ult.vfx.hit-rand-ofs)."""
    if o.get("ofs") is not None and o.get("src") == "hit":
        box = rand_box(o.get("name", ""))
        if o.get("rk") is not None:   # (SYS_HIT_SWEAT: the spark's offset, whose box the hit's attribute picks)
            box = ((0.0, 0.0, 0.0), (2.0, 2.0, 0.0), (7.0, 7.0, 0.0))[o["rk"]]
        c = [p - d for p, d in zip(o["pos"], o["ofs"])]
        return all(abs(x - y) <= b + POS_TOL for x, y, b in zip(g["pos"], c, box))
    if o.get("rr"):   # (a request's random offset ranges: the game's place within half of each of ours)
        return all(abs(x - y) <= POS_TOL + 0.5 * r for x, y, r in zip(g["pos"], o["pos"], o["rr"][:3]))
    return max(abs(x - y) for x, y in zip(g["pos"], o["pos"])) <= POS_TOL


def compare_start(g, o):
    why = []
    dt = o["t"] - g["t"]
    if abs(dt) >= 2:
        why.append("tick%+d" % dt)
    if g["op"] != "req" and g["joint"] and o["joint"] and (g["joint"] & 0xFFFFFFFFFF) != o["joint"]:
        why.append("joint")
    if g.get("pos") and o.get("pos") and not pos_close(g, o):
        why.append("pos")
    if not rot_close(g.get("rot"), o.get("rot"), g["op"] == "req", bool(o.get("roll")), o.get("rr")):
        why.append("rot")
    if g.get("size") and o.get("size") and abs(o["size"] - g["size"]) > SIZE_TOL * max(abs(g["size"]), 1e-3):
        why.append("size")
    return why


def state_at(runs, t):
    lo, hi, st = 0, len(runs) - 1, None
    while lo <= hi:
        m = (lo + hi) // 2
        if runs[m][0] <= t:
            st = runs[m][1]
            lo = m + 1
        else:
            hi = m - 1
    return st


APART = 1.0   # a hit set's victim this far from the game's (units) on the hit's record: the row's place gap is the victim's, not the contact's


def victim_apart(sts, port, t):
    """The distance between the game's and our place of fighter `port` on record t (None: no places in this states file)."""
    pp = sts.get("pos")
    if not pp or str(port) not in pp.get("game", {}) or str(port) not in pp.get("ours", {}):
        return None
    def at(rows):
        lo, hi = 0, len(rows) - 1
        while lo <= hi:
            m = (lo + hi) // 2
            if rows[m][0] < t:
                lo = m + 1
            elif rows[m][0] > t:
                hi = m - 1
            else:
                return rows[m]
        return None
    a, b = at(pp["game"][str(port)]), at(pp["ours"][str(port)])
    if not a or not b:
        return None
    return ((a[1] - b[1]) ** 2 + (a[2] - b[2]) ** 2) ** 0.5


def diff_one(fighter, out):
    meta = json.load(open(os.path.join(out, "scen", fighter + ".json")))
    log = os.path.join(out, "game", fighter + ".jsonl.log")
    fxp = os.path.join(out, "ours", fighter + ".fx.jsonl")
    sep = os.path.join(out, "ours", fighter + ".se.jsonl")
    sts = json.load(open(os.path.join(out, "states", fighter + ".json")))
    nf = 3 if fighter == "popo" else 2   # (Nana is an entity of her own)
    gstarts, gends, gstops = load_game(log)
    ostarts, oends, inst, drawn = load_ours(fxp)
    oplays, ostops = load_our_sounds(sep)
    sys.path.insert(0, os.path.join(ROOT, "tools", "ult"))
    import ultfxinv   # (its game_rows undoes the sound log's nested-wrapper convention)
    gse, ose = [], []
    for port in (0, 1):
        g = ultfxinv.game_rows(log, port)[1]
        o = ultfxinv.our_rows(fxp, sep, port, nf)[1]
        gse += [(t, h, port) for t, h in g if h >> 32]   # (play_hit_se's first word is a level, not a label)
        ose += [(t, h, port) for t, h in o if h >> 32]
    names = eff_names(out, ["common", fighter])
    snames = dict(ultfxinv.labels())
    for line in open(sep):   # (our play and hit rows name their labels)
        if '"name":"' in line and '"label"' in line:
            r = json.loads(line)
            if r.get("name"):
                snames[int(r["label"], 16) & 0xFFFFFFFFFF] = r["name"]
    for s in ostarts:
        if s["name"]:
            names.setdefault(s["hash"], s["name"])
    last_tick = meta["ticks"]
    rows = []
    for w in meta["windows"]:
        a, b = w["start"], w["end"]
        inw = lambda t: a <= t < b
        # the desync check: the fighter's status, tick by tick (records are the same ticks on both sides)
        smatch = 1.0
        for p in ("0", "1"):   # (the fighter and the dummy: a dummy launched elsewhere changes the hit and damage effects)
            gr, orr = sts["game"].get(p, []), sts["ours"].get(p, [])
            same = sum(1 for t in range(w["input"], b) if state_at(gr, t) == state_at(orr, t))
            smatch = min(smatch, same / max(1, b - w["input"]))
        G = [s for s in gstarts if inw(s["t"])]
        O = [s for s in ostarts if inw(s["t"]) and not s["chance"]]
        O_real = O
        # SYS_HIT_SWEAT is a draw of the game's effect RNG per eligible hit (one in bio_disp_prob), which the sim does not keep: the game's sweats are matched
        # against our chances (every hit that could ask one: "chance" rows), and our own sweats are left out of the request diff (their count is the "sweat" tally)
        CH = [s for s in ostarts if inw(s["t"]) and s["chance"]]
        sweat = dict(game=sum(1 for g in G if g["hash"] == SWEAT_HASH), ours=sum(1 for o in O if o["hash"] == SWEAT_HASH), chances=len(CH))
        O = [o for o in O if o["hash"] != SWEAT_HASH] + CH
        used = [False] * len(O)
        matched, wrong, missing = [], [], []
        for g in sorted(G, key=lambda s: s["t"]):
            best, bk = None, None
            for i, o in enumerate(O):
                if used[i] or o["hash"] != g["hash"] or abs(o["t"] - g["t"]) > TICK_TOL:
                    continue
                key = (port_class(o["ent"], nf) != port_class(g["port"], nf), abs(o["t"] - g["t"]))
                if bk is None or key < bk:
                    best, bk = i, key
            nm = names.get(g["hash"], "0x%010x" % g["hash"])
            if best is None:
                missing.append(dict(name=nm, port=g["port"], t=g["t"], op=g["op"]))
                continue
            used[best] = True
            o = O[best]
            why = compare_start(g, o)
            if bk[0] and 0 <= o["ent"] < nf and 0 <= g["port"] < nf:   # (a weapon's request: the game logs its owner's port, ours its entity: no fault)
                why.append("port")
            # follow: the game's request kind against our instance's follow flag
            iv = find_inst(inst, o)
            if iv and g["op"] in ("req_follow", "req_time_follow") and not iv[0][2]:
                why.append("no-follow")
            elif iv and g["op"] in ("req", "req_on_joint") and iv[0][2] and g["op"] == "req":
                why.append("follows")
            if "pos" in why and o["src"] == "hit":   # (the victim's own place on both sides at the hit: a sim / setup gap, not the contact rule)
                ap = victim_apart(sts, g["port"], g["t"])
                if ap is not None and ap > APART:
                    why.append("apart")
            row = dict(name=nm, port=g["port"], t=g["t"], op=g["op"], why=why, src=o["src"])
            if why:   # (both sides' numbers, for reading a group's pattern)
                row.update(g_pos=g.get("pos"), o_pos=o.get("pos"), g_rot=g.get("rot"), o_rot=o.get("rot"), g_size=g.get("size"), o_size=o.get("size"))
            (wrong if why else matched).append(row)
        ours_only = [dict(name=o["name"] or "0x%010x" % o["hash"], port=o["ent"], t=o["t"], src=o["src"]) for i, o in enumerate(O) if not used[i] and not o["chance"]]
        sweat["chances_unused"] = sum(1 for i, o in enumerate(O) if not used[i] and o["chance"])
        # the ends the game asks by kind, against ours
        GE = [e for e in gends if inw(e["t"])]
        OE = [e for e in oends if inw(e["t"])]
        ue = [False] * len(OE)
        end_missing = []
        for e in GE:
            k = next((i for i, o in enumerate(OE) if not ue[i] and o["hash"] == e["hash"] and abs(o["t"] - e["t"]) <= TICK_TOL), -1)
            if k >= 0:
                ue[k] = True
            elif any(s["hash"] == e["hash"] for s in O) or any(s["hash"] == e["hash"] for s in G):
                end_missing.append(dict(name=names.get(e["hash"], "0x%010x" % e["hash"]), port=e["port"], t=e["t"], op=e["op"]))
        # our presentation, per effect we start in the window
        pres = collections.defaultdict(list)
        for o in O_real:   # (our own starts, the sweats included; not the chances)
            nm = o["name"] or "0x%010x" % o["hash"]
            if not o["name"]:
                pres["unresolved"].append(dict(name=nm, port=o["ent"], t=o["t"], src=o["src"]))
                continue
            iv = find_inst(inst, o)
            if not iv:
                pres["never_live"].append(dict(name=nm, port=o["ent"], t=o["t"], src=o["src"]))
                continue
            first, last, follow, end = iv[0]
            d = set().union(*[v for (st, e), v in drawn.items() if st == o["name"].upper() and e in (o["ent"], -1)])
            if not any(t in d for t in range(first, last + 1)):
                pres["no_draw"].append(dict(name=nm, port=o["ent"], t=o["t"], src=o["src"], life=last - first + 1))
            if last >= b + 1 and last - first + 1 >= STUCK_LIFE:
                pres["stuck"].append(dict(name=nm, port=o["ent"], t=o["t"], src=o["src"], life=last - first + 1,
                                          endless=last >= last_tick - 2))
        # sounds: plays matched within +-3, the game's stop_se of a label we play and never stop
        GS = [s for s in gse if inw(s[0])]
        OS = [s for s in ose if inw(s[0])]
        us = [False] * len(OS)
        se_missing, se_matched = [], 0
        for t, h, p in GS:
            k = next((i for i, (u, g2, q) in enumerate(OS) if not us[i] and g2 == h and abs(u - t) <= TICK_TOL), -1)
            if k >= 0:
                us[k] = True
                se_matched += 1
            else:
                se_missing.append(dict(label="0x%010x" % h, name=snames.get(h, ""), port=p, t=t))
        se_only = [dict(label="0x%010x" % h, name=snames.get(h, ""), port=p, t=t) for i, (t, h, p) in enumerate(OS) if not us[i]]
        endless = []
        for s in gstops:
            if not inw(s["t"]):
                continue
            played = any(p["label"] == s["label"] and p["t"] <= s["t"] and p["t"] >= a - 300 for p in oplays)
            stopped = any(q["label"] == s["label"] and abs(q["t"] - s["t"]) <= 30 for q in ostops)
            if played and not stopped:
                nm = next((p["name"] for p in oplays if p["label"] == s["label"]), "")
                endless.append(dict(label="0x%010x" % s["label"], name=nm, port=s["port"], t=s["t"]))
        rows.append(dict(move=w["move"], group=MOVE_GROUP[w["move"]], state_match=round(smatch, 3), game_starts=len(G), ours_starts=len(O),
                         matched=matched, wrong=wrong, missing=missing, ours_only=ours_only, end_missing=end_missing, pres=dict(pres), sweat=sweat,
                         se=dict(game=len(GS), matched=se_matched, missing=se_missing, ours_only=se_only, endless=endless)))
    os.makedirs(os.path.join(out, "diff"), exist_ok=True)
    with open(os.path.join(out, "diff", fighter + ".json"), "w") as f:
        json.dump({"fighter": fighter, "windows": rows}, f, indent=0)
    return rows


def cmd_diff(a):
    for f in fighters_arg(a):
        if not os.path.exists(os.path.join(a.out, "ours", f + ".fx.jsonl.done")):
            continue
        rows = diff_one(f, a.out)
        t = collections.Counter()
        for r in rows:
            t["game"] += r["game_starts"]
            t["matched"] += len(r["matched"])
            t["wrong"] += len(r["wrong"])
            t["missing"] += len(r["missing"])
            t["ours_only"] += len(r["ours_only"])
            t["desync"] += r["state_match"] < 0.85
        print("%-12s requests %4d: matched %4d wrong %4d missing %4d ours-only %4d; %2d of %d windows desynced" %
              (f, t["game"], t["matched"], t["wrong"], t["missing"], t["ours_only"], t["desync"], len(rows)))
    return 0


def cmd_moves(a):
    for f in fighters_arg(a):
        d = json.load(open(os.path.join(a.out, "diff", f + ".json")))
        for r in d["windows"]:
            if a.move and r["move"] != a.move:
                continue
            print("== %s %s  (status match %.2f, game %d / ours %d starts)" % (f, r["move"], r["state_match"], r["game_starts"], r["ours_starts"]))
            for k in ("wrong", "missing", "ours_only", "end_missing"):
                for x in r[k]:
                    print("  %-11s %-34s p%-2d t%-5d %s" % (k, x["name"], x["port"], x["t"], " ".join(x.get("why", [])) or x.get("src", x.get("op", ""))))
            for k, v in sorted(r["pres"].items()):
                for x in v:
                    print("  %-11s %-34s p%-2d t%-5d %s" % (k, x["name"], x["port"], x["t"], x.get("src", "")) + (" life %d" % x["life"] if "life" in x else ""))
            for k in ("missing", "ours_only", "endless"):
                for x in r["se"][k]:
                    print("  se_%-8s %-34s p%-2d t%-5d" % (k, x.get("name") or x["label"], x["port"], x["t"]))
    return 0


# ---------------------------------------------------------------------------------------------------------------------------- census
# feature -> (our support, where it is decided). Read off engine/games/ultimate/ult_vfx_ptcl*.inc / ult_eff.c / ult_vfx_rules.h and the
# open lists of docs/porting/ult-effects/FORMAT.md (2026-12-08). "partial": drawn, with a documented gap; "no": not evaluated or not drawn.
FEATURES = {
    "sprite": ("yes", "ult_vfx_ptcl.inc: the record's particle evaluator"),
    "model": ("yes", "ult_vfx_ptcl.inc model emitters (0x8C8 a primitive model); per-instance size of camera-facing flash models open"),
    "blend:normal": ("yes", "0x89E = 0"),
    "blend:add": ("yes", "0x89E = 1"),
    "blend:sub": ("yes", "0x89E = 2, reverse subtract (claim ult.vfx.blend-kinds)"),
    "blend:other": ("no", "0x89E above 2: not decoded"),
    "tex2": ("yes", "second sampler (VFX_PROG_EFT)"),
    "tex3": ("yes", "third sampler (VFX_PROG_EFT)"),
    "dissolve": ("yes", "0x8F9 = 4 (EFT_DISSOLVE)"),
    "refraction": ("partial", "0x910 = 1: the scene behind moved by sampler 0's warp (VFX_FB, claim ult.vfx.refraction-draw); one mask sampler, the masks' own uv only on sprites"),
    "soft-particle": ("yes", "0x994 = 2: the soft depth fade over 0x5F4 (VfxState.soft, claim ult.vfx.soft-particle)"),
    "velocity-stretch": ("yes", "0x5F0 (claim ult.vfx.velocity-stretch)"),
    "follow:1": ("yes", "0x753 = 1 particles keep their birth frame"),
    "follow:2": ("yes", "0x753 = 2 the birth frame's axes about the emitter's place of now (claim ult.vfx.particle-follow-pos)"),
    "size-wave": ("yes", "0x9E7 (claim ult.vfx.scale-wave)"),
    "fade-out": ("yes", "0x755 (claim ult.vfx.fade-out)"),
    "ribbon:EP01": ("partial", "one ribbon through the particles; other samplers and the texture's fit open (ult.vfx.stripe-open)"),
    "ribbon:EP02": ("partial", "per-particle ribbon by layout only"),
    "ribbon:EP03": ("partial", "per-particle ribbon; other samplers open; each point's own emitter axes not read"),
    "ribbon:EP04": ("yes", "not a ribbon: particles in a box"),
    "ribbon-wing": ("yes", "EP word 0: 1 T x y, 2 y, 3 the game's blend toward the camera (claim ult.vfx.stripe-wing)"),
    "children": ("partial", "child emitters on their parent's particles, taking its velocity / rotation / colours / alphas (claim ult.vfx.child-inherit); scale not"),
    "field:FSPN": ("yes", "spin field"), "field:FMAG": ("yes", "magnet field"), "field:FCOV": ("yes", "convergence field"),
    "field:FPAD": ("yes", "position add field"), "field:FRN1": ("yes", "random field"),
    "field:FCLN": ("yes", "curl noise field (claim ult.vfx.curl-noise; needs the executable: SM_ULT_EXEFS / exefs beside data.arc)"),
    "field:FRND": ("yes", "wave field (claim ult.vfx.wave-field; its 3-D kind, 3 emitters, open)"),
    "field:FCOL": ("yes", "collision field: a plane bounce (claim ult.vfx.collision-field, by the format's table)"),
    "anim:EA": ("yes", "emitter animation tracks EAC0 .. EASS (claim ult.vfx.emitter-anim)"),
    "custom-params": ("no", "CSDP: the effect fragment programs' buffer 13 (word 12 the stage-box fade of 8 smoke programs); CADP 0x38: a point light (flares); neither drawn (claim ult.vfx.custom-params)"),
}
EA_KNOWN = {"EAC0", "EAC1", "EAA0", "EAA1", "EAET", "EAER", "EAES", "EATR", "EAPL", "EASL", "EAOV", "EADV", "EASS"}


def rec_byte(words, off):
    return (words[off // 4] >> (8 * (off % 4))) & 0xFF


def rec_f32(words, off):
    import struct
    return struct.unpack("<f", struct.pack("<I", words[off // 4]))[0]


def census_pkg(out, pkg):
    """set name -> {emitter: sorted features} for one package, cached in OUT/census/<pkg>.json."""
    fp = os.path.join(out, "census", pkg + ".json")
    if os.path.exists(fp):
        return json.load(open(fp))
    tool = os.path.join(ROOT, "build", "ulteffecttool")
    feats = collections.defaultdict(lambda: collections.defaultdict(set))
    r = subprocess.run([tool, pkg, "raw"], capture_output=True, text=True)
    for line in r.stdout.splitlines():
        p = line.split()
        if len(p) < 2 + 0xA60 // 4:
            continue
        st, em, w = p[0], p[1], [int(x, 16) for x in p[2:]]
        f = feats[st][em]
        f.add("model" if w[0x8C8 // 4] != 0xFFFFFFFF else "sprite")
        bl = rec_byte(w, 0x89E)
        f.add({0: "blend:normal", 1: "blend:add", 2: "blend:sub"}.get(bl, "blend:other"))
        for k in (1, 2):
            if w[(0x9F0 + 0x20 * k) // 4] != 0xFFFFFFFF:
                f.add("tex%d" % (k + 1))
        if rec_byte(w, 0x8F9) == 4:
            f.add("dissolve")
        if rec_byte(w, 0x910) == 1:
            f.add("refraction")
        if rec_byte(w, 0x994) == 2 and rec_f32(w, 0x5F4) > 1e-6:   # (the soft fade is 0x994 = 2; 0x5F4 alone is not it: claim ult.vfx.soft-particle)
            f.add("soft-particle")
        if abs(rec_f32(w, 0x5F0)) > 1e-6:
            f.add("velocity-stretch")
        fo = rec_byte(w, 0x753)
        if fo in (1, 2):
            f.add("follow:%d" % fo)
        if (rec_byte(w, 0x9E4) or rec_byte(w, 0x9E5)) and rec_byte(w, 0x9E7) & 0x38:   # (the wave on the alpha / the size)
            f.add("size-wave")
        if rec_byte(w, 0x755):
            f.add("fade-out")
    r = subprocess.run([tool, pkg, "attrs"], capture_output=True, text=True)
    for line in r.stdout.splitlines():
        p = line.split()
        if len(p) < 3:
            continue
        st, em, sig = p[0], p[1], p[2]
        f = feats[st][em]
        if sig.startswith("EP0"):
            f.add("ribbon:" + sig)
            if sig in ("EP01", "EP02", "EP03") and len(p) > 4 and int(p[4], 16) not in (0,):
                f.add("ribbon-wing")
        elif sig.startswith("EA"):
            f.add("anim:EA" if sig in EA_KNOWN else "anim:" + sig)
        elif sig.startswith("F"):
            f.add("field:" + sig)
        elif sig in ("CADP", "CSDP"):
            f.add("custom-params")
        else:
            f.add("section:" + sig)
    r = subprocess.run([tool, pkg, "kids"], capture_output=True, text=True)
    for line in r.stdout.splitlines():
        p = line.split()
        if len(p) >= 3 and p[2] == "EMTR":
            feats[p[0]][p[1]].add("children")
    res = {st: {em: sorted(v) for em, v in ems.items()} for st, ems in feats.items()}
    os.makedirs(os.path.dirname(fp), exist_ok=True)
    with open(fp, "w") as f:
        json.dump(res, f)
    return res


def handle_sets(out, pkg):
    """handle name -> set name (OUT/names/<pkg>.txt, from ulteffecttool list)."""
    eff_names(out, [pkg])
    m = {}
    for line in open(os.path.join(out, "names", pkg + ".txt")):
        h, n, st = line.split()
        m[n.upper()] = st
    return m


def support(feat):
    if feat in FEATURES:
        return FEATURES[feat][0]
    return "no" if feat.startswith(("field:", "anim:")) else "unknown"


def cmd_census(a):
    """For every set the game requested in any window: its emitters' features and our support, OUT/census.json; with the per-move list."""
    sets_used = collections.Counter()
    per_move = {}
    for f in sorted(os.listdir(os.path.join(a.out, "diff"))):
        d = json.load(open(os.path.join(a.out, "diff", f)))
        for r in d["windows"]:
            nm = {x["name"].upper() for k in ("matched", "wrong", "missing") for x in r[k]}
            per_move["%s/%s" % (d["fighter"], r["move"])] = sorted(nm)
            for n in nm:
                sets_used[(d["fighter"], n)] += 1
    common_h = handle_sets(a.out, "common")
    common_c = census_pkg(a.out, "common")
    by_handle = {}
    fighters = sorted({f for f, _ in sets_used})
    for fi in fighters:
        try:
            fh, fc = handle_sets(a.out, fi), census_pkg(a.out, fi)
        except (OSError, ValueError):
            fh, fc = {}, {}
        for (f2, n), cnt in sets_used.items():
            if f2 != fi:
                continue
            st, cen = (fh[n], fc) if n in fh else (common_h[n], common_c) if n in common_h else (None, None)
            if st is None:
                by_handle.setdefault(n, {"set": None, "emitters": {}, "features": {}})
                continue
            ems = cen.get(st, {})
            fs = collections.Counter(x for v in ems.values() for x in v)
            by_handle[n] = {"set": st, "emitters": ems, "features": {k: [v, support(k)] for k, v in fs.items()}}
    with open(os.path.join(a.out, "census.json"), "w") as f:
        json.dump({"handles": by_handle, "moves": per_move}, f)
    tot = collections.Counter()
    for n, h in by_handle.items():
        for k, (cnt, sup) in h["features"].items():
            tot[(k, sup)] += 1
    print("fxsweep census: %d effect handles requested; features (handles using it, our support):" % len(by_handle))
    for (k, sup), c in sorted(tot.items(), key=lambda x: -x[1]):
        print("  %-20s %5d  %s" % (k, c, sup))
    return 0


# ---------------------------------------------------------------------------------------------------------------------------- report
DESYNC = 0.85   # a window whose fighter status equals the game's on fewer of its ticks is "desynced": its effect rows are the sim's, not the effects'


def family(name):
    """A coarse family of an effect handle, for grouping: SYS_HIT_*, SYS_DAMAGE_*, smoke / dust, the fighter's own, ..."""
    n = name.upper()
    if n.startswith("0X"):
        return "unnamed"
    if n.startswith("SYS_HIT_"):
        return "SYS_HIT_*"
    if n.startswith("SYS_DAMAGE_"):
        return "SYS_DAMAGE_*"
    if "SMOKE" in n or "DUST" in n:
        return "smoke/dust"
    if n.startswith("SYS_"):
        return n
    return "own:" + n


def issues(fighter, r, common):
    """(cause, detail) pairs of one window (a move)."""
    out = []
    if r["state_match"] < DESYNC:
        return [("desync: the fighter's status differs from the game's (the sim, not the effects)", "")]
    hitset = {x["t"] for x in r["ours_only"] if x["name"].upper().startswith("SYS_HIT_")}
    both = {x["name"].upper() for x in r["missing"]} & {x["name"].upper() for x in r["ours_only"]}
    for x in r["missing"]:
        n = x["name"].upper()
        if n in both:
            out.append(("timing / count: the same effect on both sides, at other ticks (> 3 off) or another number of times", n))
        elif n.startswith("SYS_HIT_") and any(abs(t - x["t"]) <= 3 for t in hitset):
            out.append(("hit set: another SYS_HIT_* set than the game's (level / element)", n))
        elif x["port"] == -1:
            out.append(("missing: a weapon's / article's request (port -1)", n))
        elif n in common:
            out.append(("missing: a common effect the game requests (%s)" % family(n), n))
        else:
            out.append(("missing: the fighter's own effect", n))
    ticks_of = collections.defaultdict(list)
    for x in r["ours_only"]:
        ticks_of[x["name"].upper()].append(x["t"])
    every_tick = {n for n, ts in ticks_of.items() if sum(1 for i in range(1, len(ts)) if ts[i] - ts[i - 1] <= 1) >= 4}
    for n in sorted(every_tick):
        out.append(("ours only: requested on (nearly) every tick (a repeat / loop condition)", n))
    for x in r["ours_only"]:
        n = x["name"].upper()
        if n in both or n in every_tick:
            continue
        if any(y["name"].upper() == n and abs(y["t"] - x["t"]) <= 1 for y in r["matched"] + r["wrong"]):
            out.append(("ours only: a second start of a matched effect on the same tick (a duplicate)", n))
            continue
        if n.startswith("SYS_HIT_") and any(abs(y["t"] - x["t"]) <= 3 and y["name"].upper().startswith("SYS_HIT_") for y in r["missing"]):
            continue
        if n.startswith("0X"):
            out.append(("ours only: an unnamed request", n))
        elif n in common:
            out.append(("ours only: a common effect the game does not request (%s)" % family(n), n))
        else:
            out.append(("ours only: the fighter's own effect", n))
    for x in r["wrong"]:
        kind = "hit" if x.get("src") == "hit" else "script/status"
        for w in x["why"]:
            w0 = "tick" if w.startswith("tick") else w
            if w0 == "apart":
                continue
            if w0 == "pos" and kind == "hit" and "apart" in x["why"]:
                out.append(("wrong pos: hit, the victim stands elsewhere in the sim (its place, not the contact)", x["name"].upper()))
                continue
            gr, orot = x.get("g_rot") or [1, 1, 1], x.get("o_rot") or [1, 1, 1]
            if w0 == "rot" and kind == "hit" and abs(gr[0]) < 1e-4 and abs(gr[1]) < 1e-4 and not any(orot):
                out.append(("wrong rot: hit spark roll (the game asks a random z roll, ours none: a set ult_vfx_hit_set_rolls leaves out, claim ult.vfx.hit-rotz-roll)", x["name"].upper()))
                continue
            out.append(("wrong %s: %s" % (w0, kind if w0 in ("pos", "rot", "size") else ""), x["name"].upper()))
    for x in r["end_missing"]:
        out.append(("end: the game ends it by kind, ours does not", x["name"].upper()))
    labels = {"unresolved": "ours: the request names no set in our packages", "never_live": "ours: started, no live instance",
              "no_draw": "ours: alive, never drawn", "stuck": "ours: still alive after its move's window"}
    for k, v in r["pres"].items():
        for x in v:
            if k == "stuck" and x.get("endless"):
                out.append(("ours: endless (alive to the scenario's end)", x["name"].upper()))
            else:
                out.append((labels[k], x["name"].upper()))
    sboth = {x["label"] for x in r["se"]["missing"]} & {x["label"] for x in r["se"]["ours_only"]}
    for x in r["se"]["missing"]:
        out.append(("sound timing / count: the same sound on both sides, > 3 ticks apart" if x["label"] in sboth else "sound missing",
                    x.get("name") or x["label"]))
    for x in r["se"]["ours_only"]:
        if x["label"] not in sboth:
            out.append(("sound ours only", x.get("name") or x["label"]))
    for x in r["se"]["endless"]:
        out.append(("sound: the game stops it, ours never does (endless)", x.get("name") or x["label"]))
    return out


def cmd_report(a):
    common = set(handle_sets(a.out, "common"))
    cen = {}
    cp = os.path.join(a.out, "census.json")
    if os.path.exists(cp):
        cen = json.load(open(cp))
    groups = collections.defaultdict(lambda: {"moves": set(), "names": collections.Counter(), "count": 0})
    per_f = {}
    tot = collections.Counter()
    for fn in sorted(os.listdir(os.path.join(a.out, "diff"))):
        d = json.load(open(os.path.join(a.out, "diff", fn)))
        f = d["fighter"]
        c = per_f.setdefault(f, collections.Counter())
        for r in d["windows"]:
            mv = "%s/%s" % (f, r["move"])
            c["moves"] += 1
            tot["moves"] += 1
            des = r["state_match"] < DESYNC
            c["desync"] += des
            tot["desync"] += des
            for k in ("matched", "wrong", "missing", "ours_only"):
                c[k] += len(r[k])
                tot[k] += len(r[k])
                if not des:
                    tot[k + "_sync"] += len(r[k])
            c["game"] += r["game_starts"]
            tot["game"] += r["game_starts"]
            for k, v in r["pres"].items():
                c[k] += len(v)
                tot[k] += len(v)
            c["se_missing"] += len(r["se"]["missing"])
            c["se_endless"] += len(r["se"]["endless"])
            tot["se_game"] += r["se"]["game"]
            tot["se_matched"] += r["se"]["matched"]
            tot["se_missing"] += len(r["se"]["missing"])
            tot["se_ours_only"] += len(r["se"]["ours_only"])
            tot["se_endless"] += len(r["se"]["endless"])
            iss = issues(f, r, common)
            c["clean"] += not iss
            tot["clean"] += not iss
            for cause, det in iss:
                g = groups[cause]
                g["moves"].add(mv)
                g["count"] += 1
                if det:
                    g["names"][det] += 1
            if not des and cen:
                for n in cen["moves"].get(mv, []):
                    h = cen["handles"].get(n)
                    if not h:
                        continue
                    for feat, (cnt, sup) in h["features"].items():
                        if sup in ("no", "partial"):
                            g = groups["feature (%s): %s" % (sup, feat)]
                            g["moves"].add(mv)
                            g["count"] += 1
                            g["names"][n] += 1
    ranked = sorted(groups.items(), key=lambda kv: -len(kv[1]["moves"]))
    summ = {"totals": dict(tot), "groups": [{"cause": k, "moves": len(v["moves"]), "rows": v["count"], "examples": sorted(v["moves"])[:6],
                                              "top": v["names"].most_common(8)} for k, v in ranked],
            "fighters": {f: dict(c) for f, c in per_f.items()}}
    with open(os.path.join(a.out, "summary.json"), "w") as f:
        json.dump(summ, f, indent=1)
    lines = ["moves %(moves)d, desynced %(desync)d, clean %(clean)d; requests: game %(game)d, matched %(matched)d, wrong %(wrong)d, missing %(missing)d, "
             "ours only %(ours_only)d; sounds: game %(se_game)d, matched %(se_matched)d, missing %(se_missing)d, ours only %(se_ours_only)d, endless %(se_endless)d"
             % collections.defaultdict(int, tot), ""]
    for title, pick in (("Level 1: request diff and presentation checks", lambda c: not c.startswith("feature")),
                        ("Level 2: renderer features the requested sets need (moves in sync only)", lambda c: c.startswith("feature"))):
        lines += ["## " + title, "", "| moves | rows | cause | top effects | example moves |", "|---|---|---|---|---|"]
        for g in summ["groups"]:
            if pick(g["cause"]):
                lines.append("| %d | %d | %s | %s | %s |" % (g["moves"], g["rows"], g["cause"], ", ".join("%s x%d" % kv for kv in g["top"][:5]), ", ".join(g["examples"][:4])))
        lines.append("")
    lines += ["", "| fighter | moves | desynced | clean | game requests | matched | wrong | missing | ours only | no draw | stuck | sound missing | endless sound |",
              "|---|---|---|---|---|---|---|---|---|---|---|---|---|"]
    for f, c in sorted(per_f.items()):
        lines.append("| %s | %d | %d | %d | %d | %d | %d | %d | %d | %d | %d | %d | %d |" % (f, c["moves"], c["desync"], c["clean"], c["game"], c["matched"], c["wrong"],
                                                                                         c["missing"], c["ours_only"], c["no_draw"], c["stuck"], c["se_missing"], c["se_endless"]))
    text = "\n".join(lines) + "\n"
    with open(a.md or os.path.join(a.out, "report.md"), "w") as f:
        f.write(text)
    print(text[:4000])
    return 0


# ---------------------------------------------------------------------------------------------------------------------------- frames
def cmd_frames(a):
    """Level 3, a sample: the game's frames of one move with and without the named effects (run_probe --headless --gpu --shot-at, the second
    run with --fx-suppress), their difference measured by tools/ult_fxdiff.py (pixels, bbox, centroid, axis angle), beside what our draw
    list holds for the same sets on the same ticks (triangles / model ops, OUT/ours/<fighter>.fx.jsonl). Frames go to OUT/frames/ and
    are deleted once measured unless --keep."""
    f = a.fighters[0]
    meta = json.load(open(os.path.join(a.out, "scen", f + ".json")))
    w = next(x for x in meta["windows"] if x["move"] == a.move)
    names = [n.upper() for n in a.effects.split(",")]
    hashes = ",".join("0x%010x" % h40(n.lower()) for n in names)
    t0, t1 = (int(x) for x in a.ticks.split("-")) if a.ticks else (w["input"], w["input"] + 40)
    ticks = list(range(t0, t1 + 1, a.every))
    d = os.path.join(a.out, "frames", "%s_%s" % (f, a.move))
    os.makedirs(d, exist_ok=True)
    scen = os.path.join(a.out, "scen", f + ".txt")
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_AUDIODRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", QT_QPA_PLATFORM="offscreen")
    for tag, extra in (("fx", []), ("bg", ["--fx-suppress", hashes])):
        if all(os.path.exists(os.path.join(d, tag, "shot_%04d.png" % (t + 1))) for t in ticks):
            continue
        os.makedirs(os.path.join(d, tag), exist_ok=True)
        # (--shots: the plugin holds each tick of the range while the screen is saved, so a frame is its tick on both runs; shot_<t + 1> is tick t's
        # frame, as tools/sidebyside.py reads them)
        r = subprocess.run([sys.executable, os.path.join(ROOT, "probes", "switch", "run_probe.py"), "--headless", "--gpu", "--fxlog", "--ticks", str(t1 + 9),
                            "--shots", os.path.join(d, tag), "--shot-ticks", "%d-%d" % (t0 + 1, t1 + 1), "--shot-ms", "2500"] + extra +
                           [scen, os.path.join(d, tag, tag + ".jsonl")],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=env, cwd=ROOT)
        with open(os.path.join(d, tag + ".out"), "w") as fo:
            fo.write(r.stdout)
    # ours: the draw list's triangles / models for the sets, per tick (ours t = the game's t + 1)
    drawn = collections.defaultdict(lambda: [0, 0])
    for line in open(os.path.join(a.out, "ours", f + ".fx.jsonl")):
        if '"op":"drawn"' not in line:
            continue
        r = json.loads(line)
        if not (t0 + 1 <= r["t"] <= t1 + 1):
            continue
        for st, em, ent, tris, models in r["d"]:
            if st.upper() in names:
                drawn[r["t"] - 1][0] += tris
                drawn[r["t"] - 1][1] += models
    rows = []
    for t in ticks:
        g, b = os.path.join(d, "fx", "shot_%04d.png" % (t + 1)), os.path.join(d, "bg", "shot_%04d.png" % (t + 1))
        num = {}
        if os.path.exists(g) and os.path.exists(b):
            r = subprocess.run([sys.executable, os.path.join(ROOT, "tools", "ult_fxdiff.py"), "--bg", b, g, g, "--json"], capture_output=True, text=True)
            try:
                num = json.loads(r.stdout).get("game", {})
            except ValueError:
                num = {}
        rows.append(dict(t=t, game=num, ours_tris=drawn[t][0], ours_models=drawn[t][1]))
        print("t%-5d game %6s px bbox %-10s centroid %-14s angle %-6s | ours %5d tris %d models" %
              (t, num.get("pixels", "-"), "%sx%s" % (num.get("w", "-"), num.get("h", "-")), ",".join("%.0f" % v for v in num.get("centroid", [])) or "-",
               "%.0f" % num["angle"] if num.get("angle") is not None else "-", drawn[t][0], drawn[t][1]))
    with open(d + ".json", "w") as fo:
        json.dump(dict(fighter=f, move=a.move, effects=names, rows=rows), fo)
    if not a.keep:
        import shutil
        shutil.rmtree(d, ignore_errors=True)
    return 0


def cmd_gen(a):
    for f in fighters_arg(a):
        gen_one(f, a.out)
    print("fxsweep: %d scenarios in %s/scen" % (len(fighters_arg(a)), a.out))
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=["gen", "run", "diff", "census", "report", "moves", "frames"])
    ap.add_argument("fighters", nargs="*")
    ap.add_argument("--out", default=DEF_OUT)
    ap.add_argument("--sim", default=os.path.join(ROOT, "build", "ultimatesim"))
    ap.add_argument("--force", action="store_true")
    ap.add_argument("--game-only", action="store_true")
    ap.add_argument("--ours-only", action="store_true")
    ap.add_argument("--move")
    ap.add_argument("--md")
    ap.add_argument("--effects", help="frames: the effect handles (comma separated) suppressed for the background")
    ap.add_argument("--ticks", help="frames: A-B game ticks (default: the move's input tick + 40)")
    ap.add_argument("--every", type=int, default=2, help="frames: every N-th tick")
    ap.add_argument("--keep", action="store_true", help="frames: keep the PNGs (game data: they stay in OUT)")
    a = ap.parse_args()
    return globals()["cmd_" + a.cmd](a)


if __name__ == "__main__":
    sys.exit(main())
