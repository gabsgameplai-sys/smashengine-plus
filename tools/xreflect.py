#!/usr/bin/env python3
"""xreflect.py: every projectile against every reflector, absorber, counter and shield, per game (a generated matrix).

Each game has a table of its projectiles (the fighter, how to fire it, how close to walk first) and of its
defenders (reflectors, absorbers, counters, the shield, and `none`: standing still and taking the hit). The
matrix is every projectile x every defender, each cell one generated trace scenario (tests/<game>/xr/*.txt):
the thrower on port 0 fires once at the defender on port 1, who answers as the projectile arrives.

The timing is measured, not guessed: each projectile is first recorded alone against an idle fighter (its
cell in the `none` column, which gives the tick it arrives) and each defender alone (its move on a set tick,
which gives the ticks its reflector / absorber / shield is up). `calibrate` reads those two from the game's
own traces into tests/<game>/xr/calib.json, and `gen` then starts each defender's move so its window covers
the projectile's arrival.

A cell is judged on its outcome, not tick by tick (the full traces hold poses and motions that other
scenarios judge): the first thing the projectile did to the defender (hit, shield, reflect, absorb, clank)
and on which tick; then, for a reflect, the new owner, the direction and speed after the turn and the
damage of the hits on the thrower; for an absorb, the heal; for a shield, the shield's damage and whether
the projectile went on, turned or ended; and in every case the hits and both fighters' percent changes.

    tools/xreflect.py list GAME                  the tables, the flags the game's traces give each projectile
                                                 (reflectable / absorbable where the probe logs them), the outcome per cell
    tools/xreflect.py gen GAME                   write the calibration scenarios, and the cells once calib.json exists
    tools/xreflect.py record GAME [-j N]         record the missing traces with the game's probe (headless)
    tools/xreflect.py calibrate GAME             the arrival / window ticks from the calibration traces -> calib.json
    tools/xreflect.py run GAME [-b BUILD]        every cell with a trace through the sim, judged; the matrix and pass rate

Traces go to $XR_TRACES/<game> if set, else the main checkout's build-sim/<game>/xr (as the suite reads them:
tools/suite.sh <game>-xr). `record` never overwrites a trace; --force re-records into $XR_TRACES only.
"""
import argparse
import concurrent.futures as cf
import glob
import gzip
import json
import os
import shutil
import re
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
STUFF = os.path.expandvars("$SM_GAMEDATA_DIR")
CACHE = os.path.expandvars("$SM_CACHE_DIR")
MAIN_TRACES = os.environ.get("SM_TRACES", os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "build-sim"))
TMP = os.environ.get("XR_TMP", "/tmp/smashengine/xreflect")

# ------------------------------------------------------------------------------------------------ tables
#
# A sequence is a list of (dt, buttons, stick_x, stick_y): dt from the move's start tick, buttons as the script's
# (`-` none). stick_x "T" is full toward the other fighter, "t" a tilt toward, "A" full away; stick_y "D" full down,
# "U" full up; numbers are raw. Each step holds until the next; the last step should release.
#
# Projectile: (fighter, approach ticks (full stick toward before firing; 0 = fire from the spawn), sequence).
# Defender: (fighter, kind, sequence). kind: reflect | absorb | counter | shield | none.

FULL = 127
TILT = 60

GAMES = {
    "brawl": {
        "base": 220, "header": ["stage final", "items off"], "toward0": -1,   # port 0 spawns at x=+60 facing left
        "victim": "mario",
        "projectiles": {
            "mario_fireball":     ("mario", 50, [(0, "B", 0, 0), (2, "-", 0, 0)]),
            "luigi_fireball":     ("luigi", 40, [(0, "B", 0, 0), (2, "-", 0, 0)]),
            "fox_laser":          ("fox", 0, [(0, "B", 0, 0), (2, "-", 0, 0)]),
            "falco_laser":        ("falco", 0, [(0, "B", 0, 0), (2, "-", 0, 0)]),
            "wolf_laser":         ("wolf", 15, [(0, "B", 0, 0), (2, "-", 0, 0)]),
            "samus_cshot":        ("samus", 24, [(0, "B", 0, 0), (4, "-", 0, 0), (30, "B", 0, 0), (34, "-", 0, 0)]),
            "samus_missile":      ("samus", 24, [(0, "-", "t", 0), (6, "B", "t", 0), (10, "-", 0, 0)]),
            "samus_smissile":     ("samus", 24, [(0, "B", "T", 0), (4, "-", 0, 0)]),
            "pikachu_jolt":       ("pikachu", 35, [(0, "B", 0, 0), (2, "-", 0, 0)]),
            "link_arrow":         ("link", 35, [(0, "B", 0, 0), (30, "-", 0, 0)]),
            "link_boomerang":     ("link", 40, [(0, "B", "t", 0), (2, "-", 0, 0)]),
            "toonlink_arrow":     ("toonlink", 10, [(0, "B", 0, 0), (20, "-", 0, 0)]),
            "toonlink_boomerang": ("toonlink", 40, [(0, "B", "t", 0), (2, "-", 0, 0)]),
            "pit_arrow":          ("pit", 0, [(0, "B", 0, 0), (2, "-", 0, 0)]),
            "ness_pkfire":        ("ness", 40, [(0, "B", "T", 0), (2, "-", 0, 0)]),
            "lucas_pkfire":       ("lucas", 40, [(0, "B", "T", 0), (2, "-", 0, 0)]),
            "sheik_needles":      ("sheik", 0, [(0, "B", 0, 0), (2, "-", 0, 0), (14, "B", 0, 0), (16, "-", 0, 0)]),
            "zelda_din":          ("zelda", 30, [(0, "B", "T", 0), (4, "B", 0, 0), (60, "-", 0, 0)]),
            "popo_iceshot":       ("popo", 40, [(0, "B", 0, 0), (2, "-", 0, 0)]),
            "diddy_peanut":       ("diddy", 42, [(0, "B", 0, 0), (2, "-", 0, 0)]),
            "rob_beam":           ("robot", 30, [(0, "B", 0, 0), (2, "-", 0, 0)]),
            "lucario_sphere":     ("lucario", 0, [(0, "B", 0, 0), (2, "-", 0, 0), (40, "B", 0, 0), (42, "-", 0, 0)]),
            "kirby_cutter":       ("kirby", 30, [(0, "B", 0, "U"), (2, "-", 0, 0)]),
            "yoshi_egg":          ("yoshi", 34, [(0, "B", 0, "U"), (2, "-", "T", 120), (50, "-", 0, 0)]),
            "gnw_chef":           ("gamewatch", 35, [(0, "B", 0, 0), (2, "-", 0, 0)]),
            "ivysaur_razorleaf":  ("pokefushigisou_solo", 30, [(0, "B", "T", 0), (2, "-", "T", 0), (4, "-", 0, 0)]),
        },
        "defenders": {
            "none":           ("mario", "none", []),
            "shield":         ("mario", "shield", [(0, "R", 0, 0), (60, "-", 0, 0)]),
            "fox_reflector":  ("fox", "reflect", [(0, "B", 0, "D"), (2, "B", 0, 0), (60, "-", 0, 0)]),
            "falco_reflector": ("falco", "reflect", [(0, "B", 0, "D"), (2, "-", 0, 0)]),
            "wolf_reflector": ("wolf", "reflect", [(0, "B", 0, "D"), (2, "B", 0, 0), (60, "-", 0, 0)]),
            "mario_cape":     ("mario", "reflect", [(0, "B", "T", 0), (2, "-", 0, 0)]),
            "zelda_nayru":    ("zelda", "reflect", [(0, "B", 0, 0), (2, "-", 0, 0)]),
            "pit_ring":       ("pit", "reflect", [(0, "B", "T", 0), (2, "-", 0, 0)]),
            "pit_mirror":     ("pit", "reflect", [(0, "B", 0, "D"), (60, "-", 0, 0)]),
            "rob_arm":        ("robot", "reflect", [(0, "B", "T", 0), (2, "-", 0, 0)]),
            "ness_bat":       ("ness", "reflect", [(0, "A", "T", 0), (2, "-", 0, 0)]),
            "ness_magnet":    ("ness", "absorb", [(0, "B", 0, "D"), (2, "B", 0, 0), (60, "-", 0, 0)]),
            "lucas_magnet":   ("lucas", "absorb", [(0, "B", 0, "D"), (2, "B", 0, 0), (60, "-", 0, 0)]),
            "gnw_bucket":     ("gamewatch", "absorb", [(0, "B", 0, "D"), (60, "-", 0, 0)]),
            "marth_counter":  ("marth", "counter", [(0, "B", 0, "D"), (2, "-", 0, 0)]),
            "ike_counter":    ("ike", "counter", [(0, "B", 0, "D"), (2, "-", 0, 0)]),
        },
    },
    "melee": {
        "base": 130, "header": ["stage last", "skip_entry", "items off"], "toward0": 1,   # port 0 spawns at x=-60 facing right
        "victim": "mario",
        "projectiles": {
            "mario_fire":      ("mario", 45, [(0, "B", 0, 0), (2, "-", 0, 0)]),
            "drmario_pill":    ("drmario", 45, [(0, "B", 0, 0), (2, "-", 0, 0)]),
            "luigi_fire":      ("luigi", 30, [(0, "B", 0, 0), (2, "-", 0, 0)]),
            "fox_laser":       ("fox", 0, [(0, "B", 0, 0), (2, "-", 0, 0)]),
            "falco_laser":     ("falco", 0, [(0, "B", 0, 0), (2, "-", 0, 0)]),
            "samus_cshot":     ("samus", 0, [(0, "B", 0, 0), (2, "-", 0, 0), (30, "B", 0, 0), (32, "-", 0, 0)]),
            "samus_missile":   ("samus", 0, [(0, "-", "t", 0), (6, "B", "t", 0), (10, "-", 0, 0)]),
            "samus_smissile":  ("samus", 0, [(0, "B", "T", 0), (4, "-", 0, 0)]),
            "link_arrow":      ("link", 42, [(0, "B", 0, 0), (40, "-", 0, 0)]),
            "link_boomerang":  ("link", 30, [(0, "B", "t", 0), (2, "-", 0, 0)]),
            "clink_arrow":     ("clink", 30, [(0, "B", 0, 0), (40, "-", 0, 0)]),
            "clink_boomerang": ("clink", 30, [(0, "B", "t", 0), (2, "-", 0, 0)]),
            "ness_pkfire":     ("ness", 40, [(0, "B", "T", 0), (2, "-", 0, 0)]),
            "pikachu_jolt":    ("pikachu", 30, [(0, "B", 0, 0), (2, "-", 0, 0)]),
            "pichu_jolt":      ("pichu", 30, [(0, "B", 0, 0), (2, "-", 0, 0)]),
            "mewtwo_shadowball": ("mewtwo", 0, [(0, "B", 0, 0), (2, "-", 0, 0), (30, "B", 0, 0), (32, "-", 0, 0)]),
            "sheik_needles":   ("seak", 0, [(0, "B", 0, 0), (30, "-", 0, 0)]),
            "zelda_din":       ("zelda", 36, [(0, "B", "T", 0), (4, "B", 0, 0), (60, "-", 0, 0)]),
            "popo_iceshot":    ("poponana", 40, [(0, "B", 0, 0), (2, "-", 0, 0)]),
            "yoshi_egg":       ("yoshi", 45, [(0, "B", 0, "U"), (2, "-", "T", 0), (50, "-", 0, 0)]),
            "gnw_chef":        ("gamewatch", 55, [(0, "B", 0, 0), (2, "-", 0, 0)]),
            "koopa_flame":     ("koopa", 70, [(0, "B", 0, 0), (40, "-", 0, 0)]),
            "kirby_cutter":    ("kirby", 60, [(0, "B", 0, "U"), (2, "-", 0, 0)]),
        },
        "defenders": {
            "none":           ("mario", "none", []),
            "shield":         ("mario", "shield", [(0, "R", 0, 0), (60, "-", 0, 0)]),
            "fox_reflector":  ("fox", "reflect", [(0, "B", 0, "D"), (2, "B", 0, 0), (60, "-", 0, 0)]),
            "falco_reflector": ("falco", "reflect", [(0, "B", 0, "D"), (2, "B", 0, 0), (60, "-", 0, 0)]),
            "mario_cape":     ("mario", "reflect", [(0, "B", "T", 0), (2, "-", 0, 0)]),
            "drmario_sheet":  ("drmario", "reflect", [(0, "B", "T", 0), (2, "-", 0, 0)]),
            "zelda_nayru":    ("zelda", "reflect", [(0, "B", 0, 0), (2, "-", 0, 0)]),
            "mewtwo_confusion": ("mewtwo", "reflect", [(0, "B", "T", 0), (2, "-", 0, 0)]),
            "ness_bat":       ("ness", "reflect", [(0, "A", "T", 0), (2, "-", 0, 0)]),
            "ness_magnet":    ("ness", "absorb", [(0, "B", 0, "D"), (2, "B", 0, 0), (60, "-", 0, 0)]),
            "gnw_bucket":     ("gamewatch", "absorb", [(0, "B", 0, "D"), (2, "-", 0, 0)]),
            "marth_counter":  ("marth", "counter", [(0, "B", 0, "D"), (2, "-", 0, 0)]),
            "peach_toad":     ("peach", "counter", [(0, "B", 0, 0), (2, "-", 0, 0)]),
        },
    },
}

APPROACH_SETTLE = 30     # ticks of neutral after an approach (the run's brake) before the move
CAL_TICKS = 330          # a calibration recording's length past the projectile's / defender's start
DEF_CAL_START = 40       # the defender's move in its calibration, ticks past the base
PERCENT_DEF = 50         # the defender's percent (a heal and the hits' knockback both show)
TYPES = ("hit", "shield", "reflect", "absorb", "clank")


def die(msg):
    sys.exit(f"xreflect: {msg}")


def gconf(g):
    if g not in GAMES:
        die(f"no matrix for {g} yet (games: {', '.join(GAMES)})")
    return GAMES[g]


def tests_dir(g):
    return os.path.join(ROOT, "tests", g, "xr")


def traces_dir(g):
    x = os.environ.get("XR_TRACES")
    return os.path.join(x, g) if x else os.path.join(MAIN_TRACES, g, "xr")


def trace_path(td, n):
    return os.path.join(td, n + ".exp.jsonl.gz")


def slim_write(src, dst):
    """The probe's trace without the fighters' hurtboxes (three quarters of its size; the outcome never reads
    them), gzipped: a matrix of a few hundred cells stays a few tens of MB. The sims take a trace's hurtboxes
    field as the sign that it has hit fields (brawlsim scan_flow, meleesim, ssb64sim): an empty list stays."""
    with open(src) as f, gzip.open(dst, "wt", compresslevel=9) as o:
        for l in f:
            o.write(slim_line(l))


def slim_line(l):
    r = json.loads(l)
    for ft in r.get("fighters") or []:
        if ft and "hurtboxes" in ft:
            ft["hurtboxes"] = []
    return json.dumps(r, separators=(",", ":")) + "\n"


def calib_path(g):
    return os.path.join(tests_dir(g), "calib.json")


def load_calib(g):
    p = calib_path(g)
    return json.load(open(p)) if os.path.exists(p) else {"projectiles": {}, "defenders": {}}


# ------------------------------------------------------------------------------------------------ scripts

def seq_lines(seq, start, port, toward):
    out = []
    for dt, btn, sx, sy in seq:
        x = {"T": FULL * toward, "t": TILT * toward, "A": -FULL * toward}.get(sx, sx) if isinstance(sx, str) else sx
        y = {"D": -FULL, "U": FULL}.get(sy, sy) if isinstance(sy, str) else sy
        out.append((start + dt, port, btn, int(x), int(y)))
    return out


def proj_lines(g, p, fire):
    """The thrower's lines (port 0): its approach, then the move at `fire`."""
    c = gconf(g)
    fighter, approach, seq = c["projectiles"][p]
    t0 = c["toward0"]
    out = []
    if approach:
        a0 = fire - approach - APPROACH_SETTLE
        out += [(a0, 0, "-", FULL * t0, 0), (a0 + approach, 0, "-", 0, 0)]
    return out + seq_lines(seq, fire, 0, t0)


def fire_tick(g, p, shift=0):
    c = gconf(g)
    approach = c["projectiles"][p][1]
    return c["base"] + (approach + APPROACH_SETTLE if approach else 0) + shift


def write_script(path, title, fighters, lines, ticks, g):
    c = gconf(g)
    body = [f"# {title}", "# generated by tools/xreflect.py (do not edit; change its tables and run `xreflect.py gen`)",
            "fighters " + " ".join(fighters)] + c["header"] + [f"percent 1 {PERCENT_DEF}", ""]
    for t, port, btn, x, y in sorted(lines, key=lambda l: (l[0], l[1])):
        body.append(f"{t} {port} {btn} {x} {y}")
    body.append(f"# --ticks {ticks}")
    text = "\n".join(body) + "\n"
    if not os.path.exists(path) or open(path).read() != text:
        open(path, "w").write(text)
        return 1
    return 0


def cell_name(p, d):
    return f"xr_{p}__{d}"


def gen(g, a):
    c = gconf(g)
    os.makedirs(tests_dir(g), exist_ok=True)
    cal = load_calib(g)
    n_new = n_cells = 0
    victim = c["victim"]
    want = set()
    # the defenders alone (port 0 the idle victim fighter): their windows
    for d, (fighter, kind, seq) in c["defenders"].items():
        if kind == "none":
            continue
        name = f"xrcal_{d}"
        want.add(name)
        start = c["base"] + DEF_CAL_START
        n_new += write_script(os.path.join(tests_dir(g), name + ".txt"), f"{g}: {d} alone (its window for the matrix)",
                              [victim, fighter], seq_lines(seq, start, 1, -c["toward0"]), start + 120, g)
    # the projectiles against the idle victim: the `none` column, which also gives each its arrival
    for p, (fighter, _, _) in c["projectiles"].items():
        name = cell_name(p, "none")
        want.add(name)
        f = fire_tick(g, p)
        n_new += write_script(os.path.join(tests_dir(g), name + ".txt"), f"{g}: {p} at an idle {victim}",
                              [fighter, c["defenders"]["none"][0]], proj_lines(g, p, f), f + CAL_TICKS, g)
    # the cells, timed from calib.json
    for p, (fighter, _, _) in c["projectiles"].items():
        pc = cal["projectiles"].get(p)
        if not pc or pc.get("arrive") is None:
            continue
        for d, (dfighter, kind, seq) in c["defenders"].items():
            if kind == "none":
                continue
            dc = cal["defenders"].get(d)
            if not dc or dc.get("on") is None:
                continue
            on, dur = dc["on"], dc["dur"]
            margin = max(1, min(10, dur - 3)) if kind != "counter" else max(1, min(4, dur - 2))
            f = fire_tick(g, p)
            arrive = pc["arrive"]               # ticks after the fire tick
            start = f + arrive - on - margin
            shift = max(0, c["base"] + 2 - start)
            f += shift
            start += shift
            ticks = f + 2 * arrive + 120
            name = cell_name(p, d)
            want.add(name)
            lines = proj_lines(g, p, f) + seq_lines(seq, start, 1, -c["toward0"])
            n_new += write_script(os.path.join(tests_dir(g), name + ".txt"), f"{g}: {p} against {d} ({kind})",
                                  [fighter, dfighter], lines, ticks, g)
            n_cells += 1
    stale = [os.path.basename(x)[:-4] for x in glob.glob(os.path.join(tests_dir(g), "*.txt"))
             if os.path.basename(x)[:-4] not in want]
    for s in stale:
        os.remove(os.path.join(tests_dir(g), s + ".txt"))
    print(f"{g}: {len(want)} scenarios ({n_cells} timed cells), {n_new} written, {len(stale)} removed -> {tests_dir(g)}")
    if not cal["projectiles"]:
        print("  (no calib.json yet: record the xrcal_* and *__none scenarios, then `calibrate` and `gen` again)")
    return 0


# ------------------------------------------------------------------------------------------------ record

def script_ticks(path):
    m = re.search(r"--ticks (\d+)", open(path).read())
    return int(m.group(1)) if m else 600


def dolphin_module():
    sys.path.insert(0, os.path.join(ROOT, "tools/dev"))
    os.environ.setdefault("SMDEV_OUT", os.path.join(TMP, "smdev"))
    import smdev  # noqa: E402
    return smdev.dolphin_module()


def probe_cmd(g, script, out, ticks, module):
    if g in ("melee", "brawl"):
        disc = os.path.join(STUFF, "melee_usa.iso") if g == "melee" else (os.environ.get("BRAWL_DISC") or os.path.join(STUFF, "brawl_rev2.iso"))
        if g == "melee":
            disc = os.environ.get("MELEE_ISO", disc)
        return [sys.executable, os.path.join(ROOT, "probes/dolphin/run_probe.py"), "--iso", disc, "--inputs", script,
                "--out", out, "--ticks", str(ticks), "--module", module]
    if g == "ssb64":
        return [os.path.join(ROOT, "build/m64probe"), "--rom", os.environ.get("SSB64_ROM", os.path.join(STUFF, "smash_64.z64")),
                "--inputs", script, "--out", out, "--ticks", str(ticks), "--headless"]
    die(f"no probe route for {g} in xreflect yet")


def record(g, a):
    td = traces_dir(g)
    os.makedirs(td, exist_ok=True)
    os.makedirs(TMP, exist_ok=True)
    scripts = sorted(glob.glob(os.path.join(tests_dir(g), "*.txt")))
    if a.only:
        scripts = [s for s in scripts if re.search(a.only, os.path.basename(s))]
    if a.calib:
        scripts = [s for s in scripts if os.path.basename(s).startswith("xrcal_") or s.endswith("__none.txt")]
    todo = []
    for s in scripts:
        n = os.path.basename(s)[:-4]
        out = trace_path(td, n)
        side = os.path.join(td, n + ".script.txt")   # (the script the trace was recorded from: a changed cell is recorded again)
        changed = os.path.exists(side) and open(side).read() != open(s).read()
        if os.path.exists(out) and not a.force and not (changed and os.environ.get("XR_TRACES")):
            continue
        if os.path.exists(out) and not os.environ.get("XR_TRACES"):
            die("re-recording goes only into $XR_TRACES (the main checkout's traces are never overwritten)")
        todo.append((s, n, out))
    if not todo:
        print(f"{g}: every trace is there ({td})")
        return 0
    module = dolphin_module() if g in ("melee", "brawl") else None
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SDL_MAC_BACKGROUND_APP="1", QT_QPA_PLATFORM="offscreen")

    def one(item):
        s, n, out = item
        tmp = os.path.join(TMP, f"{g}_{n}.rec.jsonl")
        log = os.path.join(TMP, f"{g}_{n}.probe.log")
        t0 = time.time()
        with open(log, "w") as lf:
            r = subprocess.run(probe_cmd(g, s, tmp, script_ticks(s), module), stdout=lf, stderr=subprocess.STDOUT,
                               stdin=subprocess.DEVNULL, env=env)
        lines = sum(1 for _ in open(tmp)) if os.path.exists(tmp) else 0
        if r.returncode == 0 and lines:
            slim_write(tmp, out)
            os.remove(tmp)
            shutil.copyfile(s, os.path.join(td, n + ".script.txt"))
            os.remove(log)
            return f"rec  {n}: {lines} ticks in {time.time() - t0:.0f} s"
        return f"FAIL {n}: exit {r.returncode}, {lines} ticks (log {log})"

    print(f"{g}: recording {len(todo)} traces into {td} ({a.jobs} at once)", flush=True)
    bad = 0
    with cf.ThreadPoolExecutor(a.jobs) as ex:
        for msg in ex.map(one, todo):
            bad += msg.startswith("FAIL")
            if a.verbose or msg.startswith("FAIL"):
                print("  " + msg, flush=True)
    print(f"{g}: {len(todo) - bad} recorded, {bad} failed")
    return 1 if bad else 0


# ------------------------------------------------------------------------------------------------ outcome

def load(path):
    with (gzip.open(path, "rt") if path.endswith(".gz") else open(path)) as f:
        return [json.loads(l) for l in f if l.strip()]


def item_events(recs, start=0):
    """(tick, event) for every event a projectile (an item) took part in, from `start` on."""
    out = []
    for r in recs:
        if r["tick"] < start:
            continue
        for e in r.get("events") or []:
            if e.get("type") in TYPES and "attacker_item" in e:
                out.append((r["tick"], e))
    return out


def fighter(r, port):
    """The fighter on a port: the first record that names it (the Ice Climbers' Nana shares Popo's port and comes second, before the
    defender), else the port-th record."""
    fs = r.get("fighters") or []
    for f in fs:
        if f and f.get("port") == port:
            return f
    return fs[port] if port < len(fs) and fs[port] else {}


def item_at(recs, tick, iid, kind=None):
    for r in recs:
        if r["tick"] == tick:
            for i in r.get("items") or []:
                if i.get("id") == iid and (kind is None or i.get("kind") == kind):
                    return i
    return None


def item_kind(recs, tick, iid):
    """The kind of the projectile with this id around a tick: ids are per kind (Diddy's gun, an article, and its peanut, an item, are
    both id 0), so the one with a hitbox out on the tick or the one before."""
    for t in (tick, tick - 1):
        for r in recs:
            if r["tick"] == t:
                for i in r.get("items") or []:
                    if i.get("id") == iid and i.get("hitboxes"):
                        return i.get("kind")
    return None


def outcome(recs, fire, kinds=()):
    """The cell's outcome from one trace (the game's or the sim's): thrower port 0, defender port 1. `kinds`: the projectile's item
    kinds (calib.json): one first seen already the defender's was turned on the tick it was made (Diddy's peanut, fired into a reflector)."""
    # one contact per (tick, type, victim, item): Brawl's probe logs a hit once for every hurt part a hitbox touches on a tick
    # (divergence brawl.wolf.hurt-part), the sims once
    seen, evs = set(), []
    for t, e in item_events(recs, fire):
        k = (t, e.get("type"), e.get("victim"), e.get("attacker_item"))
        if k not in seen:
            seen.add(k)
            evs.append((t, e))
    o = {}
    on_def = [(t, e) for t, e in evs if e.get("victim") == 1 and e.get("attacker") == 0]
    # a thrower's item that turns the defender's (a reflect: Brawl's probe logs no event for every kind, Link's arrows)
    turns, owner_was = [], {}
    for r in recs:
        if r["tick"] < fire:
            continue
        for i in r.get("items") or []:
            k = (i.get("kind"), i.get("id"))
            # (-1: the thrower's partner's, Nana's: Brawl's probe gives her items no owner)
            if (owner_was.get(k) in (0, -1) or (k not in owner_was and i.get("kind") in kinds)) and i.get("owner") == 1:
                turns.append((r["tick"], i.get("id"), i.get("kind")))
            owner_was[k] = i.get("owner")
    # the defender's percent going down (an absorb's heal: Brawl's probe logs the absorber, not an event)
    heal = None
    pct = None
    for r in recs:
        p = fighter(r, 1).get("percent")
        if r["tick"] >= fire and p is not None and pct is not None and float(p) < float(pct) - 0.01:
            heal = r["tick"]
            break
        pct = p
    t = iid = kind = None
    if on_def and (not turns or on_def[0][0] <= turns[0][0]):
        t, e = on_def[0]
        o["first"], iid = e["type"], e["attacker_item"]
        kind = item_kind(recs, t, iid)
    elif turns:
        (t, iid, kind), o["first"] = turns[0], "reflect"
    elif heal is not None:
        t, o["first"] = heal, "absorb"
    else:
        o["first"] = "none"
    if t is not None:
        o["tick"] = t
        if o["first"] in ("reflect", "shield", "clank"):
            later = item_at(recs, t + 2, iid, kind)
            o["alive"] = later is not None
            if later:
                o["owner"] = later.get("owner")
                v = later.get("vel") or [0, 0, 0]
                o["dir"] = (v[0] > 0) - (v[0] < 0)
                o["speed"] = (v[0] ** 2 + v[1] ** 2) ** 0.5
    for typ in TYPES:
        o["n_" + typ] = sum(1 for _, e in evs if e["type"] == typ and e.get("victim") == 1)
    o["n_reflect"] = max(o["n_reflect"], len(turns))
    o.pop("n_absorb")   # (not logged by every probe: the heal, pct_def, judges it)
    # the hits: whether the projectile hit each fighter and the first hit's damage; how much they took in all is the percent
    # change (Brawl's probe logs a contact on a tick that deals no damage beside the one that does: a reflected fireball's
    # two hits on its thrower, one damage)
    o["hit_def"] = o.pop("n_hit") > 0
    hits0 = [e for _, e in evs if e["type"] == "hit" and e.get("victim") == 0]
    o["hit_thrower"] = bool(hits0)
    hits1 = [e for _, e in evs if e["type"] == "hit" and e.get("victim") == 1]
    if hits1:
        o["dmg_def"] = round(float(hits1[0].get("damage") or 0), 3)
    if hits0:
        o["dmg_thrower"] = round(float(hits0[0].get("damage") or 0), 3)
    o["shield_dmg"] = round(sum(float(e.get("damage") or 0) for _, e in evs if e["type"] == "shield" and e.get("victim") == 1), 3)
    # a shield contact on a fighter whose shield is down: a passive shield (Link's, Young Link's, Toon Link's standing shield),
    # which PB-X-PASSIVESHIELD models; the cells where the game shows one are judged and counted apart
    for t, e in evs:
        if e["type"] == "shield" and e.get("victim") == 0:   # (the thrower's: a counter's contact on the defender is logged as a shield too)
            r = next((r for r in recs if r["tick"] == t), None)
            if r and not (fighter(r, e.get("victim", -1)).get("shield") or {}).get("active"):
                o["passive"] = True
                break
    first = next((r for r in recs if r["tick"] >= fire), recs[0])
    last = recs[-1]
    for port, k in ((1, "pct_def"), (0, "pct_thrower")):
        a, b = fighter(first, port).get("percent"), fighter(last, port).get("percent")
        if a is not None and b is not None:
            o[k] = round(float(b) - float(a), 3)
    return o


def same(exp, act):
    """The fields of the cell's outcome that differ (DESIGN 2.1's threshold: ticks within 2, damage within
    1% or 0.6, a speed within 5%)."""
    bad = []
    for k, v in exp.items():
        w = act.get(k)
        if k == "tick":
            ok = w is not None and abs(w - v) <= 2
        elif k == "speed":
            ok = w is not None and abs(w - v) <= max(0.05 * abs(v), 0.05)
        elif isinstance(v, float) or k.startswith(("dmg", "pct", "shield_dmg")):
            ok = w is not None and abs(float(w) - float(v)) <= max(0.01 * abs(float(v)), 0.6)
        else:
            ok = w == v
        if not ok:
            bad.append(f"{k} {v} vs {w}")
    return bad


def fire_of(script):
    """The thrower's move tick in a cell's script: its first line that presses a button."""
    for l in open(script):
        m = re.match(r"(\d+) 0 (\S+) ", l)
        if m and m.group(2) != "-":
            return int(m.group(1))
    return 0


# ------------------------------------------------------------------------------------------------ calibrate

def calibrate(g, a):
    c = gconf(g)
    td = traces_dir(g)
    cal = {"projectiles": {}, "defenders": {}}
    for p in c["projectiles"]:
        tr = trace_path(td, cell_name(p, "none"))
        if not os.path.exists(tr):
            continue
        recs = load(tr)
        f = fire_tick(g, p)
        evs = [(t, e) for t, e in item_events(recs, f) if e.get("victim") == 1]
        flags = set()
        for r in recs:
            for i in r.get("items") or []:
                if i.get("owner") == 0:
                    for h in i.get("hitboxes") or []:
                        flags.update(x for x in h.get("flags") or [] if x in ("reflectable", "absorbable", "shieldable"))
        kinds = sorted({(i.get("kind"), i.get("kind_name") or "") for r in recs for i in (r.get("items") or [])
                        if i.get("owner") == 0 and i.get("hitboxes")})
        cal["projectiles"][p] = {"arrive": (evs[0][0] - f) if evs else None, "flags": sorted(flags),
                                 "kinds": [f"{k}:{n}" for k, n in kinds]}
    for d, (_, kind, seq) in c["defenders"].items():
        if kind == "none":
            continue
        tr = trace_path(td, f"xrcal_{d}")
        if not os.path.exists(tr):
            continue
        recs = load(tr)
        start = c["base"] + DEF_CAL_START
        up = []
        for r in recs:
            f1 = fighter(r, 1)
            if r["tick"] < start:
                continue
            if kind == "shield":
                act = bool((f1.get("shield") or {}).get("active"))
            elif kind == "absorb":
                act = bool(f1.get("absorb")) and (f1["absorb"].get("active", True) if isinstance(f1["absorb"], dict) else True)
            elif kind == "reflect":
                act = bool(f1.get("reflect")) and (f1["reflect"].get("active", True) if isinstance(f1["reflect"], dict) else True)
            else:   # a counter: the frames its status waits for a hit (no field: the status's first 4 .. 25 ticks)
                act = False
            if act:
                up.append(r["tick"])
        if kind == "counter":
            cal["defenders"][d] = {"on": 5, "dur": 20, "note": "a counter's window is not in the trace: a fixed 5 .. 25"}
        elif up:
            run = [up[0]]
            for t in up[1:]:
                if t != run[-1] + 1:
                    break
                run.append(t)
            cal["defenders"][d] = {"on": run[0] - start, "dur": len(run)}
        else:
            # no field for it in this probe's trace (Melee's absorbers): the move's second status (the PSI Magnet's hold,
            # the Bucket's wait) is taken as the window, from its start to the return to the first status's idle
            sts = [(r["tick"], fighter(r, 1).get("state")) for r in recs if r["tick"] >= start]
            idle = fighter(next(r for r in recs if r["tick"] == start - 1), 1).get("state") if start > 0 else None
            ch = [t for (t, s), (_, s0) in zip(sts[1:], sts) if s != s0]
            if sts and sts[0][1] != idle:
                ch = [start] + ch   # (the move's first status began on the press's own record)
            if len(ch) >= 2:
                end = next((t for t, s in sts if t > ch[1] and s == idle), sts[-1][0])
                cal["defenders"][d] = {"on": ch[1] - start, "dur": end - ch[1], "note": "the move's second status (no field in the trace)"}
                if ch[1] - start > 30:   # (one status the whole move (Melee's Bucket): its frames from the third to six before its end)
                    cal["defenders"][d] = {"on": 3, "dur": ch[1] - start - 6, "note": "the move's one status (no field in the trace)"}
            else:
                cal["defenders"][d] = {"on": None, "dur": 0}
    json.dump(cal, open(calib_path(g), "w"), indent=1, sort_keys=True)
    open(calib_path(g), "a").write("\n")
    miss_p = [p for p, v in cal["projectiles"].items() if v.get("arrive") is None]
    miss_d = [d for d, v in cal["defenders"].items() if v.get("on") is None]
    print(f"{g}: {len(cal['projectiles'])} projectiles, {len(cal['defenders'])} defenders calibrated -> {calib_path(g)}")
    if miss_p:
        print("  projectiles that never reached the idle victim: " + ", ".join(miss_p))
    if miss_d:
        print("  defenders whose window never showed: " + ", ".join(miss_d))
    return 0


# ------------------------------------------------------------------------------------------------ run

def sim_cmd(g, build, script, out, trace):
    if g == "brawl":
        c = [os.path.join(build, "brawlsim"), "--iso", os.environ.get("BRAWL_ISO", os.path.join(CACHE, "brawl_extract"))]
    elif g == "melee":
        c = [os.path.join(build, "meleesim"), "--iso", os.environ.get("MELEE_ISO", os.path.join(STUFF, "melee_usa.iso"))]
    elif g == "ssb64":
        c = [os.path.join(build, "ssb64sim"), "--rom", os.environ.get("SSB64_ROM", os.path.join(STUFF, "smash_64.z64"))]
    else:
        die(f"no sim route for {g}")
    return c + ["--inputs", script, "--out", out, "--trace", trace]


def letter(o):
    return {"none": ".", "hit": "H", "shield": "S", "reflect": "R", "absorb": "A", "clank": "C"}[o["first"]]


def run(g, a):
    c = gconf(g)
    td = a.traces or traces_dir(g)
    out = os.path.join(a.out, g)
    os.makedirs(out, exist_ok=True)
    cells = []
    for p in c["projectiles"]:
        for d in c["defenders"]:
            n = cell_name(p, d)
            s = os.path.join(tests_dir(g), n + ".txt")
            if not os.path.exists(s) or (a.only and not re.search(a.only, n)):
                continue
            cells.append((p, d, n, s, trace_path(td, n)))

    cal = load_calib(g) if os.path.exists(calib_path(g)) else {"projectiles": {}}
    pkinds = {p: tuple(int(k.split(":")[0]) for k in pc.get("kinds", [])) for p, pc in cal["projectiles"].items()}

    def one(cell):
        p, d, n, s, tr = cell
        if not os.path.exists(tr):
            return (p, d, "miss", None, None, [])
        o = os.path.join(out, n + ".jsonl")
        plain = os.path.join(out, n + ".exp.jsonl")   # (the sims read the expected trace's match flow: unpacked beside the output)
        with gzip.open(tr, "rb") as src, open(plain, "wb") as dst:
            shutil.copyfileobj(src, dst)
        r = subprocess.run(sim_cmd(g, a.build, s, o, plain), stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           stdin=subprocess.DEVNULL, env=dict(os.environ, SDL_AUDIO_DRIVER="dummy"))
        os.remove(plain)
        if r.returncode or not os.path.exists(o):
            return (p, d, "simfail", None, None, [r.stdout.decode(errors="replace").strip().splitlines()[-1:]])
        f = fire_of(s)
        e, x = outcome(load(tr), f, pkinds.get(p, ())), outcome(load(o), f, pkinds.get(p, ()))
        # (a cell whose projectile meets the thrower's passive shield in the game is judged like the others since
        # PB-X-PASSIVESHIELD; only counted apart)
        x.pop("passive", None)
        bad = same({k: v for k, v in e.items() if k != "passive"}, x)
        if not bad and not a.keep:
            os.remove(o)   # (a passing cell's sim trace is not kept: a few MB each)
        return (p, d, "fail" if bad else "pass", e, x, bad)

    with cf.ThreadPoolExecutor(a.jobs) as ex:
        res = list(ex.map(one, cells))
    tally = {"pass": 0, "fail": 0, "miss": 0, "simfail": 0}
    npassive = sum(1 for r in res if r[3] and r[3].get("passive"))
    grid = {}
    for p, d, st, e, x, bad in res:
        tally[st] += 1
        grid[(p, d)] = (st, e)
        if a.suite_lines and st != "miss":
            print(f"{st.upper():4s} {g}-xr {cell_name(p, d)}" + (": " + "; ".join(map(str, bad)) if bad else ""))
        elif st in ("fail", "simfail") and not a.quiet:
            print(f"{st.upper():4s} {cell_name(p, d)}: " + "; ".join(map(str, bad)))
    if not a.suite_lines:
        ds = list(c["defenders"])
        w = max(len(p) for p in c["projectiles"])
        print("\n" + " " * (w + 1) + " ".join(f"{i:>2}" for i in range(len(ds))))
        for p in c["projectiles"]:
            row = []
            for d in ds:
                st, e = grid.get((p, d), ("", None))
                row.append(" ." if not st else ("--" if st == "miss" else (letter(e) if e else "?") + {"pass": "+"}.get(st, "!")))
            print(f"{p:<{w}} " + " ".join(row))
        print("   " + "  ".join(f"{i}={d}" for i, d in enumerate(ds)))
        print("   (the game's first outcome: H hit, S shield, R reflect, A absorb, C clank, . nothing; + the sim agrees, ! it doesn't, -- no trace)")
    judged = tally["pass"] + tally["fail"] + tally["simfail"]
    rate = 100.0 * tally["pass"] / judged if judged else 0.0
    print(f"== {g}-xr: {tally['pass']} pass, {tally['fail']} fail, {tally['miss']} missing, {tally['simfail']} sim errors"
          f" ({rate:.1f}% of {judged} judged cells; {npassive} of them meet the thrower's passive shield)")
    return 0 if not tally["fail"] and not tally["simfail"] else 1


# ------------------------------------------------------------------------------------------------ list

def listing(g, a):
    c = gconf(g)
    cal = load_calib(g)
    td = traces_dir(g)
    print(f"{g}: {len(c['projectiles'])} projectiles x {len(c['defenders'])} defenders")
    print("projectiles (fighter, the game's items and hit flags from the idle-victim trace, arrival ticks after the move):")
    for p, (fighter_, approach, _) in c["projectiles"].items():
        pc = cal["projectiles"].get(p, {})
        print(f"  {p:<20} {fighter_:<20} arrive {pc.get('arrive')!s:>5}  {','.join(pc.get('flags', [])):<35} {' '.join(pc.get('kinds', []))}")
    print("defenders (fighter, kind, the window: ticks from the input to on, ticks on):")
    for d, (fighter_, kind, _) in c["defenders"].items():
        dc = cal["defenders"].get(d, {})
        print(f"  {d:<20} {fighter_:<12} {kind:<8} on {dc.get('on')!s:>4} for {dc.get('dur')!s:>4}")
    if a.outcomes:
        print("the game's outcome per cell:")
        for p in c["projectiles"]:
            for d in c["defenders"]:
                n = cell_name(p, d)
                tr = trace_path(td, n)
                s = os.path.join(tests_dir(g), n + ".txt")
                if os.path.exists(tr) and os.path.exists(s):
                    print(f"  {n:<44} {json.dumps(outcome(load(tr), fire_of(s)))}")
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("list", "gen", "record", "calibrate", "run"))
    ap.add_argument("game")
    ap.add_argument("-j", "--jobs", type=int, default=3)
    ap.add_argument("-b", "--build", default=os.path.join(ROOT, "build"))
    ap.add_argument("-o", "--out", default=os.path.join(TMP, "run"))
    ap.add_argument("-t", "--traces", help="the game's traces folder (default: $XR_TRACES/<game> or build-sim/<game>/xr)")
    ap.add_argument("--only", help="a regex on the scenario name")
    ap.add_argument("--calib", action="store_true", help="record: only the calibration scenarios")
    ap.add_argument("--force", action="store_true", help="record: again, into $XR_TRACES")
    ap.add_argument("--outcomes", action="store_true", help="list: the game's outcome of every recorded cell")
    ap.add_argument("--suite-lines", action="store_true", help="run: one PASS / FAIL line per cell (tools/suite.sh)")
    ap.add_argument("--keep", action="store_true", help="run: keep the sim traces of passing cells too")
    ap.add_argument("-q", "--quiet", action="store_true")
    ap.add_argument("-v", "--verbose", action="store_true")
    a = ap.parse_args()
    if a.traces and a.cmd != "run":
        os.environ["XR_TRACES"] = os.path.dirname(a.traces.rstrip("/"))
    return {"list": listing, "gen": gen, "record": record, "calibrate": calibrate, "run": run}[a.cmd](a.game, a)


if __name__ == "__main__":
    sys.exit(main())
