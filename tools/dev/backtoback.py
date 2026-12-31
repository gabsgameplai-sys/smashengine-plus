#!/usr/bin/env python3
"""backtoback.py: several matches in a row in ONE headless app run, every entrance frame kept, and the frames checked for a one-frame flicker.

The 2026-12-28 playtest's sessions were back to back (15 matches in one process), and two things showed only there: Diddy Kong's
entrance had a one-frame flicker and Pac-Man's an old effect's frame. A `--quick` run plays one match in a fresh process, so state that
a match leaves behind (effect and particle pools, models, the draw lists) never met the next one. `--bot-room` plays the whole flow
(character select, stage select, match, results) again and again, a bot on P1 and a CPU on P2 and the damage ramping so each match ends
in a KO (docs/PLAYTEST.md). This tool runs it for N matches, with a picture of each of the first --ticks World ticks of every match
(`--shot-at` with $SM_SHOT_WORLD_TICK and $SM_SHOT_MATCH_NAME: ticks 100000 x the match's number + its World tick), and reads the
pictures back.

    tools/dev/backtoback.py --game sm4sh --fighter diddy --fighter2 pacman [--matches 3] [--ticks 160] [--out DIR] [--keep]
        [--exe build-fe/smashengine] [--window 640x360] [--fail-on-flicker]
    tools/dev/backtoback.py --seq brawl:lucas,sm4sh:mario,sm4sh:diddy_kong [--shoot 3] [--slow-load-ms N] ...

--seq plays a playtest's matches in the order played (the app's $SM_BOTROOM_SEQ: match n locks the n-th game:fighter; the CPU on P2
is --fighter2 in that match's game); --matches is then the sequence's length and --shoot names the matches (1-based, comma list) whose
pictures are taken (default all). --slow-load-ms sets $SM_SLOW_LOAD_MS (models.c: every Smash 4 import waits that long), a slow disk's
load. The cross-match comparison is made only between matches of the same pair, so with --seq it reports nothing.

Per match it prints the frames that flicker: a frame j whose neighbours agree with each other (the mean square difference of j-1 and
j+1 small) while it differs from both (large): the picture went to something else for one frame and came back. The entrance is the
first ~130 ticks of a match (port 0 from tick 12, port 1 from 43). With --keep a strip of each flagged frame and its neighbours is
written (DIR/flick_m<N>_<tick>.png) and the pictures stay in DIR; otherwise they are deleted.

Nothing audible (SDL's dummy audio driver), no window (--headless), an empty library, a scratch settings file and log folder.
Exit 0; 1 when the run played fewer matches than asked, or with --fail-on-flicker when a flicker is found; 77 without a binary or data.
About 20 s a match (the first loads the models).
"""
import argparse
import glob
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SKIP = 77
MATCH_START = re.compile(r"match start: (\d+) ms after the stage was drawn")


def ffmpeg():
    return os.environ.get("SM_FFMPEG") or shutil.which("ffmpeg") or "ffmpeg"


def psnr_series(video, lag, ff):
    """Mean square error (0 .. 65025) of each picture against the one `lag` before it; `video` is a PNG sequence pattern (n counts from 1)."""
    cmd = [ff, "-hide_banner", "-loglevel", "error", "-framerate", "60", "-start_number", "1", "-i", video, "-framerate", "60", "-start_number", "1", "-i", video, "-filter_complex",
           f"[0:v]scale=320:180,format=rgb24[a];[1:v]scale=320:180,format=rgb24,setpts=PTS+{lag}/FRAME_RATE/TB[b];[a][b]psnr=stats_file=-",
           "-f", "null", "-"]
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=1200)
    out = {}
    for line in r.stdout.splitlines():
        m = re.search(r"n:(\d+) mse_avg:([0-9.]+)", line)
        if m:
            out[int(m.group(1))] = float(m.group(2))
    return out


def cross(prefix, m1, m2, n, ff):
    """Mean square error of match m2's picture at each tick against match m1's (tick -> value)."""
    cmd = [ff, "-hide_banner", "-loglevel", "error", "-framerate", "60", "-start_number", "1", "-i", f"{prefix}_m{m1}_%06d.png", "-framerate", "60",
           "-start_number", "1", "-i", f"{prefix}_m{m2}_%06d.png", "-filter_complex",
           "[0:v]format=rgb24[a];[1:v]format=rgb24[b];[a][b]psnr=stats_file=-", "-f", "null", "-"]
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=1200)
    out = {}
    for line in r.stdout.splitlines():
        m = re.search(r"n:(\d+) mse_avg:([0-9.]+)", line)
        if m:
            out[int(m.group(1))] = float(m.group(2))
    return out


def flickers(d1, d2, floor=2.0, ratio=6.0):
    """Frames j (1-based n of psnr: n counts from 1) where d1[j] and d1[j+1] are both large next to d2[j+1] (the neighbours agree)."""
    found = []
    for j in sorted(d1):
        if j + 1 not in d1 or j + 1 not in d2:
            continue
        a, b, c = d1[j], d1[j + 1], d2[j + 1]
        if a > floor and b > floor and a > ratio * (c + 0.05) and b > ratio * (c + 0.05):
            found.append((j, a, b, c))
    return found


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--game", default="sm4sh")
    ap.add_argument("--fighter", default="diddy")
    ap.add_argument("--fighter2", default="pacman")
    ap.add_argument("--matches", type=int, default=3)
    ap.add_argument("--stocks", type=int, default=1)
    ap.add_argument("--ticks", type=int, default=160, help="World ticks of each match to take pictures of")
    ap.add_argument("--window", default="640x360")
    ap.add_argument("--exe", default=os.path.join(ROOT, "build-fe", "smashengine"))
    ap.add_argument("--out", default=None)
    ap.add_argument("--analyze-only", action="store_true", help="read the pictures already in --out, no run")
    ap.add_argument("--cross-mse", type=float, default=40.0, help="a tick whose picture differs from the first match's by more than this is reported")
    ap.add_argument("--keep", action="store_true", help="keep the video and write PNGs of the flagged frames")
    ap.add_argument("--fail-on-flicker", action="store_true")
    ap.add_argument("--timeout", type=int, default=900)
    ap.add_argument("--seq", help="game:fighter,... one match each, in this order (the bot room's $SM_BOTROOM_SEQ)")
    ap.add_argument("--shoot", help="with --seq: the matches (1-based, comma list) to take pictures of (default all)")
    ap.add_argument("--slow-load-ms", type=int, default=0, help="$SM_SLOW_LOAD_MS: every Smash 4 import waits this long")
    a = ap.parse_args()
    seq = [t for t in (a.seq or "").split(",") if ":" in t]
    if seq:
        a.matches = len(seq)
        a.game = ",".join(sorted({t.split(":")[0] for t in seq}))
        a.fighter = seq[0].split(":")[1]
        a.timeout = max(a.timeout, 120 * len(seq))
    shoot = [int(x) for x in a.shoot.split(",")] if a.shoot else list(range(1, a.matches + 1))
    if not os.path.exists(a.exe):
        print(f"skip: no smashengine ({a.exe})")
        return SKIP
    out = a.out or tempfile.mkdtemp(prefix="sm_backtoback_")
    os.makedirs(os.path.join(out, "logs"), exist_ok=True)
    lib = os.path.join(out, "library.txt")
    open(lib, "w").close()
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SMASHENGINE_SETTINGS=os.path.join(out, "settings.ini"),
               SM_DEMO_RAMP="150", SM_SHOT_WORLD_TICK="1", SM_SHOT_MATCH_NAME="1")
    if seq:
        env["SM_BOTROOM_SEQ"] = ",".join(seq)
    if a.slow_load_ms:
        env["SM_SLOW_LOAD_MS"] = str(a.slow_load_ms)
    shots = ",".join(str(m * 100000 + k) for m in shoot for k in range(1, a.ticks + 1))
    prefix = os.path.join(out, "f")
    cmd = [a.exe, "--headless", "--library", lib, "--log-dir", os.path.join(out, "logs"), "--no-pads", "--games", a.game, "--game", a.game.split(",")[0],
           "--fighter", a.fighter, "--fighter2", a.fighter2, "--bot-room", "--stocks", str(a.stocks), "--window", a.window,
           "--shot-prefix", prefix, "--shot-at", shots]
    if a.analyze_only:
        log = open(os.path.join(out, "app.log")).read()
    else:
        # (--quit-at counts the session's own ticks, which the bot room's many matches pass: the run is stopped, by its own pid, when the
        # last wanted picture is written)
        lastpic = f"{prefix}_m{max(shoot)}_{a.ticks:06d}.png"
        logf = open(os.path.join(out, "app.log"), "w")
        proc = subprocess.Popen(cmd, env=env, stdout=logf, stderr=subprocess.STDOUT)
        t0 = time.time()
        while proc.poll() is None and not os.path.exists(lastpic) and time.time() - t0 < a.timeout:
            time.sleep(1.0)
        time.sleep(1.0)
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(30)
            except subprocess.TimeoutExpired:
                proc.kill()
        logf.close()
        log = open(os.path.join(out, "app.log")).read()
    starts = len(MATCH_START.findall(log))
    if starts == 0:
        print("skip: no match started (the game's data did not open?)")
        return SKIP
    print(f"matches begun: {starts}")
    ff = ffmpeg()
    total = 0
    rc = 0
    for m in shoot:
        pics = sorted(glob.glob(f"{prefix}_m{m}_*.png"))
        if len(pics) < a.ticks - 2:
            print(f"match {m}: only {len(pics)} of {a.ticks} pictures")
            rc = 1
            continue
        seq = f"{prefix}_m{m}_%06d.png"
        d1, d2 = psnr_series(seq, 1, ff), psnr_series(seq, 2, ff)
        found = flickers(d1, d2)
        total += len(found)
        print(f"match {m}: {len(pics)} pictures, {len(found)} flicker(s)")
        for (j, x, y, z) in found:
            print(f"  tick {j}: d1 {x:.1f} / {y:.1f}, its neighbours' d2 {z:.2f}")
            if a.keep:
                subprocess.run([ff, "-hide_banner", "-loglevel", "error", "-y", "-start_number", str(max(1, j - 1)), "-i", seq, "-frames:v", "4",
                                "-vf", "tile=4x1", os.path.join(out, f"flick_m{m}_{j:06d}.png")], timeout=300)
    # The same fighters on the same stage play the same entrance: a later match's picture at a tick differs from the first match's only
    # by what the first left behind (or a random effect seed). Report the ticks where it differs a lot.
    for m in ([] if seq else [k for k in shoot if k > 1 and 1 in shoot]):
        cmp = cross(prefix, 1, m, a.ticks, ff)
        bad = [(t, v) for t, v in sorted(cmp.items()) if v > a.cross_mse]
        print(f"match {m} against match 1: {len(bad)} tick(s) differ (mse over {a.cross_mse:g})" + (": " + ", ".join(f"{t}:{v:.0f}" for t, v in bad[:30]) if bad else ""))
        if bad and a.fail_on_flicker:
            rc = 1
    if not a.keep:
        for f in glob.glob(f"{prefix}_m*_*.png"):
            os.remove(f)
    if starts < a.matches:
        print(f"FAIL: wanted {a.matches} matches in one run, {starts} began")
        rc = 1
    if total and a.fail_on_flicker:
        rc = 1
    print(f"out: {out}")
    return rc


if __name__ == "__main__":
    sys.exit(main())
