#!/usr/bin/env python3
"""Audit of Smash 4's common status library against the engine's hand-ported statuses (research/sm4sh/common_audit.md).

    tools/sm4sh_common_audit.py DIR [--img WUA --sm4shtool BIN] [--json OUT] [--md OUT]

DIR holds the user's own extracted .mscsb files (named after the archive path with '/' -> '__', as
tools/sm4sh_msc_survey.py wants). Offline: nothing here runs the game. What it works out:
  - the common library (scripts 0..2238, the same in every fighter file) and the status table each fighter's entry script
    registers (sys 3), so for every status id below the specials (0x152): which scripts its lines run in the common
    case, which fighters replace a line with a script of their own, and how many common scripts a status reaches;
  - which statuses the engine has a hand port for (an id the sim names: kNames in sm4sh_game.c) and which common scripts
    the C sources cite (`ref: msc script_N`), so the statuses nobody ported and the scripts nobody read stand out;
  - with --img/--sm4shtool: the fighter_param fields the C ports read and how far each fighter strays from the two
    fighters (Mario, Fox) the ports were fitted on.
A research aid (claim sm4sh.common.audit); nothing in the engine reads its output.
"""
import argparse
import collections
import json
import os
import re
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sm4sh_msc as M  # noqa: E402
import sm4sh_msc_dec as Dc  # noqa: E402
import sm4sh_msc_survey as S  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "engine", "games", "sm4sh")
NCOMMON = 2239
SPECIAL_FIRST = 0x152


def parse_enum_names():
    """id -> enum name for S4ST_*, and the names the sim reports (kNames)."""
    txt = open(os.path.join(SRC, "sm4sh_game.h")).read()
    ids = {}
    for m in re.finditer(r"\b(S4ST_[A-Z0-9_]+)\s*=\s*(0x[0-9A-Fa-f]+|\d+)", txt):
        ids[m.group(1)] = int(m.group(2), 0)
    game = open(os.path.join(SRC, "sm4sh_game.c")).read()
    names = {}
    for m in re.finditer(r'\{\s*(S4ST_[A-Z0-9_]+|0x[0-9A-Fa-f]+)\s*,\s*"(\w+)"\s*\}', game):
        k = m.group(1)
        v = ids.get(k) if k.startswith("S4ST_") else int(k, 0)
        if v is not None:
            names[v] = m.group(2)
    return ids, names


def c_script_refs():
    """Common scripts the C sources cite: script_N, with the numbers listed after it (`script_752 / 753`)."""
    refs = collections.defaultdict(set)
    pat = re.compile(r"scripts?[_ ](\d+(?:\s*(?:/|,|and|with|\+|\.\.|-)\s*\d+)*)")
    for fn in sorted(os.listdir(SRC)):
        if not fn.endswith((".c", ".h")):
            continue
        for ln, line in enumerate(open(os.path.join(SRC, fn), errors="replace"), 1):
            for m in pat.finditer(line):
                nums = [int(n) for n in re.findall(r"\d+", m.group(1))]
                sep = re.findall(r"\.\.|-", m.group(1))
                if sep and len(nums) == 2 and 0 < nums[1] - nums[0] < 60:
                    nums = list(range(nums[0], nums[1] + 1))
                for n in nums:
                    if n < NCOMMON:
                        refs[n].add("%s:%d" % (fn, ln))
    return refs


def c_status_uses():
    """Statuses (by S4ST_ name) mentioned in each ported file, and the ranges the files test numerically."""
    ids, _ = parse_enum_names()
    use = collections.defaultdict(set)
    for fn in sorted(os.listdir(SRC)):
        if not fn.startswith("sm4sh_") or not fn.endswith(".c"):
            continue
        txt = open(os.path.join(SRC, fn), errors="replace").read()
        for name, v in ids.items():
            if re.search(r"\b%s\b" % name, txt):
                use[v].add(fn)
    return use


def load_fighters(dirpath):
    files = sorted(f for f in os.listdir(dirpath) if f.endswith(".mscsb"))
    fighters = {}
    for f in files:
        p = f.split("__")
        if len(p) == 5 and p[0] == "fighter" and p[3] == "msc":
            fighters[p[1]] = f
    return fighters


def tables(dirpath, fighters):
    """fighter -> {(status, line): script}; and per fighter the parsed file for closures."""
    out, parsed = {}, {}
    for n, f in fighters.items():
        path = os.path.join(dirpath, f)
        d, offs, strings, ce = M.load(path)
        out[n] = {(s, l): sc for l, s, sc in Dc.status_tables(d, offs, ce)}
        parsed[n] = S.scripts(path)
    return out, parsed


def common_closure(parsed, roots):
    """The common scripts reached from roots (a script's pushed script offsets), not entering a fighter's own scripts."""
    d, offs, idx, scr, strings = parsed
    by_i = {i: ins for i, s, ins in scr}
    seen, todo = set(), [r for r in roots if r < NCOMMON]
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
                j = idx[a[0]]
                if j < NCOMMON:
                    todo.append(j)
    return seen, by_i


def own_native_sites(by_i, scripts):
    c = collections.Counter()
    for i in scripts:
        for sid, sel, k in S.sys_sites(by_i[i]):
            c[(sid, sel)] += 1
    return c


def run_tool(tool, img, *args):
    r = subprocess.run([tool, img] + list(args), capture_output=True, text=True)
    return r.stdout


def parse_params(txt):
    vals = {}
    for ln in txt.splitlines():
        m = re.match(r"\s+(\d+)\s+(s32|f32)\s+(\S+)\s*(.*)", ln)
        if m:
            vals[int(m.group(1))] = (float(m.group(3)), m.group(4).strip())
    return vals


def used_param_indices():
    """The fighter_param fields the ports read: the SM4SH_FP_* enum (sm4sh_fighters.h) plus the locals of the status files."""
    out = {}
    txt = open(os.path.join(SRC, "sm4sh_fighters.h")).read()
    for m in re.finditer(r"\b(SM4SH_FP_[A-Z0-9_]+)\s*=\s*(\d+)", txt):
        out[int(m.group(2))] = m.group(1)
    for fn in sorted(os.listdir(SRC)):
        if fn.endswith(".c"):
            for m in re.finditer(r"\b(FP_[A-Z0-9_]+)\s*=\s*(\d+)", open(os.path.join(SRC, fn), errors="replace").read()):
                out.setdefault(int(m.group(2)), m.group(1))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dir")
    ap.add_argument("--img")
    ap.add_argument("--sm4shtool")
    ap.add_argument("--json")
    a = ap.parse_args()
    fighters = load_fighters(a.dir)
    ids, names = parse_enum_names()
    refs = c_script_refs()
    uses = c_status_uses()
    tab, parsed = tables(a.dir, fighters)

    # the common table: per (status, line) the script most fighters register
    cnt = collections.defaultdict(collections.Counter)
    for n, t in tab.items():
        for k, sc in t.items():
            cnt[k][sc] += 1
    statuses = sorted({s for (s, l) in cnt if s < SPECIAL_FIRST})
    ref_f = "mario" if "mario" in tab else sorted(tab)[0]
    res = {"ncommon": NCOMMON, "fighters": sorted(tab), "statuses": {}, "cited": {str(k): sorted(v) for k, v in refs.items()}}
    for s in statuses:
        lines = {}
        for (st, l), c in sorted(cnt.items()):
            if st != s:
                continue
            sc, nn = c.most_common(1)[0]
            lines[l] = {"script": sc, "common": sc < NCOMMON, "fighters": nn}
        over = {}
        for n, t in tab.items():
            for (st, l), sc in t.items():
                if st == s and sc >= NCOMMON:
                    over.setdefault(n, []).append(l)
        missing = [n for n, t in tab.items() if not any(st == s for (st, l) in t)]
        roots = [v["script"] for v in lines.values() if v["common"]]
        seen, by_i = common_closure(parsed[ref_f], roots)
        nat = own_native_sites(by_i, seen)
        res["statuses"][str(s)] = {
            "name": names.get(s), "enum": next((k for k, v in ids.items() if v == s), None),
            "ported": s in names, "files": sorted(uses.get(s, [])), "lines": lines, "overridden_by": over,
            "unregistered_by": missing, "reach": len(seen),
            "reach_cited": len([i for i in seen if i in refs]), "reach_scripts": sorted(seen),
            "natives": {"0x%x:0x%x" % (k[0], k[1] if isinstance(k[1], int) else -1) if isinstance(k[1], int) else "0x%x:%s" % (k[0], k[1]): n
                        for k, n in sorted(nat.items(), key=lambda kv: str(kv[0]))},
        }
    allseen = set()
    for st in res["statuses"].values():
        allseen |= set(st["reach_scripts"])
    try:
        import tomllib
        tn = tomllib.load(open(os.path.join(ROOT, "research", "sm4sh", "natives.toml"), "rb"))["native"]
        state = {}
        for n in tn:
            sel = n["selector"]
            state["0x%x:%s" % (n["sys"], "0x%x" % sel if isinstance(sel, int) else sel)] = n["status"]
        res["native_state"] = state
    except Exception as ex:   # (no natives.toml: no state column)
        res["native_state"] = {}
        print("natives.toml:", ex, file=sys.stderr)
    res["reach_total"] = len(allseen)
    res["reach_cited_total"] = len([i for i in allseen if i in refs])
    res["cited_total"] = len(refs)
    if a.img and a.sm4shtool:
        used = used_param_indices()
        per = {}
        for n in sorted(fighters):
            per[n] = {i: v for i, v in parse_params(run_tool(a.sm4shtool, a.img, "params", n)).items() if i in used}
        res["params"] = {"used": {str(k): v for k, v in used.items()},
                         "per_fighter": {n: {str(i): v for i, v in p.items()} for n, p in per.items()}}
    if a.json:
        json.dump(res, open(a.json, "w"), indent=1)
    print("fighters %d, statuses below 0x152 registered: %d, ported (named in the sim): %d" % (
        len(tab), len(statuses), sum(1 for s in statuses if s in names)))
    print("common scripts reached from those statuses: %d of %d; cited by the C sources: %d (of those reached: %d)" % (
        res["reach_total"], NCOMMON, res["cited_total"], res["reach_cited_total"]))


if __name__ == "__main__":
    main()
