#!/usr/bin/env python3
"""tracetl: read a trace (.jsonl, the emulator's or our sim's) without writing a one-off script.

Every porting agent used to write its own copy of these (ts.py, tl.py, show.py, fv.py ...).

  tracetl.py TRACE schema [TICK]                 every field path of one record (default: a mid-trace tick), with a sample value
  tracetl.py TRACE status [PORT...]              status runs per fighter: ticks, state id/name, position and percent at the start
  tracetl.py TRACE at T0[-T1] FIELD... [--sim SIM] [--step N]
                                                 the fields per tick; with --sim the sim's value beside the emulator's, '*' where they differ
  tracetl.py TRACE fx [T0[-T1]|hits] [--ours OURS.fx.jsonl] [--ctx] [--ec]
                                                 the effects/shakes/quakes the game spawned (probe sidecar NAME.exp.fx.jsonl; `hits` = around each hit); tools/fxdiff.py
  tracetl.py TRACE first-diff SIM [--tol 1e-3]   the first tick and field where the two differ (every numeric field, not tracediff's rules)

FIELD is a dotted path. `p0`/`p1` index `fighters` by port (`p0.pos`, `p1.vel.motion`, `p0.x.brawl.situation`); a number indexes a list
(`items.0.pos`, `p0.hitboxes.1.pos`); `p0.pos.0` is x. A path ending at a dict or list prints it whole.
Ticks are the trace's own `tick` field (not the line number). See docs/porting/brawl-facts.md section 1.
"""
import json
import sys


def load(path):
    rows = {}
    with open(path) as f:
        for line in f:
            line = line.strip()
            if line:
                r = json.loads(line)
                rows[r["tick"]] = r
    return rows


def walk(r, path):
    cur = r
    for part in path.split("."):
        if cur is None:
            return None
        if isinstance(cur, dict):
            if part in cur:
                cur = cur[part]
            else:
                return None
        elif isinstance(cur, list):
            if part[0] == "p" and part[1:].isdigit() and cur and isinstance(cur[0], dict) and "port" in cur[0]:
                cur = next((x for x in cur if x.get("port") == int(part[1:])), None)
            elif part.lstrip("-").isdigit() and -len(cur) <= int(part) < len(cur):
                cur = cur[int(part)]
            else:
                return None
        else:
            return None
    return cur


def resolve(r, path):
    if path.startswith("p") and path[1:].split(".")[0].isdigit():
        port, _, rest = path[1:].partition(".")
        f = next((x for x in r.get("fighters", []) if x.get("port") == int(port)), None)
        return f if not rest else walk(f, rest) if f else None
    return walk(r, path)


def paths(v, p=""):
    if isinstance(v, dict):
        for k, x in v.items():
            yield from paths(x, p + "." + k if p else k)
    elif isinstance(v, list) and v and isinstance(v[0], dict):
        for i, x in enumerate(v):
            q = ("p%d" % x["port"] if "port" in x and p == "fighters" else str(i))
            yield from paths(x, (p + "." + q) if p else q)
    else:
        yield p, v


def fmt(v):
    if isinstance(v, float):
        return "%.6g" % v
    if isinstance(v, list):
        return "[" + ",".join(fmt(x) for x in v) + "]"
    return json.dumps(v) if isinstance(v, (dict,)) else str(v)


def differs(a, b, tol):
    if isinstance(a, (int, float)) and isinstance(b, (int, float)) and not isinstance(a, bool):
        return abs(a - b) > tol * max(1.0, abs(a), abs(b))
    if isinstance(a, list) and isinstance(b, list):
        return len(a) != len(b) or any(differs(x, y, tol) for x, y in zip(a, b))
    return a != b


def main():
    a = sys.argv[1:]
    if len(a) < 2:
        print(__doc__)
        return 2
    rows = load(a[0])
    ticks = sorted(rows)
    cmd = a[1]
    if cmd == "schema":
        t = int(a[2]) if len(a) > 2 else ticks[len(ticks) // 2]
        print("tick %d of %d..%d" % (t, ticks[0], ticks[-1]))
        for p, v in paths(rows[t]):
            if p.startswith("fighters."):
                p = p[len("fighters."):]
            print("%-44s %s" % (p, fmt(v)[:70]))
    elif cmd == "status":
        ports = [int(x) for x in a[2:]] or sorted({f["port"] for f in rows[ticks[0]].get("fighters", [])})
        for port in ports:
            print("port %d" % port)
            run = None
            for t in ticks:
                f = next((x for x in rows[t].get("fighters", []) if x.get("port") == port), None)
                if not f:
                    continue
                key = (f.get("state"), f.get("state_name"))
                if run is None or run[0] != key:
                    if run:
                        print("  %5d-%-5d %5s %-28s pos(%s) %s%%" % (run[1], last, run[0][0], run[0][1], run[2], run[3]))
                    run = (key, t, ",".join("%.2f" % c for c in f.get("pos", [])[:2]), f.get("percent"))
                last = t
            if run:
                print("  %5d-%-5d %5s %-28s pos(%s) %s%%" % (run[1], last, run[0][0], run[0][1], run[2], run[3]))
    elif cmd == "fx":
        # the effect-spawn probe's sidecar beside the trace (BRAWL_PROBE_FX=1; tools/fxdiff.py has the options)
        import os
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        import fxdiff
        side = a[0][:-len(".jsonl")] + ".fx.jsonl" if a[0].endswith(".jsonl") else a[0] + ".fx.jsonl"
        sys.argv = ["fxdiff", side]
        for x in a[2:]:
            sys.argv += ["--hits", "3"] if x == "hits" else ["--ticks", x] if x[:1].isdigit() else [x]
        fxdiff.main()
    elif cmd == "at":
        rng = a[2].split("-")
        t0, t1 = int(rng[0]), int(rng[-1])
        rest = a[3:]
        sim = None
        step = 1
        if "--sim" in rest:
            i = rest.index("--sim")
            sim = load(rest[i + 1])
            rest = rest[:i] + rest[i + 2:]
        if "--step" in rest:
            i = rest.index("--step")
            step = int(rest[i + 1])
            rest = rest[:i] + rest[i + 2:]
        for t in range(t0, t1 + 1, step):
            if t not in rows:
                continue
            out = []
            for fld in rest:
                e = resolve(rows[t], fld)
                if sim is not None:
                    s = resolve(sim[t], fld) if t in sim else None
                    out.append("%s=%s|%s%s" % (fld, fmt(e), fmt(s), "*" if differs(e, s, 1e-3) else ""))
                else:
                    out.append("%s=%s" % (fld, fmt(e)))
            print("%5d  %s" % (t, "  ".join(out)))
    elif cmd == "first-diff":
        sim = load(a[2])
        tol = float(a[a.index("--tol") + 1]) if "--tol" in a else 1e-3
        for t in ticks:
            if t not in sim:
                continue
            sp = dict(paths(sim[t]))
            for p, v in paths(rows[t]):
                if p.startswith("rng") or p == "tick":
                    continue
                if p in sp and differs(v, sp[p], tol):
                    print("tick %d  %s  emu=%s sim=%s" % (t, p, fmt(v), fmt(sp[p])))
                    return 0
        print("no difference")
    else:
        print(__doc__)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
