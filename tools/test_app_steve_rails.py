#!/usr/bin/env python3
"""test_app_steve_rails.py — Ultimate Steve's minecart rails leave the match's frame time and memory where they were.

A live headless quick match (Steve against an idle Fox on Final Destination, SM_DEMO_STEVE=cart: a side special every
200 ticks, rails laid along each ride, a jump out 110 ticks in) runs for about a minute. The check: the rails were laid
(the effects log's PICKEL_RAIL_A starts), the drawn frames' median render time in the last stretch is within 1.5x + 1 ms
of the first stretch after GO, and the process's resident memory grew by under 64 MB from the match's start to its end.
A player's report (2026-12-31) said placing tracks dropped the game to 25-30 fps for the rest of the session
(research/perf/rollback_pacing.md, "ULT-STEVE3"). Nothing audible, no window, no pads; SKIPs (77) without Ultimate's data.

    tools/test_app_steve_rails.py [build-fe/smashengine]
"""
import csv
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SKIP = 77
TICKS = 4200


def rss_kb(pid):
    r = subprocess.run(["ps", "-o", "rss=", "-p", str(pid)], capture_output=True, text=True)
    return int(r.stdout.strip() or 0)


def median(v):
    v = sorted(v)
    return v[len(v) // 2] if v else 0.0


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "smashengine")
    if not os.path.exists(exe):
        print(f"skip: no smashengine ({exe})")
        return SKIP
    tmp = tempfile.mkdtemp(prefix="steve_rails_", dir="/tmp/smashengine" if os.path.isdir("/tmp/smashengine") else None)
    try:
        lib = os.path.join(tmp, "library.txt")
        open(lib, "w").close()
        frames, life = os.path.join(tmp, "frames.csv"), os.path.join(tmp, "life.jsonl")
        env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SMASHENGINE_SETTINGS=os.path.join(tmp, "settings.ini"),
                   SM_DEMO_STEVE="cart", SM_STUTTER_CSV=frames, SM_ULTFX_LIFE=life)
        cmd = [exe, "--headless", "--no-pads", "--library", lib, "--log-dir", os.path.join(tmp, "logs"), "--games", "ultimate", "--quick",
               "--game", "ultimate", "--fighter", "pickel", "--fighter2", "fox", "--stage", "end", "--demo-steve", "--window", "640x360",
               "--vsync", "0", "--quit-at", str(TICKS)]
        logf = open(os.path.join(tmp, "log.txt"), "w")
        p = subprocess.Popen(cmd, env=env, stdout=logf, stderr=logf)
        mem = []
        t0 = time.time()
        while p.poll() is None:
            if time.time() - t0 > 480:
                p.kill()
                print("FAIL: the match didn't finish in 8 minutes")
                return 1
            mem.append(rss_kb(p.pid))
            time.sleep(1.0)
        logf.close()
        log = open(os.path.join(tmp, "log.txt"), errors="replace").read()
        if "no game data opened" in log or "match start:" not in log:
            print("skip: no Ultimate data (or the match never started)")
            return SKIP
        if p.returncode:
            print(f"FAIL: exit {p.returncode}\n" + log[-1500:])
            return 1
        rails = 0
        if os.path.exists(life):
            for line in open(life, errors="replace"):
                if '"pkrail"' in line and '"PICKEL_RAIL_A"' in line and '"start"' in line:
                    rails += 1
        rows = list(csv.DictReader(open(frames))) if os.path.exists(frames) else []
        drawn = [(int(r["tick"]), float(r["render"])) for r in rows if float(r["render"]) > 0.5]   # (the match's frames: the loading screen draws in well under 0.5 ms)
        problems = []
        if rails < 20:
            problems.append(f"only {rails} rails laid (the demo drives about 20 carts)")
        if len(drawn) < 600:
            problems.append(f"only {len(drawn)} match frames drawn")
        else:
            first = [v for t, v in drawn[:len(drawn) // 5]]
            last = [v for t, v in drawn[-len(drawn) // 5:]]
            a, b = median(first), median(last)
            print(f"render: first stretch median {a:.2f} ms, last {b:.2f} ms ({len(drawn)} match frames), {rails} rails laid")
            if b > a * 1.5 + 1.0:
                problems.append(f"the render time grew from {a:.2f} to {b:.2f} ms")
        mem = [m for m in mem if m > 0]
        if len(mem) > 20:
            start, end = mem[len(mem) // 4], mem[-1]   # (a quarter in: the match is loaded)
            print(f"memory: {start // 1024} MB at the match's start, {end // 1024} MB at its end")
            if end - start > 64 * 1024:
                problems.append(f"resident memory grew by {(end - start) // 1024} MB")
        if problems:
            print("FAIL: " + "; ".join(problems))
            return 1
        print("PASS")
        return 0
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
