#!/usr/bin/env python3
"""test_app_roomui.py: the select screen's controls pages (app/ctlroom.h; research/ui/controls_plan.md §2, §5) driven headless
(ctest tools_app_roomui).

smashengine --headless --shell-nav "STEP;..." (the shell's UI driver, shell.h shell_drive) in a fresh settings folder
($SMASHENGINE_SETTINGS: never the user's):
  1. two controller names made on the controller page, MART with tap jump off on its keyboard layout's All games tab;
  2. MART put on the keyboard (its controller page's name list; the keyboard feeds stream 1);
  3. the room input rules page: the command line's --room-input-rule shown, a rule changed; the page from SETTINGS > NETWORK,
     its change kept in the settings file;
  4. with SSB64's data (skipped without it): a local session's select screen with the names line, the shell over it, the game
     resumed: the session's state holds P1's options from its stream's frames (the app's log says so), the controls screen
     shows the room's forced options as "set by room".
Nothing audible (SDL's dummy audio driver), no window (headless), an empty library, the app's own log folder. Skips (77)
without the binary. About 20 s.

    tools/test_app_roomui.py [SMASHENGINE [OUT_DIR]]   (default: build-fe/smashengine; captures into OUT_DIR, default a temp folder)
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


def run(exe, env, base, shot, args, nav=None):
    cmd = [exe, "--library", os.path.join(base, "library.txt"), "--log-dir", os.path.join(base, "logs"), "--no-pads", "--headless",
           "--screenshot", shot] + args
    if nav:
        cmd += ["--shell-nav", nav]
    p = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=300)
    bad = [l for l in p.stdout.splitlines() if "shell-nav:" in l]
    for l in bad:
        print("   " + l)
    return p.returncode == 0 and not bad and os.path.exists(shot), p.stdout


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "smashengine")
    if not os.path.exists(exe):
        print(f"skip: no smashengine ({exe})")
        return SKIP
    tmp = tempfile.mkdtemp(prefix="approomui_", dir="/tmp/smashengine" if os.path.isdir("/tmp/smashengine") else None)
    out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(tmp, "shots")
    os.makedirs(out, exist_ok=True)
    os.makedirs(os.path.join(tmp, "logs"), exist_ok=True)
    open(os.path.join(tmp, "library.txt"), "w").close()
    settings = os.path.join(tmp, "settings")
    os.makedirs(settings)
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SMASHENGINE_SETTINGS=os.path.join(settings, "settings.ini"))
    o = lambda n: os.path.join(out, n)

    print("1. two names (MART: tap jump off on every game, on a keyboard)")
    ok, _ = run(exe, env, tmp, o("00_controls.png"), ["--shell-screen", "device"],
                "press:NEW;type:FOX;enter;press:NEW;type:MART;enter;press:KEYBOARD;press:BUTTONS AND OPTIONS;step:TAP JUMP:+1")
    check(ok, "the controller page's and the controls screen's script ran")
    marth = os.path.join(settings, "controls", "names", "MART", "keyboard.toml")
    check(os.path.exists(marth) and 'tapjump = "off"' in open(marth).read(), "MART's keyboard layout: tap jump off")

    print("2. MART on the keyboard")
    ok, _ = run(exe, env, tmp, o("02_names_picked.png"), ["--shell-screen", "home"],
                f"open:device:keyboard.1;press:+;shot:{o('01_names.png')};click:NAME MART")
    check(ok, "picked from the keyboard's name list (every stop found)")
    ini = open(os.path.join(settings, "settings.ini")).read()
    check("name.keyboard.1=MART" in ini.splitlines(), "the settings put MART on keyboard.1")

    print("3. the room input rules page")
    ok, _ = run(exe, env, tmp, o("04_rules_changed.png"), ["--shell-screen", "inrule", "--room-input-rule", "buffer=force:1,ucf=default"],
                f"shot:{o('03_rules_cli.png')};step:TAP JUMP:+1;step:C-STICK:+1;step:C-STICK:+1")
    check(ok, "the command line's rules shown, two rules changed (every stop found)")
    # (the page is SETTINGS > NETWORK's ROOM INPUT RULES row since 2026-12-20, HOME's button gone; BACK returns to SETTINGS and the
    # rules are saved, LocalSettings.room_rule)
    ok, _ = run(exe, env, tmp, o("04b_settings_after_rules.png"), ["--shell-screen", "settings"],
                f"press:NETWORK;press:ROOM INPUT RULES;step:TAP JUMP:+1;shot:{o('04a_rules_from_settings.png')};press:BACK;focus:ROOM INPUT RULES")
    check(ok, "the rules page opened from SETTINGS > NETWORK, a rule changed, BACK to SETTINGS (every stop found)")
    rule = [l for l in open(os.path.join(settings, "settings.ini")).read().splitlines() if l.startswith("room_input_rule=")]
    check(rule == ["room_input_rule=tapjump=default"], f"the settings keep the room's rules ({rule})")
    ok, log = run(exe, env, tmp, o("05_bad_rule.png"), ["--shell-screen", "inrule", "--room-input-rule", "buffer=force:99"])
    check(not ok and "--room-input-rule" in log, "a malformed --room-input-rule is refused")

    print("4. a local session (SSB64)")
    nav = ";".join([
        f"shot:{o('10_home_session.png')}",
        "open:device:keyboard.1", "press:KEYBOARD", "press:BUTTONS AND OPTIONS", f"shot:{o('12_controls_set_by_room.png')}", "b", "b", "b",
        "press:RESUME", "ticks:30",
    ])
    ok, log = run(exe, env, tmp, o("13_css_after_pick.png"), ["--games", "ssb64", "--ticks", "40", "--shell-open",
                                                              "--room-input-rule", "buffer=force:1"], nav)
    if "no game data opened" in log or "Couldn't open" in log:
        print("skip: no SSB64 data (part 4)")
    else:
        check(ok, "the session's script ran (every stop found)")
        check("controls: the session holds the players' options" in log and "controls: P1 ssb64: tapjump=off" in log,
              "P1's name (MART, on the keyboard: one keyboard, P1's) reached the session's state through its stream's frames")
        check("P2 ssb64:" not in log.split("the session holds the players' options")[-1], "P2's are left at the defaults")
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
