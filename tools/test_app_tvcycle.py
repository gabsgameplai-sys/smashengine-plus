#!/usr/bin/env python3
"""test_app_tvcycle.py: the select screen into a match and back, over and over, live, on a sanitized build (a soak, not a ctest).

A player's report (2026-12-28): heap corruption caught by the allocator on the TV's demux thread right after a match was quit to the select
screen, the TV's clip just reopened. This drives that flow with the app's own script (--ui-demo with $SM_DEMO_CYCLE, main.c demo_cycle):
P1 joins, rests on the Random button (the TV's clip opens; held long enough, its sound comes in), picks and STARTs, the stage select's
picker presses A, and in the match P1 pauses and quits to the select screen. How long each screen is held varies per cycle, down to a
START on the select screen's first ticks. Live: real time, the audio device open on SDL's dummy driver (nothing audible), so the device's
thread mixes when the main thread is late, as in a player's run. Headless: no window is shown or focused.

    tools/test_app_tvcycle.py [SMASHENGINE] [--games ssb64] [--ticks 6000] [--seed 1] [--keep DIR]

Build the binary with -DSM_SANITIZE=address,undefined (README "Building"). Fails on a sanitizer report ("ERROR: AddressSanitizer",
"ThreadSanitizer", "runtime error:") or a crash report ("crash: "); prints the cycles run and the TV clips opened. data/tv/media must hold
the TV's clips for the TV part (the player's own; without them the cycles run without the TV). An empty library and fresh settings and
cache in a scratch folder; the game data from the usual environment variables. Skips (77) without the binary.
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BAD = ("ERROR: AddressSanitizer", "WARNING: ThreadSanitizer", "runtime error:", "crash: ")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("exe", nargs="?", default=os.path.join(ROOT, "build-asan", "smashengine"))
    ap.add_argument("--games", default="ssb64")
    ap.add_argument("--ticks", type=int, default=6000, help="session ticks to run (60 a second)")
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--keep", help="keep the log in this folder")
    a = ap.parse_args()
    if not os.path.exists(a.exe):
        print(f"SKIP: no {a.exe}")
        return 77
    base = a.keep or tempfile.mkdtemp(prefix="sm_tvcycle_")
    os.makedirs(base, exist_ok=True)
    open(os.path.join(base, "library.txt"), "w").close()
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SMASHENGINE_SETTINGS=os.path.join(base, "settings.ini"),
               SM_CACHE_DIR=os.path.join(base, "cache"), SM_DEMO_CYCLE="1", SM_DEMO_CYCLE_SEED=str(a.seed))
    env.setdefault("ASAN_OPTIONS", "detect_leaks=0")
    cmd = [a.exe, "--library", os.path.join(base, "library.txt"), "--log-dir", os.path.join(base, "logs"), "--no-pads", "--headless",
           "--games", a.games, "--window", "480x270", "--ui-demo", "--quit-at", str(a.ticks)]
    p = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace", timeout=a.ticks // 60 * 4 + 300)
    out = p.stdout
    with open(os.path.join(base, "out.txt"), "w") as f:
        f.write(out)
    cycles = sum(1 for ln in out.splitlines() if ln.startswith("cycle: "))
    clips = sum(1 for ln in out.splitlines() if ln.startswith("tv: on air"))
    bad = [ln for ln in out.splitlines() if any(b in ln for b in BAD)]
    print(f"test_app_tvcycle: {cycles} cycles, {clips} TV clips opened, exit {p.returncode} ({os.path.join(base, 'out.txt')})")
    for ln in bad[:10]:
        print("  " + ln)
    ok = p.returncode == 0 and not bad and cycles >= 2
    if ok and not a.keep:
        shutil.rmtree(base, ignore_errors=True)
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
