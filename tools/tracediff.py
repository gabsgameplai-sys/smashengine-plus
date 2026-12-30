#!/usr/bin/env python3
"""Compare an emulator trace (expected) against an engine trace (actual) under DESIGN §2.1.

Trace format: one JSON object per line, {"tick": N, ..., "fighters": [{field: value}, ...]}.

Fields are split by the game profile:
  exact       must be equal on every tick (states, frame counters, flags, damage)
  vector      float vectors: relative tolerance (--rel) with an absolute floor (--abs)
  position    like vector, but the allowance also grows by --drift of the distance the
              fighter has travelled so far, so long scenarios may drift slowly
Anything not listed in the profile is ignored, so new trace fields never break old diffs.
--exact-all compares every shared field bit-for-bit (for debugging a port).
--ignore PATTERN (repeatable) leaves fields out of the comparison by profile name ("hurtboxes.*", "shield.*"): a
scenario that judges one aspect (P+ movement against its probe traces, which log hurtboxes the vanilla movement
references never had) says so on its command line.
--strict also counts a profiled field the expected trace has and the actual lacks, and treats a
missing or empty record list (hitboxes, events, ...) as zero records, so an event or box the engine
doesn't produce fails instead of going unnoticed.

Exit status: 0 if the scenario passes, 1 otherwise.
"""
import argparse
import fnmatch
import json
import math
import sys

# Field names follow probes/TRACE.md; nested objects flatten to dotted names ("vel.air").
# Patterns ending in ".*" match every field under that prefix.
# Hits (probes/TRACE.md §2.1): which boxes exist, their ids and properties, body/shield state and
# every event's kind, participants, damage and frame counts are exact (DESIGN §2.1); box positions,
# sizes, shield health, knockback and launch vectors are continuous.
HIT_EXACT = {"hitboxes.count", "hitboxes.*.id", "hitboxes.*.group", "hitboxes.*.bone", "hitboxes.*.damage",
             "hitboxes.*.angle", "hitboxes.*.kbg", "hitboxes.*.bkb", "hitboxes.*.wkb", "hitboxes.*.element",
             "hitboxes.*.hit", "grabboxes.count", "grabboxes.*.id", "hurtboxes.count", "hurtboxes.*.state",
             "body.*", "shield.active", "stale.*",
             "events.count", "events.*.type", "events.*.attacker", "events.*.victim", "events.*.hitbox",
             "events.*.hurtbox", "events.*.victim_hitbox", "events.*.damage", "events.*.angle",
             "events.*.hitlag", "events.*.hitlag_attacker", "events.*.hitstun", "events.*.di", "events.*.source"}
HIT_VECTOR = {"hitboxes.*.pos", "hitboxes.*.pos_prev", "hitboxes.*.size", "grabboxes.*.pos", "grabboxes.*.size",
              "hurtboxes.*.a", "hurtboxes.*.b", "hurtboxes.*.pos", "hurtboxes.*.size", "shield.health",
              "shield.size", "events.*.knockback", "events.*.launch_angle", "events.*.launch"}
COMMON = {
    "exact": {"game_status", "state", "state_frame", "facing", "ground", "jumps_used", "percent",
              "hitlag", "hitstun", "stick", "buttons"} | HIT_EXACT,
    "vector": {"vel.*", "anim_frame", "anim_rate", "ecb.*"} | HIT_VECTOR,
    "position": {"pos"},
}
# Projectiles and articles (probes/TRACE.md §2.2): the top-level "items" list, one record per item
# in spawn order. Identity, state and frame counters are exact; motion and boxes continuous (items
# move far, so their positions are vectors: 1% of the value, not a drift over a path).
ITEM_EXACT = {"items.count", "items.*.id", "items.*.kind", "items.*.owner", "items.*.state", "items.*.facing",
              "items.*.ground", "items.*.lifetime", "items.*.hitlag", "items.*.hitboxes.count",
              "items.*.hitboxes.*.id", "items.*.hitboxes.*.group", "items.*.hitboxes.*.damage",
              "items.*.hitboxes.*.angle", "items.*.hitboxes.*.kbg", "items.*.hitboxes.*.bkb",
              "items.*.hitboxes.*.wkb", "items.*.hitboxes.*.element", "items.*.hitboxes.*.hit",
              "events.*.attacker_item", "reflect.active"}
ITEM_VECTOR = {"items.*.pos", "items.*.vel", "items.*.anim_frame", "items.*.hitboxes.*.pos",
               "items.*.hitboxes.*.pos_prev", "items.*.hitboxes.*.size", "reflect.size"}
# Melee's stage (probes/TRACE.md §2.6): which moving collision joints are on and the stages' logic
# states are exact; the joints' vertices, animation frames and Fountain of Dreams' heights continuous.
MELEE_STAGE_EXACT = {"x.melee.stage.on", "x.melee.stage.iz.count", "x.melee.stage.iz.*.state",
                     "x.melee.stage.iz.*.timer", "x.melee.stage.ps.*"}
MELEE_STAGE_VECTOR = {"x.melee.stage.joints.*.v", "x.melee.stage.joints.*.frame", "x.melee.stage.iz.*.height",
                      "x.melee.stage.iz.*.target"}
PROFILES = {
    # SSB64 units (1/3 cm); Mario is ~320 tall. Its weapons are the "items" list (probes/TRACE.md §2.2).
    "ssb64": dict(COMMON, abs=1.0, exact=COMMON["exact"] | ITEM_EXACT, vector=COMMON["vector"] | ITEM_VECTOR),
    # Melee: modern units (~0.1 m). Its items include presentation-only ones the engine doesn't
    # simulate (research/melee/divergences.toml melee.item.cosmetic): the blaster guns (74, 75),
    # Mario's cape and Dr. Mario's sheet (83, 84), Kirby's copies of the blaster guns (138, 139) and of Game & Watch's pan (156: a held visual, it_802C74D8), the star his lost ability comes out as (52, It_Kind_Unk1), his Hammer (51: a held visual, no hitboxes),
    # Sheik's held needles (80; Kirby's copy of them 153) and vanish effect (86), Peach's parasol (103) and Toad (104: simulated since the
    # item entity, and exact against a trace that has it; ignored so older traces without it stay valid); and Yoshi's
    # Story's Shy Guys (210, melee.story.shyguys), and the Ice Climbers' Belay rope (113, itclimbersstring.c: a string of links the
    # engine only counts an item serial for, melee.climbers.rope).
    "melee": dict(COMMON, abs=0.01, exact=COMMON["exact"] | ITEM_EXACT | MELEE_STAGE_EXACT | {"char", "port", "x.melee.sub",
                                                                                    # the held item (melee_helditem.c), an item's damage (melee_itemhit.c)
                                                                                    "x.melee.item", "items.*.x.melee.damage_taken"},
                  vector=COMMON["vector"] | ITEM_VECTOR | MELEE_STAGE_VECTOR,
                  ignore_items={74, 75, 80, 83, 84, 86, 103, 104, 113, 138, 139, 153, 156, 210, 52, 51}),
    # Brawl: also the status's situation, the subaction (motion kind) and which kinetic energies
    # are on (probes/dolphin/brawl_probe.c fields)
    # and the regrab lockout (x.brawl.cliff_no_catch_frame, Int_Cliff_No_Catch_Frame)
    # Articles are items (TRACE.md §2.2); Fox's and Falco's blaster guns (weapon kinds 30, 35, 38) are held
    # presentation (their status and position aren't simulated; research/brawl/divergences.toml
    # brawl.fox.blaster-model), but they still take an id. Zero Suit Samus's Paralyzer gun (98), the pieces of
    # her entrance armor (66) and the armor items they become (1090) are the same (brawl.zss.entrance). Kirby's Hammer (6) and the Stone (131)
    # are held visuals with no hitbox (brawl.kirby.articles).
    # Diddy Kong's Peanut Popgun (54) is held presentation too (its facing and place are unset memory in the probe: brawl.diddy.gun-model).
    "brawl": dict(COMMON, abs=0.01, exact=COMMON["exact"] | ITEM_EXACT | {"x.brawl.situation", "x.brawl.motion_kind",
                                                                          "x.brawl.energy_enabled",
                                                                          "x.brawl.cliff_no_catch_frame"},
                  vector=COMMON["vector"] | ITEM_VECTOR | {"x.brawl.stamina"}, ignore_items={4, 6, 30, 94, 35, 38, 54, 66, 98, 111, 131, 152, 1090},   # (stamina: the Pokemon Trainer's Pokemon's, brawl.pokemon.stamina)
                  # Accepted divergence brawl.anim.leg-ik-threshold (research/brawl/divergences.toml,
                  # user 2026-09-26): the leg-IK thigh test sits exactly on its f32 threshold, moving
                  # capsule ends up to 0.044. The larger leg-ik-fade / capture-physics errors are NOT
                  # covered and still fail.
                  field_abs={"hurtboxes.*.a": 0.05, "hurtboxes.*.b": 0.05}),
    # Smash 4: also the situation and the motion kind (probes/cemu fields), and the motion's end frame;
    # of the hits, each hit's staleness multiplier and unrounded hitstun, and the whole-body status
    # (body.x.sm4sh.status, under body.*)
    # The ledge's work variables (probes/TRACE.md: the frames in the air, the regrab lockout, whether the next
    # ledge catch is intangible) are exact too.
    # Its items (weapons) as Melee's; the ones the engine doesn't simulate are left out: Fox's blaster gun (26,
    # held while he fires), his entrance Arwing (29) and Mario's entrance pipe (5: at his spawn point for the
    # entrance's ticks 12-162) (research/sm4sh/divergences.toml sm4sh.weapon.cosmetic).
    # S4-9: the status counter (state_frame, hitlag included), the previous status, the kinetic module's type and which energies
    # are enabled, and the hitbox slot's ACMD words (ground / air, element, sound level and kind exact; trip and the hitlag and
    # SDI multipliers continuous) come from the probe's status-units record, kinetic module and slot words (ADDRESSES.md).
    "sm4sh": dict(COMMON, abs=0.01, exact=COMMON["exact"] | ITEM_EXACT | {"x.sm4sh.situation", "x.sm4sh.motion", "x.sm4sh.air_frames",
                                                             "x.sm4sh.cliff_no_catch", "x.sm4sh.cliff_xlu",
                                                             "x.sm4sh.prev_state", "x.sm4sh.kinetic_type", "x.sm4sh.energy_enabled",
                                                             "hitboxes.*.x.sm4sh.ground_air", "hitboxes.*.x.sm4sh.element",
                                                             "hitboxes.*.x.sm4sh.sfx_level", "hitboxes.*.x.sm4sh.sfx",
                                                             "hitboxes.*.x.sm4sh.clang"},
                  vector=COMMON["vector"] | ITEM_VECTOR | {"x.sm4sh.motion_end_frame", "events.*.x.sm4sh.stale_mul",
                                                   "events.*.x.sm4sh.hitstun_f", "hitboxes.*.x.sm4sh.trip",
                                                   "hitboxes.*.x.sm4sh.hitlag_mul", "hitboxes.*.x.sm4sh.sdi_mul"},
                  ignore_items={5, 26, 29, 303, 89}),   # (303: Pac-Man's entrance, sm4sh.weapon.cosmetic; 89: Ness's yo-yo string, which
                                                         # has no status in the game (state -1, facing 0, place 0 for its first 5 ticks), then sits on
                                                         # his RHaveN as ours does: sm4sh.ness.yoyo-string)
    # Ultimate: also the situation, the motion kind (hash40) and its end frame, the kinetic type,
    # which kinetic energies are on and the previous status (probes/switch plugin fields)
    # Event damage is continuous here: the game rounds one staleness multiplier two ways (the damage
    # log's and the attack power's), an ulp apart (ult_damage.c stale_mul).
    "ultimate": dict(COMMON, abs=0.01,
                     exact=(COMMON["exact"] - {"events.*.damage"}) | {"x.ultimate.situation", "x.ultimate.motion",
                                                                     "x.ultimate.kinetic_type", "x.ultimate.energy_enabled",
                                                                     "x.ultimate.prev_state",
                                                                     # tick 0: the match's 1v1 damage multiplier
                                                                     "x.ultimate.one_on_one_ratio"},
                     vector=COMMON["vector"] | {"x.ultimate.motion_end", "events.*.damage"} | ITEM_VECTOR,
                     # Weapons (probes/switch items.rs): the items list, the reflector; Fox's blaster gun (89)
                     # is presentation only (research/ultimate/divergences.toml ult.fox.blaster-gun); so are Falco's (132), Samus's (42), Pit's bow (144)
                     # Link's bow (30) and Toon Link's (194): held guns and bows the engine doesn't simulate
                     # Young Link's bow (423) and Diddy Kong's Peanut Popgun (162): held props too (wave 6)
                     # the probe's cosmetic ordinals (id >= 1000, items.rs cosmetic(): props and helper objects, wave 14e) are not simulated either: -1 stands for them
                     ignore_items={89, 132, 42, 144, 30, 194, 423, 162, -1,
                                   # Samus's grapple beam (45) and the Young / Toon Link hookshot (425, 426 / 196, 197): the articles ride the model's bones and their clips (research/ultimate/divergences.toml ult.link.hook-article)
                                   45, 425, 426, 196, 197}),
}
PROFILES["ultimate"]["exact"] = PROFILES["ultimate"]["exact"] | ITEM_EXACT


def glob_match(name, pattern):
    """A glob whose "*" stands for one dotted segment ("hitboxes.*.damage" matches "hitboxes.0.damage",
    not a game's extras under it, "hitboxes.0.x.ultimate.damage")."""
    n, p = name.split("."), pattern.split(".")
    return len(n) == len(p) and all(fnmatch.fnmatchcase(a, b) for a, b in zip(n, p))


def matches(name, patterns):
    """Exact name, "prefix.*" (everything under prefix) or a glob ("hitboxes.*.damage", glob_match)."""
    return name in patterns or any(
        (p.endswith(".*") and name.startswith(p[:-1])) or ("*" in p[:-2] and glob_match(name, p))
        for p in patterns)


def load(path):
    with open(path) as f:
        return {rec["tick"]: rec for rec in map(json.loads, filter(str.strip, f))}


def flatten_into(out, prefix, obj):
    for k, v in obj.items():
        key = f"{prefix}{k}"
        if isinstance(v, dict):
            flatten_into(out, key + ".", v)
        elif isinstance(v, list) and v and all(isinstance(x, dict) for x in v):
            # lists of records (hitboxes, hurtboxes, events): one key per element and field,
            # "hitboxes.0.damage"; the count is compared too, so a missing record shows up
            out[key + ".count"] = len(v)
            for i, x in enumerate(v):
                flatten_into(out, f"{key}.{i}.", x)
        else:
            out[key] = v


RECORD_LISTS = ("hitboxes", "grabboxes", "hurtboxes", "boxes", "hurt")


KEEP_COSMETIC = set()   # --keep-cosmetic-kind: cosmetic ordinals (id >= 1000) of these kinds are compared (Rosalina's Luma, 230)


def flatten(rec, strict=False, ignore_items=()):
    out = {}
    # Link's Remote Bomb in his hand (Brawl item kind 1085, state 2): its place eases from the pull's pose onto the hand in the game and is
    # held to a fixed offset here (divergence brawl.link.bomb-hold), so the place is not compared until it is thrown
    if "items" in rec:
        rec = dict(rec, items=[{k: v for k, v in it.items() if k != "pos"} if it.get("kind") in (1085, 1091) and it.get("state") == 2 else it
                               for it in rec["items"]])
    if "items" in rec and ignore_items:
        rec = dict(rec, items=[it for it in rec["items"] if it.get("kind") not in ignore_items and not (-1 in ignore_items and it.get("id", 0) >= 1000 and it.get("kind") != 157 and it.get("kind") not in KEEP_COSMETIC)])
    flatten_into(out, "", {k: v for k, v in rec.items() if k not in ("tick", "fighters", "rng")})
    for i, fighter in enumerate(rec.get("fighters", [])):
        flatten_into(out, f"p{i}.", fighter)
    if strict:
        # record lists count as zero records when missing or empty
        out.setdefault("events.count", 0)
        out.pop("events", None)
        out.setdefault("items.count", 0)
        out.pop("items", None)
        for i, fighter in enumerate(rec.get("fighters", [])):
            if any(k in fighter for k in RECORD_LISTS):
                for k in RECORD_LISTS:
                    out.pop(f"p{i}.{k}", None)
                    out.setdefault(f"p{i}.{k}.count", 0)
    return out


def field_name(key):
    """The profile name of a flattened key: without its "p<i>." fighter prefix; a top-level key
    ("events.0.type") is its own name."""
    head, _, rest = key.partition(".")
    return rest if rest and head[:1] == "p" and head[1:].isdigit() else key


def as_list(v):
    return v if isinstance(v, list) else [v]


def sibling(rec, key, sib):
    """The value of field SIB beside KEY, or beside the closest ancestor of KEY that has one (--ignore-if: a hitbox's fields look at their item's state)."""
    parent = key.rpartition(".")[0]
    while True:
        v = rec.get(parent + "." + sib if parent else sib)
        if v is not None or not parent:
            return v
        parent = parent.rpartition(".")[0]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("expected", help="emulator trace")
    ap.add_argument("actual", help="engine trace")
    ap.add_argument("--game", choices=sorted(PROFILES), help="profile (default: the trace's \"game\" field)")
    ap.add_argument("--rel", type=float, default=0.01, help="relative tolerance for vectors (default 1%%)")
    ap.add_argument("--abs", type=float, help="absolute tolerance floor (default: per game)")
    ap.add_argument("--drift", type=float, default=0.01, help="position allowance per unit travelled")
    ap.add_argument("--exact-all", action="store_true", help="bit-exact comparison of every shared field")
    ap.add_argument("--strict", action="store_true",
                    help="profiled fields missing from the actual trace, and missing record lists, are differences")
    ap.add_argument("--ignore", action="append", default=[], metavar="PATTERN",
                    help="leave fields matching this profile pattern out (repeatable)")
    ap.add_argument("--ignore-ticks", action="append", default=[], metavar="PATTERN:FROM-TO",
                    help="leave fields matching this profile pattern out on those ticks only (repeatable)")
    ap.add_argument("--ignore-player-ticks", action="append", default=[], metavar="PORT:FROM-TO",
                    help="leave everything of one fighter's record out on those ticks only (Zelda's and Sheik's transformation: the game's record is gone for the blank) (repeatable)")
    ap.add_argument("--ignore-if", action="append", default=[], metavar="PATTERN:SIBLING=VALUE",
                    help="leave fields matching this profile pattern out while their record's SIBLING field (e.g. state of the same item) equals VALUE (repeatable)")
    ap.add_argument("--keep-item-kind", type=int, action="append", default=[], metavar="KIND",
                    help="compare the items of this kind although the game's trace numbers them as cosmetic props (id >= 1000, dropped by the profile): their ids are renumbered below 1000 in the expected trace (Byleth's axe, wave 37d)")
    ap.add_argument("--keep-cosmetic-kind", type=int, action="append", default=[], metavar="KIND",
                    help="compare the items of this kind although their ids are cosmetic ordinals (id >= 1000), ids as they are (Rosalina's Luma, 230)")
    ap.add_argument("--drop-item-kind", type=int, action="append", default=[], metavar="KIND",
                    help="leave the items of this kind out of both traces and renumber the other items' ids (a trace recorded before the probe named that kind: Inkling's entrance squid, 391)")
    ap.add_argument("--drop-item-state", action="append", default=[], metavar="KIND:STATE",
                    help="leave the records of the items of this kind that are in this state out of both traces, ids kept (an item the sim models only from its throw: Pac-Man's key is held, state 65, for 20 ticks before)")
    ap.add_argument("--from-tick", type=int, default=0)
    ap.add_argument("--to-tick", type=int, default=1 << 60, help="compare through this tick only")
    ap.add_argument("--max", type=int, default=20, help="stop after this many differing ticks")
    args = ap.parse_args()

    exp, act = load(args.expected), load(args.actual)
    KEEP_COSMETIC.update(args.keep_cosmetic_kind)
    for kind in args.keep_item_kind:
        for rec in exp.values():
            for it in rec.get("items") or []:
                if it.get("kind") == kind and it.get("id", 0) >= 1000:
                    it["id"] -= 1000
            for ev in rec.get("events") or []:
                if isinstance(ev.get("attacker_item"), int) and ev["attacker_item"] >= 1000:
                    ev["attacker_item"] -= 1000
    # a hit by a weapon the probe lists as cosmetic (id >= 1000: its records are dropped with the props) names it by an ordinal of its own range in either trace (the probe's 1000 + n,
    # the sim's 1000000 + n), so the events compare it as "a cosmetic weapon"; the probe reads no hit stop for such a weapon (hitlag_attacker is a stray word: Mega Man's Hard Knuckle,
    # sp_rockman_r6_dair 411), so that field is left out of those events
    for tr in (exp, act):
        for rec in tr.values():
            for ev in rec.get("events") or []:
                if isinstance(ev.get("attacker_item"), int) and ev["attacker_item"] >= 1000:
                    ev["attacker_item"] = 1000
                    ev.pop("hitlag_attacker", None)
    for kind in args.drop_item_kind:
        for tr in (exp, act):
            gone = sorted({i["id"] for rec in tr.values() for i in rec.get("items") or [] if i.get("kind") == kind and "id" in i})
            if not gone:
                continue
            for rec in tr.values():
                if rec.get("items"):
                    rec["items"] = [dict(i, id=i["id"] - sum(1 for g in gone if g < i["id"])) if "id" in i else i for i in rec["items"] if i.get("kind") != kind]
                for ev in rec.get("events") or []:
                    if isinstance(ev.get("attacker_item"), int) and ev["attacker_item"] >= 0:
                        ev["attacker_item"] -= sum(1 for g in gone if g < ev["attacker_item"])
    for spec in args.drop_item_state:
        kind, _, state = spec.partition(":")
        for tr in (exp, act):
            for rec in tr.values():
                if rec.get("items"):
                    rec["items"] = [i for i in rec["items"] if not (i.get("kind") == int(kind) and i.get("state") == int(state))]
    game = args.game or next(iter(exp.values())).get("game", "ssb64")
    prof = PROFILES[game]
    abs_tol = prof["abs"] if args.abs is None else args.abs
    ticks = [t for t in sorted(set(exp) & set(act)) if args.from_tick <= t <= args.to_tick]
    if not ticks:
        print("no overlapping ticks")
        return 1

    travelled = {}   # fighter index -> path length of the expected position so far
    last_pos = {}
    bad = 0
    worst = {}       # field -> worst relative error seen among passing values
    ig = set(args.ignore)
    cig = []   # (pattern, sibling field, value)
    for spec in args.ignore_if:
        pat, _, cond = spec.rpartition(":")
        sib, _, val = cond.partition("=")
        cig.append((pat, sib, val))
    tig = []   # (pattern, first tick, last tick)
    for spec in args.ignore_ticks:
        pat, _, rng = spec.rpartition(":")
        lo, _, hi = rng.partition("-")
        tig.append((pat, int(lo), int(hi or lo)))
    pig = []   # (key prefix, first tick, last tick)
    for spec in args.ignore_player_ticks:
        port, _, rng = spec.partition(":")
        lo, _, hi = rng.partition("-")
        pig.append((f"p{port}.", int(lo), int(hi or lo)))
    ign = prof.get("ignore_items", ())
    ftols = list(prof.get("field_tol", {}).items())
    fabs = list(prof.get("field_abs", {}).items())
    # Per flattened key, resolved once (the same few hundred keys recur on every tick): its profile name, whether
    # --ignore drops it, whether the strict check wants it present, and how it is compared.
    keyinfo = {}

    def info(k):
        r = keyinfo.get(k)
        if r is None:
            name = field_name(k)
            player = k.split(".", 1)[0] if "." in k else None
            ftol = next((v for p, v in ftols if matches(name, {p})), None)
            if ftol is not None:
                kind = "ftol"
            elif matches(name, prof["exact"]):
                kind = "exact"
            elif matches(name, prof["position"]):
                kind = "pos"
            elif matches(name, prof["vector"]):
                kind = "vec"
            else:
                kind = None
            fa = next((v for p, v in fabs if matches(name, {p})), abs_tol)
            r = keyinfo[k] = (name, player, bool(ig and matches(name, ig)),
                              any(matches(name, prof[c]) for c in ("exact", "vector", "position")),
                              kind, ftol, max(abs_tol, fa))
        return r

    for t in ticks:
        e, a = flatten(exp[t], args.strict, ign), flatten(act[t], args.strict, ign)
        for pre, lo, hi in pig:
            if lo <= t <= hi:
                e = {k: v for k, v in e.items() if not k.startswith(pre)}
                a = {k: v for k, v in a.items() if not k.startswith(pre)}
        diffs = []
        if args.strict:
            for k in sorted(e.keys() - a.keys()):
                name, _, ignored, profiled, *_ = info(k)
                if tig and any(lo <= t <= hi and matches(name, {pat}) for pat, lo, hi in tig):
                    ignored = True   # (--ignore-ticks covers a record the engine lacks as well)
                if profiled and not ignored:
                    diffs.append((k, e[k], "(missing)"))
        for k in sorted(e.keys() & a.keys()):
            name, player, ignored, _, kind, ftol, tol_floor = info(k)
            if ignored or (tig and any(lo <= t <= hi and matches(name, {pat}) for pat, lo, hi in tig)):
                continue
            if cig and any(matches(name, {pat}) and str(sibling(e, k, sib)) == val for pat, sib, val in cig):
                continue
            ev, av = e[k], a[k]
            if args.exact_all:
                if ev != av:
                    diffs.append((k, ev, av))
                continue
            if kind == "ftol":
                # an absolute tolerance, whatever the value's size
                if any(abs(x - y) > ftol for x, y in zip(as_list(ev), as_list(av))) or len(as_list(ev)) != len(as_list(av)):
                    diffs.append((k, ev, av))
            elif kind == "exact":
                # (a damage event of 2^52 + the damage is the probe reading the stack slot of an int-to-float conversion a status's checkDamage left
                # there: Sheik's Needle Storm hit while charging; the real damage is in the hit event's)
                if ev != av and not (matches(name, {"events.*.damage"}) and isinstance(ev, (int, float)) and ev > 1e15):
                    diffs.append((k, ev, av))
            elif kind is not None:
                allow_extra = 0.0
                if kind == "pos":
                    if player in last_pos:
                        travelled[player] = travelled.get(player, 0.0) + math.dist(last_pos[player], as_list(ev))
                    last_pos[player] = as_list(ev)
                    allow_extra = args.drift * travelled.get(player, 0.0)
                for x, y in zip(as_list(ev), as_list(av)):
                    tol = max(tol_floor + allow_extra, args.rel * abs(x))
                    err = abs(x - y)
                    if err > tol:
                        diffs.append((k, ev, av))
                        break
                    if tol:
                        worst[name] = max(worst.get(name, 0.0), err / tol)
        if diffs:
            bad += 1
            print(f"tick {t}:")
            for k, ev, av in diffs:
                print(f"  {k}: expected {ev!r}  got {av!r}")
            if bad >= args.max:
                break

    only_e, only_a = len(set(exp) - set(act)), len(set(act) - set(exp))
    print(f"{len(ticks)} ticks compared, {bad} differing"
          + (f", {only_e} only in expected" if only_e else "")
          + (f", {only_a} only in actual" if only_a else ""))
    if worst and not args.exact_all:
        print("worst error as fraction of tolerance: "
              + ", ".join(f"{k} {v:.2f}" for k, v in sorted(worst.items())))
    print("PASS" if bad == 0 else "FAIL")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
