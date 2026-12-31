#!/usr/bin/env python3
"""test_app_night_pack.py: the night pack as the app sees it (sm_path.h; FRONTEND §3.10 "The night pack"), headless (ctest
tools_app_night_pack).

smashengine --headless --shell-nav "STEP;..." in a fresh settings folder ($SMASHENGINE_SETTINGS: never the user's) whose settings
ask for night (night=1, the popup already seen), with $SM_NIGHT_PACK pointing at each case:
  1. present (the repo's data_night/): the start-up log says "night pack: found, N files"; HOME has its NIGHT button; the night
     pack's night-only theme (WEEB TRASH) is listed at night;
  2. absent (an empty folder): "night pack: absent"; HOME has neither DAY nor NIGHT; the night-only theme is nowhere; the settings
     file still says night=1 (treated as off, never overwritten);
  3. a bad manifest (night.toml with another format): absent too, the log names the format.
HOME's screenshots with and without it go to OUT_DIR. Nothing audible (SDL's dummy audio driver), no window (headless), an empty
library, the app's own log folder. Skips (77) without the binary. About 10 s.

    tools/test_app_night_pack.py [SMASHENGINE [OUT_DIR]]   (default: build-fe/smashengine; captures into OUT_DIR, default a temp folder)
"""
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SKIP = 77
FAILS = []


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


def run(exe, base, pack, shot, nav):
    settings = os.path.join(base, "settings_" + os.path.basename(shot))
    os.makedirs(settings, exist_ok=True)
    ini = os.path.join(settings, "settings.ini")
    with open(ini, "w") as f:
        f.write("night=1\nnight_warned=1\n")
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SMASHENGINE_SETTINGS=ini, SM_NIGHT_PACK=pack)
    # (--shell-screen home: the shell alone, no session, so the test needs no game's data; without it a screenshot run wants a session
    # and the app quits when no game opens: 2026-12-30, the mini)
    cmd = [exe, "--library", os.path.join(base, "library.txt"), "--log-dir", os.path.join(base, "logs"), "--no-pads", "--headless",
           "--themes-dir", os.path.join(base, "themes"), "--shell-screen", "home", "--screenshot", shot, "--shell-nav", nav]
    p = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=300)
    kv = {}
    for line in open(ini):
        if "=" in line:
            k, v = line.rstrip("\n").split("=", 1)
            kv[k] = v
    return p.stdout, [l for l in p.stdout.splitlines() if "shell-nav:" in l], kv


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "smashengine")
    if not os.path.exists(exe):
        print(f"skip: no smashengine ({exe})")
        return SKIP
    if not os.path.isfile(os.path.join(ROOT, "data_night", "night.toml")):
        print("skip: no data_night/night.toml in the checkout")
        return SKIP
    tmp = tempfile.mkdtemp(prefix="appnightpack_", dir="/tmp/smashengine" if os.path.isdir("/tmp/smashengine") else None)
    out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(tmp, "shots")
    os.makedirs(out, exist_ok=True)
    os.makedirs(os.path.join(tmp, "logs"), exist_ok=True)
    os.makedirs(os.path.join(tmp, "themes"), exist_ok=True)
    open(os.path.join(tmp, "library.txt"), "w").close()
    empty = os.path.join(tmp, "pack_empty")
    os.makedirs(empty)
    bad = os.path.join(tmp, "pack_bad")
    shutil.copytree(os.path.join(ROOT, "data_night"), bad, ignore=shutil.ignore_patterns("media", "content", "menu_music", "images",
                                                                                           "jingles", "Daniel", "Fred"))
    with open(os.path.join(bad, "night.toml"), "w") as f:
        f.write("# a pack of another format\nformat = 99\n")
    o = lambda n: os.path.join(out, n)

    print("1. present: found, NIGHT on HOME, the night-only theme listed at night")
    log, bad_steps, kv = run(exe, tmp, os.path.join(ROOT, "data_night"), o("unused_with_pack.png"),
                             f"open:home;shot:{o('home_with_pack.png')};press:NIGHT;focus:THEME:WEEB TRASH;shot:{o('home_with_pack_night.png')}")
    check("night pack: found," in log, "the log says the pack was found")
    check(os.path.exists(o("home_with_pack.png")), "HOME captured with the pack")
    check(not bad_steps, "NIGHT is a stop and, at night, WEEB TRASH is listed (%s)" % "; ".join(bad_steps))

    print("2. absent: no DAY / NIGHT, no night-only theme, the setting kept")
    log, bad_steps, kv = run(exe, tmp, empty, o("home_without_pack.png"), "open:home;focus:NIGHT;focus:DAY;focus:THEME:WEEB TRASH")
    check("night pack: absent" in log and "night mode hidden" in log, "the log says the pack is absent")
    check(os.path.exists(o("home_without_pack.png")), "HOME captured without the pack")
    check(len(bad_steps) == 3 and all("no such stop" in l for l in bad_steps), "neither DAY nor NIGHT nor WEEB TRASH is drawn")
    check(kv.get("night") == "1", "the settings file still says night=1 (treated as off, not overwritten): %r" % kv.get("night"))

    print("3. a bad manifest: absent, the log names the format")
    log, bad_steps, _ = run(exe, tmp, bad, o("home_bad_manifest.png"), "open:home;focus:NIGHT")
    check("night pack: absent" in log and "is not format" in log, "the log says its night.toml has another format")
    check(len(bad_steps) == 1, "and NIGHT is not drawn")

    if not FAILS and len(sys.argv) <= 2:
        shutil.rmtree(tmp, ignore_errors=True)
    print("FAIL (%d)" % len(FAILS) if FAILS else "ok")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
