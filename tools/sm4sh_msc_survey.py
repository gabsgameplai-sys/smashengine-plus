#!/usr/bin/env python3
"""Survey Smash 4's MSC bytecode across the cast: how general an MSC interpreter has to be.

    tools/sm4sh_msc_survey.py DIR [--bound engine/games/sm4sh/sm4sh_msc_sys.c] [--fighter fox]

DIR holds .mscsb files extracted (inside or outside the repo; sm4shtool IMG extract PATH OUT for every path
`sm4shtool IMG ls .mscsb` lists; name them after the archive path with '/' -> '__'). Reports:
  - files, scripts, globals; which scripts form the common status library (the same bytecode at the
    same index in every fighter file, compared with branch targets and script references relative)
  - the opcodes used (with the push flag), over everything
  - the native calls: `sys N` and its selector (the first argument when it is a pushed constant),
    split into the common library, the fighters' own scripts (specials, their own statuses) and the
    weapons' files
  - with --bound: which of those the engine binds (every `SYS(0xNN, 0xSEL)` in the bindings file) and,
    per fighter, the native call sites in its own scripts and weapons that are still unbound
  - with --fighter: that fighter's own scripts' calls in detail
A research aid (claim sm4sh.msc.survey); nothing in the engine reads its output.
"""
import argparse
import collections
import hashlib
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sm4sh_msc as M  # noqa: E402


def scripts(path):
    d, offs, strings, code_end = M.load(path)
    ends = sorted(set(offs) | {code_end - 0x30})
    idx = {o: i for i, o in enumerate(offs)}
    out = []
    for i, s in enumerate(offs):
        e = next(o for o in ends if o > s)
        out.append((i, s, list(M.decode(d, s, 0x30 + e))))
    return d, offs, idx, out, strings


def norm_hash(ins, start, idx):
    h = hashlib.sha1()
    for pc, op, push, name, args in ins:
        a = list(args)
        if name in M.BRANCH:
            a = [args[0] - start]
        elif name == "pushInt" and args[0] in idx and args[0] > 16:
            a = ["s%d" % idx[args[0]]]
        h.update(("%s%d%s;" % (name, push, a)).encode())
    return h.hexdigest()


def sys_sites(ins):
    """(sys id, selector or None, argc) for each sys instruction: the selector is the first argument
    when it was pushed as a constant (walking back over the plain pushes that make up the arguments)."""
    out = []
    for k, (pc, op, push, name, args) in enumerate(ins):
        if name != "sys":
            continue
        n, sid = args
        sel, depth, j = None, n, k - 1
        while j >= 0 and depth > 0:
            nm = ins[j][3]
            if nm not in ("pushInt", "pushShort", "pushVar"):
                break
            depth -= 1
            if depth == 0 and nm in ("pushInt", "pushShort"):
                sel = ins[j][4][0]
            j -= 1
        out.append((sid, sel, n))
    return out


def load_bound(path):
    txt = open(path).read()
    return {(int(a, 16), int(b, 16)) for a, b in re.findall(r"SYS\(0x([0-9A-Fa-f]+),\s*0x([0-9A-Fa-f]+)\)", txt)}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("dir")
    ap.add_argument("--bound", help="the engine's bindings file (SYS(0xNN, 0xSEL) entries)")
    ap.add_argument("--fighter", help="detail one fighter's own scripts")
    args = ap.parse_args()
    files = sorted(f for f in os.listdir(args.dir) if f.endswith(".mscsb"))
    fighters, weapons = {}, {}
    for f in files:
        parts = f.split("__")   # fighter__NAME__script__msc[__WEAPON]__FILE.mscsb
        if len(parts) >= 5 and parts[0] == "fighter" and parts[3] == "msc":
            (fighters if len(parts) == 5 else weapons)[f] = parts[1]
    parsed = {f: scripts(os.path.join(args.dir, f)) for f in files}
    ops = collections.Counter()
    for f, (d, offs, idx, scr, strings) in parsed.items():
        for i, s, ins in scr:
            for pc, op, push, name, a in ins:
                ops[(name, push)] += 1
    # the common library: index k has the same normalized bytecode in every fighter file
    fnames = sorted(fighters)
    hashes = {f: [norm_hash(ins, s, parsed[f][2]) for i, s, ins in parsed[f][3]] for f in fnames}
    ncommon = 0
    while all(ncommon < len(hashes[f]) for f in fnames) and len({hashes[f][ncommon] for f in fnames}) == 1:
        ncommon += 1
    # also the common scripts found at other indices (same hash as some common index)
    common_set = set(hashes[fnames[0]][:ncommon])
    print("files: %d (%d fighter files, %d weapon files, %d others)" % (len(files), len(fighters), len(weapons),
                                                                       len(files) - len(fighters) - len(weapons)))
    tot = sum(len(p[3]) for p in parsed.values())
    print("scripts: %d in all; the common status library is scripts 0..%d, identical in every fighter file" %
          (tot, ncommon - 1))
    own_counts = {fighters[f]: sum(1 for h in hashes[f] if h not in common_set) for f in fnames}
    print("fighters' own scripts (not common): %d in all, %d..%d per fighter (median %d)" % (
        sum(own_counts.values()), min(own_counts.values()), max(own_counts.values()),
        sorted(own_counts.values())[len(own_counts) // 2]))
    gmax = collections.Counter()
    for f, (d, offs, idx, scr, strings) in parsed.items():
        g = -1
        for i, s, ins in scr:
            for pc, op, push, name, a in ins:
                if name in ("pushVar", "setVar", "floatVarSet") or name.endswith("=") or name in ("i++", "i--", "f++", "f--"):
                    if a[0] == 1:
                        g = max(g, a[1])
        gmax[f] = g + 1
    print("globals per file: max %d (fighters %d..%d, weapons %d..%d)" % (
        max(gmax.values()), min(gmax[f] for f in fighters), max(gmax[f] for f in fighters),
        min(gmax[f] for f in weapons) if weapons else 0, max(gmax[f] for f in weapons) if weapons else 0))
    print("\nopcodes used (name push count):")
    print("  " + ", ".join("%s%s %d" % (n, "." if p else "", c) for (n, p), c in sorted(ops.items())))
    unused = sorted(set(v[0] for v in M.OPS.values()) - {n for n, p in ops})
    print("  never used: " + ", ".join(unused))
    # native calls
    cat = {"common": collections.Counter(), "fighter": collections.Counter(), "weapon": collections.Counter()}
    per_fighter = collections.defaultdict(collections.Counter)
    common_done = False
    for f, (d, offs, idx, scr, strings) in parsed.items():
        is_f = f in fighters
        who = fighters.get(f) or weapons.get(f)
        for i, s, ins in scr:
            h = hashes[f][i] if is_f else None
            if is_f and h in common_set:
                if common_done:
                    continue
                c = "common"
            else:
                c = "fighter" if is_f else "weapon"
            for sid, sel, n in sys_sites(ins):
                cat[c][(sid, sel)] += 1
                if c != "common" and who:
                    per_fighter[who][(sid, sel)] += 1
        if is_f:
            common_done = True
    allpairs = set()
    for c in cat:
        allpairs |= set(cat[c])
    print("\nnative calls (sys id, selector): %d distinct pairs, %d distinct sys ids" %
          (len(allpairs), len({p[0] for p in allpairs})))
    for c in ("common", "fighter", "weapon"):
        print("  %-8s %5d sites, %4d distinct pairs, %3d sys ids" % (c, sum(cat[c].values()), len(cat[c]),
                                                                    len({p[0] for p in cat[c]})))
    if args.bound:
        bound = load_bound(args.bound)
        print("\nbound in %s: %d pairs" % (args.bound, len(bound)))
        for c in ("common", "fighter", "weapon"):
            sites = sum(cat[c].values())
            b = sum(v for k, v in cat[c].items() if k in bound)
            print("  %-8s %5.1f%% of sites bound (%d of %d), %d of %d pairs" % (
                c, 100.0 * b / max(1, sites), b, sites, len(set(cat[c]) & bound), len(cat[c])))
        print("\nper fighter (own scripts + weapons): unbound call sites / all, unbound pairs")
        rows = []
        for who, cnt in per_fighter.items():
            ub = sum(v for k, v in cnt.items() if k not in bound)
            rows.append((ub, who, sum(cnt.values()), len([k for k in cnt if k not in bound])))
        for ub, who, allc, up in sorted(rows):
            print("  %-14s %4d / %4d  %3d pairs" % (who, ub, allc, up))
    if args.fighter:
        print("\n%s's own scripts and weapons:" % args.fighter)
        for k, v in sorted(per_fighter[args.fighter].items(), key=lambda kv: (kv[0][0], kv[0][1] if kv[0][1] is not None else -1)):
            print("  sys %02x sel %-8s x%d" % (k[0], "var" if k[1] is None else hex(k[1]), v))


if __name__ == "__main__":
    main()
