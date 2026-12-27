#!/usr/bin/env python3
"""test_app_device.py: the device screen's controller capture (app/shell.c, engine/frontend/shellcap.h) driven headless (ctest tools_app_device).

smashengine --headless --shell-nav "STEP;..." with $SM_FAKE_DEVICES (a made-up pad): `open:device`, `pad:BUTTON` (a pad's button through
shell_nav, as the app's pads send it) and `expect:captured` / `expect:free` (a step that does nothing fails the run). Checks that START
captures, that a captured pad's D-pad / A / B / shoulders never reach the menu (the screen stays the device screen, BACK is not taken),
that START releases, that the pad then navigates (B leaves the screen), and that the keyboard's Escape still works while captured.
Then the controller names (FRONTEND §3.10 "Controller names") with several made-up devices (six GameCube controllers over two
adapters, two pads, a keyboard): every position's "+" under its tile; a "+" with no names yet goes to the device page's name entry;
a name made there sits on that position only; the name list ("-", the names, "+") puts a name on another position and unsets one;
a change on an unnamed position blocks the leave with the name entry, a second close discards it, a name given keeps it.
Nothing audible, no window, an empty library and the settings in a fresh folder. Skips (77) without the binary.

    tools/test_app_device.py [SMASHENGINE]
"""
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FAILS = []


def run(exe, env, base, nav, shot=None):
    shot = shot or os.path.join(base, "out.png")
    cmd = [exe, "--library", os.path.join(base, "library.txt"), "--log-dir", os.path.join(base, "logs"), "--no-pads", "--headless",
           "--screenshot", shot, "--shell-screen", "home", "--shell-nav", nav]
    p = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=120)
    return p.returncode == 0 and not [l for l in p.stdout.splitlines() if "shell-nav:" in l]


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "smashengine")
    if not os.path.exists(exe):
        print(f"skip: no smashengine ({exe})")
        return 77
    base = tempfile.mkdtemp(prefix="appdevice_", dir="/tmp/smashengine" if os.path.isdir("/tmp/smashengine") else None)
    os.makedirs(os.path.join(base, "logs"))
    open(os.path.join(base, "library.txt"), "w").close()
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SM_FAKE_DEVICES="1,0,0,0",
               SMASHENGINE_SETTINGS=os.path.join(base, "settings.ini"))
    check(run(exe, env, base, "open:device;expect:free"), "the device screen opens not captured")
    check(run(exe, env, base, "open:device;pad:start;expect:captured"), "START captures")
    check(run(exe, env, base, "open:device;pad:start;pad:down;pad:a;pad:b;pad:left;pad:l;pad:west;expect:captured;press:LIVE"),
          "captured: the pad's buttons never reach the menu (B did not go back: the LIVE stop is still drawn)")
    check(run(exe, env, base, "open:device;pad:start;pad:start;expect:free"), "START again releases")
    check(not run(exe, env, base, "open:device;pad:b;press:LIVE"), "free: B goes back (the device screen's stops are gone)")
    check(run(exe, env, base, "open:device;pad:start;pad:b;b;expect:free"), "captured: the keyboard's Escape still goes back and releases")
    check(run(exe, env, base, "open:device;press:LIVE;expect:captured;pad:down;expect:captured;down;expect:free"),
          "A on the live panel captures; the keyboard moving the focus releases")
    check(run(exe, env, base, "open:device;pad:start;expect:captured;open:home;open:device;expect:free"), "leaving the screen releases")

    print("controller names")
    names = os.path.join(base, "names_settings")
    os.makedirs(names)
    ini = os.path.join(names, "settings.ini")
    envn = dict(env, SM_FAKE_DEVICES="6,2,0,1", SMASHENGINE_SETTINGS=ini)
    read = lambda: [l for l in open(ini).read().splitlines() if l.startswith("name.")] if os.path.exists(ini) else []
    poss = ["gamecube.1.1", "gamecube.1.4", "gamecube.2.1", "gamecube.2.2", "gamepad.1", "gamepad.2", "keyboard.1"]
    check(run(exe, envn, base, ";".join(f"focus:NAME {p}" for p in poss) + ";focus:DEVICE gamecube.2.2"),
          "six GameCube controllers on two adapters' ports, two pads and the keyboard each have a position and a name stop")
    check(not run(exe, envn, base, "focus:NAME gamecube.2.3"), "no seventh GameCube position")
    check(run(exe, envn, base, "click:NAME gamepad.2;type:fox;click:OK;focus:BUTTONS AND OPTIONS: CONTROLS"),
          "no names yet: + opens the device page's name entry; FOX made, the page stays")
    check(read() == ["name.gamepad.2=FOX"], f"FOX sits on the second pad only: {read()}")
    check(os.path.exists(os.path.join(names, "controls", "names", "FOX", "gamepad.toml")), "FOX's layouts written")
    check(run(exe, envn, base, "click:NAME gamecube.2.1;focus:NAME -;focus:NAME +;click:NAME FOX"), "the name list: -, FOX, +; FOX picked")
    check(sorted(read()) == ["name.gamecube.2.1=FOX", "name.gamepad.2=FOX"], f"one name on two positions: {read()}")
    check(run(exe, envn, base, "click:NAME gamepad.2;click:NAME -"), "- picked")
    check(read() == ["name.gamecube.2.1=FOX"], f"- unset it: {read()}")
    check(run(exe, envn, base, "open:keyboard;step:WALK LEAN:1;esc;focus:DISCARD"), "a change on an unnamed keyboard: leaving opens the name entry")
    check(run(exe, envn, base, "open:keyboard;step:WALK LEAN:1;esc;esc;focus:SETTINGS"), "closing again discards and leaves")
    check(not os.path.isdir(os.path.join(names, "controls", "names", "WALK")) and "name.keyboard.1=WALK" not in read(), "nothing kept")
    check(run(exe, envn, base, "open:keyboard;step:WALK LEAN:1;esc;type:walk;enter;focus:SETTINGS"), "a name given keeps the change and leaves")
    kb = os.path.join(names, "controls", "names", "WALK", "keyboard.toml")
    check("name.keyboard.1=WALK" in read() and os.path.exists(kb) and "walk = 50" in open(kb).read(), "WALK on the keyboard, its walk lean 50")
    check(run(exe, envn, base, "open:keyboard;step:WALK LEAN:1;b;focus:SETTINGS"), "a named layout: saved as you go, nothing blocks the leave")
    check("walk = 55" in open(kb).read(), "the named layout saved at once (55)")
    print("FAILED" if FAILS else "all ok")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
