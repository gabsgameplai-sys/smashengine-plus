#!/usr/bin/env python3
"""ultfxinv.py: a fighter's effect and sound inventory, move by move, the game's requests against ours (docs/porting/ult-effects/FORMAT.md).

    tools/ult/ultfxinv.py FIGHTER SESSION_DIR [--sim build/ultimatesim] [--md OUT.md] [--port 0]

SESSION_DIR holds the game's runs of the fighter's scenarios (tests/ultimate/sp_<fighter>_*.txt) made with
`probes/switch/run_probe.py --headless --fxlog --soundlog --session SESSION_DIR ...`: <scenario>.jsonl (the trace)
and <scenario>.jsonl.log (the plugin's `fxl` / `snd` lines). Each scenario is run through tools/suite.sh's own
command for it (its env and options; `--raw`: plain ultimatesim) with --fx-out / --sfx-out against that trace. Every effect start (req / req_on_joint / req_follow / ...) and every
sound play of the fighter (its port; its weapons' effects, port -1, count as its own) is put under the status the
game's trace shows the fighter in at that tick, and matched with ours by name within +-TOL records after the
usual one-record shift (ours = the game's + 1). The table lists, per status: the game's effects and sounds, the
ones we start too, the ones we miss and the ones only we start. Names come from the effect packages
(ulteffecttool list) and data/ParamLabels.csv.

Exit status 0; the table is the result. Needs ULTX (the user's extracted game data) like ultimatesim.
"""
import argparse
import collections
import json
import os
import subprocess
import sys
import tempfile
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
FX_START = {"req", "req_on_joint", "req_follow", "req_attach_ground", "req_time", "req_time_follow", "req_emit", "req_continual"}
SE_PLAY = {"play_se", "play_sequence", "play_fly_voice", "play_status_se", "play_se_remain", "play_se_no3d", "play_landing_se", "play_down_se", "play_damage_se", "play_hit_se"}
TOL = 2


def suite_run(sim, s, trace, fxp, sep, tmp, env):
    """Run scenario s the way tools/suite.sh does (its env: ULT_LUA=all for sp_*, ULT_REBEL_FILL for Joker's Arsene
    recordings, ...; its harness options) against the session's trace, with --fx-out / --sfx-out. Without it a scenario
    the suite runs on the interpreter or with a replayed forced draw gives another match (Joker never summoned Arsene)."""
    tr = os.path.join(tmp, "tr", "ultimate")
    os.makedirs(tr, exist_ok=True)
    link = os.path.join(tr, s + ".jsonl")
    if not os.path.exists(link):
        os.symlink(os.path.abspath(trace), link)
    e = dict(env, SUITE_ONLY="^%s$" % s)
    subprocess.run([os.path.join(ROOT, "tools", "suite.sh"), "-j", "1", "-b", os.path.dirname(os.path.abspath(sim)),
                    "-o", os.path.join(tmp, "suite"), "-t", os.path.join(tmp, "tr"), "ultimate", "--", "--fx-out", fxp, "--sfx-out", sep],
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=e)


def labels():
    out = {}
    p = os.path.join(ROOT, "data", "ParamLabels.csv")
    if os.path.exists(p):
        for line in open(p, errors="replace"):
            h, _, n = line.strip().partition(",")
            if h.startswith("0x"):
                out[int(h, 16)] = n
    return out


def eff_names(fighter, env):
    out = {}
    tool = os.path.join(ROOT, "build", "ulteffecttool")
    for pkg in (fighter, "common"):
        try:
            r = subprocess.run([tool, pkg, "list"], capture_output=True, text=True, env=env, timeout=120)
        except (OSError, subprocess.TimeoutExpired):
            continue
        for line in r.stdout.splitlines():
            p = line.split()
            if len(p) >= 3 and p[2].startswith("0x"):
                out[int(p[2], 16) & 0xFFFFFFFFFF] = p[1]
    return out


def game_rows(log, port):
    """The game's effect starts and sound plays of the fighter. Two log conventions are undone here (PB-X-HITFX, claim ult.audio.nested-wrapper-log):
    - the wrappers (play_landing_se, play_down_se, play_step, play_step_flippable ...) end in a nested play_se of the same label, logged as the next call
      (n + 1, same tick and port): one sound, not two (224 of 224 landings, 30 of 30 down sounds, 140 of 140 steps over 65 session logs);
    - a hit's sound (the play_se nested in play_hit_se) is logged on whichever port's module played it, the attacker's for some hits (a counter's) and the
      victim's for most: it counts for the fighter on either port, as our "hit" rows do (our_rows)."""
    fx, se = [], []
    prev = None   # the last snd call (n order)
    hit_chain = None   # (tick, n) of the last play_hit_se or the play_damage_se right after it
    for line in open(log, errors="replace"):
        if line.startswith("fxl "):
            r = json.loads(line[4:])
            if r.get("op") in FX_START and r.get("port") in (port, -1) and r.get("hash"):
                fx.append((r["t"], int(r["hash"], 16) & 0xFFFFFFFFFF))
        elif line.startswith("snd "):
            r = json.loads(line[4:])
            lab = int(r["a"][0], 16) & 0xFFFFFFFFFF if r.get("a") else None
            nested = (prev is not None and prev.get("n") == r.get("n", -2) - 1 and prev.get("t") == r.get("t") and prev.get("port") == r.get("port")
                      and prev.get("a") and (int(prev["a"][0], 16) & 0xFFFFFFFFFF) == lab and prev.get("op") in SE_PLAY)
            # (play_hit_se, then play_damage_se on the same tick, then the hit's own play_se: sp_cloud_hit 333 n 22 / 23 / 24)
            after_hit = (prev is not None and prev.get("op") in ("play_hit_se", "play_damage_se") and prev.get("n") == r.get("n", -2) - 1 and prev.get("t") == r.get("t")
                         and hit_chain == (r.get("t"), prev.get("n")))
            if r.get("op") in SE_PLAY and lab is not None and not nested and (r.get("port") == port or (after_hit and r.get("op") == "play_se")):
                se.append((r["t"], lab))
            if r.get("op") == "play_hit_se" or (r.get("op") == "play_damage_se" and hit_chain == (r.get("t"), r.get("n", -2) - 1)):
                hit_chain = (r.get("t"), r.get("n"))
            prev = r
    return fx, se


def states(trace, port):
    st = {}
    for line in open(trace):
        r = json.loads(line)
        for f in r.get("fighters", []):
            if f.get("port") == port:
                st[r["tick"]] = f.get("state_name") or str(f.get("state"))
    return st


def our_rows(fxp, sep, port, nfighters):
    fx, se = [], []
    for line in open(fxp):
        if not line.startswith("{"):
            continue
        r = json.loads(line)
        if r.get("op") != "start" or not r.get("hash"):
            continue
        ent = r.get("ent", -1)
        if ent == port or ent >= nfighters:   # (the fighter, or an article: weapons count as the fighter's)
            fx.append((r["t"] - 1, int(r["hash"], 16) & 0xFFFFFFFFFF))
    rows = [json.loads(line) for line in open(sep) if line.startswith("{")]
    # a weapon's own hit sound (attr 0xFE: ult_sound_native.c plays it as its own event, on the victim's port, as the game's nested play_se after
    # play_damage_se): the victim's play on the hit's tick counts as the fighter's (PB-E3-SI: Simon's cross, se_simon_special_s06)
    own_hit = {(r["tick"], r.get("port")) for r in rows if r.get("type") == "hit" and r.get("attr") == 0xFE and
               (r.get("attacker") == port or r.get("attacker", -1) >= nfighters)}
    for r in rows:
        if r.get("type") == "play" and r.get("port") != port and (r["tick"], r.get("port")) in own_hit and r.get("label"):
            se.append((r["tick"] - 1, int(r["label"], 16) & 0xFFFFFFFFFF))
        elif r.get("type") == "play" and r.get("port") == port and r.get("label"):
            se.append((r["tick"] - 1, int(r["label"], 16) & 0xFFFFFFFFFF))
        elif r.get("type") == "hit" and (r.get("port") == port or r.get("attacker") == port or r.get("attacker", -1) >= nfighters) and (r.get("label") or r.get("name")):
            # (a hit's sound: the fighter's whichever port it is filed under, as game_rows counts the game's; ours carry the name, not always the label)
            se.append((r["tick"] - 1, int(r["label"], 16) & 0xFFFFFFFFFF if r.get("label") else h40(r["name"])))
    return fx, se


def h40(name):
    return (zlib.crc32(name.lower().encode()) | (len(name) << 32)) & 0xFFFFFFFFFF


def match(game, ours):
    used = [False] * len(ours)
    hit, miss = [], []
    for t, h in game:
        k = next((i for i, (u, g) in enumerate(ours) if not used[i] and g == h and abs(u - t) <= TOL), -1)
        if k >= 0:
            used[k] = True
            hit.append((t, h))
        else:
            miss.append((t, h))
    extra = [o for i, o in enumerate(ours) if not used[i]]
    return hit, miss, extra


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("fighter")
    ap.add_argument("session")
    ap.add_argument("--sim", default=os.path.join(ROOT, "build", "ultimatesim"))
    ap.add_argument("--md")
    ap.add_argument("--port", type=int, default=0)
    ap.add_argument("--raw", action="store_true", help="run plain ultimatesim, not the suite's command (its env and options)")
    a = ap.parse_args()
    env = dict(os.environ)
    lab = labels()
    names = eff_names(a.fighter, env)

    def nm(h):
        return names.get(h) or lab.get(h) or "0x%010x" % h

    rows = collections.OrderedDict()   # (scenario, status) -> [game fx, hit fx, miss fx, extra fx, game se, hit se, miss se, extra se]
    scen = sorted(f[:-6] for f in os.listdir(a.session) if f.endswith(".jsonl") and os.path.exists(os.path.join(a.session, f + ".log")))
    with tempfile.TemporaryDirectory() as tmp:
        for s in scen:
            inp = os.path.join(ROOT, "tests", "ultimate", s + ".txt")
            trace = os.path.join(a.session, s + ".jsonl")
            if not os.path.exists(inp):
                continue
            fxp, sep = os.path.join(tmp, s + ".fx"), os.path.join(tmp, s + ".se")
            if not a.raw:
                suite_run(a.sim, s, trace, fxp, sep, tmp, env)
            if not os.path.exists(fxp):
                if not a.raw:
                    print("%s: the suite does not run it; plain ultimatesim (no suite env)" % s, file=sys.stderr)
                subprocess.run([a.sim, "--inputs", inp, "--trace", trace, "--fx-out", fxp, "--sfx-out", sep, "--out", os.devnull],
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=env)
            if not os.path.exists(fxp):
                print("skip %s: ultimatesim wrote nothing" % s, file=sys.stderr)
                continue
            nf = 0
            with open(trace) as f:
                nf = len(json.loads(f.readline()).get("fighters", []))
            st = states(trace, a.port)
            gfx, gse = game_rows(trace + ".log", a.port)
            ofx, ose = our_rows(fxp, sep, a.port, max(nf, 2))
            for kind, g, o in (("fx", gfx, ofx), ("se", gse, ose)):
                hit, miss, extra = match(g, o)
                for lst, col in ((g, 0), (hit, 1), (miss, 2), (extra, 3)):
                    for t, h in lst:
                        key = (s, st.get(t, st.get(t + 1, "?")))
                        if key[1] in ("DEMO", "ENTRY", "?"):   # (the entrances: the other fighter's arrival is port -1 too)
                            continue
                        r = rows.setdefault(key, [collections.Counter() for _ in range(8)])
                        r[col + (4 if kind == "se" else 0)][nm(h)] += 1

    def fmt(c):
        return ", ".join(("%s x%d" % (k, v) if v > 1 else k) for k, v in sorted(c.items())) or "-"

    out = ["| scenario | status | effects (game) | effects missing | effects only ours | sounds (game) | sounds missing | sounds only ours |",
           "|---|---|---|---|---|---|---|---|"]
    tot = [0] * 8
    for (s, stn), r in rows.items():
        out.append("| %s | %s | %s | %s | %s | %s | %s | %s |" % (s, stn, fmt(r[0]), fmt(r[2]), fmt(r[3]), fmt(r[4]), fmt(r[6]), fmt(r[7])))
        for i in range(8):
            tot[i] += sum(r[i].values())
    out.append("")
    out.append("Totals: effects %d requested by the game, %d matched, %d missing, %d only ours; sounds %d played by the game, %d matched, %d missing, %d only ours."
               % tuple(tot))
    text = "\n".join(out) + "\n"
    if a.md:
        open(a.md, "w").write(text)
    sys.stdout.write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
