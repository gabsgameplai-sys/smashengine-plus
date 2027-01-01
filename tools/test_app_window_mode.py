#!/usr/bin/env python3
"""test_app_window_mode.py: SETTINGS > INTERFACE > WINDOW MODE (WINDOWED / FULLSCREEN / BORDERLESS; app/overlay.c, settings.c,
main.c) driven headless (ctest tools_app_window_mode).

smashengine --headless --shell-screen settings --shell-nav "STEP;..." with $SMASHENGINE_SETTINGS in a fresh folder:
  1. WINDOW MODE is a row of the INTERFACE tab only (the VIDEO tab's old FULLSCREEN row is gone); it steps through WINDOWED,
     FULLSCREEN and BORDERLESS both ways (wrapping) and saves window_mode in settings.ini (no `fullscreen` key);
  2. RESET TO DEFAULTS goes back to WINDOWED;
  3. the tab's Portuguese strings (MODO DA JANELA / JANELA / TELA CHEIA / SEM BORDAS) follow LANGUAGE;
  4. --fullscreen overrides the mode for the run;
  5. an older settings file's `fullscreen=1` is read as FULLSCREEN (window_mode=1), `fullscreen=0` as WINDOWED, a bad
     window_mode is sanitized, and --fullscreen / --window-pos override a saved mode (a live launch with a fresh cache saves the
     probed quality tier and with it the settings: no screenshot run, so the file is really read).
Nothing audible, no window, an empty library and fresh cache/settings folders. Skips (77) without the binary. About 10 s.

    tools/test_app_window_mode.py [SMASHENGINE]   (default: build-fe/smashengine)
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


def settings_kv(path):
    kv = {}
    if os.path.exists(path):
        for line in open(path):
            if "=" in line:
                k, v = line.rstrip("\n").split("=", 1)
                kv[k] = v
    return kv


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def run_shot(exe, env, base, shot, args, nav):
    """A screenshot run of the shell alone: the nav drives the settings page, then the app saves the dirty settings."""
    cmd = [exe, "--library", os.path.join(base, "library.txt"), "--log-dir", os.path.join(base, "logs"), "--no-pads", "--headless",
           "--screenshot", shot, "--shell-screen", "settings", "--shell-nav", nav] + args
    p = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=180)
    bad = [l for l in p.stdout.splitlines() if "shell-nav:" in l]
    return p.returncode == 0 and os.path.exists(shot) and not bad, bad, p.stdout


def run_live(exe, base, ini):
    """A live headless launch to the menu (no --screenshot, so settings.ini is really read): the first launch's quality probe
    saves the settings file again once perfgov_init has run."""
    cache = tempfile.mkdtemp(prefix="cache_", dir=base)
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SM_LAUNCH_PROBE="menu", SM_CACHE_DIR=cache,
               SMASHENGINE_SETTINGS=ini)
    for k in ("SSB64_ROM", "MELEE_ISO", "BRAWL_ISO", "SM4SH_WUA", "SM4SH_IMG", "ULT_ARC", "SM_GAMEDATA_DIR", "SM_THEMES_DIR"):
        env.pop(k, None)
    cmd = [exe, "--headless", "--no-pads", "--library", os.path.join(base, "library.txt"), "--log-dir", os.path.join(base, "logs")]
    p = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=180)
    return p.returncode == 0 and "menu ready" in p.stdout, p.stdout


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "smashengine")
    if not os.path.exists(exe):
        print(f"skip: no smashengine ({exe})")
        return SKIP
    base = tempfile.mkdtemp(prefix="appwindowmode_", dir="/tmp/smashengine" if os.path.isdir("/tmp/smashengine") else None)
    os.makedirs(os.path.join(base, "logs"))
    open(os.path.join(base, "library.txt"), "w").close()
    shot = os.path.join(base, "shot.png")
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SM_SHELL_DEBUG="0")

    print("1. the row is in INTERFACE only, and cycles and saves window_mode")
    ini = os.path.join(base, "s1.ini")
    env1 = dict(env, SMASHENGINE_SETTINGS=ini)
    ok, bad, _ = run_shot(exe, env1, base, shot, [], "focus:WINDOW MODE")
    check(len(bad) == 1 and "WINDOW MODE" in bad[0], "on VIDEO there is no WINDOW MODE row (the old FULLSCREEN row is gone)")
    ok, bad, _ = run_shot(exe, env1, base, shot, [], "focus:FULLSCREEN")
    check(not ok and len(bad) == 1, "no FULLSCREEN row under VIDEO either")
    check(not os.path.exists(ini) or settings_kv(ini).get("window_mode") is None, "nothing saved by an untouched page")
    ok, bad, log = run_shot(exe, env1, base, shot, [],
                            "press:INTERFACE;focus:WINDOW MODE;step:WINDOW MODE:1;press:BACK")
    check(ok, f"INTERFACE > WINDOW MODE found and stepped (every stop found){': ' + str(bad) if bad else ''}")
    kv = settings_kv(ini)
    check(kv.get("window_mode") == "1", f"WINDOWED stepped up is FULLSCREEN (window_mode={kv.get('window_mode')})")
    check("fullscreen" not in kv, "the old fullscreen key is no longer written")
    # (a screenshot run starts from the default settings: each run steps from WINDOWED)
    ok, bad, _ = run_shot(exe, env1, base, shot, [], "press:INTERFACE;step:WINDOW MODE:1;step:WINDOW MODE:1;press:BACK")
    check(ok and settings_kv(ini).get("window_mode") == "2", "two steps up from WINDOWED is BORDERLESS (window_mode=2)")
    ok, bad, _ = run_shot(exe, env1, base, shot, [], "press:INTERFACE;step:WINDOW MODE:1;step:WINDOW MODE:1;step:WINDOW MODE:1;press:BACK")
    check(ok and settings_kv(ini).get("window_mode") == "0", "three steps up: BORDERLESS wraps to WINDOWED (window_mode=0)")
    ok, bad, _ = run_shot(exe, env1, base, shot, [], "press:INTERFACE;step:WINDOW MODE:-1;press:BACK")
    check(ok and settings_kv(ini).get("window_mode") == "2", "WINDOWED stepped down wraps to BORDERLESS (window_mode=2)")

    print("2. RESET TO DEFAULTS goes back to WINDOWED")
    ok, bad, log = run_shot(exe, env1, base, shot, [],
                            "press:INTERFACE;step:WINDOW MODE:1;press:RESET TO DEFAULTS;focus:WINDOW MODE;press:BACK")
    check(ok and settings_kv(ini).get("window_mode") == "0", "RESET TO DEFAULTS restores WINDOWED (window_mode=0)")

    print("3. the Portuguese strings follow LANGUAGE")
    ini_pt = os.path.join(base, "pt.ini")
    env_pt = dict(env, SMASHENGINE_SETTINGS=ini_pt)
    ok, bad, log = run_shot(exe, env_pt, base, shot, [],
                            "press:INTERFACE;step:LANGUAGE:1;focus:MODO DA JANELA;step:MODO DA JANELA:1;press:VOLTAR")
    kv = settings_kv(ini_pt)
    check(ok and kv.get("ui.lang") == "1" and kv.get("window_mode") == "1",
          f"LANGUAGE -> PORTUGUES BRASIL shows MODO DA JANELA and it steps to TELA CHEIA (ui.lang={kv.get('ui.lang')}, window_mode={kv.get('window_mode')})")

    print("4. --fullscreen overrides the mode for the run")
    ini_cli = os.path.join(base, "cli.ini")
    env_cli = dict(env, SMASHENGINE_SETTINGS=ini_cli)
    ok, bad, _ = run_shot(exe, env_cli, base, shot, ["--fullscreen"], "press:INTERFACE;step:WINDOW MODE:1;press:BACK")
    check(ok and settings_kv(ini_cli).get("window_mode") == "2",
          "--fullscreen starts at FULLSCREEN, so one step up lands on BORDERLESS (window_mode=2)")

    print("5. older files, bad values, and the command line's overrides on a real read")
    # (no --screenshot: the app loads the file; the fresh cache makes perfgov_init save the probed tier, rewriting the file)
    cases = [
        ("old_fullscreen_1", "version=12\nfullscreen=1\n", [], "1", "an older file's fullscreen=1 is FULLSCREEN"),
        ("old_fullscreen_0", "version=12\nfullscreen=0\n", [], "0", "an older file's fullscreen=0 is WINDOWED"),
        ("new_borderless", "version=13\nwindow_mode=2\n", [], "2", "window_mode=2 stays BORDERLESS"),
        ("bad_value", "version=13\nwindow_mode=9\n", [], "0", "a bad window_mode falls back to WINDOWED"),
        ("cli_fullscreen", "version=13\nwindow_mode=2\n", ["--fullscreen"], "1", "--fullscreen overrides a saved BORDERLESS to FULLSCREEN for the run"),
        ("cli_window_pos", "version=13\nwindow_mode=1\n", ["--window-pos", "10,10"], "0", "--window-pos overrides a saved FULLSCREEN to WINDOWED for the run"),
    ]
    for name, text, extra, want, what in cases:
        ci = os.path.join(base, name + ".ini")
        write(ci, text)
        if extra:
            cache = tempfile.mkdtemp(prefix="cache_", dir=base)
            e = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SM_LAUNCH_PROBE="menu", SM_CACHE_DIR=cache,
                     SMASHENGINE_SETTINGS=ci)
            for k in ("SSB64_ROM", "MELEE_ISO", "BRAWL_ISO", "SM4SH_WUA", "SM4SH_IMG", "ULT_ARC", "SM_GAMEDATA_DIR", "SM_THEMES_DIR"):
                e.pop(k, None)
            cmd = [exe, "--headless", "--no-pads", "--library", os.path.join(base, "library.txt"),
                   "--log-dir", os.path.join(base, "logs")] + extra
            p = subprocess.run(cmd, env=e, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=180)
            ok = p.returncode == 0 and "menu ready" in p.stdout
            log = p.stdout
        else:
            ok, log = run_live(exe, base, ci)
        kv = settings_kv(ci)
        check(ok and kv.get("window_mode") == want and "fullscreen" not in kv,
              f"{what} (window_mode={kv.get('window_mode')}, saved={'window_mode' in kv})")
        if not ok:
            print(log[-1500:])

    shutil.rmtree(base, ignore_errors=True)
    print("test_app_window_mode: " + ("FAILED: " + "; ".join(FAILS) if FAILS else "ok"))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
