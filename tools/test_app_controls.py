#!/usr/bin/env python3
"""test_app_controls.py: the controls screen (research/ui/controls_plan.md §5; app/ctlscreen.h) driven headless (ctest tools_app_controls).

smashengine --headless --shell-screen controls --shell-nav "STEP;..." (the shell's UI driver, shell.h shell_drive: stops found by
their labels, a step a frame) in a fresh settings folder ($SMASHENGINE_SETTINGS: never the user's), then the profile files read
back:
  0. old settings: a version-5 pad remap into P1's profile, then the profiles into controller names (P1's three layouts, P1 on the
     positions port 1 had);
  1. the names through the UI with no device: NEW (typed in lower case: kept upper case), DELETE with its confirmation;
  2. inherited and overridden values in a name's GameCube layout: a button and a gameplay option overridden on Melee's tab (only
     those fields under [melee]), the button's reset to All games, All games' own change, "copy this game's overrides to another
     game"; the TYPE step to the keyboard layout, untouched;
  2b. INPUT DELAY stepped on Ultimate's and Melee's tabs, saved per game;
  3. a capture of every tab over the layout of (2).
Nothing audible (SDL's dummy audio driver), no window (headless), no game data (an empty library), the app's own log folder.
Skips (77) without the binary. About 15 s.

    tools/test_app_controls.py [SMASHENGINE [OUT_DIR]]   (default: build-fe/smashengine; captures into OUT_DIR, default a temp folder)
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
TABS = ["all", "ssb64", "melee", "brawl", "sm4sh", "ultimate"]


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


def tables(path):
    """A profile file as {table: {key: value}} (the strict subset ctlprofile.c writes)."""
    out, cur = {}, ""
    try:
        text = open(path).read()
    except OSError:
        return None
    for line in text.splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        if line.startswith("["):
            cur = line.strip("[]")
            out.setdefault(cur, {})
            continue
        k, _, v = line.partition("=")
        out.setdefault(cur, {})[k.strip()] = v.strip().strip('"')
    return out


def run(exe, env, base, shot, args, nav=None):
    cmd = [exe, "--library", os.path.join(base, "library.txt"), "--log-dir", os.path.join(base, "logs"), "--no-pads", "--headless",
           "--screenshot", shot] + args
    if nav:
        cmd += ["--shell-nav", nav]
    p = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=300)
    bad = [l for l in p.stdout.splitlines() if "shell-nav:" in l]
    for l in bad:
        print("   " + l)
    return p.returncode == 0 and not bad and os.path.exists(shot)


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "smashengine")
    if not os.path.exists(exe):
        print(f"skip: no smashengine ({exe})")
        return SKIP
    tmp = tempfile.mkdtemp(prefix="appcontrols_", dir="/tmp/smashengine" if os.path.isdir("/tmp/smashengine") else None)
    out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(tmp, "shots")
    os.makedirs(out, exist_ok=True)
    os.makedirs(os.path.join(tmp, "logs"), exist_ok=True)
    open(os.path.join(tmp, "library.txt"), "w").close()
    settings = os.path.join(tmp, "settings")
    os.makedirs(settings)
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SMASHENGINE_SETTINGS=os.path.join(settings, "settings.ini"))
    names = os.path.join(settings, "controls", "names")
    o = lambda n: os.path.join(out, n)

    print("0. old settings: the device screen's pad remap (before version 6) into a profile, then the profiles into names (version 8)")
    old = os.path.join(tmp, "old")
    os.makedirs(old)
    with open(os.path.join(old, "settings.ini"), "w") as f:   # (pad slot 1, bound to P1 by default: B sends X, Z nothing, deadzone 8)
        f.write("version=5\n" + "".join(f"pad.0.map.{b}={b}\n" for b in (0, 2, 3, 5, 6, 7)) + "pad.0.map.1=2\npad.0.map.4=-1\npad.0.deadzone=8\n")
    env0 = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SMASHENGINE_SETTINGS=os.path.join(old, "settings.ini"))
    check(run(exe, env0, tmp, o("00_migrated.png"), ["--shell-screen", "controls"]), "ran on the old settings")
    for ty in ("gamecube", "gamepad", "keyboard"):
        al = (tables(os.path.join(old, "controls", "names", "P1", ty + ".toml")) or {}).get("all", {})
        check(al.get("map_b") == "jump" and al.get("map_z") == "none" and al.get("deadzone") == "8" and al.get("map_a") == "default",
              f"P1's {ty} layout holds B as JUMP, Z as NONE, deadzone 8: {al.get('map_b')}, {al.get('map_z')}, {al.get('deadzone')}")
    ini = open(os.path.join(old, "settings.ini")).read()
    check(re.search(r"^version=([89]|[1-9][0-9])$", ini, re.M) is not None and "pad.0.map" not in ini, "the settings are version 8 or later and hold no pad remap")
    for k in ("name.keyboard.1=P1", "name.gamepad.1=P1", "name.gamecube.1.1=P1"):
        check(re.search("^" + re.escape(k) + "$", ini, re.M) is not None, f"P1 (port 1's default) is on its positions: {k}")

    print("1. the names (no device: the screen's NAME and TYPE, NEW, DELETE)")
    nav = ";".join([
        f"shot:{o('01_first_visit.png')}",
        "press:NEW", "type:fox", f"shot:{o('02_new_name.png')}", "enter",
        "press:NEW", "type:wolf", "enter",
        f"shot:{o('03_wolf.png')}",
        "press:DELETE", f"shot:{o('05_delete_confirm.png')}", "press:CONFIRM DELETE",
    ])
    check(run(exe, env, tmp, o("06_after_delete.png"), ["--shell-screen", "controls"], nav), "the script ran (every stop found)")
    got = sorted(os.listdir(names)) if os.path.isdir(names) else []
    check(got == ["FOX"], f"FOX made (typed in lower case: upper case), WOLF made then deleted: {got}")
    check(sorted(os.listdir(os.path.join(names, "FOX"))) == ["gamecube.toml", "gamepad.toml", "keyboard.toml"] if got else False,
          "FOX holds a layout per controller type")
    check((tables(os.path.join(names, "FOX", "gamecube.toml")) or {}).get("", {}).get("name") == "FOX", "FOX's file names it")

    print("2. inherited and overridden (FOX's GameCube layout)")
    nav = ";".join([
        "press:MELEE", "step:B:+1", "step:TAP JUMP:+1", "step:UCF 0.84:+1",
        f"shot:{o('07_melee_overrides.png')}",
        "press:RESET B", f"shot:{o('08_melee_reset_b.png')}",
        "press:COPY OVERRIDES",   # (to the next game: Brawl)
        "press:ALL GAMES", "step:A:-1", "step:BUFFER FRAMES:+1", "step:BUFFER FRAMES:+1", "step:BUFFER FRAMES:+1",
        f"shot:{o('09_all_games_changed.png')}",
        "press:SMASH 4", f"shot:{o('10_sm4sh_inherits.png')}",
        "step:TYPE:+1", f"shot:{o('10b_keyboard_type.png')}",   # (on to FOX's keyboard layout: untouched)
    ])
    check(run(exe, env, tmp, o("11_end.png"), ["--shell-screen", "controls"], nav), "the script ran (every stop found)")
    t = tables(os.path.join(names, "FOX", "gamecube.toml")) or {}
    mel, brw, al = t.get("melee", {}), t.get("brawl", {}), t.get("all", {})
    check(mel == {"tapjump": "off", "ucf": "off"}, f"Melee overrides only tap jump and UCF (B reset to All games): {mel}")
    check(brw == mel, f"Melee's overrides copied to Brawl: {brw}")
    check(al.get("map_a") == "none" and al.get("buffer") == "3", f"All games: A to the last action (NONE), buffer 3: map_a={al.get('map_a')} buffer={al.get('buffer')}")
    check(not t.get("sm4sh"), "Smash 4 overrides nothing (it inherits)")
    k = tables(os.path.join(names, "FOX", "keyboard.toml")) or {}
    check(not k.get("melee") and k.get("all", {}).get("map_a") == "default", "FOX's keyboard layout is its own (untouched)")

    print("2b. the input delay (2026-12-18): per game, next to the buffer, saved with the name")
    nav = ";".join(["press:ULTIMATE"] + ["step:INPUT DELAY:+1"] * 6 + [f"shot:{o('12_ultimate_delay.png')}", "press:MELEE",
                                                                      "step:INPUT DELAY:+1", "step:INPUT DELAY:+1", f"shot:{o('13_melee_delay.png')}"])
    check(run(exe, env, tmp, o("14_delay_end.png"), ["--shell-screen", "controls"], nav), "the script ran (every stop found)")
    t = tables(os.path.join(names, "FOX", "gamecube.toml")) or {}
    check(t.get("ultimate", {}).get("delay") == "6" and t.get("melee", {}).get("delay") == "2" and "delay" not in t.get("sm4sh", {}),
          f"saved: Ultimate's delay 6, Melee's 2, no other game's: ultimate={t.get('ultimate')} melee={t.get('melee', {}).get('delay')}")
    check(t.get("all", {}).get("delay") in (None, "default"), "the All games tab keeps no delay")

    print("3. every tab")
    for tab in TABS:
        check(run(exe, env, tmp, o(f"tab_{tab}.png"), ["--shell-screen", f"controls:{tab}"]), f"captured {tab}")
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
