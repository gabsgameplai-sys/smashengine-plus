#!/usr/bin/env python3
"""trailer.py: the trailer shots, rendered headless from CPU matches and scripted events (FRONTEND.md "Trailer shots").

    tools/trailer/trailer.py SHOT.toml [SHOT.toml ...] [--out DIR] [--only NAME[,NAME]] [--limit N] [--dry] [--probe N] [--keep]
    tools/trailer/trailer.py SHOT.toml --audio-only --no-music [--shot-dir DIR]   (a shot's clips' audio again, the music silent)

Each spec file is one shot of the trailer (tools/trailer/shots/*.toml; the format in FRONTEND.md "Trailer shots"). For every
variation it runs the app headless (--screenshot, nothing shown, nothing audible): first a fast logging pass
(--trailer-log: positions, damage, stocks per World tick), from which it picks the clip's ticks (CPU matches: the
best exchanges by hits and KOs; scripted shots: the event the spec names) and writes a camera path (--trailer: a key
per tick, the night scenes' moves: orbit, low, dolly, track, hero, high); then the render pass at 1920x1080, 60 fps,
written by ffmpeg (h265 10-bit, crf 14 by default: `[render] enc`), the run's game audio as a WAV of the same ticks next
to it, and a contact sheet. An index.html in the shot's folder lists every clip.

--audio-only: the same runs again (the same logging passes, so the same clips, ticks, keys and edits) for their WAVs alone, written
next to the clips as CLIP_nomusic.wav with --no-music (CLIP_audio.wav without: the original mix again, to check a build reproduces
the shot). --no-music mutes the games' music streams alone ($SM_AUDIO_SOLO=nomusic), keeping the stage's background sounds that share
the music bus (Ultimate Final Destination's hum and thunder). (Not the runs' settings.ini: a --screenshot run starts from the
default settings whatever the file says, so its vol.music is always 70.) The render pass still draws each kept tick under the clip's camera (the sounds' pan is read from the
drawn framing) but ffmpeg discards the frames (-f null): no video, no contact sheet, no index. A composite's WAV is made as its
original was (a grade's from its plain render, a dissolve's from the new stage's run); slow-motion clips have none and are skipped.
The picks are checked against the shot's clips.json (names, ticks, hits): a clip that differs is reported, its WAV not written.

A scripted variant's `splice = { at, pads }` takes the clip's frames from `at` out of a second run with other pads (an editor's cut
inside one action); one batch rendered alone into its own folder: --only NAME --shot-dir DIR (shot 8's wt_nair: TRAILER/shot8_b).

Game data: the env's game paths (SSB64_ROM, MELEE_ISO, ...) with an empty --library, as every capture.
"""
import argparse
import html
import json
import math
import os
import random
import shutil
import subprocess
import sys
import tempfile
import time
import tomllib

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DEF_APP = os.path.join(REPO, "build-fe", "smashengine")
DEF_OUT = os.path.join(os.environ.get("SM_CACHE_DIR", "/tmp/smashengine"), "TRAILER")
GO_PROBE_TICKS = 140
ENC_H265 = "-c:v libx265 -preset fast -crf {crf} -pix_fmt yuv420p10le -tag:v hvc1 -x265-params log-level=error"
ENC_H264 = "-c:v libx264 -preset slow -crf {crf} -pix_fmt yuv420p"
ENC_PRORES = "-c:v prores_ks -profile:v 3 -pix_fmt yuv422p10le"
AU_PER_TICK = 800   # 48000 Hz / 60
GAME_IDS = {"ssb64": 1, "melee": 2, "brawl": 3, "sm4sh": 4, "ultimate": 5}

# --- running the app ----------------------------------------------------------------------------------------------


class Ctx:
    def __init__(self, args, spec, outdir):
        self.app = args.app
        self.spec = spec
        self.out = outdir
        self.scratch = tempfile.mkdtemp(prefix="trailer_", dir=args.scratch)
        self.lib = os.path.join(self.scratch, "library.txt")
        open(self.lib, "w").close()
        self.settings = os.path.join(self.scratch, "settings.ini")
        open(self.settings, "w").close()
        self.audio_only = getattr(args, "audio_only", False)
        self.no_music = getattr(args, "no_music", False)
        self.audio_suffix = "_nomusic" if self.no_music else "_audio"
        self.dry = args.dry
        self.verbose = args.verbose
        self.keep = args.keep
        self.probe = getattr(args, "probe", 0)
        r = spec.get("render", {})
        enc = r.get("enc", "h265")
        crf = r.get("crf", 14 if enc == "h265" else 12)
        self.enc = {"h265": ENC_H265, "h264": ENC_H264, "prores": ENC_PRORES}.get(enc, enc).format(crf=crf)
        self.ext = ".mov" if enc == "prores" else ".mp4"
        self.window = r.get("window", "960x540")   # (the drawn size is twice it on a 2x display: 1920x1080)


def env_for(ctx, extra=None):
    e = dict(os.environ)
    e.update({"SDL_AUDIO_DRIVER": "dummy", "SDL_JOYSTICK_HIDAPI": "0", "SM_NO_HUD": "1", "SMASHENGINE_SETTINGS": ctx.settings,
              "SM_CYCLE_BLEND": "0"})
    e.setdefault("SDL_ASSERT", "abort")   # (an SDL assertion exits the headless run instead of waiting on its prompt)
    e.pop("SM_DEMO_SCRIPT", None)
    if getattr(ctx, "no_music", False):
        e["SM_AUDIO_SOLO"] = "nomusic"
    if extra:
        e.update({k: str(v) for k, v in extra.items() if v is not None})
    return e


def stage_split(s):
    g, _, name = s.partition(":")
    return g, name


def app_cmd(ctx, run, ticks, tag, log=None, trailer=None, frames=None, wav=None, window=None):
    """run: dict(players, cpus, seed, stage, cycle=(to, every) or None, games, stocks)."""
    shot = os.path.join(ctx.scratch, f"{tag}_end.png")
    cmd = [ctx.app, "--library", ctx.lib, "--log-dir", os.path.join(ctx.scratch, "logs"), "--games", run["games"], "--no-pads", "--headless",
           "--window", window or ctx.window, "--players", ",".join(run["players"]), "--seed", str(run["seed"]),
           "--cpu-level", str(run.get("cpu_level", 9)), "--stocks", str(run.get("stocks", 4)),
           "--ticks", str(ticks), "--screenshot", shot]
    if run.get("cpus"):
        cmd += ["--cpus", ",".join(str(c) for c in run["cpus"])]
    g, name = stage_split(run["stage"])
    if run.get("cycle"):
        to, every = run["cycle"]
        cmd += ["--stage-cycle", f"{run['stage']},{to}", "--stage-cycle-every", f"{every}t", "--stage-cycle-defer", "0t"]
    else:
        cmd += ["--stage", name, "--stage-game", g]
    if log:
        cmd += ["--trailer-log", log]
    if trailer:
        cmd += ["--trailer", trailer]
    if frames:
        path, t0, t1 = frames
        cmd += ["--frames-out", path, "--frames-from", str(t0), "--frames-to", str(t1)]
    if wav:
        cmd += ["--audio-wav", wav]
    return cmd


def run_app(ctx, cmd, env, what):
    if ctx.verbose:
        print("  $", " ".join(cmd), flush=True)
    t = time.time()
    p = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
    if p.returncode != 0:
        tail = "\n".join(p.stdout.splitlines()[-15:])
        raise RuntimeError(f"{what}: the app exited {p.returncode}\n{tail}")
    if ctx.verbose:
        print(f"  ({what}: {time.time() - t:.1f} s)", flush=True)
    return p.stdout


# --- the log --------------------------------------------------------------------------------------------------------


class Log:
    """--trailer-log: per World tick, the stage game, the canonical scale and each port's body."""

    def __init__(self, path):
        self.ticks = {}   # tick -> {port: dict}
        self.session = {}
        self.stage_game = {}
        self.go = None
        with open(path) as f:
            for ln in f:
                if ln.startswith("#"):
                    continue
                head, _, rest = ln.partition("|")
                h = head.split()
                t = int(h[0])
                self.go = int(h[1])
                self.session[t] = int(h[2])
                self.stage_game[t] = int(h[3])
                ports = {}
                for part in rest.split(";"):
                    v = part.split()
                    if len(v) < 13:
                        continue
                    ports[int(v[0])] = dict(game=int(v[1]), x=float(v[2]), y=float(v[3]), lo=float(v[4]), hi=float(v[5]), pct=float(v[6]),
                                            stocks=int(v[7]), hitlag=int(v[8]), hitstun=int(v[9]), facing=int(v[10]), state=int(v[11]),
                                            air=int(v[12]), xslow=int(v[13]) if len(v) > 13 else 0)
                self.ticks[t] = ports
        self.first = min(self.ticks) if self.ticks else 0
        self.last = max(self.ticks) if self.ticks else 0

    def events(self, exclude=()):
        """Hits (a port's damage rising) and KOs (its stocks falling), in tick order. exclude: World ticks of scripted edits."""
        ev = []
        prev = {}
        for t in range(self.first, self.last + 1):
            cur = self.ticks.get(t, {})
            pv = dict(prev)   # (the bodies the tick before)
            for p, d in cur.items():
                q = prev.get(p)
                if q is not None:
                    # (a script's `percent` isn't a hit: a hit puts the body in hitlag or hitstun, or changes its state (Ultimate keeps its
                    # hitlag and hitstun in its own work, not in the shared Fighter))
                    struck = t not in exclude and any(self.ticks.get(t + k, {}).get(p, {}).get("hitlag", 0) > 0
                                                      or self.ticks.get(t + k, {}).get(p, {}).get("hitstun", 0) > 0
                                                      or self.ticks.get(t + k, {}).get(p, {}).get("state", q["state"]) != q["state"] for k in range(0, 4))
                    if d["pct"] > q["pct"] + 0.05 and struck:
                        others = [o for o in cur if o != p]
                        att = others[0] if len(others) == 1 else -1
                        if len(others) > 1:   # (three or more bodies: the nearest one the tick before, the hit's likely author)
                            att = min(others, key=lambda o: math.hypot(pv.get(o, cur[o])["x"] - q["x"],
                                                                       0.5 * (pv.get(o, cur[o])["lo"] + pv.get(o, cur[o])["hi"]) - 0.5 * (q["lo"] + q["hi"])))
                        ev.append(dict(t=t, kind="hit", victim=p, attacker=att, dmg=d["pct"] - q["pct"], stun=d["hitstun"]))
                    if 0 <= d["stocks"] < q["stocks"]:
                        ev.append(dict(t=t, kind="ko", victim=p, attacker=-1, dmg=0.0, stun=0))
                prev[p] = d
        # a KO's attacker: whoever hit the victim last
        for i, e in enumerate(ev):
            if e["kind"] == "ko":
                for f in reversed(ev[:i]):
                    if f["kind"] == "hit" and f["victim"] == e["victim"]:
                        e["attacker"] = f["attacker"]
                        break
        return ev


# --- choosing the clips ---------------------------------------------------------------------------------------------


def score_window(ev, t0, t1):
    s = 0.0
    for e in ev:
        if t0 <= e["t"] <= t1:
            s += 45.0 if e["kind"] == "ko" else 4.0 + e["dmg"] + 0.3 * min(e["stun"], 60)
    return s


def pick_clips(log, ev, n, lmin, lmax, rng):
    """The best n non-overlapping windows, each built around an anchor (a KO or a big hit): some lead-in, the
    aftermath, stretched over the exchange's other hits."""
    go = log.go or log.first
    lo_t, hi_t = go + 30, log.last - 10
    anchors = [e for e in ev if e["kind"] == "ko" or e["dmg"] >= 9.0]
    cands = []
    for a in anchors:
        for _ in range(4):
            pre = rng.randint(int(lmin * 0.45), int(lmax * 0.7))
            post = rng.randint(50, 110) if a["kind"] == "ko" else rng.randint(40, 90)
            t0, t1 = max(lo_t, a["t"] - pre), min(hi_t, a["t"] + post)
            if t1 - t0 < lmin:
                t0 = max(lo_t, t1 - lmin)
            if t1 - t0 > lmax:
                t0 = t1 - lmax
            if t1 - t0 < lmin * 0.8:
                continue
            sc = score_window(ev, t0, t1) / (0.5 + (t1 - t0) / 600.0)
            cands.append((sc, t0, t1, a))
    cands.sort(key=lambda c: -c[0])
    out = []
    for c in cands:
        if all(c[2] < o[1] - 30 or c[1] > o[2] + 30 for o in out):
            out.append(c)
        if len(out) >= n:
            break
    return sorted(out, key=lambda c: c[1])


# --- the camera -----------------------------------------------------------------------------------------------------

STYLES = ["orbit", "low", "dolly", "track", "hero", "high"]


def smoothstep(x):
    x = 0.0 if x < 0 else 1.0 if x > 1 else x
    return x * x * (3 - 2 * x)


def boxsmooth(vals, r):
    n = len(vals)
    out = []
    for i in range(n):
        a, b = max(0, i - r), min(n, i + r + 1)
        w = 0.0
        s = 0.0
        for k in range(a, b):
            wt = r + 1 - abs(k - i)
            s += wt * vals[k]
            w += wt
        out.append(s / w)
    return out


def runmax(vals, r):
    n = len(vals)
    return [max(vals[max(0, i - r):min(n, i + r + 1)]) for i in range(n)]


def body_weight(d):
    """A body far off the stage (on its way to the blast zone) drops out of the framing."""
    if d is None:
        return 0.0
    w = 1.0
    if abs(d["x"]) > 95:
        w *= max(0.0, 1.0 - (abs(d["x"]) - 95) / 40)
    if d["y"] > 70:
        w *= max(0.0, 1.0 - (d["y"] - 70) / 40)
    if d["y"] < -25:
        w *= max(0.0, 1.0 - (-25 - d["y"]) / 30)
    return w


def outro_frame(log, ts, at_, ports, o):
    """The outro's wide framing per tick of ts: the match camera's kind of view of `ports` (the attacker and the fighters that come
    at it): centred between the outermost bodies, wide enough for all of them with margin and never narrower than `min_w`
    (canonical units: most of the stage), the centre held a little toward the stage's middle. (x, y, half width, height)."""
    xs, ys, ws, hs = [], [], [], []
    last = (0.0, 10.0, 0.5 * o.get("min_w", 120), 14.0)
    for t in ts:
        cur = at_(t)
        pts = [cur[p] for p in ports if cur.get(p) is not None and body_weight(cur[p]) > 0.3]
        if pts:
            lo, hi = min(d["x"] for d in pts), max(d["x"] for d in pts)
            bot, top = min(d["lo"] for d in pts), max(d["hi"] for d in pts)
            mid = o.get("mid", 0.0)   # (the stage's middle: Meta Crystal's floor is centred at ~13.5 canonical units)
            cx = mid + (0.5 * (lo + hi) - mid) * (1.0 - o.get("centre", 0.25))
            hw = max(0.5 * o.get("min_w", 120), 0.5 * (hi - lo) + o.get("margin", 28), abs(cx - lo) + 18, abs(hi - cx) + 18)
            last = (cx, 0.5 * (bot + top), hw, max(14.0, top - bot))
        xs.append(last[0]), ys.append(last[1]), ws.append(last[2]), hs.append(last[3])
    return boxsmooth(xs, 18), boxsmooth(ys, 18), boxsmooth(runmax(ws, 20), 18), boxsmooth(hs, 18)


def camera_path(log, t0, t1, style, rng, focus=None, hit=None, ports=None, pad=40, solo=None, side=None, steal=None, third=None, since=None,
                outro=None, end_hits=()):
    """A key per tick for t0..t1 (canonical units). focus: the port the 'hero' style follows; hit: a tick to punch in on;
    solo (port, tick): only that port framed until shortly before the tick (the others come in from off the frame);
    side: +1 / -1 the side of the stage (x) the camera turns to (default: a coin);
    steal (port, tick, ticks[, keep]): from the tick the look-at is handed to that port alone (the attacker taking the frame from its
    victim) over `ticks` ticks, eased (0: a snap on the tick), and kept on it to the end; the others may leave the frame (keep 0..1:
    that share of the framing of all the bodies kept, its centre and spread, so the victim stays in the frame);
    third (port, tick, keep): the opener's body (the fighter the victim launches first): framed with the victim, unaffected by
    solo / focus, until `keep` ticks after its own hit at `tick`, then faded out over 14 ticks as it flies off; its hit gets
    its own punch-in and shake (a little lighter than the main hit's);
    since: the first tick whose bodies count (a script's last `place`): earlier ticks read as that one, so the smoothing never
    reaches back to the spawn places;
    outro (dict: ports, from, ease, min_w, yaw, pitch, fov, ...): from the tick `from` the camera eases over `ease` ticks out to
    a wide match view of `ports` (outro_frame) and stays there; end_hits: those ticks get a light punch-in and shake."""
    ts = list(range(t0 - pad, t1 + pad + 1))
    ports = ports or sorted({p for t in ts for p in log.ticks.get(t, {})})
    cx, cy, sp, hh, flo = [], [], [], [], []
    last = None
    at_ = lambda t: log.ticks.get(max(t, since or t)) or log.ticks.get(min(max(t, since or t, log.first), log.last), {})
    for t in ts:
        cur = at_(t)
        pts = []
        for p in ports:
            d = cur.get(p)
            w = body_weight(d)
            if third is not None and p == third[0]:
                if d is not None:
                    w *= 1.0 - smoothstep((t - third[1] - third[2]) / 14.0)
                    if w > 0:
                        pts.append((w, d["x"], 0.5 * (d["lo"] + d["hi"]), max(6.0, d["hi"] - d["lo"]), d["lo"]))
                continue
            if focus is not None and p == focus and d is not None:
                w = max(w, 0.8)   # (the favoured body is followed off the stage too: a launch)
            if focus is not None and p != focus:
                w *= 0.35
            if solo is not None and p != solo[0]:   # (in from the swing; after the hit the victim's launch alone)
                w *= smoothstep((t - (solo[1] - 16)) / 14.0) * (1.0 - smoothstep((t - solo[1] - 6) / 14.0))
            if w > 0:
                pts.append((w, d["x"], 0.5 * (d["lo"] + d["hi"]), max(6.0, d["hi"] - d["lo"]), d["lo"]))
        if not pts:
            pts = [last] if last else [(1.0, 0.0, 8.0, 12.0, 0.0)]
        W = sum(p[0] for p in pts)
        x = sum(p[0] * p[1] for p in pts) / W
        y = sum(p[0] * p[2] for p in pts) / W
        h = sum(p[0] * p[3] for p in pts) / W
        s = 0.0
        if len(pts) > 1:
            s = max(math.hypot(a[1] - b[1], (a[2] - b[2]) * 1.6) * min(a[0], b[0]) for a in pts for b in pts)
        cx.append(x), cy.append(y), sp.append(s), hh.append(h), flo.append(min(p[4] for p in pts))
        last = max(pts, key=lambda p: p[0])
    r = 14 if style != "track" else 10
    if solo is not None:   # (a launch: the camera keeps up with the victim after the hit, so the smoothing narrows there)
        kx, ky, ks = boxsmooth(cx, 4), boxsmooth(cy, 4), boxsmooth(runmax(sp, 6), 5)
        cx, cy, sp = boxsmooth(cx, r), boxsmooth(cy, r), boxsmooth(runmax(sp, 18), 16)
        for i, t in enumerate(ts):
            b = smoothstep((t - solo[1]) / 8.0)
            cx[i], cy[i], sp[i] = cx[i] + (kx[i] - cx[i]) * b, cy[i] + (ky[i] - cy[i]) * b, sp[i] + (ks[i] - sp[i]) * b
        hh = boxsmooth(hh, 20)
    else:
        cx, cy, hh = boxsmooth(cx, r), boxsmooth(cy, r), boxsmooth(hh, 20)
        sp = boxsmooth(runmax(sp, 18), 16)
    if steal is not None:   # the attacker's own framing (alone: no spread), blended in from the hit
        sp_port, sp_t, sp_n = steal[:3]
        keep = steal[3] if len(steal) > 3 else 0.0   # (the share of the two-body framing kept: its centre and spread, the victim kept in)
        ax_, ay_, ah_, px_, py_, ps_, ph_ = [], [], [], [], [], [], []
        for i, t in enumerate(ts):
            cur = at_(t)
            d = cur.get(sp_port)
            if d is None:
                ax_.append(ax_[-1] if ax_ else cx[i]), ay_.append(ay_[-1] if ay_ else cy[i]), ah_.append(ah_[-1] if ah_ else hh[i])
            else:
                ax_.append(d["x"]), ay_.append(0.5 * (d["lo"] + d["hi"])), ah_.append(max(6.0, d["hi"] - d["lo"]))
            if keep > 0.0:   # (the attacker and every other body still on the stage, unweighted by solo / focus)
                bs = [q for p, q in cur.items() if body_weight(q) > 0.3]
                if not bs:
                    px_.append(px_[-1] if px_ else ax_[-1]), py_.append(py_[-1] if py_ else ay_[-1]), ps_.append(ps_[-1] if ps_ else 0.0)
                    ph_.append(ph_[-1] if ph_ else ah_[-1])
                    continue
                ph_.append(max(q["hi"] for q in bs) - min(q["lo"] for q in bs))   # (the bodies' height together: the victim above her kept in)
                cs = [(q["x"], 0.5 * (q["lo"] + q["hi"])) for q in bs]
                px_.append(0.5 * (min(c[0] for c in cs) + max(c[0] for c in cs))), py_.append(0.5 * (min(c[1] for c in cs) + max(c[1] for c in cs)))
                ps_.append(max(math.hypot(a[0] - c[0], (a[1] - c[1]) * 1.6) for a in cs for c in cs))
        ax_, ay_, ah_ = boxsmooth(ax_, 6), boxsmooth(ay_, 8), boxsmooth(ah_, 12)
        if keep > 0.0:
            if end_hits:   # (the kept framing held from the first end hit: the victim's launch leaves the frame instead of widening it)
                th = min(end_hits)
                for i, t in enumerate(ts):
                    if t > th:
                        j = ts.index(th) if th in ts else i - 1
                        px_[i], py_[i], ps_[i], ph_[i] = px_[j], py_[j], ps_[j], ph_[j]
            px_, py_, ps_, ph_ = boxsmooth(px_, 8), boxsmooth(py_, 8), boxsmooth(runmax(ps_, 12), 10), boxsmooth(runmax(ph_, 12), 12)
            ax_ = [a + (p - a) * keep for a, p in zip(ax_, px_)]
            ay_ = [a + (p - a) * keep for a, p in zip(ay_, py_)]
            ah_ = [a + (p - a) * keep for a, p in zip(ah_, ph_)]
        for i, t in enumerate(ts):
            b = (1.0 if t >= sp_t else 0.0) if sp_n <= 0 else smoothstep((t - sp_t) / float(sp_n))
            cx[i], cy[i] = cx[i] + (ax_[i] - cx[i]) * b, cy[i] + (ay_[i] - cy[i]) * b
            sp[i], hh[i] = sp[i] + ((ps_[i] * keep if keep > 0.0 else 0.0) - sp[i]) * b, hh[i] + (ah_[i] - hh[i]) * b
            if b > 0.0:
                flo[i] = min(flo[i], ay_[i] - 0.5 * ah_[i])
    floor_y = min(flo)
    if outro is not None:
        ox_, oy_, ow_, oh_ = outro_frame(log, ts, at_, outro["ports"], outro)
        floor_y = min(floor_y, min(oy_[i] - 0.5 * oh_[i] for i in range(len(ts))))
    n = len(ts)
    sgn = rng.choice([-1, 1])
    if side:
        sgn = side
    fov = 34.0
    # the style's yaw / pitch / zoom over the clip (u 0..1)
    if style == "orbit":
        y0 = rng.uniform(25, 50) * sgn
        y1 = -rng.uniform(15, 45) * sgn
        pitch = rng.uniform(6, 16)
        yaw = lambda u: y0 + (y1 - y0) * smoothstep(u)
        pit = lambda u: pitch
        zoom = lambda u: 1.0
    elif style == "low":
        yv, dy = rng.uniform(18, 38) * sgn, rng.uniform(-8, 8)
        yaw = lambda u: yv + dy * u
        pit = lambda u: rng_pitch_low
        rng_pitch_low = rng.uniform(-10, -4)
        zoom = lambda u: 0.95
        fov = 40.0
    elif style == "dolly":
        yv = rng.uniform(10, 30) * sgn
        z0, z1 = rng.uniform(1.45, 1.8), rng.uniform(0.7, 0.85)
        yaw = lambda u: yv
        pit = lambda u: 7.0 - 4.0 * u
        zoom = lambda u: z0 + (z1 - z0) * smoothstep(u)
    elif style == "track":
        yv, dy = rng.uniform(4, 14) * sgn, rng.uniform(-6, 6)
        yaw = lambda u: yv + dy * u
        pit = lambda u: 4.0
        zoom = lambda u: 1.05
        fov = 26.0
    elif style == "hero":
        yv = rng.uniform(22, 40) * sgn
        yaw = lambda u: yv - 10.0 * sgn * u
        pit = lambda u: -3.0
        zoom = lambda u: 0.72
        fov = 38.0
    else:   # high
        yv, dy = rng.uniform(25, 40) * sgn, rng.uniform(-12, 12)
        yaw = lambda u: yv + dy * u
        pit = lambda u: rng_pitch_high
        rng_pitch_high = rng.uniform(26, 34)
        zoom = lambda u: 1.15
    tan = math.tan(math.radians(fov) * 0.5)
    keys = []
    for i, t in enumerate(ts):
        u = (t - t0) / max(1, (t1 - t0))
        yw, pt = math.radians(yaw(u)), math.radians(pit(u))
        # the distance that holds both bodies (16:9) with a body's height of margin, at least a close-up's
        need_w = (0.5 * sp[i] + 1.1 * hh[i]) / (tan * 1.7778)
        need_h = (1.25 * hh[i]) / tan
        z = zoom(u)
        ob = 0.0 if third is None else 1.0 - smoothstep((t - third[1] - third[2]) / 24.0)   # (the opener's two bodies on screen)
        z += (max(z, 1.08) - z) * ob   # (both of them whole in the frame: no close-up's crop while the opener lasts)
        d = max(need_w, need_h, 2.2 * hh[i] / tan * 0.5) * z
        if solo is not None:   # (tight on the victim before the swing)
            d *= 1.0 + (0.9 + 0.15 * smoothstep((t - solo[1]) / 20.0) - 1.0) * (1.0 - ob)
        if hit is not None:   # the punch-in at the hit
            k = (t - hit) / 22.0
            d *= 1.0 - 0.22 * math.exp(-k * k)
        if third is not None:   # the opener's own punch-in (narrower: the retreat follows it)
            k = (t - third[1]) / 14.0
            d *= 1.0 - 0.16 * math.exp(-k * k)
        ax, ay = cx[i], cy[i] + 0.12 * hh[i]
        fv = fov
        if outro is not None:   # the ease out to the match's wide view (its own distance, yaw, pitch and lens)
            b = smoothstep((t - outro["from"]) / float(max(1, outro.get("ease", 40))))
            if b > 0.0:
                ofov = outro.get("fov", 30.0)
                otan = math.tan(math.radians(ofov) * 0.5)
                od = max(ow_[i] / (otan * 1.7778), 1.3 * oh_[i] / otan)
                for et in end_hits:   # (a light punch-in on each of the outro's hits)
                    k = (t - et) / 12.0
                    od *= 1.0 - 0.07 * math.exp(-k * k)
                oyw, opt = math.radians(outro.get("yaw", 0.0)), math.radians(outro.get("pitch", 7.0))
                ax, ay = ax + (ox_[i] - ax) * b, ay + (oy_[i] + 0.15 * oh_[i] - ay) * b
                d, yw, pt, fv = d + (od - d) * b, yw + (oyw - yw) * b, pt + (opt - pt) * b, fov + (ofov - fov) * b
        ex = ax + d * math.cos(pt) * math.sin(yw)
        ey = ay + d * math.sin(pt)
        ez = d * math.cos(pt) * math.cos(yw)
        ey = max(ey, floor_y + 1.2)   # (never under the floor)
        if hit is not None and t >= hit:   # a short shake on the hit
            a = 0.012 * d * math.exp(-(t - hit) / 6.0)
            ex += a * math.sin(t * 2.3)
            ey += a * math.cos(t * 3.1)
        if third is not None and t >= third[1]:
            a = 0.008 * d * math.exp(-(t - third[1]) / 5.0)
            ex += a * math.sin(t * 2.7)
            ey += a * math.cos(t * 3.3)
        for et in end_hits:
            if t >= et:
                a = 0.006 * d * math.exp(-(t - et) / 5.0)
                ex += a * math.sin(t * 2.9)
                ey += a * math.cos(t * 3.7)
        keys.append((t, ex, ey, ez, ax, ay, 0.0, fv))
    return keys


def swap_shift(log, S):
    """The jump of the bodies' canonical place at a stage swap (tick S: the first of the new stage): two stages' origins differ (SSB64's
    Meta Crystal sits ~13 units off the FDs' centre), so every body moves by the same step there. Its mean over the bodies, their own
    motion taken out (dx, dy)."""
    a, b, c = log.ticks.get(S - 2, {}), log.ticks.get(S - 1, {}), log.ticks.get(S, {})
    ds = [((c[p]["x"] - b[p]["x"]) - (b[p]["x"] - a[p]["x"]), (c[p]["lo"] - b[p]["lo"]) - (b[p]["lo"] - a[p]["lo"])) for p in c if p in a and p in b]
    if not ds:
        return 0.0, 0.0
    return sum(d[0] for d in ds) / len(ds), sum(d[1] for d in ds) / len(ds)


def shifted_log(log, S, dx, dy):
    """The log with the ticks before S moved by (dx, dy): one continuous place across a swap's jump, for the camera."""
    import copy
    out = copy.copy(log)
    out.ticks = {t: ({p: dict(d, x=d["x"] + dx, y=d["y"] + dy, lo=d["lo"] + dy, hi=d["hi"] + dy) for p, d in ports.items()} if t < S else ports)
                 for t, ports in log.ticks.items()}
    return out


def shift_keys(keys, pred, dx, dy):
    return [(k[0], k[1] - dx, k[2] - dy, k[3], k[4] - dx, k[5] - dy, k[6], k[7]) if pred(k[0]) else k for k in keys]


def write_trailer(path, keys, edits):
    with open(path, "w") as f:
        f.write("# tools/trailer/trailer.py: camera keys (World tick, eye, look-at, fov; canonical units) and edits\n")
        for k in keys:
            f.write("cam %d %.3f %.3f %.3f %.3f %.3f %.3f %.2f\n" % k)
        for e in edits:
            f.write(e + "\n")


# --- the outputs ----------------------------------------------------------------------------------------------------


def ffmpeg(args):
    p = subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-y"] + args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if p.returncode != 0:
        raise RuntimeError("ffmpeg: " + p.stdout[-800:])


def trim_wav(full, out, log, t0, t1):
    s0 = (log.session[t0] - 1) * AU_PER_TICK
    s1 = log.session[t1] * AU_PER_TICK
    ffmpeg(["-i", full, "-af", f"atrim=start_sample={s0}:end_sample={s1},asetpts=N/SR/TB", "-c:a", "pcm_s24le", out])


def contact_sheet(video, out, nframes):
    step = max(1, nframes // 12)
    ffmpeg(["-i", video, "-vf", f"select='not(mod(n\\,{step}))',scale=480:270,tile=4x3:padding=4:color=black", "-frames:v", "1", "-q:v", "3", out])


def thumb(video, out, at_s):
    ffmpeg(["-ss", f"{at_s:.3f}", "-i", video, "-frames:v", "1", "-vf", "scale=480:270", "-q:v", "3", out])


def dissolve(old, new, out, start_frame, frames, enc):
    """old's picture fading into new's over `frames` frames from start_frame (both of the same ticks and camera)."""
    t0 = start_frame / 60.0
    d = frames / 60.0
    expr = f"A*(1-clip((T-{t0:.4f})/{d:.4f},0,1))+B*clip((T-{t0:.4f})/{d:.4f},0,1)"
    ffmpeg(["-i", old, "-i", new, "-filter_complex", f"[0:v]format=gbrp10le[a];[1:v]format=gbrp10le[b];[a][b]blend=all_expr='{expr}'"]
           + enc.split() + [out])


def grade(video, out, f0, f1, fade, enc):
    """The trailer's Witch Time look (not the game's: the engine draws no screen effect for it): frames f0..f1 of the video desaturated,
    darkened and pushed to violet, eased in and out over `fade` frames."""
    a, b, d = f0 / 60.0, f1 / 60.0, max(1, fade) / 60.0
    k = f"clip((T-{a:.4f})/{d:.4f},0,1)*clip(({b:.4f}-T)/{d:.4f},0,1)"
    ffmpeg(["-i", video, "-filter_complex", "[0:v]format=gbrp10le,split[a][b];[b]eq=saturation=0.55:brightness=-0.06:contrast=1.08,"
            "colorbalance=rs=0.10:gs=-0.06:bs=0.22:rm=0.06:gm=-0.04:bm=0.14[g];" f"[a][g]blend=all_expr='A*(1-{k})+B*{k}'"] + enc.split() + [out])


# --- the shot kinds -------------------------------------------------------------------------------------------------


def base_run(spec, b, players, seed):
    games = sorted({p.split(":")[0] for p in players} | {stage_split(b.get("stage", spec.get("stage")))[0]}
                   | ({stage_split(b["transition"]["to"])[0]} if b.get("transition") else set()))
    return dict(players=players, seed=seed, stage=b.get("stage", spec.get("stage")), games=",".join(games), cpus=b.get("cpus", []),
                cpu_level=b.get("cpu_level", spec.get("cpu_level", 9)), stocks=b.get("stocks", spec.get("stocks", 4)), cycle=None)


def name_of(players):
    return "_vs_".join(p.split(":")[0][:3] + "-" + p.split(":")[1] for p in players)


def render_clip(ctx, run, log, t0, t1, keys, edits, base, slow=None, extra_env=None):
    """The render pass: base.mp4/.mov, base.wav, base_sheet.jpg. Returns the files."""
    tr = os.path.join(ctx.scratch, os.path.basename(base) + ".trailer")
    write_trailer(tr, keys, edits)
    vid = base + ctx.ext
    full = os.path.join(ctx.scratch, os.path.basename(base) + "_full.wav")
    env = {"SM_FRAMES_ENC": ctx.enc}
    if ctx.audio_only:   # (the frames still drawn, for the pan's framing, and thrown away)
        if slow:
            return {}
        vid = os.path.join(ctx.scratch, "discard.mp4")
        env["SM_FRAMES_ENC"] = "-f null"
    if slow:
        env["SM_FRAMES_SLOW"] = "%d:%d:%d" % slow
    if extra_env:
        env.update(extra_env)
    rlog = os.path.join(ctx.scratch, os.path.basename(base) + "_render.log")
    cmd = app_cmd(ctx, run, t1 + 32 + (log.session[log.first] - log.first if log.session else 30), os.path.basename(base), log=rlog, trailer=tr,
                  frames=(vid, t0, t1), wav=None if slow else full)
    if ctx.dry:
        print("  (dry)", " ".join(cmd))
        return None
    run_app(ctx, cmd, env_for(ctx, env), "render " + os.path.basename(base))
    rl = Log(rlog)
    # the render must be the logging pass's match
    for t in (t0, (t0 + t1) // 2, t1):
        a, b = log.ticks.get(t, {}), rl.ticks.get(t, {})
        for p in a:
            if p in b and (abs(a[p]["x"] - b[p]["x"]) > 0.01 or abs(a[p]["pct"] - b[p]["pct"]) > 0.01):
                print(f"  WARNING: {os.path.basename(base)}: the render's match differs from the logging pass's at tick {t} (P{p + 1})")
                break
    if ctx.audio_only:
        if not os.path.exists(full):
            return {}
        trim_wav(full, base + ctx.audio_suffix + ".wav", rl, t0, t1)
        os.remove(full)
        return {"wav": base + ctx.audio_suffix + ".wav"}
    files = {"video": vid}
    nframes = (t1 - t0 + 1) * (1 if not slow else 1) + ((slow[1] - slow[0] + 1) * (slow[2] - 1) if slow else 0)
    if not slow and os.path.exists(full):
        trim_wav(full, base + ".wav", rl, t0, t1)
        files["wav"] = base + ".wav"
        os.remove(full)
    contact_sheet(vid, base + "_sheet.jpg", nframes)
    files["sheet"] = base + "_sheet.jpg"
    return files


def go_probe(ctx, run, cache):
    key = (run["games"], run["stage"], tuple(run["players"]))
    if key in cache:
        return cache[key]
    lg = os.path.join(ctx.scratch, "go_probe.log")
    if ctx.dry:
        cache[key] = 85
        return 85
    run_app(ctx, app_cmd(ctx, run, GO_PROBE_TICKS, "go_probe", log=lg, window="320x180"), env_for(ctx), "GO probe")
    go = Log(lg).go
    cache[key] = go
    return go


def batch_cpu(ctx, spec, b, rng, clips_out, limit):
    """CPU matches: each matchup x seed logged, its best exchanges cut out, each clip under its own camera."""
    styles = b.get("cameras", STYLES)
    n_per = b.get("clips", 2)
    lmin, lmax = b.get("length", [180, 480])
    si = 0
    for mi, mu in enumerate(b["matchups"]):
        for seed in b.get("seeds", [1]):
            if limit and len(clips_out) >= limit:
                return
            run = base_run(spec, b, list(mu), seed)
            run["cpus"] = list(range(1, len(mu) + 1))
            tag = f"{name_of(mu)}_s{seed}"
            lg = os.path.join(ctx.scratch, tag + ".log")
            if ctx.dry:
                print("  (dry)", " ".join(app_cmd(ctx, run, b.get("search", 5400), tag, log=lg)))
                continue
            run_app(ctx, app_cmd(ctx, run, b.get("search", 5400), tag, log=lg, window="320x180"), env_for(ctx), "log " + tag)
            log = Log(lg)
            ev = log.events()
            picks = pick_clips(log, ev, n_per, lmin, lmax, rng)
            if not picks:
                print(f"  {tag}: no exchange worth a clip")
                continue
            for ci, (sc, t0, t1, anchor) in enumerate(picks):
                if limit and len(clips_out) >= limit:
                    return
                style = styles[si % len(styles)]
                si += 1
                hits = [e for e in ev if t0 <= e["t"] <= t1]
                big = max(hits, key=lambda e: (e["kind"] == "ko", e["dmg"])) if hits else None
                focus = big["attacker"] if style == "hero" and big and big["attacker"] >= 0 else None
                keys = camera_path(log, t0, t1, style, rng, focus=focus, hit=big["t"] if big else None)
                kos = sum(1 for e in hits if e["kind"] == "ko")
                nm = f"{spec['prefix']}_{len(clips_out) + 1:02d}_{tag}_{style}"
                base = os.path.join(ctx.out, nm)
                print(f"  {nm}: ticks {t0}..{t1} ({(t1 - t0 + 1) / 60:.1f} s), {len(hits) - kos} hits, {kos} KOs, score {sc:.0f}", flush=True)
                files = render_clip(ctx, run, log, t0, t1, keys, [], base)
                if files or (ctx.audio_only and files is not None):
                    clips_out.append(dict(name=nm, files=files, what=f"{' vs '.join(mu)} (CPU lv{run['cpu_level']}, seed {seed}) on {run['stage']}",
                                          camera=style, ticks=[t0, t1], hits=len(hits) - kos, kos=kos, score=round(sc, 1),
                                          dmg=round(sum(e["dmg"] for e in hits), 1)))


def to_world(lines, go):
    """Edit lines with ticks from GO ('place 200 ...') -> World ticks."""
    out = []
    for ln in lines:
        v = ln.split()
        if not v or v[0].startswith("#"):
            continue
        if v[0] in ("place", "param"):
            v[1] = str(int(v[1]) + go)
        elif v[0] == "percent":
            v[3] = str(int(v[3]) + go)
        elif v[0] == "shade" or (v[0] == "hide" and len(v) >= 4):
            v[2], v[3] = str(int(v[2]) + go), str(int(v[3]) + go)
        out.append(" ".join(v))
    return out


def rename_files(files, base, ctx):
    """A render's files moved to base's names (the WAV alone with --audio-only)."""
    if not files:
        return files
    out = {}
    for k, f in files.items():
        dst = {"video": base + ctx.ext, "sheet": base + "_sheet.jpg",
               "wav": base + (ctx.audio_suffix if ctx.audio_only else "") + ".wav"}[k]
        os.replace(f, dst)
        out[k] = dst
    return out


def join_pieces(ctx, fa, fb, base, nframes):
    """A splice's two pieces one after the other (the video streams copied, the WAVs joined): base.mp4 / .wav / _sheet.jpg."""
    out = {}
    if fa.get("video") and fb.get("video"):
        lst = os.path.join(ctx.scratch, os.path.basename(base) + ".concat")
        with open(lst, "w") as f:
            f.write(f"file '{fa['video']}'\nfile '{fb['video']}'\n")
        ffmpeg(["-f", "concat", "-safe", "0", "-i", lst, "-c", "copy"] + (["-tag:v", "hvc1"] if "hvc1" in ctx.enc else []) + [base + ctx.ext])
        out["video"] = base + ctx.ext
    if fa.get("wav") and fb.get("wav"):
        wav = base + (ctx.audio_suffix if ctx.audio_only else "") + ".wav"
        ffmpeg(["-i", fa["wav"], "-i", fb["wav"], "-filter_complex", "[0:a][1:a]concat=n=2:v=0:a=1", "-c:a", "pcm_s24le", wav])
        out["wav"] = wav
    if out.get("video"):
        contact_sheet(out["video"], base + "_sheet.jpg", nframes)
        out["sheet"] = base + "_sheet.jpg"
    for f in list(fa.values()) + list(fb.values()):
        if f and os.path.exists(f) and f not in out.values():
            os.remove(f)
    return out


def batch_script(ctx, spec, b, rng, clips_out, limit, go_cache):
    """Scripted events: pads ($SM_DEMO_SCRIPT lines, ticks from GO), edits (place / percent / shade), the clip around
    the first hit of `hit.attacker` on `hit.victim` (1-based ports) after `hit.after`, a stage transition at that hit."""
    styles = b.get("cameras", STYLES)
    trans = b.get("transition")
    tstyles = trans.get("styles", ["cut"]) if trans else [None]
    variants = b.get("variants", [{}])
    vi = 0
    for var in variants:
        players = var.get("players", b.get("players"))
        pads = var.get("pads", b.get("pads", ""))
        edits = var.get("edits", b.get("edits", ""))
        hitspec = dict(b.get("hit", {}))
        hitspec.update(var.get("hit", {}))
        label = var.get("label", b.get("name", "script"))
        for seed in var.get("seeds", b.get("seeds", [1])):
            run = base_run(spec, b, list(players), seed)
            run["cpus"] = var.get("cpus", b.get("cpus", []))
            go = go_probe(ctx, run, go_cache)
            pad_path = os.path.join(ctx.scratch, f"{label}_s{seed}.pads")
            with open(pad_path, "w") as f:
                f.write(pads.strip() + "\n")
            # park: a fighter kept out of the way until it enters (`park = [{ port, x, y, from, to, every }]`, ticks from GO): placed at
            # (x, y) every `every` ticks (8) from `from` to `to`, so it hangs there (hide it with a `hide` line while it does)
            plines = []
            for pk in var.get("park", b.get("park", [])):
                for t in range(pk.get("from", 100), pk["to"], pk.get("every", 8)):
                    plines.append(f"place {t} {pk['port']} {pk['x']} {pk['y']} {pk.get('facing', 1)}")
            # params: tuned values committed into the World before `params_at` (ticks from GO, default 1), as a param pack names them
            # (`params = { "sm4sh.vl.15.9@bayonetta" = 400 }`: Witch Time's slow, ticks): a trailer-only change of a game's rule, which the
            # clip records (clips.json `params`) and labels (`params_note`, shown before the variant's about)
            prm = dict(b.get("params", {}))
            prm.update(var.get("params", {}))
            pnote = var.get("params_note", b.get("params_note", ""))
            plines += [f"param {var.get('params_at', b.get('params_at', 1))} {k} {v}" for k, v in sorted(prm.items())]
            ed_main = to_world(edits.strip().splitlines(), go)
            ed = ed_main + to_world(plines, go)
            env = {"SM_DEMO_SCRIPT": pad_path}
            search = b.get("search", 900)
            lg = os.path.join(ctx.scratch, f"{label}_s{seed}.log")
            tr0 = os.path.join(ctx.scratch, f"{label}_s{seed}.edits")
            write_trailer(tr0, [], ed)
            if ctx.dry:
                print("  (dry)", " ".join(app_cmd(ctx, run, search, label, log=lg, trailer=tr0)))
                continue
            run_app(ctx, app_cmd(ctx, run, search, label, log=lg, trailer=tr0, window="320x180"), env_for(ctx, env), "log " + label)
            log = Log(lg)
            ev = log.events(exclude={int(e.split()[3 if e.startswith("percent") else 1]) for e in ed_main if e.startswith(("percent", "place"))})
            if ctx.probe and not trans:
                probe_print(log, ev, go, label, seed, ctx.probe)
                continue
            att, vic = hitspec.get("attacker", 1), hitspec.get("victim", 0)
            after = go + hitspec.get("after", 0)
            if hitspec.get("slowed") is not None:
                # the main event a slow's start instead of a hit (`hit = { slowed = PORT, attacker, after }`: the tick Smash 4's Witch Time
                # caught PORT, a fighter of another game, as the log's `xslow` shows it; `attacker` the one who slowed it)
                vic = hitspec["slowed"]
                hit = next((dict(t=t, kind="slow", victim=vic, attacker=att, dmg=0.0, stun=0) for t in range(max(after, log.first + 1), log.last + 1)
                            if log.ticks.get(t, {}).get(vic, {}).get("xslow", 0) > 0 and log.ticks.get(t - 1, {}).get(vic, {}).get("xslow", 0) <= 0), None)
            else:
                hit = next((e for e in ev if e["kind"] == "hit" and e["victim"] == vic and e["attacker"] == att and e["t"] >= after
                            and e["dmg"] >= hitspec.get("min_dmg", 1.0)), None)
            if not hit:
                print(f"  {label} seed {seed}: no hit of P{att + 1} on P{vic + 1} after {hitspec.get('after', 0)} (events: "
                      f"{[(e['t'] - go, e['kind'], e['victim'] + 1, round(e['dmg'], 1)) for e in ev[:8]]})")
                if ctx.probe:
                    probe_print(log, ev, go, label, seed, ctx.probe)
                continue
            H = hit["t"]
            # reveal: a fighter drawn as a dark silhouette until the main event, then itself (`reveal = { port, fade }`: the shade
            # from the clip's start to the event's tick, faded out over `fade` ticks); presentation only, after the logging passes
            rv = var.get("reveal", b.get("reveal"))
            if rv:
                ed = ed + [f"shade {rv['port']} 0 {H} {rv.get('fade', 0)}"]
            pre, post = var.get("window", b.get("window", [-150, 150]))
            placed = [int(e.split()[1]) for e in ed_main if e.startswith("place ")]   # (not a park's)
            # opener: the victim's own launch of a third fighter first, the clip opening on it (`opener = { attacker, victim,
            # after, min_dmg, lead, keep }`: ports 0-based, ticks from GO; the clip starts `lead` ticks before that hit)
            opspec = dict(b.get("opener") or {})
            opspec.update(var.get("opener", {}))
            ohit = None
            if opspec:
                ohit = next((e for e in ev if e["kind"] == "hit" and e["victim"] == opspec.get("victim", 2) and e["attacker"] == opspec.get("attacker", vic)
                             and go + opspec.get("after", 0) <= e["t"] < H and e["dmg"] >= opspec.get("min_dmg", 1.0)), None)
                if not ohit:
                    print(f"  {label} seed {seed}: no opener hit of P{opspec.get('attacker', vic) + 1} on P{opspec.get('victim', 2) + 1} before the hit "
                          f"(events: {[(e['t'] - go, e['kind'], e['victim'] + 1, e['attacker'] + 1, round(e['dmg'], 1)) for e in ev[:10]]})")
                    if ctx.probe:
                        probe_print(log, ev, go, label, seed, ctx.probe)
                    continue
                pre = ohit["t"] - opspec.get("lead", 45) - H
            t0, t1 = max([go + 10, H + pre] + [t + 3 for t in placed if t < H]), H + post   # (never the place's jump)
            cyc_log = log
            if trans:
                at = var.get("transition_at", trans.get("at"))   # (ticks from GO: the swap elsewhere than on the hit, e.g. a counter's trigger)
                S = go + at if at is not None else H
                if at is None and hitspec.get("slowed") is not None:
                    # (a slow's effects are asked on the tick before its first slowed tick, and the swap rebuilds the effects (app/effects.c:
                    # the match's stage changed), dropping every effect asked before the swap's tick: Witch Time's clocks were lost. The swap
                    # on the asking tick keeps them; its frame is the new stage's, one tick before the slow shows)
                    S = H - 1
                if t1 >= go + 2 * (S - go):
                    print(f"  WARNING: {label}: the cycle swaps back at {go + 2 * (S - go)}, inside the clip (its end {t1}): put the swap later after GO")
                run_c = dict(run, cycle=(trans["to"], S - go))
                lg2 = os.path.join(ctx.scratch, f"{label}_s{seed}_cycle.log")
                run_app(ctx, app_cmd(ctx, run_c, max(t1 + 60, search if (b.get("end") or var.get("end")) else 0), label + "_c", log=lg2, trailer=tr0, window="320x180"), env_for(ctx, env), "log+cycle " + label)
                cyc_log = Log(lg2)
                swap = next((t for t in sorted(cyc_log.stage_game) if cyc_log.stage_game[t] != cyc_log.stage_game[cyc_log.first]), None)
                if swap != S:
                    print(f"  {label}: the swap came at {swap}, not at {S}")
            # splice: the clip's frames from `at` (ticks from GO) out of a second run, the same match to that tick with other pads after it
            # (`splice = { at, pads }`): an editor's cut inside one action, e.g. a taunt shortened so the next move still lands in the slow.
            # The camera and the end hits read the first run's log before the cut and the second's from it.
            spl = var.get("splice", b.get("splice"))
            C, cyc_log2, env2, mlog = None, None, None, cyc_log
            if spl:
                C = go + spl["at"]
                pad2 = os.path.join(ctx.scratch, f"{label}_s{seed}_splice.pads")
                with open(pad2, "w") as f:
                    f.write(spl["pads"].strip() + "\n")
                env2 = {"SM_DEMO_SCRIPT": pad2}
                lg3 = os.path.join(ctx.scratch, f"{label}_s{seed}_splice.log")
                rs = run_c if trans else run
                run_app(ctx, app_cmd(ctx, rs, max(t1 + 60, search), label + "_sp", log=lg3, trailer=tr0, window="320x180"), env_for(ctx, env2), "log splice " + label)
                cyc_log2 = Log(lg3)
                for t in (H, C - 1):   # (the two runs the same match up to the cut: every body until the second run's pads part, the victim to the cut)
                    a_, b_ = cyc_log.ticks.get(t, {}), cyc_log2.ticks.get(t, {})
                    ps_ = [vic] if t == C - 1 else list(a_)
                    if any(p in b_ and (abs(a_[p]["x"] - b_[p]["x"]) > 0.01 or abs(a_[p]["y"] - b_[p]["y"]) > 0.01 or abs(a_[p]["pct"] - b_[p]["pct"]) > 0.01) for p in ps_ if p in a_):
                        print(f"  WARNING: {label}: the splice's run differs from the clip's at tick {t - go} after GO")
                import copy
                mlog = copy.copy(cyc_log2)
                mlog.ticks = {t: (cyc_log.ticks.get(t, d) if t < C else d) for t, d in cyc_log2.ticks.items()}
            # (a swap between stages whose origins differ moves every body by one step: the camera follows a log without it, its keys
            # put back by the step before the swap, so the frame jumps with the bodies on the swap's tick and nowhere else)
            shx, shy = swap_shift(mlog, S) if trans else (0.0, 0.0)
            shifted = abs(shx) + abs(shy) > 0.5
            cam_log = shifted_log(mlog, S, shx, shy) if shifted else mlog
            if shifted:
                print(f"  {label}: the swap moves the bodies by ({shx:.1f}, {shy:.1f}); the camera's keys jump with them")
            cev = mlog.events(exclude={int(e.split()[3 if e.startswith("percent") else 1]) for e in ed_main if e.startswith(("percent", "place"))}) if trans or spl else ev
            if ctx.probe:
                probe_print(mlog, cev, go, label, seed, ctx.probe)
                continue
            # the outro: after the hit, the camera out to a wide match view while more fighters come at the attacker, the clip ending
            # `post` ticks after the last of `end`'s hits (`outro = { ports, at, ease, ... }`, `end = { hits = [{ attacker, victim,
            # after, min_dmg }], post }`: ports 0-based, `after` ticks from the main hit)
            outro = dict(b.get("outro") or {})
            outro.update(var.get("outro", {}))
            endspec = dict(b.get("end") or {})
            endspec.update(var.get("end", {}))
            end_ticks = []
            if endspec.get("hits"):
                for eh in endspec["hits"]:
                    e2 = next((e for e in cev if e["kind"] == "hit" and e["victim"] == eh["victim"] and e["attacker"] == eh.get("attacker", att)
                               and e["t"] >= H + eh.get("after", 1) and e["dmg"] >= eh.get("min_dmg", 1.0)), None)
                    if not e2:
                        print(f"  {label} seed {seed}: no end hit of P{eh.get('attacker', att) + 1} on P{eh['victim'] + 1} after the main hit + "
                              f"{eh.get('after', 1)} (events after it: {[(e['t'] - H, e['kind'], e['victim'] + 1, e['attacker'] + 1, round(e['dmg'], 1)) for e in cev if e['t'] > H][:12]})")
                        continue
                    end_ticks.append(e2["t"])
                if end_ticks:
                    t1 = max(end_ticks) + endspec.get("post", 10)
                    if trans and t1 >= go + 2 * (S - go):
                        print(f"  WARNING: {label}: the cycle swaps back at {go + 2 * (S - go)}, inside the clip (its end {t1})")
                elif endspec.get("required", True):
                    continue
            per_var = var.get("cameras_n", b.get("cameras_n", 1))
            # steal: the look-at taken by the attacker at the hit (`steal = true` or `{ ticks = 12, also = [0] }`: the hand-off's
            # ticks, and further hand-offs each rendered once more on the variant's first transition style; 0 is a snap)
            st = var.get("steal", b.get("steal"))
            st = {"ticks": 12} if st is True else dict(st) if isinstance(st, dict) else None
            runs = [(ts, st["ticks"] if st else None) for _ in range(per_var) for ts in var.get("styles", tstyles)]
            if st:
                runs += [(var.get("styles", tstyles)[0], n) for n in st.get("also", [])]
            for ts, stn in runs:
                if limit and len(clips_out) >= limit:
                    return
                style = styles[vi % len(styles)]
                vi += 1
                fv = var.get("focus", b.get("focus"))   # (a port the camera favours; "hero" favours the victim)
                solo = var.get("solo", b.get("solo"))
                side = -cyc_log.ticks.get(H - 30, {}).get(vic, {}).get("facing", 1) if solo else None   # (solo: the camera on the attacker's side: it comes in from the frame's edge)
                oports = [p for p in outro.get("ports", []) if p != att]
                keys = camera_path(cam_log, t0, t1, style, rng, focus=fv if fv is not None else vic if style == "hero" else None, hit=H,
                                   solo=(vic, H) if solo else None, side=side, steal=(att, H, stn, st.get("keep", 0.0)) if stn is not None else None,
                                   third=(ohit["victim"], ohit["t"], opspec.get("keep", 10)) if ohit else None,
                                   since=max([t + 1 for t in placed if t < H], default=None),
                                   ports=[p for p in sorted(cyc_log.ticks.get(H, {})) if p not in oports or (ohit and p == ohit["victim"])] if outro else None,
                                   outro=dict(outro, ports=[att] + oports, **{"from": H + outro.get("at", 16)}) if outro else None,
                                   end_hits=end_ticks)
                if shifted:
                    keys = shift_keys(keys, lambda t: t < S, shx, shy)
                nm = (f"{b.get('prefix', spec['prefix'])}_{len(clips_out) + 1:02d}_{label}_s{seed}_{style}" + (f"_{ts}" if ts else "")
                      + ("" if stn is None else "_snap" if stn <= 0 else f"_steal{stn}"))
                base = os.path.join(ctx.out, nm)
                xs_end = [mlog.ticks.get(t, {}).get(vic, {}).get("xslow", 0) for t in end_ticks]
                print(f"  {nm}: hit at {H - go} after GO ({hit['dmg']:.1f}%)" + (f", opener at {ohit['t'] - go} ({ohit['dmg']:.1f}%)" if ohit else "")
                      + (f", end hits at {[t - H for t in end_ticks]} after it" if end_ticks else "")
                      + (f" (P{vic + 1}'s slow left there: {xs_end})" if hit["kind"] == "slow" and end_ticks else "")
                      + (f", spliced at {C - H} after it" if C else "") + f", ticks {t0}..{t1}", flush=True)
                graded = bool(ts) and ts.endswith("_grade")   # (any style + `_grade`: the trailer's own Witch Time colour grade over the slow)
                bst = ts[:-len("_grade")] if graded else ts

                def piece(p0, p1, plog, penv, pbase, first):
                    """frames p0..p1 in the style bst (no grade): pbase.mp4 / .wav / _sheet.jpg (the WAV alone with --audio-only). first:
                    the piece that holds the swap (a dissolve's blend; later pieces are the new stage's run's frames)."""
                    if bst is None:
                        return render_clip(ctx, run, plog, p0, p1, keys, ed, pbase, extra_env=penv)
                    if bst in ("cut", "hex"):
                        return render_clip(ctx, run_c, plog, p0, p1, keys, ed, pbase, extra_env=dict(penv, SM_CYCLE_WIPE="0" if bst == "cut" else "36"))
                    if bst in ("cut_slow", "hex_slow"):   # (slow motion around the hit: `slowmo = [from, to, frames per tick]`, ticks from the hit; no WAV)
                        sm = trans.get("slowmo", [-6, 24, 4])
                        return render_clip(ctx, run_c, plog, p0, p1, keys, ed, pbase, slow=(H + sm[0], H + sm[1], sm[2]),
                                           extra_env=dict(penv, SM_CYCLE_WIPE="0" if bst == "cut_slow" else "36"))
                    if ctx.audio_only or not first:   # dissolve: its WAV is the new stage's run's (the cut's), and so are its frames after the blend
                        f = render_clip(ctx, run_c, plog, p0, p1, keys, ed, pbase + "_new", extra_env=dict(penv, SM_CYCLE_WIPE="0"))
                        return rename_files(f, pbase, ctx)
                    # dissolve: the match on the old stage and the cut, blended from the hit
                    a = render_clip(ctx, run, log, p0, p1, keys if not shifted else shift_keys(keys, lambda t: t >= S, -shx, -shy), ed,
                                    pbase + "_old", extra_env=penv)
                    c = render_clip(ctx, run_c, plog, p0, p1, keys, ed, pbase + "_new", extra_env=dict(penv, SM_CYCLE_WIPE="0"))
                    if not a or not c:
                        return None
                    dissolve(a["video"], c["video"], pbase + ctx.ext, S - p0, trans.get("dissolve", 18), ctx.enc)
                    f = {"video": pbase + ctx.ext, "wav": pbase + ".wav", "sheet": pbase + "_sheet.jpg"}
                    os.replace(c["wav"], pbase + ".wav")
                    contact_sheet(pbase + ctx.ext, f["sheet"], p1 - p0 + 1)
                    for g in (a["video"], a.get("wav"), a["sheet"], c["video"], c["sheet"]):
                        if g and os.path.exists(g):
                            os.remove(g)
                    return f

                pb = base + "_plain" if graded else base
                if C:
                    fa = piece(t0, C - 1, cyc_log, env, pb + "_a", True)
                    fb = piece(C, t1, cyc_log2, env2, pb + "_b", False) if fa is not None else None
                    files = join_pieces(ctx, fa, fb, pb, t1 - t0 + 1) if fa is not None and fb is not None else None
                else:
                    files = piece(t0, t1, cyc_log, env, pb, True)
                if graded and files:
                    if ctx.audio_only:   # (the plain render's WAV is the clip's)
                        files = rename_files(files, base, ctx)
                    else:
                        gr = dict(var.get("grade", b.get("grade", {})))
                        n = cyc_log.ticks.get(H, {}).get(vic, {}).get("xslow", 0) or gr.get("ticks", 180)
                        grade(files["video"], base + ctx.ext, H - t0, min(t1, H + n) - t0, gr.get("fade", 8), ctx.enc)
                        os.remove(files["video"])
                        os.replace(files["wav"], base + ".wav") if files.get("wav") else None
                        os.remove(files["sheet"])
                        files = {"video": base + ctx.ext, "sheet": base + "_sheet.jpg", **({"wav": base + ".wav"} if files.get("wav") else {})}
                        contact_sheet(files["video"], files["sheet"], t1 - t0 + 1)
                if files or (ctx.audio_only and files is not None):
                    clips_out.append(dict(name=nm, files=files, what=f"{label}: {' vs '.join(players)} on {run['stage']}"
                                          + (f" -> {trans['to']} ({ts})" if ts else ""), camera=style
                                          + ("" if stn is None else f", the look-at stolen by P{att + 1} at the hit"
                                             + (" (a snap)" if stn <= 0 else f" over {stn} ticks")), ticks=[t0, t1], hit=H,
                                          hit_dmg=round(hit["dmg"], 1), **({"opener": ohit["t"], "opener_dmg": round(ohit["dmg"], 1)} if ohit else {}),
                                          **({"end_hits": [t - H for t in end_ticks]} if end_ticks else {}),
                                          **({"params": prm} if prm else {}), **({"note": pnote} if pnote else {}),
                                          **({"about": var["about"]} if var.get("about") else {})))
    return


def probe_print(log, ev, go, label, seed, every):
    """--probe: the logging pass's events and a timeline (ticks from GO) instead of renders, for timing a script."""
    print(f"  {label} seed {seed}: GO at World tick {go}; events (tick from GO, kind, victim, attacker, damage, hitstun):")
    for e in ev:
        print(f"    {e['t'] - go:5d} {e['kind']:3s} P{e['victim'] + 1} <- P{e['attacker'] + 1} {e['dmg']:5.1f} {e['stun']}")
    for t in range(log.first + 1, log.last + 1):   # (another game's slow starting on a body: Witch Time on a fighter of another game)
        for p, d in log.ticks.get(t, {}).items():
            if d.get("xslow", 0) > 0 and log.ticks.get(t - 1, {}).get(p, {}).get("xslow", 0) <= 0:
                print(f"    {t - go:5d} slow P{p + 1} for {d['xslow']} ticks")
    hits = [e["t"] for e in ev]
    for t in range(log.first, log.last + 1):
        if (t - go) % every and not any(abs(t - h) <= 1 for h in hits):
            continue
        if t < go:
            continue
        cur = log.ticks.get(t, {})
        print(f"    {t - go:5d} " + "  ".join(f"P{p + 1} x{d['x']:7.1f} y{d['y']:6.1f} {d['pct']:5.1f}% s{d['state']:<4d}{'a' if d['air'] else 'g'}"
                                       f"{'f+' if d['facing'] > 0 else 'f-'}" + (f" w{d['xslow']}" if d.get("xslow") else "") for p, d in sorted(cur.items())))


def write_index(outdir, spec, clips):
    rows = []
    for c in clips:
        f = c["files"]
        rel = lambda p: html.escape(os.path.basename(p))
        extra = ", ".join(f"{k} {v}" for k, v in c.items() if k in ("hits", "kos", "dmg", "score", "hit_dmg", "opener_dmg"))
        rows.append(f"<tr><td><a href='{rel(f['video'])}'><img src='{rel(f['sheet'])}' width='480'></a></td><td><b>{html.escape(c['name'])}</b><br>"
                    f"{html.escape(c['what'])}<br>" + (f"<b>{html.escape(c['note'])}</b> ({html.escape(', '.join(f'{k} = {v}' for k, v in c.get('params', {}).items()))})<br>" if c.get("note") else "")
                    + (f"{html.escape(c['about'])}<br>" if c.get("about") else "") + f"camera: {html.escape(c['camera'])}; World ticks {c['ticks'][0]}..{c['ticks'][1]} "
                    f"({(c['ticks'][1] - c['ticks'][0] + 1) / 60:.1f} s){'; ' + html.escape(extra) if extra else ''}<br>"
                    f"<a href='{rel(f['video'])}'>video</a>" + (f" · <a href='{rel(f['wav'])}'>audio</a>" if f.get("wav") else "") + "</td></tr>")
    page = (f"<!DOCTYPE html><html><head><meta charset='utf-8'><title>{html.escape(spec.get('title', spec['prefix']))}</title>"
            "<style>body{font-family:-apple-system,sans-serif;background:#111;color:#ddd}td{vertical-align:top;padding:6px}a{color:#8cf}</style></head><body>"
            f"<h1>{html.escape(spec.get('title', spec['prefix']))}</h1><p>{html.escape(spec.get('about', ''))}</p><p>{len(clips)} clips. "
            "Video: 1920x1080, 60 fps; each clip's game audio is the WAV of the same name. The contact sheet is 12 frames of the clip.</p>"
            "<table>" + "\n".join(rows) + "</table></body></html>\n")
    with open(os.path.join(outdir, "index.html"), "w") as f:
        f.write(page)
    with open(os.path.join(outdir, "clips.json"), "w") as f:
        json.dump(clips, f, indent=1)


def audio_check(outdir, clips, only):
    """--audio-only: each clip against the shot's clips.json (the same name, ticks, hit, opener and end hits): a clip that differs
    (another match than the one the video shows) loses its new WAV."""
    path = os.path.join(outdir, "clips.json")
    old = {}
    if os.path.exists(path):
        with open(path) as f:
            old = {c["name"]: c for c in json.load(f) if not only or c.get("batch") in only}
    keys = ("ticks", "hit", "opener", "end_hits")
    ok, bad = 0, 0
    for c in clips:
        o = old.pop(c["name"], None)
        diff = "not in clips.json" if o is None else ", ".join(f"{k} {o.get(k)} -> {c.get(k)}" for k in keys if o.get(k) != c.get(k))
        wav = c["files"].get("wav")
        if diff:
            bad += 1
            print(f"  MISMATCH {c['name']}: {diff}" + ("; its WAV removed" if wav else ""))
            if wav and os.path.exists(wav):
                os.remove(wav)
        else:
            ok += 1
            print(f"  ok {c['name']}: ticks {c['ticks'][0]}..{c['ticks'][1]}" + ("" if wav else " (no audio: slow motion)"))
    for n in old:
        bad += 1
        print(f"  MISSING {n}: in clips.json, not picked by this run")
    print(f"{outdir}: {ok} clips as clips.json has them, {bad} not", flush=True)


def write_root_index(root):
    shots = sorted(d for d in os.listdir(root) if os.path.isfile(os.path.join(root, d, "index.html")))
    items = "".join(f"<li><a href='{html.escape(d)}/index.html'>{html.escape(d)}</a></li>" for d in shots)
    with open(os.path.join(root, "index.html"), "w") as f:
        f.write("<!DOCTYPE html><html><head><meta charset='utf-8'><title>Trailer shots</title></head><body><h1>Trailer shots</h1><ul>"
                + items + "</ul></body></html>\n")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("specs", nargs="+")
    ap.add_argument("--out", default=DEF_OUT, help="the shots' root folder (default $SM_CACHE_DIR/TRAILER)")
    ap.add_argument("--app", default=DEF_APP)
    ap.add_argument("--scratch", default=None, help="the runs' scratch folder (default: the system's temp)")
    ap.add_argument("--only", default="", help="only the batches of these names")
    ap.add_argument("--limit", type=int, default=0, help="at most N clips per shot")
    ap.add_argument("--dry", action="store_true", help="print the runs, render nothing")
    ap.add_argument("--keep", action="store_true", help="keep the scratch folder")
    ap.add_argument("--probe", type=int, default=0, metavar="N",
                    help="scripted batches: run the logging pass only and print its events and every Nth tick (from GO) of the bodies")
    ap.add_argument("--audio-only", action="store_true",
                    help="the clips' WAVs again (CLIP_audio.wav, CLIP_nomusic.wav with --no-music), no video: the same runs, checked against the shot's clips.json")
    ap.add_argument("--no-music", action="store_true", help="the games' music streams muted, the stage's sounds on the music bus kept")
    ap.add_argument("--shot-dir", default=None, help="the shot's folder itself (one spec; instead of --out's ROOT/out)")
    ap.add_argument("-v", "--verbose", action="store_true")
    args = ap.parse_args()
    only = {s for s in args.only.split(",") if s}
    for sp in args.specs:
        with open(sp, "rb") as f:
            spec = tomllib.load(f)
        spec.setdefault("prefix", os.path.splitext(os.path.basename(sp))[0])
        outdir = args.shot_dir or os.path.join(args.out, spec.get("out", spec["prefix"]))
        os.makedirs(outdir, exist_ok=True)
        ctx = Ctx(args, spec, outdir)
        rng = random.Random(spec.get("seed", 1))
        print(f"{sp} -> {outdir}", flush=True)
        clips = []
        old = os.path.join(outdir, "clips.json")
        if only and os.path.exists(old):   # (a partial run keeps the other batches' clips in the index)
            with open(old) as f:
                clips = [c for c in json.load(f) if c.get("batch") not in only]
        go_cache = {}
        for b in spec.get("batch", []):
            if only and b.get("name") not in only:
                continue
            n0 = len(clips)
            if b.get("kind", "cpu") == "cpu":
                batch_cpu(ctx, spec, b, rng, clips, args.limit)
            else:
                batch_script(ctx, spec, b, rng, clips, args.limit, go_cache)
            for c in clips[n0:]:
                c["batch"] = b.get("name", "")
        if args.audio_only and not args.dry and not args.probe:
            audio_check(outdir, clips, only)
        elif not args.dry and not args.probe:
            # (a batch rendered alone into its own folder, `--only NAME --shot-dir DIR`, titles the page with its own `title` / `about`)
            sel = [b for b in spec.get("batch", []) if b.get("name") in only and b.get("title")] if only else []
            write_index(outdir, dict(spec, title=sel[0]["title"], about=sel[0].get("about", spec.get("about", ""))) if sel else spec, clips)
            write_root_index(args.out)
        if not args.keep:
            shutil.rmtree(ctx.scratch, ignore_errors=True)
        else:
            print("scratch kept:", ctx.scratch)


if __name__ == "__main__":
    main()
