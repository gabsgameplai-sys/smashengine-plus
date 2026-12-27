#!/usr/bin/env python3
"""phasefind: which point of the tick does the game read or write this value at?

A port often matches a trace except for one field that is off by a fixed lag: an article's position (the owner's
pose from the previous tick, or this one?), a bone, a velocity (before or after the status change?). Finding the
phase by hand takes many sim runs. This tool tests the candidates all at once and ranks them.

It compares one field of the emulator trace (the truth) with the sim's values:
  sim same field        the sim's own value of that field at tick t+d (d = -3..+3) as it stood after each stage of
                        that tick (begin, act, act.status, stage, move, collide.env, collide.fix, collide, place,
                        grab, detect, resolve, late, end; the sim's --phases snapshots)
  sim other field       any other numeric field of the same shape (another bone's hurtbox end, the owner's position,
                        another item) at tick t+d and a stage, as is or plus a constant offset (a bone-space
                        offset in a fixed frame; the offset is fitted and printed)
  emu other field       the emulator trace's own other fields at tick t+d (the owner's pose a tick ago, whatever the
                        sim does), as is or plus a constant offset
A hypothesis passes a tick when it is within tolerance (--tol, default the game's profile like tracediff); the
ranking is by the fraction of the window's ticks it explains, then the error's decade, then simplicity (the same
field before another, d = 0 before a shift, no offset before an offset, a small offset before a large one).

Usage:
  tools/phasefind.py GAME --scenario NAME [--field items.0.pos]... [--feed hits] [--build build]
      runs the sim twice (plain, then with --phases over the mismatch window), looks up tests/GAME/NAME.txt and
      the emulator trace under $SM_TRACES (default the main checkout's build-sim)
  tools/phasefind.py GAME --exp EXP.jsonl --sim SIM.jsonl [--phases PH.jsonl] --field FIELD
      on files already made (brawlsim ... --out SIM.jsonl --phases PH.jsonl [--phases-range A B])
  --field names a flattened trace field as tracediff prints it ("items.0.pos", "p0.pos", "p0.hurtboxes.11.b";
  "fighters.0.pos" is accepted for "p0.pos"). Without --field the differing numeric fields are listed and the
  first few explained. --window A B limits the ticks; --json prints the ranking as JSON.

A "no hypothesis" answer means the cause is not a shift or a copy of a traced value (a different formula, an
untraced bone, a rotation): then read the decomp and fit offsets by least squares (docs/PORTING.md).
"""
import argparse
import glob
import json
import math
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import tracediff as T  # noqa: E402

SHIFTS = (0, -1, 1, -2, 2, -3, 3)
def _main_checkout(root):
    """The main checkout of the repo `root` belongs to (a worktree's shares its build-sim and ultx), else root."""
    try:
        d = subprocess.run(["git", "-C", root, "rev-parse", "--path-format=absolute", "--git-common-dir"],
                           capture_output=True, text=True, timeout=10).stdout.strip()
        return os.path.dirname(d) if d else root
    except OSError:
        return root


MAIN_CHECKOUT = _main_checkout(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


# --- loading ----------------------------------------------------------------------------------------

def load_records(path):
    out = {}
    with open(path) as f:
        for line in f:
            if line.strip():
                r = json.loads(line)
                out[r["tick"]] = r
    return out


def load_phases(path):
    """tick -> [(phase name, flattened record)] in tick order; a stage that changed nothing shares the flat record
    of the one before it."""
    snaps = {}
    last = {}
    with open(path) as f:
        for line in f:
            if not line.strip():
                continue
            r = json.loads(line)
            t = r["tick"]
            if "rec" in r:
                fl = T.flatten(r["rec"])
                for fi, bl in (r.get("bones") or {}).items():   # the sim's bone world positions (--phases)
                    for j, b in enumerate(bl):
                        fl["p%s.bone.%d" % (fi, j)] = b
                for fi, ml in (r.get("mats") or {}).items():   # and their axes, where the game has them
                    for j, m in enumerate(ml):
                        fl["p%s.bonemat.%d" % (fi, j)] = m
                last[t] = fl
            snaps.setdefault(t, []).append((r["phase"], last.get(t)))
    return snaps


def canon_field(name):
    parts = name.split(".")
    if parts[0] == "fighters" and len(parts) > 1 and parts[1].isdigit():
        return "p%s.%s" % (parts[1], ".".join(parts[2:]))
    return name


def inv3(m):
    """Inverse of the 3x3 of a 12-float Mat43 (rows = axes), as rows; None if singular."""
    a, b, c, d, e, f, g, h, i = m[:9]
    det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g)
    if abs(det) < 1e-12:
        return None
    return (((e * i - f * h) / det, (c * h - b * i) / det, (b * f - c * e) / det),
            ((f * g - d * i) / det, (a * i - c * g) / det, (c * d - a * f) / det),
            ((d * h - e * g) / det, (b * g - a * h) / det, (a * e - b * d) / det))


def vec(v):
    """A numeric field as a tuple, else None."""
    if isinstance(v, bool):
        return None
    if isinstance(v, (int, float)):
        return (float(v),)
    if isinstance(v, list) and 0 < len(v) <= 4 and all(isinstance(x, (int, float)) and not isinstance(x, bool) for x in v):
        return tuple(float(x) for x in v)
    return None


# --- the comparison ------------------------------------------------------------------------------------

class Ctx:
    def __init__(self, game, exp, sim, phases, tol_abs, tol_rel):
        self.game, self.tol_abs, self.tol_rel = game, tol_abs, tol_rel
        self.h_abs, self.h_rel = tol_abs * 0.5, 2e-4
        self.exp = {t: T.flatten(r) for t, r in exp.items()}
        self.sim = {t: T.flatten(r) for t, r in sim.items()}
        self.phases = phases   # tick -> [(name, flat)] or None
        self.phase_names = []
        if phases:
            for lst in sorted(phases.values(), key=len, reverse=True):
                for n, _ in lst:
                    if n not in self.phase_names:
                        self.phase_names.append(n)
        self.snap = {}   # tick -> {phase: flat}
        if phases:
            for t, lst in phases.items():
                self.snap[t] = {n: fl for n, fl in lst if fl is not None}
        else:
            for t, fl in self.sim.items():
                self.snap[t] = {"end": fl}
            self.phase_names = ["end"]
        self.active = list(self.phase_names)

    def tol(self, x):
        return max(self.tol_abs, self.tol_rel * abs(x))

    def vtol(self, v):
        return max(self.tol(x) for x in v)

    # the hypotheses are held to a tighter standard than the pass/fail test: a 1% positional tolerance would pass every
    # bone of a moving fighter
    def htol(self, x):
        return max(self.h_abs, self.h_rel * abs(x))

    def hvtol(self, v):
        return max(self.htol(x) for x in v)


def mismatch_ticks(ctx, key, tight=False):
    """Ticks the sim's end-of-tick value differs from the emulator's: beyond tracediff's tolerance, or (tight) beyond
    the finder's own, which is what separates the hypotheses."""
    tol = ctx.htol if tight else ctx.tol
    out = []
    for t in sorted(set(ctx.exp) & set(ctx.sim)):
        e, s = vec(ctx.exp[t].get(key)), vec(ctx.sim[t].get(key))
        if e is None:
            continue
        if s is None or len(s) != len(e) or any(abs(a - b) > tol(a) for a, b in zip(e, s)):
            out.append(t)
    return out


def moving_ticks(ctx, key):
    out, prev = [], None
    for t in sorted(ctx.exp):
        v = vec(ctx.exp[t].get(key))
        if v is None:
            prev = None
            continue
        if prev is not None and any(abs(a - b) > ctx.tol(a) for a, b in zip(v, prev)):
            out.append(t)
        prev = v
    return out


def differing_fields(ctx, ticks=None):
    """Numeric fields the game's tracediff profile compares that differ, as (first tick, last tick, count, key)."""
    res = {}
    prof = T.PROFILES[ctx.game]
    judged = set(prof["exact"]) | set(prof["vector"]) | set(prof["position"])
    for t in sorted(set(ctx.exp) & set(ctx.sim)):
        if ticks and not (ticks[0] <= t <= ticks[1]):
            continue
        for k, ev in ctx.exp[t].items():
            e = vec(ev)
            if e is None or not T.matches(T.field_name(k), judged):
                continue
            s = vec(ctx.sim[t].get(k))
            if s is None or len(s) != len(e):
                continue
            if any(abs(a - b) > ctx.tol(a) for a, b in zip(e, s)):
                r = res.setdefault(k, [t, t, 0])
                r[1] = t
                r[2] += 1
    return sorted(((v[0], v[1], v[2], k) for k, v in res.items()))


class Cand:
    __slots__ = ("origin", "key", "d", "phase", "offset", "frac", "maxerr", "meanerr", "sig", "n", "span", "span_n")


def evaluate(ctx, key, window, min_frac=0.5, shifts=SHIFTS, self_field=True):
    """All hypotheses for ctx.exp[t][key] over the window's ticks, scored."""
    tgt = {}
    for t in window:
        v = vec(ctx.exp[t].get(key))
        if v is not None:
            tgt[t] = v
    ticks = sorted(tgt)
    if not ticks:
        return []
    dim = len(tgt[ticks[0]])
    varies = len({tuple(round(x / max(ctx.h_abs, 1e-12)) for x in v) for v in tgt.values()}) >= 3
    n = len(ticks)
    # stages of an entity that is not there on every tick (an article that appears mid-window) only add noise
    span = [u for u in range(ticks[0] - 3, ticks[-1] + 4) if u in ctx.snap]
    ctx.active = [nm for nm in ctx.phase_names if span and sum(nm in ctx.snap[u] for u in span) >= 0.95 * len(span)]
    # source keys of the same shape
    def keys_of(flats):
        ks = set()
        for fl in flats:
            for k, v in fl.items():
                vv = vec(v)
                if vv is not None and len(vv) == dim:
                    ks.add(k)
        return sorted(ks)
    sim_flats = [fl for t in ticks for d in shifts for fl in (ctx.snap.get(t + d) or {}).values()]
    sim_keys = keys_of({id(f): f for f in sim_flats}.values())
    emu_keys = keys_of([ctx.exp[t + d] for t in ticks[:3] for d in shifts if t + d in ctx.exp])
    cands = []

    def run(origin, k, d, phase, getter, allow_offset):
        # a quick look at a few spaced ticks first: most sources are nowhere near
        probe = []
        for i in sorted({0, n // 3, (2 * n) // 3, n - 1}):
            t = ticks[i]
            c = getter(t + d)
            cv = vec(c.get(k)) if c is not None else None
            probe.append(None if cv is None else tuple(a - b for a, b in zip(tgt[t], cv)))
        pv = [x for x in probe if x is not None]
        if len(pv) < 2:
            return
        if allow_offset and varies:
            if any(max(x[i] for x in pv) - min(x[i] for x in pv) > 3 * ctx.h_abs + 3 * ctx.h_rel * abs(tgt[ticks[0]][i])
                   for i in range(dim)):
                return
        elif any(max(abs(x[i]) for x in pv) > ctx.hvtol(tgt[ticks[0]]) * 4 for i in range(dim)):
            return
        diffs = []
        for t in ticks:
            c = getter(t + d)
            tv = tgt[t]
            cv = c.get(k) if c is not None else None
            cv = vec(cv)
            if cv is None:
                diffs.append(None)
                continue
            diffs.append(tuple(a - b for a, b in zip(tv, cv)))
        have = [x for x in diffs if x is not None]
        if len(have) < max(1, int(min_frac * n)):
            return
        # zero offset
        def score(off):
            e, good = [], 0
            for t, df in zip(ticks, diffs):
                if df is None:
                    e.append(math.inf)
                    continue
                err = max(abs(a - b) for a, b in zip(df, off))
                e.append(err)
                if err <= ctx.hvtol(tgt[t]):
                    good += 1
            return e, good
        z = (0.0,) * dim
        e0, g0 = score(z)
        best = (e0, g0, None)
        if allow_offset and varies and g0 < n:
            med = tuple(sorted(x[i] for x in have)[len(have) // 2] for i in range(dim))
            if max(abs(m) for m in med) > ctx.h_abs:
                e1, g1 = score(med)
                if g1 > g0:
                    best = (e1, g1, tuple(round(m, 5) for m in med))
        e, g, off = best
        if g < min_frac * n:
            return
        fin = [x for x in e if x != math.inf]
        c = Cand()
        c.origin, c.key, c.d, c.phase, c.offset = origin, k, d, phase, off
        c.frac, c.maxerr = g / n, (max(fin) if fin else math.inf)
        c.meanerr = sum(fin) / len(fin) if fin else math.inf
        c.sig = tuple(round(x, 6) for x in e)
        c.n = n
        cands.append(c)

    # the sim: its own field, then every other field of the shape, at every shift and stage
    for d in shifts:
        for ph in ctx.active:
            if ph == "begin":
                continue   # (the previous tick's "end")
            getter = lambda tt, ph=ph: ctx.snap.get(tt, {}).get(ph)
            if self_field:
                run("sim", key, d, ph, getter, False)
            if not varies:
                continue
            for k in sim_keys:
                if k != key:
                    run("sim", k, d, ph, getter, True)
    # a point fixed in a bone's own space (a held item's grip, a C4 stuck to a head): the offset in the bone's axes is
    # fitted, and has to stay the same on every tick
    if varies and dim == 3:
        mat_keys = sorted({k for fl in sim_flats for k in fl if ".bonemat." in k})
        inv_cache = {}

        def local_of(mat, p):
            iv = inv_cache.get(id(mat))
            if iv is None:
                iv = inv_cache[id(mat)] = (inv3(mat), mat)
            r = iv[0]
            if r is None:
                return None
            q = (p[0] - mat[9], p[1] - mat[10], p[2] - mat[11])
            return tuple(q[0] * r[0][c] + q[1] * r[1][c] + q[2] * r[2][c] for c in range(3))

        for d in shifts:
            for ph in ctx.active:
                if ph == "begin":
                    continue
                for mk in mat_keys:
                    probe = []
                    for i in sorted({0, n // 3, (2 * n) // 3, n - 1}):
                        t = ticks[i]
                        fl = ctx.snap.get(t + d, {}).get(ph)
                        m = fl.get(mk) if fl else None
                        probe.append(local_of(m, tgt[t]) if m else None)
                    pv = [x for x in probe if x is not None]
                    if len(pv) < 2 or any(max(x[c] for x in pv) - min(x[c] for x in pv) > 3 * ctx.h_abs for c in range(3)):
                        continue
                    locs = []
                    for t in ticks:
                        fl = ctx.snap.get(t + d, {}).get(ph)
                        m = fl.get(mk) if fl else None
                        locs.append(local_of(m, tgt[t]) if m else None)
                    have = [x for x in locs if x is not None]
                    if len(have) < max(1, int(min_frac * n)):
                        continue
                    med = tuple(sorted(x[c] for x in have)[len(have) // 2] for c in range(3))
                    errs, good = [], 0
                    for t, lo in zip(ticks, locs):
                        if lo is None:
                            errs.append(math.inf)
                            continue
                        m = ctx.snap[t + d][ph][mk]
                        pred = [sum(med[a] * m[3 * a + c] for a in range(3)) + m[9 + c] for c in range(3)]
                        err = max(abs(pred[c] - tgt[t][c]) for c in range(3))
                        errs.append(err)
                        good += err <= ctx.hvtol(tgt[t])
                    if good < min_frac * n:
                        continue
                    fin = [x for x in errs if x != math.inf]
                    c = Cand()
                    c.origin, c.key, c.d, c.phase, c.offset = "bone", mk, d, ph, tuple(round(x, 5) for x in med)
                    c.frac, c.maxerr = good / n, max(fin)
                    c.meanerr = sum(fin) / len(fin)
                    c.sig = tuple(round(x, 6) for x in errs)
                    c.n = n
                    cands.append(c)
    # the emulator's own other fields (its trace has the end of each tick only)
    if varies:
        for d in shifts:
            for k in emu_keys:
                if k == key and (d == 0 or not self_field):
                    continue
                run("emu", k, d, "end", lambda tt: ctx.exp.get(tt), k != key)
    return cands


def point_label(d, phase):
    t = "t" if d == 0 else "t%+d" % d
    return "%s:%s" % (t, phase)


def finalize(ctx, key, cands, top, shifts=SHIFTS, hint=None):
    # hint: the joint the target's own record names ("hurtboxes.3.bone"); a rigid neighbour of it fits as well, so it goes first among equals
    """Merge the stages that give identical errors on one source into spans of the tick timeline, and rank."""
    # the timeline: stages in tick order, a tick's "begin" being the previous tick's "end"
    names = [n for n in ctx.active if n != "begin"]
    tl = {}
    for d in sorted(shifts):
        for n in names:
            tl[(d, n)] = len(tl)
    groups = {}
    for c in cands:
        groups.setdefault((c.origin, c.key, c.offset, c.sig), []).append(c)
    spans = []
    for g in groups.values():
        g.sort(key=lambda c: tl.get((c.d, c.phase), 0))
        run = [g[0]]
        for c in g[1:] + [None]:
            if c is not None and tl.get((c.d, c.phase), 0) == tl.get((run[-1].d, run[-1].phase), 0) + 1:
                run.append(c)
                continue
            rep = min(run, key=lambda x: (abs(x.d), tl.get((x.d, x.phase), 0)))
            rep.span = (point_label(run[0].d, run[0].phase), point_label(run[-1].d, run[-1].phase))
            rep.span_n = len(run)
            spans.append(rep)
            run = [c]

    def sortkey(c):
        decade = math.floor(math.log10(c.maxerr + 1e-9)) if c.maxerr != math.inf else 99
        same_field = 0 if (c.origin == "sim" and c.key == key) else 1
        off = 0.0 if not c.offset else max(abs(x) for x in c.offset)
        named = 0 if hint is not None and c.origin == "bone" and c.key.endswith(".%d" % hint) else 1
        return (-round(c.frac, 2), decade, same_field, named, 1 if c.offset else 0, abs(c.d), off, c.origin != "sim")
    spans.sort(key=sortkey)
    return spans[:top]


def describe(c, key, first_tick, last_tick):
    if c.origin == "bone":
        a, b = c.span
        where = a if a == b else "%s .. %s" % (a, b)
        pi, _, bj = c.key.replace(".bonemat.", " ").partition(" ")
        return "emu %s == a point fixed in %s bone %s's axes (local offset %s) at %s: max error %.4g (mean %.3g), %d%% of ticks %d-%d" % (
            key, pi, bj, list(c.offset), where, c.maxerr, c.meanerr, round(100 * c.frac), first_tick, last_tick)
    if c.origin == "emu":
        src = "emu %s at %s" % (c.key, "tick t" if c.d == 0 else "tick t%+d" % c.d)
    else:
        a, b = c.span
        where = a if a == b else "%s .. %s" % (a, b)
        src = "sim %s at %s" % (c.key, where)
    off = (" + const %s" % list(c.offset)) if c.offset else ""
    return "emu %s == %s%s: max error %.4g (mean %.3g), %d%% of ticks %d-%d" % (
        key, src, off, c.maxerr, c.meanerr, round(100 * c.frac), first_tick, last_tick)


def explain(ctx, key, window_arg=None, max_window=150, top=6, pad=6):
    mm = mismatch_ticks(ctx, key, tight=True)
    mode = "mismatch"
    window = mm
    if window_arg:
        window = [t for t in sorted(ctx.exp) if window_arg[0] <= t <= window_arg[1]]
        mode = "window"
        if not set(window) & set(mm):
            mode = "match"
    elif not mm:
        window = moving_ticks(ctx, key)
        mode = "match"
    if mode == "mismatch" and pad:
        # a hypothesis has to hold on the ticks around the mismatch as well (where the sim happens to agree), which
        # also keeps a one-tick mismatch from admitting every coincidence
        have = set(ctx.exp)
        window = sorted({u for t in window for u in range(t - pad, t + pad + 1) if u in have})
    # a window with phases only covers the ticks the sim was asked for
    if ctx.phases:
        window = [t for t in window if t in ctx.snap]
    window = window[:max_window]
    res = {"field": key, "mode": mode, "window": [window[0], window[-1]] if window else None, "ranking": []}
    if not window:
        res["note"] = "no ticks to explain (field missing, or no snapshots there)"
        return res
    base = None
    errs = []
    for t in window:
        e = vec(ctx.exp[t].get(key)) if t in ctx.exp else None
        v = vec(ctx.sim[t].get(key)) if t in ctx.sim else None
        if e is not None and v is not None and len(e) == len(v):
            errs.append(max(abs(a - b) for a, b in zip(e, v)))
    if errs and set(window) & set(mm):
        base = max(errs)
    cands = evaluate(ctx, key, window, self_field=bool(set(window) & set(mm)))
    hint = None
    hv = ctx.exp[window[0]].get(key.rpartition(".")[0] + ".bone")
    if isinstance(hv, int) and not isinstance(hv, bool):
        hint = hv
    top_c = finalize(ctx, key, cands, top, hint=hint)
    res["baseline_max_error"] = base
    for c in top_c:
        res["ranking"].append({"text": describe(c, key, window[0], window[-1]), "origin": c.origin, "source": c.key,
                               "shift": c.d, "phase": c.phase, "span": getattr(c, "span", None), "offset": c.offset,
                               "fraction": c.frac, "max_error": c.maxerr, "mean_error": c.meanerr})
    return res


def print_result(res):
    print("== %s" % res["field"])
    if not res["window"]:
        print("   " + res.get("note", "nothing to explain"))
        return
    lo, hi = res["window"]
    how = {"mismatch": "the sim differs from the emulator on these ticks", "match": "the sim already matches here; listing the other traced values"
           " it follows", "window": "the ticks asked for"}[res["mode"]]
    print("   window ticks %d-%d (%s)%s" % (lo, hi, how, "" if res.get("baseline_max_error") is None
                                         else "; the sim's end-of-tick value is off by up to %.4g" % res["baseline_max_error"]))
    if not res["ranking"]:
        print("   no hypothesis explains half of the window: not a shift or a copy of a traced value. Read the decomp,"
              " or fit an offset by least squares.")
        return
    best = res["ranking"][0]
    if best["fraction"] < 0.9:
        print("   no hypothesis explains the whole window; best partial matches:")
    for i, r in enumerate(res["ranking"], 1):
        print("   %d. %s" % (i, r["text"]))


# --- running the sim -------------------------------------------------------------------------------------

DEFAULT_IMAGES = {
    "ssb64": ("--rom", os.environ.get("SM_ROM", os.path.expandvars("$SM_GAMEDATA_DIR/smash_64.z64"))),
    "melee": ("--iso", os.environ.get("SM_MELEE_ISO", os.path.expandvars("$SM_GAMEDATA_DIR/melee_usa.iso"))),
    "brawl": ("--iso", os.environ.get("SM_BRAWL_ISO", os.path.expandvars("$SM_CACHE_DIR/brawl_extract"))),
}


def find_trace(game, name):
    """The emulator trace of a scenario: tools/suite.sh's layout, build-sim/<game>/... (SSB64's hits, ledge and extra
    traces sit beside the game's folder)."""
    dirs = [game] + (["hits", "ssb64_ledge", "ssb64_extra"] if game == "ssb64" else [])
    for r in (os.environ.get("SM_TRACES"), os.path.join(MAIN_CHECKOUT, "build-sim")):
        for d in dirs:
            if r:
                hits = glob.glob(os.path.join(r, d, "**", name + ".exp.jsonl"), recursive=True)
                if hits:
                    return sorted(hits)[0]
    return None


def run_sim(args, game, exp, inputs, out, extra):
    flag, image = DEFAULT_IMAGES[game]
    root = os.path.dirname(HERE)
    exe = os.path.join(args.build or os.path.join(root, "build"), game + "sim")
    cmd = [exe, flag, image, "--inputs", inputs, "--trace", exp, "--out", out] + (["--feed", "hits"] if args.feed else []) + extra
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy")
    r = subprocess.run(cmd, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
    if r.returncode != 0 and not os.path.exists(out):
        sys.exit("phasefind: the sim failed: %s\n%s" % (" ".join(cmd), r.stderr[-500:]))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("game", choices=sorted(T.PROFILES))
    ap.add_argument("--scenario", help="tests/GAME/NAME.txt; the emulator trace is found under $SM_TRACES")
    ap.add_argument("--exp", help="emulator trace")
    ap.add_argument("--sim", help="the sim's trace (brawlsim/meleesim/ssb64sim --out)")
    ap.add_argument("--phases", help="the sim's --phases file")
    ap.add_argument("--inputs", help="input script (default tests/GAME/NAME.txt)")
    ap.add_argument("--field", action="append", default=[])
    ap.add_argument("--window", type=int, nargs=2, metavar=("A", "B"))
    ap.add_argument("--max-window", type=int, default=150, help="at most this many ticks of the window are explained")
    ap.add_argument("--feed", action="store_true", help="run the sim with --feed hits")
    ap.add_argument("--build", help="build directory with the sims (default ./build)")
    ap.add_argument("--out-dir", default="/tmp/smashengine/phasefind")
    ap.add_argument("--tol", type=float, help="absolute tolerance (default: the game's tracediff profile)")
    ap.add_argument("--rel", type=float, default=0.01)
    ap.add_argument("--top", type=int, default=6)
    ap.add_argument("--pad", type=int, default=6, help="ticks around a mismatch that hypotheses must also explain")
    ap.add_argument("--fields", type=int, default=3, help="without --field: how many differing fields to explain")
    ap.add_argument("--json", action="store_true")
    args = ap.parse_args()

    exp_path, sim_path, ph_path = args.exp, args.sim, args.phases
    if args.scenario:
        exp_path = exp_path or find_trace(args.game, args.scenario)
        if not exp_path:
            sys.exit("phasefind: no emulator trace %s.exp.jsonl under $SM_TRACES / %s/build-sim" % (args.scenario, MAIN_CHECKOUT))
        inputs = args.inputs or os.path.join(os.path.dirname(HERE), "tests", args.game, args.scenario + ".txt")
        os.makedirs(args.out_dir, exist_ok=True)
        if not sim_path:
            sim_path = os.path.join(args.out_dir, args.scenario + ".sim.jsonl")
            run_sim(args, args.game, exp_path, inputs, sim_path, [])
    if not exp_path or not sim_path:
        ap.error("give --scenario, or --exp and --sim")
    exp, sim = load_records(exp_path), load_records(sim_path)
    prof = T.PROFILES[args.game]
    ctx0 = Ctx(args.game, exp, sim, None, args.tol if args.tol is not None else prof["abs"], args.rel)

    fields = [canon_field(f) for f in args.field]
    diffs = differing_fields(ctx0, args.window)
    if not fields:
        if not diffs:
            print("the sim matches the emulator trace on every numeric field%s" % (" in the window" if args.window else ""))
            return 0
        if not args.json:
            print("differing numeric fields (first tick, last tick, ticks, field):")
            for d in diffs[:12]:
                print("   %5d %5d %5d  %s" % d)
        # explain the first few, skipping fields that only restate an earlier one's parent (hurtbox sizes, etc.)
        fields = [d[3] for d in diffs[:args.fields]]
    window_arg = tuple(args.window) if args.window else None

    # the stage snapshots: given, or by rerunning the sim over the window of the first field
    phases = None
    if ph_path:
        phases = load_phases(ph_path)
    elif args.scenario:
        ws = []
        for f in fields:
            mm = mismatch_ticks(ctx0, f, tight=True) or moving_ticks(ctx0, f)
            if window_arg:
                mm = [t for t in mm if window_arg[0] <= t <= window_arg[1]] or list(range(window_arg[0], window_arg[1] + 1))
            ws += mm[:args.max_window]
        if ws:
            lo = max(0, min(ws) - args.pad - 3)
            hi = min(max(ws) + args.pad + 3, lo + args.max_window + 2 * (args.pad + 3))
            ph_path = os.path.join(args.out_dir, args.scenario + ".phases.jsonl")
            run_sim(args, args.game, exp_path, inputs, os.path.join(args.out_dir, args.scenario + ".sim2.jsonl"),
                    ["--phases", ph_path, "--phases-range", str(lo), str(hi)])
            phases = load_phases(ph_path)
    ctx = Ctx(args.game, exp, sim, phases, ctx0.tol_abs, args.rel)
    if not phases:
        print("(no stage snapshots: only the sim's end-of-tick values are tried; run the sim with --phases for the rest)")
    results = [explain(ctx, f, window_arg, args.max_window, args.top, args.pad) for f in fields]
    if args.json:
        json.dump(results, sys.stdout, indent=1)
        print()
    else:
        for r in results:
            print_result(r)
    return 0


if __name__ == "__main__":
    sys.exit(main())
