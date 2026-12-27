#!/usr/bin/env python3
"""ultmodelcensus.py: which models Ultimate's moves make or hold, and which of them the draw layer shows (PB-U-MODELS).

    tools/ult/ultmodelcensus.py scan   [--jobs N] [--only REGEX] [--out DIR]    run the scenarios' sims with --census, aggregate
    tools/ult/ultmodelcensus.py report [--out DIR]                              join the scan with the archive's folders and models

`scan` runs ultimatesim over every scripted scenario (tests/ultimate/*.txt with a recorded trace: the specials, normals and throws of every
fighter) with `--census`, which logs each weapon the sim makes (its kind, lua agent name, owner and the draw path the presentation takes) and each
visibility pick a script makes (VisibilityModule::set_int64 and friends), and writes DIR/dyn.json (default /tmp/smashengine/pb_u_models).
`report` reads that, the archive's fighter/<owner>/model/<folder>/c00 folders (ultx; labels: ULT_LABELS_DIR) and each fighter's body meshes
(ultmodeltool --meshes), and writes DIR/census.json, DIR/folders.csv, DIR/vis.csv and a summary:
  - spawned weapons: per kind, drawn or not, and whether a model folder with meshes exists for it;
  - model folders nothing spawns, classified (a fighter's body, a costume piece, a Final Smash, an entrance, an effect model, a UI piece ...);
  - visibility picks: sets / options the fighter lacks, options whose mesh keys the body model lacks, meshes drawn off by default that no set shows.
Needs ULTX, ULT_ARC, ULT_LABELS_DIR (the user's extracted archive; nothing it yields is written into the repo) and a built build/ultimatesim and
build/ultmodeltool (BUILD env: another build dir). Output stays under /tmp.
"""
import argparse
import binascii
import collections
import concurrent.futures
import csv
import glob
import json
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
BUILD = os.environ.get("BUILD", os.path.join(ROOT, "build"))
LABELS = os.environ.get("ULT_LABELS_DIR", "")
TRACES = os.environ.get("SM_TRACES", "")


def hash40(s):
    b = s.encode()
    return (len(b) << 32) | binascii.crc32(b)


def load_labels():
    names = {}
    for fn in ("Hashes",):
        p = os.path.join(LABELS, fn)
        if os.path.exists(p):
            for l in open(p, errors="replace"):
                l = l.rstrip("\n")
                names[hash40(l)] = l
    p = os.path.join(LABELS, "ParamLabels.csv")
    if os.path.exists(p):
        for l in open(p, errors="replace"):
            n = l.strip().split(",")[-1] if "," in l else l.strip()
            if n:
                names.setdefault(hash40(n), n)
    return names


def one_scenario(scn):
    inp = os.path.join(ROOT, "tests", "ultimate", scn + ".txt")
    tr = os.path.join(TRACES, "ultimate", scn + ".jsonl")
    if not os.path.exists(tr):
        return scn, None
    fd, cen = tempfile.mkstemp(prefix="census_", suffix=".jsonl", dir=os.environ.get("TMPDIR", "/tmp"))
    os.close(fd)
    try:
        subprocess.run([os.path.join(BUILD, "ultimatesim"), "--inputs", inp, "--trace", tr, "--out", "/dev/null", "--census", cen],
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=600)
        arts, vis, visdef, gens = {}, {}, {}, {}
        for l in open(cen):
            try:
                d = json.loads(l)
            except ValueError:
                continue
            ev = d.get("ev")
            if ev == "art":
                k = (d["kind"], d["agent"], d["owner"], d["table"], d["table_owner"], d["agent_folder"], d["agent_owner"], d["worn"], d["arrow_held"])
                a = arts.setdefault(k, [0, d["t"], d["visible"]])
                a[0] += 1
            elif ev == "vis":
                k = (d["f"], d["set"], d["opt"], d["found"])
                vis[k] = vis.get(k, 0) + 1
            elif ev == "gen":
                k = (d["f"], d["donor"], d["id"], d["made"], d["kind"], d.get("name", ""), d.get("skip", ""))
                gens[k] = gens.get(k, 0) + 1
            elif ev == "script":
                gens[("script", d["f"], d["article"], d["linked"], 0, "", "")] = 1
            elif ev == "visdef":
                visdef[d["f"]] = d["sets"]
        return scn, {"arts": [[list(k), v] for k, v in arts.items()], "vis": [[list(k), v] for k, v in vis.items()], "visdef": visdef, "gens": [[list(k), v] for k, v in gens.items()]}
    finally:
        os.unlink(cen)


def cmd_scan(a):
    os.makedirs(a.out, exist_ok=True)
    scns = sorted(os.path.basename(f)[:-4] for f in glob.glob(os.path.join(ROOT, "tests", "ultimate", "*.txt")))
    if a.only:
        scns = [s for s in scns if re.search(a.only, s)]
    dyn = {"scenarios": 0, "arts": {}, "vis": {}, "visdef": {}, "gens": {}}
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as ex:
        for i, (scn, r) in enumerate(ex.map(one_scenario, scns)):
            if r is None:
                continue
            dyn["scenarios"] += 1
            for k, v in r["arts"]:
                e = dyn["arts"].setdefault(json.dumps(k), {"n": 0, "scn": [], "visible": 0})
                e["n"] += v[0]
                e["visible"] += v[2]
                if len(e["scn"]) < 6:
                    e["scn"].append(scn)
            for k, v in r["vis"]:
                e = dyn["vis"].setdefault(json.dumps(k), {"n": 0, "scn": []})
                e["n"] += v
                if len(e["scn"]) < 4:
                    e["scn"].append(scn)
            dyn["visdef"].update(r["visdef"])
            for k, v in r["gens"]:
                e = dyn["gens"].setdefault(json.dumps(k), {"n": 0, "scn": []})
                e["n"] += v
                if len(e["scn"]) < 4:
                    e["scn"].append(scn)
            if i % 200 == 0:
                print("scan %d/%d" % (i, len(scns)), file=sys.stderr, flush=True)
    json.dump(dyn, open(os.path.join(a.out, "dyn.json"), "w"))
    print("scanned %d scenarios: %d weapon rows, %d visibility rows" % (dyn["scenarios"], len(dyn["arts"]), len(dyn["vis"])))
    return 0


def ultx(*args):
    return subprocess.run([os.environ["ULTX"], *args], capture_output=True, text=True).stdout


def folder_list():
    """fighter/<owner>/model/<folder> -> (has meshes, costume count) from the label list."""
    names = open(os.path.join(LABELS, "Hashes"), errors="replace").read().split("\n")
    fol = {}
    for n in names:
        m = re.match(r"^fighter/([a-z0-9_]+)/model/([a-z0-9_]+)/c(\d\d)$", n)
        if m:
            fol.setdefault((m.group(1), m.group(2)), []).append(m.group(3))
    return fol


_MESH_CACHE = {}


def has_meshes(owner, folder):
    key = "%s/%s" % (owner, folder)
    if key in _MESH_CACHE:
        return _MESH_CACHE[key]
    out = ultx("names", os.environ["ULT_ARC"], "fighter/%s/model/%s/c00" % (owner, folder), os.path.join(LABELS, "Hashes"))
    m = re.search(r"^model\.numshb (\d+)", out, re.M)
    _MESH_CACHE[key] = m is not None and int(m.group(1)) > 0
    return _MESH_CACHE[key]


def body_meshes(fighter):
    """vis key -> (default draw, rest) of costume 0's meshes of the fighter's body (ultmodeltool --meshes)."""
    r = subprocess.run([os.path.join(BUILD, "ultmodeltool"), "--no-art", "--quiet", "--meshes", "--fighter", fighter], capture_output=True, text=True,
                       env=dict(os.environ))
    keys = {}
    for l in r.stdout.splitlines():
        m = re.match(r"^\s+(\S+)\s+vis (\S+)\s+draw (\d) rest (\d)", l)
        if m:
            keys[m.group(2).lower()] = (int(m.group(3)), int(m.group(4)))
    return keys


KIND_WORDS = [  # a folder named like one of these is not a weapon the moves spawn
    ("final", "final smash"), ("entry", "entrance"), ("ent_", "entrance"), ("appeal", "taunt piece"), ("win", "victory"), ("lose", "victory"),
    ("cam", "camera"), ("ui", "ui"), ("fighter_", "ui"), ("kirbycopy", "kirby copy hat"), ("copy", "kirby copy hat"), ("replace", "costume piece"),
    ("body", "body"), ("hat", "costume piece"), ("rtn", "return"),
]


def classify(owner, folder, spawned):
    if folder == "body":
        return "body"
    if re.match(r"^(body|face|hair|eye|mouth|head)", folder):
        return "body part"
    for w, c in KIND_WORDS:
        if w in folder:
            return c
    if re.match(r"^(finalmodel|final|fs_|cutin)", folder):
        return "final smash"
    return "unspawned (unclassified)" if not spawned else "spawned"


def sim_kinds():
    """Every weapon kind the sim has a def for: agent -> (kind, the agent rule draws it), from one run's --census 'kinds' row."""
    scn = "sp_link_arrow"
    fd, cen = tempfile.mkstemp(prefix="census_k_", suffix=".jsonl", dir="/tmp")
    os.close(fd)
    subprocess.run([os.path.join(BUILD, "ultimatesim"), "--inputs", os.path.join(ROOT, "tests", "ultimate", scn + ".txt"), "--trace",
                    os.path.join(TRACES, "ultimate", scn + ".jsonl"), "--out", "/dev/null", "--census", cen, "--ticks", "2"],
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    out = {}
    for l in open(cen):
        if l.startswith('{"ev":"kinds"'):
            for k, ag, af in json.loads(l)["k"]:
                out.setdefault(ag, (k, bool(af)))
    os.unlink(cen)
    return out


def cmd_report(a):
    dyn = json.load(open(os.path.join(a.out, "dyn.json")))
    cache = os.path.join(a.out, "meshes.json")
    if os.path.exists(cache):
        _MESH_CACHE.update(json.load(open(cache)))
    try:
        return report_body(a, dyn)
    finally:
        json.dump(_MESH_CACHE, open(cache, "w"))


def report_body(a, dyn):
    names = load_labels()
    fol = folder_list()
    defs = sim_kinds()   # agent "owner_article" -> (kind, drawn by the agent rule)
    # weapons spawned
    kinds = {}
    for ks, v in dyn["arts"].items():
        k = json.loads(ks)
        kind, agent, owner, table, table_owner, af, ao, worn, held = k
        e = kinds.setdefault((kind, agent), {"kind": kind, "agent": agent, "owners": set(), "table": set(), "agent_folder": set(), "worn": 0, "held": 0, "n": 0, "scn": []})
        e["owners"].add(owner)
        if table:
            e["table"].add("%s/%s" % (table_owner, table))
        if af:
            e["agent_folder"].add("%s/%s" % (ao, af))
        e["worn"] += v["n"] if worn else 0
        e["held"] += v["n"] if held else 0
        e["n"] += v["n"]
        e["scn"] = (e["scn"] + v["scn"])[:4]
    w30 = open(os.path.join(ROOT, "engine/games/ultimate/ult_vfx_models.c"), errors="replace").read()
    mc = open(os.path.join(ROOT, "engine/frontend/app/models.c"), errors="replace").read()
    rows = []
    drawn_folders = set()
    spawned_folders = set()
    for (kind, agent), e in sorted(kinds.items()):
        ao, _, aa = agent.partition("_")
        guess = (ao, aa)
        # the folder the draw layer uses: a table row, the agent rule, else none
        if e["table"]:
            how, tgt = "table", sorted(e["table"])[0]
        elif e["agent_folder"]:
            how, tgt = "agent", sorted(e["agent_folder"])[0]
        else:
            how, tgt = "none", "%s/%s" % guess
        have = guess in fol
        meshes = has_meshes(*guess) if have else False
        if how in ("table", "agent"):
            o2, _, a2 = tgt.partition("/")
            drawn_folders.add((o2, a2))
        spawned_folders.add(guess)
        item = tgt.startswith("item:") or "/item:" in tgt
        note = ""
        if how == "none":
            if e["worn"] or e["held"]:
                how = "owner joint"
            elif re.search(r'"%s",\s*"%s"' % (re.escape(ao), re.escape(aa)), w30) or ("%s_%s" % (ao, aa)) in w30:
                how, note = "held/follow row", "kHeld/kFollow/kNotAgentModel names it"
        rows.append({"kind": kind, "agent": agent, "owners": sorted(e["owners"]), "draw": how, "target": tgt, "agent_folder_exists": have, "meshes": meshes,
                     "spawned": e["n"], "scenarios": e["scn"], "note": note, "item": item})
    undrawn = [r for r in rows if r["draw"] == "none"]
    undrawn_with = [r for r in undrawn if r["meshes"]]
    json.dump(rows, open(os.path.join(a.out, "census_weapons.json"), "w"), indent=0)
    # folders
    frows = []
    cnt = collections.Counter()
    for (o, f), cs in sorted(fol.items()):
        m = has_meshes(o, f)
        spawned = (o, f) in spawned_folders or (o, f) in drawn_folders
        cl = "drawn (spawned weapon)" if (o, f) in drawn_folders else classify(o, f, spawned)
        if cl.startswith("unspawned") and "%s_%s" % (o, f) in defs:
            cl = "sim has the weapon (kind %d), no scenario spawns it%s" % (defs["%s_%s" % (o, f)][0], "" if defs["%s_%s" % (o, f)][1] else ", agent rule skips it")
        elif cl.startswith("unspawned"):
            cl = "unspawned: no weapon def in the sim"
        if not m:
            cl = "no meshes"
        cnt[cl] += 1
        frows.append((o, f, len(cs), int(m), cl))
    with open(os.path.join(a.out, "folders.csv"), "w", newline="") as fh:
        cw = csv.writer(fh)
        cw.writerow(["owner", "folder", "costumes", "has_meshes", "class"])
        cw.writerows(frows)
    # visibility
    vrows = []
    vmiss = []
    fighters = sorted(dyn["visdef"])
    keys = {f: body_meshes(f) for f in fighters}
    node_missing = collections.defaultdict(list)
    for f in fighters:
        for st in dyn["visdef"][f]:
            for op in st["opts"]:
                for nd in op["nodes"]:
                    if int(nd, 16) == hash40("invalid"):
                        continue   # (the hide-all options list no node)
                    nm = names.get(int(nd, 16), nd)
                    if keys[f] and nm.lower() not in keys[f] and int(nd, 16) not in {hash40(k) for k in keys[f]}:
                        node_missing[f].append((names.get(int(st["set"], 16), st["set"]), names.get(int(op["opt"], 16), op["opt"]), nm))
    for ks, v in dyn["vis"].items():
        f, st, op, found = json.loads(ks)
        if found != 2:
            vmiss.append((f, names.get(int(st, 16), st), names.get(int(op, 16), op), found, v["n"], ",".join(v["scn"][:2])))
    with open(os.path.join(a.out, "vis.csv"), "w", newline="") as fh:
        cw = csv.writer(fh)
        cw.writerow(["fighter", "kind", "set", "option", "node"])
        for f, l in sorted(node_missing.items()):
            for s_, o_, n_ in l:
                cw.writerow([f, "node-missing-in-body-model", s_, o_, n_])
        for r in sorted(vmiss):
            cw.writerow([r[0], "pick-not-found(%d)" % r[3], r[1], r[2], "n=%d %s" % (r[4], r[5])])
    summary = {
        "scenarios": dyn["scenarios"], "spawned_kinds": len(rows), "drawn_table": sum(r["draw"] == "table" for r in rows),
        "drawn_agent": sum(r["draw"] == "agent" for r in rows), "owner_joint": sum(r["draw"] == "owner joint" for r in rows),
        "held_or_follow_row": sum(r["draw"] == "held/follow row" for r in rows), "undrawn": len(undrawn), "undrawn_with_meshes": len(undrawn_with),
        "folders": len(frows), "folder_classes": dict(cnt), "vis_picks_not_found": len(vmiss),
        "fighters_with_missing_nodes": len(node_missing), "missing_nodes": sum(len(v) for v in node_missing.values()),
    }
    json.dump(summary, open(os.path.join(a.out, "census.json"), "w"), indent=1)
    print(json.dumps(summary, indent=1))
    print("\nspawned, undrawn:")
    for r in undrawn:
        print("  %4d %-34s %s meshes=%s n=%d %s" % (r["kind"], r["agent"], r["owners"], r["meshes"], r["spawned"], r["scenarios"][:1]))
    print("\nvisibility picks not found:", len(vmiss))
    for r in sorted(vmiss)[:40]:
        print("  ", r)
    print("\nnodes missing in body model (fighters):", {f: len(v) for f, v in sorted(node_missing.items())})
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("scan")
    s.add_argument("--jobs", type=int, default=6)
    s.add_argument("--only")
    s.add_argument("--out", default="/tmp/smashengine/pb_u_models")
    r = sub.add_parser("report")
    r.add_argument("--out", default="/tmp/smashengine/pb_u_models")
    a = ap.parse_args()
    for v in ("ULTX", "ULT_ARC", "ULT_LABELS_DIR"):
        if not os.environ.get(v):
            print("needs %s" % v)
            return 0
    return cmd_scan(a) if a.cmd == "scan" else cmd_report(a)


if __name__ == "__main__":
    raise SystemExit(main())
