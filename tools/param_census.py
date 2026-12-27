#!/usr/bin/env python3
"""param_census.py — merge the parameter recorder's census files (engine/core/sm_param.h) and summarise them.

    SM_PARAM_CENSUS=/tmp/x/raw tools/suite.sh brawl      # each process appends /tmp/x/raw.<pid> at exit
    tools/param_census.py /tmp/x/raw [--csv OUT.csv] [--owner N]

A line is "<id hex> <reads> <last tick> <last value>[<TAB>label]". The id packs game(8) owner(16) table(8) index(32);
owner 0xffff is "common to all fighters". Prints distinct parameters per table, how many are per-fighter vs common, how
many fighters touch each, and the per-fighter distribution (what a lab mode would need to hold per fighter).

Table 2 of Brawl is the move level (sm_param.h "move-level parameters"): index = reserved(2) slot(22) lane(2) reserved(1)
arg(5); the slot is the event's byte offset in its archive / 8. It is summarised per fighter, per event kind and (with
SM_PARAM_CENSUS_VARS=1 in the run) literal vs variable arguments; --owner lists a fighter's with their labels.
"""
import argparse, collections, glob, os, re, sys

GAMES = {1: "brawl", 2: "melee", 0x7F: "engine"}
TABLES = {(1, 0): "IC float", (1, 1): "IC int", (1, 2): "move", (2, 1): "attr", (2, 2): "move"}
MOVE_T = 2
LANES = {0: "", 1: ".hi", 2: ".lo", 3: " (variable)"}
# Brawl event kinds (module << 8 | code) the move recorder reads (engine/games/brawl/brawl_psa.c move_arg_kind)
EVENTS = {0x0600: "Offensive Collision", 0x0615: "Special Offensive Collision", 0x062B: "Thrown Collision",
          0x062C: "Bump Collision", 0x0601: "Change Hitbox Damage", 0x0602: "Change Hitbox Size",
          0x0614: "Add Hitbox Damage", 0x061B: "Move Hitbox", 0x060A: "Catch Collision", 0x060E: "Throw Specifier",
          0x0E01: "Add Momentum", 0x0E08: "Set Momentum", 0x0400: "Change Subaction", 0x0406: "Set Animation Frame",
          0x0407: "Frame Speed Modifier", 0x0414: "Subactions 14", 0x100C: "Article Frame Speed", 0x1E00: "Armor",
          0x1E03: "Add/Subtract Damage", 0x1F0E: "Throw Item"}


def fighter_names():
    """ftKind -> name, from engine/games/brawl/brawl_fighters.h (the first fighter of a kind wins)."""
    h = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "engine", "games", "brawl", "brawl_fighters.h")
    names = {}
    try:
        for m in re.finditer(r'\{\s*"(\w+)",\s*(0x[0-9A-Fa-f]+|\d+),', open(h).read()):
            names.setdefault(int(m.group(2), 0), m.group(1))
    except OSError:
        pass
    return names


def fnv1a(name):
    h = 2166136261
    for c in name.encode():
        h = ((h ^ c) * 16777619) & 0xFFFFFFFF
    return h


def engine_registry():
    """name-hash -> (name, default) from engine/core/sm_params.def (the registry sm_param_f reads)."""
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "engine", "core", "sm_params.def")
    reg = {}
    try:
        for line in open(path):
            m = re.match(r'\s*SM_P\(\w+,\s*"([^"]*)",\s*"[^"]*",\s*"[^"]*",\s*([-0-9.eE+]+)F', line)
            if m and m.group(1) != "none":
                reg[fnv1a(m.group(1))] = (m.group(1), float(m.group(2)))
    except OSError:
        pass
    return reg


def engine_report(dec):
    reg = engine_registry()
    if not reg:
        return
    seen = collections.defaultdict(lambda: [0, set()])
    for d in dec.values():
        if d[0] == 0x7F and d[3] in reg:
            seen[d[3]][0] += d[4]
            seen[d[3]][1].add(d[1])
    print("engine parameters (sm_params.def): %d of %d read" % (len(seen), len(reg)))
    for h, (name, dflt) in sorted(reg.items(), key=lambda kv: kv[1][0]):
        if h in seen:
            n, owners = seen[h]
            print("  read   %-28s %8d reads, owners %s" % (name, n, ",".join("%04x" % o for o in sorted(owners))))
    for h, (name, dflt) in sorted(reg.items(), key=lambda kv: kv[1][0]):
        if h not in seen:
            print("  unread %s" % name)


def move_fields(idx):
    """A table-2 index -> (slot, lane, arg)."""
    return (idx >> 8) & 0x3FFFFF, (idx >> 5) & 3, idx & 31


def load(prefix):
    recs = {}
    labels = {}
    bad = 0
    for path in sorted(glob.glob(prefix + ".*")):
        for line in open(path, errors="replace"):
            if line.startswith("#"):
                continue
            line, _, lab = line.rstrip("\n").partition("\t")
            f = line.split()
            try:
                if len(f) != 4:
                    raise ValueError
                i = int(f[0], 16)
                n, t, v = int(f[1]), int(f[2]), float(f[3])
            except ValueError:
                bad += 1   # (two processes' appends can interleave a line)
                continue
            if lab:
                labels.setdefault(i, lab)
            r = recs.setdefault(i, [0, 0, v])
            r[0] += n
            if t >= r[1]:
                r[1], r[2] = t, v
    return recs, bad, labels


def label_event(lab):
    """The event kind (module << 8 | code) at the end of a move label, or None."""
    m = re.search(r" ([0-9A-F]{4})$", lab or "")
    return int(m.group(1), 16) if m else None


def summarize_moves(dec, labels, names, owner):
    """dec: id -> (game, owner, table, index, reads, value). Prints the move-level table's summary."""
    mv = [(i, d) for i, d in dec.items() if d[0] == 1 and d[2] == MOVE_T]
    if not mv:
        return
    lit = [(i, d) for i, d in mv if move_fields(d[3])[1] != 3]
    var = [(i, d) for i, d in mv if move_fields(d[3])[1] == 3]
    # an event+arg is one "argument position"; a packed word's two lanes are two parameters but one position
    pos = lambda d: (d[1], d[3] >> 8, d[3] & 31)
    lit_pos = {pos(d) for _, d in lit}
    var_pos = {pos(d) for _, d in var}
    events = {(d[1], d[3] >> 8 & 0x3FFFFF | (d[3] >> 30) << 22) for _, d in lit}
    print("move level: %d literal parameters (%d argument positions, %d events), %d variable-resolved positions%s" % (
        len(lit), len(lit_pos), len(events), len(var_pos), "" if var else " (run with SM_PARAM_CENSUS_VARS=1 to count them)"))
    common = [d for _, d in lit if d[1] == 0xFFFF]
    print("  %d of the literal parameters are in the common archive (Fighter.pac: shared by every fighter)" % len(common))
    per = collections.Counter(d[1] for _, d in lit if d[1] != 0xFFFF)
    if per:
        vals = sorted(per.values())
        print("  per fighter (own archive): %d fighters, min %d, median %d, max %d, total %d" % (
            len(vals), vals[0], vals[len(vals) // 2], vals[-1], sum(vals)))
        top = sorted(per.items(), key=lambda kv: -kv[1])
        print("  most:  " + ", ".join("%s %d" % (names.get(o, "kind%d" % o), n) for o, n in top[:5]))
        print("  least: " + ", ".join("%s %d" % (names.get(o, "kind%d" % o), n) for o, n in top[-5:]))
    by_ev = collections.Counter()
    by_ev_pos = collections.Counter()
    for i, d in lit:
        k = label_event(labels.get(i))
        by_ev[k] += 1
    for i, d in var:
        by_ev_pos[label_event(labels.get(i))] += 1
    if by_ev:
        print("  by event kind (literal parameters / variable-resolved positions):")
        for k, n in by_ev.most_common():
            print("    %-30s %6d / %d" % (EVENTS.get(k, "?") if k is not None else "(no label)", n, by_ev_pos.get(k, 0)))
    if owner is not None:
        print("  owner %d (%s):" % (owner, names.get(owner, "?") if owner != 0xFFFF else "common"))
        for i, d in sorted(mv, key=lambda t: (t[1][3] >> 8, t[1][3] & 255)):
            if d[1] != owner:
                continue
            slot, lane, arg = move_fields(d[3])
            print("    slot 0x%06X arg %d%s: %d reads, last %.6g  %s" % (
                slot << 3, arg, LANES[lane], d[4], d[5], labels.get(i, "")))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("prefix")
    ap.add_argument("--csv")
    ap.add_argument("--owner", type=int, help="list one fighter's parameters (ftKind; 65535 = common)")
    a = ap.parse_args()
    recs, bad, labels = load(a.prefix)
    if not recs:
        sys.exit("no census files under %s.*" % a.prefix)
    names = fighter_names()
    dec = {}
    for i, (n, t, v) in recs.items():
        dec[i] = ((i >> 56) & 0xFF, (i >> 40) & 0xFFFF, (i >> 32) & 0xFF, i & 0xFFFFFFFF, n, v)
    print("%d distinct parameters read%s" % (len(dec), " (%d garbled lines skipped)" % bad if bad else ""))
    by_table = collections.defaultdict(list)
    for d in dec.values():
        by_table[(d[0], d[2])].append(d)
    for (g, t), ds in sorted(by_table.items()):
        common = [d for d in ds if d[1] == 0xFFFF]
        own = [d for d in ds if d[1] != 0xFFFF]
        idx_own = {d[3] for d in own}
        print("  %s %s: %d params = %d common + %d per-fighter (%d distinct indices)" % (
            GAMES.get(g, g), TABLES.get((g, t), t), len(ds), len(common), len(own), len(idx_own)))
    engine_report(dec)
    ic = [d for d in dec.values() if d[0] == 1 and d[2] != MOVE_T]
    per = collections.Counter(d[1] for d in ic if d[1] != 0xFFFF)
    if per:
        vals = sorted(per.values())
        print("per-fighter constants read (tables 0-1): %d fighters, min %d, median %d, max %d, total %d" % (
            len(vals), vals[0], vals[len(vals) // 2], vals[-1], sum(vals)))
    summarize_moves(dec, labels, names, a.owner)
    if a.owner is not None:
        for d in sorted(ic, key=lambda d: (d[2], d[3])):
            if d[1] == a.owner:
                print("  table %d index %d: %d reads, last %.6g" % (d[2], d[3], d[4], d[5]))
    if a.csv:
        with open(a.csv, "w") as f:
            f.write("game,owner,table,index,reads,last,label\n")
            for i, d in sorted(dec.items(), key=lambda kv: kv[1]):
                f.write("%d,%d,%d,%d,%d,%.9g,%s\n" % (d[0], d[1], d[2], d[3], d[4], d[5], labels.get(i, "").replace(",", ";")))


main()
