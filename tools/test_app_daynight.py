#!/usr/bin/env python3
"""test_app_daynight.py: HOME's day and night buttons, the theme rotation under them and the first night's popup (app/daynight.h;
research/ui/ship_plan.md "Day and night mode") driven headless (ctest tools_app_daynight).

smashengine --headless --shell-nav "STEP;..." (the shell's UI driver, shell.h shell_drive) in a fresh settings folder
($SMASHENGINE_SETTINGS: never the user's) with a themes folder of its own (a night-only theme beside the shipped samples):
  1. DAY by default; the night-only theme isn't listed; NIGHT opens the popup (once), A closes it; the night-only theme is
     listed now; the settings file keeps night and that the popup was shown;
  2. the rotation's settings: a theme ticked out of the shuffle by a click on its tick box (on the row's right margin, a stop
     of its own: down from the row, A ticks it back), SHUFFLE (REPEAT is the default), kept in the settings file; a click on the row (not the box) makes
     the theme current (LocalSettings.theme) without touching its tick;
  3. debug mode ($SM_SHELL_DEBUG=1, a fresh settings file): the first night's popup opens every time NIGHT is picked and
     night_warned isn't saved;
  4. a local session (SSB64 data, else skipped): a click on a theme row makes it the room's theme now (a PAD_SYS_THEME frame on
     the session's stream; the session's state takes it).
Nothing audible (SDL's dummy audio driver), no window (headless), an empty library, the app's own log folder. Skips (77)
without the binary. About 15 s.

    tools/test_app_daynight.py [SMASHENGINE [OUT_DIR]]   (default: build-fe/smashengine; captures into OUT_DIR, default a temp folder)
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


def run(exe, env, base, shot, args, nav):
    cmd = [exe, "--library", os.path.join(base, "library.txt"), "--log-dir", os.path.join(base, "logs"), "--no-pads", "--headless",
           "--themes-dir", os.path.join(base, "themes"), "--screenshot", shot, "--shell-nav", nav] + args
    p = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=300)
    bad = [l for l in p.stdout.splitlines() if "shell-nav:" in l]
    return p.returncode == 0 and os.path.exists(shot), bad, p.stdout


def settings_kv(path):
    kv = {}
    if os.path.exists(path):
        for line in open(path):
            if "=" in line:
                k, v = line.rstrip("\n").split("=", 1)
                kv[k] = v
    return kv


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "smashengine")
    if not os.path.exists(exe):
        print(f"skip: no smashengine ({exe})")
        return SKIP
    tmp = tempfile.mkdtemp(prefix="appdaynight_", dir="/tmp/smashengine" if os.path.isdir("/tmp/smashengine") else None)
    out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(tmp, "shots")
    os.makedirs(out, exist_ok=True)
    os.makedirs(os.path.join(tmp, "logs"), exist_ok=True)
    open(os.path.join(tmp, "library.txt"), "w").close()
    night_theme = os.path.join(tmp, "themes", "night_fixture")
    os.makedirs(night_theme)
    with open(os.path.join(night_theme, "theme.toml"), "w") as f:
        f.write('name = "Night Fixture"\nbackground = "night"\nnight_only = true\n')
    settings = os.path.join(tmp, "settings")
    os.makedirs(settings)
    ini = os.path.join(settings, "settings.ini")
    # $SM_SHELL_DEBUG=0 for the player-mode parts: developer builds show the DEBUG tab by default.
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SMASHENGINE_SETTINGS=ini, SM_SHELL_DEBUG="0")
    o = lambda n: os.path.join(out, n)

    print("1. day by default: the night-only theme isn't listed")
    # (--shell-screen home: the shell alone, no session, so this part runs on a machine without any game's data; without it a screenshot
    # run wants a session and the app quits when no game opens: 2026-12-30, the mini)
    ok, bad, _ = run(exe, env, tmp, o("00_unused.png"), ["--shell-screen", "home"], f"open:home;shot:{o('00_home_day.png')};focus:THEME:NIGHT FIXTURE")
    check(os.path.exists(o("00_unused.png")) and len(bad) == 1 and "NIGHT FIXTURE" in bad[0], "by day the night-only theme isn't listed")

    # (a screenshot run starts from the default settings and saves them when changed: one run for the rest)
    print("2. NIGHT: the popup, once; the night-only theme listed; the rotation's settings; a row picks the current theme")
    # (the night-only theme's tick: clicked off, then A on the stop below its row (the box) back on, then pressed off again;
    # had the row's A or click ticked it, it would end up on)
    # (outside a session the list rests hidden and a click that lands before it has faded in only reveals it: hover first, as a mouse does)
    hov = lambda label: ";".join(["hover:" + label] * 60)
    nav = ";".join(["open:home", "press:NIGHT", f"shot:{o('01_first_night_popup.png')}", "a", "focus:THEME:NIGHT FIXTURE",
                    f"shot:{o('02_home_night.png')}", "press:DAY", "press:NIGHT", hov("THEME TICK:NIGHT FIXTURE"), "click:THEME TICK:NIGHT FIXTURE",
                    "focus:THEME:NIGHT FIXTURE", "down", "a", "press:THEME TICK:NIGHT FIXTURE", "press:SHUFFLE", hov("THEME:NIGHT FIXTURE"), "click:THEME:NIGHT FIXTURE",
                    "focus:THEME TICK:NIGHT FIXTURE"])
    ok, bad, log = run(exe, env, tmp, o("03_rotation.png"), ["--shell-screen", "home"], nav)   # (no session: before one)
    check(ok and not bad, "NIGHT, A on the popup, DAY, NIGHT, the tick box by click and by pad, SHUFFLE, a row click (every stop found)")
    check(log.count("first night's popup (copyright-strike warning) opened") == 1 and log.count("first night's popup closed") == 1,
          "the popup opened the first time only and closed with A")
    kv = settings_kv(ini)
    check(kv.get("night") == "1" and kv.get("night_warned") == "1", "the settings keep night and that the popup was shown")
    offs = [v for k, v in kv.items() if k.startswith("theme.off.")]
    check(offs == ["NIGHT FIXTURE"] and kv.get("theme_repeat") == "0",
          "the tick box toggles apart from the row (its own click target and pad stop); the settings keep it and shuffle (repeat is the default)")
    check(log.count("picked as the current theme") == 1 and "themes: NIGHT FIXTURE picked as the current theme" in log,
          "a click on the row (and only that) picked the theme")
    check(kv.get("theme") == "NIGHT FIXTURE", "before a session the picked theme is the room's first one (LocalSettings.theme)")

    print("3. debug mode: the first night's popup every time, night_warned not saved")
    dini = os.path.join(settings, "debug.ini")
    denv = dict(env, SMASHENGINE_SETTINGS=dini, SM_SHELL_DEBUG="1")
    ok, bad, log = run(exe, denv, tmp, o("05_debug_popup_again.png"), ["--shell-screen", "home"], "open:home;press:NIGHT;a;press:DAY;press:NIGHT")
    check(ok and not bad, "debug: NIGHT, A, DAY, NIGHT (every stop found)")
    check(log.count("first night's popup (copyright-strike warning) opened") == 2, "debug: the popup opened both times")
    check(settings_kv(dini).get("night_warned") != "1", "debug: night_warned isn't saved")

    print("4. a local session (SSB64): the room's themes, the one playing ringed; a row click makes its theme the room's")
    ok, bad, log = run(exe, env, tmp, o("04_session_rotation.png"), ["--games", "ssb64", "--ticks", "40", "--shell-open"],
                       "open:home;press:NIGHT;a;" + ";".join(["hover:REPEAT"] * 60) + ";press:REPEAT;" + ";".join(["hover:THEME:SSB64"] * 60) + ";click:THEME:SSB64;ticks:10")
    if "no game data opened" in log or "Couldn't open" in log:
        print("skip: no SSB64 data (part 3)")
    else:
        check(ok and not bad, "the session's HOME: NIGHT, REPEAT, a theme row clicked (every stop found)")
        check("themes: the rotation goes to the session" in log and ": repeat, themes" in log.split("themes: the rotation goes to the session")[-1],
              "the session's state takes the rotation (repeat) from its stream's frame")
        check("themes: SSB64 picked as the current theme" in log and "(SSB64) at tick" in log.split("themes: the room's theme goes to")[-1],
              "the clicked theme goes to the session as its stream's frame (the row's own theme: the rows are in the list's order, "
              "the content's by label)")

    print(f"captures: {out}")
    if len(sys.argv) <= 2:
        shutil.rmtree(tmp, ignore_errors=True)
    else:
        shutil.rmtree(settings, ignore_errors=True)
        shutil.rmtree(os.path.join(tmp, "logs"), ignore_errors=True)
    if FAILS:
        print(f"{len(FAILS)} FAILED")
        return 1
    print("all passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
