#!/usr/bin/env python3
"""tools/phasefind.py on synthetic traces (no emulator, no sim, no game image): an emulator trace whose article
follows its owner's bone at one stage of the tick, a sim that places it at another, and the --phases snapshots the
sim's harness would write. The finder has to name the stage, the bone, the tick shift and the offset; the fixed point
in a rotating bone's axes; an emulator-only lag; and say "no hypothesis" for a field nothing explains.
Run by ctest (tools_phasefind)."""
import json
import math
import os
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import phasefind as P  # noqa: E402

FAILS = []
N = 40


def check(what, ok, extra=""):
    if not ok:
        FAILS.append("%s %s" % (what, extra))


def bone(t):
    """The owner's bone 1 at the end of its animation in tick t."""
    return (2.0 * t, 5.0 + 0.5 * math.sin(0.3 * t), 0.0)


def mat(t, pos):
    """Bone 1's frame: the axes turn 0.1 rad a tick about z, then the position (Mat43 layout)."""
    a = 0.1 * t
    c, s = math.cos(a), math.sin(a)
    return [c, s, 0.0, -s, c, 0.0, 0.0, 0.0, 1.0, pos[0], pos[1], pos[2]]


def apply(m, loc):
    return tuple(sum(loc[a] * m[3 * a + k] for a in range(3)) + m[9 + k] for k in range(3))


def fix(t):
    """The position fix the sim's collide stage adds (varying, so that a constant offset cannot stand in for the stage)."""
    return (0.3 * math.sin(1.3 * t), 0.2 * math.cos(0.7 * t), 0.0)


def fixed(t):
    return tuple(a + b for a, b in zip(bone(t), fix(t)))


def stages(t):
    """The owner's bone as each stage of tick t leaves it."""
    prev = fixed(t - 1)
    cur = bone(t)
    fx = fixed(t)
    return [("begin", prev, mat(t - 1, prev)), ("act.status:e0", prev, mat(t - 1, prev)), ("act:e0", cur, mat(t, cur)),
            ("collide:e0", fx, mat(t, fx)), ("end", fx, mat(t, fx))]


def record(t, owner_pos, item_pos, extra=None):
    r = {"tick": t, "game": "brawl", "fighters": [{"pos": list(owner_pos), "state": 3}],
         "items": [{"id": 0, "kind": 1, "state": 2, "pos": list(item_pos)}]}
    if extra:
        r["fighters"][0].update(extra)
    return r


def write(path, lines):
    with open(path, "w") as f:
        for r in lines:
            f.write(json.dumps(r) + "\n")


def make(tmp, name, emu_item, sim_item, drop_mats=False):
    """emu_item(t) / sim_item(t): the article's position per tick. Returns the three file paths."""
    exp, sim, ph = [], [], []
    for t in range(N):
        end = fixed(t)
        exp.append(record(t, end, emu_item(t)))
        sim.append(record(t, end, sim_item(t)))
        for name_, p, m in stages(t):
            rec = record(t, p, sim_item(t) if name_ == "end" else (0.0, 0.0, 0.0))
            line = {"tick": t, "phase": name_, "rec": rec, "bones": {"0": [[0, 0, 0], list(p)]}}
            if not drop_mats:
                line["mats"] = {"0": [[1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0], m]}
            ph.append(line)
    paths = [os.path.join(tmp, "%s.%s.jsonl" % (name, k)) for k in ("exp", "sim", "ph")]
    write(paths[0], exp)
    write(paths[1], sim)
    write(paths[2], ph)
    return paths


def explain(paths, field="items.0.pos", window=None):
    exp, sim = P.load_records(paths[0]), P.load_records(paths[1])
    ph = P.load_phases(paths[2]) if paths[2] else None
    ctx = P.Ctx("brawl", exp, sim, ph, 0.01, 0.01)
    return P.explain(ctx, field, window)


def main():
    tmp = tempfile.mkdtemp(prefix="phasefind_test_")
    off = (0.0, 1.0, 0.0)
    add = lambda p: (p[0] + off[0], p[1] + off[1], p[2] + off[2])

    # 1. the article sits at the owner's bone as the animation left it (before the position fix), a constant offset
    #    away; the sim places it after the fix
    paths = make(tmp, "shift", lambda t: add(bone(t)), lambda t: add(fixed(t)))
    r = explain(paths)
    check("mismatch seen", r["mode"] == "mismatch" and r["baseline_max_error"] and r["baseline_max_error"] > 0.2, r)
    top = r["ranking"][0] if r["ranking"] else {}
    check("top: owner bone, offset, after the animation", top.get("source") in ("p0.bone.1", "p0.bonemat.1") and top.get("shift") == 0
          and top.get("span") and top["span"][0] == "t:act:e0" and top["span"][1] == "t:act:e0" and top.get("fraction") == 1.0, top)
    check("the sim's own placement is not the explanation", all(x["source"] != "items.0.pos" or x["fraction"] < 0.9 for x in r["ranking"]), r)

    # 2. a point fixed in the rotating bone's own space
    local = (0.5, 1.0, 0.0)
    paths = make(tmp, "bonespace", lambda t: apply(mat(t, bone(t)), local), lambda t: apply(mat(t, fixed(t)), local))
    r = explain(paths)
    top = r["ranking"][0]
    check("bone-space: the bone and its local offset", top["origin"] == "bone" and top["source"] == "p0.bonemat.1"
          and all(abs(a - b) < 1e-3 for a, b in zip(top["offset"], local)) and top["span"][0] == "t:act:e0", top)

    # 3. the emulator article lags the owner by one tick (no snapshots at all: only end-of-tick values are tried)
    paths = make(tmp, "lag", lambda t: add(fixed(max(t - 1, 0))), lambda t: add(fixed(t)))
    r = explain([paths[0], paths[1], None])
    labels = [x["text"] for x in r["ranking"]]
    check("lag: found without snapshots", r["ranking"] and r["ranking"][0]["shift"] == -1 and r["ranking"][0]["fraction"] >= 0.9, labels)

    # 4. nothing explains a field of noise
    noise = lambda t: (math.sin(t * 7.3) * 9, math.cos(t * 3.1) * 7, math.sin(t * 1.7 + 1) * 5)
    paths = make(tmp, "noise", noise, lambda t: (0.0, 0.0, 0.0))
    r = explain(paths)
    check("noise: no hypothesis explains it", not r["ranking"] or r["ranking"][0]["fraction"] < 0.9, r)

    # 5. a matching sim: the finder lists the traced values it follows, not itself
    paths = make(tmp, "match", lambda t: add(fixed(t)), lambda t: add(fixed(t)))
    r = explain(paths)
    check("match: mode", r["mode"] == "match", r)
    check("match: no self-copy", all(x["source"] != "items.0.pos" or x["origin"] == "emu" for x in r["ranking"]), r)

    # 6. the command line: files, JSON out
    paths = make(tmp, "cli", lambda t: add(bone(t)), lambda t: add(fixed(t)))
    cmd = [sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), "phasefind.py"), "brawl", "--exp", paths[0],
           "--sim", paths[1], "--phases", paths[2], "--field", "items.0.pos", "--json"]
    out = subprocess.run(cmd, capture_output=True, text=True)
    try:
        res = json.loads(out.stdout)
        check("cli: ranking", res[0]["ranking"][0]["span"][0] == "t:act:e0", res[0]["ranking"][:1])
    except (ValueError, IndexError, KeyError):
        check("cli: json", False, out.stdout + out.stderr)
    out = subprocess.run(cmd[:-3] + ["--field", "fighters.0.pos"], capture_output=True, text=True)   # (a matching field)
    check("cli: text mode runs", out.returncode == 0 and "p0.pos" in out.stdout or "matches" in out.stdout, out.stdout + out.stderr)

    for f in FAILS:
        print("FAIL:", f)
    print("tools/phasefind.py: %s" % ("FAIL" if FAILS else "ok"))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
