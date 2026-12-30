#!/usr/bin/env python3
"""weeb_import.py: fills the WEEB TRASH theme's media folder from a character plan and a folder of character pictures.

    python3 -I tools/themes/weeb_import.py PLAN MALDIR [--out DIR] [--fighters FILE] [--roster FILE] [--seed N] [--force]

PLAN is a JSON list of entries {series, era, year, in_slot_range, rank_in_series_era, mal_id, mal_name, ...}: the characters to use,
"planned" ones (`in_slot_range` true, with an `era`) and "spares" (no era). MALDIR holds `img/<mal_id>.jpg`, one MyAnimeList character
picture each, already cropped to a standard portrait (the same picture goes on the shirt and in the select screen's box), and
optionally `matches.json` (series names). Both are only ever read.

What goes where. Every costume of every select-screen pick of a game gets a character, the most popular anime on the Smash franchises highest
on the character select's grid:
  * the games take the planned characters by era: ssb64 <- pre-1999, melee <- 1999-2004, brawl <- 2005-2012, sm4sh <- 2013-2018,
    ultimate <- post-2018. When a game's era has more characters than slots, whole series are taken most popular first and the last one cut
    by rank; when it has fewer, the other eras' leftovers, then other planned characters, then spares fill in (series the game already has
    first, then a seeded shuffle), and only then are pictures repeated;
  * anime popularity: a series' `slots_for_series_era` in the game's era (the plan's own share for it, from its popularity; ties in the
    plan's order, which ranks them), then for series with none (other eras' leftovers, spares) how many characters it brings; within a
    series the game's era first, then `rank_in_series_era` (1 = its most popular character);
  * Smash franchise order (data/css/roster_order.txt, "Name (x, y)": x video-game popularity, y Nintendo audience overlap, both 0..100):
    the top band (y >= 50, the file's Nintendo block: the grid's top-left and top-right quadrants) first, then the rest; within each by
    x + y, highest first. Both axes count equally: y alone would rank Ice Climber (32.5, 96) above Pokemon (92, 92.1), x alone would mix
    Minecraft and Sonic into the top; x + y gives Mario, Pokemon, Zelda, Animal Crossing, Donkey Kong, Kirby, ... Fighters not in the file
    come last ("Other");
  * the correlation: the slots run franchise by franchise in that order, each franchise's picks in the file's order, each pick's costumes
    0..n, and the characters in popularity order fill them in turn. So the most popular series' top character is costume 0 of the top
    franchise's first fighter, its next characters that fighter's next costumes, then the next fighter's; a series can share a fighter with
    the next one and spill over onto the next franchise. Everything is deterministic for a given --seed.
  * only select-screen picks: a fighter data/fighters.toml marks `playable = false` (Giga Bowser, the Wire Frames, Fighting Alloys and
    Fighting Mii Team, Master/Crazy Hand, Sandbag, Giga Mac, Mega Lucario, Wario-Man, Nana) or `status = "broken"` gets no entry (the
    engine shows those with the fighter they are a form of, or with no picture). A pick of several bodies is one pick: the Ice Climbers
    are Popo (Nana wears his); the Pokemon Trainer (with Squirtle, Ivysaur, Charizard) and Pyra/Mythra share one cell (CELL_GROUPS, as
    engine/frontend/fsession.c cell_root), so they take one character per costume and every body of the cell gets the same entry. Sheik,
    Zero Suit Samus and Smash 4's lone Charizard keep cells of their own, so picks of their own.
A character whose picture is missing is skipped (the next one takes its place); one the plan lists twice is used once, as its first
planned (`in_slot_range`) entry, else its first.

Writes under DIR (default data_night/themes/weeb_trash/media, gitignored: the pictures are third-party and never committed):
  img/<mal_id>.jpg   the character's picture, copied as is
  art.toml           one [[art]] block per costume and body: game, fighter id and its kind in that game, costume index, character, series,
                     MyAnimeList id (the attribution card's link https://myanimelist.net/character/<id>), image. The engine reads this.
Python 3.11+.
"""
import argparse
import json
import os
import random
import shutil
import sys
import tomllib

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
GAMES = ["ssb64", "melee", "brawl", "sm4sh", "ultimate"]
ERAS = {"ssb64": "pre-1999", "melee": "1999-2004", "brawl": "2005-2012", "sm4sh": "2013-2018", "ultimate": "post-2018"}
COSTUMES = {"ssb64": 4, "melee": 5, "brawl": 4, "sm4sh": 8, "ultimate": 8}   # a game's usual costume count (the engine wraps a fighter with more or fewer)


CELL_GROUPS = ("pokemon_trainer", "pyra")   # forms that share their base's cell (engine/frontend/fsession.c cell_root)
TOP_BAND = 50.0   # roster_order.txt's y from which a franchise is in the Nintendo block (the grid's top half)


def load_fighters(path):
    """-> {game: [(id, kind, pick)]} in the manifest's order: the select-screen picks' bodies (not `playable = false`, not broken); `pick`
    is the cell's id (the group's base for CELL_GROUPS forms, else the fighter itself)."""
    with open(path, "rb") as f:
        fighters = tomllib.load(f).get("fighter", {})
    out = {g: [] for g in GAMES}
    for fid, t in fighters.items():
        if t.get("playable") is False:
            continue
        pick = t["forms_of"] if t.get("forms_of") in CELL_GROUPS else fid
        for g in GAMES:
            if isinstance(t.get(g), dict) and t[g].get("kind") and t[g].get("status") != "broken":
                out[g].append((fid, t[g]["kind"], pick))
    return out


def load_roster(path):
    """-> [(franchise, x, y, [fighter ids])] from roster_order.txt (the lines "Name (x, y): id id ..."), in the file's order."""
    out = []
    if not os.path.isfile(path):
        return out
    for line in open(path, encoding="utf-8"):
        line = line.strip()
        if not line or line.startswith("#") or ":" not in line:
            continue
        head, ids = line.rsplit(":", 1)
        name, _, xy = head.partition("(")
        try:
            x, y = (float(v) for v in xy.rstrip().rstrip(")").split(","))
        except ValueError:
            x = y = 0.0
        out.append((name.strip(), x, y, [i.split(":")[-1] for i in ids.split()]))
    return out


def franchise_order(roster):
    """The franchises top band first (y >= TOP_BAND), then by x + y, highest first (stable: ties keep the file's order)."""
    return sorted(roster, key=lambda r: (r[2] < TOP_BAND, -(r[1] + r[2])))


def slots_for(game, fighters, roster):
    """-> [(franchise, [(pick, [(id, kind) bodies], costume)...])] in franchise_order; a franchise's slots in pick (the file's order of
    its first body), costume order. Every body of the game is in exactly one pick."""
    bodies = {}
    for fid, kind, pick in fighters[game]:
        bodies.setdefault(pick, []).append((fid, kind))
    pick_of = {fid: pick for fid, _, pick in fighters[game]}
    seen, groups = set(), []
    for name, _, _, ids in franchise_order(roster):
        ps = []
        for i in ids:
            p = pick_of.get(i)
            if p is not None and p not in seen:
                seen.add(p), ps.append(p)
        if ps:
            groups.append((name, ps))
    rest = [p for p in bodies if p not in seen]
    if rest:
        groups.append(("Other", rest))
    n = COSTUMES[game]
    return [(name, [(p, bodies[p], c) for p in ps for c in range(n)]) for name, ps in groups]


def person(name):
    """MAL's "Joestar, Joseph" as "Joseph Joestar"."""
    if "," in name:
        a, b = name.split(",", 1)
        return (b.strip() + " " + a.strip()).strip()
    return name.strip()


def series_name(key, names):
    q = names.get(key)
    return (q if q else key.replace("_", " ")).title().replace("'S", "'s")


def toml_str(s):
    return '"' + str(s).replace("\\", "\\\\").replace('"', '\\"') + '"'


def select(plan, imgdir, fighters, roster, seed):
    """-> ({game: [entries in packing order]}, stats). Entries are the plan's dicts."""
    have = {}
    missing = 0
    for e in plan:
        if e.get("mal_id") is None:
            continue
        if os.path.isfile(os.path.join(imgdir, "%d.jpg" % e["mal_id"])):
            if e["mal_id"] not in have or (e.get("in_slot_range") and not have[e["mal_id"]].get("in_slot_range")):
                have[e["mal_id"]] = e   # (a character the plan lists twice: its first planned entry)
        else:
            missing += 1
    uniq = list(have.values())
    order = {e["mal_id"]: k for k, e in enumerate(uniq)}   # the plan's order: its ranking, the tie-break
    first = {}
    for e in uniq:
        first.setdefault(e["series"], order[e["mal_id"]])
    cap = {g: sum(len(s) for _, s in slots_for(g, fighters, roster)) for g in GAMES}
    rng = random.Random(seed)
    used, got = set(), {g: [] for g in GAMES}
    stats = {"slots": cap, "missing": missing, "plan": {}, "other_era": {}, "spare": {}, "repeat": {}}

    def by_series(es, g):
        """[(series, [entries])] most popular first (module docstring), each series' entries its game's era first, then by rank."""
        d = {}
        for e in sorted(es, key=lambda e: (e.get("era") != ERAS[g], e.get("rank_in_series_era") or 1 << 30, order[e["mal_id"]])):
            d.setdefault(e["series"], []).append(e)
        share = lambda es: max([e.get("slots_for_series_era") or 0 for e in es if e.get("era") == ERAS[g] and e.get("in_slot_range")] or [0])
        return sorted(d.items(), key=lambda kv: (-share(kv[1]), 0 if share(kv[1]) else -len(kv[1]), first[kv[0]]))

    for g in GAMES:   # the era's own characters: whole series, most popular first
        pool = [e for e in uniq if e.get("in_slot_range") and e.get("era") == ERAS[g] and e["mal_id"] not in used]
        for _, es in by_series(pool, g):
            for e in es:
                if len(got[g]) < cap[g]:
                    got[g].append(e), used.add(e["mal_id"])
        stats["plan"][g] = len(got[g])
    for g in GAMES:   # short: other eras' leftovers, other planned ones, then spares; series the game has first
        extra = {"other_era": [e for e in uniq if e.get("in_slot_range") and e["mal_id"] not in used],
                 "other_era2": [e for e in uniq if e.get("era") and not e.get("in_slot_range") and e["mal_id"] not in used],
                 "spare": [e for e in uniq if not e.get("era") and e["mal_id"] not in used]}
        for kind in ("other_era", "other_era2", "spare"):
            if len(got[g]) >= cap[g]:
                break
            pool = extra[kind]
            ours = {e["series"] for e in got[g]}
            rng.shuffle(pool)
            pool.sort(key=lambda e: e["series"] not in ours)   # (stable: the shuffle orders within)
            n0 = len(got[g])
            for e in pool:
                if len(got[g]) < cap[g] and e["mal_id"] not in used:
                    got[g].append(e), used.add(e["mal_id"])
            stats["spare" if kind == "spare" else "other_era"][g] = stats["spare" if kind == "spare" else "other_era"].get(g, 0) + len(got[g]) - n0
        stats["repeat"][g] = 0
        base = list(got[g])
        while base and len(got[g]) < cap[g]:   # still short: repeats, in order
            got[g].append(base[stats["repeat"][g] % len(base)])
            stats["repeat"][g] += 1
    out = {}
    for g in GAMES:   # the packing order: most popular series first, a repeat after its original's series
        uniq_g, reps = got[g][:len(got[g]) - stats["repeat"][g]], got[g][len(got[g]) - stats["repeat"][g]:]
        out[g] = [e for _, es in by_series(uniq_g, g) for e in es] + reps
    return out, stats


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("plan")
    ap.add_argument("maldir")
    ap.add_argument("--out", default=os.path.join(ROOT, "data_night", "themes", "weeb_trash", "media"))
    ap.add_argument("--fighters", default=os.path.join(ROOT, "data", "fighters.toml"))
    ap.add_argument("--roster", default=os.path.join(ROOT, "data", "css", "roster_order.txt"))
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--force", action="store_true", help="copy the pictures again")
    a = ap.parse_args(argv)
    with open(a.plan, encoding="utf-8") as f:
        plan = json.load(f)
    imgdir = os.path.join(a.maldir, "img")
    names = {}
    mp = os.path.join(a.maldir, "matches.json")
    if os.path.isfile(mp):
        with open(mp, encoding="utf-8") as f:
            for k, v in json.load(f).items():
                if isinstance(v, dict) and v.get("queries"):
                    names[k] = v["queries"][0]
    fighters, roster = load_fighters(a.fighters), load_roster(a.roster)
    chosen, stats = select(plan, imgdir, fighters, roster, a.seed)
    os.makedirs(os.path.join(a.out, "img"), exist_ok=True)
    blocks, table, nslots = [], {}, 0
    for g in GAMES:
        queue = list(chosen[g])
        for fr, slots in slots_for(g, fighters, roster):
            for _, bodies, c in slots:
                if not queue:
                    break
                e = queue.pop(0)
                nslots += 1
                dst = os.path.join(a.out, "img", "%d.jpg" % e["mal_id"])
                if a.force or not os.path.isfile(dst):
                    shutil.copyfile(os.path.join(imgdir, "%d.jpg" % e["mal_id"]), dst)
                table.setdefault((g, fr), {}).setdefault(e["series"], 0)
                table[(g, fr)][e["series"]] += 1
                for fid, kind in bodies:
                    blocks.append("[[art]]\ngame = %s\nfighter = %s\nkind = %s\ncostume = %d\ncharacter = %s\ntag = %s\nseries = %s\nmal = %d\nimage = %s\n" % (
                        toml_str(g), toml_str(fid), toml_str(kind), c, toml_str(person(e.get("mal_name") or "")), toml_str("mal%d" % e["mal_id"]),
                        toml_str(series_name(e["series"], names)), e["mal_id"], toml_str("img/%d.jpg" % e["mal_id"])))
    tmp = os.path.join(a.out, "art.toml.part")
    with open(tmp, "w", encoding="utf-8") as f:
        f.write("# Written by tools/themes/weeb_import.py: the pictures here (character art from MyAnimeList) and who they show.\n\n" + "\n".join(blocks))
    os.replace(tmp, os.path.join(a.out, "art.toml"))
    for g in GAMES:
        print("%-9s slots %4d  planned %4d  other planned %4d  spares %4d  repeats %4d" % (
            g, stats["slots"][g], stats["plan"][g], stats["other_era"].get(g, 0), stats["spare"].get(g, 0), stats["repeat"][g]))
        for (gg, fr), ss in table.items():
            if gg == g:
                print("    %-22s %s" % (fr, ", ".join("%s (%d)" % (k, v) for k, v in sorted(ss.items(), key=lambda kv: -kv[1]))))
    print("%d costumes with art (%d blocks: a cell's bodies share one) in %s; %d plan entries had no picture" % (nslots, len(blocks), a.out, stats["missing"]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
