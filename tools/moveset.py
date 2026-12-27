#!/usr/bin/env python3
"""SSBWiki moveset database: fetch (cached), parse, write research/movesets/<game>/<fighter>.toml, show, diff.

  moveset.py GAME FIGHTER [SLOT]        print a fighter's table compactly (slot: jab1, ftilt, neutral_b, ...)
  moveset.py --diff FIGHTER GAME1 GAME2 what changed between two games (names, damage)
  moveset.py --refresh [GAME [FIGHTER]] re-fetch through the cache (a page already cached is reused;
                                        --force re-requests it) and rewrite the TOML files
  moveset.py --list GAME                fighters with a file for GAME

GAME is one of ssb64 melee brawl sm4sh ultimate. Text only, from ssbwiki.com's MediaWiki API (CC BY-SA 3.0);
see research/movesets/README.md. Raw API responses are cached on the cache drive, never in the repo.
"""
import argparse
import datetime
import json
import os
import re
import sys
import time
import tomllib
import urllib.error
import urllib.parse
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "research", "movesets")
CACHE = os.environ.get("SSBWIKI_CACHE", os.path.expandvars("$SM_CACHE_DIR/ssbwiki"))
API = "https://www.ssbwiki.com/api.php"
UA = "smashengine-moveset/1.0"
GAMES = ["ssb64", "melee", "brawl", "sm4sh", "ultimate"]
SUFFIX = {"ssb64": "SSB", "melee": "SSBM", "brawl": "SSBB", "sm4sh": "SSB4", "ultimate": "SSBU"}
GAME_NAME = {"ssb64": "Super Smash Bros.", "melee": "Super Smash Bros. Melee", "brawl": "Super Smash Bros. Brawl",
             "sm4sh": "Super Smash Bros. for Nintendo 3DS / Wii U", "ultimate": "Super Smash Bros. Ultimate"}
LICENCE = "SSBWiki text, CC BY-SA 3.0 (https://www.ssbwiki.com/SmashWiki:Copyrights). Personal research use, not distributed."
TIER = ("4: community research (DESIGN section 3). A claim to check, never a fact; decomp, traces and the game's own "
        "data files all override it. Record anything relied on in research/<game>/claims.toml.")

# fighters.toml id -> wiki page base name where it is not the display name
NAME_OVERRIDE = {
    "pokemon_trainer": "Pokémon Trainer", "rob": "R.O.B.", "rosalina": "Rosalina & Luma",
    "male_wireframe": "Male Wire Frame", "female_wireframe": "Female Wire Frame",
    "pyra": "Pyra", "mythra": "Mythra",
}
# wiki roster-category pages that fighters.toml has no entry for (bosses, the Mii umbrella page): extra files
EXTRA = {
    "brawl": {k: (n, f"{n} (SSBB)") for k, n in [("rayquaza", "Rayquaza"), ("ridley", "Ridley"), ("meta_ridley", "Meta Ridley"),
                                                  ("petey_piranha", "Petey Piranha"), ("porky", "Porky"), ("duon", "Duon"),
                                                  ("galleom", "Galleom")]},
    "sm4sh": {"mii_fighter": ("Mii Fighter", "Mii Fighter (SSB4)")},
    "ultimate": {"mii_fighter": ("Mii Fighter", "Mii Fighter (SSBU)"), "master_hand": ("Master Hand", "Master Hand (SSBU)"),
                 "pokemon_trainer": ("Pokemon Trainer", "Pokémon Trainer (SSBU)")},
}
# no page of their own: id -> (game-independent) parent fighter whose page covers them, or None for "no moveset"
ALIAS = {"nana": "ice_climbers"}
NO_MOVESET = {
    "pokemon_trainer": "the Trainer has no attacks of his own: see squirtle, ivysaur, charizard (Brawl pages per Pokemon)",
    "wario_man": "Wario-Man is Wario's Final Smash form (no moveset of its own)",
    "giga_bowser": "Giga Bowser is Bowser's Final Smash form (page 'Giga Bowser (Final Smash)' or Melee's boss)",
    "giga_mac": "Giga Mac is Little Mac's Final Smash form",
    "mega_lucario": "Mega Lucario is Lucario's Final Smash form",
    "red_alloy": "Alloys are Subspace Emissary enemies", "blue_alloy": "Alloys are Subspace Emissary enemies",
    "yellow_alloy": "Alloys are Subspace Emissary enemies", "green_alloy": "Alloys are Subspace Emissary enemies",
    "male_wireframe": "Wireframes are Melee/Special Brawl test fighters", "female_wireframe": "Wireframes are Melee/Special Brawl test fighters",
    "sandbag": "Sandbag does not attack", "master_hand": "boss", "crazy_hand": "boss",
    "fighting_mii_brawler": "Fighting Mii (Ultimate/4 Spirit-battle fighter), no page", "fighting_mii_swordfighter": "Fighting Mii, no page",
    "fighting_mii_gunner": "Fighting Mii, no page",
}
# a form fighter whose moves live on its parent's page: id -> parent id (the file is an alias stub)
FORM_OF = {"squirtle": "pokemon_trainer", "ivysaur": "pokemon_trainer", "charizard": "pokemon_trainer"}
FORM_OWN_PAGE_GAMES = {"squirtle": ("sm4sh", "ultimate"), "ivysaur": ("ultimate",), "charizard": ("sm4sh", "ultimate")}


def fighters():
    d = tomllib.load(open(os.path.join(ROOT, "data", "fighters.toml"), "rb"))["fighter"]
    return dict(d)


def roster(game):
    return [k for k, v in fighters().items() if game in v]


def wiki_title(fid, game, fdata=None):
    base = NAME_OVERRIDE.get(fid) or (fdata or fighters()[fid])["name"]
    return f"{base} ({SUFFIX[game]})"


# ---------------------------------------------------------------- fetching

def _safe(title):
    return re.sub(r"[^A-Za-z0-9._-]", "_", title)


def _cpath(title):
    return os.path.join(CACHE, "pages", _safe(title) + ".json")


_last = [0.0]


def api(**params):
    """One polite API call: >=1.2 s apart, retries with backoff, stops dead on a block."""
    params.update(format="json", formatversion=2)
    url = API + "?" + urllib.parse.urlencode(params)
    for attempt in range(5):
        wait = 1.2 - (time.time() - _last[0])
        if wait > 0:
            time.sleep(wait)
        _last[0] = time.time()
        try:
            req = urllib.request.Request(url, headers={"User-Agent": UA, "Accept-Encoding": "identity"})
            with urllib.request.urlopen(req, timeout=90) as r:
                return json.load(r)
        except urllib.error.HTTPError as e:
            if e.code in (403, 401):
                sys.exit(f"ssbwiki blocked us (HTTP {e.code}); stopping rather than working around it")
            if e.code in (429, 500, 502, 503, 504):
                back = 5 * 3 ** attempt
                print(f"  HTTP {e.code}, backing off {back}s", file=sys.stderr)
                time.sleep(back)
                continue
            raise
        except (urllib.error.URLError, TimeoutError) as e:
            back = 5 * 3 ** attempt
            print(f"  {e}, backing off {back}s", file=sys.stderr)
            time.sleep(back)
    sys.exit("ssbwiki: too many failures, stopping")


def fetch_pages(titles, force=False):
    """-> {requested title: cache record}. Uncached titles go out in batches of 50."""
    os.makedirs(os.path.join(CACHE, "pages"), exist_ok=True)
    need = [t for t in dict.fromkeys(titles) if force or not os.path.exists(_cpath(t))]
    for i in range(0, len(need), 50):
        batch = need[i:i + 50]
        print(f"fetching {len(batch)} pages ({i + len(batch)}/{len(need)})", file=sys.stderr)
        r = api(action="query", prop="revisions", rvprop="content|ids|timestamp", rvslots="main",
                redirects=1, titles="|".join(batch))
        q = r["query"]
        redirect = {x["from"]: x["to"] for x in q.get("redirects", [])}
        norm = {x["from"]: x["to"] for x in q.get("normalized", [])}
        pages = {p["title"]: p for p in q["pages"]}
        today = datetime.date.today().isoformat()
        for t in batch:
            n = norm.get(t, t)
            n = redirect.get(n, n)
            p = pages.get(n)
            rec = {"requested": t, "title": n, "fetched": today}
            if p is None or p.get("missing") or "revisions" not in p:
                rec["missing"] = True
            else:
                rv = p["revisions"][0]
                rec.update(revid=rv["revid"], timestamp=rv.get("timestamp"), content=rv["slots"]["main"]["content"])
            with open(_cpath(t), "w") as f:
                json.dump(rec, f)
    out = {}
    for t in titles:
        with open(_cpath(t)) as f:
            out[t] = json.load(f)
    return out


# ---------------------------------------------------------------- wikitext

def brace_end(s, i):
    """index just past the {{...}} starting at s[i]."""
    d = 0
    j = i
    while j < len(s):
        if s.startswith("{{", j):
            d += 1
            j += 2
        elif s.startswith("}}", j):
            d -= 1
            j += 2
            if d == 0:
                return j
        else:
            j += 1
    return len(s)


def split_top(body):
    """split on | at depth 0 of {{ }} and [[ ]]."""
    parts, cur, d, k, i = [], [], 0, 0, 0
    while i < len(body):
        two = body[i:i + 2]
        if two == "{{":
            d += 1; cur.append(two); i += 2
        elif two == "}}":
            d -= 1; cur.append(two); i += 2
        elif two == "[[":
            k += 1; cur.append(two); i += 2
        elif two == "]]":
            k -= 1; cur.append(two); i += 2
        elif body[i] == "|" and d == 0 and k == 0:
            parts.append("".join(cur)); cur = []; i += 1
        else:
            cur.append(body[i]); i += 1
    parts.append("".join(cur))
    return parts


def parse_template(s):
    """'{{Name|a|k=v}}' -> (name, [positional], {k: v})"""
    body = s[2:-2]
    parts = split_top(body)
    name = parts[0].strip()
    pos, kw = [], {}
    for p in parts[1:]:
        m = re.match(r"\s*([A-Za-z0-9_\- ]+?)\s*=(.*)$", p, re.S)
        if m and not p.lstrip().startswith("{{"):
            kw[m.group(1).strip()] = m.group(2).strip()
        else:
            pos.append(p.strip())
    return name, pos, kw


def find_templates(text, prefix):
    out = []
    for m in re.finditer(r"\{\{\s*" + re.escape(prefix), text, re.I):
        out.append(text[m.start():brace_end(text, m.start())])
    return out


_TPL_KEEP_ARG = re.compile(r"^(SSB|SSBM|SSBB|SSB4|SSBU|SSB3DS|SSBWiiU|GameIcon|Pikmin|Mother)", re.I)


def _tpl_sub(m):
    name, pos, kw = parse_template(m.group(0))
    n = name.lower()
    if n == "ja":
        return pos[1] if len(pos) > 1 else (pos[0] if pos else "")
    if n.startswith("chargedsmashdmg"):
        return (pos[0] if pos else "") + "%"
    if n in ("'", "apostrophe"):
        return "'"
    if n in ("nbsp",):
        return " "
    if n in ("b", "tt", "color", "colour", "hl", "bold", "nowrap", "abbr", "small", "frac"):
        return pos[-1] if pos else ""
    if _TPL_KEEP_ARG.match(name) and pos:
        return pos[-1] if _TPL_KEEP_ARG.match(name) and len(pos) > 1 and n.startswith("gameicon") else pos[0]
    if n in ("sic", "ft", "frames"):
        return pos[0] if pos else ""
    if pos:
        return pos[-1]
    return ""


def clean(s):
    if s is None:
        return ""
    s = re.sub(r"<!--.*?-->", "", s, flags=re.S)
    s = re.sub(r"<ref[^>]*?/>|<ref[^>]*?>.*?</ref>", "", s, flags=re.S)
    s = re.sub(r"<math>(.*?)</math>", r"\1", s, flags=re.S)
    # innermost templates first
    for _ in range(6):
        n = re.sub(r"\{\{(?:(?!\{\{|\}\}).)*\}\}", _tpl_sub, s, flags=re.S)
        if n == s:
            break
        s = n
    s = re.sub(r"\[\[(?:File|Image|Category):[^\]]*\]\]", "", s, flags=re.I)
    s = re.sub(r"\[\[(?:[^\]|]*\|)?([^\]]*)\]\]", r"\1", s)
    s = re.sub(r"\[https?://\S+ ([^\]]*)\]", r"\1", s)
    s = re.sub(r"<br\s*/?>", " / ", s, flags=re.I)
    s = re.sub(r"</?(?:small|span|sup|sub|b|i|u|center|div|nowiki|big)[^>]*>", "", s, flags=re.I)
    s = re.sub(r"<[^>]+>", "", s)
    s = s.replace("&nbsp;", " ").replace("&amp;", "&").replace("&times;", "x").replace("&ndash;", "-")
    s = re.sub(r"'{2,5}", "", s)
    s = re.sub(r"^[*#:]+\s*", "", s, flags=re.M)
    s = re.sub(r"[ \t]*\n[ \t]*", " ", s)
    s = re.sub(r" {2,}", " ", s)
    return s.strip(" /\n")


def name_ja(raw):
    """romaji of the first {{ja|kana|romaji}} in a name field."""
    m = re.search(r"\{\{ja\|[^|}]*\|([^|}]*)", raw or "")
    return m.group(1).strip() if m else ""


def english_name(raw):
    """'Headbutt ({{ja|..}}, ''Literal'')' -> 'Headbutt'; multi-name <br> lists are kept joined by ' / '."""
    parts = re.split(r"<br\s*/?>", raw or "")
    outs = []
    for p in parts:
        p = re.sub(r"\(\s*\{\{ja\|.*$", "", p, flags=re.S)
        p = re.sub(r"\{\{ja\|.*$", "", p, flags=re.S)
        p = clean(p).strip(" ,;(")
        if p:
            outs.append(p)
    return " / ".join(outs)


NUM = re.compile(r"(?<![\w.])(\d+(?:\.\d+)?)\s*%")
RANGE = re.compile(r"(?<![\w.])(\d+(?:\.\d+)?)\s*[-–]\s*(\d+(?:\.\d+)?)\s*%")


def numbers(s):
    """damage numbers in a cleaned damage string, in order (a range a-b% gives both ends)."""
    s = re.sub(r"(?<![\w.])(\d+(?:\.\d+)?)\s*[-–]\s*(\d+(?:\.\d+)?)\s*%", r"\1% \2%", s)
    s = re.sub(r"\(\s*hits?\s*[\d\-–, ]+\)", "", s, flags=re.I)  # '(hits 1-4)' would otherwise read as numbers
    return [float(x) if "." in x else int(x) for x in NUM.findall(s)]


# ---------------------------------------------------------------- MovesetTable

SLOT_MAP = {
    "neutral": "jab", "ftilt": "ftilt", "utilt": "utilt", "dtilt": "dtilt", "dash": "dash_attack",
    "fsmash": "fsmash", "usmash": "usmash", "dsmash": "dsmash",
    "nair": "nair", "fair": "fair", "bair": "bair", "uair": "uair", "dair": "dair", "zair": "zair",
    "grab": "grab", "pummel": "pummel", "fthrow": "fthrow", "bthrow": "bthrow", "uthrow": "uthrow", "dthrow": "dthrow",
    "dashgrab": "dash_grab", "pivotgrab": "pivot_grab", "grabair": "air_grab",
    "floorf": "getup_front", "floorb": "getup_back", "floort": "getup_trip", "floord": "getup_down", "floorg": "getup_ground",
    "edgef": "ledge_fast", "edges": "ledge_slow", "edge": "ledge", "edgea": "ledge_attack",
    "ns": "neutral_b", "ss": "side_b", "us": "up_b", "ds": "down_b", "fs": "final_smash",
    "ns2": "neutral_b2", "ss2": "side_b2", "us2": "up_b2", "ds2": "down_b2",
    "fs2": "final_smash2", "ns3": "neutral_b3", "ss3": "side_b3", "us3": "up_b3", "ds3": "down_b3",
}
# damage-ish field suffixes that are not plain 'dmg': ftiltupdmg -> slot ftilt, variant 'up'
FIELD_RE = re.compile(r"^(?P<slot>[a-z0-9]+?)(?P<var>[a-z0-9]*?)(?P<f>name|desc|dmg|angles|count|inf|infdmg|infname|infdesc)$")


def moveset_params(text):
    """all {{MovesetTable}} templates on the page -> list of {key: raw value}."""
    tables = []
    for t in find_templates(text, "MovesetTable"):
        _, pos, kw = parse_template(t)
        tables.append(kw)
    return tables


def slot_split(key):
    """'neutral1dmg' -> ('neutral','1','dmg'); 'ftiltupdmg' -> ('ftilt','up','dmg'); None if not a move field."""
    for suf in ("name", "desc", "dmg", "angles"):
        if key.endswith(suf):
            stem = key[:-len(suf)]
            break
    else:
        return None
    # longest known slot that prefixes the stem (so 'ns2name' -> ns2, 'ftiltup' -> ftilt + 'up')
    best = None
    for s in SLOT_MAP:
        if stem.startswith(s) and (best is None or len(s) > len(best)):
            best = s
    if best is None:
        return (stem, "", suf) if stem else None   # an unlisted move (glide, taunt attack, ...): slot = its own key
    return best, stem[len(best):], suf


def build_moves(kw):
    moves = {}   # slot -> dict
    order = []
    extra = {}
    for key, raw in kw.items():
        sp = slot_split(key)
        if key == "game" or key.endswith(("page", "count")):
            continue
        if sp is None:
            extra[key] = raw
            continue
        slot, var, field = sp
        if slot == "neutral" and var == "inf":
            continue   # handled below as jab_loop
        if slot == "neutral" and var and var.isdigit() and field == "dmg":
            sid = f"jab{var}"
            m = moves.setdefault(sid, {"slot": sid})
            m["damage"] = clean(raw)
            continue
        sid = SLOT_MAP.get(slot, slot)
        m = moves.setdefault(sid, {"slot": sid})
        if sid not in order:
            order.append(sid)
        if field == "name":
            m["name"] = english_name(raw)
            ja = name_ja(raw)
            if ja:
                m["name_ja"] = ja
        elif field == "desc":
            m["description"] = clean(raw)
        elif field == "dmg":
            v = clean(raw)
            if var:
                m.setdefault("damage_variants", {})[var] = v
            else:
                m["damage"] = v
        elif field == "angles":
            m["angles"] = clean(raw)
    # jab loop / infinite: 'neutralinfdmg' -> jab_loop
    for key in ("neutralinfdmg",):
        if key in kw:
            moves["jab_loop"] = {"slot": "jab_loop", "name": "Rapid jab", "damage": clean(kw[key])}
    # empty placeholder names like '&nbsp;' become ''
    return moves, extra


SLOT_ORDER = ["jab", "jab1", "jab2", "jab3", "jab_loop", "ftilt", "utilt", "dtilt", "dash_attack", "fsmash", "usmash", "dsmash",
              "nair", "fair", "bair", "uair", "dair", "zair", "grab", "dash_grab", "pivot_grab", "pummel", "fthrow", "bthrow",
              "uthrow", "dthrow", "getup_front", "getup_back", "getup_trip", "getup_down", "getup_ground",
              "ledge_fast", "ledge_slow", "ledge", "ledge_attack",
              "neutral_b", "neutral_b2", "neutral_b3", "side_b", "side_b2", "side_b3", "up_b", "up_b2", "up_b3",
              "down_b", "down_b2", "down_b3", "final_smash", "final_smash2"]


def sort_moves(moves):
    idx = {s: i for i, s in enumerate(SLOT_ORDER)}
    return sorted(moves.values(), key=lambda m: (idx.get(m["slot"], 999), m["slot"]))


# ---------------------------------------------------------------- other sections

def template_by_prefix(text, prefix):
    outs = []
    for t in find_templates(text, prefix):
        name, pos, kw = parse_template(t)
        outs.append((name, pos, kw))
    return outs


def parse_extras(text):
    ex = {}
    tau = template_by_prefix(text, "Taunt")
    if tau:
        _, pos, kw = tau[0]
        ex["taunt"] = {k: clean(v) for k, v in kw.items() if k.startswith("desc")}
    ap = template_by_prefix(text, "Appearance")
    if ap:
        ex["appearance"] = {k: clean(v) for k, v in ap[0][2].items() if k.startswith("desc")}
    idl = template_by_prefix(text, "Idle")
    if idl:
        ex["idle"] = {k: clean(v) for k, v in idl[0][2].items() if k.startswith("desc")}
    vic = template_by_prefix(text, "Victory")
    if vic:
        ex["victory"] = {k: clean(v) for k, v in vic[0][2].items() if k.startswith("desc") or k.endswith("desc")}
    return ex


def parse_page(text):
    """-> (moves list, leftover table keys, extras, n_tables)"""
    tables = moveset_params(text)
    if not tables:
        return [], {}, parse_extras(text), 0
    moves, extra = build_moves(tables[0])
    for n, t in enumerate(tables[1:], 2):   # later tables (alternate forms): slots get a '@tN' suffix
        m2, e2 = build_moves(t)
        for s, m in m2.items():
            m["slot"] = f"{s}@t{n}"
            moves[m["slot"]] = m
    return sort_moves(moves), extra, parse_extras(text), len(tables)


# ---------------------------------------------------------------- TOML output

def q(s):
    return json.dumps(s, ensure_ascii=False)


def write_toml(path, meta, moves, extras, notes):
    L = ["# Generated by tools/moveset.py from SSBWiki wikitext. Do not hand-edit; rerun --refresh.",
         f"# {LICENCE}", "", "[meta]"]
    for k, v in meta.items():
        L.append(f"{k} = {q(v) if isinstance(v, str) else json.dumps(v)}")
    L.append("")
    for k, d in extras.items():
        if not d:
            continue
        L.append(f"[{k}]")
        for kk, vv in d.items():
            L.append(f"{kk} = {q(vv)}")
        L.append("")
    for m in moves:
        L.append("[[move]]")
        L.append(f"slot = {q(m['slot'])}")
        for k in ("name", "name_ja", "damage"):
            if m.get(k):
                L.append(f"{k} = {q(m[k])}")
        nums = numbers(m.get("damage", ""))
        if nums:
            L.append(f"damage_numbers = {json.dumps(nums)}")
        for var, v in (m.get("damage_variants") or {}).items():
            L.append(f"damage_{var} = {q(v)}")
        if m.get("angles"):
            L.append(f"angles = {q(m['angles'])}")
        if m.get("description") and m["description"] != " ":
            L.append(f"description = {q(m['description'])}")
        L.append("")
    if notes:
        L.append("[unparsed]")
        for k, v in notes.items():
            L.append(f"{q(k)} = {q(clean(v))}")
        L.append("")
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write("\n".join(L))


def tpath(game, fid):
    return os.path.join(OUT, game, fid + ".toml")


def build(games, only=None, force=False):
    fs = fighters()
    stats = {}
    for g in games:
        ids = [f for f in roster(g) + list(EXTRA.get(g, {})) if only in (None, f)]
        titles = {}
        for f in ids:
            if f in EXTRA.get(g, {}):
                fs[f] = {"name": EXTRA[g][f][0]}
                titles[f] = EXTRA[g][f][1]
            else:
                titles[f] = wiki_title(f, g, fs[f])
        # Nana, form alias stubs and the like are resolved after the fetch
        recs = fetch_pages(list(titles.values()), force=force)
        for f in ids:
            rec = recs[titles[f]]
            meta = {"game": g, "game_name": GAME_NAME[g], "fighter": f, "name": fs[f]["name"],
                    "licence": LICENCE, "tier": TIER}
            if f in EXTRA.get(g, {}):
                meta["not_in_fighters_toml"] = True
            moves, extra, extras, ntab = [], {}, {}, 0
            status = "ok"
            if f in ALIAS:
                par = ALIAS[f]
                status = "alias"
                meta.update(alias_of=par, note=f"{fs[f]['name']} shares {fs[par]['name']}'s page and moveset table")
                meta["source_page"] = rec.get("title", titles[f])
            elif rec.get("missing"):
                status = "no-page"
                meta["note"] = NO_MOVESET.get(f, "no SSBWiki page with this title")
                meta["source_page_tried"] = titles[f]
            else:
                meta.update(source_page=rec["title"], revision_id=rec["revid"], revision_timestamp=rec.get("timestamp") or "",
                            url="https://www.ssbwiki.com/" + urllib.parse.quote(rec["title"].replace(" ", "_"), safe="()_.,'&:/-"),
                            fetched=rec["fetched"])
                moves, extra, extras, ntab = parse_page(rec["content"])
                if not ntab:
                    status = "no-table"
                    meta["note"] = NO_MOVESET.get(f, "page has no MovesetTable (see source page)")
                else:
                    meta["tables"] = ntab
                    if len(moves) < 15:
                        status = "thin"
                        meta["note"] = f"thin table: {len(moves)} moves"
            if f in EXTRA.get(g, {}) and not moves:   # wiki-only boss pages without a table: no file
                if os.path.exists(tpath(g, f)):
                    os.remove(tpath(g, f))
                stats.setdefault(g, {}).setdefault("extra-skipped", []).append(f)
                continue
            meta["status"] = status
            meta["move_count"] = len(moves)
            write_toml(tpath(g, f), meta, moves, extras, extra)
            stats.setdefault(g, {}).setdefault(status, []).append(f)
    return stats


# ---------------------------------------------------------------- show / diff

def load(game, fid):
    p = tpath(game, fid)
    if not os.path.exists(p):
        sys.exit(f"no file {p}")
    d = tomllib.load(open(p, "rb"))
    if d["meta"].get("alias_of"):
        return load(game, d["meta"]["alias_of"])
    return d


def fmt_move(m, full=True):
    s = f"{m['slot']:<13} {m.get('name', '')}"
    if m.get("damage"):
        s += f"  [{m['damage']}]"
    for k, v in m.items():
        if k.startswith("damage_") and k != "damage_numbers":
            s += f"  {{{k[7:]}: {v}}}"
    if full and m.get("description"):
        s += "\n    " + m["description"]
    return s


def cmd_show(game, fid, slot=None):
    d = load(game, fid)
    mt = d["meta"]
    print(f"{mt['name']} / {game}: {mt.get('source_page', '-')} rev {mt.get('revision_id', '-')} ({mt['status']}, {mt['move_count']} moves)")
    if mt.get("note"):
        print("note:", mt["note"])
    for m in d.get("move", []):
        if slot and m["slot"] != slot and not m["slot"].startswith(slot + "@"):
            continue
        print(fmt_move(m))
    if not slot:
        for sec in ("taunt", "appearance", "idle", "victory"):
            for k, v in d.get(sec, {}).items():
                print(f"{sec}.{k}: {v}")


def cmd_diff(fid, g1, g2):
    a, b = load(g1, fid), load(g2, fid)
    ma = {m["slot"]: m for m in a.get("move", [])}
    mb = {m["slot"]: m for m in b.get("move", [])}
    for s in sorted(set(ma) | set(mb), key=lambda s: (SLOT_ORDER.index(s.split("@")[0]) if s.split("@")[0] in SLOT_ORDER else 999, s)):
        x, y = ma.get(s), mb.get(s)
        if x and not y:
            print(f"- {s}: only in {g1}: {x.get('name', '')} [{x.get('damage', '')}]")
        elif y and not x:
            print(f"+ {s}: only in {g2}: {y.get('name', '')} [{y.get('damage', '')}]")
        else:
            ch = []
            if x.get("name") != y.get("name"):
                ch.append(f"name {x.get('name')!r} -> {y.get('name')!r}")
            if x.get("damage") != y.get("damage"):
                ch.append(f"damage {x.get('damage', '')!r} -> {y.get('damage', '')!r}")
            if ch:
                print(f"~ {s}: " + "; ".join(ch))


def category_members(cat, force=False):
    path = os.path.join(CACHE, "categories", _safe(cat) + ".json")
    if os.path.exists(path) and not force:
        return json.load(open(path))
    out, cont = [], {}
    while True:
        r = api(action="query", list="categorymembers", cmtitle="Category:" + cat, cmlimit=500, cmnamespace=0, **cont)
        out += [m["title"] for m in r["query"]["categorymembers"]]
        if "continue" not in r:
            break
        cont = {"cmcontinue": r["continue"]["cmcontinue"]}
    os.makedirs(os.path.dirname(path), exist_ok=True)
    json.dump(out, open(path, "w"))
    return out


def cmd_roster_check(force=False):
    """wiki 'Characters (GAME)' category vs our fighters.toml, per game."""
    fs = fighters()
    for g in GAMES:
        ours = {wiki_title(f, g, fs[f]) for f in roster(g)}
        wiki = {t for t in category_members(f"Characters ({SUFFIX[g]})", force) if t.endswith(f"({SUFFIX[g]})")}
        print(f"{g}: wiki category {len(wiki)} pages, ours {len(ours)}")
        print("   in wiki, not in fighters.toml:", sorted(wiki - ours) or "-")
        print("   in fighters.toml, not in category:", sorted(ours - wiki) or "-")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--refresh", action="store_true", help="fetch (cached) and rewrite TOML for GAME [FIGHTER] or all")
    ap.add_argument("--force", action="store_true", help="with --refresh: re-request pages even if cached")
    ap.add_argument("--diff", action="store_true", help="--diff FIGHTER GAME1 GAME2")
    ap.add_argument("--list", action="store_true", help="--list GAME")
    ap.add_argument("--roster-check", action="store_true", help="compare the wiki Characters (GAME) categories with fighters.toml")
    ap.add_argument("args", nargs="*")
    a = ap.parse_args()
    if a.refresh:
        games = [a.args[0]] if a.args else GAMES
        st = build(games, a.args[1] if len(a.args) > 1 else None, a.force)
        for g, d in st.items():
            print(g, {k: len(v) for k, v in d.items()})
            for k, v in d.items():
                if k != "ok":
                    print(f"   {k}: {', '.join(v)}")
    elif a.roster_check:
        cmd_roster_check(a.force)
    elif a.diff:
        if len(a.args) != 3:
            ap.error("--diff FIGHTER GAME1 GAME2")
        cmd_diff(*a.args)
    elif a.list:
        for f in roster(a.args[0]):
            print(f)
    else:
        if len(a.args) not in (2, 3):
            ap.error("GAME FIGHTER [SLOT]")
        cmd_show(*a.args)


if __name__ == "__main__":
    main()
