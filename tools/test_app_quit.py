#!/usr/bin/env python3
"""test_app_quit.py: the app quits cleanly with a local session open (ctest tools_app_quit).

A player's report (2026-12-27): quitting from the character select crashed in the audio's FSessionPresent.gone hook, called from
fsession_free in SDL_AppQuit. app_audio_destroy freed the audio while the local session still held its hook, and the session, freed
after it, called into the freed audio (app/audio.c app_audio_destroy now lets go of the hook, as app_effects_destroy did).

Runs smashengine headless (nothing audible: SDL's dummy driver, the sound rendered into --audio-wav so the app has its audio layer,
as a player's run does) and lets it quit at the end of each capture, with a session open on:
  css        the character select;
  css_pick   the character select with a fighter picked (P1 steers onto Random and presses A);
  css_enter  the select screen's first frames, mid-transition from the main menu (PLAY LOCAL, three frames, then quit);
  match      a match (--quick).
Each must exit 0 with its screenshot written and no crash report ("crash:") or sanitizer report in its output. A plain build reads the
freed memory without crashing on most allocators (the Windows build crashed), so run it with an address-sanitized build to catch a
use after free at teardown:

    tools/test_app_quit.py [SMASHENGINE] [--games ssb64] [--only css,match] [--keep DIR]

An empty library, the settings and the cache in a fresh folder. Skips (77) without the binary or the game's data.
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BAD = ("ERROR: AddressSanitizer", "SUMMARY: AddressSanitizer", "crash: ")


SCENARIOS = {
    "css": ["--ticks", "60"],
    "css_pick": ["--css-random", "pick", "--ticks", "120"],
    # (PLAY LOCAL's start waits for the room's background, up to PLAY_HOLD_MS (500 ms, main.c): 45 live frames at 16 ms cover it on a fast
    # build too, so the quit lands on the select screen's first frames, its hexes still appearing; SM_SHOT_SEQ_EVERY below saves every 15th)
    "css_enter": ["--shell-screen", "home", "--shell-nav", "live;playlocal;seq:45:{base}/css_enter_seq"],
    "match": ["--quick", "--ticks", "120"],
}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("exe", nargs="?", default=os.path.join(ROOT, "build-fe", "smashengine"))
    ap.add_argument("--games", default="ssb64")
    ap.add_argument("--only", help="comma-separated scenario names")
    ap.add_argument("--keep", help="keep the captures and logs in this folder")
    a = ap.parse_args()
    if not os.path.exists(a.exe):
        print(f"SKIP: no {a.exe}")
        return 77
    base = a.keep or tempfile.mkdtemp(prefix="sm_appquit_")
    os.makedirs(base, exist_ok=True)
    open(os.path.join(base, "library.txt"), "w").close()
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SMASHENGINE_SETTINGS=os.path.join(base, "settings.ini"),
               SM_CACHE_DIR=os.path.join(base, "cache"))
    env.setdefault("ASAN_OPTIONS", "detect_leaks=0")   # (an address-sanitized build: the teardown's reads, not the process's leaks)
    env.pop("SM_SHOT_SEQ", None)
    env.pop("SM_SHELL_NAV", None)
    env["SM_SHOT_SEQ_EVERY"] = "15"
    want = a.only.split(",") if a.only else None
    fails = []
    ran = 0
    for name, extra in SCENARIOS.items():
        if want and name not in want:
            continue
        shot = os.path.join(base, name + ".png")
        cmd = [a.exe, "--library", os.path.join(base, "library.txt"), "--log-dir", os.path.join(base, "logs"), "--no-pads", "--headless",
               "--games", a.games, "--window", "480x270", "--screenshot", shot, "--audio-wav", os.path.join(base, name + ".wav"), *(x.format(base=base) for x in extra)]
        p = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace", timeout=600)
        out = p.stdout
        with open(os.path.join(base, name + ".txt"), "w") as f:
            f.write(out)
        if not os.path.exists(shot) and ("no game data opened" in out or ("gamedata: " in out and ": not found" in out)):
            print(f"SKIP: no {a.games} data on this machine ({name})")
            if not a.keep:
                shutil.rmtree(base, ignore_errors=True)
            return 77
        ran += 1
        bad = []
        if p.returncode != 0:
            bad.append(f"exit status {p.returncode}")
        if not os.path.exists(shot):
            bad.append("no screenshot written")
        if name == "css_enter" and "play local: theme content" not in out:
            bad.append("PLAY LOCAL started no session")
        for b in BAD:
            i = out.find(b)
            if i >= 0:
                bad.append("teardown report: " + out[i:i + 160].splitlines()[0])
        print(("ok   " if not bad else "FAIL ") + name + ("" if not bad else ": " + "; ".join(bad)), flush=True)
        if bad:
            fails.append(name)
            print(out[-3000:])
    if not a.keep:
        shutil.rmtree(base, ignore_errors=True)
    if fails:
        print("FAILED: " + ", ".join(fails))
        return 1
    print(f"test_app_quit: ok ({ran} quits with a session open)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
