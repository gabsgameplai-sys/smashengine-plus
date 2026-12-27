#!/usr/bin/env python3
"""ultnrm: generate normals / throws coverage scripts for an Ultimate fighter (inputs only).

The fighter dashes to a stand-off, attacks an idle Fox and waits for both to stand still before the next move. Every
stand-off is chosen by running the SIM (tools/ult style): a move is kept only if the sim's hit has an overlap of 0.3 or
more (hitbox sphere / capsule against the hurtbox capsule of the pair that hit, over the records around the hit), because a hit
the sim makes at a 0.005 overlap is a coin flip against the game (wave 42, 58b).

    tools/ult/ultnrm.py FIGHTER [--scripts dash,tilts,...] [--build DIR] [--jobs N] [--out DIR] [--start TICK]

Scripts (names as the 58b set): dash (dash attack, forward smash), tilts (up tilt, down tilt, jab), smash (up smash, down
smash, forward tilt), air (neutral air, forward air), air2 (up air, down air, back air), grab (grab f, d), grab2 (grab u, b).
Writes tests/ultimate/sp_<fighter>_nrm_<script>.txt and prints the --ticks to record with.
"""
import argparse, json, math, os, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.realpath(os.path.join(os.path.dirname(os.path.realpath(__file__)), "..", ".."))
TRACE = os.path.join(os.environ.get("SM_TRACES") or os.path.join(ROOT, "build-sim"), "ultimate/sp_pitb_m_jab.jsonl")   # (the default: the sim takes the match flow, the GO tick and the idle motions from the trace, so a stand-off
# is exact only against a trace of the same two fighters: --ptrace FILE, a short recording of the pair, wave 47f)

SCRIPTS = {
    "dash": ["dashatk", "fsmash"],
    "tilts": ["utilt", "dtilt", "jab"],
    "smash": ["usmash", "dsmash", "ftilt"],
    "air": ["nair", "fair"],
    "air2": ["uair", "dair", "bair"],
    "grab": ["grab_f", "grab_d"],
    "grab2": ["grab_u", "grab_b"],
}


# the suite runs every Ultimate scenario of the interpreted fighters with these (a dash run through the hand-port's status differs in the 3rd decimal, which moves a
# knife-edge stand-off by a tick: wave 47f); ULTNRM_HAND=1 gives the plain environment back
SIMENV = dict(os.environ) if os.environ.get("ULTNRM_HAND") else dict(os.environ, ULT_LUA="all", ULT_LUA_SPECIALS="all")
NOJOSTLE = False
STRICT = False
JABTAPS = 3
SMASHHOLD = 2
APPROACH_TAIL = 48   # ticks a dash is followed to find the fighter standing still (--brake: a long run brake, Sephiroth's lasts 55)


def fmt(v):
    return ("%g" % v)


class Gen:
    def __init__(self, fighter, build, jobs, outdir, start, foe="fox", stage="end"):
        self.fighter, self.build, self.jobs, self.outdir, self.start = fighter, build, jobs, outdir, start
        self.foe, self.stage = foe, stage
        self.n = 0
        os.makedirs(outdir, exist_ok=True)

    # ---- running the sim ----
    def script_text(self, lines, comment=""):
        out = [comment] if comment else []
        out += ["fighters %s %s" % (self.fighter, self.foe), "stage %s" % self.stage, "items off", "dummy 1", ""]
        for (t, b, sx, sy, cx, cy) in sorted(lines, key=lambda l: l[0]):
            s = "%d 0 %s %s %s" % (t, b, fmt(sx), fmt(sy))
            if cx or cy:
                s += " %s %s" % (fmt(cx), fmt(cy))
            out.append(s)
        return "\n".join(out) + "\n"

    def run(self, lines, ticks):
        self.n += 1
        fd, path = tempfile.mkstemp(prefix="nrm_", suffix=".txt", dir=self.outdir)
        os.close(fd)
        outp = path + ".jsonl"
        with open(path, "w") as f:
            f.write(self.script_text(lines))
        r = subprocess.run([os.path.join(self.build, "ultimatesim"), "--inputs", path, "--trace", TRACE, "--out", outp,
                            "--ticks", str(ticks)], stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=300, env=SIMENV)
        recs = []
        try:
            with open(outp) as f:
                for l in f:
                    d = json.loads(l)
                    recs.append(d)
        except Exception:
            pass
        for p in (path, outp):
            try:
                os.unlink(p)
            except OSError:
                pass
        return recs

    def run_many(self, jobs):
        """jobs: list of (lines, ticks) -> list of record lists"""
        with ThreadPoolExecutor(self.jobs) as ex:
            return list(ex.map(lambda j: self.run(j[0], j[1]), jobs))

    # ---- trace helpers ----
    @staticmethod
    def sname(f):
        return f.get("state_name") or str(f.get("state"))

    def idle_tick(self, recs, t_from, need=3):
        """first tick >= t_from where both fighters have stood in WAIT on the ground with no hit stop for `need` records"""
        run = 0
        for d in recs:
            if d["tick"] < t_from:
                continue
            a, b = d["fighters"][0], d["fighters"][1]
            ok = (self.sname(a) == "WAIT" and self.sname(b) == "WAIT" and a["ground"] and b["ground"]
                  and a["hitlag"] == 0 and b["hitlag"] == 0)
            run = run + 1 if ok else 0
            if run >= need:
                return d["tick"] - need + 1
        return None

    def self_idle(self, recs, t_from, need=2):
        run = 0
        for d in recs:
            if d["tick"] < t_from:
                continue
            a = d["fighters"][0]
            ok = self.sname(a) == "WAIT" and a["ground"] and a["hitlag"] == 0
            run = run + 1 if ok else 0
            if run >= need:
                return d["tick"] - need + 1
        return None

    @staticmethod
    def rec(recs, t):
        i = t - recs[0]["tick"]
        if 0 <= i < len(recs) and recs[i]["tick"] == t:
            return recs[i]
        for d in recs:
            if d["tick"] == t:
                return d
        return None

    @staticmethod
    def segdist(p0, p1, q0, q1):
        def sub(a, b): return [a[i] - b[i] for i in range(3)]
        def dot(a, b): return sum(a[i] * b[i] for i in range(3))
        d1, d2, r = sub(p1, p0), sub(q1, q0), sub(p0, q0)
        a, e, f = dot(d1, d1), dot(d2, d2), dot(d2, r)
        if a < 1e-12 and e < 1e-12:
            s = t = 0.0
        elif a < 1e-12:
            s, t = 0.0, max(0.0, min(1.0, f / e))
        else:
            c = dot(d1, r)
            if e < 1e-12:
                t, s = 0.0, max(0.0, min(1.0, -c / a))
            else:
                b = dot(d1, d2)
                den = a * e - b * b
                s = max(0.0, min(1.0, (b * f - c * e) / den)) if den > 1e-12 else 0.0
                t = (b * s + f) / e
                if t < 0.0:
                    t, s = 0.0, max(0.0, min(1.0, -c / a))
                elif t > 1.0:
                    t, s = 1.0, max(0.0, min(1.0, (b - c) / a))
        c1 = [p0[i] + d1[i] * s for i in range(3)]
        c2 = [q0[i] + d2[i] * t for i in range(3)]
        return math.sqrt(sum((c1[i] - c2[i]) ** 2 for i in range(3)))

    def overlap(self, d, hb_id, hu_id, att=0, vic=1):
        hb = next((h for h in d["fighters"][att].get("hitboxes", []) if h["id"] == hb_id), None)
        hu = next((h for h in d["fighters"][vic].get("hurtboxes", []) if h["id"] == hu_id), None)
        if not hb or not hu:
            return None
        p2 = hb.get("x", {}).get("ultimate", {}).get("pos2", hb["pos"])
        return hb["size"] + hu["size"] - self.segdist(hb["pos"], p2, hu["a"], hu["b"])

    def hits(self, recs, t_from=0):
        """[(tick, hitbox, hurtbox)] of fighter 0 hitting fighter 1"""
        out = []
        for d in recs:
            if d["tick"] < t_from:
                continue
            for e in d.get("events", []):
                if e.get("type") == "hit" and e.get("attacker") == 0 and e.get("victim") == 1:
                    out.append((d["tick"], e["hitbox"], e["hurtbox"]))
        return out

    def margin(self, recs, hit):
        t, hb, hu = hit
        if STRICT:
            # first contact must be clear on both sides (wave 44e: the game and the sim differ by 0.05 .. 0.1 in a hurtbox's reach, so a hit that starts within that of the hurtbox lands on another tick):
            # the overlap at the hit's own record, and the record before it a clear miss (or no box yet)
            o = self.overlap(self.rec(recs, t) or recs[0], hb, hu)
            d1 = self.rec(recs, t - 1)
            o1 = self.overlap(d1, hb, hu) if d1 is not None else None
            if o is None or (o1 is not None and o1 > -0.3):
                return -99.0
            return o
        best = -99.0
        for dt in range(-3, 2):
            d = self.rec(recs, t + dt)
            if d is None:
                continue
            o = self.overlap(d, hb, hu)
            if o is not None:
                best = max(best, o)
        return best

    def settled(self, recs, t_from, need=40):
        """first tick from which Fox lies still in one non-WAIT state on the ground for `need` records while the fighter stands
        in WAIT (a knocked-down Fox: the script ends there)"""
        run, last = 0, None
        for d in recs:
            if d["tick"] < t_from:
                continue
            a, b = d["fighters"][0], d["fighters"][1]
            key = (self.sname(b), round(b["pos"][0], 2), round(b["pos"][1], 2))
            ok = (self.sname(a) == "WAIT" and a["ground"] and b["hitlag"] == 0 and key == last and self.sname(b) != "WAIT")
            run = run + 1 if ok else 0
            last = key
            if run >= need:
                return d["tick"] - need
        return None

    def alive_end(self, recs, t_from, wait=420):
        """tick both stand still after t_from; None when Fox is dead / off for good"""
        return self.idle_tick(recs, t_from, 6)

    # ---- the plan for one move ----
    def approach(self, base, t0, s, ks):
        """phase A: dash k ticks toward Fox, release: rest positions. Returns {k: (lines, t_rest, myx, foxx, facing, recs)}"""
        jobs, meta = [], []
        for k in ks:
            ln = base + [(t0, "-", s, 0, 0, 0), (t0 + k, "-", 0, 0, 0, 0)]
            jobs.append((ln, t0 + k + APPROACH_TAIL))
            meta.append((k, ln))
        res = self.run_many(jobs)
        out = {}
        for (k, ln), recs in zip(meta, res):
            if not recs:
                continue
            tr = self.self_idle(recs, t0 + k + 1, 3)
            if tr is None:
                continue
            d = self.rec(recs, tr)
            out[k] = (ln, tr, d["fighters"][0]["pos"][0], d["fighters"][1]["pos"][0], d["fighters"][0]["facing"], recs)
        return out


    def stand_offs(self, base, t0, s, ks=None):
        """every stand-off the fighter can reach from idle at t0: a dash of k ticks, or the last dash short of Fox followed by a
        slow walk. Returns [(lines, t_idle, dx)] with the fighter confirmed standing in WAIT at t_idle"""
        appr = self.approach(base, t0, s, ks or list(range(2, 34, 2)))
        out = []
        k0 = None
        for k, (ln, tr, mx, fx, fac, _r) in sorted(appr.items()):
            out.append((ln, tr + 1, abs(fx - mx)))
            if abs(fx - mx) >= 7.0:
                k0 = k
        if k0 is not None:
            ln, tr, mx, fx, fac, _r = appr[k0]
            jobs, meta = [], []
            for mag in (0.35, 0.7):
                for w in range(1, 15):
                    l2 = ln + [(tr + 1, "-", s * mag, 0, 0, 0), (tr + 1 + w, "-", 0, 0, 0, 0)]
                    jobs.append((l2, tr + w + 30))
                    meta.append((l2, tr + 1 + w))
            res = self.run_many(jobs)
            for (l2, tw), recs in zip(meta, res):
                if not recs:
                    continue
                ti = self.self_idle(recs, tw, 3)
                if ti is None:
                    continue
                d = self.rec(recs, ti)
                out.append((l2, ti + 1, abs(d["fighters"][1]["pos"][0] - d["fighters"][0]["pos"][0])))
        return out

    def toward(self, base, t0):
        """sign of Fox from the fighter at tick t0 (needs a run of the prefix)"""
        recs = self.run(base, t0 + 2)
        d = self.rec(recs, t0)
        return 1 if d["fighters"][1]["pos"][0] > d["fighters"][0]["pos"][0] else -1

    def pick(self, cands):
        """cands: [(margin, key, payload)] with margin >= 0.3: take the margin closest to 0.9 (a clear hit that is not buried in Fox)"""
        good = [c for c in cands if c[0] >= 0.3]
        if not good:
            return None
        return min(good, key=lambda c: (abs(c[0] - 0.9), c[1]))


def ground_attack_lines(kind, t, s):
    """the attack inputs at tick t (fighter standing, Fox at sign s): (lines, tail length to observe)"""
    if kind == "jab":
        ln = []
        for i in range(JABTAPS):
            ln += [(t + 14 * i + (2 if i else 0), "A", 0, 0, 0, 0), (t + 14 * i + 2 + (2 if i else 0), "-", 0, 0, 0, 0)]
        return ln, 100
    if kind == "utilt":
        return [(t, "A", 0, 0.6, 0, 0), (t + 2, "-", 0, 0, 0, 0)], 70
    if kind == "dtilt":
        return [(t, "A", 0, -0.6, 0, 0), (t + 2, "-", 0, 0, 0, 0)], 70
    if kind == "ftilt":
        return [(t, "A", 0.5 * s, 0, 0, 0), (t + 2, "-", 0, 0, 0, 0)], 70
    if kind == "usmash":
        return [(t, "-", 0, 0, 0, 1), (t + SMASHHOLD, "-", 0, 0, 0, 0)], 130
    if kind == "dsmash":
        return [(t, "-", 0, 0, 0, -1), (t + SMASHHOLD, "-", 0, 0, 0, 0)], 130
    if kind == "fsmash":
        return [(t, "-", 0, 0, s, 0), (t + SMASHHOLD, "-", 0, 0, 0, 0)], 130
    raise KeyError(kind)


def build_ground(g, base, t0, kind):
    """returns (lines, t_end) or None"""
    s = g.toward(base, t0)
    jobs, meta = [], []
    for i, (ln, ta, dx) in enumerate(g.stand_offs(base, t0, s)):
        if dx > 24 or dx < 0.5:
            continue
        att, tail = ground_attack_lines(kind, ta, s)
        jobs.append((ln + att, ta + min(tail, 60) + 4))
        meta.append((i, ln + att, ta, tail))
    return finish_candidates(g, jobs, meta, t0)


def finish_candidates(g, jobs, meta, t0, need_hit=True):
    """jobs[i] = (lines, ticks) with ticks covering only the hit; meta[i] = (key, full lines, attack tick, tail). Picks the clearest
    hit by margin, then runs the winner (and the next ones if needed) long enough to find where both stand still again."""
    res = g.run_many(jobs)
    cands = []
    for m, recs in zip(meta, res):
        k, full, t_att, tail = m[:4]
        hits = g.hits(recs, t_att)
        if not hits:
            continue
        if NOJOSTLE and any(abs(f["vel"]["jostle"][0]) > 1e-9 for d in recs if t_att - 40 <= d["tick"] <= t_att + 2 for f in d["fighters"]):
            continue                           # (the bodies push each other before the attack: the game's jostle box is a separate gap)
        cands.append((g.margin(recs, hits[0]), k, (full, hits, m)))
    good = sorted([c for c in cands if c[0] >= 0.3], key=lambda c: (abs(c[0] - 0.9), str(c[1])))
    if not good:
        best = max(cands, key=lambda c: c[0])[0] if cands else None
        print("    no clear hit (%d hitting candidates, best margin %s)" % (len(cands), best), file=sys.stderr)
        return None
    for c in good[:3]:
        full, hits, m = c[2]
        t_att, tail = m[2], m[3]
        recs = g.run(full, t_att + tail + 500)
        te = g.alive_end(recs, t_att + 10)
        if te is None:
            se = g.settled(recs, t_att + 10)
            if se is not None:
                print("    key=%s margin %.2f hits=%d: Fox lies down, the script ends at %d" % (c[1], c[0], len(hits), se + 24), file=sys.stderr)
                return full, se + 24, True
            print("    key=%s margin %.2f: Fox never stands again (knocked out of the picture): the script ends at %d" % (c[1], c[0], t_att + tail + 100), file=sys.stderr)
            if not os.environ.get("ULTNRM_STRICT"):
                return full, t_att + tail + 100, True
            if os.environ.get("ULTNRM_DEBUG"):
                prev = None
                for d in recs:
                    if d["tick"] < t_att:
                        continue
                    st = tuple((g.sname(f), f["ground"], round(f["pos"][0]), round(f["pos"][1])) for f in d["fighters"])
                    if st[0][:2] != (prev or st)[0][:2] or st[1][:2] != (prev or st)[1][:2]:
                        print("      ", d["tick"], st, file=sys.stderr)
                    prev = st
            continue
        print("    key=%s margin %.2f hits=%d end=%d" % (c[1], c[0], len(hits), te), file=sys.stderr)
        return full, te, False
    return None


def build_dashatk(g, base, t0):
    s = g.toward(base, t0)
    jobs, meta = [], []
    for k in range(6, 26):
        ln = base + [(t0, "-", s, 0, 0, 0), (t0 + k, "A", s, 0, 0, 0), (t0 + k + 2, "-", 0, 0, 0, 0)]
        jobs.append((ln, t0 + k + 40))
        meta.append((k, ln, t0 + k, 0))
    return finish_candidates(g, jobs, meta, t0)


def build_air(g, base, t0, kind):
    s = g.toward(base, t0)
    so_all = sorted([x for x in g.stand_offs(base, t0, s) if x[2] <= 22], key=lambda x: x[2])
    grids = [
        (so_all[::max(1, len(so_all) // 14)], (0, 0.5 * s) if kind != "bair" else (0.5 * s, s), (5, 9, 13)),
        ([x for x in so_all if x[2] <= 14][::2], (0, 0.5 * s, -0.5 * s, s), (3, 5, 7, 9, 11, 13, 15)),
        (so_all[::2], (s, 0.5 * s), (10, 14, 18, 22, 26)),         # (full hops: over Fox's head)
    ]
    for gi, (so, hs, ds) in enumerate(grids):
        hold = 8 if gi == 2 else 2
        jobs, meta = [], []
        for i, (ln, tx, dx) in enumerate(so):
            for h in hs:
                for d in ds:
                    att = [(tx, "X", h, 0, 0, 0), (tx + hold, "-", h, 0, 0, 0)]
                    ta = tx + d
                    if kind == "nair":
                        att += [(ta, "A", 0, 0, 0, 0), (ta + 2, "-", 0, 0, 0, 0)]
                    elif kind == "fair":
                        att += [(ta, "-", h, 0, s, 0), (ta + 2, "-", 0, 0, 0, 0)]
                    elif kind == "bair":
                        att += [(ta, "-", h, 0, -s, 0), (ta + 2, "-", 0, 0, 0, 0)]
                    elif kind == "uair":
                        att += [(ta, "-", h, 0, 0, 1), (ta + 2, "-", 0, 0, 0, 0)]
                    elif kind == "dair":
                        att += [(ta, "-", h, 0, 0, -1), (ta + 2, "-", 0, 0, 0, 0)]
                    att.append((ta + 3, "-", 0, 0, 0, 0))
                    jobs.append((ln + att, ta + 40))
                    meta.append(((i, h, d), ln + att, ta, 0))
        r = finish_candidates(g, jobs, meta, t0)
        if r is not None:
            return r
        print("    (grid %d found nothing)" % gi, file=sys.stderr)
    return None


def build_grab(g, base, t0, throw):
    s = g.toward(base, t0)
    jobs, meta = [], []
    for i, (ln, ta, dx) in enumerate(g.stand_offs(base, t0, s)):
        if dx > 14 or dx < 0.5:
            continue
        full = ln + [(ta, "Z", 0, 0, 0, 0), (ta + 2, "-", 0, 0, 0, 0)]
        jobs.append((full, ta + 90))
        meta.append((i, full, ta))
    res = g.run_many(jobs)
    holds = []
    for m, recs in zip(meta, res):
        k, full, tz = m
        if NOJOSTLE and any(abs(f["vel"]["jostle"][0]) > 1e-9 for d in recs if tz - 40 <= d["tick"] <= tz + 2 for f in d["fighters"]):
            continue
        th = next((d["tick"] for d in recs if d["tick"] > tz and d["fighters"][0]["state"] == 0x3C), None)
        if th is None:
            continue
        holds.append((k, full, tz, th))
    if not holds:
        print("    no grab connects", file=sys.stderr)
        return None
    # choose the middle of the hold candidates (a clear catch), then build the pummels and the throw step by step
    k, full, tz, th = holds[len(holds) // 2]
    lines = list(full)
    t = th + 3
    for i in range(2):                         # two pummels, each when the fighter is back in CATCH_WAIT
        trial = lines + [(t, "A", 0, 0, 0, 0), (t + 2, "-", 0, 0, 0, 0)]
        recs = g.run(trial, t + 90)
        t2 = next((d["tick"] for d in recs if d["tick"] > t + 4 and d["fighters"][0]["state"] == 0x3C), None)
        if t2 is None:                         # (the hold ends during this pummel: throw before it)
            print("    pummel %d does not return to the hold: throw after %d" % (i + 1, i), file=sys.stderr)
            break
        lines, t = trial, t2 + 3
    sx, sy = {"f": (s, 0), "b": (-s, 0), "u": (0, 1), "d": (0, -1)}[throw]
    lines += [(t, "-", sx, sy, 0, 0), (t + 6, "-", 0, 0, 0, 0)]
    recs = g.run(lines, t + 200)
    te = g.alive_end(recs, t + 8)
    dmg = [e for d in recs if d["tick"] > t for e in d.get("events", []) if e.get("type") == "damage" and e.get("attacker") == 0]
    final = False
    if te is None and dmg:
        se = g.settled(recs, t + 8)
        te, final = (se + 24 if se is not None else t + 110), True
    if te is None or not dmg:
        print("    throw %s did not finish (end %s, damage events %d)" % (throw, te, len(dmg)), file=sys.stderr)
        return None
    print("    k=%s hold=%d throw at %d end=%d final=%s" % (k, th, t, te, final), file=sys.stderr)
    return lines, te, final


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("fighter")
    ap.add_argument("--scripts", default=",".join(SCRIPTS))
    ap.add_argument("--build", default=os.path.join(ROOT, "build"))
    ap.add_argument("--jobs", type=int, default=4)
    ap.add_argument("--out", default="/tmp/smashengine/ultnrm")
    ap.add_argument("--start", type=int, default=380)
    ap.add_argument("--name", help="scenario name stem (default: the fighter)")
    ap.add_argument("--moves", help="only these moves (debug)")
    ap.add_argument("--jabtaps", type=int, default=3, help="taps of the jab script")
    ap.add_argument("--smashhold", type=int, default=2, help="ticks the C-stick is held for a smash")
    ap.add_argument("--tag", help="a word put before the moves in the scenario name (a regeneration next to older recordings)")
    ap.add_argument("--nojostle", action="store_true", help="drop stand-offs where the bodies push each other before the attack")
    ap.add_argument("--strict", action="store_true", help="keep a stand-off only when the hit's first contact is clear: overlap >= 0.3 at the hit's record and the record before a clear miss (<= -0.3)")
    ap.add_argument("--foe", default="fox", help="the victim fighter (a heavier / bigger one gives the moves a stand-off Fox does not: wave 47f); named in the scenario unless --name is given")
    ap.add_argument("--ptrace", help="a recording of the same fighter pair (an idle script with the first input at the start tick): the sim takes the match flow and the idle motions from it. A stand-off sized against another pair's trace can land a tick off the game's (wave 47f: Terry's / Joker's up air and Terry's back air missed in the game)")
    ap.add_argument("--brake", type=int, default=48, help="ticks a stand-off dash is followed until the fighter stands still (a long run brake: Sephiroth 55 ticks, wave 51e)")
    ap.add_argument("--solo", help="moves that get a script of their own (sp_<fighter>_nrm_<move>), after --scripts")
    a = ap.parse_args()
    global NOJOSTLE, JABTAPS, SMASHHOLD, STRICT, TRACE, APPROACH_TAIL
    if a.ptrace:
        TRACE = a.ptrace
    NOJOSTLE, JABTAPS, SMASHHOLD, STRICT, APPROACH_TAIL = a.nojostle, a.jabtaps, a.smashhold, a.strict, a.brake
    g = Gen(a.fighter, a.build, a.jobs, a.out, a.start, foe=a.foe)
    stem = a.name or (a.fighter if a.foe == "fox" else "%s_vs_%s" % (a.fighter, a.foe))
    todo = [x for x in a.scripts.split(",") if x]
    for m in (a.solo.split(",") if a.solo else []):
        SCRIPTS["x_" + m] = [m]
        todo.append("x_" + m)
    while todo:
        sc = todo.pop(0)
        moves = SCRIPTS[sc]
        if a.moves:
            moves = [m for m in moves if m in a.moves.split(",")]
        print("== %s_nrm_%s %s" % (stem, sc, moves), file=sys.stderr)
        lines = []
        t0 = a.start
        done = []
        queue = list(moves)
        while queue:
            mv = queue.pop(0)
            print("  %s from %d" % (mv, t0), file=sys.stderr)
            if mv == "dashatk":
                r = build_dashatk(g, lines, t0)
            elif mv in ("nair", "fair", "uair", "dair", "bair"):
                r = build_air(g, lines, t0, mv)
            elif mv.startswith("grab_"):
                r = build_grab(g, lines, t0, mv[5:])
            else:
                r = build_ground(g, lines, t0, mv)
            if r is None:
                print("  %s dropped" % mv, file=sys.stderr)
                continue
            lines, te, final = r
            done.append(mv)
            t0 = te + 6
            if final:                      # Fox lies down: the rest of the script's moves get a script of their own
                for i, m2 in enumerate(queue):
                    SCRIPTS.setdefault("x_" + m2, [m2])
                    todo.append("x_" + m2)
                queue = []
        if not done:
            continue
        # one trailing record to observe the end
        ticks = t0 + 30
        name = "sp_%s_nrm_%s%s" % (stem, (a.tag + "_") if a.tag else "", "_".join(done))
        head = ("# %s: normals script '%s' (%s): the fighter walks/dashes to the stand-off the move needs, attacks an idle %s and waits for both to "
                "stand still before the next. Final Destination, items off.\n#   probes/switch/run_probe.py --headless tests/ultimate/%s.txt out.jsonl --ticks %d"
                % (stem, "nrm_" + sc, " ".join(done), a.foe.capitalize(), name, ticks))
        path = os.path.join(ROOT, "tests", "ultimate", name + ".txt")
        with open(path, "w") as f:
            f.write(g.script_text(lines, head))
        print("%s %d %s" % (name, ticks, " ".join(done)))
        sys.stdout.flush()


if __name__ == "__main__":
    main()
