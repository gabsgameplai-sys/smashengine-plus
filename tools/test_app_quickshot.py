#!/usr/bin/env python3
"""test_app_quickshot.py: a `--quick --screenshot` of a match shows the match, not the loading screen (ctest tools_app_quickshot).

For each game whose data opens: a quick Mario-vs-Mario match, headless, 240 ticks, one small picture. The picture's frame must be
the match's (the session logged its start) and must not carry the loading screen's text: the app logs "screenshot: the loading
screen's text is in this picture" when that frame drew it (main.c loading_build). Until 2026-12-09 every game's picture was
the loading screen: the App's loading-to-match reveal clock started at 0 s instead of off, and a screenshot run's first frame,
already the match, ran the reveal from its start (the loading text whole over the match).

Games without data are skipped; the whole test skips (77) when none opens or there is no binary. SDL's dummy audio driver,
--headless, an empty library and a temporary log folder: no sound, no window, no user files.

    tools/test_app_quickshot.py [SMASHENGINE]   (default: build-fe/smashengine)
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SKIP = 77
GAMES = ("ssb64", "melee", "brawl", "sm4sh", "ultimate")
SHOT = re.compile(r"screenshot: (\S+) \((\d+)x(\d+), tick (\d+)\)")


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "smashengine")
    if not os.path.exists(exe):
        print(f"skip: no smashengine ({exe})")
        return SKIP
    tmp = tempfile.mkdtemp(prefix="quickshot_", dir="/tmp/smashengine" if os.path.isdir("/tmp/smashengine") else None)
    lib = os.path.join(tmp, "library.txt")
    open(lib, "w").close()
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SMASHENGINE_SETTINGS=os.path.join(tmp, "settings.ini"))
    fails, ran = [], 0
    try:
        for g in GAMES:
            png = os.path.join(tmp, g + ".png")
            cmd = [exe, "--headless", "--library", lib, "--log-dir", os.path.join(tmp, "logs"), "--games", g, "--no-pads", "--quick",
                   "--game", g, "--window", "320x180", "--ticks", "240", "--screenshot", png]
            try:
                r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=300)
            except subprocess.TimeoutExpired:
                fails.append(f"{g}: timed out")
                print(f"FAIL {g}: timed out", flush=True)
                continue
            log = r.stdout + r.stderr
            if "no game data opened" in log or "Couldn't open" in log or ("match start:" not in log and not SHOT.search(log)):
                print(f"skip {g}: no data", flush=True)
                continue
            ran += 1
            m = SHOT.search(log)
            problems = []
            if r.returncode:
                problems.append(f"exit {r.returncode}")
            if not m or not os.path.exists(png):
                problems.append("no picture")
            elif m.group(4) != "240":
                problems.append(f"the picture is of tick {m.group(4)}, not 240")
            if "match start:" not in log:
                problems.append("the match never started")
            if "the loading screen's text is in this picture" in log:
                problems.append("the picture shows the loading screen")
            if problems:
                fails.append(f"{g}: " + "; ".join(problems))
                print(f"FAIL {g}: " + "; ".join(problems), flush=True)
                print(log[-1200:])
            else:
                print(f"ok   {g}: the picture is the match (tick 240)", flush=True)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    if not ran:
        print("skip: no game's data opened")
        return SKIP
    print(f"{ran} game(s), {len(fails)} failed")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
