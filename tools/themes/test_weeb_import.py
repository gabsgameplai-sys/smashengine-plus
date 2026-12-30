#!/usr/bin/env python3
"""Checks weeb_import.py on a made-up plan and picture folder (no real pictures): era assignment, select-screen picks only (no bosses,
enemies, Giga Bowser; a cell of several bodies one pick), the franchise order (top band first, by x + y), the most popular series' top
character on the top franchise's first costume, series kept together, spares and repeats when short, missing pictures skipped, determinism; and that the WEEB TRASH theme's committed files are valid
and carry no personal path and that the shipped theme folders fit the theme library (a library cap once hid the last ones in the picker)."""
import json
import os
import re
import sys
import tempfile
import tomllib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..")
sys.path.insert(0, HERE)
import weeb_import as w  # noqa: E402

fighters = w.load_fighters(os.path.join(ROOT, "data", "fighters.toml"))
roster = w.load_roster(os.path.join(ROOT, "data", "css", "roster_order.txt"))
assert [len(fighters[g]) for g in w.GAMES] == [12, 26, 40, 58, 89], [len(fighters[g]) for g in w.GAMES]   # bodies, playable only
NOT_PICKS = {"giga_bowser", "male_wireframe", "female_wireframe", "sandbag", "master_hand", "crazy_hand", "red_alloy", "blue_alloy",
             "yellow_alloy", "green_alloy", "giga_mac", "mega_lucario", "wario_man", "nana", "fighting_mii_brawler", "fighting_mii_gunner"}
picks = {}
for g in w.GAMES:   # every body of a game is in exactly one pick of one franchise group, every slot counted once
    sl = w.slots_for(g, fighters, roster)
    ids = [(p, c) for _, s in sl for p, _, c in s]
    bodies = [i for _, s in sl for _, b, c in s if c == 0 for i, _ in b]
    assert len(ids) == len(set(ids)) and len(bodies) == len(set(bodies)) == len(fighters[g]), g
    assert not NOT_PICKS & set(bodies), (g, NOT_PICKS & set(bodies))
    assert sl[0][0] == "Mario" and sl[0][1][0][0] == "mario" and "Other" not in [n for n, _ in sl], g
    picks[g] = {p: [i for i, _ in b] for _, s in sl for p, b, _ in s}
assert [len(picks[g]) for g in w.GAMES] == [12, 26, 37, 58, 86], [len(picks[g]) for g in w.GAMES]
assert picks["brawl"]["pokemon_trainer"] == ["pokemon_trainer", "squirtle", "ivysaur", "charizard"]
assert picks["ultimate"]["pokemon_trainer"] == ["squirtle", "ivysaur", "charizard"] and picks["ultimate"]["pyra"] == ["pyra", "mythra"]
assert picks["sm4sh"]["pokemon_trainer"] == ["charizard"] and picks["melee"]["ice_climbers"] == ["ice_climbers"] and "sheik" in picks["melee"]
# the franchise order: the top band (y >= 50) first, each band by x + y
fake = [("Low", 99.0, 10.0, ["a"]), ("TopRight", 30.0, 96.0, ["b"]), ("TopLeft", 90.0, 90.0, ["c"]), ("Edge", 1.0, 50.0, ["d"]), ("Mid", 60.0, 40.0, ["e"])]
assert [r[0] for r in w.franchise_order(fake)] == ["TopLeft", "TopRight", "Edge", "Low", "Mid"]
order = [r[0] for r in w.franchise_order(roster)]
assert order[:3] == ["Mario", "Pokémon", "Zelda"] and max(order.index(r[0]) for r in roster if r[2] >= 50) < min(order.index(r[0]) for r in roster if r[2] < 50)
assert w.person("Joestar, Joseph") == "Joseph Joestar" and w.person("Penpen") == "Penpen"
assert w.series_name("one_piece", {}) == "One Piece" and w.series_name("x", {"x": "jojo no kimyou na bouken"}) == "Jojo No Kimyou Na Bouken"

# a made-up plan: a few series per era, some spares, one entry whose picture is missing
tmp = tempfile.mkdtemp(prefix="weebimport_")
os.makedirs(os.path.join(tmp, "img"))
plan, mid = [], 1
for era, series in (("pre-1999", ["a", "b"]), ("1999-2004", ["c"]), ("2005-2012", ["d"]), ("2013-2018", ["e"]), ("post-2018", ["f", "g"])):
    for s in series:
        n, share = {"a": (30, 5), "b": (30, 9), "f": (20, 3), "g": (10, 7)}.get(s, (30, 30))   # (characters, the plan's share: b and g the popular ones)
        for r in range(n, 0, -1):   # (listed worst first: the rank, not the list's order, decides)
            plan.append({"tag": "t%d" % mid, "series": s, "era": era, "in_slot_range": True, "rank_in_series_era": r, "slots_for_series_era": share,
                         "mal_id": mid, "mal_name": "L%d, F%d" % (mid, mid)})
            mid += 1
for k in range(40):
    plan.append({"tag": None, "series": "s%d" % (k % 4), "era": None, "in_slot_range": False, "mal_id": mid, "mal_name": "Spare %d" % mid})
    mid += 1
plan.append({"tag": "gone", "series": "a", "era": "pre-1999", "in_slot_range": True, "rank_in_series_era": 99, "mal_id": mid, "mal_name": "Gone"})
for e in plan:
    if e["mal_id"] != mid:
        open(os.path.join(tmp, "img", "%d.jpg" % e["mal_id"]), "wb").write(b"x")
chosen, st = w.select(plan, os.path.join(tmp, "img"), fighters, roster, 1)
cap = st["slots"]
assert st["missing"] == 1
for g in w.GAMES:
    assert len(chosen[g]) == cap[g], (g, len(chosen[g]), cap[g])
assert st["plan"]["ssb64"] == 48 and st["repeat"]["ultimate"] > 0, st   # (48 pre-1999 for 48 slots; ultimate has 30 planned and runs out of everything)
assert all(e["era"] == "pre-1999" for e in chosen["ssb64"])
# the most popular series first (the plan's share, not its size or order), each by rank: rank 1 is the first slot
assert [e["series"] for e in chosen["ssb64"][:30]] == ["b"] * 30 and [e["rank_in_series_era"] for e in chosen["ssb64"][:3]] == [1, 2, 3]
assert chosen["ultimate"][0]["series"] == "g" and chosen["ultimate"][0]["rank_in_series_era"] == 1
# a series stays one run in the packing order
# (repeats, when everything is used, come after every series, so a picture's copy never sits on the next costume)
runs = [k for k, _ in __import__("itertools").groupby(e["series"] for e in chosen["melee"][:len(chosen["melee"]) - st["repeat"]["melee"]])]
assert st["repeat"]["ultimate"] and len({e["mal_id"] for e in chosen["ultimate"][:-st["repeat"]["ultimate"]]}) == cap["ultimate"] - st["repeat"]["ultimate"]
assert len(runs) == len(set(runs)), runs
chosen2, _ = w.select(plan, os.path.join(tmp, "img"), fighters, roster, 1)
assert [e["mal_id"] for e in chosen["ultimate"]] == [e["mal_id"] for e in chosen2["ultimate"]], "deterministic for a seed"
# the whole run writes a valid art.toml the engine's keys are in
out = os.path.join(tmp, "media")
planp = os.path.join(tmp, "plan.json")
json.dump(plan, open(planp, "w"))
assert w.main([planp, tmp, "--out", out]) == 0
t = tomllib.load(open(os.path.join(out, "art.toml"), "rb"))["art"]
assert len(t) == sum(cap.values()) + sum((len(b) - 1) * w.COSTUMES[g] for g in w.GAMES for b in picks[g].values()) and all(os.path.isfile(os.path.join(out, a["image"])) for a in t)
assert {"game", "fighter", "kind", "costume", "character", "tag", "series", "mal", "image"} <= set(t[0])
first = [a for a in t if a["game"] == "ultimate"][0]   # the top series' rank 1 on the top franchise's first fighter, costume 0
assert (first["fighter"], first["costume"], first["mal"]) == ("mario", 0, chosen["ultimate"][0]["mal_id"]), first
for g, cell in (("brawl", "pokemon_trainer"), ("ultimate", "pokemon_trainer"), ("ultimate", "pyra")):   # a cell's bodies wear one character
    for c in range(w.COSTUMES[g]):
        assert len({a["mal"] for a in t if a["game"] == g and a["costume"] == c and a["fighter"] in picks[g][cell]}) == 1, (g, cell, c)
assert not NOT_PICKS & {a["fighter"] for a in t}

# the theme's committed file: valid TOML, the partner prop (the shirt's before 2026-12-21) with a known look, not a placeholder, no personal path
d = os.path.join(ROOT, "data_night", "themes", "weeb_trash")
th = tomllib.load(open(os.path.join(d, "theme.toml"), "rb"))
assert th["name"] == "WEEB TRASH" and not th.get("placeholder") and th["props"][0]["kind"] == "shirt" and th["props"][0]["mode"] == "decal"
assert th["props"][0].get("look", "scene") in ("plain", "scene", "glow", "graded", "shadow", "fog", "ghost", "sticker")   # (partner.c kPartnerLookName)
assert "/Users/" not in open(os.path.join(d, "theme.toml")).read()
# the theme library must hold every shipped theme folder (THEME_MAX_LIB): past it the alphabetically last ones silently vanish from the picker
cap_lib = int(re.search(r"#define THEME_MAX_LIB (\d+)", open(os.path.join(ROOT, "engine", "frontend", "theme.h")).read()).group(1))
shipped = [x for t in ("data", "data_night") for x in os.listdir(os.path.join(ROOT, t, "themes"))
           if os.path.isfile(os.path.join(ROOT, t, "themes", x, "theme.toml"))]   # (the day folder's and the night pack's)
assert len(shipped) + 8 <= cap_lib, (len(shipped), cap_lib)   # (room left for the player's own)
print("weeb_import: ok")
