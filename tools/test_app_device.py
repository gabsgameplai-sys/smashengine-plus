#!/usr/bin/env python3
"""test_app_device.py: the controller page and the keyboard page (app/shell.c device_page, keys_page; FRONTEND §3.10) driven headless
(ctest tools_app_device).

smashengine --headless --shell-nav "STEP;..." with $SM_FAKE_DEVICES (made-up devices): `open:device` / `open:keyboard` /
`open:device:POSITION` open a device's controller page as its tile on HOME does. Checks the page: the focus starts on the device's own
controller type, A opens it (a GameCube controller's or a generic one's controls screen, the keyboard page), B comes back to that card,
left / right move between the cards (the keyboard's and a pad's), BACK leaves to HOME; the live display and the capture are gone.
Then the controller names (FRONTEND §3.10 "Controller names") with several made-up devices (six GameCube controllers over two
adapters, two pads, a keyboard): every position's "+" under its tile; a "+" with no names yet goes to the controller page's name
entry; a name made there sits on that position only; the name list ("-", the names, "+") puts a name on another position and unsets
one; a change on an unnamed keyboard layout blocks the leave with the name entry, a second close discards it, a name given keeps it;
the stick angles (MOD X, MOD Y, their C angles) are saved with the layout and RESTORE DEFAULT KEYS takes them back.
Nothing audible, no window, an empty library and the settings in a fresh folder. Skips (77) without the binary.

    tools/test_app_device.py [SMASHENGINE]
"""
import os
import shutil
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
    check(run(exe, env, base, "open:device;a;focus:ALL GAMES;focus:STICK DEADZONE"), "a GameCube controller's page: A on its own card (focused) opens its controls")
    check(run(exe, env, base, "open:device;a;b;a;focus:ALL GAMES"), "B from the controls comes back to the GameCube card (A opens it again)")
    check(run(exe, env, base, "open:device;right;right;a;focus:KEY STICK LEFT;focus:KEY MOD X;focus:DIAGONAL ANGLE"), "right, right: the keyboard card; A opens the keyboard page")
    check(run(exe, env, base, "open:device;pad:right;pad:a;focus:ALL GAMES"), "a pad's right: the generic card; its A opens the generic controls")
    check(run(exe, env, base, "open:device;b;focus:SETTINGS"), "B leaves the page to HOME")
    check(not run(exe, env, base, "open:device;focus:LIVE"), "no live display on the page")
    check(not run(exe, env, base, "open:device;focus:RE-ORIGIN (HANDS OFF THE STICKS)"), "no re-origin on the page")
    envk = dict(env, SM_FAKE_DEVICES="0,0,0,1")
    check(run(exe, envk, base, "open:keyboard;a;focus:KEY STICK LEFT"), "the keyboard's page: the focus starts on KEYBOARD; A opens the keyboard page")
    check(run(exe, envk, base, "open:keyboard;press:KEYBOARD;press:BUTTONS AND OPTIONS;focus:ALL GAMES;b;focus:KEY STICK LEFT;b;focus:GAMECUBE"),
          "keyboard page > BUTTONS AND OPTIONS > back to the keyboard page > back to the controller page")
    check(run(exe, envk, base, "click:DEVICE keyboard.1;focus:GAMECUBE;focus:GENERIC;focus:KEYBOARD"), "the keyboard's tile on HOME opens the same page")
    check(not run(exe, envk, base, "open:device:keyboard.2"), "one keyboard: no second half")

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
    check(run(exe, envn, base, "click:NAME gamepad.2;type:fox;click:OK;focus:GENERIC"),
          "no names yet: + opens the controller page's name entry; FOX made, the page stays")
    check(read() == ["name.gamepad.2=FOX"], f"FOX sits on the second pad only: {read()}")
    check(os.path.exists(os.path.join(names, "controls", "names", "FOX", "gamepad.toml")), "FOX's layouts written")
    check(run(exe, envn, base, "click:NAME gamecube.2.1;focus:NAME -;focus:NAME +;click:NAME FOX"), "the name list: -, FOX, +; FOX picked")
    check(sorted(read()) == ["name.gamecube.2.1=FOX", "name.gamepad.2=FOX"], f"one name on two positions: {read()}")
    check(run(exe, envn, base, "click:NAME gamepad.2;click:NAME -"), "- picked")
    check(read() == ["name.gamecube.2.1=FOX"], f"- unset it: {read()}")
    check(run(exe, envn, base, "open:keyboard;press:KEYBOARD;step:WALK LEAN:1;esc;focus:DISCARD"), "a change on an unnamed keyboard: leaving opens the name entry")
    check(run(exe, envn, base, "open:keyboard;press:KEYBOARD;step:WALK LEAN:1;esc;esc;focus:GAMECUBE"), "closing again discards and leaves to the controller page")
    check(not os.path.isdir(os.path.join(names, "controls", "names", "WALK")) and "name.keyboard.1=WALK" not in read(), "nothing kept")
    check(run(exe, envn, base, "open:keyboard;press:KEYBOARD;step:WALK LEAN:1;esc;type:walk;enter;focus:GAMECUBE"), "a name given keeps the change and leaves")
    kb = os.path.join(names, "controls", "names", "WALK", "keyboard.toml")
    check("name.keyboard.1=WALK" in read() and os.path.exists(kb) and "walk = 50" in open(kb).read(), "WALK on the keyboard, its walk lean 50")
    check(run(exe, envn, base, "open:keyboard;press:KEYBOARD;step:WALK LEAN:1;b;focus:GAMECUBE"), "a named layout: saved as you go, nothing blocks the leave")
    check("walk = 55" in open(kb).read(), "the named layout saved at once (55)")
    check(run(exe, envn, base, "open:keyboard;press:KEYBOARD;press:MOD X;step:MODX C LEFT ANGLE:1;step:MODX C LEFT ANGLE:1;"
                               "step:MODX HORIZONTAL STRENGTH:-1;press:MOD Y;step:MODY SHIELD DOWN ANGLE:-1;hold:left+up+modx+cleft"),
          "the angles stepped on the MOD X and MOD Y tabs")
    t = open(kb).read()
    check('modx_c_left = "32.26 0.9262"' in t and 'modx_horizontal = "0.6500"' in t and 'mody_shield_down = "59.28 0.9862"' in t
          and "modx_diagonal" not in t, f"the angles saved with the layout, only the changed ones: {t[t.find('[keys]'):]!r}")
    check(not run(exe, envn, base, "open:keyboard;press:KEYBOARD;step:REACH UP:-1"), "no stick reach any more")
    check(run(exe, envn, base, "open:keyboard;press:KEYBOARD;press:RESTORE DEFAULT KEYS"), "RESTORE DEFAULT KEYS")
    t = open(kb).read()
    check("modx_" not in t and "mody_" not in t, "the angles back to the defaults")
    shutil.rmtree(base, ignore_errors=True)
    print("FAILED" if FAILS else "all ok")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
