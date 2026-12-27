#!/usr/bin/env python3
"""The specials table: every fighter's special moves, measured in our own sim and classified for the presentation's
directors (the MLG final blow, the rhythm conductor, the pause and hit cameras). research/ui/specials.md says how a
director would read it. The engine's reader (engine/frontend/specials.c) was removed on 2026-12-23: no director used it yet;
the table is research output until one does (git keeps the reader).

  specials.py run [GAME|all] [--fighters a,b] [-j N]   measure (smspecials, one process per fighter) and build
  specials.py build [GAME|all]                         classify the measured runs again (after a corrections edit)
  specials.py show GAME FIGHTER                        one fighter's table, compactly
  specials.py check [GAME|all]                         the disagreements with the wiki tables (tools/moveset.py)
  specials.py summary [GAME|all]                       coverage and the strength classes' spread

The table is derived from the user's game data, so it lives in the import cache, never in the repo:
  $SM_CACHE_DIR/specials/raw/<game>/<fighter>.jsonl   smspecials' runs
  $SM_CACHE_DIR/specials/<game>.json                  the table
Hand corrections and the strength thresholds: data/specials_corrections.toml. The wiki tables are a cross-check
only: they are never the source of a value, only of a flagged disagreement (and the move's name for reading).
"""
import argparse
import concurrent.futures as cf
import json
import os
import re
import statistics
import subprocess
import sys
import time
import tomllib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools", "dev"))
import smdev_lib as L  # noqa: E402

GAMES = ["ssb64", "melee", "brawl", "sm4sh", "ultimate"]
CACHE = os.path.join(L.CACHE_ROOT, "specials")
CORR = os.path.join(ROOT, "data", "specials_corrections.toml")
SLOTS = {"n": "neutral_b", "s": "side_b", "u": "up_b", "d": "down_b"}
SPECIAL_NAMES = {"n": "neutral", "s": "side", "u": "up", "d": "down"}
# elements the table calls energy (not a body or a blade): fire, electricity, ice, darkness, aura, magic, water ...
ENERGY = {
    "fire": "fire", "electric": "electric", "elec": "electric", "elec_whip": "electric", "ice": "ice", "freezing": "ice",
    "darkness": "darkness", "dark": "darkness", "purple": "darkness", "aura": "aura", "magic": "magic", "magic_whip": "magic",
    "water": "water", "paralyze": "electric", "death_ball": "darkness", "curse_poison": "poison", "flower": "flower",
    "fire_whip": "fire", "palutena_bullet": "magic", "sleep": "sleep", "nap": "sleep", "screw": "physical",
}
PHYSICAL = {"normal", "none", "slash", "cutup", "cutup_metal", "coin", "cape", "turn", "bury", "slip", "stun", "plunge", "down",
            "flinchless", "punch", "kick", "sting", "stab", "pierce", "rush", "hammer", "deku", "whip", "lay", "bite", "dino_bite",
            "grass", "leaf", "noamal", "normal_poison", "nailed", "search", "saving", "catch", "screw"}
GENERIC_STATUS = re.compile(r"^(wait|fall|landing|landing_?light|landing_?fall_?special|fall_?special|landingfallspecial|"
                            r"fallspecial|landingairn|squat|walk|dash|run|turn|jump|damage|0x0)$", re.I)


def die(msg):
    print(f"specials: {msg}", file=sys.stderr)
    sys.exit(2)


def fighters_toml():
    with open(os.path.join(ROOT, "data", "fighters.toml"), "rb") as f:
        return tomllib.load(f)["fighter"]


def roster(game):
    """(kind, fighter id, display name) of every playable pick of the game, forms included (fuzz.py's roster)."""
    m = fighters_toml()
    partners = {e[game].get("partner") for e in m.values() if isinstance(e.get(game), dict)}
    out, seen = [], set()
    for fid, e in m.items():
        g = e.get(game)
        if not isinstance(g, dict) or "kind" not in g:
            continue
        if e.get("playable", True) is False or g["kind"] in partners or g.get("status") == "broken":
            continue
        if game == "brawl" and g["kind"] == "poketrainer":
            continue
        if g["kind"] in seen:
            continue
        seen.add(g["kind"])
        out.append((g["kind"], fid, e.get("name", fid)))
    return out


def load_corrections():
    if not os.path.exists(CORR):
        return {}
    with open(CORR, "rb") as f:
        return tomllib.load(f)


# --- measuring ------------------------------------------------------------------------------------------------------

def run_one(binp, game, kind, out):
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0")
    t0 = time.time()
    r = subprocess.run([binp, "--game", game, "--p", kind], capture_output=True, text=True, env=env, timeout=1800)
    with open(out, "w") as f:
        f.write(r.stdout)
    return kind, r.returncode, time.time() - t0, L.safe_stderr(r.stderr)[-400:] if r.returncode else ""


def cmd_run(games, fighters, jobs):
    binp = L.tool("smspecials")
    for game in games:
        rdir = os.path.join(CACHE, "raw", game)
        os.makedirs(rdir, exist_ok=True)
        ros = [k for k, _, _ in roster(game) if not fighters or k in fighters]
        t0 = time.time()
        bad = []
        with cf.ThreadPoolExecutor(max_workers=jobs) as ex:
            futs = [ex.submit(run_one, binp, game, k, os.path.join(rdir, f"{k}.jsonl")) for k in ros]
            for fu in cf.as_completed(futs):
                kind, rc, secs, err = fu.result()
                if rc == 77:
                    print(f"{game}: SKIP (no game data)")
                    break
                if rc:
                    bad.append(kind)
                    print(f"{game} {kind}: rc {rc} {err.strip()}")
        print(f"{game}: {len(ros)} fighters measured in {time.time() - t0:.0f} s" + (f", failed: {', '.join(bad)}" if bad else ""))
        cmd_build([game])


# --- classifying ----------------------------------------------------------------------------------------------------

def launch_score(d, kbg, bkb, wkb):
    """smspecials.c launch_score: the knockback at 100% on a weight-100 victim (Melee's formula, the base of every game's)."""
    if wkb > 0:
        return ((wkb * 10 / 20 + 1) * 1.4 + 18) * kbg / 100 + bkb
    p = 100 + d
    return ((p / 10 + p * d / 20) * 1.4 + 18) * kbg / 100 + bkb


def scales(hb):
    return hb and hb.get("wkb", 0) == 0 and hb.get("kbg", 0) > 0


def stronger(a, b):
    if b is None:
        return True
    if scales(a) != scales(b):
        return scales(a)
    return a["score"] > b["score"]


def strength_class(score, th):
    if score is None:
        return None
    if score < th["weak"]:
        return "WEAK"
    if score < th["medium"]:
        return "MEDIUM"
    if score < th["strong"]:
        return "STRONG"
    return "KILL"


def nature_of(el):
    if el is None:
        return None
    if el in ENERGY:
        return "physical" if ENERGY[el] == "physical" else "energy"
    if el in PHYSICAL:
        return "physical"
    return "other"


def status_names(run):
    return [s[2] for s in run.get("status", [])]


def move_statuses(run):
    """The statuses the move itself plays (the generic ones it ends in left out): [[id, name], ...]."""
    out = []
    for t, sid, name in run.get("status", []):
        if GENERIC_STATUS.match(name or "") or (name or "").lower() in ("wait", "fall"):
            continue
        if [sid, name] not in out:
            out.append([sid, name])
    return out


def hits_of(run):
    hs = run.get("hits", [])
    if not hs:
        return None
    gaps = [b["t"] - a["t"] for a, b in zip(hs, hs[1:])]
    rehit = max((h["hb"].get("rehit", 0) for h in hs), default=0)
    launcher = False
    if len(hs) >= 2:
        last, early = hs[-1]["hb"], [h["hb"] for h in hs[:-1]]
        med = statistics.median(e["score"] for e in early) if early else 0
        launcher = (scales(last) and not all(scales(e) for e in early)) or last["score"] >= 1.3 * med + 5 or hs[-1]["kb"] >= 1.3 * max(h["kb"] for h in hs[:-1]) + 5
    return {"count": len(hs), "gap": statistics.median(gaps) if gaps else None, "rehit": rehit or None, "launcher": launcher,
            "from_projectile": any(h["hb"].get("art") for h in hs)}


def known(hb):
    """A contact whose hitbox was seen (a projectile that spawned on the dummy and ended within the step was not)."""
    return hb and (hb.get("dmg", 0) > 0 or hb.get("kbg", 0) > 0 or hb.get("bkb", 0) > 0 or hb.get("wkb", 0) > 0)


def strongest_contact(run):
    best = None
    for h in run.get("hits", []):
        if not known(h["hb"]):
            continue
        hb = dict(h["hb"])
        hb["kb0"] = h["kb"]
        hb["pct"] = h["pct"]
        hb["launch_deg"] = round(h["lang"] * 57.29578, 1) if abs(h["lang"]) < 7 else h["lang"]
        if stronger(hb, best):
            best = hb
    return best


def sweep_best(entries):
    """The sweep run with the most damage: (its entry, its best hitbox)."""
    best = None
    for e in entries:
        hb = e[-1] if isinstance(e[-1], dict) else None
        if best is None or e[1] > best[0][1]:
            best = (e, hb)
    return best


def classify_charge(rec):
    base = rec["base"]
    holds, presses = rec.get("hold", []), rec.get("press", [])
    if not holds:
        return {"kind": "none"}
    tap_len = base["len"]
    hd = {h[0]: h[1] for h in holds}
    persist = {h[0]: len(h) > 7 and h[7] == 1 for h in holds}
    dmin_h = min((x for x in hd.values() if x > 0), default=0.0)
    dmax_h = max(hd.values()) if hd else 0
    pd = [p[1] for p in presses]
    # held: a status of the move's that the release ends (it loops while the button is held); a charge when the damage grows
    # with the hold (it may let go by itself at full charge), a sustain when the release ends it at 90 and 150 alike
    rel = {h[0]: released_at(h) for h in holds if len(h) > 8}
    grows = dmax_h > dmin_h + 0.5
    full = rec.get("full_hold")
    if grows and (full is None or full >= 10) and (rel.get(20) or rel.get(45) or persist.get(45) and tap_len < 45 or persist.get(90) and tap_len < 80):
        return {"kind": "hold", "storable": False, "max_frames": full if full else 240, "full_reached": bool(full),
                "dmg_min": dmin_h, "dmg_max": dmax_h, "loop_status": loop_status(holds)}
    if (rel.get(90) and rel.get(150)) or (persist.get(90) and persist.get(150) and tap_len < 80):
        return {"kind": "hold_sustain", "dmg": dmax_h, "loop_status": loop_status(holds)}
    pdp = [x for x in pd if x > 0]
    # charges by itself: the tap alone starts a long status of the move's with no hitbox (the charge loop), and the second
    # press lets go of something stronger the later it comes
    ls = long_status(base)
    # (and the second presses at 30 and 60 came inside that loop: confirms it is a charge's loop, not a grab's or a combo's)
    loops = ls is not None and "grab" not in base.get("flags", []) and all(status_at(p, p[0]) == ls for p in presses if p[0] in (30, 60))
    fullp = rec.get("full_press")
    if loops and tap_len >= 60 and len(pdp) >= 2 and max(pdp) > min(pdp) + 0.5 and (fullp is None or fullp >= 10):
        st = rec.get("store") or {}
        p0 = min(pdp)
        # kept: the shot fired after shielding at 70 and charging again from 110 to 135 is stronger than a 30-frame charge's
        # (a charge that isn't kept starts over at 110)
        p30 = next((p[1] for p in presses if p[0] == 30), p0)
        storable = 70 <= st.get("after_shield", -1) < 90 and st.get("max_dmg", 0) > p30 + 0.5
        full = rec.get("full_press")
        return {"kind": "press_again", "storable": storable, "max_frames": full if full else 160, "full_reached": bool(full),
                "dmg_min": p0, "dmg_max": max(pd), "loop_status": long_status(base)}
    # a charge that deals nothing (a push: Brawl's FLUDD): a long status by itself, and a second press does something else
    if loops and rec["special"] != "u" and tap_len >= 60 and not base.get("best") and presses:
        ls = long_status(base)
        p30 = next((p for p in presses if p[0] == 30), None)
        if ls and p30 is not None:
            names30 = [s[2] for s in p30[5]] if len(p30) > 5 and isinstance(p30[5], list) else []
            if set(names30) - set(status_names(base)):
                st = rec.get("store") or {}
                return {"kind": "press_again", "storable": 70 <= st.get("after_shield", -1) < 90, "max_frames": None,
                        "dmg_min": 0.0, "dmg_max": 0.0, "loop_status": ls, "no_damage": True}
    return {"kind": "none"}


def status_at(entry, t):
    """The status a sweep run was in at tick t (its status list is entry[5] for a press run)."""
    sts = entry[5] if len(entry) > 5 and isinstance(entry[5], list) else []
    cur = None
    for t0, _, name in sts:
        if t0 < t:
            cur = name
    return cur


def released_at(h):
    """A hold run whose release ended a status of the move's: one began before the release and the next began 0-3 ticks after."""
    H, sts = h[0], h[8] if isinstance(h[8], list) else []
    for (t0, _, name), (t1, _, _) in zip(sts, sts[1:]):
        if t0 < H <= t1 <= H + 3 and not GENERIC_STATUS.match(name or ""):
            return True
    return False


def long_status(run):
    sts = run.get("status", [])
    for (t, sid, name), nxt in zip(sts, sts[1:] + [[run["len"], -1, ""]]):
        if nxt[0] - t >= 40 and not GENERIC_STATUS.match(name or ""):
            return name
    return None


def loop_status(holds):
    for h in holds:
        if len(h) >= 9 and h[0] >= 90 and h[5] == h[6] and h[5] >= 0 and h[7] == 1:
            for s in (h[8] if isinstance(h[8], list) else []):
                if s[1] == h[5]:
                    return s[2]
    return None


def classify(rec, th):
    """One special in one situation: the table's entry."""
    base = rec["base"]
    sp = rec["special"]
    e = {"special": sp, "situation": "air" if rec["air"] else "ground", "dist": rec["dist"]}
    if not base["entered"]:
        e["absent"] = True
        e["source"] = "none"
        return e
    flags = set(base.get("flags", []))
    charge = classify_charge(rec)
    hits = hits_of(base)
    contact = strongest_contact(base)
    best = base.get("best")
    # a charge's table strength is its full charge's
    if charge["kind"] in ("hold", "press_again") and not charge.get("no_damage"):
        sb = sweep_best(rec.get("press" if charge["kind"] == "press_again" else "hold", []))
        if sb and sb[1] and (best is None or sb[1]["dmg"] >= best["dmg"]):
            best = sb[1]
    counter = None
    if "counter" in rec:
        c = rec["counter"]
        hit_back = c["total"] > 0 and "atk_damaged" not in c.get("flags", [])
        counter = hit_back or "counter_shield" in c.get("flags", [])
        if hit_back:
            hits = hits_of(c)
            contact = strongest_contact(c)
            best = best or c.get("best")
    if "counter_shield" in flags:
        counter = True
    src = "run" if base.get("hits") or (counter and contact) else ("data" if best else "none")
    e["source"] = src
    # kind
    tags = []
    if "transform" in flags:
        tags.append("transform")
    if counter:
        tags.append("counter")
    if "reflect" in flags:
        tags.append("reflector")
    if "absorb" in flags:
        tags.append("absorber")
    if "grab" in flags:
        tags.append("grab")
    top = contact if contact and (best is None or stronger(contact, best)) else best
    # a rush whose hitbox the engine carries on an article (Melee's Fox Illusion): the fighter itself crosses the stage
    rush = bool(top and top.get("art") and sp in "su" and (abs(base.get("dx", 0)) >= 30 or sp == "u" and base["dy"][1] >= 30))
    # an object with no hitbox is a projectile only when a charged or repeated run of the move shot one (Samus's charge shot);
    # else it is the move's effect (Pichu's Agility)
    shot = any(isinstance(x[-1], dict) and x[-1].get("art") for x in rec.get("hold", []) + rec.get("press", []))
    if "article" in flags and not rush and (best and best.get("art") or (hits and hits["from_projectile"]) or not best and shot):
        tags.append("projectile")
    if sp == "u" or (rec["air"] and base["dy"][1] >= 20):
        tags.append("recovery")
    if rush or best and not best.get("art") or (contact and not contact.get("art")):
        tags.append("melee")
    order = ["transform", "counter", "reflector", "absorber", "grab"]
    prim = next((k for k in order if k in tags), None)
    if prim is None:
        # the strongest hit's source decides between a thrown move and one of the body; an up special is a recovery
        if "projectile" in tags and (top is None or top.get("art")):
            prim = "projectile"
        elif "recovery" in tags:
            prim = "recovery"
        elif "melee" in tags:
            prim = "melee"
        elif "projectile" in tags:
            prim = "projectile"
        else:
            prim = "other"
    if prim == "absorber":
        prim = "reflector"
    e["kind"] = prim
    e["tags"] = tags
    # charge / mechanic
    if charge["kind"] in ("none", "hold_sustain"):
        held = charge["kind"] == "hold_sustain"
        if counter:
            charge = {"kind": "counter"}
        elif "reflect" in flags or "absorb" in flags:
            charge = {"kind": "reflector"}
        elif "grab" in flags:
            charge = {"kind": "command_grab"}
        elif "transform" in flags:
            charge = {"kind": "stance"}
        if held and charge["kind"] != "hold_sustain":
            charge["held"] = True   # (it also lasts while the button is held: Fox's shine)
    e["charge"] = charge
    # strength
    # the strongest the move can be: its strongest contact, or a hitbox of its own data the dummy didn't meet (Fire Fox's launch
    # after a run that went up past it)
    s = contact if contact and (best is None or stronger(contact, best)) else best
    if charge["kind"] in ("hold", "press_again") and best and (s is None or best["dmg"] > s["dmg"]):
        s = best
    if s:
        score = round(launch_score(s["dmg"], s["kbg"], s["bkb"], s["wkb"]), 1)
        tot = base["total"] if base.get("hits") else (rec["counter"]["total"] if counter and "counter" in rec and rec["counter"]["total"] > 0 else None)
        e["strength"] = {"total": round(tot, 2) if tot is not None else None, "max_dmg": round(max(base["max_dmg"], s["dmg"]), 2),
                         "hit_dmg": s["dmg"], "kb_base": s["bkb"], "kb_growth": s["kbg"], "kb_set": s["wkb"], "angle": s["angle"],
                         "score": score, "class": strength_class(score, th), "kb_at_0": s.get("kb0")}
        if charge["kind"] in ("hold", "press_again") and not charge.get("no_damage"):
            e["strength"]["total"] = None if not base.get("hits") else e["strength"]["total"]
    else:
        e["strength"] = None
    e["hits"] = hits or ({"count": 0} if src == "data" else None)
    el = (s or {}).get("el") or (base["elems"][0] if base.get("elems") else None)
    e["element"] = el
    e["elements"] = base.get("elems", [])
    e["nature"] = nature_of(el)
    e["timing"] = {"first": base["first"] if base["first"] > 0 else None, "active": base["nactive"],
                   "span": [base["first"], base["last"]] if base["first"] > 0 else None, "length": base["len"],
                   "helpless": base["helpless"], "end": base["end"]}
    e["status"] = move_statuses(base)
    return e


def apply_corrections(game, kind, e, corr):
    for fx in corr.get("fix", []):
        if fx.get("game") != game or fx.get("fighter") != kind:
            continue
        if fx.get("special") and fx["special"] != e["special"]:
            continue
        if "air" in fx and fx["air"] != (e["situation"] == "air"):
            continue
        for k, v in fx.get("set", {}).items():
            if isinstance(v, dict) and isinstance(e.get(k), dict) and "kind" not in v:   # (a new kind replaces the table)
                e[k] = {**e[k], **v}
            else:
                e[k] = v
        e.setdefault("corrected", []).append(fx.get("note", "hand correction"))


def thresholds(game, corr):
    th = dict(corr.get("thresholds", {}).get("default", {"weak": 60, "medium": 100, "strong": 140}))
    th.update(corr.get("thresholds", {}).get(game, {}))
    return th


def wiki_move(game, fid, slot):
    p = os.path.join(ROOT, "research", "movesets", game, f"{fid}.toml")
    if not os.path.exists(p):
        return None
    with open(p, "rb") as f:
        t = tomllib.load(f)
    for m in t.get("move", []):
        if m.get("slot") == slot:
            return m
    return None


def wiki_hits(text):
    """The most hits a wiki damage text names ("hits 2-8", "hit 9"), or None."""
    n = None
    for m in re.finditer(r"hits?\s+(\d+)(?:\s*[-–]\s*(\d+))?", text or "", re.I):
        v = int(m.group(2) or m.group(1))
        n = v if n is None or v > n else n
    return n


def cross_check(game, fid, e):
    """Disagreements with the wiki's table (Tier 4: flagged, never used)."""
    if e.get("absent") or e["situation"] != "ground":
        return None, []
    w = wiki_move(game, fid, SLOTS[e["special"]])
    if not w:
        return None, []
    name = None if "damage_def" in w else w.get("name")
    out = []
    nums = [x for x in w.get("damage_numbers", []) if isinstance(x, (int, float))]
    if "damage_def" in w:   # (a Smash 4 table with custom moves: the default's numbers; its name is a custom's, not used)
        nums = [float(x) for x in re.findall(r"(\d+(?:\.\d+)?)%", w["damage_def"])]
    st = e.get("strength")
    if nums and st and st.get("max_dmg") is not None and e["charge"]["kind"] not in ("hold", "press_again"):
        # (the wiki's numbers mix hits, versions and situations: a disagreement is ours matching none of them)
        ours = st["max_dmg"]
        if all(abs(ours - x) > max(1.0, 0.15 * x) for x in nums):
            out.append(f"damage: ours {ours:g}, wiki {w.get('damage', '')}")
    if nums and not st and e["charge"]["kind"] not in ("counter", "reflector", "stance", "command_grab") and max(nums) > 0:
        out.append(f"no hitbox in our run, wiki {max(nums):g}%")
    wh = wiki_hits(w.get("damage", w.get("damage_def", "")))
    oh = (e.get("hits") or {}).get("count")
    if wh and oh is not None and oh and abs(wh - oh) > 1:
        out.append(f"hits: ours {oh}, wiki {wh}")
    return name, out


def cmd_build(games):
    corr = load_corrections()
    m = fighters_toml()
    for game in games:
        rdir = os.path.join(CACHE, "raw", game)
        if not os.path.isdir(rdir):
            print(f"{game}: nothing measured (specials.py run {game})")
            continue
        th = thresholds(game, corr)
        names = {k: (fid, n) for k, fid, n in roster(game)}
        table = {"game": game, "version": 1, "generated": time.strftime("%Y-%m-%d"), "dummy": None, "thresholds": th,
                 "score": "knockback at 100% on a weight-100 victim, Melee's formula (tools/specials.py launch_score)", "fighters": {}}
        for fn in sorted(os.listdir(rdir)):
            if not fn.endswith(".jsonl"):
                continue
            kind = fn[:-6]
            recs = []
            with open(os.path.join(rdir, fn)) as f:
                for line in f:
                    line = line.strip()
                    if line.startswith("{"):
                        recs.append(json.loads(line))
            if not recs:
                continue
            fid, name = names.get(kind, (kind, kind))
            ent = {"fid": fid, "name": name, "kind_id": recs[0].get("kind_id"), "specials": []}
            table["dummy"] = table["dummy"] or recs[0].get("dummy")
            ground, air = {}, {}
            for rec in recs:
                if "error" in rec:
                    continue
                e = classify(rec, th)
                sit = ground if e["situation"] == "ground" else air
                # a special the stick doesn't reach (SSB64's side: the neutral special again)
                if e["special"] != "n" and "n" in sit and not e.get("absent") and e.get("status") and \
                        [s[1] for s in e["status"]] == [s[1] for s in sit["n"][0].get("status", [])]:
                    e = {"special": e["special"], "situation": e["situation"], "absent": True, "same_as": "n", "source": "none"}
                sit[e["special"]] = (e, rec)
                if e["situation"] == "air":
                    g = ground.get(e["special"])
                    if g and g[0].get("same_as") and e.get("same_as"):
                        continue   # (listed once, on the ground)
                    # the air version is listed where it differs from the ground's
                    if g and not e.get("absent") and not g[0].get("absent") and same_move(g[0], e):
                        g[0]["air"] = "same"
                        continue
                    if g:
                        g[0]["air"] = "differs" if not e.get("absent") else "none"
                apply_corrections(game, kind, e, corr)
                wname, dis = cross_check(game, fid, e)
                if wname:
                    e["wiki_name"] = wname
                if dis:
                    e["wiki_disagrees"] = dis
                ent["specials"].append(e)
            table["fighters"][kind] = ent
        out = os.path.join(CACHE, f"{game}.json")
        with open(out + ".tmp", "w") as f:
            json.dump(table, f, indent=1, sort_keys=False)
        os.replace(out + ".tmp", out)
        print(f"{game}: {len(table['fighters'])} fighters -> {out}")


def norm_status(name):
    return re.sub(r"air|_|\s", "", (name or "").lower())


def same_move(g, a):
    """The air version plays the same move: its statuses are the ground's air twins and its numbers agree."""
    gs_, as_n = {norm_status(x[1]) for x in g.get("status", [])}, {norm_status(x[1]) for x in a.get("status", [])}
    if not as_n or not as_n <= gs_:
        return False
    if a.get("source") == "none":
        return True   # (a charge's air start: the sweeps run on the ground)
    if a.get("source") != g.get("source") or a["kind"] != g["kind"]:
        return False
    gs, as_ = g.get("strength") or {}, a.get("strength") or {}
    if abs((gs.get("max_dmg") or 0) - (as_.get("max_dmg") or 0)) > 0.6:
        return False
    if abs(((g.get("hits") or {}).get("count") or 0) - ((a.get("hits") or {}).get("count") or 0)) > 1 and g["source"] == "run" == a["source"]:
        return False
    return gs.get("class") == as_.get("class")


# --- reading ----------------------------------------------------------------------------------------------------------

def load_table(game):
    p = os.path.join(CACHE, f"{game}.json")
    if not os.path.exists(p):
        die(f"no table for {game} at {p} (specials.py run {game})")
    with open(p) as f:
        return json.load(f)


def fmt_entry(e):
    if e.get("absent"):
        return f"{SPECIAL_NAMES[e['special']]:7s} {e['situation']:6s} -- absent" + (f" (= {e['same_as']})" if e.get("same_as") else "")
    st = e.get("strength") or {}
    h = e.get("hits") or {}
    ch = e["charge"]
    cs = ch["kind"]
    if cs in ("hold", "press_again"):
        cs += f" {ch.get('max_frames')}f {ch.get('dmg_min')}->{ch.get('dmg_max')}%" + (" storable" if ch.get("storable") else "")
    tm = e["timing"]
    hs = f"{h.get('count')}" + (f"/{h['gap']:g}f" if h.get("gap") else "") + (" +launcher" if h.get("launcher") else "")
    return (f"{SPECIAL_NAMES[e['special']]:7s} {e['situation']:6s} {e.get('wiki_name', '')[:22]:22s} {e['kind']:10s} {e.get('element') or '-':9s} "
            f"hits {hs:14s} tot {st.get('total')!s:6s} max {st.get('hit_dmg')!s:5s} kb {st.get('kb_base')!s:>5s}/{st.get('kb_growth')!s:>5s}/{st.get('kb_set')!s:>4s}"
            f"@{st.get('angle')!s:3s} score {st.get('score')!s:6s} {st.get('class') or '-':6s} charge {cs:24s} f{tm['first']} act {tm['active']} len {tm['length']}"
            f"{' helpless' if tm['helpless'] else ''} [{e['source']}]" + (f" air:{e['air']}" if e.get("air") else ""))


def cmd_show(game, fighter):
    t = load_table(game)
    ent = t["fighters"].get(fighter) or next((v for v in t["fighters"].values() if v["fid"] == fighter), None)
    if not ent:
        die(f"{game}: no {fighter}")
    print(f"{game} {ent['name']} ({ent['fid']})")
    for e in ent["specials"]:
        print("  " + fmt_entry(e))
        for d in e.get("wiki_disagrees", []):
            print(f"      wiki: {d}")


def cmd_check(games):
    for game in games:
        t = load_table(game)
        n = 0
        for k, ent in t["fighters"].items():
            for e in ent["specials"]:
                for d in e.get("wiki_disagrees", []):
                    print(f"{game} {k} {e['special']}: {d}")
                    n += 1
        print(f"{game}: {n} disagreements")


def cmd_summary(games):
    for game in games:
        t = load_table(game)
        cnt = {"run": 0, "data": 0, "none": 0, "absent": 0}
        cls, kinds, charges = {}, {}, {}
        scores = []
        nf = len(t["fighters"])
        for ent in t["fighters"].values():
            for e in ent["specials"]:
                if e.get("absent"):
                    cnt["absent"] += 1
                    continue
                cnt[e["source"]] += 1
                st = e.get("strength") or {}
                cls[st.get("class")] = cls.get(st.get("class"), 0) + 1
                kinds[e["kind"]] = kinds.get(e["kind"], 0) + 1
                charges[e["charge"]["kind"]] = charges.get(e["charge"]["kind"], 0) + 1
                if st.get("score") is not None and e["situation"] == "ground":
                    scores.append(st["score"])
        scores.sort()
        q = [scores[int(len(scores) * f)] for f in (0.25, 0.5, 0.75, 0.9)] if scores else []
        print(f"{game}: {nf} fighters; entries by source {cnt}; classes {cls}; kinds {kinds}; charge {charges}; score quartiles/p90 {q}")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=["run", "build", "show", "check", "summary"])
    ap.add_argument("game", nargs="?", default="all")
    ap.add_argument("fighter", nargs="?")
    ap.add_argument("--fighters", help="comma-separated kinds (run: default the game's roster)")
    ap.add_argument("-j", type=int, default=6)
    a = ap.parse_args()
    games = GAMES if a.game == "all" else [a.game]
    for g in games:
        if g not in GAMES:
            die(f"no game {g}")
    if a.cmd == "run":
        cmd_run(games, set(a.fighters.split(",")) if a.fighters else None, a.j)
    elif a.cmd == "build":
        cmd_build(games)
    elif a.cmd == "show":
        if not a.fighter:
            die("show GAME FIGHTER")
        cmd_show(games[0], a.fighter)
    elif a.cmd == "check":
        cmd_check(games)
    else:
        cmd_summary(games)


if __name__ == "__main__":
    main()
