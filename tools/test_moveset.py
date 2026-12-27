#!/usr/bin/env python3
"""No-network check of research/movesets: every fighter in data/fighters.toml has a file for each game it is in,
every file parses, and the provenance fields are present. Also exercises the wikitext parser on a synthetic table."""
import os
import sys
import tomllib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import moveset as ms  # noqa: E402

STATUSES = {"ok", "alias", "no-page", "no-table"}
fails = []


def check(c, msg):
    if not c:
        fails.append(msg)


# parser self-test (no files needed)
sample = """{{MovesetTable
|game=SSBB
|neutralname=Headbutt ({{ja|ずつき|Zutsuki}})
|neutral1dmg=2%
|neutraldesc=Quick. See [[stale move negation|staling]].
|fsmashname=Thundershock
|fsmashdmg={{ChargedSmashDmgSSBB|20}} (early), {{ChargedSmashDmgSSBB|14}} (late)
|ftiltupdmg=10%
|ftiltsidedmg=9%
|usname=Quick Attack
|usdmg=3% (first), 2-4% (second)
}}"""
moves, extra, _, n = ms.parse_page(sample)
by = {m["slot"]: m for m in moves}
check(n == 1, "table count")
check(by["jab"]["name"] == "Headbutt" and by["jab"]["name_ja"] == "Zutsuki", "jab name")
check(by["jab"]["description"] == "Quick. See staling.", "jab description cleaned")
check(by["jab1"]["damage"] == "2%", "jab1 damage")
check(by["fsmash"]["damage"] == "20% (early), 14% (late)", "charged-smash template")
check(ms.numbers(by["fsmash"]["damage"]) == [20, 14], "damage numbers")
check(by["ftilt"]["damage_variants"] == {"up": "10%", "side": "9%"}, "ftilt variants")
check(ms.numbers(by["up_b"]["damage"]) == [3, 2, 4], "range numbers")

for g in ms.GAMES:
    ids = ms.roster(g)
    check(len(ids) > 0, f"{g}: empty roster")
    nok = 0
    for f in ids:
        p = ms.tpath(g, f)
        if not os.path.exists(p):
            fails.append(f"missing {p}")
            continue
        try:
            d = tomllib.load(open(p, "rb"))
        except Exception as e:  # noqa: BLE001
            fails.append(f"{p}: {e}")
            continue
        m = d.get("meta", {})
        check(m.get("fighter") == f and m.get("game") == g, f"{p}: meta fighter/game")
        check(m.get("status") in STATUSES, f"{p}: status {m.get('status')}")
        check(bool(m.get("licence")) and bool(m.get("tier")), f"{p}: licence/tier")
        if m.get("status") == "ok":
            nok += 1
            check(m.get("revision_id", 0) > 0 and m.get("url", "").startswith("https://www.ssbwiki.com/"), f"{p}: provenance")
            check(len(d.get("move", [])) >= 15, f"{p}: only {len(d.get('move', []))} moves")
        if m.get("status") == "alias":
            check(os.path.exists(ms.tpath(g, m["alias_of"])), f"{p}: alias target missing")
    check(nok >= 0.8 * len(ids), f"{g}: only {nok}/{len(ids)} fighters have a real table")
    # every file in the directory parses (extras included)
    d = os.path.join(ms.OUT, g)
    for fn in os.listdir(d):
        if fn.endswith(".toml"):
            try:
                tomllib.load(open(os.path.join(d, fn), "rb"))
            except Exception as e:  # noqa: BLE001
                fails.append(f"{g}/{fn}: {e}")

if fails:
    print("\n".join(fails[:50]))
    print(f"FAIL: {len(fails)} problems")
    sys.exit(1)
print("moveset database OK")
