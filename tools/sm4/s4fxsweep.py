#!/usr/bin/env python3
"""s4fxsweep: the Smash 4 FX sweep, an every-move effects audit (docs/porting/fx-sweep.md).

For every move of every fighter (ground normals, smashes, aerials, specials on the ground and in the air, grab and the four
throws, the taunts) one scenario: the fighter dashes to a stand-off from an idle Fox (a dummy) on Final Destination and does the
move once. Each scenario runs
  - in Cemu at normal speed with the probe's effect log (probes/cemu/run_probe.py --fxlog: every request the game's effect
    module takes, who asked, and every effect-manager slot's start and end), which also records the trace;
  - in our sim on that trace (sm4shsim_fx --fx-sweep: the effects layer played headless, each request and each instance's life,
    draw and attachment, plus --sfx-out for the sound side);
and the two are diffed per request (effect id, tick, owner, joint, offset, rotation, size, follow or placed, the end of each).
The census (level 2) lists every emitter of the sets the moves use with the renderer features it needs (sm4shfxtool features) and
marks each feature supported / partial / unsupported by our renderer; the report groups the moves' failures by cause.

    tools/sm4/s4fxsweep.py gen     [--fighters a,b,..]   write the scenarios (stand-offs fitted with our sim on the hits_jab flow)
    tools/sm4/s4fxsweep.py game    [--fighters ..]       record what is not recorded yet (one Cemu at a time, the lock; resumable)
    tools/sm4/s4fxsweep.py ours    [--fighters ..]       our side for every recorded scenario (0.3 s each; re-run after a fix)
    tools/sm4/s4fxsweep.py census                        the feature census of the sets the recorded moves use
    tools/sm4/s4fxsweep.py report  [-o research/sm4sh/fx_sweep.md]   diff, group, write the report (and fx_sweep.json beside the runs)
    tools/sm4/s4fxsweep.py all     [--fighters ..]       gen + game + ours + census + report

Runs live in $SM_CACHE_DIR/fxsweep/sm4sh/runs/<fighter>/<move>.* (game data: never in the repo); a scenario whose game trace and
effect log are complete is skipped, so an interrupted `game` resumes where it stopped. About 23 s of Cemu per move, 27 moves a
fighter: ~10 minutes a fighter, ~10.5 hours for the 58-fighter roster.
Needs: $SM4SH_IMG (the user's own image), the worktree's build/ (sm4shsim, sm4shsim_fx, sm4shfxtool, sm4shtool), $SM_TRACES.
"""
import argparse, collections, concurrent.futures as cf, glob, gzip, json, math, os, re, subprocess, sys, time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CACHE = os.path.join(os.path.expandvars("$SM_CACHE_DIR"), "fxsweep", "sm4sh")
RUNS = os.path.join(CACHE, "runs")
FLOW = os.path.join(os.environ.get("SM_TRACES", ""), "sm4sh", "hits", "hits_jab.jsonl")
IMG = os.environ.get("SM4SH_IMG", "")

ROSTER = """mario donkey link samus yoshi kirby fox pikachu luigi captain ness peach koopa zelda sheik marth gamewatch ganon falco wario
metaknight pit szerosuit pikmin diddy dedede ike lucario robot toonlink lizardon sonic purin mariod lucina pitb rosetta wiifit littlemac
murabito palutena reflet duckhunt koopajr shulk gekkouga pacman rockman mewtwo ryu lucas roy cloud bayonetta kamui miiswordsman
miigunner""".split()
# the default subset (DESIGN: a full roster run is ~10.5 h of Cemu): swords, projectiles, magic, rush and charge specials across the games
SUBSET = """mario link fox pikachu samus marth ike zelda ness kirby lucario pit sonic rockman palutena shulk cloud ganon sheik
bayonetta""".split()

# move -> (stand-off kind, [(dt, buttons, sx, sy[, cx, cy])] from the move's tick)
MOVES = {
    "jab": ("atk", [(0, "A", 0, 0), (2, "-", 0, 0), (12, "A", 0, 0), (14, "-", 0, 0), (24, "A", 0, 0), (26, "-", 0, 0)]),
    "ftilt": ("atk", [(0, "A", 0.5, 0), (2, "-", 0, 0)]),
    "utilt": ("atk", [(0, "A", 0, 0.6), (2, "-", 0, 0)]),
    "dtilt": ("atk", [(0, "A", 0, -0.6), (2, "-", 0, 0)]),
    "dashatk": ("dash", []),
    # (the probe's C-stick does not attack: a smash is A with the stick pushed all the way on the same tick, as tools/sm4/smnrm does)
    "fsmash": ("atk", [(0, "A", 1, 0), (2, "-", 0, 0)]),
    "usmash": ("atk", [(0, "A", 0, 1), (2, "-", 0, 0)]),
    "dsmash": ("atk", [(0, "A", 0, -1), (2, "-", 0, 0)]),
    "nair": ("atk", [(0, "X", 0, 0), (2, "-", 0, 0), (12, "A", 0, 0), (14, "-", 0, 0)]),
    "fair": ("atk", [(0, "X", 0, 0), (2, "-", 0, 0), (12, "A", 1, 0), (14, "-", 0, 0)]),
    "bair": ("atk", [(0, "X", 0, 0), (2, "-", 0, 0), (12, "A", -1, 0), (14, "-", 0, 0)]),
    "uair": ("atk", [(0, "X", 0, 0), (2, "-", 0, 0), (12, "A", 0, 0.7), (14, "-", 0, 0)]),
    "dair": ("atk", [(0, "X", 0, 0), (2, "-", 0, 0), (12, "A", 0, -0.7), (14, "-", 0, 0)]),
    "sp_n": ("atk", [(0, "B", 0, 0), (3, "-", 0, 0)]),
    "sp_s": ("atk", [(0, "B", 1, 0), (3, "-", 0, 0)]),
    "sp_hi": ("atk", [(0, "B", 0, 1), (3, "-", 0, 0)]),
    "sp_lw": ("atk", [(0, "B", 0, -1), (3, "-", 0, 0)]),
    "sp_n_air": ("atk", [(0, "X", 0, 0), (2, "-", 0, 0), (12, "B", 0, 0), (15, "-", 0, 0)]),
    "sp_s_air": ("atk", [(0, "X", 0, 0), (2, "-", 0, 0), (12, "B", 1, 0), (15, "-", 0, 0)]),
    "sp_hi_air": ("atk", [(0, "X", 0, 0), (2, "-", 0, 0), (12, "B", 0, 1), (15, "-", 0, 0)]),
    "sp_lw_air": ("atk", [(0, "X", 0, 0), (2, "-", 0, 0), (12, "B", 0, -1), (15, "-", 0, 0)]),
    "throw_f": ("grab", [(0, "Z", 0, 0), (2, "-", 0, 0), (14, "-", 1, 0), (20, "-", 0, 0)]),
    "throw_b": ("grab", [(0, "Z", 0, 0), (2, "-", 0, 0), (14, "-", -1, 0), (20, "-", 0, 0)]),
    "throw_u": ("grab", [(0, "Z", 0, 0), (2, "-", 0, 0), (14, "-", 0, 1), (20, "-", 0, 0)]),
    "throw_d": ("grab", [(0, "Z", 0, 0), (2, "-", 0, 0), (14, "-", 0, -1), (20, "-", 0, 0)]),
    "taunt_u": ("atk", [(0, "u", 0, 0), (2, "-", 0, 0)]),
    "taunt_d": ("atk", [(0, "d", 0, 0), (2, "-", 0, 0)]),
}
STANDOFF = {"atk": 16.0, "grab": 9.0}
DASH_A_AT = 30.0        # a dash attack starts this far from Fox
AFTER = 170             # ticks a scenario runs after the move's input
START = 300             # the entrance is over

ACMD_LO, ACMD_HI = 0x02BD0000, 0x02BF0000           # ACMD command handlers (probe fxlog "lr")
ENTRY_LO, ENTRY_HI = 0x02C2CEC8, 0x02C31500         # the effect module's command entry (vtable +0x2EC)
EV_EFFECT, EV_STAGE, EV_HIT, EV_KO = 0x7E60, 0x7E61, 0x7E00, 0x7E05
EV_CODE = 0x7E63   # (the status code's requests, sm4sh_msc_fx.h: a req line as the scripts' are)
VERB_CHANCE = 99   # (a hit that could have drawn a random set: the sweat, claim sm4sh.fx.hit-sweat; ours draws from its own seed)
RANDOM_IDS = {"01000093"}   # the sets the game draws at random: matched against our chances, not tick for tick
# PtcCommonDeadFlash, which ours plays beside the KO blast (0x16) for the game's white core and ring: the game draws those outside the
# effect module (never asked through it in the sweep's KOs; claim sm4sh.fx.ko-blast), so ours' is no ours-only request
KO_LOOK_IDS = {"01000069"}


def build(name):
    # ($S4FX_BUILD: another build's tools, e.g. a baseline's sm4shsim_fx for a before / after count)
    return os.path.join(os.environ.get("S4FX_BUILD") or os.path.join(ROOT, "build"), name)


def mdir(f):
    return os.path.join(RUNS, f)


def jl(path):
    out = []
    if not os.path.exists(path):
        return out
    op = gzip.open if path.endswith(".gz") else open
    with op(path, "rt") as fh:
        for ln in fh:
            ln = ln.strip()
            if ln:
                try:
                    out.append(json.loads(ln))
                except ValueError:
                    pass
    return out


# ---------------------------------------------------------------------------------------------------------------- gen

def script_text(f, lines, comment):
    out = ["# " + comment, f"#   tools/sm4/s4fxsweep.py game --fighters {f}", f"fighters {f} fox", "stage end", "items off", "dummy 1", ""]
    for e in sorted(lines, key=lambda x: x[0]):
        s = "%d 0 %s %g %g" % (e[0], e[1], e[2], e[3])
        if len(e) > 4 and (e[4] or e[5]):
            s += " %g %g" % (e[4], e[5])
        out.append(s)
    return "\n".join(out) + "\n"


def sim_positions(f, lines, ticks, tmp):
    """our sim on the hits_jab flow: [(tick, x0, state0, x1)]"""
    p = os.path.join(tmp, "cal_%s_%d.txt" % (f, abs(hash(str(lines))) % 10 ** 8))
    with open(p, "w") as fh:
        fh.write(script_text(f, lines, "calibration"))
    o = p + ".jsonl"
    subprocess.run([build("sm4shsim"), "--inputs", p, "--trace", FLOW, "--out", o, "--ticks", str(ticks)],
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=300)
    rows = []
    for d in jl(o):
        fs = d.get("fighters", [])
        if len(fs) >= 2:
            rows.append((d["tick"], fs[0]["pos"][0], fs[0].get("state"), fs[1]["pos"][0]))
    for x in (p, o):
        if os.path.exists(x):
            os.unlink(x)
    return rows


def calibrate(f, tmp):
    """the dash's release tick for each stand-off, the tick the fighter stands again, and the dash attack's tick"""
    cands = list(range(START + 4, START + 90, 2))
    with cf.ThreadPoolExecutor(8) as ex:
        runs = list(ex.map(lambda k: (k, sim_positions(f, [(START, "-", 1, 0), (k, "-", 0, 0)], k + 90, tmp)), cands))
    out = {}
    for kind, want in STANDOFF.items():
        best = None
        for k, rows in runs:
            stand = next((r for r in rows if r[0] > k + 2 and r[2] == 0), None)
            if not stand:
                continue
            gap = stand[3] - stand[1]
            if gap <= 0:
                continue
            err = abs(gap - want)
            if best is None or err < best[0]:
                best = (err, k, stand[0], gap)
        if best:
            out[kind] = {"release": best[1], "stand": best[2], "gap": round(best[3], 2)}
    long = sim_positions(f, [(START, "-", 1, 0)], START + 120, tmp)
    t = next((r[0] for r in long if r[0] > START and r[3] - r[1] <= DASH_A_AT), None)
    out["dash"] = {"a": t or START + 30}
    return out


def gen(fighters):
    tmp = os.path.join("/tmp/smashengine", "fxsweep_s4", "cal")
    os.makedirs(tmp, exist_ok=True)
    for f in fighters:
        os.makedirs(mdir(f), exist_ok=True)
        calp = os.path.join(mdir(f), "calibration.json")
        cal = json.load(open(calp)) if os.path.exists(calp) else None
        if not cal:
            cal = calibrate(f, tmp)
            json.dump(cal, open(calp, "w"), indent=1)
        n = 0
        for m, (kind, ev) in MOVES.items():
            if kind == "dash":
                t0 = cal["dash"]["a"]
                lines = [(START, "-", 1, 0), (t0, "A", 1, 0), (t0 + 2, "-", 0, 0)]
            else:
                c = cal.get(kind)
                if not c:
                    print(f"s4fxsweep: {f}: no stand-off for {kind}; {m} skipped")
                    continue
                t0 = c["stand"] + 3
                lines = [(START, "-", 1, 0), (c["release"], "-", 0, 0)] + [(t0 + e[0],) + tuple(e[1:]) for e in ev]
            meta = {"move": m, "t0": t0, "ticks": t0 + AFTER}
            with open(os.path.join(mdir(f), m + ".txt"), "w") as fh:
                fh.write(script_text(f, lines, f"FX sweep: {f} {m}, the move at tick {t0}") + f"# --ticks {t0 + AFTER}\n")
            json.dump(meta, open(os.path.join(mdir(f), m + ".meta.json"), "w"))
            n += 1
        print(f"s4fxsweep: {f}: {n} scenarios ({cal})")


# ---------------------------------------------------------------------------------------------------------------- game / ours

def done_game(f, m):
    meta = json.load(open(os.path.join(mdir(f), m + ".meta.json")))
    tr = os.path.join(mdir(f), m + ".jsonl")
    gz = tr + ".gz"
    fx = tr + ".fx"
    if not os.path.exists(fx):
        return False
    if os.path.exists(gz):
        return True
    return os.path.exists(tr) and sum(1 for _ in open(tr)) == meta["ticks"] - 4


def game(fighters):
    todo = []
    for f in fighters:
        for p in sorted(glob.glob(os.path.join(mdir(f), "*.txt"))):
            m = os.path.basename(p)[:-4]
            if not done_game(f, m):
                todo.append((f, m, p))
    print(f"s4fxsweep: {len(todo)} scenario(s) to record")
    t_start = time.time()
    for i, (f, m, p) in enumerate(todo):
        meta = json.load(open(os.path.join(mdir(f), m + ".meta.json")))
        out = os.path.join(mdir(f), m + ".jsonl")
        cmd = [sys.executable, os.path.join(ROOT, "probes/cemu/run_probe.py"), p, out, "--ticks", str(meta["ticks"]), "--hidden",
               "--build-dir", os.environ.get("S4FX_PROBE_BUILD", "/tmp/smashengine/fxsweep_s4/probe-build"), "--fxlog", out + ".fx"]
        if i:
            cmd.append("--no-build")
        r = subprocess.run(cmd, capture_output=True, text=True)
        last = [ln for ln in r.stdout.splitlines() if ln.startswith("run_probe:")]
        el = time.time() - t_start
        print(f"s4fxsweep: [{i + 1}/{len(todo)}] {f} {m}: {last[0] if last else r.stderr[-200:]}  ({el / (i + 1):.0f} s each)", flush=True)
        if free_gb() < 20:
            sys.exit("s4fxsweep: less than 20 GB free; stopped")


def free_gb():
    # (the smaller of the cache's volume and the system volume: Cemu's own caches and the scratch live on the latter)
    def gb(p):
        st = os.statvfs(p)
        return st.f_bavail * st.f_frsize / 1e9
    return min(gb(CACHE if os.path.exists(CACHE) else "/"), gb("/"))


def ours_one(a):
    f, m = a
    d = mdir(f)
    tr = os.path.join(d, m + ".jsonl")
    gz = tr + ".gz"
    if not os.path.exists(tr) and os.path.exists(gz):
        with gzip.open(gz, "rb") as i, open(tr, "wb") as o:
            o.write(i.read())
    if not os.path.exists(tr):
        return
    # (beside the runs: a private copy of the sweep folder, $SM_CACHE_DIR elsewhere, keeps parallel agents' outputs apart)
    out = os.path.join(CACHE, "ours_tmp", f"{f}_{m}.jsonl")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    subprocess.run([build("sm4shsim_fx"), "--inputs", os.path.join(d, m + ".txt"), "--trace", tr, "--out", out,
                    "--fx-sweep", os.path.join(d, m + ".ours.fx"), "--sfx-out", os.path.join(d, m + ".ours.sfx")],
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=600)
    # the sim's own state against the game's: the first tick the fighter's motion or frame parts (effects after it compare different moves)
    meta = json.load(open(os.path.join(d, m + ".meta.json")))
    g = {r["tick"]: r for r in jl(tr)}
    # (and the victim's own: its later requests, a landing's smoke, a tumble's, are the sim's when its motion has parted)
    div = [None, None]
    for r in jl(out):
        t = r["tick"]
        if t < meta["t0"] or t not in g:
            continue
        for p in (0, 1):
            if div[p] is not None or p >= len(r["fighters"]) or p >= len(g[t]["fighters"]):
                continue
            a, b = r["fighters"][p], g[t]["fighters"][p]
            if a["x"].get("sm4sh.motion") != b["x"].get("sm4sh.motion") or abs(a["anim_frame"] - b["anim_frame"]) > 1.01:
                div[p] = t
        if div[0] is not None and div[1] is not None:
            break
    json.dump({"diverge": div[0], "victim_diverge": div[1]}, open(os.path.join(d, m + ".ours.div.json"), "w"))
    os.unlink(out)
    # the game trace compressed once our side has read it (10x smaller; gunzipped again on the next `ours`)
    with open(tr, "rb") as i, gzip.open(gz, "wb", compresslevel=5) as o:
        o.write(i.read())
    os.unlink(tr)


def ours(fighters):
    todo = [(f, os.path.basename(p)[:-4]) for f in fighters for p in sorted(glob.glob(os.path.join(mdir(f), "*.txt")))
            if done_game(f, os.path.basename(p)[:-4])]
    with cf.ThreadPoolExecutor(6) as ex:
        list(ex.map(ours_one, todo))
    print(f"s4fxsweep: our side for {len(todo)} scenario(s)")


# ---------------------------------------------------------------------------------------------------------------- census

def bank_paths():
    r = subprocess.run([build("sm4shtool"), IMG, "ls"], capture_output=True, text=True, timeout=600)
    paths = {}
    for ln in r.stdout.splitlines():
        p = ln.split()[-1] if ln.split() else ""
        m = re.match(r"^(effect/common/common|fighter/(\w+)/effect/\2/\2)\.[0-9a-f]+\.ptcl$", p)
        if m:
            paths["" if p.startswith("effect/") else m.group(2)] = p
    return paths


# what our renderer does with each feature (read from sm4sh_ptcl.c / sm4sh_vfx.c and research/sm4sh/effects.md section 2 "Gaps")
def features_of(e):
    """[(feature, support)] support: ok | partial | missing"""
    out = []
    vtx = {0: "billboard", 1: "plate-xy", 2: "plate-xz", 3: "dir-y", 4: "dir-polygon", 5: "stripe", 6: "complex-stripe", 7: "primitive", 8: "y-billboard"}
    out.append(("vtx:" + vtx.get(e["vtx"], str(e["vtx"])), "partial" if e["vtx"] in (3, 4, 8) else "ok"))   # direction-aligned / y-billboard frames inferred
    if e["mesh"] == 1:
        out.append(("mesh-primitive", "ok" if e["prim_ok"] else "missing"))
    out.append(("blend:" + {0: "alpha", 1: "add", 2: "sub"}.get(e["blend"], str(e["blend"])), "ok"))
    fn = e["emit_fn"]
    if fn in (5, 6):
        out.append(("shape:sphere-even", "partial"))   # played as a random sphere
    if e["type"] == 1:
        if e["child"] & 1:
            out.append(("child-emitter", "missing"))
        fl = e["field"]
        names = [(1, "random"), (2, "magnet"), (4, "spin"), (8, "collision"), (0x10, "convergence"), (0x20, "pos-add"), (0x40, "curl-noise")]
        for bit, nm in names:
            if fl & bit:
                out.append(("field:" + nm, "missing" if nm == "curl-noise" else "ok"))
        if e["fluct"]:
            out.append(("fluctuation", "ok"))
    for k, t in enumerate(e["tex"]):
        if not t["fmt"]:
            continue
        if not t["decoded"]:
            out.append(("tex-format-%d" % t["fmt"], "missing"))
        if t["anim"] == 5 and t["slices"] > 1:
            # two neighbouring slices blended (EFT2_SLICE_MIX, claim sm4sh.fx.tex-array-blend; the index over the life inferred); with a second
            # texture the second sampler is taken: the nearer slice alone
            nt = sum(1 for x in e["tex"] if x["fmt"])
            out.append(("tex-array", "partial" if nt > 1 else "ok"))
        elif t["anim"] and t["cells"] > 1:
            out.append(("tex-pattern-anim", "ok"))
        if t["uv_anim"]:
            out.append(("uv-scroll/scale/rotate", "ok"))
        if k > 0:
            out.append(("multi-texture", "ok"))
    if e["color_src"][0] == 3 or e["color_src"][1] == 3 or e["alpha_src"][0] == 3:
        out.append(("8-key-curves", "ok"))
    key = bytes.fromhex(e["key"])
    # the record's fragment mode (byte 0x830 = the key's byte 0; key byte 1 is the texture count less one, not a soft edge). Read from
    # the game's programs (claim sm4sh.fx.shader-mode): 1 a refraction of the scene (its offset is not scaled by texture 1's alpha per
    # pixel in ours), 2 texture 1 warped by texture 0's red
    mode = e.get("frag_mode", key[0])
    if mode:
        out.append(("shader-mode-%d" % mode, "partial" if mode == 1 else "ok"))
    if e.get("soft"):   # record byte 0x832 (claim sm4sh.fx.soft-edge); its volume term is not played (zero in every bank)
        out.append(("soft-edge", "partial" if e.get("soft_vol") else "ok"))
    if e.get("fresnel"):   # record byte 0x833 (claim sm4sh.fx.fresnel): 2 the vertex program's (mesh normals, a quad's z), 1 the pixel program's
        out.append(("fresnel-alpha-%d" % e["fresnel"], "partial" if e["fresnel"] == 1 else "ok"))   # (1: ours per vertex)
    if e.get("side"):   # record word 0x320: 1 the front faces only, 2 the back only (claim sm4sh.fx.display-side), stripes too
        out.append(("display-side-%d" % e["side"], "ok"))
    if e.get("light", -1) >= 0:   # record byte 0x831 bit 4 and its entry in the bank's user-shader table (claim sm4sh.fx.light)
        out.append(("lit", "partial"))   # (the normal's bend toward the centre approximated; not on stripes)
    if e["alpha_mode"] == 14 or key[3] == 14:
        out.append(("alpha-subtract-14", "missing"))
    return out


def bank_ids(path):
    """a bank's effect table: entry -> (set name, model name)"""
    names = {}
    r = subprocess.run([build("sm4shfxtool"), IMG, "sets", path], capture_output=True, text=True, timeout=600)
    for ln in r.stdout.splitlines():
        m = re.match(r"\s*(\d+)\s+(\S+)", ln)
        if m:
            names[int(m.group(1))] = m.group(2)
    out = {}
    r = subprocess.run([build("sm4shfxtool"), IMG, "efc", path[:-5] + ".efc"], capture_output=True, text=True, timeout=600)
    for ln in r.stdout.splitlines():
        m = re.match(r"\s*(\d+)\s+flags \w+\s+set\s+(-?\d+)\s+model (\S+)", ln)
        if m:
            st = int(m.group(2))
            out[int(m.group(1))] = (names.get(st, "") if st >= 0 else "", "" if m.group(3) == "-" else m.group(3))
    return out


def census():
    """the effect ids every run asked (the game's and ours), named from the banks, and the features of every set they name"""
    used = collections.Counter()        # (bank, entry) -> requests (game or ours)
    for d in glob.glob(os.path.join(RUNS, "*")):
        f = os.path.basename(d)
        for p in glob.glob(os.path.join(d, "*.jsonl.fx")):
            for r in jl(p):
                if r.get("ev") == "req":
                    own = r.get("own", {})
                    fo = f if own.get("f") == 0 or own.get("port") == 0 else "fox"
                    i = int(r["id"], 16)
                    used[("" if i >> 16 == 0x0100 else fo, i & 0xFFFF)] += 1
        for p in glob.glob(os.path.join(d, "*.ours.fx")):
            for r in jl(p):
                if r.get("ev") in ("req", "inst"):
                    i = int(r["id"], 16)
                    used[("" if i >> 16 == 0x0100 else (f if r.get("port") == 0 else "fox"), i & 0xFFFF)] += 1
    paths = bank_paths()
    ids, feats = {}, {}
    for bank in sorted({b for b, _ in used}):
        p = paths.get(bank)
        if not p:
            continue
        tbl = bank_ids(p)
        want = set()
        for (b, e), n in used.items():
            if b != bank:
                continue
            st, md = tbl.get(e, ("", ""))
            ids[f"{bank or 'common'}:{e:04X}"] = {"set": st, "model": md, "requests": n}
            if st:
                want.add(st)
        r = subprocess.run([build("sm4shfxtool"), IMG, "features", p], capture_output=True, text=True, timeout=600)
        for ln in r.stdout.splitlines():
            e = json.loads(ln)
            if e["set"] in want:
                feats.setdefault(f"{bank or 'common'}:{e['set']}", []).append({"em": e["name"], "features": features_of(e)})
    out = {"ids": ids, "features": feats}
    json.dump(out, open(os.path.join(CACHE, "census.json"), "w"), indent=1)
    nm = sum(1 for v in ids.values() if v["model"] and not v["set"])
    nb = sum(1 for v in ids.values() if v["model"] and v["set"])
    print(f"s4fxsweep: census: {len(ids)} effect ids ({nm} model-only, {nb} set + model), {len(feats)} emitter sets -> {CACHE}/census.json")
    return out


# ---------------------------------------------------------------------------------------------------------------- diff

def game_side(rows, t0):
    """the game's requests and slot lives: attacker (port 0 and its weapons) and the victim's hit sets"""
    reqs, slots, kills = [], {}, []
    open_slots, ended = {}, {}
    for r in rows:
        ev = r["ev"]
        if ev == "start":
            e = ended.get(r["slot"])
            if e and e[1]["t"] == r["t"] and e[1]["id"] == r["id"]:
                # the same slot and id with another owner word on the same tick: a detach (the owner's 0x1000 bit cleared when a
                # weapon dies), not a new effect: the life goes on
                s = e[0]
                slots[(s["id"], s["owner"])].pop()
                open_slots[r["slot"]] = s
                del ended[r["slot"]]
            else:
                open_slots[r["slot"]] = r
        elif ev == "end" and r["slot"] in open_slots:
            s = open_slots.pop(r["slot"])
            slots.setdefault((s["id"], s["owner"]), []).append((s["t"], r["t"], s.get("who", {})))
            ended[r["slot"]] = (s, r)
        if r["t"] < t0:
            continue
        own = r.get("own", {})
        # (a weapon the probe finds no owner for, port -1, is the attacker's: the dummy makes none; Dedede's Jet Hammer, kind 39)
        side = "atk" if (own.get("f") == 0 or own.get("port") == 0 or ("w" in own and own.get("port") == -1)) else "vic" if own.get("f") == 1 else None
        if ev == "req" and side:
            lr, lr2 = int(own.get("lr", "0"), 16), int(own.get("lr2", "0"), 16)
            origin = "acmd" if ACMD_LO <= lr < ACMD_HI or ACMD_LO <= lr2 < ACMD_HI else "code"
            reqs.append(dict(r, side=side, origin=origin, weapon=("w" in own)))
        elif ev in ("kill_kind", "detach_kind") and side:
            kills.append(r)
    for s, r in open_slots.items():
        slots.setdefault((r["id"], r["owner"]), []).append((r["t"], None, r.get("who", {})))
    return reqs, slots, kills


def life_of(slots, req):
    """the manager slot the request made: same id, started on its tick (or the next)"""
    best = None
    for (sid, owner), lives in slots.items():
        if sid != req["id"]:
            continue
        for (a, b, who) in lives:
            if req["t"] <= a <= req["t"] + 1 and (best is None or a < best[0]):
                best = (a, b)
    return best


def our_side(rows, t0):
    reqs, insts, chances = [], [], []
    for r in rows:
        if r["ev"] == "req" and r["t"] >= t0 and r["port"] in (0, 1) and r["verb"] == VERB_CHANCE:
            chances.append(r)
        elif r["ev"] == "req" and r["t"] >= t0 and r["port"] in (0, 1) and r["verb"] in (0, 1):   # (placed, follow; not kills, trails, overlays)
            reqs.append(r)
        elif r["ev"] == "inst" and r["t0"] >= t0 and r["port"] in (0, 1):
            insts.append(r)
    # the house's hit sparks have no req line: their instance is the request
    for i in insts:
        if i["kind"] not in (EV_EFFECT, EV_STAGE, EV_CODE):
            reqs.append({"ev": "req", "t": i["t0"], "ent": i["ent"], "port": i["port"], "id": i["id"], "verb": 9, "house": True,
                         "set": "", "model": "", "joint": 0, "pos": [0, 0, 0], "rot": [0, 0, 0], "size": 1})
    return reqs, insts, chances


def vclose(a, b, tol):
    if a is None or b is None:
        return True
    return all(abs(x - y) <= tol for x, y in zip(a, b))


def diff_move(f, m):
    d = mdir(f)
    meta = json.load(open(os.path.join(d, m + ".meta.json")))
    t0 = meta["t0"]
    grows = jl(os.path.join(d, m + ".jsonl.fx"))
    orows = jl(os.path.join(d, m + ".ours.fx"))
    if not grows and not orows:
        return None
    dj = json.load(open(os.path.join(d, m + ".ours.div.json"))) if os.path.exists(os.path.join(d, m + ".ours.div.json")) else {}
    div = dj.get("diverge")
    # a victim-side request is the sim's from the first tick either fighter's motion parted
    vdiv = min((x for x in (div, dj.get("victim_diverge")) if x is not None), default=None)
    greqs, gslots, gkills = game_side(grows, t0)
    oreqs, oinsts, ochances = our_side(orows, t0)
    used = [False] * len(oreqs)
    items = []
    for g in greqs:
        dv = vdiv if g["side"] == "vic" else div
        after_div = dv is not None and g["t"] >= dv
        cands = [(abs(o["t"] - g["t"]), k) for k, o in enumerate(oreqs) if not used[k] and o["id"] == g["id"] and abs(o["t"] - g["t"]) <= 3
                 and ((o["port"] == 1) == (g["side"] == "vic") or o.get("house"))]
        it = {"t": g["t"], "id": g["id"], "fn": g["fn"], "origin": g["origin"], "side": g["side"], "weapon": g["weapon"], "after_div": after_div}
        gl = life_of(gslots, g)
        it["game_life"] = (gl[1] - gl[0]) if gl and gl[1] is not None else None
        it["game_open"] = bool(gl and gl[1] is None)
        if not cands and g["id"] in RANDOM_IDS and any(c["id"] == g["id"] and abs(c["t"] - g["t"]) <= 3 for c in ochances):
            it["status"], it["probs"], it["chance"] = "ok", [], True   # (the game drew it where ours had the chance: a draw, not a fault)
            items.append(it)
            continue
        if not cands:
            it["status"] = "missing"
            items.append(it)
            continue
        dt, k = min(cands)
        used[k] = True
        o = oreqs[k]
        it["dt"] = o["t"] - g["t"]
        it["set"], it["model"] = o.get("set", ""), o.get("model", "")
        probs = []
        if not o.get("house"):
            gfollow = g["fn"] == "follow"
            ofollow = o["verb"] == 1
            if g["fn"] in ("req", "follow") and gfollow != ofollow:
                probs.append("follow-kind")
            if "joint" in g and g.get("joint") != o["joint"]:
                probs.append("joint")
            if not vclose(g.get("pos"), o["pos"], 0.02):
                probs.append("offset")
            if not vclose(g.get("rot"), o["rot"], 0.05):
                probs.append("rotation")
            if g.get("size") is not None and abs(g["size"] - o["size"]) > 0.01:
                probs.append("size")
        if abs(it["dt"]) > 1:
            probs.append("tick")
        # our instance of it
        inst = next((i for i in oinsts if i["id"] == o["id"] and abs(i["t0"] - o["t"]) <= 1 and (i["ent"] == o["ent"] or o.get("house"))), None)
        if gl is None and inst is None:
            pass   # (the game's request started no slot either: id 0, bank 0, names nothing; claim sm4sh.fx.id-zero)
        elif not o.get("set") and not o.get("house") and not (o.get("model") and inst and inst.get("model")):
            probs.append("model-only" if o.get("model") else "no-entry")
        elif inst is None:
            probs.append("not-started")
        else:
            if o.get("set") and o.get("model") and not inst.get("model"):
                probs.append("model-part")   # (the entry is an emitter set and a model: ours played the set alone)
            olife = inst["t1"] + 1 - inst["t0"]
            it["our_life"] = olife
            if not inst["peak_verts"]:
                probs.append("no-draw")
            elif not inst["peak_verts_in"]:
                probs.append("off-screen")
            if not inst["joint_ok"]:
                probs.append("joint-missing")
            if inst["alive_at_end"] and not it["game_open"]:
                probs.append("stuck")
            elif it["game_life"] is not None:
                gl_ = it["game_life"]
                # (a life that parts only after our sim's motion did: the earlier of the two ends is past the divergence, so what ended
                # it (a status change, a script's kill on the motion's clock, a weapon's end) is the sim's; filed apart from the lives)
                late = dv is not None and g["t"] + min(olife, gl_) > dv
                if olife < gl_ - max(3, 0.2 * gl_):
                    probs.append("life-after-div" if late else "life-short")
                elif olife > gl_ + max(3, 0.2 * gl_):
                    probs.append("life-after-div" if late else "life-long")
        it["status"] = "ok" if not probs else "wrong"
        it["probs"] = probs
        items.append(it)
    for k, o in enumerate(oreqs):
        if not used[k] and o.get("house") and o["id"] in KO_LOOK_IDS:
            continue   # (the KO blast's look ours plays beside 0x16, which the game draws outside the effect module: not a request of its)
        if not used[k] and o["id"] not in RANDOM_IDS:   # (our draws the game did not make: chances, not ours-only)
            items.append({"t": o["t"], "id": o["id"], "status": "ours-only", "side": "vic" if o["port"] == 1 else "atk", "set": o.get("set", ""),
                          "house": bool(o.get("house")), "after_div": (vdiv if o["port"] == 1 else div) is not None and o["t"] >= (vdiv if o["port"] == 1 else div)})
    # sounds: a looping sound of the fighter that never stops (ours)
    sfx = jl(os.path.join(d, m + ".ours.sfx"))
    loops = {}
    for s in sfx:
        if s.get("port") != 0 or s["tick"] < t0:
            continue
        if s["type"] == "play" and s.get("loop"):
            loops[s["id"]] = s
        elif s["type"] == "stop":
            # as sm4sh_audio.c spawn_stop: by id, or by flags (S4STOP_ALL 4, LOOPS 8, SLOT 16 the MSC's 0x2717 sound; STATUS 1 and
            # TRANSIENT 2 end the transient ones, flag 2)
            fl = s.get("flags", 0)
            if int(s["id"], 16):
                loops.pop(s["id"], None)
            elif fl & (4 | 8):
                loops.clear()
            elif fl & 16:
                loops = {k: v for k, v in loops.items() if not v.get("flags", 0) & 0x200}
            elif fl & (1 | 2):
                loops = {k: v for k, v in loops.items() if not v.get("flags", 0) & 2}
    if loops:
        # (a loop started in a status the fighter is still in at the run's end plays on in the game too: Cloud's Limit Charge, held to
        # the end of its run, is not an endless sound)
        tr = os.path.join(d, m + ".jsonl.gz")
        st = {}
        if os.path.exists(tr):
            with gzip.open(tr, "rt") as fp:
                for ln in fp:
                    r = json.loads(ln)
                    if r.get("fighters"):
                        st[r["tick"]] = r["fighters"][0].get("state")
        if st:
            last = st[max(st)]
            loops = {k: v for k, v in loops.items() if st.get(v["tick"]) != last}
    return {"fighter": f, "move": m, "t0": t0, "diverge": div, "items": items, "endless_sounds": [s.get("name") or s["id"] for s in loops.values()],
            "game_kills": len(gkills), "sounds": diff_sounds(grows, sfx, t0, div, vdiv)}


# the ACMD sound commands that start a sound (the probe's "snd" rows; the stops are not compared)
SND_PLAY = {"Sound_Effect", "Sound_Effect2", "Sound_Effect3", "Sound_Effect4", "Transient_SE", "Play_SE_No_3D", "Low_Voice_Clip",
            "PLAY_FLY_VOICE", "PLAY_SE_REMAIN", "unk_5FC8FA49", "unk_01A5A27C", "PLAY_DAMAGESTOP", "PLAY_SEQUENCE_DAMAGESTOP"}


def diff_sounds(grows, sfx, t0, div, vdiv):
    """the game's script sounds (the ACMD sound commands' handlers, probe fxlog "snd" rows) against ours (--sfx-out plays), each side's
    own: the same id within 3 ticks. None when the game's log has no sound rows (recorded before the probe logged them). Only the
    scripts' sounds: the game's code (hit sounds, the common sounds) is not hooked, so ours' hit and common sounds are not compared."""
    if not any(r.get("ev") == "snd" for r in grows):
        return None
    game = []
    for r in grows:
        if r.get("ev") != "snd" or r["t"] < t0 or r.get("cmd") not in SND_PLAY:
            continue
        own = r.get("own", {})
        side = "atk" if (own.get("f") == 0 or own.get("port") == 0 or ("w" in own and own.get("port") == -1)) else "vic" if own.get("f") == 1 else None
        if not side:
            continue
        a = r.get("a", [])
        ids = {int(a[0], 16)} if a else set()
        if r["cmd"] == "unk_01A5A27C" and len(a) > 1:
            ids.add(int(a[1], 16))   # (the footsteps: one of the pair, left / right; claim sm4sh.audio.step-op)
        game.append({"t": r["t"], "ids": ids, "id": int(a[0], 16) if a else 0, "cmd": r["cmd"], "side": side, "weapon": "w" in own})
    ours_ = [s for s in sfx if s.get("type") == "play" and s["tick"] >= t0 - 1 and (s.get("port") in (0, 1) or s.get("weapon"))]
    used = [False] * len(ours_)
    out = []
    for g in game:
        dv = vdiv if g["side"] == "vic" else div
        it = {"t": g["t"], "id": "%08X" % g["id"], "cmd": g["cmd"], "side": g["side"], "after_div": dv is not None and g["t"] >= dv}
        cands = [(abs(o["tick"] - g["t"]), k) for k, o in enumerate(ours_) if not used[k] and int(o["id"], 16) in g["ids"]
                 and abs(o["tick"] - g["t"]) <= 3 and (("vic" if o.get("port") == 1 else "atk") == g["side"])]
        if cands:
            dt, k = min(cands)
            used[k] = True
            it["status"], it["dt"], it["name"] = "ok", ours_[k]["tick"] - g["t"], ours_[k].get("name", "")
        else:
            it["status"] = "missing"
        out.append(it)
    for k, o in enumerate(ours_):
        if not used[k] and o["tick"] >= t0:
            side = "vic" if o.get("port") == 1 else "atk"
            dv = vdiv if side == "vic" else div
            out.append({"t": o["tick"], "id": "%08X" % int(o["id"], 16), "status": "ours-only", "side": side, "name": o.get("name", ""),
                        "after_div": dv is not None and o["tick"] >= dv})
    return out


# ---------------------------------------------------------------------------------------------------------------- report

WHY = {
    "sim-diverged": "our sim's motion (the fighter's; for the victim's requests, either fighter's) parted from the game's before this request (a sim fault, not a presentation one: fix the move first)",
    "hit-set-ids": "the game's hit sets (requested on the victim through the effect module's global entry) are not the entries the house plays",
    "missing-code-request": "the game asked it from the status code (MSC) or its own code, not from an ACMD effect script: ours never asks it",
    "missing-acmd-request": "an ACMD effect command the game ran that ours did not derive (a command kind or a condition not read)",
    "ours-only": "ours asked it and the game did not (a condition ours ignores, or another motion)",
    "model-only": "the id's entry is a model effect (effect/*/model/Eff*) and ours played no model (it did not import)",
    "model-part": "the id's entry is an emitter set and a model: ours played the set without the model (it did not import)",
    "no-entry": "the id has no entry in the bank ours opened",
    "not-started": "resolved to an emitter set but no instance started",
    "stuck": "ours is still alive when the run ends while the game's slot ended (stuck / endless effect)",
    "follow-kind": "placed where the game follows, or the reverse",
    "joint-missing": "its joint is not a bone of the model: ours draws it at the root",
    "joint": "a different joint than the game's",
    "no-draw": "started but never drew a particle",
    "off-screen": "drew only outside the view",
    "life-short": "ends more than max(3, 20 %) earlier than the game's manager slot",
    "life-long": "lives more than max(3, 20 %) longer than the game's manager slot",
    "life-after-div": "its life differs from the game's slot, but only from after our sim's motion parted (the earlier end is past the divergence: a sim fault first)",
    "offset": "offset differs from the game's request", "rotation": "rotation differs", "size": "size differs",
    "tick": "starts 2-3 ticks off the game's",
    "endless-sound": "a looping sound of the fighter is still playing when the run ends (ours)",
}


def item_key(r, it):
    """the census key of an item's entry: common:XXXX or <fighter>:XXXX (the victim's: fox)"""
    i = int(it["id"], 16)
    bank = "common" if i >> 16 == 0x0100 else (r["fighter"] if it.get("side", "atk") == "atk" else "fox")
    return f"{bank}:{i & 0xFFFF:04X}", bank


def causes_of(it, set_feats):
    """every cause an item has (a matched item may fail several checks)"""
    if it.get("after_div"):
        return ["sim-diverged"]
    st = it["status"]
    if st == "missing":
        if it["side"] == "vic" and it["fn"] == "global":
            return ["hit-set-ids"]
        return ["missing-code-request" if it["origin"] == "code" else "missing-acmd-request"]
    if st == "ours-only":
        return ["hit-set-ids" if it.get("house") else "ours-only"]
    out = []
    for k in it.get("probs", []):
        if k in ("no-draw", "off-screen") and set_feats:   # (a drawing fault filed under the feature its set needs that ours lacks)
            miss = [ft for e in set_feats for ft, sup in e["features"] if sup == "missing"]
            if miss:
                out.append(f"{k}:needs-{collections.Counter(miss).most_common(1)[0][0]}")
                continue
        out.append(k)
    return out


def report(outp):
    cen = json.load(open(os.path.join(CACHE, "census.json"))) if os.path.exists(os.path.join(CACHE, "census.json")) else {"features": {}, "ids": {}}
    res = []
    for d in sorted(glob.glob(os.path.join(RUNS, "*"))):
        f = os.path.basename(d)
        for p in sorted(glob.glob(os.path.join(d, "*.meta.json"))):
            m = os.path.basename(p)[:-10]
            if os.path.exists(os.path.join(d, m + ".ours.fx")) and os.path.exists(os.path.join(d, m + ".jsonl.fx")):
                r = diff_move(f, m)
                if r:
                    res.append(r)
    groups = collections.defaultdict(lambda: {"moves": set(), "items": 0, "examples": [], "ids": collections.Counter()})
    per_f = collections.defaultdict(collections.Counter)
    totals = collections.Counter()
    feat_moves = collections.defaultdict(set)     # (feature, support) -> moves whose requests' sets need it
    missing_ids = collections.defaultdict(lambda: [0, set()])   # -> [requests, moves]
    sndt = collections.defaultdict(int)   # the sounds' totals (and the fighters, the ids missing / ours-only)
    sndt["fighters"], sndt["ids_missing"], sndt["ids_ours-only"] = set(), {}, {}
    snd_names = {}
    for r in res:
        mv = f"{r['fighter']} {r['move']}"
        per_f[r["fighter"]]["moves"] += 1
        bad_move = False
        for it in r["items"]:
            st = it["status"]
            totals[st] += 1
            per_f[r["fighter"]][st] += 1
            key, bank = item_key(r, it)
            ent = cen["ids"].get(key, {})
            name = ent.get("set") or ent.get("model") or it.get("set") or ""
            sf = cen["features"].get(f"{bank}:{ent['set']}", []) if ent.get("set") else []
            for e in sf:
                for ft, sup in e["features"]:
                    if sup != "ok":
                        feat_moves[(ft, sup)].add(mv)
            if st == "missing" and not it.get("after_div"):
                mi = missing_ids[(key, name + (" (model)" if ent.get("model") and not ent.get("set") else ""), it["origin"], it["fn"])]
                mi[0] += 1
                mi[1].add(mv)
            cs = causes_of(it, sf)
            it["causes"] = cs
            for c in cs:
                bad_move = True
                g = groups[c]
                g["items"] += 1
                g["ids"][f"{key} {name}".strip()] += 1
                if mv not in g["moves"] and len(g["examples"]) < 6:
                    g["examples"].append(f"{mv} (t{it['t']} {key} {name})".replace(" )", ")"))
                g["moves"].add(mv)
        if r["endless_sounds"]:
            g = groups["endless-sound"]
            g["items"] += len(r["endless_sounds"])
            for snd in r["endless_sounds"]:
                g["ids"][str(snd)] += 1
            if len(g["examples"]) < 6:
                g["examples"].append(f"{mv} ({', '.join(map(str, r['endless_sounds']))})")
            g["moves"].add(mv)
            bad_move = True
        if r.get("sounds") is not None:
            sndt["moves"] += 1
            sndt["fighters"].add(r["fighter"])
            for it in r["sounds"]:
                key = "after_div" if it["after_div"] else it["status"]
                sndt[key] += 1
                if it["status"] == "ok" and abs(it.get("dt", 0)) > 1 and not it["after_div"]:
                    sndt["late"] += 1
                if it["status"] in ("missing", "ours-only") and not it["after_div"]:
                    t = sndt["ids_" + it["status"]].setdefault(it["id"], [0, set(), it.get("cmd", ""), it["side"]])
                    t[0] += 1
                    t[1].add(mv)
                if it.get("name"):
                    snd_names[it["id"]] = it["name"]
        if bad_move:
            per_f[r["fighter"]]["bad_moves"] += 1
        totals["moves"] += 1
        totals["diverged"] += r["diverge"] is not None
    json.dump(res, open(os.path.join(CACHE, "fx_sweep.json"), "w"), indent=0)
    write_report(outp, res, totals, groups, per_f, cen, feat_moves, missing_ids, (sndt, snd_names))


# the totals of earlier runs (the report's dated table; the row of this run is appended by `report`)
HISTORY = [
    ("2026-12-10", "PB-W-S4FX-CODE, the Studio", 606, 28, 111, 5174, 4223, 285, 666, 547),
    ("2026-12-19", "R4-S4FX-SWEEP's base: release be24d9b5, the same 606 moves", 606, 28, 105, 5174, 4328, 284, 562, 524),
    ("2026-12-20", "R4-S4FX-SWEEP's base, the whole roster (57 fighters)", 1539, 57, 324, 13061, 10207, 729, 2125, 1341),
    ("2026-12-20", "R4-S4FX-SWEEP: reset, inherit, DeadFlash, prop scripts", 1539, 57, 324, 13061, 10251, 766, 2044, 1137),
]


def write_report(outp, res, totals, groups, per_f, cen, feat_moves, missing_ids, sounds=None):
    L = []
    nfx = totals["ok"] + totals["wrong"] + totals["missing"]
    L += ["# Smash 4 FX sweep", "",
          "*Generated by `tools/sm4/s4fxsweep.py report` (docs/porting/fx-sweep.md). The game side is Cemu with the probe's effect log "
          "(every request the effect module took, who asked, every effect-manager slot's start and end); ours is `sm4shsim_fx --fx-sweep` "
          "on the same trace. Game data and the raw runs stay in `$SM_CACHE_DIR/fxsweep/sm4sh/`.*", "",
          "## Totals", "",
          f"- moves: **{totals['moves']}** over **{len(per_f)}** fighters; our sim's motion parted from the game's in {totals['diverged']} of them "
          f"(their later requests are grouped as `sim-diverged`, not as presentation faults)",
          f"- game requests in the moves' windows (the fighter, its weapons, the victim's hit sets): **{nfx}**",
          f"  - matched: **{totals['ok']}**, matched but wrong: **{totals['wrong']}**, missing in ours: **{totals['missing']}**",
          f"- ours-only requests: **{totals['ours-only']}**", "",
          "Matched = same effect id within 3 ticks on the same side. Wrong = matched but at least one of: tick off by 2-3, follow vs placed, "
          "joint, offset, rotation, size, the id resolves to no emitter set (model-only / no entry), not started, drew nothing, only off "
          "screen, joint not in the model, still alive at the end while the game's ended (stuck), life more than max(3, 20 %) off the game's "
          "manager slot.", "",
          ]
    L += ["Totals by run (the same classification; a row's moves are the fighters recorded by then):", "",
          "| run | what | moves | fighters | diverged | game requests | matched | wrong | missing | ours-only |",
          "|---|---|---|---|---|---|---|---|---|---|"]
    for h in HISTORY:
        L.append("| %s | %s | %d | %d | %d | %d | %d | %d | %d | %d |" % h)
    L += ["| %s | this report | %d | %d | %d | %d | %d | %d | %d | %d |" % (
        os.environ.get("S4FX_DATE") or time.strftime("%Y-%m-%d"), totals["moves"], len(per_f), totals["diverged"], nfx, totals["ok"],
        totals["wrong"], totals["missing"], totals["ours-only"]), ""]
    if sounds and sounds[0]["moves"]:
        sn, names = sounds
        ng = sn.get("ok", 0) + sn.get("missing", 0)
        L += ["### Sounds", "",
              f"The scripts' sounds (the game's ACMD sound commands, hooked at their handlers: probe fxlog `snd` rows, from 2026-12-19) "
              f"against ours (`--sfx-out` plays), each side's own, the same id within 3 ticks; {sn['moves']} moves of "
              f"{len(sn['fighters'])} fighters have the game's sound rows (the runs recorded before have none). The game's code sounds (a "
              f"hit's, the common ones) are not hooked: ours' hit sounds are not compared.", "",
              "| game's script sounds | matched | 2-3 ticks off | missing in ours | ours-only | after the sim parted |", "|---|---|---|---|---|---|",
              f"| {ng} | {sn.get('ok', 0)} | {sn.get('late', 0)} | {sn.get('missing', 0)} | {sn.get('ours-only', 0)} | {sn.get('after_div', 0)} |", ""]
        for st, title in (("missing", "The game's script sounds ours never plays"), ("ours-only", "Ours' sounds the game's scripts never play")):
            rows = sorted(sn["ids_" + st].items(), key=lambda kv: (-len(kv[1][1]), -kv[1][0]))[:20]
            if not rows:
                continue
            L += [f"{title} (most moves first):", "", "| id | name (ours) | command | side | moves | plays | e.g. |", "|---|---|---|---|---|---|---|"]
            for i, (n, mvs, cmd, side) in rows:
                L.append(f"| {i} | {names.get(i, '')} | {cmd} | {side} | {len(mvs)} | {n} | {', '.join(sorted(mvs)[:3])} |")
            L.append("")
    L += ["## Cause groups (by moves affected)", ""]
    ranked = sorted(groups.items(), key=lambda kv: (-len(kv[1]["moves"]), -kv[1]["items"]))
    L += ["| # | cause | moves | items | what it is |", "|---|---|---|---|---|"]
    def why(c):
        base = c.split(":")[0]
        w = WHY.get(base, c)
        return w + (f" (its set needs {c.split(':needs-')[1]}, which ours does not play)" if ":needs-" in c else "")
    for i, (c, g) in enumerate(ranked, 1):
        L.append(f"| {i} | `{c}` | {len(g['moves'])} | {g['items']} | {why(c)} |")
    L.append("")
    for i, (c, g) in enumerate(ranked, 1):
        top = ", ".join(f"{k} x{n}" for k, n in g["ids"].most_common(5))
        L += [f"### {i}. `{c}` ({len(g['moves'])} moves, {g['items']} items)", "", why(c) + ".", "",
              "Examples: " + "; ".join(g["examples"]) + ".", "", "Most frequent: " + top + ".", ""]
        note = FIX_NOTES.get(c.split(":")[0], "")
        if note:
            L += [note, ""]
    L += ["## The game's requests ours never makes (most frequent ids)", "",
          "| id | name | asked by | entry | moves | requests |", "|---|---|---|---|---|---|"]
    for (key, name, origin, fn), (n, mvs) in sorted(missing_ids.items(), key=lambda kv: (-len(kv[1][1]), -kv[1][0]))[:30]:
        L.append(f"| {key} | {name} | {origin} | {fn} | {len(mvs)} | {n} |")
    nmod = sum(1 for v in cen["ids"].values() if v.get("model") and not v.get("set"))
    nboth = sum(1 for v in cen["ids"].values() if v.get("model") and v.get("set"))
    L += ["", "## Renderer features the requested sets need and ours lacks", "",
          f"Census (`sm4shfxtool features`) of the {len(cen['features'])} emitter sets named by the {len(cen['ids'])} effect ids the runs asked "
          f"(the game's and ours); {nmod} of those ids are model-only entries and {nboth} are a set plus a model. "
          "A move counts for a feature when one of its requests (matched or missing) names a set that needs it.", "",
          "| feature | ours | moves | sets |", "|---|---|---|---|"]
    feat_sets = collections.defaultdict(set)
    for key, ems in cen["features"].items():
        for e in ems:
            for ft, sup in e["features"]:
                if sup != "ok":
                    feat_sets[(ft, sup)].add(key)
    for (ft, sup), mv in sorted(feat_moves.items(), key=lambda kv: -len(kv[1])):
        L.append(f"| {ft} | {sup} | {len(mv)} | {len(feat_sets[(ft, sup)])} |")
    L += ["", "## Per fighter", "", "| fighter | moves | moves with a fault | ok | wrong | missing | ours-only |", "|---|---|---|---|---|---|---|"]
    for f, c in sorted(per_f.items()):
        L.append(f"| {f} | {c['moves']} | {c['bad_moves']} | {c['ok']} | {c['wrong']} | {c['missing']} | {c['ours-only']} |")
    L += ["", "## Not covered", "", NOT_COVERED, ""]
    with open(outp, "w") as fh:
        fh.write("\n".join(L))
    print(f"s4fxsweep: report -> {outp}")


# where each cause lives and what a fix costs (read from sm4sh_vfx.c / sm4sh_ptcl.c; the estimates are a fix wave's, in agent days)
FIX_NOTES = {
    "model-part": "Code path: `sm4sh_vfx.c model_start` (claim sm4sh.fx.model) plays the entry's model beside its set through "
                  "`sm4sh_effect_model_import`; a row here is a model folder that did not import (`SM_S4FX_LOG=1` prints the error).",
    "model-only": "Code path: `sm4sh_vfx.c model_start`, as `model-part`.",
    "hit-set-ids": "Code path: `sm4sh_vfx.c s4_spawn` VFXH_EV_HIT plays the game's table (claim sm4sh.fx.hit-sets, traced from this "
                   "sweep: a spark set by element and damage, a shock set beside it for normal / cut / sting). Left: PtcCommonHitSweat "
                   "(0x93, no condition found: about 1 in 6 spark hits, likely a random draw), PtcCommonSlipSpark (0x25), the throws' "
                   "hit sets (asked at the throw's own hit, the trace's throw 'hit' of damage 0, not at the release: ours models no such "
                   "hit), hits the sim does not make (Bayonetta's Wicked Weave), and DeadFlash (0x69, the KO blast's: never asked through "
                   "the effect module). A spent projectile's hit plays its sets through the house's ghost hook (claim sm4sh.fx.hit-ghost). "
                   "2026-12-10 (PB-W-S4FX-CODE; 106 moves / 136 items -> 56 / 70): PtcCommonHitSweat is a draw, one normal / cut / sting "
                   "hit in five on a fighter of flesh (77 of 396), at the spark, turned against the victim's facing (claim sm4sh.fx.hit-sweat, "
                   "the shape of Ultimate's lifted rule); ours draws from the hit's seed and logs every eligible hit as a chance (verb 99), "
                   "against which the game's sweats are matched (our draws the game did not make are not ours-only). Left: PtcCommonSlipSpark "
                   "(0x25: 19 of 538 hits with sets, every element, no rule found), DeadFlash (0x69, ours-only: our KO blast's), the "
                   "throws' (Fox's up throw: the lasers' hits, which our sim's bullets do not make), and hits the sim makes elsewhere.",
    "missing-code-request": "The status code's requests (MSC sys calls into the effect module, and the game's own code: flyroll smoke, "
                            "the score aura, a weapon's own requests) are not bound in ours (research/sm4sh/effects.md section 8, "
                            "\"the status code's requests (sys 0x1C)\"). Fix: route the MSC's effect natives to S4VFX events as the ACMD "
                            "commands are (the sim already runs the MSC; `sm4sh_msc_sys*.c`), keyed like the script requests. "
                            "2026-12-09 (PB-W-S4FX-MISSING; 99 moves / 149 items -> 58 / 107 on the same classification): the score aura "
                            "(0xC0) is asked as a KO'd fighter leaves Dead, on the fighter credited (claim sm4sh.fx.score-aura); the 8 left "
                            "are KOs our sim makes at another tick (the victim's divergence, filed here as the request is the attacker's). "
                            "Left: Fox's Blaster bullet (fox:0009) and the other weapons' own code requests (Ness's PK Thunder 0x02 / 0x03, "
                            "Pikachu's Thunder 0x07 / 0x08, Palutena's Autoreticle), the flyroll aura (0x94 / 0x95 on the victim: launches "
                            "about 4.1+ in speed ask it, but not Marth's and Pit's up smashes at 4.66 / 4.37, and not while one is alive: the "
                            "rule is not found), Bayonetta's HiarTwinkle (0x2E, the smash charge), and specials' MSC requests (Lucario's aura "
                            "sphere, Kirby's stone, Cloud's Limit charge): the MSC's sys 0x1C natives are still not bound. "
                            "2026-12-09 (PB-W-S4FX-COND; 58 / 107 -> 46 / 79): the flyroll aura, 3 ticks after the launch's smoke while "
                            "still in that DamageFly at 3.95 a frame or more, none while one lives (claim sm4sh.fx.flyroll-aura: all 18 "
                            "requests matched; Marth's and Pit's up smashes are hit again 2 ticks into the launch); Fox's blaster bullet "
                            "asks fox:0009 on itself as it is made (claim sm4sh.fx.weapon-code). Left: the other weapons' code requests "
                            "(Ness's PK Thunder, Pikachu's Thunder, Palutena's Autoreticle), Bayonetta's HiarTwinkle, the specials' MSC "
                            "requests (sys 0x1C), and KOs at another tick. "
                            "2026-12-10 (PB-W-S4FX-CODE; 53 moves / 98 items -> 26 / 40): the MSC's sys 0x1C natives emit their requests "
                            "(sm4sh_msc_fx.c, claim sm4sh.fx.msc-requests: world point, joint, follow, off by kind / handle, the handle's "
                            "setters; a request answers a handle, which the scripts test before asking again); the weapons' own code by age "
                            "and motion (sm4sh_vfx.c kWeaponCode: Thunder Jolt, PK Flash, PK Thunder's tail, Aura Sphere, Blade Beam, Gordo's "
                            "end) and the fighters' by motion frame (kFighterCode: Bayonetta's HiarTwinkle, Lucario's full charge, Zelda's "
                            "Phantom, PSI Magnet, Stone, Mega Man's full smash charge; shulk_derive: the Monado Arts; claims "
                            "sm4sh.fx.weapon-code, .fighter-code, .monado). Left: KOs at another tick (the score aura, 10), weapons our sim "
                            "does not make or keep (Fox's throw bullets, Pikachu's Thunder cloud and bolt, Palutena's Autoreticle shots and "
                            "Reflect Barrier, Pit's arrow; PK Thunder's end where our weapon is removed otherwise), Sheik's grenade line (placed "
                            "by her own code each tick, not ported), Palutena's reticle mark (her code), Sonic's spring's erase smoke (the "
                            "spring is no weapon of the sweep's: no port), the victim's flyroll smoke on Mario's Super Jump Punch.",
    "missing-acmd-request": "The game ran an ACMD effect command ours did not derive: a command kind `cmd_parse` does not read, a "
                            "condition in the script (ours runs every command of the frame), or the victim's own scripts. "
                            "2026-12-09 (PB-W-S4FX-MISSING; 115 moves / 245 items -> 60 / 127 on the same classification): DOWN_EFFECT, "
                            "EFFECT_COLOR, the WITH_HANDLE / SYNC_PARENT / LIGHT follows and the _WORK forms are read (claims "
                            "sm4sh.fx.more-commands, sm4sh.fx.work-ids: Cloud's sword flare, Bayonetta's Blue arcs and lines); a script "
                            "with no WAIT_LOOP runs once through a looping motion (claim sm4sh.fx.script-clock: Samus's and Sheik's charge "
                            "dust); a spent weapon's hit and electric's 16-round script start their element damage (claim "
                            "sm4sh.fx.damage-element). Left: weapons our sim ends or never makes (Ness's PK Fire pillar 0x07: our PK Fire "
                            "ends at its first hit, the game's pillar hits 5 times more; Link's boomerang 0x0A: ours is gone at 517, the "
                            "game's at 561), the script conditions (Float_Compare(0, 4, 0): Bayonetta's jab and neutral air pick the other "
                            "branch's rotation, her Heel Slide's IS_FLAG the other offset; ours runs the first branch), throws' element "
                            "damage (Lucario's forward throw: a throw's DAMAGE event names no hitbox), the run smoke a dash attack's first "
                            "tick asks from Run's script (0x19, 7 moves), Bayonetta's Wicked Weave set on the smashes (the weave weapon). "
                            "2026-12-09 (PB-W-S4FX-COND; 60 / 127 -> 56 / 119): the effect scripts' IFs read their tests (claim "
                            "sm4sh.fx.cond-facing: Float_Compare(0, 4, 0) is the facing, the else block facing right; IS_FLAG and the work "
                            "compares read the sim's stores); a throw's element damage takes its Throw_Specifier's element (claim "
                            "sm4sh.fx.throw-element: Lucario's forward throw's aura). Left: the weapons above; Bayonetta's Heel Slide's "
                            "IS_FLAG(0x21000013) (its MSC script_133 raises it once the motion frame passes param 0x1A; our sim never "
                            "does: a sim gap); the dash attack's run smoke (ours asks Run's 0x19 a tick early, on Run's last tick, outside "
                            "the move's window: the game runs the old motion's effect script once more on the tick of the change). "
                            "2026-12-20 (R4-S4FX-SWEEP, the whole roster: 1539 moves; items 334 after, gone 81 base -> final): Zero Suit "
                            "Samus's whip (the article's own effect.bin script, run for the owner motion's clip from the frame the article "
                            "came out; kPropRig scripts, claim sm4sh.fx.prop-scripts) takes 65 items out (30 now ok, 28 life-long: the game's "
                            "slot lives a tick, 7 not-started: the air side special). A status change that keeps the motion at frame 0 "
                            "restarts its script (claim sm4sh.fx.motion-reset, Bayonetta's throws). Tried and dropped: running the old "
                            "motion's last advance on a dash attack's first tick (the run smoke 0x19, 14 moves): nothing matched, 5 more "
                            "ours-only.",
    "sim-diverged": "Not a presentation fault: our sim's motion left the game's before the request (from 2026-12-09 the victim's own "
                    "motion too, for its requests: a landing's down smoke at another tick, the hit sets of a hit ours lands elsewhere). "
                    "Fix the move's sim first (its own "
                    "scenario in the suite), then re-run `s4fxsweep.py ours`.",
    "ours-only": "Ours asked an effect the game did not: usually a script condition ours ignores (scan_script runs every command of the "
                 "frame), or the jump smoke / ring ours derives from the jump motions (claim sm4sh.fx.jump, inferred). 2026-12-09 "
                 "(PB-W-S4FX-COND; 45 / 139 -> 34 / 101, also offset 20 / 33 -> 7 / 19 and rotation 18 / 26 -> 4 / 9): the effect "
                 "scripts' IFs now read their tests (claim sm4sh.fx.cond-facing; `S4FX_COND_LOG=1` prints them). Left: a long tail of "
                 "specials (Cloud's Cleaving Smoke in the air 10, Mega Man's Leaf Shield, Lucario's, Samus's missile), most of them "
                 "status-code branches ours does not follow. 2026-12-20 (R4-S4FX-SWEEP, "
                 "the whole roster; 1341 ours-only requests -> 1137 overall, this group 158 items gone, 7 new): a motion started "
                 "with an inherited frame (a throw's frame taken from the grab's, Zelda's throws) no longer runs its script's frames "
                 "below it (claim sm4sh.fx.inherit-skip); the KO blast's DeadFlash (0x69) is the house's KO look, not a request "
                 "(KO_LOOK_IDS: 44 items on the 606-move base).",
    "life-short": "Our instance ends earlier than the game's manager slot (more than max(3, 20 %)). The slot also holds the entry's model "
                  "when it has one (`model-part`), so check those first; otherwise the emitters' life / fade rules in `sm4sh_ptcl.c`. "
                  "Settled (PB-W-S4FX-LIFE, claim sm4sh.fx.emitter-hold): an emitter with the record's flag bit 0x00800000 is held: "
                  "its particles still end at their random life (the vertex program hides them), but the emitter and the slot live to "
                  "the emission window's end + the full life + 3; ours holds them the same way (EF_HOLD). What is left here: sets "
                  "the game terminates by fading while ours kills, endless sets, models, child emitters. 2026-12-09 (PB-W-S4FX-LIFE2; "
                  "70 / 105 -> 55 / 88 on the same base, all 22 fighters): an effect table entry's extra record names its set (the "
                  "whirlwinds' PtcCommonWhirlwind, claim sm4sh.fx.efc-extra) and a still same-distance emitter emits by its rate "
                  "(claim sm4sh.fx.same-dist-still): the whirlwinds' 29 .. 31 (33 items); placed models no longer hold in hitlag (the "
                  "whirlwinds' old matches were that hold); LAST_EFFECT_SET_RATE (claim sm4sh.fx.rate). Left: the status change's "
                  "Terminate is not universal (Zelda's grab sets 0x00, 17 items, live through Catch -> CatchPull -> CatchWait -> Throw "
                  "and Kirby's jump smoke through Jump -> AttackAir, 8: ours fades them at the change; the rule, likely the status's "
                  "effect keep in its init, is not read); Link's boomerang trail 0x0A (10: our boomerang dies 44 ticks early, a sim "
                  "gap); Pit's arrow flash; script conditions on the sim's state (Ike's Eruption charge int, Zelda's Phantom flag). "
                  "2026-12-09 (PB-W-S4FX-KEEP; 56 / 89 -> 25 / 40 on the same base, 20 items of them now `life-after-div`): the "
                  "status change's fade was not the fault: a held emitter (EF_HOLD) faded lives its hold out, as the game's slot does "
                  "(claim sm4sh.fx.fade-hold: Zelda's grab sets 28, Kirby's jump smoke 43); an .efc entry with flag 0x10 runs its "
                  "model until ended (claim sm4sh.fx.efc-loop: Ike's Eruption flare model 67); EFFECT_OFF(0x4000, 0) is read (Pit's "
                  "rapid jab end). Left: Link's boomerang (a sim gap), Pit's arrow flash, the flyroll aura's model, Shulk's Monado "
                  "circle model (it outlives two status changes in the game, ours ends it at the first: models fade by the status "
                  "change's rule only in part, open), the rapid jabs' shock waves where our sim lands an extra hit (Kirby's 464: the "
                  "third set ends the oldest, a sim gap).",
    "life-long": "Our instance outlives the game's slot: a kill or the end with the motion ours misses, or the emitters' life. "
                 "2026-12-09 (PB-W-S4FX-LIFE2; 89 / 137 -> 44 / 65 on the same base): Terminate_Graphic_Effect / EFFECT_OFF_KIND with "
                 "its first flag kills at once, the rest fade (claim sm4sh.fx.off-kind-kill); two hit sets of a kind per victim, a "
                 "third ends the oldest (claim sm4sh.fx.hit-cap: the jabs' shock waves); the flyroll aura's particles end 3 ticks after "
                 "its model and a new hit stops the tumble smoke (claims sm4sh.fx.flyroll-aura, -smoke); placed models run through "
                 "hitlag (the crown, the smash impacts); LAST_EFFECT_SET_RATE (Sheik's up air, the arcs); Fox's bullet model runs "
                 "while the bullet lives. Left: sim gaps (Fox's throw bullets fly level and never hit; Link's boomerang, Ness's PK "
                 "Fire, Bayonetta's neutral special staying in its loop), the Suikomi (Kirby's and Dedede's inhale, ours 49 / 51 "
                 "against 14 / 18: an end ours misses), Sonic's spin winds, Zelda's Din's Fire. 2026-12-09 (PB-W-S4FX-KEEP; 42 / 64 -> "
                 "15 / 26 on the same base, 28 items of them now `life-after-div`): a set faded at a status change runs through "
                 "the hitlag (a script's fade still holds; claim sm4sh.fx.fade-hold); a removed weapon's effects end at once "
                 "(claim sm4sh.fx.weapon-removed-kill: Link's arrow ring, Ness's PK Thunder, Pit's arrow). The inhale, Sonic's spin "
                 "winds and Din's Fire are sim gaps (`life-after-div`): our Kirby and Dedede never catch Fox (the game's 0x159 "
                 "swallow, then the end that kills the set), our Sonic's spin states part at the hit, our Din never explodes "
                 "(the game removes it at 460 and its DinTama with it). Left: Fox's throw bullets (a sim gap), Link's boomerang, "
                 "Zelda's Phantom start.",
    "life-after-div": "Not a presentation fault (from 2026-12-09, PB-W-S4FX-KEEP): the request matched before our sim parted, but its "
                      "end did not, and the earlier of the two ends is past the divergence: what ended it (a status change, a "
                      "script's kill on the motion's clock, a weapon's removal, a hit) is the sim's. Cloud's up throw (our throw has no "
                      "hitlag and another rate, so the arc's kill-at-once lands 4 ticks early), the inhales, Sonic's spins, Din's "
                      "Fire, the Monado circles. Fix the move's sim first.",
    "stuck": "Our instance is still alive at the run's end while the game's slot ended: an endless set the game kills (status end, "
             "EFFECT_OFF_KIND, a follow request's Terminate) and ours never does. Check `s4_step`'s end rules for the request kind. "
             "2026-12-09 (PB-W-S4FX-LIFE2): the 6 left are sim gaps (Bayonetta's neutral special never leaves its loop status 347 in "
             "our sim, the game's MSC kills the circle at 348; Ness's PK Thunder lives on) or ends a tick or two past the run's end "
             "(the KO blast 0x16, a flyroll smoke).",
    "endless-sound": "A looping sound of the fighter never stopped in ours (the sound side, `sm4sh_sound.c`): check its stop "
                     "against the scripts' Stop_Sound_Effect and the status end. 2026-12-09 (PB-W-S4FX-LIFE2): a loop started in the "
                     "status the fighter is still in at the run's end is not counted (Cloud's Limit Charge loop, held to the run's end "
                     "in the game too: the 2 there were): 0 left.",
    "off-screen": "Drew only outside the sweep's view. 2026-12-09 (PB-W-S4FX-LIFE2; 12 / 76 -> 2 / 29): the view frames every "
                  "fighter as the game's camera does (it was fixed on the stage's middle: a launched victim's damage effects, the "
                  "darkness, electric and aura rounds, read as off screen). Left: projectiles that fly out of the view (Pit's arrow "
                  "flash, Link's boomerang trail): the game's camera does not follow them either.",
    "joint-missing": "The request's joint number has no bone in the model (`sm4sh_joint_bone` < 0): ours draws it at the root.",
}
NOT_COVERED = """- Fighters: this run covers only the fighters in the per-fighter table (Mario, Link, Fox, Pikachu, two of Samus's moves).
  The recording was stopped on 2026-12-08 after 110 moves: each Cemu launch became the front app for its whole run (about 20 s
  every 22 s) although it is started hidden (`open -g -j`, CEMU_PROBE_PARK_WINDOW). The rest of the 20-fighter subset is
  `tools/sm4/s4fxsweep.py game` again (it resumes), but only once Cemu no longer activates itself: verify first with a
  2-minute `lsappinfo front` log. The whole roster: `--fighters all` (~10.5 minutes of Cemu a fighter).
- Frames (level 3): only one sample, Mario's Fireball hit (`tools/sidebyside.py --game sm4sh --scenario sp_mario_n_hit --ticks
  408-420 --every 4`, the cached game frames): at the hit the game draws the fire hit set's burst on Fox where ours shows none yet
  (`hit-set-ids`), and our Fireball is a long smear where the game's is a compact ball (`life-short` / the set's look). The other
  groups' samples need new Cemu captures, which wait for the activation fix.
- What an effect looks like over time (colour, alpha, texture animation, a model's animation): only "drew inside the view" and its
  life are checked; frames are a sample (level 3) and the playtest.
- The world place of a game request: the game logs the request's arguments (joint, offset, rotation, size), not where its set
  stood; a placement fault shows as a wrong joint / offset / follow kind, or in the frames.
- Effects of the stage, the item system and the entrance (the window starts at the move's input); the victim's effects other than
  the requests the game logged for it (its damage smoke / fire count, its own scripts are not run against ours in detail).
- Sword trails (Sword_Glow) and colour overlays (Color_Overlay, Flash_Light_Effect): not effect-module requests in the game; ours
  logs them as requests (verb 3 / 5) and they show as ours-only.
- Sounds: the probe logs the game's ACMD sound commands (Sound_Effect and kin) since 2026-12-19, not sounds a status's code plays, and not stops: a looping sound never stopped is not seen."""


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=["gen", "game", "ours", "census", "report", "all"])
    ap.add_argument("--fighters", default=",".join(SUBSET), help="comma list, or 'all' (default: the 20-fighter subset)")
    ap.add_argument("-o", "--out", default=os.path.join(ROOT, "research/sm4sh/fx_sweep.md"))
    a = ap.parse_args()
    fighters = ROSTER if a.fighters == "all" else a.fighters.split(",")
    os.makedirs(RUNS, exist_ok=True)
    if a.cmd in ("gen", "all"):
        gen(fighters)
    if a.cmd in ("game", "all"):
        game(fighters)
    if a.cmd in ("ours", "all"):
        ours(fighters)
    if a.cmd in ("census", "all"):
        census()
    if a.cmd in ("report", "all"):
        report(a.out)


if __name__ == "__main__":
    main()
