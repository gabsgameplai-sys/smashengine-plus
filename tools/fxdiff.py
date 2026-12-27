#!/usr/bin/env python3
"""fxdiff: the effects, shakes and quakes Brawl spawns per tick (Dolphin probe) against what our engine spawns.

  tools/fxdiff.py GAME.fx.jsonl [OURS.fx.jsonl] [--ticks A-B] [--tol N] [--ec] [--ctx] [--efls FILE] [--json]

GAME.fx.jsonl is the Dolphin probe's sidecar (`BRAWL_PROBE_FX=1`, next to the trace: NAME.exp.fx.jsonl; probes/dolphin/brawl_probe.c,
docs/porting/brawl-facts.md "Effect-spawn probe"). OURS.fx.jsonl is `brawlsim ... --fx-out FILE`. With only the first file it lists what
the game spawns. Lines are matched on (owner port, effect id), the same tick first, then within --tol ticks (default 2). Prints per
tick: matched, only-in-game, only-in-ours. Sections:

  spawn   an effect request with an id (soEffectModuleImpl::req*, reqFollow, reqEmit...) against our script events (0x1100..) -- ids are
          resolved to the EFLS names (ef_common / ef_<fighter>) from `brawlefls` (cached in the cache drive)
  body    soEffectModuleImpl::reqCommon: the owner's own common-effect script (shock/flame on the victim, ...), by script index
  screen  reqScreen (full-screen flash), shake (soShakeModuleImpl::req), quake (camera), trace (reqAfterImage: sword trails)
  house   our generic hit spark (vfx_house.c), which the game has no counterpart of: the game's own hit effects are the `spawn` lines
          whose "from" is reqCommonEffectParam (shown with --ctx beside it: the damage-effector calls that led to them)

  life    how long each effect lives: the probe's slot scan (`BRAWL_PROBE_FX=ec,life`: ecNew / ecEnd / ecAlive, the tick a slot first holds the
          effect and the first tick it does not) against OURS.life.jsonl (`brawlsim --fx-life-out`: our Brawl adapter run headless, vNew / vEnd
          / vAlive). With --life FILE: effects of the same id born within --tol ticks are paired and their lifetimes compared (a difference of
          more than --life-tol, default 1 tick, is "LIFE DIFF"); a game effect still alive at the end of the run is "alive". Per-effect rows
          only for the ids both sides know; game-only / ours-only effects are listed with their lifetimes.

--ec adds the ecMgr::setEffect chokepoint rows (every request, whoever made it; for coverage checks). --ctx shows the effector call rows
(dmgReq*: the context of a hit's effects, not spawns).
"""
import argparse
import json
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EFLS_CACHE = os.path.join(os.path.expandvars("$SM_CACHE_DIR"), "fxprobe/efls.txt")

SPAWN_FNS = {"req", "req2D", "reqNode", "reqNodeRef", "reqAttachGround", "reqFollow", "reqContinual", "reqTime", "reqTimeFollow", "reqEmit"}
OURS_SPAWN = {"gfx1100", "gfx1101", "gfx1102", "gfx111A", "gfx111B", "gfx111C"}
ELEMENTS = {0: "normal", 1: "magic?", 2: "slash", 3: "electric", 4: "freeze", 5: "flame", 6: "coin", 7: "punch?", 8: "kick?", 9: "slap?", 14: "water?",
            15: "darkness?"}


def load(path):
    out = []
    with open(path) as f:
        for line in f:
            line = line.strip()
            if line:
                r = json.loads(line)
                # HitNormalB (ef_common 81) is the coin-flip twin of HitNormalA (1) in reqCommonEffectParam: one effect for the diff
                if r.get("file") == 0 and r.get("id") == 81:
                    r["id"] = r["idx"] = 1
                out.append(r)
    return out


def fighter_names():
    names = {}
    try:
        txt = open(os.path.join(ROOT, "engine/games/brawl/brawl_fighters.h")).read()
    except OSError:
        return names
    for m in re.finditer(r'\{\s*"([a-z0-9_]+)",\s*(0x[0-9A-Fa-f]+|\d+),', txt):
        names[int(m.group(2), 0) + 1] = m.group(1)
    names[0] = "common"
    return names


class Names:
    def __init__(self, path):
        self.efls = {}
        self.files = fighter_names()
        if os.path.exists(path):
            for line in open(path):
                p = line.split()
                if len(p) >= 3:
                    self.efls[(int(p[0]), int(p[1]))] = p[2]

    def eid(self, file, idx):
        fn = "ef_common" if file == 0 else "ef_" + self.files.get(file, "file%d" % file)
        n = self.efls.get((file, idx))
        return "%s[%d]%s" % (fn, idx, (" " + n) if n and n != "-" else (" (model)" if n == "-" else ""))


def classify(r):
    """(section, key, label) of a record; section None = context only."""
    fn = r["fn"]
    if fn in SPAWN_FNS or fn in OURS_SPAWN:
        i = r.get("id", -1)
        if i == 81:   # HitNormalB: reqCommonEffectParam picks it or HitNormalA (1) on a coin flip of the game's effect RNG: one key
            i = 1
        return "spawn", (r.get("owner", -1), i), fn
    if fn == "gfx1115":
        return "term", (r.get("owner", -1), r.get("id", -1)), fn
    if fn == "reqCommon":
        return "body", (r.get("owner", -1), r["r"][0]), fn
    if fn == "reqScreen":
        return "screen", (r.get("owner", -1), r["r"][0]), fn
    if fn == "shakeReq":
        return "shake", (r.get("owner", -1), r["r"][0]), fn
    if fn == "cmReqQuake":
        return "quake", (r.get("owner", -1), 0), fn
    if fn in ("reqAfterImage", "gfx1103", "gfx1104"):
        return "trace", (r.get("owner", -1), 0), fn
    if fn == "houseSpark":
        return "house", (r.get("owner", -1), r.get("element", 0)), fn
    if fn == "ecSetEffect":
        return "ec", (-1, r.get("id", -1)), fn
    if fn.startswith("dmgReq"):
        return "ctx", (r.get("owner", -1), 0), fn
    return "other", (r.get("owner", -1), 0), fn


def describe(r, sec, names):
    fn = r["fn"]
    bits = []
    if "id" in r:
        bits.append(names.eid(r["file"], r["idx"]))
    if sec == "body":
        bits.append("script index %d" % r["r"][0])
    if sec == "screen":
        bits.append("screen index %d" % r["r"][0])
    if sec == "shake":
        bits.append("kind %d, %d frames" % (r["r"][0], r["r"][1]))
    if sec == "house":
        bits.append("element %d (%s)" % (r["element"], ELEMENTS.get(r["element"], "?")))
    if "node" in r:
        bits.append("bone %d" % r["node"])
    if "scale" in r and r["scale"] is not None:
        bits.append("scale %.3g" % r["scale"])
    if r.get("art") is not None:
        bits.append("art %s" % (r.get("art_name") or r["art"]))
    if "from" in r:
        bits.append("by %s" % ("script" if r.get("script") else (r["from"] or r.get("lr", "?"))))
    if "pos" in r:
        bits.append("pos (%s)" % ", ".join("%.3g" % v for v in r["pos"]))
    return "%s %s" % (fn, "; ".join(bits))


def life_section(game, ours, keep, tol, life_tol, names):
    """Pair the game's effect slots (ecNew .. ecEnd) with our adapter's instances (vNew .. vEnd) on id and birth tick; compare lifetimes."""
    owner = {r["handle"]: r.get("owner", -1) for r in game if r["fn"] == "ecSetEffect" and "handle" in r}
    ends = {r["handle"]: r for r in game if r["fn"] in ("ecEnd", "ecAlive")}
    G = []
    for r in game:
        if r["fn"] != "ecNew" or not keep(r):
            continue
        e = ends.get(r["handle"])
        G.append({"id": r["file"] << 16 | r["idx"], "born": r["born"], "life": (e["tick"] - r["born"]) if e else None, "alive": e is None or e["fn"] == "ecAlive",
                  "owner": owner.get(r["handle"], -1), "attached": r.get("parent", 0) != 0, "node": r.get("node")})
    O, openo = [], []
    for r in ours:
        if r["fn"] == "vNew":
            openo.append(r)
        elif r["fn"] in ("vEnd", "vAlive"):
            # the oldest open instance of that id whose age fits (instances of one id end in birth order for equal lifetimes)
            cand = [n for n in openo if n["id"] == r["id"] and n["owner"] == r["owner"]]
            if not cand:
                continue
            n = cand[0]
            openo.remove(n)
            if not keep(n):
                continue
            O.append({"id": r["id"], "born": n["tick"], "life": r["tick"] - n["tick"], "alive": r["fn"] == "vAlive", "owner": r["owner"], "why": r.get("why", ""),
                      "model": r.get("model"), "mlife": r.get("mlife")})
    lines, bad = [], 0
    used = set()
    pairs = []
    for g in sorted(G, key=lambda x: x["born"]):
        best = None
        for i, o in enumerate(O):
            if i in used or o["id"] != g["id"] or abs(o["born"] - g["born"]) > tol:
                continue
            if best is None or abs(o["born"] - g["born"]) < abs(O[best]["born"] - g["born"]):
                best = i
        if best is None:
            continue
        used.add(best)
        pairs.append((g, O[best]))
    pg = {id(p[0]) for p in pairs}
    for g, o in pairs:
        gl, ol = g["life"], o["life"]
        diff = (gl is None or abs(gl - ol) > life_tol) and not (g["alive"] and o["alive"])
        if diff:
            bad += 1
        lines.append("  %s t%d p%s %s: life game %s, ours %s (%s)%s" % ("LIFE DIFF" if diff else "matched  ", g["born"], g["owner"], names.eid(g["id"] >> 16, g["id"] & 0xFFFF),
                                                                      ("%d%s" % (gl, "+ (alive)" if g["alive"] else "")) if gl is not None else "?",
                                                                      "%d%s" % (ol, "+ (alive)" if o["alive"] else ""), o.get("why") or "",
                                                                      "  [game: %s]" % ("world" if not g["attached"] else "attached node %s" % g["node"])))
    ids_o = {o["id"] for o in O}
    ids_g = {g["id"] for g in G}
    for g in G:
        if id(g) in pg:
            continue
        # only the ids our engine also plays: the rest are effects it does not spawn (that is the spawn section's business)
        if g["id"] in ids_o:
            lines.append("  GAME ONLY t%d p%s %s: life %s" % (g["born"], g["owner"], names.eid(g["id"] >> 16, g["id"] & 0xFFFF), g["life"]))
    for i, o in enumerate(O):
        if i not in used and o["id"] in ids_g:
            lines.append("  OURS ONLY t%d p%s %s: life %s (%s)" % (o["born"], o["owner"], names.eid(o["id"] >> 16, o["id"] & 0xFFFF), o["life"], o.get("why") or ""))
    return lines, bad


def parse_ticks(s):
    if not s:
        return None
    a, _, b = s.partition("-")
    return int(a), int(b or a)


def match(game, ours, tol):
    """Pair game and our records of one section on key: same tick first, then within tol. -> (pairs, only_g, only_o)."""
    gl, ol = list(game), list(ours)
    pairs = []
    for dt in range(0, tol + 1):
        for sgn in ((0,) if dt == 0 else (1, -1)):
            for g in list(gl):
                for o in ol:
                    if g[1] == o[1] and o[0]["tick"] - g[0]["tick"] == dt * sgn:
                        pairs.append((g, o))
                        gl.remove(g)
                        ol.remove(o)
                        break
    # a second pass for the body without a port: the probe logs owner -1 for a second body (Nana), we log the player's port
    for dt in range(0, tol + 1):
        for sgn in ((0,) if dt == 0 else (1, -1)):
            for g in list(gl):
                if g[1][0] != -1:
                    continue
                for o in ol:
                    if g[1][1:] == o[1][1:] and o[0]["tick"] - g[0]["tick"] == dt * sgn:
                        pairs.append((g, o))
                        gl.remove(g)
                        ol.remove(o)
                        break
    return pairs, gl, ol


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("game")
    ap.add_argument("ours", nargs="?")
    ap.add_argument("--ours", dest="ours_opt", help="same as the second positional")
    ap.add_argument("--ticks", help="A-B, only these ticks")
    ap.add_argument("--hits", type=int, metavar="W", help="only ticks from 1 before to W after each hit event of the game's trace (NAME.exp.jsonl beside the fx file)")
    ap.add_argument("--tol", type=int, default=2)
    ap.add_argument("--life", metavar="FILE", help="our effect lifetimes (brawlsim --fx-life-out): adds the life section")
    ap.add_argument("--life-tol", type=int, default=1, help="a lifetime difference above this many ticks is a LIFE DIFF (default 1)")
    ap.add_argument("--ec", action="store_true", help="include the ecMgr::setEffect chokepoint rows")
    ap.add_argument("--ctx", action="store_true", help="include the damage-effector call rows")
    ap.add_argument("--efls", default=EFLS_CACHE)
    ap.add_argument("--json", action="store_true", help="the diff as JSON (sections -> matched/only_game/only_ours)")
    a = ap.parse_args()
    a.ours = a.ours or a.ours_opt
    names = Names(a.efls)
    if not names.efls:
        print("fxdiff: no EFLS name table at %s (ids print without names); make it with: build/brawlefls ISO > %s" % (a.efls, a.efls), file=sys.stderr)
    rng = parse_ticks(a.ticks)
    hit_ticks = set()
    if a.hits is not None:
        trace = re.sub(r"\.fx\.jsonl$", ".jsonl", a.game)
        try:
            for line in open(trace):
                r = json.loads(line)
                if any(e.get("type") == "hit" for e in r.get("events", [])):
                    hit_ticks.update(range(r["tick"] - 1, r["tick"] + a.hits + 1))
        except OSError:
            sys.exit("fxdiff: --hits needs the game's trace beside the fx file (%s)" % trace)
        if not hit_ticks:
            print("fxdiff: no hit event in %s" % trace, file=sys.stderr)

    def keep(r):
        # soEffectModuleImpl::req with effect id 0 does nothing (an SCLA entry with no effect for its type: the material table); the probe still logs the call
        if r.get("fn") in SPAWN_FNS and r.get("id") == 0 and r.get("idx", 0) == 0 and r.get("script") is not False:
            return False
        if a.hits is not None and r["tick"] not in hit_ticks:
            return False
        return rng is None or rng[0] <= r["tick"] <= rng[1]

    def sections(rows, game_side):
        d = {}
        for r in rows:
            if not keep(r):
                continue
            sec, key, _ = classify(r)
            if sec in ("ec", "ctx") and not (a.ec if sec == "ec" else a.ctx):
                continue
            if sec in ("term", "other"):
                continue
            d.setdefault(sec, []).append((r, key))
        return d

    g = sections(load(a.game), True)
    o = sections(load(a.ours), False) if a.ours else {}
    result = {}
    for sec in ("spawn", "body", "screen", "shake", "quake", "trace", "house", "ec", "ctx"):
        gs, os_ = g.get(sec, []), o.get(sec, [])
        if not gs and not os_:
            continue
        if a.ours and sec != "ctx":
            pairs, og, oo = match(gs, os_, a.tol)
        else:
            pairs, og, oo = [], gs, os_
        result[sec] = (pairs, og, oo)
    life_lines = []
    life_bad = 0
    if a.life:
        life_lines, life_bad = life_section(load(a.game), load(a.life), keep, a.tol, a.life_tol, names)
    if a.json:
        out = {s: {"matched": [[g_[0], o_[0]] for g_, o_ in v[0]], "only_game": [x[0] for x in v[1]], "only_ours": [x[0] for x in v[2]]}
               for s, v in result.items()}
        json.dump(out, sys.stdout)
        return
    for sec, (pairs, og, oo) in result.items():
        print("== %s: %d matched, %d only in game, %d only in ours" % (sec, len(pairs), len(og), len(oo)))
        lines = []
        for g_, o_ in pairs:
            dt = o_[0]["tick"] - g_[0]["tick"]
            lines.append((g_[0]["tick"], "  matched   t%d%s p%s %s" % (g_[0]["tick"], "" if dt == 0 else " (ours %+d)" % dt, g_[0].get("owner"),
                                                                       describe(g_[0], sec, names))))
        for x in og:
            lines.append((x[0]["tick"], "  GAME ONLY t%d p%s %s" % (x[0]["tick"], x[0].get("owner"), describe(x[0], sec, names))))
        for x in oo:
            lines.append((x[0]["tick"], "  OURS ONLY t%d p%s %s" % (x[0]["tick"], x[0].get("owner"), describe(x[0], sec, names))))
        # identical lines of one tick collapse to "xN" (our script thread can emit the same request many times in a tick)
        out, count = [], {}
        for _, s in sorted(lines, key=lambda t: t[0]):
            if s not in count:
                out.append(s)
            count[s] = count.get(s, 0) + 1
        for s in out:
            print(s + (" x%d" % count[s] if count[s] > 1 else ""))
    if a.life:
        print("== life: %d lifetime differences above %d tick(s)" % (life_bad, a.life_tol))
        for s in life_lines:
            print(s)


if __name__ == "__main__":
    main()
