#!/usr/bin/env python3
"""moveaudit.py: the per-move audit's ranked bug list (research/<game>/audit/moves-<date>.md).

    tools/dev/moveaudit.py --game sm4sh [--run BUILD_DIR] [--in FILE.jsonl] [--out FILE.md] [--fighter NAME]

--run runs the audit tool of BUILD_DIR (build-fe/frontend_<game>_moveaudit --all) into --in first. The JSON lines are the
tools' (engine/frontend/tests/sm4sh_moveaudit.c, ultimate_moveaudit.c); this script only reads them: it flags each move by
the signals below, gives it an H/M/L guess, groups the H moves by a shared cause, and names the divergences
(research/<game>/divergences.toml) that already speak of the fighter's move.

Signals (what each means, and its known false positives, are in the report's header):
  noentry   the move's status never started            nostop   it never ended (600 ticks)
  wd        Smash 4's watchdog ended the status         ko / nan  the fighter was KO'd / its position went non-finite
  nobox     the script declares hitboxes, none came out  noart    an article asked for was not made (or not loaded)
  unbound   the module's unbound-call diagnostics       charge   a held B does what a tap does, where the fighter has a hold motion
  travel    root motion off the Trans curve             hidden   the fighter left hidden (Ultimate)
  grab      the grab never caught the copy               nohit    nothing it did hit the copy (informational unless nothing came out)
"""
import argparse
import collections
import json
import os
import re
import subprocess
import sys
import tomllib

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

MOVE_NAME = {
    "jab": "jab", "dash_attack": "dash attack", "ftilt": "forward tilt", "utilt": "up tilt", "dtilt": "down tilt",
    "fsmash": "forward smash", "usmash": "up smash", "dsmash": "down smash", "nair": "neutral air", "fair": "forward air",
    "bair": "back air", "uair": "up air", "dair": "down air", "fthrow": "forward throw", "bthrow": "back throw",
    "uthrow": "up throw", "dthrow": "down throw", "n_ground": "neutral B", "s_ground": "side B", "hi_ground": "up B",
    "lw_ground": "down B", "n_air": "air neutral B", "s_air": "air side B", "hi_air": "air up B", "lw_air": "air down B",
    "n_tap": "neutral B tapped", "n_hold": "neutral B held", "s_tap": "side B tapped", "s_hold": "side B held",
    "lw_tap": "down B tapped", "lw_hold": "down B held",
}
SLOT = {"n": 0, "s": 1, "hi": 2, "lw": 3}
SLOT_WORDS = {0: ("special_n", "specialn", "neutral special", "neutral b"), 1: ("special_s", "specials", "side special", "side b"),
              2: ("special_hi", "specialhi", "up special", "up b"), 3: ("special_lw", "speciallw", "down special", "down b")}
NORMAL_WORDS = {"jab": ("jab", "attack11", "attack100", "rapid"), "dash_attack": ("dash attack", "attackdash", "attack_dash"),
                "ftilt": ("forward tilt", "attacks3", "attack_s3", "ftilt"), "utilt": ("up tilt", "attackhi3", "attack_hi3", "utilt"),
                "dtilt": ("down tilt", "attacklw3", "attack_lw3", "dtilt"), "fsmash": ("forward smash", "attacks4", "attack_s4", "fsmash"),
                "usmash": ("up smash", "attackhi4", "attack_hi4", "usmash"), "dsmash": ("down smash", "attacklw4", "attack_lw4", "dsmash"),
                "nair": ("neutral air", "attackairn", "attack_air_n", "nair"), "fair": ("forward air", "attackairf", "attack_air_f", "fair"),
                "bair": ("back air", "attackairb", "attack_air_b", "bair"), "uair": ("up air", "attackairhi", "attack_air_hi", "uair"),
                "dair": ("down air", "attackairlw", "attack_air_lw", "dair"), "fthrow": ("forward throw", "throwf", "throw_f", "fthrow"),
                "bthrow": ("back throw", "throwb", "throw_b", "bthrow"), "uthrow": ("up throw", "throwhi", "throw_hi", "uthrow"),
                "dthrow": ("down throw", "throwlw", "throw_lw", "dthrow")}

# The flags known and expected (not bugs): (game, fighter, move prefix, signal) -> why. Each was checked by hand or is a claim.
KNOWN = {
    ("sm4sh", "peach", "lw_air", "noentry"): "no air Vegetable (claim sm4sh.peach.lw-ground-only)",
    ("ultimate", "peach", "lw_air", "noentry"): "no air Vegetable in the game either",
    ("ultimate", "daisy", "lw_air", "noentry"): "no air Vegetable in the game either",
    ("sm4sh", "wario", "s_", "ko"): "the Bike keeps its top speed off the stage's end, as the game's s4a_wario_bike_fwd (claim sm4sh.wario.bike-push)",
    ("sm4sh", "sonic", "s_", "ko"): "Spin Dash slides off the stage when nothing is in its way, as the game's sp_sonic_s_long",
    ("sm4sh", "lizardon", "s_", "ko"): "Flare Blitz carries him past the edge from the air (PB-S4-SPECIALS2)",
    ("sm4sh", "metaknight", "s_", "ko"): "Drill Rush carries him past the edge (divergence sm4sh.s4p.drill-landing)",
    ("ultimate", "wario", "s_", "ko"): "the bike drives on off the stage's end when nothing steers it, as in the game",
    ("ultimate", "donkey", "lw_air", "nobox"): "the air Hand Slap falls at his fall speed from its first frame (claim ult.dk.air-slap-fall) and lands before its boxes; the game's from a full jump does too (sp_donkey_air 767 .. 779: no box)",
    ("ultimate", "purin", "n_ground", "nobox"): "a short Rollout charge rolls without a box in the game too (sp_purin_w42e_roll_mid 359 .. 385: an 18-tick charge rolls at 1.07, no box; the full charge's roll has one, as the audit's 90-tick hold)",
    ("ultimate", "purin", "n_air", "nobox"): "a short Rollout charge rolls without a box in the game too (sp_purin_w42e_roll_mid 359 .. 385; the 90-tick hold hits)",
    ("ultimate", "rosetta", "hi_", "ko"): "Launch Star with the stick let go flies about 110 forward and up, as the game's (sp_rosetta_ground 760 .. 906: x 36 -> -73.6); from the audit's x -20 she comes down past Final Destination's edge (80) facing away from it",
    ("ultimate", "sonic", "lw_hold", "charge"): "the Spin Charge holds while the stick is down, not B: the audit lets the stick go after 6 ticks and the game's start ends in SPECIAL_LW_END as ours (sp_sonic_r6_charge_letgo 301 .. 341)",
    ("ultimate", "kirby", "s_", "charge"): "the audit holds the stick forward with B: Hammer Flip's charge walks (SPECIAL_S_WALK, special_s_walk) as the game's does (sp_kirby_hammer_charge 392 .. 437: status 500, x -27.6 -> -37.8 while charging); the 90-tick hold hits for 32.0 against the tap's 23.9",
    ("ultimate", "pickel", "hi_", "ko"): "Elytra with no input glides on past the stage's end to a KO in the game too (sp_pickel_steve_elytra_ground 341 .. 518: from x 36 to DEAD at x -242)",
    ("ultimate", "tantan", "lw_", "noentry"): "Min Min's down B has no status: the press swaps the right arm's kind in place, in WAIT, SQUAT, the walk, the landing and the air (claim ult.tantan.arm-swap; sp_tantan_w48c_side1 .. 3)",
    ("ultimate", "lucario", "n_", "nostop"): "a full Aura Sphere is held until B or shield",
    ("ultimate", "mewtwo", "n_", "nostop"): "a full Shadow Ball is held until B or shield",
    ("sm4sh", "rosetta", "n_", "charge"): "Luma charges the shot while B is held, Rosalina plays SpecialNReturn (divergence sm4sh.tico.approx)",
    ("sm4sh", "purin", "n_", "nobox"): "Rollout under the full charge has no box in the game either; the full-charge roll's is there (claim sm4sh.purin.rollout-full-box)",
    ("sm4sh", "kirby", "s_", "charge"): "the audit holds the stick forward with B: Hammer Flip's charge walks (0x16A, SpecialSWalk; kirby.mscsb script_2440), the game's walk while charging; SpecialSHold is the still charge",
    ("sm4sh", "pikmin", "n_", "noart"): "Olimar starts with his three Pikmin, the most article 0 may have: the Pluck makes none until one is lost (claim sm4sh.pikmin.pluck-rule)",
    ("sm4sh", "yoshi", "lw_air", "nobox"): "from the audit's short hop Yoshi Bomb lands at its frame 18 before its box in the game too (sp_yoshi_lw_air)",
    ("ultimate", "pichu", "hi_", "noart"): "Quick Attack asks for its dummy again a few records on; the game keeps the one (17 records, claim ult.r6.pichu-dummy)",
    ("ultimate", "pikachu", "hi_", "noart"): "Quick Attack asks for its dummy again a few records on; the game keeps the one (14 records, ult_ft_pikachu_art.inc)",
    # R7-S4-UNBOUND: the up specials whose status kinetic, not the motion's curve, moves them; each rises as the game's in a recording
    ("sm4sh", "captain", "hi_", "travel"): "Falcon Dive's catch holds him where the curve rises, as the game's (sp_captain_hi_dive passes)",
    ("sm4sh", "ganon", "hi_", "travel"): "Dark Dive's catch holds him where the curve rises, as the game's (sp_ganon_hi_dive passes)",
    ("sm4sh", "kirby", "hi_", "travel"): "Final Cutter rises 57.6 to the game's 50.1, from the status's kinetic (divergence sm4sh.msc.up-special-arcs)",
    ("sm4sh", "szerosuit", "hi_", "travel"): "Boost Kick rises 47.5 to the game's 52.2, from the status's kinetic (divergence sm4sh.msc.up-special-arcs)",
    ("sm4sh", "cloud", "hi_", "travel"): "Climhazzard rises 47.6 as the game's 48.2, from the status's kinetic (divergence sm4sh.msc.up-special-arcs)",
    ("sm4sh", "miiswordsman", "hi_", "travel"): "Stone Scabbard rises to 49.7 as the game's (mii_sw_hi: the same statuses and ticks)",
    ("sm4sh", "fox", "s_", "travel"): "Fox Illusion's dash is its kinetic's, as the game's (sp_fox_s_illusion passes)",
    ("sm4sh", "littlemac", "s_", "travel"): "Jolt Haymaker's leap is its kinetic's, as the game's (sp_littlemac_s_miss passes)",
    ("sm4sh", "marth", "n_", "travel"): "Shield Breaker's step is not the curve's in the game either (sp_marth_n_tap_miss passes)",
}


# Ultimate articles that are presentation only (no box, no hit, no effect on the sim): a move that asks for one and doesn't make it is L.
# (fighter, article name) -> why
ULT_PRESENTATION = {
    ("popo", "RUBBER"): "the Belay's rope: no game scripts, no box (claim ult.popo.rope, divergence ult.r6.not-made); the climb itself rises as the game's",
}

def known(game, fighter, move, sig):
    for (g, f, m, s), why in KNOWN.items():
        if g == game and f == fighter and s == sig and move.startswith(m):
            return why
    return None


def load(path):
    heads, rows = {}, []
    for line in open(path):
        line = line.strip()
        if not line:
            continue
        j = json.loads(line)
        if j.get("header"):
            heads[(j["fighter"], j["loadout"])] = j
        elif "move" in j or j.get("load_failed"):
            rows.append(j)
    return heads, rows


def slot_of(move):
    p = move.split("_")[0]
    return SLOT.get(p, -1)


def norm_err(game, line):
    """A diagnostic line with the fighter and the status taken out (the shared cause's key)."""
    s = re.sub(r"\(status 0x[0-9a-f]+\)", "", line).strip()
    s = re.sub(r"^sm4sh msc \w+:", "sm4sh msc:", s)
    s = re.sub(r"^ult_lua: \w+ status \d+ (\w+):", r"ult_lua: status \1:", s)
    s = re.sub(r"\(pc 0x[0-9a-f]+, lr 0x[0-9a-f]+\)", "", s)
    s = re.sub(r"article:\w+:", "article:", s)
    return s.strip()


def demangle(s):
    """_ZN3app8lua_bind31CameraModule__update_force_implEPNS_... -> CameraModule::update_force (short, readable)."""
    m = re.search(r"lua_bind\d+(\w+?)__(\w+?)_implE", s)
    if m:
        return s.replace(m.group(0), "")[:0] + f"{m.group(1)}::{m.group(2)}"
    m = re.search(r"_ZN3app(\d+)(\w+)", s)
    if m:
        parts, rest = [], s[s.index("_ZN3app") + 7:]
        while True:
            n = re.match(r"(\d+)", rest)
            if not n:
                break
            k = int(n.group(1))
            parts.append(rest[len(n.group(1)):len(n.group(1)) + k])
            rest = rest[len(n.group(1)) + k:]
        if parts:
            return "::".join(parts)
    return s


def short_err(line):
    line = re.sub(r"_ZN\w+", lambda m: demangle(m.group(0)), line)
    line = line.replace("native unbound ", "").replace("(lua:missing)", "(missing)").replace("(lua)", "(no-op)")
    return line


class Flag:
    def __init__(self, sig, sev, text, cause=None):
        self.sig, self.sev, self.text, self.cause = sig, sev, text, cause


def flags_for(game, r, rows_by_key, head):
    f = []
    move, fighter = r["move"], r["fighter"]
    sp = r["cls"] == 1
    thr = r["cls"] == 2
    kn = lambda sig: known(game, fighter, move, sig)
    errs = r.get("err", [])
    article_errs = [e for e in errs if "isn't loaded" in e or e.startswith("article unbound article:")]
    unbound = [e for e in errs if e not in article_errs and "script condition" not in e]
    if not r["entered"]:
        if thr:
            f.append(Flag("grab", "H", "the grab never caught the copy 9 ahead: " + " > ".join(r["statuses"][:5]), "grab never catches"))
        elif kn("noentry"):
            f.append(Flag("noentry", "-", kn("noentry")))
        elif r["hit"]:
            f.append(Flag("noentry", "L", "no status of the move's own, yet the copy was hit (" + " > ".join(r["statuses"][:4]) + "): the move runs inside another status"))
        else:
            f.append(Flag("noentry", "H", "the move never started: " + " > ".join(r["statuses"][:5]), "move never starts"))
        return f
    if r.get("nan"):
        f.append(Flag("nan", "H", "non-finite position", "non-finite position"))
    if r.get("ko"):
        why = kn("ko")
        if why:
            f.append(Flag("ko", "-", why))
        else:
            # (a side special may carry its user off the stage's end, 107 units ahead; an up special or a normal from the middle may not)
            sev = "M" if move.startswith("s_") else "H"
            f.append(Flag("ko", sev, "the fighter was KO'd during it (y %.0f .. %.0f; %s)" % (r["min_y"], r["max_y"], " > ".join(r["statuses"][-3:])), "KO'd by its own move" if sev == "H" else None))
    held = played_charge(r, head)
    if not r["ended"] and not r.get("ko"):
        last = " > ".join(r["statuses"][-4:])
        if kn("nostop") or held or re.search(r"(MAX|HOLD|CHARGE)$", r["statuses"][-1] if r["statuses"] else ""):
            f.append(Flag("nostop", "i", "holds its charge after the tap (%s): the game holds a full charge until B or shield too" % last))
        else:
            f.append(Flag("nostop", "H", "still in it after 600 ticks: " + last, "status never ends"))
    if r.get("wd_long"):
        if held:
            f.append(Flag("wd", "M", "the watchdog cut a held charge (%s) after 300 frames; the game keeps a full charge until B or shield" % ", ".join(held), None))
        else:
            f.append(Flag("wd", "H", "the watchdog cut a status after 300 frames (%d cut%s)" % (r["wd"], "s" if r["wd"] > 1 else ""), "watchdog after 300 frames"))
    elif r.get("wd"):
        f.append(Flag("wd", "M", "the watchdog ended a status that did not end by itself (%d cut%s)" % (r["wd"], "s" if r["wd"] > 1 else ""), None))
    out = r["hb_ticks"] + r["art_hb_ticks"]
    if not thr and r["decl_hb"] > 0 and out == 0 and not r["hit"]:
        why = known(game, r["fighter"], r["move"], "nobox")
        if why:
            f.append(Flag("nobox", "-", why, None))
        else:
            f.append(Flag("nobox", "H", "its game scripts declare %d hitbox command%s, none came out" % (r["decl_hb"], "s" if r["decl_hb"] > 1 else ""), "declared hitboxes never out"))
    # articles
    if game == "ultimate":
        unmade = r.get("unmade_art", [])
        if unmade and kn("noart"):
            f.append(Flag("noart", "-", kn("noart")))
        elif unmade:
            pres = [u for u in unmade if (r["fighter"], u.split(" ", 1)[-1]) in ULT_PRESENTATION]
            rest = [u for u in unmade if u not in pres]
            if pres:
                f.append(Flag("noart", "L", "presentation-only article%s not made: %s (%s)" % ("s" if len(pres) > 1 else "", ", ".join(pres),
                              "; ".join(ULT_PRESENTATION[(r["fighter"], u.split(" ", 1)[-1])] for u in pres)), None))
            if rest:
                sev = "H" if not r["hit"] and out == 0 else "M"
                f.append(Flag("noart", sev, "article%s asked for and not made: %s (%d of %d requests made)" % ("s" if len(rest) > 1 else "", ", ".join(rest), r["made_n"], r["req_n"]), None))
    else:
        loaded = [e for e in errs if "isn't loaded" in e]
        if loaded:
            ids = sorted(set(re.findall(r"article (-?\d+) isn't", " ".join(loaded))))
            sev = "H" if not r["hit"] and out == 0 else "M"
            f.append(Flag("noart", sev, "article%s %s asked for and not loaded" % ("s" if len(ids) > 1 else "", ", ".join(ids)), None))
        weapons = {w["article"]: w for w in (head or {}).get("weapons", [])}
        decl = [a for a in r.get("decl_art", []) if a not in r.get("made_art", [])]
        pres = [a for a in decl if a in weapons and not weapons[a]["sim"]]
        if pres and not loaded:
            f.append(Flag("noart", "L", "presentation-only article%s %s (%s): drawn, not simulated" % ("s" if len(pres) > 1 else "", ", ".join(map(str, pres)), ", ".join(weapons[a]["name"] for a in pres)), None))
        gone = [a for a in decl if a in weapons and weapons[a]["sim"]]
        if gone and r["n_spawn"] == 0 and not loaded and not r.get("props"):
            if kn("noart"):
                f.append(Flag("noart", "-", kn("noart")))
            else:
                f.append(Flag("noart", "H" if not r["hit"] and out == 0 else "M", "GENERATE_ARTICLE %s in the script, nothing made" % ", ".join(map(str, gone)), None))
    if unbound:
        lines = sorted(set(short_err(norm_err(game, e)) for e in unbound))
        faulted = any("missing native" in e or "missing)" in e for e in unbound)
        sev = "M"
        made_all = bool(r.get("made_art")) and not r.get("unmade_art")   # (the move made every article it asked for: the fault cut something under it, not its job)
        if faulted and not r["hit"] and not thr and not made_all:
            sev = "H"
        f.append(Flag("unbound", sev, "%d unbound call%s: %s" % (len(lines), "s" if len(lines) > 1 else "", "; ".join(lines[:4]) + (" ..." if len(lines) > 4 else "")), None))
    if r.get("hidden") and not r.get("ko"):
        f.append(Flag("hidden", "H", "the fighter is left hidden (VisibilityModule::set_whole off)", "left hidden"))
    # travel: the Trans curve against ours (a status whose kinetic doesn't take the curve sums it anyway: the known list holds the ones
    # a recording showed to move as the game's)
    eg, ag = r["exp_gx"], r["act_gx"]
    tsev, twhy = ("-", kn("travel")) if kn("travel") else ("M", None)
    if abs(eg) >= 5 and abs(ag - eg) > max(4.0, 0.35 * abs(eg)):
        f.append(Flag("travel", tsev, twhy or "ground travel %.1f where its motions' Trans curve gives %.1f" % (ag, eg), None))
    ey, ay = r["exp_ay"], r["act_ay"]
    if ey >= 8 and ay < 0.5 * ey:
        f.append(Flag("travel", tsev, twhy or "air rise %.1f where its motions' Trans curve gives %.1f" % (ay, ey), None))
    if not r["hit"] and not thr and not any(x.sig in ("nobox",) for x in f):
        if out == 0 and r["decl_hb"] == 0 and r["n_spawn"] == 0 and sp:
            f.append(Flag("nohit", "i", "no hitbox and nothing made (a counter, a stance, a transformation?)"))
        elif out > 0:
            f.append(Flag("nohit", "i", "hitboxes out %d ticks, no hit on the copy in front (reach / direction)" % out))
    return f


def played_charge(r, head):
    """The hold / charge / max motions (by name) the run played."""
    cm = (head or {}).get("charge_motions", [])
    return sorted({n for n, i in cm if i in r.get("motions", []) and re.search(r"(hold|charge|max)", n)})


def charge_flags(game, fighter, loadout, head, by_move):
    """Per slot with a hold / charge / loop motion (by name): neither the tap, the 90-tick hold nor the ground run of B played one."""
    out = []
    cm = (head or {}).get("charge_motions", [])
    for slot in ("n", "s", "lw"):
        t, h, g = by_move.get(slot + "_tap"), by_move.get(slot + "_hold"), by_move.get(slot + "_ground")
        if not t or not h or not (t["entered"] or h["entered"]):
            continue
        mot = [(n, i) for n, i in cm if re.match(r"special_?(air_?)?%s_?(hold|loop|charge|max|start_hold|holdloop|chargeloop|holdmax|hold_loop|charge_loop|hold_max)$" % slot, n)]
        if not mot:
            continue
        idx = {i for _, i in mot}
        played = any(idx & set(r["motions"]) for r in (t, h, g) if r)
        # (a hold status of its own counts too: Snake's grenade is held in SPECIAL_N_HOLD_WAIT, which plays the item-hold legs, not special_n_hold)
        played = played or any(re.search(r"SPECIAL_(AIR_)?%s_(HOLD|CHARGE|MAX)" % slot.upper(), st) for st in h["statuses"])
        if played:
            continue
        why = known(game, fighter, slot + "_hold", "charge")
        if why:
            out.append((slot + "_hold", Flag("charge", "-", why)))
            continue
        strong = any(re.search(r"(hold|charge|max)", n) for n, _ in mot)
        out.append((slot + "_hold", Flag("charge", "H" if strong else "M",
                    "no hold / charge motion played (it has %s); a tap ran %d ticks, a 90-tick hold %d (%s)" % (", ".join(n for n, _ in mot), t["dur"], h["dur"], " > ".join(h["statuses"][:4])),
                    "held B does not charge" if strong else None)))
    return out


def divergences(game):
    path = os.path.join(ROOT, "research", game, "divergences.toml")
    try:
        return tomllib.load(open(path, "rb")).get("divergence", [])
    except Exception as e:  # (a broken file is reported, not fatal)
        print("divergences:", e, file=sys.stderr)
        return []


S4_ALIASES = {"miifighter": ("mii",), "miiswordsman": ("mii",), "miigunner": ("mii",)}


def div_index(divs, game):
    idx = collections.defaultdict(list)
    for d in divs:
        did = d.get("id", "")
        parts = did.split(".")
        if len(parts) >= 2:
            idx[parts[1]].append(d)
    return idx


SIG_WORDS = {"noart": ("article", "weapon", "made", "projectile", "item"), "charge": ("charge", "hold"),
             "nostop": ("loop", "end", "watchdog", "never", "stuck", "hold"), "wd": ("watchdog", "loop", "end", "hold", "charge"),
             "nobox": ("hitbox", "box", "hit", "attack"), "travel": ("travel", "trans", "speed", "rise", "distance", "move", "kinetic"),
             "grab": ("catch", "grab"), "noentry": (), "unbound": (), "hidden": ("visib", "hid"), "ko": ("ko", "blast", "off the stage", "leaves the stage")}


def div_for(idx, fighter, move, flag, game):
    """The divergences of the fighter that name the move (its slot's words) and the signal's subject."""
    keys = [fighter] + list(S4_ALIASES.get(fighter, ()))
    cands = []
    for k in keys:
        cands += idx.get(k, [])
    slot = slot_of(move)
    words = SLOT_WORDS.get(slot, ()) if r_is_special(move) else NORMAL_WORDS.get(move, ())
    sw = SIG_WORDS.get(flag.sig, ())
    hits = []
    for d in cands:
        text = (d.get("id", "") + " " + d.get("behaviour", "") + " " + d.get("ours", "")).lower().replace("-", " ")
        if any(w in text for w in words) and (not sw or any(w in text for w in sw)):
            hits.append(d["id"])
    return hits[:3]


def r_is_special(move):
    return slot_of(move) >= 0


def sev_rank(s):
    return {"H": 0, "M": 1, "L": 2, "i": 3, "-": 4}[s]


def report(game, path, out, only=None):
    heads, rows = load(path)
    divs = divergences(game)
    idx = div_index(divs, game)
    per = collections.defaultdict(list)   # fighter -> [(row, [flags])]
    by_fl = collections.defaultdict(dict)
    for r in rows:
        if r.get("load_failed"):
            per[r["fighter"]].append((r, [Flag("load", "H", "the fighter failed to load", "load failure")]))
            continue
        by_fl[(r["fighter"], r["loadout"])][r["move"]] = r
    for (fighter, loadout), mv in by_fl.items():
        if only and fighter != only:
            continue
        head = heads.get((fighter, loadout))
        ch = dict(charge_flags(game, fighter, loadout, head, mv))
        for move, r in mv.items():
            if move.endswith("_tap") or move.endswith("_hold"):   # (the charge pair: its own flag only, the rest is the ground run's)
                fl = [ch[move]] if move in ch else []
            else:
                fl = flags_for(game, r, mv, head)
            per[fighter].append((r, fl))
    # counts
    nmoves = sum(len(v) for v in per.values())
    sev_count = collections.Counter()
    sig_count = collections.Counter()
    for v in per.values():
        for r, fl in v:
            real = [x for x in fl if x.sev in "HML"]
            if real:
                sev_count[min((x.sev for x in real), key=sev_rank)] += 1
            for x in real:
                sig_count[(x.sig, x.sev)] += 1
    # shared causes among the H moves
    groups = collections.defaultdict(list)
    for fighter, v in per.items():
        for r, fl in v:
            for x in fl:
                if x.sev != "H":
                    continue
                key = x.cause or x.sig
                if x.sig in ("unbound",):
                    key = "unbound: " + x.text.split(": ", 1)[1][:90]
                if x.sig == "noart":
                    key = "article not made"
                groups[key].append((fighter, r, x))
    return per, nmoves, sev_count, sig_count, groups, idx, heads


def mv_label(r):
    s = MOVE_NAME.get(r["move"], r["move"])
    if r.get("label"):
        s += " (%s)" % r["label"]
    if r.get("loadout", "1111") != "1111":
        s += " [%s]" % r["loadout"]
    return s


def write_md(game, title_game, per, nmoves, sev_count, sig_count, groups, idx, out, intro):
    L = []
    L.append(f"# {title_game}: per-move audit, 2026-12-20\n")
    L.append(intro)
    nf = len(per)
    nfl = sum(1 for v in per.values() for r, fl in v if any(x.sev in "HML" for x in fl))
    L.append(f"\n## Counts\n\n{nf} fighters, {nmoves} move runs; {nfl} with a flag: **{sev_count['H']} H**, {sev_count['M']} M, {sev_count['L']} L "
             "(a move counts once, at its highest).\n")
    L.append("| signal | H | M | L |\n|---|---|---|---|")
    for sig in ("noentry", "grab", "nostop", "wd", "ko", "nan", "nobox", "noart", "charge", "unbound", "travel", "hidden"):
        h, m, l = (sig_count[(sig, s)] for s in "HML")
        if h or m or l:
            L.append(f"| {sig} | {h} | {m} | {l} |")
    # ranked H summary
    L.append("\n## Ranked: the H moves, by shared cause\n")
    L.append("Largest groups first. Each line: fighter, move, what was seen; the divergence that already covers it, when one does.\n")
    order = sorted(groups.items(), key=lambda kv: (-len({f for f, _, _ in kv[1]}), kv[0]))
    for key, items in order:
        fighters = sorted({f for f, _, _ in items})
        L.append(f"### {key} ({len(items)} move{'s' if len(items) > 1 else ''}, {len(fighters)} fighter{'s' if len(fighters) > 1 else ''})\n")
        for f, r, x in sorted(items, key=lambda t: (t[0], t[1]["move"])):
            d = div_for(idx, f, r["move"], x, game)
            L.append(f"- {f}: {mv_label(r)}: {x.text}" + (f" (divergence {', '.join(d)})" if d else ""))
        L.append("")
    # per fighter
    L.append("## Per fighter\n")
    L.append("Every flagged move (H, M, L; `i` lines are informational, not counted). Moves not listed showed nothing.\n")
    for fighter in sorted(per):
        v = per[fighter]
        flagged = [(r, fl) for r, fl in v if any(x.sev in "HMLi" for x in fl)]
        nh = sum(1 for r, fl in v if any(x.sev == "H" for x in fl))
        nm = sum(1 for r, fl in v if any(x.sev == "M" for x in fl) and not any(x.sev == "H" for x in fl))
        L.append(f"### {fighter} ({nh} H, {nm} M)\n")
        if not flagged:
            L.append("Nothing flagged.\n")
            continue
        for r, fl in sorted(flagged, key=lambda t: (min(sev_rank(x.sev) for x in t[1]), list(MOVE_NAME).index(t[0]["move"]) if t[0]["move"] in MOVE_NAME else 99, t[0].get("loadout", ""))):
            for x in sorted(fl, key=lambda x: sev_rank(x.sev)):
                if x.sev == "-":
                    continue
                d = div_for(idx, fighter, r["move"], x, game) if x.sev in "HM" else []
                nums = "" if x.sig in ("noentry", "grab") else f" [{r['dur']} ticks, dmg {r['dmg']:.1f}, boxes {r['hb_ticks']}+{r['art_hb_ticks']}]"
                L.append(f"- **{x.sev}** {mv_label(r)}: {x.sig}: {x.text}{nums}" + (f" (divergence {', '.join(d)})" if d else ""))
        L.append("")
    open(out, "w").write("\n".join(L) + "\n")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--game", required=True, choices=("sm4sh", "ultimate"))
    ap.add_argument("--run", metavar="BUILD_DIR", help="run BUILD_DIR/frontend_<game>_moveaudit --all into --in first")
    ap.add_argument("--in", dest="inp", default=None, help="the tool's JSON lines (default /tmp/smashengine/moveaudit/<game>.jsonl)")
    ap.add_argument("--out", default=None, help="the report (default research/<game>/audit/moves-2026-12-20.md)")
    ap.add_argument("--intro", default=None, help="a Markdown file put under the title (the signals' notes, the hand checks)")
    ap.add_argument("--fighter", default=None)
    a = ap.parse_args()
    inp = a.inp or f"/tmp/smashengine/moveaudit/{a.game}.jsonl"
    if a.run:
        os.makedirs(os.path.dirname(inp), exist_ok=True)
        exe = os.path.join(a.run, f"frontend_{a.game}_moveaudit")
        env = dict(os.environ, SDL_AUDIO_DRIVER="dummy")
        subprocess.run([exe, "--all", "-o", inp], check=True, env=env, stderr=subprocess.DEVNULL)
    out = a.out or os.path.join(ROOT, "research", a.game, "audit", "moves-2026-12-20.md")
    per, nmoves, sev_count, sig_count, groups, idx, heads = report(a.game, inp, out, a.fighter)
    intro = open(a.intro).read() if a.intro else ""
    os.makedirs(os.path.dirname(out), exist_ok=True)
    write_md(a.game, {"sm4sh": "Smash 4", "ultimate": "Ultimate"}[a.game], per, nmoves, sev_count, sig_count, groups, idx, out, intro)
    print(f"{out}: {len(per)} fighters, {nmoves} moves, H {sev_count['H']} M {sev_count['M']} L {sev_count['L']}")


if __name__ == "__main__":
    main()
