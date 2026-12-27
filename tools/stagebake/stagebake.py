#!/usr/bin/env python3
"""stagebake.py - bake the stage select's stage renders (FRONTEND §3.12 "Stage renders").

For every stage data/stage_select.toml lists (or the ones named), the app draws the stage's own model from the user's game files,
headless (a hidden window, offscreen frames, no audio), at 16:9, in two runs (--mode match, the default):
  1. a 1v1 on the stage (--quick, both fighters standing at their spawns, $SM_SHOT_IDLE) to --capture-tick, past the entrance: the
     app writes the camera it draws that frame with ($SM_CAMERA_OUT: the stage game's own match camera, Melee's, Brawl's and
     Ultimate's; SSB64's and Smash 4's are the engine's follow-all framing) and the stage's collision extent;
  2. the stage alone ($SM_STAGE_ONLY: no fighters; $SM_NO_HUD) with that camera ($SM_MATCH_CAMERA), adjusted: the eye pulled back
     along its view line (PULL per game, a stage's own in FRAMING) and the view moved sideways onto the collision extent's centre
     (the spawns are not always symmetric).
--mode extent is the older framing: the stage alone, a plain camera on its collision extent looking down 10 degrees
($SM_STAGE_ONLY=zoom). A FRAMING entry can ask for it per stage. The picture goes to the import cache,
<cache root>/stage_render/<game>/<id>.png (picks.h stage_render_path: the id in lower-case letters and digits), which the stage
select's tiles read (UI_IMG_STAGE_RENDER). Derived from the user's files: never in the repo. A render already there is kept unless
--rebuild.

    tools/stagebake/stagebake.py [--app build-fe/smashengine] [--list data/stage_select.toml] [--games melee,brawl]
                                 [--only melee:battle,ultimate:end] [--rebuild] [--mode match|extent] [--capture-tick 400]
                                 [--ticks 240] [--size 1920x1080] [--cache-dir DIR] [--out-dir DIR] [--tmp DIR]
                                 [--sheet OUT.png] [--sheet-only]

--out-dir DIR: write the renders under DIR/stage_render/ instead of the cache root's (a scratch bake to compare; the app still reads
the game data's import cache). The match cameras are kept in --tmp (cams/<game>_<id>.txt) and reused unless --recapture.

--sheet OUT.png: a contact sheet of every listed stage's render (ImageMagick's montage), labelled "<game>:<id>"; --sheet-only makes
it without baking. The run needs the games' data as the app finds it ($MELEE_ISO and the rest, or the library); it never reads the
user's library list or settings (an empty --library of its own) and writes its logs under --tmp.
"""
import argparse
import math
import os
import re
import shutil
import subprocess
import sys
import time
import tomllib

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GAMES = ("ssb64", "melee", "brawl", "sm4sh", "ultimate")


# --mode match: per game, how far the eye is pulled back from the match camera's look-at point (1: the camera as the match has it),
# so the stage's main platform and the scenery around it read as a thumbnail. Presentation only; edit freely.
PULL = {"ssb64": 1.9, "melee": 1.3, "brawl": 1.15, "sm4sh": 1.0, "ultimate": 1.6}
# and how far the view is moved up (+) or down, as a fraction of the picture's half height after the pull: the match cameras look at
# the fighters, above the main platform, which the pull leaves low in the picture
RAISE = {"ssb64": 0.0, "melee": -0.15, "brawl": -0.15, "sm4sh": 0.0, "ultimate": -0.2}

# Per stage, where the game's adjustment frames it badly. Keys of each entry (all optional):
#   pull: the eye's distance as a factor of the match camera's (replaces the game's PULL); raise: replaces the game's RAISE; dy: the view moved up (+) or down, in
#   the stage's units; dx: sideways, after centring; center: False keeps the match camera's own x; tick: the stage-alone render's
#   tick (a stage whose parts move); extent: a zoom for --mode extent's framing instead (the collision extent alone, scaled).
# Presentation only; edit freely.
FRAMING = {
    "ssb64:Hyrule": {"extent": 0.7},                   # (SSB64's match camera frames the fighters, ssb64cam.h: pulled back from it, the eye ends in the tower's wall; the extent framing)
    "ssb64:Yamabuki": {"pull": 1.6},
    "ssb64:Jungle": {"pull": 1.4},
    "ssb64:Yoster": {"pull": 1.3},
    "ssb64:Sector": {"extent": 1.0},                   # (the Great Fox is far wider than the spawns: the match camera pulled back shows the Arwing alone; the extent framing)
    "ssb64:Zebes": {"pull": 2.4},
    "melee:battle": {"pull": 0.85, "raise": -0.2},     # (P1 spawns on the top platform: the match camera is already tall)
    "melee:kongo": {"pull": 1.8},
    "melee:corneria": {"pull": 1.8},
    "melee:pura": {"pull": 2.2},                       # (the spawns are on one float, against Squirtle's)
    "brawl:STARFOX": {"pull": 1.5},
    "brawl:MADEIN": {"pull": 0.85, "raise": 0.0},
    "sm4sh:End_f": {"pull": 0.75},                      # (the follow-all framing takes the collision extent, wide of the stage)
    "ultimate:wario_madein": {"raise": 0.2},
    "ultimate:metroid_norfair": {"raise": 0.1},
    "ultimate:punchoutsb": {"raise": 0.05},            # (the crowd in front of the ring fills a lower view)
    "ultimate:flatzonex": {"raise": 0.0},
    "ultimate:poke_unova": {"raise": 0.0},
    "ultimate:zelda_hyrule": {"raise": -0.05},
    "ultimate:fox_lylatcruise": {"pull": 1.3},
}

# --mode extent: per stage, (zoom, tick) where the collision extent alone frames it badly (zoom scales the framed width).
EXTENT_FRAMING = {
    "melee:pura": (4.0, 240),            # the collision is a small part of the float
    "brawl:PICTCHAT": (0.6, 240),        # the collision reaches far past the stage
    "ssb64:Hyrule": (0.7, 240),
    "ultimate:poke_kalos": (1.5, 240),
    "ultimate:poke_unova": (1.5, 240),
}


def norm(s):
    return re.sub(r"[^a-z0-9]", "", s.lower())


def cache_root(arg):
    if arg:
        return arg
    if os.environ.get("SM_CACHE_DIR"):
        return os.environ["SM_CACHE_DIR"]
    return os.path.join(ROOT, "cache")


def listed(path):
    with open(path, "rb") as f:
        doc = tomllib.load(f)
    keys = []
    for st in doc.get("stack", []):
        for k in st.get("stages", []):
            g, _, sid = k.partition(":")
            if g in GAMES and sid and (g, sid) not in keys:
                keys.append((g, sid))
    return keys


def render_path(root, game, sid):
    return os.path.join(root, "stage_render", game, norm(sid) + ".png")


def run_app(args, game, sid, ticks, shot, env_extra, log_name):
    """One headless app run on the stage: a screenshot at `ticks`. True if the picture was written."""
    os.makedirs(args.tmp, exist_ok=True)
    lib = os.path.join(args.tmp, "empty_library.txt")
    open(lib, "w").close()
    settings = os.path.join(args.tmp, "settings.ini")   # (a settings file of its own: never the user's)
    if not os.path.exists(settings):
        open(settings, "w").close()
    logs = os.path.join(args.tmp, "logs")
    os.makedirs(logs, exist_ok=True)
    w, h = (int(v) for v in args.size.split("x"))
    env = dict(os.environ, SM_NO_HUD="1", SM_SHOT_IDLE="1", SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SMASHENGINE_SETTINGS=settings)
    for k in ("SM_STAGE_ONLY", "SM_MATCH_CAMERA", "SM_CAMERA_OUT"):
        env.pop(k, None)
    env.update(env_extra)
    cmd = [args.app, "--library", lib, "--log-dir", logs, "--games", game, "--no-pads", "--no-themes", "--quick", "--stage", sid,
           "--screenshot", shot, "--ticks", str(ticks), "--window", "%dx%d" % (w // args.scale, h // args.scale)]
    if args.cache_dir:
        cmd += ["--cache-dir", args.cache_dir]
    if os.path.exists(shot):
        os.remove(shot)
    with open(os.path.join(args.tmp, log_name), "w") as log:
        r = subprocess.run(cmd, env=env, stdout=log, stderr=subprocess.STDOUT, timeout=600)
    if r.returncode != 0 or not os.path.exists(shot):
        return False
    if shutil.which("magick"):   # the size asked for (a high-density display doubles the window's pixels)
        subprocess.run(["magick", shot, "-resize", "%dx%d!" % (w, h), shot], check=True)
    return True


def match_camera(args, game, sid):
    """The camera the 1v1 on the stage is drawn with at --capture-tick and the stage's collision extent (stage units), from
    $SM_CAMERA_OUT: ((eye, at, fovy), (left, right, bottom, top)), or None."""
    cams = os.path.join(args.tmp, "cams")
    os.makedirs(cams, exist_ok=True)
    path = os.path.join(cams, "%s_%s.txt" % (game, norm(sid)))
    if args.recapture or not os.path.exists(path):
        shot = os.path.join(cams, "%s_%s_match.png" % (game, norm(sid)))   # (the match's own picture, fighters and all: kept to compare)
        if os.path.exists(path):
            os.remove(path)
        run_app(args, game, sid, args.capture_tick, shot, {"SM_CAMERA_OUT": path}, "%s_%s_match.log" % (game, norm(sid)))
    if not os.path.exists(path):
        return None
    f = open(path).read().split()
    v = [float(x) for x in f[0].split(",")]
    b = [float(x) for x in f[f.index("bounds") + 1:f.index("bounds") + 5]]
    return (v[0:3], v[3:6], v[6]), b


def adjust(game, key, cam, bounds):
    """The match camera made a thumbnail's: pulled back along its view line, centred on the collision extent (FRAMING's overrides)."""
    (eye, at, fov), fr = cam, FRAMING.get(key, {})
    k = fr.get("pull", PULL.get(game, 1.0))
    eye = [at[i] + (eye[i] - at[i]) * k for i in range(3)]
    dx = fr.get("dx", 0.0) + (((bounds[0] + bounds[1]) * 0.5 - at[0]) if fr.get("center", True) else 0.0)
    dist = sum((eye[i] - at[i]) ** 2 for i in range(3)) ** 0.5
    dy = fr.get("dy", 0.0) + fr.get("raise", RAISE.get(game, 0.0)) * dist * math.tan(math.radians(fov) * 0.5)
    eye[0] += dx; at = [at[0] + dx, at[1] + dy, at[2]]; eye[1] += dy
    return ",".join("%.4f" % x for x in (*eye, *at, fov))


def bake(args, root, game, sid):
    out = render_path(root, game, sid)
    if os.path.exists(out) and not args.rebuild:
        return "kept", out
    os.makedirs(os.path.dirname(out), exist_ok=True)
    key = "%s:%s" % (game, sid)
    shot = os.path.join(args.tmp, "%s_%s.png" % (game, norm(sid)))
    log = "%s_%s.log" % (game, norm(sid))
    fr = FRAMING.get(key, {})
    if args.mode == "extent" or "extent" in fr:
        zoom, ticks = EXTENT_FRAMING.get(key, (1.0, args.ticks))
        zoom = fr.get("extent", zoom)
        ok = run_app(args, game, sid, fr.get("tick", ticks), shot, {"SM_STAGE_ONLY": "%g" % zoom}, log)
    else:
        mc = match_camera(args, game, sid)
        if mc is None:
            return "failed (no match camera; log in %s)" % args.tmp, None
        ok = run_app(args, game, sid, fr.get("tick", args.capture_tick), shot, {"SM_STAGE_ONLY": "1", "SM_MATCH_CAMERA": adjust(game, key, *mc)}, log)
    if not ok:
        return "failed (log in %s)" % args.tmp, None
    shutil.move(shot, out)
    return "baked", out


def sheet(args, root, keys, out):
    if not shutil.which("montage"):
        print("stagebake: the contact sheet needs ImageMagick's montage", file=sys.stderr)
        return False
    items = []
    for g, sid in keys:
        p = render_path(root, g, sid)
        if os.path.exists(p):
            items += ["-label", "%s:%s" % (g, sid), p]
    if not items:
        print("stagebake: no renders to put on a sheet", file=sys.stderr)
        return False
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    subprocess.run(["montage", "-font", os.path.join(ROOT, "data", "fonts", "Exo2-SemiBold.ttf"), *items, "-tile", "6x", "-geometry", "480x270+6+6", "-background", "#16161e", "-fill", "#e8e8f0",
                    "-pointsize", "16", out], check=True)
    print("stagebake: sheet %s (%d renders)" % (out, len(items) // 3))
    return True


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--app", default=os.path.join(ROOT, "build-fe", "smashengine"))
    ap.add_argument("--list", default=os.path.join(ROOT, "data", "stage_select.toml"))
    ap.add_argument("--games", default=",".join(GAMES))
    ap.add_argument("--only", default="", help="comma-separated <game>:<id> keys (default: every listed stage)")
    ap.add_argument("--rebuild", action="store_true")
    ap.add_argument("--ticks", type=int, default=240, help="--mode extent: the screenshot's tick (after LOADING has built the stage); --mode match draws at --capture-tick")
    ap.add_argument("--size", default="1920x1080")
    ap.add_argument("--scale", type=int, default=2, help="the display's pixel density (the window is --size / scale)")
    ap.add_argument("--cache-dir", default="", help="the app's import cache (and the renders' root unless --out-dir)")
    ap.add_argument("--out-dir", default="", help="the renders' root instead (DIR/stage_render/<game>/<id>.png)")
    ap.add_argument("--mode", choices=("match", "extent"), default="match")
    ap.add_argument("--capture-tick", type=int, default=400, help="the 1v1's tick whose camera frames the render (--mode match)")
    ap.add_argument("--recapture", action="store_true", help="run the 1v1s again instead of reusing their cameras from --tmp")
    ap.add_argument("--tmp", default="/tmp/smashengine/stagebake")
    ap.add_argument("--sheet", default="")
    ap.add_argument("--sheet-only", action="store_true")
    args = ap.parse_args()
    root = args.out_dir or cache_root(args.cache_dir)
    games = [g for g in args.games.split(",") if g]
    keys = [k for k in listed(args.list) if k[0] in games]
    if args.only:
        want = [tuple(k.split(":", 1)) for k in args.only.split(",") if ":" in k]
        keys = [k for k in want if k[0] in games]
    if not args.sheet_only:
        n = {"baked": 0, "kept": 0, "failed": 0}
        for g, sid in keys:
            t0 = time.time()
            what, path = bake(args, root, g, sid)
            n[what.split()[0]] += 1
            print("%-28s %s %s(%.1f s)" % ("%s:%s" % (g, sid), what, (path + " ") if path else "", time.time() - t0), flush=True)
        print("stagebake: %d baked, %d kept, %d failed (%s)" % (n["baked"], n["kept"], n["failed"], os.path.join(root, "stage_render")))
    if args.sheet:
        sheet(args, root, keys, args.sheet)


if __name__ == "__main__":
    main()
