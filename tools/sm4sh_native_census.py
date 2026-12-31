#!/usr/bin/env python3
"""Census of the natives Smash 4's MSC bytecode calls, per fighter, and the order to bind them in.

    tools/sm4sh_native_census.py DIR [--bound engine/games/sm4sh/sm4sh_msc_sys.c engine/games/sm4sh/sm4sh_msc_sys_s47.c] [--json OUT]
                                 [--order] [--fighter NAME]

DIR holds the extracted .mscsb files (named after the archive path with '/' -> '__', as
tools/sm4sh_msc_survey.py wants; the user's own already-extracted files, inside or outside the repo).

A native is (sys id, selector): the selector is the first argument when it is a pushed constant, else
"var". For each fighter the census takes the closure of the fighter's own scripts (the ones that are not
the common status library) through every script they push the offset of, plus every script of the
fighter's weapon files, and collects the natives called in it. The common library's natives that only
the common statuses call are not part of a fighter's need: the engine runs those statuses as C.

Native state in the engine comes from the bindings file (--bound): `verified` for the cases in
sys_fighter / sys_weapon / sys_runtime (they pass the Cemu systrace on Fox), `approx` for the cases in
sm4sh_msc_sys_approx (guessed from call sites), everything else `unbound`.

--order prints the greedy order of fighters by the number of new natives each adds (starting from the
verified + approx set), the per-native fighter counts and the wave grouping data. A research aid
(claim sm4sh.natives.census); nothing in the engine reads its output.
"""
import argparse
import collections
import json
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sm4sh_msc as M  # noqa: E402
import sm4sh_msc_survey as S  # noqa: E402

SPECIAL_FIRST = 0x152   # the first status of a fighter's own chain (SpecialN)
RUNTIME_IDS = {0, 1, 2, 3, 5, 7}   # bound by id in sys_runtime


def key_str(k):
    return "%02x:%s" % (k[0], "var" if k[1] is None else "%x" % k[1])


def parse_bound(path):
    """The bindings of one file or of a list of files (sm4sh_msc_sys.c and sm4sh_msc_sys_s47.c, the natives checked against the
    systrace by task S4-7: function sm4sh_msc_sys_s47, verified)."""
    if isinstance(path, (list, tuple)):
        out = {"verified": set(), "approx": set()}
        for p in path:
            for k, v in parse_bound(p).items():
                out[k] |= v
        return out
    txt = open(path).read()
    # split into functions at column-0 definitions
    parts = re.split(r"\n(?=(?:static )?[A-Za-z_][\w \*]*\b\w+\([^;\n]*\)\n\{)", txt)
    out = {"verified": set(), "approx": set()}
    for p in parts:
        m = re.match(r"(?:static )?[A-Za-z_][\w \*]*?\b(\w+)\(", p)
        fn = m.group(1) if m else ""
        cls = {"sys_fighter": "verified", "sys_weapon": "verified", "sm4sh_msc_sys_s47": "verified", "s47_bind": "verified",
                                                                                  "sm4sh_msc_sys_approx": "approx"}.get(fn)
        if not cls:
            continue
        for a, b in re.findall(r"SYS\((0x[0-9A-Fa-f]+),\s*(0x[0-9A-Fa-f]+|\d+)\)", p):
            out[cls].add((int(a, 16), int(b, 0)))
    return out


def closure(parsed_file, roots):
    """Scripts reachable from roots through a pushed script offset (a call, a stored substatus, a callback slot);
    a reference consumed by a status-table registration (sys 3 with 4 arguments) is not a use."""
    d, offs, idx, scr, strings = parsed_file
    by_i = {i: ins for i, s, ins in scr}
    seen, todo = set(), list(roots)
    while todo:
        i = todo.pop()
        if i in seen or i not in by_i:
            continue
        seen.add(i)
        ins = by_i[i]
        for k, (pc, op, push, name, a) in enumerate(ins):
            if name in ("pushInt", "pushShort") and a[0] in idx and a[0] > 16:
                nxt = ins[k + 1] if k + 1 < len(ins) else None
                if nxt and nxt[3] == "sys" and tuple(nxt[4]) == (4, 3):
                    continue
                todo.append(idx[a[0]])
    return seen, by_i


def native_counts(by_i, scripts):
    c = collections.Counter()
    for i in scripts:
        for sid, sel, k in S.sys_sites(by_i[i]):
            c[(sid, sel)] += 1
    return c


def census(dirpath):
    files = sorted(f for f in os.listdir(dirpath) if f.endswith(".mscsb"))
    fighters, weapons = {}, collections.defaultdict(list)
    for f in files:
        p = f.split("__")
        if len(p) >= 5 and p[0] == "fighter" and p[3] == "msc":
            if len(p) == 5:
                fighters[p[1]] = f
            else:
                weapons[p[1]].append(f)
    parsed = {f: S.scripts(os.path.join(dirpath, f)) for f in files}
    fnames = sorted(fighters)
    hashes = {n: [S.norm_hash(ins, s, parsed[fighters[n]][2]) for i, s, ins in parsed[fighters[n]][3]] for n in fnames}
    ncommon = 0
    while len({hashes[n][ncommon] for n in fnames}) == 1:
        ncommon += 1
    import sm4sh_msc_dec as Dc
    res = {}
    for n in fnames:
        pf = parsed[fighters[n]]
        d, offs, strings, ce = M.load(os.path.join(dirpath, fighters[n]))
        entry = {i for i, o in enumerate(offs) if o == struct.unpack_from("<I", d, 0x14)[0]}
        table = Dc.status_tables(d, offs, ce)
        sp_roots = sorted({sc for l, s, sc in table if s >= SPECIAL_FIRST and sc >= ncommon})
        own = [i for i in range(ncommon, len(offs)) if i not in entry]
        sp_seen, by_i = closure(pf, sp_roots)
        all_seen, _ = closure(pf, own)
        other = all_seen - sp_seen
        wn, wfiles, wscripts = collections.Counter(), {}, 0
        for wf in weapons.get(n, []):
            c = collections.Counter()
            for i, s, ins in parsed[wf][3]:
                wscripts += 1
                for sid, sel, k in S.sys_sites(ins):
                    c[(sid, sel)] += 1
            wfiles[wf.split("__")[4]] = c
            wn.update(c)
        res[n] = {"own_all": native_counts(by_i, range(ncommon, len(offs))), "special": native_counts(by_i, sp_seen), "other": native_counts(by_i, other), "weapons": wn, "wfiles": wfiles,
                  "nown": len(own), "nspecial": len(sp_seen), "nother": len(other), "nweapon": wscripts, "nweapons": len(wfiles),
                  "status_over": sorted({s for l, s, sc in table if sc >= ncommon and s < SPECIAL_FIRST}),
                  "status_special": sorted({s for l, s, sc in table if sc >= ncommon and s >= SPECIAL_FIRST})}
    pf = parsed[fighters[fnames[0]]]
    common = native_counts({i: ins for i, s, ins in pf[3]}, range(ncommon))
    return res, ncommon, common


def classify(k, bound):
    if k[0] in RUNTIME_IDS:
        return "verified"
    if k in bound["verified"]:
        return "verified"
    if k in bound["approx"]:
        return "approx"
    return "unbound"


EXCLUDED = {"miienemyf": "Mii enemy (Smash Run)", "miienemys": "Mii enemy (Smash Run)", "miienemyg": "Mii enemy (Smash Run)",
            "koopag": "Giga Bowser (Final Smash form)", "littlemacg": "Giga Little Mac (Final Smash form)",
            "lucariom": "Mega Lucario (Final Smash form)", "warioman": "Wario-Man (Final Smash form)",
            "miifighter": "Mii (later)", "miigunner": "Mii (later)", "miiswordsman": "Mii (later)"}


def needs(res):
    """Per fighter: the natives its specials chain and weapons call (what Phase 2 binds) and the other own scripts'."""
    sp = {n: set(r["special"]) | set(r["weapons"]) for n, r in res.items()}
    ot = {n: set(r["other"]) - sp[n] for n, r in res.items()}
    return sp, ot


def greedy(need, have, names):
    order, left, have = [], {n: need[n] for n in names}, set(have)
    while left:
        best = min(left, key=lambda n: (len(left[n] - have), n))
        new = left.pop(best) - have
        order.append((best, new))
        have |= new
    return order


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("dir")
    d = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "engine", "games", "sm4sh")
    ap.add_argument("--bound", nargs="+", default=[os.path.join(d, "sm4sh_msc_sys.c"), os.path.join(d, "sm4sh_msc_sys_s47.c")])
    ap.add_argument("--json")
    ap.add_argument("--order", action="store_true")
    ap.add_argument("--fighter")
    args = ap.parse_args()
    res, ncommon, common = census(args.dir)
    bound = parse_bound(args.bound)
    sp, ot = needs(res)
    if args.json:
        json.dump({"ncommon": ncommon, "bound": {k: sorted(v) for k, v in bound.items()},
                   "fighters": {n: {k: ({key_str(a): b for a, b in v.items()} if isinstance(v, collections.Counter) else
                                        ({w: {key_str(a): b for a, b in c.items()} for w, c in v.items()} if k == "wfiles" else v))
                                    for k, v in r.items()} for n, r in res.items()}}, open(args.json, "w"))
    print("fighters %d, common library 0..%d, verified selectors %d, approx %d" % (len(res), ncommon - 1, len(bound["verified"]),
                                                                                  len(bound["approx"])))
    if args.fighter:
        r = res[args.fighter]
        print("specials chain %d scripts, other own %d, weapons %d files / %d scripts" % (r["nspecial"], r["nother"], r["nweapons"],
                                                                                         r["nweapon"]))
        for k in sorted(sp[args.fighter] | ot[args.fighter], key=lambda k: (k[0], -1 if k[1] is None else k[1])):
            print("  %s %-8s special %d other %d weapons %d" % (key_str(k), classify(k, bound), r["special"].get(k, 0),
                                                              r["other"].get(k, 0), r["weapons"].get(k, 0)))
    if args.order:
        have = {k for n in sp for k in sp[n] | ot[n] if classify(k, bound) == "verified"}
        names = [n for n in sp if n not in EXCLUDED]
        for n, new in greedy(sp, have, names):
            print("%-14s +%-3d (of %d)" % (n, len(new), len(sp[n])))


if __name__ == "__main__":
    main()
