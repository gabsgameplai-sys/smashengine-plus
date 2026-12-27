#!/usr/bin/env python3
"""ultartmodels.py: weapons the Ultimate sim makes that have a model folder and no draw path (docs/porting/ult-effects/FORMAT.md, PB-E4-PM).

    tools/ult/ultartmodels.py [FIGHTER ...] [--all]

Lists every weapon kind the sim knows (an ULT_WK_* value in engine/games/ultimate), named by lua_const's WEAPON_KIND_<OWNER>_<ARTICLE>, whose
fighter/<owner>/model/<article>/c00 holds a model in the archive, and which neither ult_vfx_models.c (kModels, kHeld, kFollow, worn) nor the
frontend's models.c names (by its ULT_WK_ enum name or its hex value) nor the agent rule draws (PB-U-ARTDRAW: a kind with a weapon def is drawn
from its lua agent's folder unless ult_vfx_models.c kNotAgentModel lists it). Such a weapon is in the sim but never seen: Pyra's and Mythra's Aegis
and Joker's Arsene were. A listed kind may still be an effect in the game (check one game frame) or drawn by a path this scan cannot see (Steve's
pieces); `--all` also lists the kinds that are drawn and how. Needs ULTX and ULT_ARC (the user's extracted archive) and the labels on the cache drive.
Exit status 0; the table is the result.
"""
import argparse
import glob
import os
import re
import subprocess

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CACHE = os.environ.get("SM_ULT_CACHE", os.path.expandvars("$SM_CACHE_DIR/ultimate"))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("fighters", nargs="*")
    ap.add_argument("--all", action="store_true", help="also list the kinds a draw path names")
    a = ap.parse_args()
    ultx, arc = os.environ.get("ULTX"), os.environ.get("ULT_ARC")
    if not ultx or not arc:
        print("needs ULTX and ULT_ARC")
        return 0
    eng = os.path.join(ROOT, "engine", "games", "ultimate")
    src = "".join(open(f, errors="replace").read() for f in glob.glob(eng + "/*.[ch]") + glob.glob(eng + "/*.inc"))
    wk = {}
    for m in re.finditer(r"(ULT_WK_[A-Z0-9_]+)\s*=\s*(0x[0-9A-Fa-f]+|\d+)", src):
        wk.setdefault(int(m.group(2), 0), m.group(1))
    names = {}
    for m in re.finditer(r"WEAPON_KIND_([A-Z0-9_]+):\s*(0x[0-9A-Fa-f]+)", open(os.path.join(CACHE, "labels", "lua_const.rs")).read()):
        names.setdefault(int(m.group(2), 16), m.group(1))
    w30a = open(os.path.join(eng, "ult_vfx_models.c")).read()
    wmodel_rows = w30a.split("kNotAgentModel[] = {", 1)[0]   # (the excluded kinds are named below the table of drawn ones)
    drawn = wmodel_rows + open(os.path.join(ROOT, "engine", "frontend", "app", "models.c")).read()
    # the agent rule (claim ult.model.agent-folder): a kind with a weapon def is drawn from its agent's folder unless kNotAgentModel lists it
    # or kHeld / kFollow draw that folder on the owner
    agent = {}
    for m in re.finditer(r'^\s*\{\s*(ULT_WK_[A-Z0-9_]+|0x[0-9A-Fa-f]+),\s*"[a-z0-9]+",\s*[^,]+,\s*"([a-z0-9_]+)"', src, re.M):
        kk = m.group(1)
        kv = int(kk, 16) if kk.startswith("0x") else next((v for v, nm in wk.items() if nm == kk), None)
        if kv is not None:
            agent.setdefault(kv, m.group(2))
    excl = w30a.split("kNotAgentModel[] = {", 1)[1].split("};", 1)[0] if "kNotAgentModel[] = {" in w30a else ""
    excluded = set()   # (enum names and kind numbers)
    for x in re.findall(r"\{\s*(ULT_WK_[A-Z0-9_]+|0x[0-9A-Fa-f]+|\d+),", excl):
        if x.startswith("ULT_WK_"):
            excluded.add(x)
        else:
            excluded |= {int(x, 0), wk.get(int(x, 0), "")}
    held = set(re.findall(r'\{\s*"([a-z]+)",\s*[^,{"]+,\s*\{\s*"([a-z0-9]+)"', w30a)) | set(re.findall(r'\{\s*"([a-z]+)",\s*"([a-z0-9]+)"\s*\}', w30a))
    hashes = os.path.join(CACHE, "labels", "Hashes")
    rows = []
    for k in sorted(wk):
        n = names.get(k)
        if not n:
            continue
        own, _, art = n.lower().partition("_")
        if a.fighters and own not in a.fighters:
            continue
        named = wk[k] in drawn or re.search(r"\b0x0*%x\b" % k, drawn, re.I) is not None
        how = "named" if named else ""
        if not named and k in agent and wk[k] not in excluded and k not in excluded:
            ao, _, aa = agent[k].partition("_")
            if (ao, aa) not in held:
                how, own, art = "agent", ao, aa
        if not how and (wk[k] in excluded or k in excluded):
            how = "excluded"
        if how in ("named", "agent", "excluded") and not a.all:
            continue
        r = subprocess.run([ultx, "names", arc, "fighter/%s/model/%s/c00" % (own, art), hashes], capture_output=True, text=True)
        if "model.numshb" not in r.stdout:
            continue
        rows.append((k, n, how or "no", own, art))
    print("| kind | weapon | model folder | drawn by |")
    print("|---|---|---|---|")
    for k, n, how, own, art in rows:
        print("| %d (0x%X) | %s | fighter/%s/model/%s | %s |" % (k, k, n, own, art, {"named": "a row", "agent": "the agent rule", "excluded": "no (kNotAgentModel)"}.get(how, "no")))
    print("\n%d weapon kinds with a model and %s" % (len(rows), "their draw state" if a.all else "no draw path"))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
