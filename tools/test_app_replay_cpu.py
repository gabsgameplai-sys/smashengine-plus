#!/usr/bin/env python3
"""test_app_replay_cpu.py: a --record of a quick match with a CPU player replays with --replay, every tick's checksum the
recorded one, to the end (docs/PLAYTEST.md §6 "CPU players in a recording"; ctest tools_app_replay_cpu).

For each game whose data opens (SSB64, Melee, Brawl, Smash 4, Ultimate): smashengine --headless --quick --cpus 2 --cpu-level 9
--record FILE for TICKS ticks, then --replay FILE with no --cpus (the recording's descriptor says which players are CPUs) and
--replay-trace. Checks: no tick-0 or later divergence, "replay ended ... (every checksum matched)" at the recording's last tick,
and the trace shows the CPU playing (P2 goes through several states). A CPU's pad is made inside the session's tick (cpu.h),
not recorded, so a replay that doesn't set the same slots up as CPUs diverges at tick 1 (the 2026-12-22 bug this guards).
Melee also runs without CPUs, the baseline.
Nothing audible (SDL's dummy audio driver), no window (headless), a temporary settings, library and log folder. Skips (77)
without the binary or any game's data. About 15 s per game.

    tools/test_app_replay_cpu.py [SMASHENGINE]   (default: build-fe/smashengine)
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SKIP = 77
TICKS = 480
GAMES = ["ssb64", "melee", "brawl", "sm4sh", "ultimate"]
FAILS = []


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


def run(exe, tmp, game, args, env):
    cmd = [exe, "--headless", "--library", os.path.join(tmp, "library.txt"), "--log-dir", os.path.join(tmp, "logs"), "--no-pads",
           "--games", game, "--quick", "--game", game] + args
    r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=600)
    return r.returncode, r.stdout + r.stderr


def one(exe, tmp, game, cpus, env):
    tag = f"{game}{' (CPU P2)' if cpus else ' (no CPU)'}"
    rec = os.path.join(tmp, f"{game}_{int(cpus)}.smrep")
    trace = os.path.join(tmp, f"{game}_{int(cpus)}.jsonl")
    rc, out = run(exe, tmp, game, (["--cpus", "2", "--cpu-level", "9"] if cpus else []) + ["--record", rec, "--quit-at", str(TICKS)], env)
    if "match start:" not in out or not os.path.isfile(rec):
        print(f"skip {game}: no match started (no {game} data?)", flush=True)
        return None
    check(rc == 0, f"{tag}: the recording run exits cleanly ({rc})")
    rc, out = run(exe, tmp, game, ["--replay", rec, "--replay-trace", trace, "--quit-at", str(TICKS + 120)], env)
    check(rc == 0, f"{tag}: the replay run exits cleanly ({rc})")
    bad = [line for line in out.splitlines() if "REPLAY tick 0 differs" in line or "REPLAY DIVERGED" in line]
    check(not bad, f"{tag}: no divergence {bad[:1]}")
    ended = [line for line in out.splitlines() if "playtest: replay ended at tick" in line]
    check(len(ended) == 1 and "(every checksum matched)" in ended[0] and f"tick {TICKS}" in ended[0],
          f"{tag}: the replay reaches tick {TICKS} with every checksum matched ({ended[:1]})")
    if cpus and os.path.isfile(trace):
        states = set()
        with open(trace) as f:
            for line in f:
                for ft in json.loads(line).get("fighters", []):
                    if ft.get("port") == 1:
                        states.add(ft.get("state"))
        check(len(states) >= 4, f"{tag}: the CPU plays ({len(states)} different states)")
    return True


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "smashengine")
    if not os.path.isfile(exe):
        print(f"skip: no {exe}")
        return SKIP
    tmp = tempfile.mkdtemp(prefix="smreplaycpu_")
    open(os.path.join(tmp, "library.txt"), "w").close()
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SMASHENGINE_SETTINGS=os.path.join(tmp, "settings.ini"))
    ran = 0
    try:
        for g in GAMES:
            if one(exe, tmp, g, True, env):
                ran += 1
                if g == "melee":
                    one(exe, tmp, g, False, env)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    if not ran:
        print("skip: no game's data opened")
        return SKIP
    print(f"{ran} games, {len(FAILS)} failures")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
