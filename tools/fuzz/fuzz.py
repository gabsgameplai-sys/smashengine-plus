#!/usr/bin/env python3
"""fuzz.py: run smfuzz over a game's roster in parallel and triage what it finds (docs/FUZZ.md).

    tools/fuzz/fuzz.py GAME [--fighters a,b] [--seeds N] [--budget 10m] [-j 8] [--out DIR] [--shrink-top K]
    tools/fuzz/fuzz.py GAME --replay SCRIPT [--shrink ORACLE:STATUS]
    tools/fuzz/fuzz.py --smoke GAME            (the ctest: one fighter, about 10 s, checks the tool, not the sim)
    tools/fuzz/fuzz.py --regress GAME          (the ctest: the fixed findings' replays in tools/fuzz/regress/GAME)
    tools/fuzz/fuzz.py GAME --regress-script SCRIPT   (the ctests of tests/fuzz/GAME/*.txt: a fixed finding stays fixed)
    tools/fuzz/fuzz.py GAME --inject ORACLE    (the ctest proving an oracle: smfuzz's test hook plants its case, it must be found)
    tools/fuzz/fuzz.py GAME --interact stage|char|item|all [--pairs N]     (the interaction families, docs/FUZZ.md section 8)
    tools/fuzz/fuzz.py all --cross [--interact F] [--pairs N] [--games a,b]   (mixed-game matches: every ordered pair of games)

Each (fighter, seed) is one smfuzz process: a match of the fighter against itself on a flat stage, its moves played
from recipes, the opponent a dummy, the CPU or a masher (by the seed). Findings are grouped by (oracle, status, what)
across fighters, filtered through tools/fuzz/known.toml, ranked, and the top ones shrunk to a short replay script.
The report (report.md, findings.jsonl, scripts/, repro/) goes to $SM_CACHE_DIR/pb_fuzz/reports/GAME (default
$SM_CACHE_DIR/pb_fuzz/reports/GAME), or --out.
"""
import argparse
import collections
import concurrent.futures as cf
import fnmatch
import json
import os
import re
import shutil
import statistics
import subprocess
import sys
import time

if sys.version_info < (3, 11):
    sys.exit("fuzz.py: needs Python 3.11+ (tomllib)")
import tomllib  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "dev"))
import smdev_lib as L  # noqa: E402

ROOT = L.ROOT
GAMES = L.GAMES
ULTX_DEFAULT = os.path.join(L.MAIN_CHECKOUT, "tools/import/ultimate/target/release/ultx")
REPORTS = os.path.join(L.CACHE_ROOT, "pb_fuzz", "reports")

# Most severe first: the order of the report.
SEVERITY = ["crash", "sanitizer", "hang", "nondeterminism", "rollback_desync", "nan", "hnh_dormant_hit", "hnh_dormant_holds", "hnh_holds_dormant",
            "hnh_slept_locked", "hnh_side_changed", "hnh_article_side", "hnh_swap_missed", "hnh_wake_hitbox", "special_stuck", "hit_insane", "cam_nan", "fx_nan", "softlock", "release_stuck", "frozen", "held_orphan",
            "xhold_bad", "floor_through", "wall_through", "ceil_through", "ground_no_floor", "ko_missed", "catch_orphan", "obj_owner_bad", "reflect_bad",
            "teleport", "stuck_invuln", "unseen_free", "bind_pose", "prop_missing", "frozen_air", "stuck_status", "lag_overrun", "facing_flip", "anim_snap",
            "cam_offscreen", "cam_stuck", "stuck_hitlag", "obj_orphan", "obj_off_blast", "fx_off_blast", "fx_stuck", "obj_stuck", "obj_long_lived",
            "fx_long_lived", "status_loop", "long_status", "motion_missing", "xg_kb_zero", "swap_starved", "hnh_dormant_article_hit", "unrealised_fx", "error"]
# Status classes (sm_split.h) a fighter may hold as long as it likes, or whose length the fuzzer itself decides.
LONG_OK = {"wait", "walk", "dash", "run", "squat", "shield", "fall", "fall_special", "ledge", "dead", "revive", "entry", "catch", "capture", "jump_air"}
# Lower confidence: listed after the main table (an item lying on the stage lives long by design; a status's length is
# compared only with the roster's).
INFO = ("obj_long_lived", "fx_long_lived", "long_status", "status_loop", "motion_missing", "xg_kb_zero", "unrealised_fx", "swap_starved",
        "hnh_dormant_article_hit")
# The missing-request audit's oracle (docs/FUZZ.md section 9): presentation only, reported, but the regression replays don't fail on it.
AUDIT_ORACLES = ("unrealised_fx",)
# A flat stage with drop-through platforms per game: fuzz.py's platform seeds play there (the platform recipes need one).
PLATFORM_STAGE = {"ssb64": "pupupu", "melee": "battle", "brawl": "BATTLEFIELD", "sm4sh": "BattleField_f", "ultimate": "battlefield"}
# Fighters whose state draws something from their opponent (Kirby's copy hats): they also meet other fighters of the roster.
MIXED_FIGHTERS = ("kirby",)
SMOKE_FIGHTER = {"ssb64": "mario", "melee": "fox", "brawl": "fox", "sm4sh": "fox", "ultimate": "fox"}
# The interaction families' smoke opponent (a fighter with a projectile and a reflector where the game has one).
SMOKE_OPP = {"ssb64": "fox", "melee": "falco", "brawl": "falco", "sm4sh": "mario", "ultimate": "falco"}
FAMILIES = ("stage", "char", "item", "all", "pickup", "xpath", "cycle", "moving", "hnh")
# The families of docs/FUZZ.md section 10. pickup and xpath are smfuzz's own (--interact); cycle and moving are matches
# fuzz.py sets up from the others (the stage cycle, --cycle; the stage family on moving stages with other games' fighters).
NEW_FAMILIES = ("pickup", "xpath", "cycle", "moving", "hnh")
# pickup: the games with an item spawner (MatchRules.items); Brawl and Ultimate have none yet (their fighters' own items are the
# item family's)
ITEM_GAMES = ("ssb64", "melee", "sm4sh")
# xpath: each game's fighters on the cross-game paths (xgamesim --hits / --defend's lists, docs/PORTING.md 9.3): the command
# grabs, the counters, reflectors and absorbers, the item and bomb throwers, the shooters; port 1 drawn from the other game's
XPATH_POOL = {
    "ssb64": "kirby yoshi captain fox mario ness link samus pikachu",
    "melee": "koopa ganon kirby yoshi captain mars emblem peach fox falco mario zelda ness link samus pikachu",
    "brawl": "diddy koopa ganon kirby dedede yoshi wario captain marth ike peach lucario fox falco wolf mario pit zelda ness lucas link snake samus pikachu",
    "sm4sh": "diddy koopa ganon kirby dedede yoshi wario captain marth ike lucina roy peach shulk gekkouga littlemac palutena kamui lucario fox falco mario pit "
             "zelda ness link samus pikachu",
    "ultimate": "diddy koopa ganon kirby dedede yoshi wario ridley gaogaen captain marth roy ike lucina peach shulk gekkouga littlemac palutena kamui jack lucario "
                "fox falco wolf mario pit zelda ness lucas link snake samus pikachu",
}
# moving: the stages with moving parts or gimmicks (smfuzz --list-stages names), each played by other games' fighters
MOVING_STAGES = {
    "ssb64": "castle jungle zebes yamabuki inishie sector hyrule yoster",
    "melee": "story izumi pstadium kongo pura corneria garden oldpupupu",
    "brawl": "PLANKTON GREENHILL STARFOX_GDIFF DXPSTADIUM_en STADIUM_en NORFAIR DOLPIC MANSION VILLAGE_00_en PICTCHAT_en MADEIN_en",
    "sm4sh": "Wufu DKReturns 64Jungle",
    "ultimate": "lylat yoshis_island kongofalls happytree saffron mk64 fountain smashville town norfair ps1 ps2 warioware jungle64 castle64 yoshis_story kalos",
}
# cycle: the stages a cycle draws from (flat, platformed and moving ones of every game)
CYCLE_STAGES = ["ssb64:pupupu", "ssb64:castle", "ssb64:sector", "melee:last", "melee:battle", "melee:story", "melee:izumi", "melee:pstadium",
                "brawl:FINAL", "brawl:BATTLEFIELD", "brawl:VILLAGE_00_en", "brawl:STARFOX_GDIFF", "brawl:PLANKTON", "brawl:GREENHILL",
                "sm4sh:End_f", "sm4sh:BattleField_f", "sm4sh:Wufu", "ultimate:fd", "ultimate:battlefield", "ultimate:smashville",
                "ultimate:lylat", "ultimate:kalos", "ultimate:ps2"]
IX_ORACLES = ("floor_through", "wall_through", "ceil_through", "ground_no_floor", "ko_missed", "hit_insane", "xg_kb_zero", "xhold_bad", "catch_orphan",
              "obj_owner_bad", "reflect_bad")
DEFAULT_STAGE = {"ssb64": "pupupu", "melee": "last", "brawl": "FINAL", "sm4sh": "End_f", "ultimate": "fd"}


def stages(game, bin_):
    """Every stage the match builder knows for the game (smfuzz --list-stages): the stage family plays them all."""
    try:
        r = subprocess.run([bin_, "--list-stages", game], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, timeout=30, env=env())
        return [ln.strip() for ln in r.stdout.splitlines() if ln.strip()]
    except (OSError, subprocess.TimeoutExpired):
        return [DEFAULT_STAGE[game]]


def mix(*xs):
    """A small deterministic hash (the pairs and stages a seed draws)."""
    h = 2166136261
    for x in xs:
        for ch in str(x):
            h = ((h ^ ord(ch)) * 16777619) & 0xFFFFFFFF
    return h


def interact_jobs(game, args, bin_, fighters):
    """The interaction family's matches of one game: each fighter, --seeds of them; char/item against an opponent drawn from
    the roster by the seed (pairs sampled, the same for the same seed), on the flat stage or the platform one; stage on each
    of the game's stages in turn."""
    jobs = []
    ros = roster(game)
    sts = stages(game, bin_)
    for f in fighters:
        for k in range(args.seeds):
            seed = args.seed + k
            opp = ros[mix(game, f, seed) % len(ros)] if args.interact != "stage" else None
            if args.interact in ("stage", "all"):
                st = sts[(mix(f) + k) % len(sts)]
            else:
                st = PLATFORM_STAGE.get(game) if k % 2 else None
            jobs.append((game, f, seed, opp, st))
    return jobs


CROSS_GAMES = ("ssb64", "melee", "brawl", "sm4sh", "ultimate")


def cross_jobs(args, bin_):
    """Mixed-game matches: every ordered pair (A, B) of different games, --pairs matches each: port 0 a fighter of A, port 1
    one of B (drawn by the seed), on a stage of A, of B or of a third game (the stage family: any game's stage)."""
    games = args.games.split(",") if args.games else list(CROSS_GAMES)
    ros = {g: roster(g) for g in games}
    sts = {g: stages(g, bin_) for g in CROSS_GAMES}
    jobs = []
    for a in games:
        for b in games:
            if a == b:
                continue
            for k in range(args.pairs):
                seed = args.seed + k
                h = mix(a, b, seed)
                fa = ros[a][h % len(ros[a])]
                fb = ros[b][(h >> 8) % len(ros[b])]
                if args.fighters:   # (--fighters narrows port 0's picks: GAME:KIND or KIND)
                    pick = [x.split(":")[-1] for x in args.fighters.split(",") if ":" not in x or x.split(":")[0] == a]
                    if not pick:
                        continue
                    fa = pick[h % len(pick)]
                if args.interact in ("stage", "all") or not args.interact:
                    sg = list(CROSS_GAMES)[(h >> 16) % len(CROSS_GAMES)]
                    st = f"{sg}:{sts[sg][(h >> 20) % len(sts[sg])]}"
                else:
                    sg = (a, b)[(h >> 16) & 1]
                    st = f"{sg}:{PLATFORM_STAGE[sg] if (h >> 17) & 1 else DEFAULT_STAGE[sg]}"
                jobs.append((a, fa, seed, f"{b}:{fb}", st))
    return jobs


def pool(game, names):
    ros = roster(game)
    return [f for f in names.split() if f in ros] or ros


def new_jobs(args, bin_):
    """The section 10 families' matches: (game, fighter, seed, opponent, stage, extra smfuzz arguments)."""
    games = args.games.split(",") if args.games else list(CROSS_GAMES)
    fam = args.interact
    jobs = []
    if fam == "pickup":
        for g in games:
            if g not in ITEM_GAMES:
                print(f"fuzz pickup: {g} has no item spawner (left out)")
                continue
            ros = roster(g) if not args.fighters else args.fighters.split(",")
            for f in ros:
                for k in range(args.seeds):
                    seed = args.seed + k
                    h = mix(g, f, seed)
                    opp = roster(g)[h % len(roster(g))]
                    st = PLATFORM_STAGE[g] if k % 2 else None
                    jobs.append((g, f, seed, opp, st, ["--interact", "pickup", "--items", str(3 + h % 3), "--passes", "2"]))
    elif fam == "xpath":
        for a in games:
            for b in games:
                if a == b:
                    continue
                pa, pb = pool(a, XPATH_POOL[a]), pool(b, XPATH_POOL[b])
                for k in range(args.pairs):
                    seed = args.seed + k
                    h = mix("xpath", a, b, seed)
                    sg = (a, b)[(h >> 16) & 1]
                    st = f"{sg}:{PLATFORM_STAGE[sg] if (h >> 17) & 1 else DEFAULT_STAGE[sg]}"
                    jobs.append((a, pa[h % len(pa)], seed, f"{b}:{pb[(h >> 8) % len(pb)]}", st, ["--interact", "xpath", "--passes", "2"]))
    elif fam == "moving":
        for sg in games:
            for st in MOVING_STAGES[sg].split():
                others = [g for g in games if g != sg] or [sg]
                for k in range(args.pairs):
                    seed = args.seed + k
                    h = mix("moving", sg, st, seed)
                    a = others[h % len(others)]
                    b = (others + [sg])[(h >> 4) % (len(others) + 1)]
                    ra, rb = roster(a), roster(b)
                    jobs.append((a, ra[(h >> 8) % len(ra)], seed, f"{b}:{rb[(h >> 16) % len(rb)]}", f"{sg}:{st}", ["--interact", "stage"]))
    elif fam == "hnh":
        jobs = hnh_jobs(args, bin_, games)
    elif fam == "cycle":
        n = args.pairs * 10
        for k in range(n):
            seed = args.seed + k
            h = mix("cycle", seed)
            a, b = games[h % len(games)], games[(h >> 3) % len(games)]
            ra, rb = roster(a), roster(b)
            pick = []
            for j in range(2 + (h >> 6) % 3):   # (3 .. 5 stages in the cycle)
                c = CYCLE_STAGES[mix("cycle", seed, j) % len(CYCLE_STAGES)]
                if c not in pick:
                    pick.append(c)
            every = 240 + (h >> 9) % 600
            defer = (0, 0, 40, 180)[(h >> 20) & 3]
            fam_args = (["--interact", "all"], ["--interact", "char"], [])[(h >> 22) % 3]
            extra = fam_args + ["--cycle", ",".join(pick[1:]), "--cycle-every", str(every), "--cycle-defer", str(defer)]
            jobs.append((a, ra[(h >> 8) % len(ra)], seed, f"{b}:{rb[(h >> 12) % len(rb)]}", pick[0], extra))
    return jobs


def hnh_roster(bin_, games):
    """Each game's fighters a Half n Half pair may have: the roster less the ones the select screen refuses (its own rule,
    smfuzz --hnh-refused: css_hnh_refuse, the fighters that bring bodies of their own and the games without split rules)."""
    names = [f"{g}:{k}" for g in games for k in roster(g)]
    try:
        r = subprocess.run([bin_, "--hnh-refused", ",".join(names)], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, timeout=60, env=env())
        refused = {ln.split("\t")[0] for ln in r.stdout.splitlines() if ln.strip()}
    except (OSError, subprocess.TimeoutExpired):
        refused = set()
    out = {g: [k for k in roster(g) if f"{g}:{k}" not in refused] for g in games}
    return {g: v for g, v in out.items() if v}


def hnh_jobs(args, bin_, games):
    """Half n Half matches (docs/FUZZ.md section 11): --pairs x 25 of them, each drawn from its seed: 2 to 4 players, each a pair
    of any two fighters of the games (one game's two, two games', or one fighter twice: a quarter, a half, a quarter), and two
    stages of any of the games (the same one twice a seventh of the time)."""
    ros = hnh_roster(bin_, games)
    gs = list(ros)
    sts = {g: stages(g, bin_) for g in gs}
    jobs = []
    for k in range(args.pairs * 25):
        seed = args.seed + k
        h = mix("hnh", seed)
        np_ = 2 + h % 3
        pairs = []
        for p in range(np_):
            hp = mix("hnh", seed, p)
            ga = gs[hp % len(gs)]
            fa = ros[ga][(hp >> 4) % len(ros[ga])]
            kind = (hp >> 12) % 4
            if kind == 0:   # the same fighter twice
                gb, fb = ga, fa
            elif kind == 1:   # two of one game
                gb, fb = ga, ros[ga][(hp >> 16) % len(ros[ga])]
            else:   # two games
                gb = gs[(hp >> 16) % len(gs)]
                fb = ros[gb][(hp >> 20) % len(ros[gb])]
            pairs.append(f"{ga}:{fa}+{gb}:{fb}")
        sa = gs[(h >> 4) % len(gs)]
        st1 = f"{sa}:{sts[sa][(h >> 8) % len(sts[sa])]}"
        if (h >> 16) % 7 == 0:
            st2 = st1
        else:
            sb = gs[(h >> 19) % len(gs)]
            st2 = f"{sb}:{sts[sb][(h >> 22) % len(sts[sb])]}"
        first = pairs[0].split("+")[0]
        g0, f0 = first.split(":", 1)
        extra = ["--hnh", ",".join(pairs), "--stage2", st2] + ([] if args.max_ticks else ["--max-ticks", "20000"])
        jobs.append((g0, f0, seed, None, st1, extra))
    return jobs


def env():
    e = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0")
    # a sanitizer build (docs/FUZZ.md): stop at the first report, no leak report at exit
    e.setdefault("UBSAN_OPTIONS", "halt_on_error=1:print_stacktrace=1")
    e.setdefault("ASAN_OPTIONS", "detect_leaks=0:abort_on_error=0")
    if "ULTX" not in e and os.path.exists(ULTX_DEFAULT):
        e["ULTX"] = ULTX_DEFAULT
    return e


def smfuzz_bin(args):
    if args.bin:
        return args.bin
    return L.tool("smfuzz")


def roster(game):
    with open(os.path.join(ROOT, "data/fighters.toml"), "rb") as f:
        m = tomllib.load(f)["fighter"]
    out = []
    partners = {e[game].get("partner") for e in m.values() if isinstance(e.get(game), dict)}
    for fid, e in m.items():
        g = e.get(game)
        if not isinstance(g, dict) or "kind" not in g:
            continue
        # forms are fuzzed as their own pick (Sheik, the Pokemon: the character select offers them); a partner isn't (Nana)
        if e.get("playable", True) is False or g["kind"] in partners or g.get("status") == "broken":
            continue
        if game == "brawl" and g["kind"] == "poketrainer":   # (his pick plays Squirtle, fuzzed as its own)
            continue
        if g["kind"] not in out:
            out.append(g["kind"])
    return out


def parse_budget(s):
    m = re.fullmatch(r"(\d+(?:\.\d+)?)\s*([smh]?)", s.strip())
    if not m:
        raise argparse.ArgumentTypeError(f"bad budget {s} (e.g. 90s, 10m, 1h)")
    return float(m.group(1)) * {"": 1, "s": 1, "m": 60, "h": 3600}[m.group(2)]


# --- running ------------------------------------------------------------------------------------------------

def run_one(bin_, game, fighter, seed, out, timeout, extra, opp=None, stage=None):
    cmd = [bin_, "--game", game, "--p", fighter, "--seed", str(seed), "--record-dir", os.path.join(out, "scripts")] + extra
    if opp:
        cmd += ["--opp", opp]
    if stage:
        cmd += ["--stage", stage]
    t0 = time.time()
    try:
        r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env=env(), stdin=subprocess.DEVNULL,
                           timeout=timeout)
        rc, so, se = r.returncode, r.stdout, r.stderr
    except subprocess.TimeoutExpired as ex:
        rc, so, se = "timeout", (ex.stdout or b"").decode() if isinstance(ex.stdout, bytes) else (ex.stdout or ""), ""
    lines = []
    for ln in so.splitlines():
        try:
            lines.append(json.loads(ln))
        except ValueError:
            pass
    return {"game": game, "fighter": fighter, "seed": seed, "rc": rc, "lines": lines, "stderr": L.safe_stderr(se)[-6000:],
            "wall": time.time() - t0, "cmd": cmd, "opp": opp, "stage": stage,
            "requests": [ln for ln in se.splitlines() if SM4SH_REQ.search(ln)] if game == "sm4sh" else []}


def failure_finding(res):
    """A crash, hang or tool error as a finding."""
    rc, err = res["rc"], res["stderr"]
    tick = None
    m = re.search(r"at tick (\d+)", err) or re.search(r"\(tick (\d+)", err)
    if m:
        tick = int(m.group(1))
    san = re.search(r"(ERROR: AddressSanitizer: [^\n]*|runtime error: [^\n]*)", err)
    if san and rc not in (0, 77):
        oracle, detail = "sanitizer", san.group(1)[:200]
        frames = re.findall(r"#\d+ 0x[0-9a-f]+ in (\S+) (\S+)", err)
        if frames:
            detail += " at " + "; ".join(f"{fn} {loc.split('/')[-1]}" for fn, loc in frames[:3])
        return {"type": "finding", "oracle": oracle, "game": res["game"], "p1": res["fighter"], "fighter": res["fighter"], "seed": res["seed"],
                "tick": tick, "status": -1, "status_name": "", "motion": -1, "what": "", "detail": detail}
    if rc == "timeout" or rc == 3:
        oracle, detail = "hang", "a tick took over 30 s" if rc == 3 else "the run exceeded its time limit"
    elif isinstance(rc, int) and rc < 0:
        oracle, detail = "crash", f"signal {-rc}"
    else:
        oracle, detail = "error", f"exit status {rc}"
    tail = [l for l in err.splitlines() if l.strip()][-3:]
    return {"type": "finding", "oracle": oracle, "game": res["game"], "p1": res["fighter"], "fighter": res["fighter"],
            "seed": res["seed"], "tick": tick, "status": -1, "status_name": "", "motion": -1, "what": "",
            "detail": detail + ("; " + " | ".join(tail) if tail else "")}


# --- triage ---------------------------------------------------------------------------------------------------

def load_known(path):
    if not path or not os.path.exists(path):
        return []
    with open(path, "rb") as f:
        return tomllib.load(f).get("known", [])


def known_match(k, f, game):
    def m(field, val):
        pat = k.get(field)
        return pat is None or fnmatch.fnmatchcase(str(val), str(pat))
    st_ok = k.get("status") is None or any(fnmatch.fnmatchcase(str(v), str(k["status"])) for v in (f.get("status_name"), f.get("status")))
    # (a mixed match names its fighters with their game, "brawl:snake": the entries of that game match the bare name)
    fname = str(f.get("fighter", ""))
    fi_ok = m("fighter", fname) or (":" in fname and m("fighter", fname.split(":", 1)[1]))
    return (m("game", game) and m("oracle", f["oracle"]) and fi_ok and st_ok and m("what", f.get("what", ""))
            and m("motion", f.get("motion", -1)))


BY_FIGHTER = ("obj_", "fx_", "motion_missing", "prop_")
NO_GROUPING_STATUS = ("cam_", "fx_", "unrealised_")   # (an effect's or the camera's finding, an unrealised request: not a fighter's status)


def status_family(game, f):
    """The name a status groups by. Ultimate's fighter statuses (0x1E0 on) are named by their motion's label in lower case
    (fuzz_adapt.c); one special's several motions (special_air_hi_start, special_hi_fall ...) fold into its family
    (special_hi*), so a cause that shows in several fighters' up specials is one row with all of them."""
    name = f.get("status_name") or ""
    if game == "ultimate" and name and name == name.lower() and (f.get("status") or 0) >= 0x1E0:
        m = re.match(r"special_(?:air_)?(n|s|hi|lw)(?:_|$)", name)
        if m:
            return f"special_{m.group(1)}*"
    return name


def group_key(f):
    """Findings of one cause share a key: the oracle and the status (by name when the game names it, so a shared status
    groups across the roster; a fighter's own unnamed status stays the fighter's). An object's, an effect's and a pose's
    findings group by fighter and what instead (the status is only what the fighter was doing then)."""
    if f["oracle"] in ("crash", "sanitizer", "hang", "error"):   # one cause: one report site, whoever hit it
        return (f["oracle"], "", "", re.sub(r"0x[0-9a-f]+", "", f.get("detail", ""))[:160])
    if f["oracle"].startswith(BY_FIGHTER):
        return (f["oracle"], "", f.get("fighter", ""), f.get("what", ""))
    if f["oracle"].startswith(NO_GROUPING_STATUS):
        return (f["oracle"], "", "", f.get("what", ""))
    name = status_family(f.get("game", ""), f)
    who = "" if name else f.get("fighter", "")
    return (f["oracle"], name or str(f.get("status", -1)), who, "")


def long_status(results, game):
    """Statuses held far longer by one fighter than by the rest of the roster (the longest stretch per fighter)."""
    per = collections.defaultdict(dict)   # status -> fighter -> max
    names = {}
    for r in results:
        for d in r["lines"]:
            if d.get("type") != "summary":
                continue
            for name, st, mx, n, cls, sname in d.get("status_max", []):
                if cls in LONG_OK or (game == "ultimate" and st >= 0x1E0):   # (a fighter's own status number means another move for each fighter)
                    continue
                names[st] = sname
                if mx > per[st].get(name, 0):
                    per[st][name] = mx
    out = []
    for st, by in per.items():
        if len(by) < 3:
            continue
        med = statistics.median(by.values())
        for name, mx in by.items():
            if mx >= max(600, 6 * med) and mx < 1200:   # (>= 1200: stuck_status reports it)
                out.append({"type": "finding", "oracle": "long_status", "game": game, "fighter": name, "status": st, "status_name": names.get(st, ""),
                            "motion": -1, "what": "", "seed": None, "tick": None,
                            "detail": f"longest stretch {mx} ticks; the roster's median for this status {med:.0f}"})
    return out


AFTERMATH = ("frozen_air", "stuck_status", "held_orphan", "status_loop", "long_status")


def cluster(findings, window=1500):
    """One incident often trips several oracles (a frozen throw: the thrower's softlock, the victim's stuck status, both
    frozen in the air): within one run, findings less than `window` ticks after a more severe one join it as `also`."""
    runs = collections.defaultdict(list)
    for f in findings:
        runs[(f.get("p1"), f.get("seed"))].append(f)
    out = []
    for fl in runs.values():
        fl.sort(key=lambda f: (f.get("tick") is None, f.get("tick") or 0))
        heads = []
        for f in fl:
            t = f.get("tick")
            sev = SEVERITY.index(f["oracle"]) if f["oracle"] in SEVERITY else len(SEVERITY)
            host = None
            if t is not None and f["oracle"] not in ("nondeterminism", "crash", "hang", "error"):
                for h in heads:
                    dt = t - h["tick"] if h.get("tick") is not None else -1
                    if 0 <= dt <= window and (f["oracle"] != h["oracle"] or dt <= 5):   # (the same oracle: both sides of one moment)
                        host = h
                        break
                    # a fighter that froze once in this run stays suspect: its later stuck states are filed under the first
                    if dt > window and f["oracle"] in AFTERMATH and h["oracle"] in ("softlock", "frozen") and h.get("fighter") == f.get("fighter"):
                        host = h
                        break
            if host is None:
                heads.append(f)
                continue
            hs = SEVERITY.index(host["oracle"]) if host["oracle"] in SEVERITY else len(SEVERITY)
            if sev < hs:   # the more severe one leads the incident
                f["also"] = host.get("also", []) + [f"{host['oracle']} {host.get('status_name') or host.get('status')}"]
                host.pop("also", None)
                heads[heads.index(host)] = f
            else:
                host.setdefault("also", []).append(f"{f['oracle']} {f.get('status_name') or f.get('status')}")
        out += heads
    return out


PER_FIGHTER = ("facing_flip", "anim_snap", "teleport")


def merge_by_fighter(groups, least=3):
    """One fighter's own cause often shows in many statuses (Brawl's Nana turning in every status she is in): rows of the same
    oracle seen on that one fighter alone in `least` statuses or more become one row naming them."""
    by = collections.defaultdict(list)
    for g in groups:
        if g["oracle"] in PER_FIGHTER and len(g["fighters"]) == 1:
            by[(g["oracle"], g["fighters"][0])].append(g)
    out = [g for g in groups if not (g["oracle"] in PER_FIGHTER and len(g["fighters"]) == 1 and len(by[(g["oracle"], g["fighters"][0])]) >= least)]
    for (oracle, who), gs in by.items():
        if len(gs) < least:
            continue
        gs.sort(key=lambda g: -g["count"])
        m = dict(gs[0])
        names = [g["status_name"] or str(g["status"]) for g in gs]
        m["status_name"] = f"{len(gs)} statuses: " + ", ".join(names[:6]) + (f" +{len(names) - 6}" if len(names) > 6 else "")
        m["motion"] = -1
        m["count"] = sum(g["count"] for g in gs)
        m["seeds"] = sum(g["seeds"] for g in gs)
        m["statuses"] = names
        out.append(m)
    return out


def rank(groups):
    def k(g):
        sev = SEVERITY.index(g["oracle"]) if g["oracle"] in SEVERITY else len(SEVERITY)
        sev += 100 if g["oracle"] in INFO else 0
        return (sev, -len(g["fighters"]), -g["count"])
    return sorted(groups, key=k)


def shrink(bin_, script, oracle, status, out_path, timeout=300):
    key = f"{oracle}:{status}"
    try:
        r = subprocess.run([bin_, "--replay", script, "--shrink", key, "--write", out_path], stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                           text=True, env=env(), timeout=timeout, stdin=subprocess.DEVNULL)
    except subprocess.TimeoutExpired:
        return None
    for ln in r.stdout.splitlines():
        try:
            d = json.loads(ln)
        except ValueError:
            continue
        if d.get("type") == "shrunk" and r.returncode == 0:
            return d
    return None


# --- the report -------------------------------------------------------------------------------------------------

def write_report(game, out, results, groups, known_hits, stats, coverage, args, bin_):
    rel_bin = os.path.relpath(bin_, ROOT) if bin_.startswith(ROOT) else bin_
    with open(os.path.join(out, "findings.jsonl"), "w") as f:
        for g in groups:
            f.write(json.dumps(g) + "\n")
    md = [f"# smfuzz report: {game}", ""]
    md.append(f"{stats['fighters']} fighters, {stats['matches']} matches, {stats['ticks']:,} ticks simulated in {stats['sim_secs']:.0f} s of sim "
              f"time ({stats['tps']:,.0f} ticks/s per process), {stats['wall']:.0f} s wall on {args.jobs} processes. "
              f"{len(groups)} groups of findings ({sum(g['count'] for g in groups)} occurrences); {known_hits} known (tools/fuzz/known.toml) left out.")
    if stats["skipped"]:
        md.append(f"Not run (budget or setup): {', '.join(stats['skipped'])}.")
    md += ["", "Each row is one cause as the fuzzer sees it (oracle and status; docs/FUZZ.md). `repro` replays the shortest script "
               "that still shows it: `smdev fuzz GAME --replay FILE` (or `smfuzz --replay FILE`).", ""]
    main = [g for g in groups if g["oracle"] not in INFO]
    info = [g for g in groups if g["oracle"] in INFO]
    for title, rows, base in (("", main, 0), ("## Lower confidence", info, len(main))):
        if title:
            if not rows:
                continue
            md += ["", title, "", "Long-lived objects, long statuses, status loops and missing clips (SSB64, Smash 4): often by design; read before filing.", ""]
        md.append("| # | oracle | status | fighters | count | detail | repro |")
        md.append("|---|---|---|---|---|---|---|")
        write_rows(md, rows, base)
    md += ["", "## Repro commands", ""]
    for i, g in enumerate(main[: args.shrink_top * 3]):
        rep = g.get("repro") or g.get("script")
        if rep:
            md.append(f"{i + 1}. `{rel_bin} --replay {rep}`" + (f" (shrunk: {g['shrunk']['kept']} input ticks left)" if g.get("shrunk") else ""))
        elif g.get("cmd"):
            md.append(f"{i + 1}. `{' '.join(g['cmd'])}`")
    if coverage:
        md += ["", "## Coverage gaps", "", "Recipes whose input never changed the fighter's status in any seed (an unimplemented move, or one "
               "the game doesn't have: SSB64 has no C-stick smash, Melee one taunt, SSB64 and Melee no footstool; the fighter's own items "
               "need a special that makes one):", ""]
        for rec, fs in sorted(coverage.items()):
            md.append(f"- {rec}: {', '.join(sorted(fs))}")
    with open(os.path.join(out, "report.md"), "w") as f:
        f.write("\n".join(md) + "\n")


def write_rows(md, rows, base):
    for i, g in enumerate(rows):
        i += base
        fs = ", ".join(sorted(g["fighters"])[:8]) + (f" +{len(g['fighters']) - 8}" if len(g["fighters"]) > 8 else "")
        if g["oracle"].startswith(BY_FIGHTER):
            ss = g.get("statuses", [])
            st = (g["what"] + ": " if g["what"] else "") + ", ".join(ss[:6]) + (f" +{len(ss) - 6}" if len(ss) > 6 else "")
        else:
            st = g["status_name"] or str(g["status"])
            if g.get("motion") not in (None, -1):
                st += f" (motion {g['motion']})"
        rep = g.get("repro") or g.get("script") or (" ".join(g["cmd"]) if g.get("cmd") else "")
        det = g['detail'][:140] + (f" (with: {'; '.join(g['also'])})" if g.get("also") else "")
        md.append(f"| {i + 1} | {g['oracle']} | {st} | {fs} | {g['count']} | {det.replace('|', '/')} | `{os.path.basename(rep) if rep else ''}` |")


# --- main -------------------------------------------------------------------------------------------------------

def fuzz_game(game, args):
    bin_ = smfuzz_bin(args)
    label = ("cross" if args.cross else game) + (f"-{args.interact}" if args.interact else "")
    if args.interact in NEW_FAMILIES:
        label = ("all" if game in ("all", "cross") else game) + f"-{args.interact}"
    if args.interact == "hnh":
        label = "hnh"
    out = args.out or os.path.join(REPORTS, label)
    if os.path.isdir(os.path.join(out, "scripts")):
        shutil.rmtree(os.path.join(out, "scripts"))
    if os.path.isdir(os.path.join(out, "repro")):
        shutil.rmtree(os.path.join(out, "repro"))
    os.makedirs(os.path.join(out, "scripts"), exist_ok=True)
    os.makedirs(os.path.join(out, "repro"), exist_ok=True)
    new = args.interact in NEW_FAMILIES
    fighters = args.fighters.split(",") if args.fighters and not args.cross else ([] if args.cross or new else roster(game))
    if new:
        jobs = new_jobs(args, bin_)
        fighters = sorted({f"{j[0]}:{j[1]}" for j in jobs})
    elif args.cross:
        jobs = cross_jobs(args, bin_)
        fighters = sorted({f"{j[0]}:{j[1]}" for j in jobs})
    elif args.interact:
        jobs = interact_jobs(game, args, bin_, fighters)
    else:
        jobs = [(game, f, args.seed + k, None, None) for k in range(args.seeds) for f in fighters]
        # the platform seeds (seeds 50 on, on a stage with drop-through platforms: the platform recipes) and the mixed
        # matches (seeds 100 on: a fighter whose state draws from its opponent, against others of the roster)
        if game in PLATFORM_STAGE:
            jobs += [(game, f, 50 + k, None, PLATFORM_STAGE[game]) for k in range(args.platform_seeds) for f in fighters]
        others = [f for f in roster(game) if f not in MIXED_FIGHTERS]
        for f in fighters:
            if f in MIXED_FIGHTERS and others:
                jobs += [(game, f, 100 + k, others[(k * 7 + len(f)) % len(others)], None) for k in range(args.mixed)]
    extra = []
    if args.interact and not new:
        extra += ["--interact", args.interact]
    if args.max_ticks:
        extra += ["--max-ticks", str(args.max_ticks)]
    if args.no_determinism:
        extra += ["--no-determinism"]
    if args.passes > 1:
        extra += ["--passes", str(args.passes)]
    t0 = time.time()
    deadline = t0 + args.budget if args.budget else None
    results, skipped = [], []
    print(f"fuzz {label}: {len(jobs)} matches ({len(fighters)} fighters) on {args.jobs} processes -> {out}", flush=True)
    with cf.ThreadPoolExecutor(max_workers=args.jobs) as ex:
        futs = {}
        it = iter(jobs)
        def submit():
            for jg, f, s, o, st, *more in it:
                if deadline and time.time() > deadline:
                    skipped.append(f"{f}#{s}")
                    continue
                futs[ex.submit(run_one, bin_, jg, f, s, out, args.timeout, extra + (more[0] if more else []), o, st)] = (f, s)
                return True
            return False
        for _ in range(args.jobs):
            submit()
        while futs:
            done, _ = cf.wait(list(futs), return_when=cf.FIRST_COMPLETED)
            for d in done:
                futs.pop(d)
                r = d.result()
                results.append(r)
                n = sum(1 for x in r["lines"] if x.get("type") == "finding")
                if not args.quiet:
                    vs = f" vs {r['opp']}" if r.get("opp") else ""
                    at = f" on {r['stage']}" if r.get("stage") else ""
                    print(f"  {r['game'] + ':' if args.cross or new else ''}{r['fighter']:<16} seed {r['seed']:<3}{vs}{at} rc {r['rc']} {r['wall']:5.1f} s  {n} findings", flush=True)
                submit()
    wall = time.time() - t0
    # gather
    findings, scripts = [], {}
    ticks = 0
    sim_secs = 0.0
    counts = collections.Counter()
    extras = collections.Counter()   # (what met what, the cycle's swaps, the items made and held: the section 10 families' summary)
    no_effect = collections.defaultdict(lambda: collections.defaultdict(lambda: [0, 0]))
    for ri, r in enumerate(results):
        for d in r["lines"]:
            if d.get("type") == "script":
                scripts[ri] = d["path"]
            elif d.get("type") == "summary":
                ticks += d["ticks"]
                sim_secs += d["secs"]
                for key in ("hits", "xhits", "grabs", "reflects"):
                    extras[key] += d.get(key, 0)
                if "cycle" in d:
                    extras["swaps"] += d["cycle"][0]
                    extras["forced"] += d["cycle"][1]
                if "items" in d:
                    extras["items"] += d["items"][0]
                    extras["held"] += d["items"][1]
                for k, v in d.get("counts", {}).items():
                    counts[(r["fighter"], d["seed"], k)] = v
                for rec, (runs, eff, skip) in d.get("recipes", {}).items():
                    no_effect[r["fighter"]][rec][0] += runs - skip
                    no_effect[r["fighter"]][rec][1] += eff
        fl = [d for d in r["lines"] if d.get("type") == "finding"]
        for d in fl:
            if d.get("fighter") in (None, "", "-"):   # (an object whose owner is gone: filed under the run's fighter)
                d["fighter"] = r["fighter"]
            d["cmd"] = r["cmd"]
            d["_run"] = ri
            findings.append(d)
        if r["rc"] not in (0, 77):
            ff = failure_finding(r)
            ff["cmd"] = r["cmd"]
            ff["_run"] = ri
            findings.append(ff)
        if r["rc"] == 77:
            skipped.append(f"{r['fighter']} (no game data)")
    findings = cluster(findings)
    findings += long_status(results, game)
    coverage = collections.defaultdict(set)
    for f, recs in no_effect.items():
        for rec, (runs, eff) in recs.items():
            if runs and not eff:
                coverage[rec].add(f)
    # known issues out, then group
    # (an entry marked open = true is a bug still open: kept out of the regression tests only, so it stays in this report)
    known = [k for k in load_known(args.known) if not k.get("open")]
    kept, known_hits = [], 0
    for f in findings:
        if any(known_match(k, f, f.get("game") or game) for k in known):
            known_hits += 1
        else:
            kept.append(f)
    groups = {}
    for f in kept:
        k = group_key(f)
        g = groups.get(k)
        if not g:
            g = groups[k] = {"oracle": f["oracle"], "game": f.get("game") or game, "status": f.get("status", -1), "status_name": status_family(f.get("game") or game, f),
                             "what": f.get("what", ""), "motion": f.get("motion", -1), "fighters": [], "count": 0, "seeds": 0,
                             "detail": f.get("detail", ""), "first": f, "cmd": f.get("cmd"),
                             "p1": f.get("p1"), "seed1": f.get("seed"), "tick1": f.get("tick"), "port1": f.get("port")}
        if f.get("fighter") not in g["fighters"]:
            g["fighters"].append(f.get("fighter"))
        sn = f.get("status_name") or str(f.get("status", -1))
        if sn not in g.setdefault("statuses", []):
            g["statuses"].append(sn)
        g["seeds"] += 1
        g["count"] += 1
        for a in f.get("also", []):
            if a not in g.setdefault("also", []) and len(g["also"]) < 6:
                g["also"].append(a)
    groups = rank(merge_by_fighter(list(groups.values())))
    # the top ones: a replay script, shrunk (in parallel)
    todo = []
    for g in groups[: args.shrink_top * 3]:
        f = g["first"]
        sp = scripts.get(f.get("_run"))
        if not sp:
            continue
        g["script"] = sp
        if len(todo) >= args.shrink_top or g["oracle"] in ("nondeterminism", "long_status", "crash", "hang", "error"):
            continue
        st = "*" if g["oracle"].startswith("obj_") or f.get("status", -1) == -1 else f.get("status", -1)
        rp = os.path.join(out, "repro", f"{len(todo) + 1:02d}_{g['oracle']}_{str(f.get('fighter')).replace('/', '_')}.txt")
        todo.append((g, sp, st, rp))
    with cf.ThreadPoolExecutor(max_workers=args.jobs) as ex:
        for (g, sp, st, rp), d in zip(todo, ex.map(lambda x: shrink(bin_, x[1], x[0]["oracle"], x[2], x[3]), todo)):
            if d:
                g["repro"], g["shrunk"] = rp, d
    for g in groups:
        g.pop("first", None)
    if args.interact in NEW_FAMILIES:
        print(f"fuzz {label}: " + ", ".join(f"{k} {v:,}" for k, v in sorted(extras.items())))
    stats = {"fighters": len(fighters), "matches": len(results), "ticks": ticks, "sim_secs": sim_secs, "tps": ticks / sim_secs if sim_secs else 0,
             "wall": wall, "skipped": skipped}
    write_report(label, out, results, groups, known_hits, stats, coverage, args, bin_)
    print(f"fuzz {label}: {len(results)} matches, {ticks:,} ticks, {ticks / sim_secs if sim_secs else 0:,.0f} ticks/s per process, "
          f"{wall:.0f} s wall; {len(groups)} groups ({known_hits} known left out) -> {os.path.join(out, 'report.md')}")
    for i, g in enumerate(groups[:args.show]):
        st = g["status_name"] or g["status"]
        if g["oracle"].startswith(BY_FIGHTER):
            st = f"{g['what']} [{len(g.get('statuses', []))} statuses]"
        print(f"  {i + 1:>2}. {g['oracle']:<15} {str(st):<24} x{g['count']:<4} {', '.join(sorted(g['fighters'])[:5])}"
              f"{' +' + str(len(g['fighters']) - 5) if len(g['fighters']) > 5 else ''}  {g['detail'][:90]}")
    return groups, stats


def regress_expect_none(game, args):
    """The fixed findings' ctest: every tests/GAME/fuzz/*.txt is a finding's input script (cut a little past the tick it fired at) with one or
    more '# expect-none ORACLE:STATUS' lines; its replay must not show any of them again (STATUS a number or a name, '*' any)."""
    bin_ = smfuzz_bin(args)
    folder = os.path.join(os.path.dirname(os.path.dirname(HERE)), "tests", game, "fuzz")
    scripts = sorted(f for f in os.listdir(folder) if f.endswith(".txt")) if os.path.isdir(folder) else []
    if not scripts:
        print(f"fuzz regress {game}: no scripts")
        return 0

    def one(name):
        path = os.path.join(folder, name)
        want, reach = [], []
        for line in open(path):
            if line.startswith("# expect-none"):
                want += [w.split(":", 1) for w in line.split()[2:]]
            elif line.startswith("# expect-status"):   # FIGHTER:STATUS[:N]: the replay enters that status at least N times (default 1)
                for w in line.split()[2:]:
                    p = w.split(":")
                    reach.append((p[0], p[1], int(p[2]) if len(p) > 2 else 1))
        r = subprocess.run([bin_, "--replay", path], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env=env(), timeout=600)
        if r.returncode == 77:
            return name, 77, ""
        if r.returncode:
            return name, 1, f"rc {r.returncode}: {L.safe_stderr(r.stderr)[-300:]}"
        hits = []
        for l in r.stdout.splitlines():
            if not l.startswith('{"type":"finding"'):
                continue
            d = json.loads(l)
            for o, s in want:
                if d["oracle"] == o and (s == "*" or s == str(d.get("status")) or s == d.get("status_name")):
                    hits.append(f"{o}:{d.get('status_name') or d.get('status')} at {d['tick']} ({d['fighter']})")
        sums = [json.loads(l) for l in r.stdout.splitlines() if l.startswith('{"type":"summary"')]
        smax = sums[0].get("status_max", []) if sums else []
        for f, s, n in reach:   # status_max rows: [fighter, status, longest stretch, stretches, class, name]
            got = sum(row[3] for row in smax if row[0] == f and (s == str(row[1]) or s == row[5]))
            if got < n:
                hits.append(f"{f} entered {s} {got} times (expected {n} or more)")
        return name, 1 if hits else 0, "; ".join(hits)

    with cf.ThreadPoolExecutor(max_workers=max(1, args.jobs)) as ex:
        res = list(ex.map(one, scripts))
    if all(rc == 77 for _, rc, _ in res):
        print(f"fuzz regress {game}: SKIP (no game data)")
        return 77
    bad = [(n, why) for n, rc, why in res if rc == 1]
    for n, why in bad:
        print(f"fuzz regress {game}: FAIL {n}: {why}")
    print(f"fuzz regress {game}: {len(res) - len(bad)} of {len(res)} scripts clean")
    return 1 if bad else 0


def smoke(game, args):
    """The ctest: a short run of one fighter must finish cleanly, simulate ticks, emit its summary and replay. Findings in
    the sim don't fail it (they are the tool's output); a crash or hang in the tool does."""
    bin_ = smfuzz_bin(args)
    out = os.path.join("/tmp/smashengine/fuzz_smoke", game)
    os.makedirs(out, exist_ok=True)
    f = SMOKE_FIGHTER[game]
    if args.interact == "hnh":
        return smoke_hnh(args, bin_, out)
    if args.interact in NEW_FAMILIES:
        return smoke_new(game, args, bin_, out)
    if args.interact or args.cross:
        return smoke_interact(game, args, bin_, out)
    r = run_one(bin_, game, f, 1, out, 120, ["--max-ticks", "3000", "--opp-mode", "cpu"])
    if r["rc"] == 77:
        print(f"fuzz smoke {game}: SKIP (no game data)")
        return 77
    sums = [d for d in r["lines"] if d.get("type") == "summary"]
    if r["rc"] != 0 or not sums or sums[0]["ticks"] < 1000:
        print(f"fuzz smoke {game}: FAIL rc {r['rc']}: {r['stderr'][-600:]}")
        return 1
    # the replay path: record a script on purpose and play it back
    sp = os.path.join(out, "smoke.txt")
    cmd = [bin_, "--game", game, "--p", f, "--seed", "1", "--max-ticks", "600", "--opp-mode", "dummy", "--no-determinism", "--record", sp]
    a = subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True, env=env(), timeout=120)
    b = subprocess.run([bin_, "--replay", sp], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env=env(), timeout=120)
    rsum = [json.loads(l) for l in b.stdout.splitlines() if l.startswith('{"type":"summary"')]
    if a.returncode or b.returncode or not rsum or rsum[0]["ticks"] != 600:
        print(f"fuzz smoke {game}: FAIL: record/replay (rc {a.returncode}/{b.returncode}): {L.safe_stderr(a.stderr + b.stderr)[-600:]}")
        return 1
    print(f"fuzz smoke {game}: ok ({sums[0]['ticks']} ticks in {sums[0]['secs']:.2f} s, {sums[0]['findings']} findings, "
          f"determinism {'ok' if sums[0]['nondeterminism'] < 0 else 'DIFFERS at tick %d' % sums[0]['nondeterminism']})")
    return 0


def smoke_interact(game, args, bin_, out):
    """The interaction families' ctest: a short run of the family (against SMOKE_OPP, or with --cross against the next game's
    fighter on a third game's stage) must finish, simulate, have the two fighters meet (hits), replay its recorded script to
    the same length, and replay deterministically (the determinism check on)."""
    fam = args.interact or "all"
    f, opp, stage = SMOKE_FIGHTER[game], SMOKE_OPP[game], None
    if args.cross:
        i = CROSS_GAMES.index(game)
        og, sg = CROSS_GAMES[(i + 1) % len(CROSS_GAMES)], CROSS_GAMES[(i + 2) % len(CROSS_GAMES)]
        opp, stage = f"{og}:{SMOKE_OPP[og]}", f"{sg}:{PLATFORM_STAGE[sg]}"
    if fam == "stage" and not args.cross:
        stage = PLATFORM_STAGE[game]
    tag = f"{fam}{'_cross' if args.cross else ''}"
    r = run_one(bin_, game, f, 1, out, 300, ["--max-ticks", "4000", "--interact", fam], opp, stage)
    if r["rc"] == 77:
        print(f"fuzz smoke {game} {tag}: SKIP (no game data)")
        return 77
    sums = [d for d in r["lines"] if d.get("type") == "summary"]
    if r["rc"] != 0 or not sums or sums[0]["ticks"] < 1500:
        print(f"fuzz smoke {game} {tag}: FAIL rc {r['rc']}: {r['stderr'][-600:]}")
        return 1
    sm = sums[0]
    sp = os.path.join(out, f"smoke_{tag}.txt")
    cmd = [bin_, "--game", game, "--p", f, "--opp", opp, "--seed", "1", "--max-ticks", "900", "--interact", fam, "--no-determinism", "--record", sp]
    if stage:
        cmd += ["--stage", stage]
    a = subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True, env=env(), timeout=300)
    b = subprocess.run([bin_, "--replay", sp], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env=env(), timeout=300)
    rsum = [json.loads(l) for l in b.stdout.splitlines() if l.startswith('{"type":"summary"')]
    if a.returncode or b.returncode or not rsum or rsum[0]["ticks"] != 900 or rsum[0].get("family") != fam:
        print(f"fuzz smoke {game} {tag}: FAIL: record/replay (rc {a.returncode}/{b.returncode}): {L.safe_stderr(a.stderr + b.stderr)[-600:]}")
        return 1
    if sm["nondeterminism"] >= 0:
        print(f"fuzz smoke {game} {tag}: FAIL: the replay differs at tick {sm['nondeterminism']}")
        return 1
    if fam != "stage" and sm.get("hits", 0) == 0:
        print(f"fuzz smoke {game} {tag}: FAIL: the fighters never met (no hit in {sm['ticks']} ticks)")
        return 1
    print(f"fuzz smoke {game} {tag}: ok ({sm['ticks']} ticks in {sm['secs']:.2f} s, {sm.get('hits')} hits ({sm.get('xhits')} across games), "
          f"{sm['findings']} findings)")
    return 0


# The section 10 families' smoke runs (the ctests fuzz_new_*): (port 0, port 1, stage, smfuzz arguments, what the summary must show)
SMOKE_NEW = {
    "pickup": ("fox", "falco", None, ["--interact", "pickup", "--items", "5"], "items"),
    "xpath": ("marth", "brawl:falco", "brawl:BATTLEFIELD", ["--interact", "xpath"], "xhits"),
    "cycle": ("fox", "ssb64:mario", "melee:battle", ["--interact", "char", "--cycle", "ssb64:pupupu,brawl:BATTLEFIELD", "--cycle-every", "300",
                                                    "--cycle-defer", "40"], "cycle"),
    "moving": ("fox", "ssb64:mario", "brawl:PLANKTON", ["--interact", "stage"], None),
}


def smoke_new(game, args, bin_, out):
    """A section 10 family's ctest (Melee's fighters): a short run must finish with the determinism check on and its replay differing
    nowhere, show what the family is for (items made and held, hits across games, stage swaps), and replay its recorded script."""
    fam = args.interact
    f, opp, stage, fx, need = SMOKE_NEW[fam]
    r = run_one(bin_, game, f, 1, out, 300, ["--max-ticks", "4000"] + fx, opp, stage)
    if r["rc"] == 77:
        print(f"fuzz smoke {fam}: SKIP (no game data)")
        return 77
    sums = [d for d in r["lines"] if d.get("type") == "summary"]
    if r["rc"] != 0 or not sums or sums[0]["ticks"] < 1500:
        print(f"fuzz smoke {fam}: FAIL rc {r['rc']}: {r['stderr'][-600:]}")
        return 1
    sm = sums[0]
    if sm["nondeterminism"] >= 0:
        print(f"fuzz smoke {fam}: FAIL: the replay differs at tick {sm['nondeterminism']}")
        return 1
    shown = {"items": (sm.get("items") or [0, 0])[1], "xhits": sm.get("xhits", 0), "cycle": (sm.get("cycle") or [0, 0])[0]}
    if need and not shown[need]:
        print(f"fuzz smoke {fam}: FAIL: no {need} in {sm['ticks']} ticks ({sm.get('items')}, {sm.get('xhits')} xhits, {sm.get('cycle')})")
        return 1
    sp = os.path.join(out, f"smoke_new_{fam}.txt")
    cmd = [bin_, "--game", game, "--p", f, "--opp", opp, "--seed", "1", "--max-ticks", "900", "--no-determinism", "--record", sp] + fx
    if stage:
        cmd += ["--stage", stage]
    a = subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True, env=env(), timeout=300)
    b = subprocess.run([bin_, "--replay", sp], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env=env(), timeout=300)
    rsum = [json.loads(l) for l in b.stdout.splitlines() if l.startswith('{"type":"summary"')]
    if a.returncode or b.returncode or not rsum or rsum[0]["ticks"] != 900:
        print(f"fuzz smoke {fam}: FAIL: record/replay (rc {a.returncode}/{b.returncode}): {L.safe_stderr(a.stderr + b.stderr)[-600:]}")
        return 1
    print(f"fuzz smoke {fam}: ok ({sm['ticks']} ticks in {sm['secs']:.2f} s, {sm.get('hits')} hits ({sm.get('xhits')} across games), items "
          f"{sm.get('items')}, swaps {sm.get('cycle')}, {sm['findings']} findings)")
    return 0


# Half n Half's smoke match: three players (a command grabber and a grab-special across games, one fighter twice, one game's two),
# Melee's Final Destination | Ultimate's
SMOKE_HNH = ("melee:koopa+ultimate:ganon,brawl:kirby+brawl:kirby,ssb64:mario+ssb64:fox", "melee:last", "ultimate:fd")


def smoke_hnh(args, bin_, out):
    """Half n Half's ctest (fuzz_new_hnh): a short match of the family must finish with its rollback and determinism checks clean,
    the players meeting (hits, grabs) and swapping between their halves, and replay its recorded script."""
    spec, st1, st2 = SMOKE_HNH
    fx = ["--hnh", spec, "--stage2", st2]
    r = run_one(bin_, "melee", "koopa", 1, out, 300, ["--max-ticks", "10000"] + fx, None, st1)
    if r["rc"] == 77:
        print("fuzz smoke hnh: SKIP (no game data)")
        return 77
    sums = [d for d in r["lines"] if d.get("type") == "summary"]
    if r["rc"] != 0 or not sums or sums[0]["ticks"] < 1500:
        print(f"fuzz smoke hnh: FAIL rc {r['rc']}: {r['stderr'][-600:]}")
        return 1
    sm = sums[0]
    hn = sm.get("hnh") or {}
    rb = hn.get("rollback") or [0, 0]
    if sm["nondeterminism"] >= 0 or rb[1]:
        print(f"fuzz smoke hnh: FAIL: the replay differs (tick {sm['nondeterminism']}) or a rollback did ({rb[1]} of {rb[0]})")
        return 1
    if not sm.get("hits") or not sum(hn.get("swaps", [])) or not rb[0] or not hn.get("rounds"):
        print(f"fuzz smoke hnh: FAIL: {sm.get('hits')} hits, swaps {hn.get('swaps')}, {rb[0]} rollback checks, {hn.get('rounds')} rounds in {sm['ticks']} ticks")
        return 1
    sp = os.path.join(out, "smoke_hnh.txt")
    cmd = [bin_, "--seed", "1", "--max-ticks", "900", "--no-determinism", "--record", sp, "--stage", st1] + fx
    a = subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True, env=env(), timeout=300)
    b = subprocess.run([bin_, "--replay", sp], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env=env(), timeout=300)
    rsum = [json.loads(l) for l in b.stdout.splitlines() if l.startswith('{"type":"summary"')]
    if a.returncode or b.returncode or not rsum or rsum[0]["ticks"] != 900 or rsum[0].get("hnh", {}).get("spec") != spec:
        print(f"fuzz smoke hnh: FAIL: record/replay (rc {a.returncode}/{b.returncode}): {L.safe_stderr(a.stderr + b.stderr)[-600:]}")
        return 1
    print(f"fuzz smoke hnh: ok ({sm['ticks']} ticks in {sm['secs']:.2f} s, {hn.get('rounds')} rounds, {sm.get('hits')} hits ({sm.get('xhits')} across), "
          f"{sm.get('grabs')} grabs, swaps {hn.get('swaps')}, {rb[0]} rollbacks, {sm['findings']} findings)")
    return 0


# --- the Half n Half spawn sweep (docs/FUZZ.md section 11, "The spawn sweep") ----------------------------------------------

SPAWN_CHECKS = ("spawn_out", "spawn_nofloor", "entry_ko", "launched", "respawn_out", "respawn_nofloor", "respawn_ko", "load_fail")
# The ctest's sample (fuzz_hnh_spawn): the playtest's halves (2026-12-23: Hanenbow, Miiverse, Smash 4 Battlefield against
# Melee's, PictoChat), the stages whose start points the halves cut (Peach's Castle, Sector Z, Delfino, Green Hill Zone) and an
# accepted one (Poke Floats: its known.toml entries must keep matching)
SPAWN_SAMPLE = ("brawl:PLANKTON,sm4sh:end/Miiverse,sm4sh:BattleField_f,brawl:PICTCHAT_en,ssb64:castle,ssb64:sector,brawl:DOLPIC,"
                "brawl:GREENHILL,melee:pura")


def hnh_spawn(args):
    """Every stage of the games as each half against a reference stage (and on both halves with --self), four idle players a
    match: the checks each player fails (smfuzz --hnh-spawn), the matrix by check, known.toml's oracle "hnh_spawn" entries left
    out (what = the stage, status = the check). Exit 1 on any other with --expect-clean; 77 without the game data."""
    bin_ = smfuzz_bin(args)
    games = "all" if args.game == "all" else args.game
    extra = ["--self"] if not args.smoke else []
    if args.smoke:
        extra += ["--only", SPAWN_SAMPLE]
        games = "all"
    jobs = max(1, args.jobs)
    procs = [subprocess.Popen([bin_, "--hnh-spawn", games, "--shard", f"{i}/{jobs}"] + extra, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                              env=env()) for i in range(jobs)]
    outs = [p.communicate(timeout=args.timeout) for p in procs]
    if any(p.returncode == 77 for p in procs):
        print("fuzz hnh spawn: SKIP (no game data)")
        return 77
    if any(p.returncode not in (0, 1) for p in procs):
        print("fuzz hnh spawn: FAIL: " + " ".join(f"rc {p.returncode}: {L.safe_stderr(o[1])[-300:]}" for p, o in zip(procs, outs) if p.returncode not in (0, 1)))
        return 1
    known = load_known(args.known)
    rows, npairs, by_check, open_rows, known_n = [], 0, {c: set() for c in SPAWN_CHECKS}, [], 0
    for out, _ in outs:
        pair = None
        for ln in out.splitlines():
            m = re.match(r"pair (\S+) \| (\S+)\s+(.*)", ln)
            if m:
                pair = (m.group(1), m.group(2))
                npairs += 1
                continue
            m = re.match(r"\s+p(\d) side (\d) .*?:((?: [a-z_]+)+)\s*(.*)", ln)
            if not m or not pair:
                continue
            stage = pair[int(m.group(2))]
            for c in m.group(3).split():
                if c not in SPAWN_CHECKS:
                    continue
                f = {"oracle": "hnh_spawn", "status": c, "what": stage, "fighter": ""}
                if any(known_match(k, f, stage.split(":", 1)[0]) for k in known):
                    known_n += 1
                    continue
                by_check[c].add(stage)
                open_rows.append(f"{pair[0]} | {pair[1]} p{m.group(1)} {c} {m.group(4)}")
    print(f"fuzz hnh spawn: {npairs} matches, {len(open_rows)} failing checks open, {known_n} known (known.toml)")
    for c in SPAWN_CHECKS:
        if by_check[c]:
            print(f"  {c:16s} {len(by_check[c]):3d} stages: {' '.join(sorted(by_check[c]))}")
    for r in open_rows[:args.show]:
        print("   ", r)
    return 1 if (args.expect_clean or args.smoke) and open_rows else 0


def inject(game, args):
    """An oracle's proof (a ctest): smfuzz --inject ORACLE plants what the oracle looks for (fx_stuck: an effect drawn in one
    place far from the fighters; fx_off_blast: one past the blast zone); a short run must report it, and only through that
    oracle's own code path."""
    bin_ = smfuzz_bin(args)
    f = SMOKE_FIGHTER[game]
    cmd = [bin_, "--game", game, "--p", f, "--seed", "1", "--max-ticks", "2400", "--opp-mode", "dummy", "--no-determinism", "--inject", args.inject]
    if args.inject in IX_ORACLES:   # (the interaction oracles are on with a family)
        cmd += ["--interact", args.interact or "char"]
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env=env(), timeout=300, stdin=subprocess.DEVNULL)
    if r.returncode == 77:
        print(f"fuzz inject {game} {args.inject}: SKIP (no game data)")
        return 77
    hits = [json.loads(l) for l in r.stdout.splitlines() if l.startswith('{"type":"finding"') and json.loads(l)["oracle"] == args.inject]
    if r.returncode or not hits:
        print(f"fuzz inject {game} {args.inject}: FAIL rc {r.returncode}, {len(hits)} findings: {L.safe_stderr(r.stderr)[-400:]}")
        return 1
    print(f"fuzz inject {game} {args.inject}: ok (tick {hits[0]['tick']}: {hits[0]['detail'][:100]})")
    return 0


def regress(game, args):
    """The fixed findings' replays (tools/fuzz/regress/GAME/*.txt, a ctest): each script names, in a '# regress: until T, expect no
    ORACLE[:STATUS]' line, the oracle it once tripped; replayed to tick T it must not trip it again."""
    bin_ = smfuzz_bin(args)
    d = os.path.join(HERE, "regress", game)
    files = sorted(f for f in os.listdir(d) if f.endswith(".txt")) if os.path.isdir(d) else []
    bad = 0
    for f in files:
        path = os.path.join(d, f)
        m = re.search(r"^# regress: until (\d+), expect no ([a-z_]+)(?::(\S+))?", open(path).read(), re.M)
        if not m:
            print(f"fuzz regress {game}: {f}: no '# regress:' line")
            bad += 1
            continue
        # (nondeterminism: the replay runs a second Sim without the probes in lockstep, SMFUZZ_LOCKSTEP, and its first differing byte fails it)
        lock = m.group(2) == "nondeterminism"
        r = subprocess.run([bin_, "--replay", path, "--until", m.group(1)], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                           env=dict(env(), SMFUZZ_LOCKSTEP="1") if lock else env(), timeout=args.timeout)
        if lock and "lockstep:" in r.stderr:
            bad += 1
            print(f"fuzz regress {game}: FAIL {f}: " + [l for l in r.stderr.splitlines() if "lockstep:" in l][0])
            continue
        if r.returncode == 77:
            print(f"fuzz regress {game}: SKIP (no game data)")
            return 77
        hits = [d for d in (json.loads(l) for l in r.stdout.splitlines() if l.startswith('{"type":"finding"'))
                if d["oracle"] == m.group(2) and (m.group(3) is None or str(d["status"]) == m.group(3) or d.get("status_name") == m.group(3))]
        if r.returncode or hits:
            bad += 1
            print(f"fuzz regress {game}: FAIL {f}: rc {r.returncode}" + (f", {hits[0]['oracle']} {hits[0].get('status_name') or hits[0]['status']} "
                  f"{hits[0]['fighter']} at {hits[0]['tick']}: {hits[0]['detail']}" if hits else ""))
        else:
            print(f"fuzz regress {game}: ok {f}")
    return 1 if bad else 0


def regress_script(script, args):
    """A regression ctest (tests/fuzz/GAME/*.txt): a fixed finding's script must replay with no finding at all, the lower
    confidence oracles' included (a motion_missing there is a clip that went missing again), but tools/fuzz/known.toml's."""
    name = os.path.basename(script)
    r = subprocess.run([smfuzz_bin(args), "--replay", script], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, env=env(),
                       timeout=args.timeout)
    if r.returncode == 77:
        print(f"fuzz regress {name}: SKIP (no game data)")
        return 77
    lines = [json.loads(l) for l in r.stdout.splitlines() if l.startswith("{")]
    sums = [d for d in lines if d.get("type") == "summary"]
    if r.returncode or not sums:
        print(f"fuzz regress {name}: FAIL rc {r.returncode}: {L.safe_stderr(r.stderr)[-600:]}")
        return 1
    known = load_known(args.known)
    bad = [d for d in lines if d.get("type") == "finding" and d["oracle"] not in AUDIT_ORACLES and not any(known_match(k, d, d.get("game", "")) for k in known)]
    for d in bad:
        print(f"fuzz regress {name}: {d['oracle']} {d.get('fighter', '')} {d.get('status_name') or d.get('status')} tick {d.get('tick')}: "
              f"{d.get('detail', '')}")
    print(f"fuzz regress {name}: {'FAIL' if bad else 'ok'} ({sums[0]['ticks']} ticks)")
    return 1 if bad else 0


# --- the missing-request audit (docs/FUZZ.md section 9) ---------------------------------------------------------------

AUDIT_CLASSES = ("unbound", "unresolved", "unrealised")
# A game script's call the audit counts by name (class "requested") is handled when the sources name it: as a quoted string
# (crc("macros::FLASH"), a command table) or by its CRC-32 constant (ult_sound.c's C_* values).
ULT_SRC = os.path.join(ROOT, "engine", "games", "ultimate")


def _ult_sources():
    text = []
    for fn in sorted(os.listdir(ULT_SRC)):
        # (ult_acmd.c's class table names every family to sort it, not to handle it; the audit's own files name what they count)
        if fn.endswith((".c", ".h", ".inc")) and fn not in ("ult_acmd.c", "ult_audit.c", "ult_audit.h"):
            with open(os.path.join(ULT_SRC, fn), errors="replace") as f:
                text.append(f.read())
    return "\n".join(text)


def _labels():
    out = {}
    for path in (os.path.join(ROOT, "data", "ParamLabels.csv"),):
        if os.path.exists(path):
            with open(path, errors="replace") as f:
                for ln in f:
                    h, _, name = ln.strip().partition(",")
                    if h.startswith("0x") and name:
                        out[int(h, 16)] = name
    return out


def _article_names():
    """FIGHTER_<KIND>_GENERATE_ARTICLE_<NAME> by (kind, id), from the lua constants the engine reads (cache/ultimate/labels/lua_const.rs)."""
    out = {}
    path = os.path.join(L.CACHE_ROOT, "ultimate", "labels", "lua_const.rs")
    if os.path.exists(path):
        with open(path, errors="replace") as f:
            for ln in f:
                m = re.match(r"\s*FIGHTER_([A-Z0-9]+)_GENERATE_ARTICLE_([A-Z0-9_]+):\s*0x([0-9a-fA-F]+)", ln)
                if m and m.group(2) != "NUM":
                    out[(m.group(1).lower(), int(m.group(3), 16))] = m.group(2).lower()
    return out


def audit_what(cat, cls, name):
    """The row's key, the same text as the unrealised_fx oracle's `what` (known.toml entries match either)."""
    return f"{cat} {cls} {name}"


# Smash 4's audit (docs/FUZZ.md section 9.1): the MSC's warn-once lines name what nothing handled -- a native no bindings file
# answers (sm4sh_msc_sys.c `not bound`, with the fighter's status) and an article the fighter's data doesn't define
# (sm4sh_weapon.c `isn't loaded`). The module decides the category: 0x1C the effect requests (EffectModule), 0x1E the sound
# requests (SoundModule), 0x20 the articles; everything else a gameplay native.
SM4SH_REQ = re.compile(r"^sm4sh msc .*not bound|^sm4sh: .* article -?\d+ isn't loaded")
SM4SH_NATIVE = re.compile(r"^sm4sh msc (\S+): sys 0x([0-9a-f]+) selector 0x([0-9a-f]+) \((\d+) args\) not bound(?: \(status 0x([0-9a-f]+)\))?")
SM4SH_ARTICLE = re.compile(r"^sm4sh: (\S+)'s article (-?\d+) isn't loaded")
SM4SH_MODULE = {0x1C: "effect", 0x1E: "sound", 0x20: "article"}


SM4SH_AUDIT_SMOKE = ("dedede", "mario", "cloud", "littlemac", "peach", "luigi")   # (the smoke's fighters: they called most of the wide table)


def sm4sh_wide_natives():
    """(sys id, selector) of every case of the roster-wide table (sm4sh_msc_sys_wide.c and s47's wide subset)."""
    out = set()
    d = os.path.join(ROOT, "engine/games/sm4sh")
    txt = open(os.path.join(d, "sm4sh_msc_sys_wide.c")).read()
    s47 = open(os.path.join(d, "sm4sh_msc_sys_s47.c")).read()
    m = re.search(r"bool sm4sh_msc_sys_s47_wide\(.*?\n}\n", s47, re.S)
    for body in (txt, m.group(0) if m else ""):
        for a, b in re.findall(r"case SYS\((0x[0-9A-Fa-f]+),\s*(0x[0-9A-Fa-f]+|\d+)\)", body):
            out.add((int(a, 16), int(b, 0)))
    return out


def audit_sm4sh(args):
    """Smash 4: the roster's unbound natives and undefined articles, by the fighters that reached each (stderr's warn-once lines)."""
    game = "sm4sh"
    bin_ = smfuzz_bin(args)
    out = args.out or os.path.join(L.CACHE_ROOT, "pb_miss_audit", game)
    if args.smoke:
        out = "/tmp/smashengine/fuzz_smoke/audit_sm4sh"
    os.makedirs(os.path.join(out, "scripts"), exist_ok=True)
    fighters = list(SM4SH_AUDIT_SMOKE) if args.smoke else args.fighters.split(",") if args.fighters else roster(game)
    seeds = 1 if args.smoke else args.audit_seeds
    jobs = [(f, args.seed + k) for k in range(seeds) for f in fighters]
    extra = ["--no-determinism"]
    if args.max_ticks:
        extra += ["--max-ticks", str(args.max_ticks)]
    print(f"fuzz audit {game}: {len(jobs)} matches ({len(fighters)} fighters) on {args.jobs} processes -> {out}", flush=True)
    t0 = time.time()
    results = []
    with cf.ThreadPoolExecutor(max_workers=args.jobs) as ex:
        for r in ex.map(lambda j: run_one(bin_, game, j[0], j[1], out, args.timeout, extra), jobs):
            results.append(r)
    if any(r["rc"] == 77 for r in results):
        print(f"fuzz audit {game}: SKIP (no game data)")
        return 77
    rows = {}
    ticks = 0
    for r in results:
        ticks += sum(d.get("ticks", 0) for d in r["lines"] if d.get("type") == "summary")
        for ln in r["requests"]:
            m = SM4SH_NATIVE.match(ln)
            if m:
                sid, sel = int(m.group(2), 16), int(m.group(3), 16)
                key = ("native", SM4SH_MODULE.get(sid, "gameplay"), "sys 0x%02x selector 0x%x" % (sid, sel))
                st = m.group(5)
            else:
                m = SM4SH_ARTICLE.match(ln)
                if not m:
                    continue
                key = ("article", "article", "%s article %s" % (m.group(1), m.group(2)))
                st = None
            g = rows.setdefault(key, {"kind": key[0], "cat": key[1], "name": key[2], "fighters": set(), "statuses": set(), "runs": 0})
            g["fighters"].add(r["fighter"])
            g["runs"] += 1
            if st:
                g["statuses"].add("%s:0x%s" % (r["fighter"], st))
    ranked = sorted(rows.values(), key=lambda g: (-len(g["fighters"]), g["cat"], g["name"]))
    with open(os.path.join(out, "audit.jsonl"), "w") as f:
        for g in ranked:
            f.write(json.dumps({k: sorted(v) if isinstance(v, set) else v for k, v in g.items()}) + "\n")
    cats = collections.Counter(g["cat"] for g in ranked)
    md = ["# Smash 4 missing-request audit\n",
          f"{len(jobs)} matches ({len(fighters)} fighters x {seeds} seeds), {ticks} ticks, {time.time() - t0:.0f} s. "
          f"Causes: {len(ranked)} ({', '.join(f'{c} {n}' for c, n in sorted(cats.items()))}). A cause counts once per run "
          f"(the engine warns once per match). research/sm4sh/natives_runtime.md says what is known of each native.\n",
          "| # | category | cause | fighters | runs | statuses (fighter:status) |", "|---|---|---|---|---|---|"]
    for i, g in enumerate(ranked[:args.audit_rows], 1):
        md.append(f"| {i} | {g['cat']} | {g['name']} | {len(g['fighters'])}: {', '.join(sorted(g['fighters']))[:120]} | {g['runs']} | "
                  f"{', '.join(sorted(g['statuses']))[:120]} |")
    with open(os.path.join(out, "audit.md"), "w") as f:
        f.write("\n".join(md) + "\n")
    if args.doc:
        with open(args.doc, "w") as f:
            f.write("\n".join(md) + "\n")
    if args.smoke:   # (the ctest: no native the roster-wide table binds shows up unbound again on the fighters that needed it)
        bound = sm4sh_wide_natives()
        back = [g["name"] for g in ranked if g["kind"] == "native" and tuple(int(v, 16) for v in g["name"].split()[1::2]) in bound]
        ok = all(r["rc"] == 0 for r in results) and bound and not back
        print(f"fuzz audit {game}: {'ok' if ok else 'FAIL'} ({len(ranked)} causes, {len(bound)} natives in the wide table"
              + (f"; unbound again: {', '.join(back)}" if back else "") + ")")
        return 0 if ok else 1
    print(f"fuzz audit {game}: {len(ranked)} causes ({dict(cats)}) -> {out}/audit.md")
    return 0


def audit(game, args):
    """Every fighter's recipes with the missing-request audit on (smfuzz --audit): each effect, sound, article and visual
    request classified and summed per cause (the name asked for), ranked by the fighters it touches."""
    if game == "sm4sh":
        return audit_sm4sh(args)
    if game != "ultimate":
        print(f"fuzz audit {game}: the audit is Ultimate's (ult_audit.h) and Smash 4's (the MSC's unbound natives)")
        return 2
    bin_ = smfuzz_bin(args)
    if args.smoke:   # (the ctest: one fighter, a short run; the audit must classify something realised and something unbound)
        os.makedirs("/tmp/smashengine/fuzz_smoke/audit/scripts", exist_ok=True)
        r = run_one(bin_, game, SMOKE_FIGHTER[game], 1, "/tmp/smashengine/fuzz_smoke/audit", 240, ["--audit", "--no-determinism", "--max-ticks", "4000"])
        if r["rc"] == 77:
            print(f"fuzz audit {game}: SKIP (no game data)")
            return 77
        cls = collections.Counter(d["cls"] for d in r["lines"] if d.get("type") == "audit")
        ok = r["rc"] == 0 and cls["realised"] > 0 and cls["unbound"] + cls["requested"] > 0
        print(f"fuzz audit {game}: {'ok' if ok else 'FAIL'} (rc {r['rc']}, keys by class {dict(cls)})" + ("" if ok else f": {r['stderr'][-400:]}"))
        return 0 if ok else 1
    out = args.out or os.path.join(L.CACHE_ROOT, "pb_miss_audit", game)
    os.makedirs(os.path.join(out, "scripts"), exist_ok=True)
    fighters = args.fighters.split(",") if args.fighters else roster(game)
    jobs = [(f, args.seed + k) for k in range(args.audit_seeds) for f in fighters]
    extra = ["--audit", "--no-determinism"] + (["--max-ticks", str(args.max_ticks)] if args.max_ticks else [])
    print(f"fuzz audit {game}: {len(jobs)} matches ({len(fighters)} fighters) on {args.jobs} processes -> {out}", flush=True)
    t0 = time.time()
    results = []
    raw = os.path.join(out, "raw.jsonl")   # every run's lines, so --audit-reuse can classify them again (a changed known.toml, the source check)
    if args.audit_reuse and os.path.exists(raw):
        with open(raw) as f:
            results = [json.loads(ln) for ln in f]
    else:
        with cf.ThreadPoolExecutor(max_workers=args.jobs) as ex:
            for r in ex.map(lambda j: run_one(bin_, game, j[0], j[1], out, args.timeout, extra), jobs):
                results.append(r)
                if not args.quiet:
                    n = sum(1 for d in r["lines"] if d.get("type") == "audit")
                    print(f"  {r['fighter']:<16} seed {r['seed']:<3} rc {r['rc']} {r['wall']:5.1f} s  {n} keys", flush=True)
        with open(raw, "w") as f:
            for r in results:
                f.write(json.dumps({"fighter": r["fighter"], "seed": r["seed"], "rc": r["rc"], "lines": r["lines"]}) + "\n")
    src = _ult_sources()
    labels = _labels()
    arts = _article_names()
    known = [k for k in load_known(args.known) if k.get("oracle") in (None, "unrealised_fx", "*")]
    bound_cache = {}

    def bound(name):
        if name not in bound_cache:
            import zlib
            crc = "0x%08X" % zlib.crc32(name.encode())
            bound_cache[name] = f'"{name}"' in src or crc.lower() in src.lower()
        return bound_cache[name]

    def nice(d):
        """The cause's display name and its class after the offline decisions."""
        cls, name, h = d["cls"], d["name"], int(d["hash"], 16)
        if cls == "requested":
            cls = "realised" if bound(name) else "unbound"
        if name.startswith("article:"):
            _, fk, aid = name.split(":")[:3]
            an = arts.get((fk, int(aid)))
            name = f"{fk} article {an or aid}"
        if not name:
            name = labels.get(h, d["hash"])
        elif cls == "unresolved" or (h and d["site"].startswith("lua") and cls != "unbound"):
            name = f"{name} {labels.get(h, d['hash'])}"
        return cls, name

    rows = {}
    per_fighter = collections.defaultdict(collections.Counter)
    totals = collections.Counter()
    ticks = 0
    for r in results:
        for d in r["lines"]:
            if d.get("type") == "summary":
                ticks += d["ticks"]
            if d.get("type") != "audit":
                continue
            cls, name = nice(d)
            totals[(d["cat"], cls)] += d["count"]
            who = d["fighter"] or r["fighter"]
            per_fighter[who][cls] += d["count"]
            if cls not in AUDIT_CLASSES:
                continue
            key = (d["cat"], cls, name)
            g = rows.setdefault(key, {"cat": d["cat"], "cls": cls, "name": name, "fighters": set(), "moves": set(), "count": 0, "sites": set()})
            g["fighters"].add(who)
            mv = d.get("motion")
            st = d.get("status") or 0
            g["moves"].add((who, labels.get(int(mv, 16), mv) if mv else f"weapon kind {st >> 16}" if st >= 0x10000 else f"status {st}"))
            g["count"] += d["count"]
            g["sites"].add(d["site"])
    # the weapons made whose own effect and sound scripts (effect_<motion>, sound_<motion> of the agent <fighter>_<article>) exist in the extracted ACMD:
    # the engine loads a weapon's game scripts only, so these never run (ult_vfx.c's weapon table stands in for a few weapons' effects by hand)
    acmd_dir = os.path.join(L.CACHE_ROOT, "ultimate", "acmd")
    made = collections.defaultdict(set)
    for r in results:
        for d in r["lines"]:
            if d.get("type") == "audit" and d["cat"] == "article" and d["cls"] == "realised" and d["name"].count(":") >= 3:
                _, fk, _, agent = d["name"].split(":")[:4]
                made[(fk, agent)].add(d["fighter"] or r["fighter"])
    counts = {}
    for (fk, agent), who in sorted(made.items()):
        if fk not in counts:
            counts[fk] = collections.Counter()
            path = os.path.join(acmd_dir, f"{fk}.acmd")
            if os.path.exists(path):
                with open(path, errors="replace") as f:
                    for ln in f:
                        if ln.startswith("script "):
                            p = ln.split()
                            if len(p) >= 5:
                                counts[fk][(p[1], p[4])] += 1
        for cat in ("effect", "sound"):
            n = counts[fk].get((cat, agent), 0)
            if n:
                key = (cat, "unrealised", f"{agent} {cat} scripts")
                rows[key] = {"cat": cat, "cls": "unrealised", "name": f"{agent} {cat} scripts", "fighters": set(who), "moves": {(w, f"{n} scripts") for w in who},
                             "count": n, "sites": {f"acmd:weapon-{cat}"}}
    by_design, open_rows = [], []
    for g in rows.values():
        f = {"oracle": "unrealised_fx", "fighter": sorted(g["fighters"])[0], "what": audit_what(g["cat"], g["cls"], g["name"]), "status": -1}
        hit = next((k for k in known if k.get("oracle") == "unrealised_fx" and k.get("game") in (None, game)
                    and fnmatch.fnmatchcase(f["what"], str(k.get("what", "*")))), None)
        (by_design if hit else open_rows).append((g, hit))
    key = lambda x: (-len(x[0]["fighters"]), -len(x[0]["moves"]), -x[0]["count"])
    open_rows.sort(key=key)
    by_design.sort(key=key)
    with open(os.path.join(out, "audit.jsonl"), "w") as f:
        for g, hit in open_rows + by_design:
            f.write(json.dumps({**g, "fighters": sorted(g["fighters"]), "moves": sorted(map(list, g["moves"])), "sites": sorted(g["sites"]),
                                "known": hit.get("reason") if hit else None}) + "\n")
    md = audit_markdown(game, open_rows, by_design, totals, per_fighter, len(results), ticks, time.time() - t0, args)
    with open(os.path.join(out, "audit.md"), "w") as f:
        f.write(md)
    if args.doc:
        with open(args.doc, "w") as f:
            f.write(md)
    print(f"fuzz audit {game}: {len(results)} matches, {ticks:,} ticks, {time.time() - t0:.0f} s; {len(open_rows)} open causes, "
          f"{len(by_design)} by design -> {os.path.join(out, 'audit.md')}")
    for i, (g, _) in enumerate([x for x in open_rows if x[0]["sites"] != {"vfx:emitter"}][:args.show]):
        print(f"  {i + 1:>2}. {g['cat']:<7} {g['cls']:<10} {g['name'][:60]:<60} {len(g['fighters']):>3} fighters {len(g['moves']):>4} moves x{g['count']}")
    return 0


def audit_markdown(game, open_rows, by_design, totals, per_fighter, matches, ticks, wall, args):
    def fl(g, n=8):
        fs = sorted(g["fighters"])
        return ", ".join(fs[:n]) + (f" +{len(fs) - n}" if len(fs) > n else "")

    def mv(g, n=3):
        ms = sorted({m for _, m in g["moves"]})
        return ", ".join(ms[:n]) + (f" +{len(ms) - n}" if len(ms) > n else "")
    md = [f"# Missing-request audit: {game}", "",
          f"*Generated by `tools/dev/smdev.py fuzz {game} --audit` (docs/FUZZ.md section 9): {matches} matches, {ticks:,} ticks, {wall:.0f} s.*", "",
          "Every effect, sound, article and visual-module request the game's own scripts and status code made while each fighter played "
          "its recipes, classified by what became of it: **unbound** (nothing handles the call: a script command no reader takes, a native "
          "bound to a no-op or missing), **unresolved** (handled, but its asset is not in the data as loaded), **unrealised** (resolved, but "
          "nothing reached the draw list: an effect set that drew nothing, or one emitter of a drawn set). Ranked by the fighters a cause "
          "touches, then its moves. By-design rows (tools/fuzz/known.toml, oracle `unrealised_fx`) are listed after.", "",
          "| class | effect | sound | article | visual | native |", "|---|---|---|---|---|---|"]
    for cls in ("realised",) + AUDIT_CLASSES + ("by_design",):
        md.append(f"| {cls} | " + " | ".join(str(totals.get((c, cls), 0)) for c in ("effect", "sound", "article", "visual", "native")) + " |")
    reqs = [x for x in open_rows if x[0]["sites"] != {"vfx:emitter"}]
    ems = [x for x in open_rows if x[0]["sites"] == {"vfx:emitter"}]
    for title, rows, note in (("## Open causes", reqs, ""),
                              ("## Partly drawn effect sets", ems, "One emitter (`SET/emitter`) of a set that drew, never drawing while its set did: the "
                               "emitter kinds ult_vfx.c doesn't draw yet (meshes, ribbons, child emitters; divergence ult.vfx.partial), or "
                               "a model the set names.")):
        md += ["", title, ""] + ([note, ""] if note else []) + ["| # | category | class | cause | fighters | moves | count | site |",
                                                               "|---|---|---|---|---|---|---|---|"]
        for i, (g, _) in enumerate(rows[:args.audit_rows]):
            md.append(f"| {i + 1} | {g['cat']} | {g['cls']} | `{g['name']}` | {len(g['fighters'])}: {fl(g)} | {len(g['moves'])}: {mv(g)} | {g['count']} | "
                      f"{', '.join(sorted(g['sites']))} |")
        if len(rows) > args.audit_rows:
            md.append(f"\n({len(rows) - args.audit_rows} more in audit.jsonl.)")
    if by_design:
        md += ["", "## By design (known.toml)", "", "| category | class | cause | fighters | reason |", "|---|---|---|---|---|"]
        for g, hit in by_design[:60]:
            md.append(f"| {g['cat']} | {g['cls']} | `{g['name']}` | {len(g['fighters'])} | {hit.get('reason', '')} |")
    md += ["", "## Per fighter", "", "| fighter | realised | unbound | unresolved | unrealised |", "|---|---|---|---|---|"]
    for who in sorted(per_fighter):
        c = per_fighter[who]
        md.append(f"| {who} | {c['realised']} | {c['unbound']} | {c['unresolved']} | {c['unrealised']} |")
    return "\n".join(md) + "\n"


def main():
    ap = argparse.ArgumentParser(prog="fuzz.py", description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("game", choices=GAMES + ("all",))
    ap.add_argument("--fighters", help="comma-separated kinds (default: the game's roster in data/fighters.toml)")
    ap.add_argument("--seeds", type=int, default=3, help="seeds per fighter (default 3: a dummy, the CPU and a masher)")
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--platform-seeds", type=int, default=1, help="extra seeds per fighter on a stage with platforms (default 1)")
    ap.add_argument("--mixed", type=int, default=3, help="extra matches against other fighters for Kirby (copy hats; default 3)")
    ap.add_argument("--budget", type=parse_budget, help="stop starting runs after this long (90s, 10m)")
    ap.add_argument("-j", "--jobs", type=int, default=8, help="processes at once (default 8)")
    ap.add_argument("--passes", type=int, default=1, help="times through the recipe list per match")
    ap.add_argument("--max-ticks", type=int)
    ap.add_argument("--no-determinism", action="store_true")
    ap.add_argument("--timeout", type=int, default=900, help="seconds per run before it counts as a hang")
    ap.add_argument("--out", help="report folder (default $SM_CACHE_DIR/pb_fuzz/reports/GAME)")
    ap.add_argument("--known", default=os.path.join(HERE, "known.toml"))
    ap.add_argument("--shrink-top", type=int, default=6, help="shrink this many of the top groups to short repro scripts")
    ap.add_argument("--show", type=int, default=15)
    ap.add_argument("--bin", help="the smfuzz binary (default: the build tree's, tools/dev/smdev_lib.py)")
    ap.add_argument("--replay", help="replay a script (smfuzz --replay) instead of fuzzing")
    ap.add_argument("--shrink", help="with --replay: ORACLE:STATUS to shrink toward")
    ap.add_argument("--smoke", action="store_true", help="the ctest smoke run")
    ap.add_argument("--expect-clean", action="store_true",
                    help="with --replay: fail (1) if the script still shows a finding (the ctest of a fixed finding's repro, tests/fuzz/)")
    ap.add_argument("--regress", action="store_true", help="replay tools/fuzz/regress/GAME (the fixed findings, a ctest)")
    ap.add_argument("--regress-script", help="the regression ctest: replay this script, fail on any finding (tests/fuzz/GAME/*.txt)")
    ap.add_argument("--regress-expect-none", action="store_true", help="replay tests/GAME/fuzz/*.txt: each must not show the findings its '# expect-none' lines name")
    ap.add_argument("--inject", help="the ctest proving an oracle: plant its case (smfuzz --inject) and expect the finding")
    ap.add_argument("-q", "--quiet", action="store_true")
    ap.add_argument("--interact", choices=FAMILIES, help="the interaction families (docs/FUZZ.md section 8): stage, char, item or all")
    ap.add_argument("--cross", action="store_true", help="mixed-game matches: every ordered pair of games (GAME: all, or the pairs' first game)")
    ap.add_argument("--pairs", type=int, default=4, help="--cross: matches per ordered pair of games (default 4)")
    ap.add_argument("--games", help="--cross: the games paired (default all five)")
    ap.add_argument("--hnh-spawn", action="store_true", help="the Half n Half spawn sweep (docs/FUZZ.md section 11): every stage of GAME (or all) as each half; "
                    "with --smoke the ctest's sample")
    ap.add_argument("--audit", action="store_true", help="Ultimate: the missing-request audit (docs/FUZZ.md section 9) instead of the oracles' report")
    ap.add_argument("--audit-seeds", type=int, default=2, help="--audit: seeds per fighter (default 2: the CPU and a masher)")
    ap.add_argument("--audit-rows", type=int, default=60, help="--audit: rows of the ranked table")
    ap.add_argument("--audit-reuse", action="store_true", help="--audit: classify the last run's lines again (OUT/raw.jsonl) instead of running")
    ap.add_argument("--doc", help="--audit: also write the ranked table to this file (e.g. a Markdown file)")
    args = ap.parse_args()
    if args.hnh_spawn:
        return hnh_spawn(args)
    if args.audit:
        return audit(args.game, args)
    if args.smoke:
        return smoke(args.game, args)
    if args.inject:
        return inject(args.game, args)
    if args.regress:
        return regress(args.game, args)
    if args.regress_script:
        return regress_script(args.regress_script, args)
    if args.regress_expect_none:
        return regress_expect_none(args.game, args)
    if args.replay:
        cmd = [smfuzz_bin(args), "--replay", args.replay]
        if args.shrink:
            cmd += ["--shrink", args.shrink, "--write", os.path.splitext(args.replay)[0] + ".min.txt"]
        if args.expect_clean and not args.shrink:
            r = subprocess.run(cmd, env=env(), stdout=subprocess.PIPE, universal_newlines=True)
            known = load_known(args.known)   # (known.toml's, the open ones included, as for --regress-script)
            found = [ln for ln in r.stdout.splitlines() if ln.startswith('{"type":"finding"') and json.loads(ln)["oracle"] not in AUDIT_ORACLES
                     and not any(known_match(k, json.loads(ln), json.loads(ln).get("game", "")) for k in known)]
            for ln in found:
                print(ln)
            if r.returncode:
                return r.returncode   # (77: no game data, a skip)
            print("%s: %s" % (args.replay, "%d finding(s)" % len(found) if found else "clean"))
            return 1 if found else 0
        return subprocess.run(cmd, env=env()).returncode
    if args.interact in NEW_FAMILIES and not args.smoke:
        if args.game != "all" and not args.games and args.interact != "hnh":
            args.games = args.game if args.interact in ("pickup", "moving") else ",".join(dict.fromkeys([args.game] + list(CROSS_GAMES)))
        fuzz_game(args.game, args)
        return 0
    if args.cross:
        if args.game != "all" and not args.games:
            args.games = ",".join(dict.fromkeys([args.game] + list(CROSS_GAMES)))
        fuzz_game("cross", args)
        return 0
    games = GAMES if args.game == "all" else (args.game,)
    for g in games:
        fuzz_game(g, args)
    return 0


if __name__ == "__main__":
    sys.exit(main())
