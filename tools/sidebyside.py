#!/usr/bin/env python3
"""sidebyside.py: the game's frame and ours of the same trace tick, with the game's camera: game | ours | difference.

    tools/sidebyside.py --game ultimate --scenario sp_pikachu_ground --tick 778 -o out.png
    tools/sidebyside.py --game sm4sh --scenario sp_mario_n_hit --ticks 400-412 --crop 600,200,900,500 -o strip.png
    options: [--no-fx | --fx-only] [--crop X,Y,W,H] [--every N] [--offset X,Y,W,H] [--recapture] [--keep]

Ours is not a replay of the app: the suite's own run of the scenario (tools/suite.sh with SUITE_ONLY, the same simulator, options,
inputs and trace start) streams its World every tick (sm_harness --world-feed, engine/core/sm_worldfeed.h) and the app draws those
states ($SM_WORLD_FEED), so our frame of tick N is the state the suite compares with the game's trace line N. The camera is the
game's own for that tick, read from the capture ($SM_MATCH_CAMERA_FILE replaces our match camera for the frame):
  ultimate  Eden --headless --gpu --shots (the plugin holds every tick of the window while the screen is saved) + its draw log's CAM
            block (the scene constants' camera) and scene clock; the camera of trace tick T is the frame whose clock reads T - 1
  sm4sh     Cemu's draw log (CEMU_DRAWLOG_*: TV frames + every draw's uniforms) from the probe's shottrigger; the camera is the
            perspective view-projection of the vertex uniform blocks; a frame's tick is the newest tick the probe stamped before the
            frame was presented, less the GPU's lag (S4_DRAW_LAG), corrected where the fighters' and items' traced (x, y) among its
            uniform words name one tick (Cemu under load runs two ticks in some TV frames: a tick without its own frame takes the
            nearest; frames placed by time alone are marked "~")
  melee     Dolphin run_probe --frames (each frame paired with its tick by the probe), the trace's "camera" (eye, interest, fov)
  brawl     Dolphin run_probe --frames (the first frame presented once the tick is reached) and BRAWL_PROBE_CAM's camera rows
  ssb64     mupen64plus m64probe --offscreen --frames (no window; each frame paired with its tick by the probe), cropped to the
            game's viewport, and the trace's "camera"; $SIDEBYSIDE_N64_SCALE=3 captures at 1920x1440 (m64probe --frames-size)
The emulator side is cached under $SM_CACHE_DIR/sidebyside/<game>/<scenario>/ (game_<T>.png, cam.txt): a second call for the same
ticks runs no emulator (--recapture runs it again). Game frames are the user's game's pictures: they stay in the cache, never in the
repo. Ours and the sheets go to /tmp/smashengine/sidebyside/ unless -o says where.
--no-fx draws ours without effects ($SM_NO_FX); --fx-only shows ours' effects alone (ours with effects where it differs from
ours without, black elsewhere). --offset X,Y,W,H measures where that box of the game's frame (a fixed stage or fighter point) lies
in ours (ImageMagick's subimage search, +-40 px): the framing's pixel offset. docs/porting/sidebyside.md.
$SIDEBYSIDE_DOLPHIN_SCALE=2 (Melee, Brawl): Dolphin draws at twice its internal resolution (1280x960), for small details such as a face;
the cached frames keep the size they were captured at (--recapture to change it).

Needs build/<game>sim and build-fe/smashengine of this checkout (the same build: the feed checks the World's layout), SM_TRACES,
the game images as the suite reads them, ImageMagick (magick). Headless: no window; emulators muted, dummy audio.
"""
import argparse
import json
import math
import os
import re
import shutil
import struct
import subprocess
import sys
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CACHE = os.path.join(os.path.expandvars("$SM_CACHE_DIR"), "sidebyside")
TMP = os.environ.get("SM_SIDEBYSIDE_TMP", "/tmp/smashengine/sidebyside")   # (parallel agents: each its own folder, the work folders are named by tick range)
OWN_CAMERA = False   # --own-camera
ENV = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_AUDIODRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", QT_QPA_PLATFORM="offscreen")
ENV.setdefault("SMDEV_OUT", os.path.join(TMP, "smdev_%08x" % (zlib.crc32(ROOT.encode()))))   # (the probes' module builds: this checkout's own folder (a worktree's cmake cache names its source), not the shared /tmp/smashengine/dev)


def log(*a):
    print("sidebyside:", *a, flush=True)


def run(cmd, out=None, env=None, timeout=1800, cwd=ROOT):
    with open(out, "w") if out else open(os.devnull, "w") as f:
        return subprocess.run(cmd, stdout=f, stderr=subprocess.STDOUT, env=env or ENV, timeout=timeout, cwd=cwd).returncode


def ranges(ticks, gap=1):
    """[776, 777, 778, 900] -> [(776, 778), (900, 900)]"""
    out = []
    for t in sorted(set(ticks)):
        if out and t <= out[-1][1] + gap:
            out[-1][1] = t
        else:
            out.append([t, t])
    return [tuple(r) for r in out]


def parse_ticks(a):
    ts = []
    for part in (a.ticks or str(a.tick)).split(","):
        if "-" in part:
            lo, hi = (int(x) for x in part.split("-"))
            ts += list(range(lo, hi + 1, a.every))
        else:
            ts.append(int(part))
    return sorted(set(ts))


def scenario_head(path):
    h = {"fighters": [], "stage": None}
    for l in open(path):
        p = l.split()
        if not p or p[0].startswith("#"):
            continue
        if p[0] == "fighters":
            h["fighters"] = p[1:]
        elif p[0] == "stage":
            h["stage"] = p[1]
        elif re.match(r"^\d+$", p[0]):
            break
    return h


def camline(eye, at, fov):
    return "%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f" % (eye[0], eye[1], eye[2], at[0], at[1], at[2], fov)


def png_size(path):
    with open(path, "rb") as f:
        h = f.read(24)
    return struct.unpack(">II", h[16:24])


# --- the emulator side: game_<T>.png and cam.txt ("T ex,ey,ez,ax,ay,az,fovy") in the scenario's cache folder -----------------

def read_cams(cdir):
    cams = {}
    p = os.path.join(cdir, "cam.txt")
    if os.path.exists(p):
        for l in open(p):
            t, c = l.split()
            cams[int(t)] = c
    return cams


def write_cams(cdir, cams):
    with open(os.path.join(cdir, "cam.txt"), "w") as f:
        for t in sorted(cams):
            f.write("%d %s\n" % (t, cams[t]))


def f32le(h):
    return struct.unpack("<f", struct.pack("<I", int(h, 16)))[0]


def f32be(h):
    return struct.unpack(">f", struct.pack(">I", int(h, 16)))[0]


def capture_ultimate(scn, lo, hi, cdir, work):
    """Eden headless with the real renderer: --shots holds each tick of lo..hi while the screen is saved (tick-exact); the draw log's
    CAM block (vertex constant buffer 3: the camera's world matrix at words 32-47, cot(fov/2) at 53) and K line (the scene clock,
    60 x clk = the tick drawn). The shot taken when the trace reaches line T shows state T - 1 (measured on sp_pikachu_ground: the
    Thunder Jolt's pose and sparks in shot 357 / 358 / 359 equal ours of 356 / 357 / 358, and its clock reads T - 1), so the game
    frame of trace tick T is shot T + 1, and its camera the CAM block of the frame whose clock reads T."""
    shots, dl = os.path.join(work, "shots"), os.path.join(work, "dl.txt")
    env = dict(ENV, EDEN_DRAWLOG=dl, EDEN_DRAWLOG_EVERY="1", EDEN_DRAWLOG_CAM="1", EDEN_DRAWLOG_TFROM=str(lo - 1), EDEN_DRAWLOG_TTO=str(hi + 2))
    rc = run([sys.executable, "probes/switch/run_probe.py", "--headless", "--gpu", "--shots", shots, "--shot-ticks", "%d-%d" % (lo + 1, hi + 1),
              "--shot-ms", "2500", "--ticks", str(hi + 9), scn, os.path.join(work, "g.jsonl")], os.path.join(work, "run.out"), env)
    if rc:
        log("run_probe exit %d (log %s)" % (rc, os.path.join(work, "run.out")))
    frame_cam, frame_tick = {}, {}
    for l in open(dl, errors="replace") if os.path.exists(dl) else []:
        if l.startswith("CAM f="):
            w = [f32le(x) for x in l.split(":", 1)[1].split()]
            f = int(l[6:l.index(":")])
            # (a frame with a reflection pass, Fountain of Dreams' water, draws a mirrored camera below the water too: the highest eye is the scene's)
            if len(w) > 46 and (f not in frame_cam or w[45] > frame_cam[f][45]):
                frame_cam[f] = w
        elif l.startswith("K f="):
            p = l.split()
            frame_tick[int(p[1][2:])] = round(float(p[2][4:]) * 60.0)
    cams = read_cams(cdir)
    for f, t in frame_tick.items():
        w = frame_cam.get(f)
        if not w:
            continue
        eye, back = w[44:47], w[40:43]
        cams[t] = camline(eye, [eye[i] - 10.0 * back[i] for i in range(3)], 2.0 * math.degrees(math.atan(1.0 / w[53])))
    write_cams(cdir, cams)
    got = []
    for t in range(lo, hi + 1):
        s = os.path.join(shots, "shot_%04d.png" % (t + 1))
        if os.path.exists(s):
            shutil.copy(s, os.path.join(cdir, "game_%d.png" % t))
            got.append(t)
    return got


def s4_vp_camera(words):
    """A perspective view-projection among a draw's uniform words (16 floats, either order): its eye, the point 10 ahead, fovy."""
    best = None
    for k in range(0, len(words) - 15, 4):
        m = words[k:k + 16]
        if any(x != x or abs(x) > 1e6 for x in m):
            continue
        for rows in ([m[i * 4:i * 4 + 4] for i in range(4)], [[m[j * 4 + i] for j in range(4)] for i in range(4)]):
            r0, r1, r3 = rows[0], rows[1], rows[3]
            l3 = math.sqrt(sum(x * x for x in r3[:3]))
            l0 = math.sqrt(sum(x * x for x in r0[:3]))
            l1 = math.sqrt(sum(x * x for x in r1[:3]))
            if not (0.98 < l3 < 1.02) or l0 < 0.3 or abs(l1 / l0 - 16.0 / 9.0) > 0.01:
                continue
            A = [r0[:3], r1[:3], r3[:3]]
            b = [-r0[3], -r1[3], -r3[3]]
            det = lambda q: (q[0][0] * (q[1][1] * q[2][2] - q[1][2] * q[2][1]) - q[0][1] * (q[1][0] * q[2][2] - q[1][2] * q[2][0]) +
                             q[0][2] * (q[1][0] * q[2][1] - q[1][1] * q[2][0]))
            d = det(A)
            if abs(d) < 1e-9:
                continue
            eye = []
            for i in range(3):
                q = [row[:] for row in A]
                for r in range(3):
                    q[r][i] = b[r]
                eye.append(det(q) / d)
            fwd = [x / l3 for x in r3[:3]]   # (clip w = the distance along the view direction)
            return camline(eye, [eye[i] + 10.0 * fwd[i] for i in range(3)], 2.0 * math.degrees(math.atan(1.0 / l1)))
    return best


def capture_sm4sh(scn, lo, hi, cdir, work):
    """Cemu's draw log from the probe's shottrigger (12 ticks early: the log starts on a frame divisible by 8 after the trigger file
    appears), with margin for dropped frames. Per frame: the camera (the view-projection most draws read) and the tick (the most
    trace (x, y) pairs of fighters and items found among the frame's uniform words; frames between two found ones are spread)."""
    dl = os.path.join(work, "dl")
    os.makedirs(dl, exist_ok=True)
    t0 = max(lo - 12, 5)
    nfr = (hi - t0) + 40
    env = dict(ENV, CEMU_DRAWLOG_DIR=dl, CEMU_DRAWLOG_TRIGGER=os.path.join(work, "trigger"), CEMU_DRAWLOG_FRAMES=str(nfr), CEMU_DRAWLOG_STEP="1")
    # (SM_SIDEBYSIDE_HIDDEN=1: Cemu launched hidden, run_probe.py --hidden: no window is shown at all, the draw log still records)
    hid = ["--hidden"] if os.environ.get("SM_SIDEBYSIDE_HIDDEN") else []
    rc = run([sys.executable, "probes/cemu/run_probe.py"] + hid + ["--probe-arg", "shottrigger=%s@%d" % (os.path.join(work, "trigger"), t0), "--ticks",
              str(hi + 30), scn, os.path.join(work, "g.jsonl")], os.path.join(work, "run.out"), env)
    if rc:
        log("run_probe exit %d (log %s)" % (rc, os.path.join(work, "run.out")))
    pts = {}
    for l in open(os.path.join(work, "g.jsonl")) if os.path.exists(os.path.join(work, "g.jsonl")) else []:
        r = json.loads(l)
        # (only the ticks the draw log can hold: a fighter standing still matches every tick it stands, and the latest of a tie
        # outside the window put every frame on one picture: gfx_left_koopa_s, S4P-FX)
        if not t0 <= r["tick"] <= t0 + nfr + 12:
            continue
        pts[r["tick"]] = [(round(f["pos"][0], 2), round(f["pos"][1], 2)) for f in r.get("fighters", [])] + \
                         [(round(i["pos"][0], 2), round(i["pos"][1], 2)) for i in r.get("items", [])]
    frames, scores = {}, {}
    for k in range(nfr):
        p = os.path.join(dl, "draws_%d.txt" % k)
        if not os.path.exists(p):
            continue
        pairs, cam_votes = set(), {}
        for l in open(p, errors="replace"):
            l = l.strip()
            if not l.startswith(("vs.ub", "ps.ub")):
                continue
            v = []
            body = l.split(":", 1)[1]
            grouped = "]" in body   # (a block read as vec4 groups, "[3]x,y,z,w [2]...": a weapon's model matrix, Luigi's Fireball's translation row)
            for w in re.sub(r"\[\d+\]", " ", body).replace(",", " ").split() if grouped else body.split():
                try:
                    v.append(f32be(w))
                except ValueError:
                    v.append(float("nan"))
            rv = [round(x, 2) if x == x else None for x in v]
            pairs.update((rv[i], rv[i + 1]) for i in range(len(rv) - 1) if rv[i] is not None and rv[i + 1] is not None)
            if l.startswith("vs.ub") and len(v) >= 16 and not grouped:
                c = s4_vp_camera(v[:64])
                if c:
                    cam_votes[c] = cam_votes.get(c, 0) + 1
        scores[k] = {t: sum(1 for q in ps if q in pairs) for t, ps in pts.items()}
        score = sorted(((n, t) for t, n in scores[k].items()), reverse=True)
        # (ties: the latest tick; a frame's uniforms also hold earlier places, a trail's or a previous position's)
        tick = max(t for n, t in score if n == score[0][0]) if score and score[0][0] else None
        frames[k] = (tick, max(cam_votes, key=cam_votes.get) if cam_votes else None)
    times = s4_frame_ticks(work, dl, frames, scores)
    if times is not None:
        tick_of = times
    else:
        tick_of = s4_spread(frames)
    cams = read_cams(cdir)
    meta = load_meta(cdir)
    by_tick = {}
    for k, (t, ex) in tick_of.items():
        if frames[k][1]:
            cams.setdefault(t, frames[k][1])
            if ex:
                cams[t] = frames[k][1]
        if t not in by_tick or (ex and not by_tick[t][1]):
            by_tick[t] = (k, ex)
    write_cams(cdir, cams)
    got = []
    for t in range(lo, hi + 1):
        if t in by_tick:
            k, ex = by_tick[t]
        else:   # (a dropped tick: the nearest frame, inexact)
            near = sorted(by_tick, key=lambda x: abs(x - t))
            if not near:
                continue
            k, ex = by_tick[near[0]][0], False
            if near[0] != t and near[0] in cams:
                cams[t] = cams[near[0]]
        ppm = os.path.join(dl, "frame_%d.ppm" % k)
        if os.path.exists(ppm) and subprocess.run(["magick", ppm, os.path.join(cdir, "game_%d.png" % t)]).returncode == 0:
            meta.setdefault("inexact", {})[str(t)] = not ex
            got.append(t)
    write_cams(cdir, cams)
    save_meta(cdir, meta)
    return got


# The tick a draw-log frame shows, by time: the probe stamps every tick from the trigger on (shottrigger's PATH.ticks, wall clock) and
# a frame's draws_<k>.txt is closed when the frame is presented, so the last tick stamped before that is the newest the game had
# run; the frame shows the state S4_DRAW_LAG ticks older (the GPU works behind the game's CPU). Measured on sp_luigi_n_tap (R3-MISC):
# of the 36 frames whose uniforms hold the Fireball model's traced (x, y) (its matrix row, a vec4-group block), 30 show the state 3
# ticks behind the newest stamped tick, 5 four and 1 two, at about 1.3 ticks a frame (Cemu under load runs two game ticks in some TV
# frames). Frames whose positions name one tick (fighters or items moving) set the capture's lag (the median) and their own tick.
S4_DRAW_LAG = 3


def s4_frame_ticks(work, dl, frames, scores):
    p = os.path.join(work, "trigger.ticks")
    if not os.path.exists(p):
        return None
    stamps = []
    for l in open(p):
        q = l.split()
        if len(q) == 2:
            stamps.append((float(q[1]), int(q[0])))
    if not stamps:
        return None
    stamps.sort()
    newest = {}
    for k in frames:
        m = os.stat(os.path.join(dl, "draws_%d.txt" % k)).st_mtime
        n = [t for ts, t in stamps if ts <= m]
        if n:
            newest[k] = max(n)
    # the lag of this capture: frames placed by one unique best position match near the default lag
    lags = []
    for k, sc in scores.items():
        if k not in newest or not sc:
            continue
        top = max(sc.values())
        best = [t for t, n in sc.items() if n == top]
        if top > 0 and len(best) == 1 and 0 <= newest[k] - best[0] <= S4_DRAW_LAG + 3:
            lags.append(newest[k] - best[0])
    lag = sorted(lags)[len(lags) // 2] if len(lags) >= 3 else S4_DRAW_LAG
    log("sm4sh: frames placed by the probe's tick times (lag %d ticks%s)" % (lag, ", from %d frames placed by positions" % len(lags) if len(lags) >= 3 else ""))
    out, last = {}, None
    for k in sorted(newest):
        t, ex = newest[k] - lag, False
        sc = scores.get(k) or {}
        if sc:
            top = max(sc.values())
            best = [x for x, n in sc.items() if n == top]
            if top > 0 and len(best) == 1 and abs(best[0] - t) <= 1:
                t, ex = best[0], True
        if last is not None and t < last:
            t = last
        out[k], last = (t, ex), t
    return out


def s4_spread(frames):
    """Without tick times: the ticks found by positions must rise with the frame; the rest are spread between them (marked inexact)."""
    known = [(k, t) for k, (t, _) in sorted(frames.items()) if t is not None]
    # the longest run of found ticks that rises with the frame (a wrong match off the line drops out)
    best = [1] * len(known)
    prev = [-1] * len(known)
    for i in range(len(known)):
        for j in range(i):
            if known[j][1] < known[i][1] and known[i][1] - known[j][1] >= known[i][0] - known[j][0] and best[j] + 1 > best[i]:
                best[i], prev[i] = best[j] + 1, j
    mono = []
    i = max(range(len(known)), key=lambda q: best[q]) if known else -1
    while i >= 0:
        mono.append(known[i])
        i = prev[i]
    mono.reverse()
    log("sm4sh: %d of %d frames placed by the trace's positions" % (len(mono), len(frames)))
    exact = dict(mono)
    tick_of = {}
    for k in frames:
        if k in exact:
            tick_of[k] = (exact[k], True)
            continue
        before = [(kk, tt) for kk, tt in mono if kk < k]
        after = [(kk, tt) for kk, tt in mono if kk > k]
        if before and after:
            (k1, t1), (k2, t2) = before[-1], after[0]
            tick_of[k] = (round(t1 + (t2 - t1) * (k - k1) / (k2 - k1)), t2 - t1 == k2 - k1)
        elif before:
            tick_of[k] = (before[-1][1] + k - before[-1][0], False)
        elif after:
            tick_of[k] = (after[0][1] - (after[0][0] - k), False)
    return tick_of


# Brawl's probe saves the first frame presented once tick T is reached; that picture is the state of tick T - 3 (measured on hits_jab:
# Marth's jab pose and Fox's reel in the game's tick_326 / 328 / 330 equal ours of 323 / 325 / 327). The game frame of trace tick T is
# therefore the probe's tick_<T + 3>.
BRAWL_FRAME_LAG = 3
# Melee's match camera projects at aspect 1.2173333 into its 640x480 frame (ref: melee src/melee/cm/camera.c:cm_803BCB64, the
# HSD_CameraDescPerspective's aspect): ours is drawn at that aspect and squeezed to the frame (at 4:3 the stage's edge sat 13 px off).
MELEE_ASPECT = 1.2173333


def capture_dolphin(game, scn, lo, hi, cdir, work):
    """Dolphin's frames (run_probe --frames: Melee pairs each frame with the tick whose logic drew it; Brawl takes the first frame
    presented once the tick is reached) and the game's camera per tick (Melee: the trace's "camera"; Brawl: BRAWL_PROBE_CAM's
    gfCamera words: eye +0x6C, target +0x60, fovy +0xD0)."""
    stuff = os.path.expandvars("$SM_GAMEDATA_DIR")
    iso = os.environ.get("MELEE_ISO", os.path.join(stuff, "melee_usa.iso")) if game == "melee" else os.path.join(stuff, "brawl_rev2.iso")   # (the disc: $BRAWL_ISO is the extracted folder the sim reads)
    out = os.path.join(work, "g.jsonl")
    env = dict(ENV, BRAWL_PROBE_CAM="1") if game == "brawl" else ENV
    lag = BRAWL_FRAME_LAG if game == "brawl" else 0
    rc = run([sys.executable, "probes/dolphin/run_probe.py", "--iso", iso, "--inputs", scn, "--out", out, "--ticks", str(hi + lag + 10), "--frames",
              "%d-%d" % (lo + lag, hi + lag), "--frames-out", work] + (["--scale", "2"] if os.environ.get("SIDEBYSIDE_DOLPHIN_SCALE") == "2" else []),
             os.path.join(work, "run.out"), env)   # ($SIDEBYSIDE_DOLPHIN_SCALE=2: Dolphin at twice the internal resolution, 1280x960, for a face's details)
    if rc:
        log("run_probe exit %d (log %s)" % (rc, os.path.join(work, "run.out")))
    cams = read_cams(cdir)
    aspect = None
    if game == "melee":
        for l in open(out) if os.path.exists(out) else []:
            r = json.loads(l)
            c = r.get("camera")
            if c and lo <= r["tick"] <= hi:
                cams[r["tick"]] = camline(c["eye"], c["interest"], c["fov"])
    else:
        cp = out[:-6] + ".cam.jsonl"
        for l in open(cp) if os.path.exists(cp) else []:
            r = json.loads(l)
            h = r.get("m0")
            t = r.get("tick")
            if not h or t is None or not (lo <= t <= hi):
                continue
            w = [f32be(h[i:i + 8]) for i in range(0, len(h), 8)]
            cams[t] = camline(w[0x6C // 4:0x6C // 4 + 3], w[0x60 // 4:0x60 // 4 + 3], math.degrees(w[0xD0 // 4]))   # (fovy in radians)
            aspect = w[0xE4 // 4]   # (the game draws 16:9 into the 4:3 frame: ours is drawn at this aspect and squeezed the same way)
    write_cams(cdir, cams)
    if game == "melee":
        aspect = MELEE_ASPECT
    if aspect:
        meta = load_meta(cdir)
        meta["aspect"] = aspect
        save_meta(cdir, meta)
    got = []
    for t in range(lo, hi + 1):
        s = os.path.join(work, "tick_%d.png" % (t + lag))
        if os.path.exists(s):
            shutil.copy(s, os.path.join(cdir, "game_%d.png" % t))
            got.append(t)
    return got


def m64probe():
    """probes/n64's m64probe, built into the work folder as tools/ssb64fx_compare.sh builds it (once per checkout)."""
    exe = os.path.join(TMP, "m64build_%08x" % zlib.crc32(ROOT.encode()), "m64probe")
    srcs = [os.path.join(ROOT, p) for p in ("probes/n64/m64probe.c", "probes/n64/m64offscreen.c", "probes/n64/ssb64_probe.c",
                                            "engine/frontend/padlock.c", "engine/frontend/padlink.c", "tools/padrouter/prcpu.c")]
    if os.path.exists(exe) and all(os.path.getmtime(s) <= os.path.getmtime(exe) for s in srcs):
        return exe
    os.makedirs(os.path.dirname(exe), exist_ok=True)
    inc = os.path.join(os.path.expanduser("~"), "emulator_codebases/n64/install/include/mupen64plus")
    cmd = ["cc", "-O2", "-I", inc] + sum((["-I", os.path.join(ROOT, d)] for d in ("probes/n64", "engine/frontend", "engine/session", "tools/padrouter")), []) + \
          ["-o", exe] + srcs + ["-framework", "OpenGL"]
    if subprocess.run(cmd).returncode:
        sys.exit("sidebyside: m64probe did not build")
    return exe


def capture_ssb64(scn, lo, hi, cdir, work):
    """mupen64plus (GLideN64) with no window: m64probe --mute --offscreen --frames (each frame paired with the tick whose state it
    shows, probes/n64/m64probe.c) at $SIDEBYSIDE_N64_SCALE x 640x480 (default 1; 3 for small shapes), and the trace's "camera"
    (eye, interest, fov). The game draws into its viewport (x.ssb64.viewport: the half size and centre in quarter pixels of the
    320x240 screen, 10 px of border around 300x220 on every stage) at its aspect: the frames are cropped to the viewport and ours
    is drawn at that aspect."""
    rom = os.environ.get("SSB64_ROM", os.path.join(os.path.expandvars("$SM_GAMEDATA_DIR"), "smash_64.z64"))
    sc = int(os.environ.get("SIDEBYSIDE_N64_SCALE", "1"))
    out = os.path.join(work, "g.jsonl")
    cfg = os.path.join(TMP, "m64cfg")
    os.makedirs(cfg, exist_ok=True)
    rc = run([m64probe(), "--rom", rom, "--inputs", scn, "--out", out, "--ticks", str(hi + 10), "--mute", "--offscreen", "--config", cfg,
              "--frames", "%d-%d" % (lo, hi), "--frames-out", work, "--frames-size", "%dx%d" % (640 * sc, 480 * sc)], os.path.join(work, "run.out"))
    if rc:
        log("m64probe exit %d (log %s)" % (rc, os.path.join(work, "run.out")))
    cams = read_cams(cdir)
    vp = aspect = None
    for l in open(out) if os.path.exists(out) else []:
        r = json.loads(l)
        c = r.get("camera")
        if c and lo <= r["tick"] <= hi:
            cams[r["tick"]] = camline(c["eye"], c["interest"], c["fov"])
            x = c.get("x", {}).get("ssb64", {})
            vp, aspect = x.get("viewport", vp), x.get("aspect", aspect)
    write_cams(cdir, cams)
    meta = load_meta(cdir)
    if aspect:
        meta["aspect"] = aspect
    save_meta(cdir, meta)
    got = []
    for t in range(lo, hi + 1):
        s = os.path.join(work, "tick_%d.png" % t)
        if not os.path.exists(s):
            continue
        d = os.path.join(cdir, "game_%d.png" % t)
        if vp:
            w, h = png_size(s)
            fx, fy = w / 320.0, h / 240.0
            cw, ch = round(vp[0] / 2.0 * fx), round(vp[1] / 2.0 * fy)
            x0, y0 = round(vp[2] / 4.0 * fx) - cw // 2, round(vp[3] / 4.0 * fy) - ch // 2
            subprocess.run(["magick", s, "-crop", "%dx%d+%d+%d" % (cw, ch, x0, y0), "+repage", d], check=True)
        else:
            shutil.copy(s, d)
        got.append(t)
    return got


def load_meta(cdir):
    p = os.path.join(cdir, "meta.json")
    return json.load(open(p)) if os.path.exists(p) else {}


def save_meta(cdir, m):
    json.dump(m, open(os.path.join(cdir, "meta.json"), "w"), indent=1, sort_keys=True)


def capture(game, scn, ticks, cdir, recapture, keep_raw=False):
    need = [t for t in ticks if recapture or not (os.path.exists(os.path.join(cdir, "game_%d.png" % t)) and str(t) in read_cams_str(cdir))]
    for lo, hi in ranges(need, gap=2 if game == "ultimate" else 40):
        work = os.path.join(TMP, "emu_%s_%d_%d" % (game, lo, hi))
        shutil.rmtree(work, ignore_errors=True)
        os.makedirs(work)
        log("%s: the emulator for ticks %d-%d (%s)" % (game, lo, hi, work))
        if game == "ultimate":
            got = capture_ultimate(scn, lo, hi, cdir, work)
        elif game == "sm4sh":
            got = capture_sm4sh(scn, lo, hi, cdir, work)
        elif game == "ssb64":
            got = capture_ssb64(scn, lo, hi, cdir, work)
        else:
            got = capture_dolphin(game, scn, lo, hi, cdir, work)
        log("%s: %d of %d frames" % (game, len(got), hi - lo + 1))
        if not keep_raw:
            shutil.rmtree(work, ignore_errors=True)   # (raw captures: big, and game data)


def read_cams_str(cdir):
    return {str(t) for t in read_cams(cdir)}


# --- ours ----------------------------------------------------------------------------------------------------------------------

def ours(game, name, scn, ticks, cdir, out, nofx, size, aspect=None):
    """The suite's run of the scenario feeding its World to the app; the app's frames of `ticks` with the game's cameras."""
    feed = os.path.join(out, "feed.bin")
    if os.path.exists(feed):
        os.unlink(feed)
    sout = os.path.join(out, "suite")
    env = dict(ENV, SUITE_ONLY="^%s$" % re.escape(name), SUITE_PLAIN="1")
    r = subprocess.run(["bash", "tools/suite.sh", "-j", "1", "-o", sout, game, "--", "--world-feed", feed], cwd=ROOT, env=env,
                       capture_output=True, text=True)
    res = [l for l in r.stdout.splitlines() if " %s" % name in l and ("PASS" in l or "FAIL" in l or "missing" in l)]
    log("suite: %s" % (res[0].strip() if res else r.stdout.strip().splitlines()[-1:]))
    if not os.path.exists(feed):
        sys.exit("sidebyside: the suite wrote no world feed (is build/ of this checkout built?)")
    h = scenario_head(scn)
    f = h["fighters"]
    if game == "ultimate":   # (the scenario names the stage's folder; the app finds it by its label: folder -> id (ult_stage.c) -> index (assetcache.c) -> label (fsession.c))
        ids = dict((fo, i) for i, fo in re.findall(r'^\s*\{ "([a-z0-9_]+)", "[^"]*", "([a-z0-9_]+)"', open(os.path.join(ROOT, "engine/games/ultimate/ult_stage.c")).read(), re.M))
        def block(path, name):
            t = open(os.path.join(ROOT, path)).read()
            return re.findall(r'"([^"]+)"', re.sub(r'//[^\n]*', '', t[t.index(name):].split("};")[0]).split("=", 1)[1])
        order = block("engine/frontend/assetcache.c", "kUltStages[MATCH_ULT_STAGES]")
        labels = block("engine/frontend/fsession.c", "kUltStageLabels[MATCH_ULT_STAGES]")
        sid = ids.get(h["stage"])
        if sid in order and order.index(sid) < len(labels):
            h["stage"] = labels[order.index(sid)]
    if game == "brawl":   # (the probe's Pokemon Trainer without the switch, e.g. pokefushigisou_solo: the app's fighter is the Pokemon itself)
        f = [re.sub(r"_solo$", "", x) for x in f]
    if game == "sm4sh":   # (the probe's names of the normal forms -> the app's labels)
        h["stage"] = {"jungle64": "kongo jungle 64", "dk_returns": "jungle hijinxs", "wufu": "wuhu island"}.get(h["stage"], h["stage"])
    app = [os.path.join(ROOT, "build-fe", "smashengine"), "--library", os.path.join(out, "lib.txt"), "--log-dir", os.path.join(out, "logs"),
           "--games", game, "--no-pads", "--no-picks", "--quick", "--game", game, "--fighter", f[0], "--game2", game, "--fighter2", f[1] if len(f) > 1 else f[0],
           "--stage", h["stage"], "--interpolate", "0", "--window", "%dx%d" % (round(size[1] * aspect) // 2 if aspect else size[0] // 2, size[1] // 2), "--screenshot", os.path.join(out, "last.png")]
    if len(f) > 2:   # (three or four fighters: every one of them, in port order)
        app += ["--players", ",".join("%s:%s" % (game, x) for x in f)]
    if game == "ultimate" and os.environ.get("ULT_ARC"):
        app += ["--ult-arc", os.environ["ULT_ARC"]]
    app += os.environ.get("SIDEBYSIDE_APP_ARGS", "").split()   # (more of the app's options for ours, e.g. --debug-camera with --own-camera)
    open(os.path.join(out, "lib.txt"), "w").close()
    os.makedirs(os.path.join(out, "logs"), exist_ok=True)
    cams = os.path.join(out, "cam.txt")
    # ($SIDEBYSIDE_CAM: a cam.txt of one's own (tick eye_x,y,z,interest_x,y,z,fov lines) instead of the game's: a fixed close view of
    # one fighter through a still scene, an entrance, whose game frames cannot be placed tick by tick)
    shutil.copy(os.environ.get("SIDEBYSIDE_CAM") or os.path.join(cdir, "cam.txt"), cams)
    shots = {}
    modes = [("fx", False), ("nofx", True)] if nofx is None else [("nofx", True)] if nofx else [("fx", False)]
    for tag, fx_off in modes:
        env = dict(ENV, SMASHENGINE_SETTINGS=os.path.join(out, "settings.ini"), SM_NO_HUD="1", SM_WORLD_FEED=feed,   # (its own settings: never the player's)
                   SM_WORLD_FEED_SHOTS=",".join(str(t) for t in ticks),
                   SM_WORLD_FEED_PREFIX=os.path.join(out, "ours_" + tag), SM_MATCH_CAMERA_FILE=cams)
        if OWN_CAMERA:   # (ours with our own match camera, stepped over every fed tick: the camera against the game's)
            del env["SM_MATCH_CAMERA_FILE"]
        if os.environ.get("SIDEBYSIDE_HUD"):   # (ours with the HUD: the damage panels and their gauges against the game's)
            del env["SM_NO_HUD"]
        if fx_off:
            env["SM_NO_FX"] = "1"
        rc = run(app, os.path.join(out, "app_%s.log" % tag), env, timeout=900)
        if rc:
            log("the app exited %d (log %s)" % (rc, os.path.join(out, "app_%s.log" % tag)))
        shots[tag] = {}
        for t in ticks:
            p = os.path.join(out, "ours_%s_%d.png" % (tag, t))
            if os.path.exists(p):
                if png_size(p) != tuple(size):
                    subprocess.run(["magick", p, "-resize", "%dx%d!" % size, p])
                shots[tag][t] = p
    os.unlink(feed)   # (about 100 KB a tick)
    return shots


# --- the sheet -----------------------------------------------------------------------------------------------------------------

def offset(game_png, ours_png, box, r=40):
    """Where box (X,Y,W,H of the game's frame) lies in ours: a search at half size over +-r px, then at full size +-3 px around it."""
    x, y, w, h = box
    tmp = os.path.join(TMP, "offs")
    os.makedirs(tmp, exist_ok=True)
    g, o = os.path.join(tmp, "g.png"), os.path.join(tmp, "o.png")

    def search(dx, dy, rr, scale):
        sc = ["-resize", "%d%%" % scale] if scale != 100 else []
        subprocess.run(["magick", game_png, "-crop", "%dx%d+%d+%d" % (w, h, x, y), "+repage", "-colorspace", "gray"] + sc + [g])
        subprocess.run(["magick", ours_png, "-crop", "%dx%d+%d+%d" % (w + 2 * rr, h + 2 * rr, x + dx - rr, y + dy - rr), "+repage", "-colorspace",
                        "gray"] + sc + [o])
        p = subprocess.run(["magick", "compare", "-metric", "RMSE", "-subimage-search", o, g, "null:"], capture_output=True, text=True)
        m = re.search(r"@ (-?\d+),(-?\d+)", p.stderr + p.stdout)
        return (dx + int(m.group(1)) * 100 // scale - rr, dy + int(m.group(2)) * 100 // scale - rr) if m else None

    c = search(0, 0, r, 50)
    return search(c[0], c[1], 3, 100) if c else None


def tile(t, g, o, o_nofx, crop, fx_only, inexact, path, width):
    crop_args = ["-crop", "%dx%d+%d+%d" % (crop[2], crop[3], crop[0], crop[1]), "+repage"] if crop else []
    gl = "game t=%s%d" % ("~" if inexact else "", t)
    ol = "ours t=%d" % t
    cmd = ["magick", "(", g] + crop_args + [")"]
    if fx_only:
        cmd += ["(", o] + crop_args + ["(", o, o_nofx, "-compose", "difference", "-composite", "-colorspace", "gray", "-threshold", "2%", ")"] + crop_args + \
               ["-compose", "multiply", "-composite", ")"]
        ol += " effects"
    else:
        cmd += ["(", o] + crop_args + [")"]
    cmd += ["(", "-clone", "0", "-clone", "1", "-compose", "difference", "-composite", "-evaluate", "multiply", "2", ")"]
    font = next((f for f in ("/System/Library/Fonts/Supplemental/Arial.ttf", "/Library/Fonts/Arial Unicode.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf") if os.path.exists(f)), None)
    cmd += (["-font", font] if font else []) + ["-fill", "white", "-undercolor", "#000000a0", "-pointsize", str(max(18, png_size(g)[0] // 48 if not crop else crop[2] // 30)), "-gravity", "northwest"]
    for i, lab in enumerate((gl, ol, "difference x2")):
        cmd += ["(", "-clone", str(i), "-annotate", "+6+4", lab, ")"]
    cmd += ["-delete", "0-2", "+append"] + (["-resize", "%dx>" % width] if width else []) + [path]
    subprocess.run(cmd, check=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    ap.add_argument("--game", required=True, choices=("ultimate", "sm4sh", "melee", "brawl", "ssb64"))
    ap.add_argument("--scenario", required=True, help="tests/<game>/<name>.txt's name (the suite's)")
    ap.add_argument("--tick", type=int)
    ap.add_argument("--ticks", help="A-B or a comma list (batch: one row per tick)")
    ap.add_argument("--every", type=int, default=1, help="with --ticks A-B: every N-th tick")
    fx = ap.add_mutually_exclusive_group()
    fx.add_argument("--no-fx", action="store_true", help="ours without effects")
    fx.add_argument("--fx-only", action="store_true", help="ours' effects alone")
    ap.add_argument("--crop", help="X,Y,W,H of the game's frame")
    ap.add_argument("--offset", help="X,Y,W,H: measure where this box of the game's frame lies in ours (pixels)")
    ap.add_argument("--width", type=int, default=2880, help="a row's width at most (px; 0: the frames' own size)")
    ap.add_argument("--keep-raw", action="store_true", help="keep the emulator's raw capture (/tmp/smashengine/sidebyside/emu_*; big)")
    ap.add_argument("--recapture", action="store_true", help="run the emulator again")
    ap.add_argument("--keep", action="store_true", help="keep ours' frames and the tiles (in the work folder)")
    ap.add_argument("--own-camera", action="store_true", help="ours with our own match camera (default: the game's camera of each tick)")
    ap.add_argument("-o", "--out", required=True)
    a = ap.parse_args()
    global OWN_CAMERA
    OWN_CAMERA = a.own_camera
    if a.tick is None and not a.ticks:
        ap.error("give --tick or --ticks")
    ticks = parse_ticks(a)
    scn = os.path.join(ROOT, "tests", a.game, a.scenario + ".txt")
    if not os.path.exists(scn):
        sys.exit("sidebyside: no %s" % scn)
    cdir = os.path.join(CACHE, a.game, a.scenario)
    os.makedirs(cdir, exist_ok=True)
    # ($SIDEBYSIDE_OURS_ONLY with $SIDEBYSIDE_CAM: ours alone, no emulator and no sheet: the frames stay in the work folder (--keep))
    ours_only = bool(os.environ.get("SIDEBYSIDE_OURS_ONLY") and os.environ.get("SIDEBYSIDE_CAM"))
    if not ours_only:
        capture(a.game, scn, ticks, cdir, a.recapture, a.keep_raw)
    cams = read_cams(cdir)
    have = ticks if ours_only else [t for t in ticks if os.path.exists(os.path.join(cdir, "game_%d.png" % t))]
    if not have:
        sys.exit("sidebyside: no game frames for those ticks (see the emulator's log above)")
    nocam = [t for t in have if t not in cams]
    if nocam:
        log("no game camera for ticks %s: ours uses the nearest earlier one" % nocam)
    size = (1920, 1080) if ours_only else png_size(os.path.join(cdir, "game_%d.png" % have[0]))
    work = os.path.join(TMP, "%s_%s" % (a.game, a.scenario))
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    shots = ours(a.game, a.scenario, scn, have, cdir, work, None if a.fx_only else a.no_fx, size, load_meta(cdir).get("aspect"))
    if ours_only:
        log("ours only: %d frames in %s" % (len(shots.get("nofx" if a.no_fx else "fx", {})), work))
        return
    tag = "nofx" if a.no_fx else "fx"
    meta = load_meta(cdir)
    crop = [int(x) for x in a.crop.split(",")] if a.crop else None
    rows = []
    for t in have:
        o = shots.get(tag, {}).get(t)
        if not o:
            log("tick %d: no frame of ours" % t)
            continue
        g = os.path.join(cdir, "game_%d.png" % t)
        if a.offset:
            d = offset(g, o, [int(x) for x in a.offset.split(",")])
            log("tick %d: the game's box %s lies at %s px in ours" % (t, a.offset, "%+d,%+d" % d if d else "?"))
        p = os.path.join(work, "row_%d.png" % t)
        tile(t, g, o, shots.get("nofx", {}).get(t), crop, a.fx_only, meta.get("inexact", {}).get(str(t)), p, a.width)
        rows.append(p)
    if not rows:
        sys.exit("sidebyside: nothing drawn")
    os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
    subprocess.run(["magick"] + rows + ["-append", "+repage", a.out], check=True)
    log("%s: %d rows (game | ours | difference), %dx%d frames%s" % (a.out, len(rows), size[0], size[1], ", crop %s" % a.crop if a.crop else ""))
    if not a.keep:
        shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    main()
