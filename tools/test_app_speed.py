#!/usr/bin/env python3
"""test_app_speed.py: our app's speed, pause and step (docs/PLAYTEST.md "Speed, pause and step"), headless, no router (ctest tools_app_speed).

smashengine --headless on a Melee fox-vs-fox match with --speed-at (the test hook: speed commands at wall-clock milliseconds
since the match began, each logging the session tick and the time it was applied at). The tick rate over a few seconds at each
speed (1x about 60 ticks/s, 0.5x 30, 0.25x 15, 0.125x 7.5), a pause that stops the tick counter, `step5` that advances it by
exactly 5, resume and back to 1x. Nothing audible (SDL's dummy audio driver) and no window (headless). Skips (77) without the
smashengine binary or a Melee match to start. About 25 s.

    tools/test_app_speed.py [SMASHENGINE]   (default: build-fe/smashengine)
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SKIP = 77
FAILS = []
SCRIPT = ("1000:mark,3000:mark,3100:0.5,3400:mark,6400:mark,6500:0.25,6800:mark,9800:mark,9900:0.125,10200:mark,14200:mark,"
          "14300:pause,14600:mark,15600:mark,15700:step5,16300:mark,16400:resume,16700:mark,18700:mark,18800:1,19100:mark,20100:mark,20200:quit")
EVENT = re.compile(r"speed-at: (\S+) at tick (\d+), (\d+) ms")


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "smashengine")
    if not os.path.exists(exe):
        print(f"skip: no smashengine ({exe})")
        return SKIP
    tmp = tempfile.mkdtemp(prefix="appspeed_", dir="/tmp/smashengine" if os.path.isdir("/tmp/smashengine") else None)
    lib = os.path.join(tmp, "library.txt")
    open(lib, "w").close()
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0")
    try:
        r = subprocess.run([exe, "--headless", "--library", lib, "--log-dir", os.path.join(tmp, "logs"), "--no-pads", "--players",
                            "melee:fox,melee:fox", "--speed-at", SCRIPT], env=env, capture_output=True, text=True, timeout=300)
        out = r.stdout + r.stderr
        ev = [(m.group(1), int(m.group(2)), int(m.group(3))) for l in out.splitlines() for m in [EVENT.search(l)] if m]
        if not any(e[0] == "quit" for e in ev):
            print(out[-1500:])
            print("skip: no match to run the script on (needs the Melee image)")
            return SKIP
        marks = [(t, ms) for c, t, ms in ev if c == "mark"]
        by_ms = {}
        for c, t, ms in ev:
            by_ms.setdefault(c, []).append((t, ms))

        def rate(a, b, label, want):
            """Ticks per second between the two marks at the script's milliseconds a and b."""
            ma = min(marks, key=lambda m: abs(m[1] - a))
            mb = min(marks, key=lambda m: abs(m[1] - b))
            got = (mb[0] - ma[0]) / ((mb[1] - ma[1]) / 1000.0)
            check(abs(got - want) <= want * 0.08, f"{label}: {got:.2f} ticks/s (about {want})")
            return got

        rate(1000, 3000, "1x", 60.0)
        rate(3400, 6400, "0.5x", 30.0)
        rate(6800, 9800, "0.25x", 15.0)
        rate(10200, 14200, "0.125x", 7.5)
        p1 = min(marks, key=lambda m: abs(m[1] - 14600))
        p2 = min(marks, key=lambda m: abs(m[1] - 15600))
        check(p1[0] == p2[0], f"paused: the tick counter stops (tick {p1[0]} at {p1[1]} ms, {p2[0]} at {p2[1]} ms)")
        s = min(marks, key=lambda m: abs(m[1] - 16300))
        check(s[0] == p2[0] + 5, f"step5: exactly 5 ticks ({p2[0]} -> {s[0]})")
        rate(16700, 18700, "resumed (0.125x)", 7.5)
        rate(19100, 20100, "back to 1x", 60.0)
        for want in ("speed 0.5x at", "speed 0.25x at", "speed 0.125x at", "speed 0.125x, paused at", "speed 1x at"):
            check(f"playtest: {want}" in out, f"logged: {want}")
        check(out.count("playtest: step to tick") == 5, f"5 steps logged ({out.count('playtest: step to tick')})")
    finally:
        if not FAILS:
            shutil.rmtree(tmp, ignore_errors=True)
        else:
            print(f"logs kept in {tmp}")
    print("tools_app_speed: " + ("FAIL" if FAILS else "all passed"))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
