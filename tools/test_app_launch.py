#!/usr/bin/env python3
"""test_app_launch.py: a warm launch reads no theme file for its hash and finds the room's background flames made (ctest
tools_app_launch; research/perf/launch.md).

Two launches to the main menu ($SM_LAUNCH_PROBE=menu: the app quits once the shell is drawn) with the same fresh cache folder
($SM_CACHE_DIR), a themes folder of its own beside the shipped samples (two themes, and a night playlist of one library song:
every theme carries it), a fresh settings file and an empty library:
  1. the first launch reads the theme files for their hashes ("themes: ... (N files read for their hashes)", N > 0) and keeps the
     room background's first flames in the cache (ui/bgflames);
  2. the second reads none (N = 0), the same themes listed, and its load trace reaches "menu ready".
Nothing audible (SDL's dummy audio driver), no window (headless), no game data (the games' variables cleared). Skips (77) without
the binary. About 5 s.

    tools/test_app_launch.py [SMASHENGINE]   (default: build-fe/smashengine)
"""
import glob
import os
import re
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


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def launch(exe, base, env):
    cmd = [exe, "--headless", "--no-pads", "--library", os.path.join(base, "library.txt"), "--log-dir", os.path.join(base, "logs"),
           "--themes-dir", os.path.join(base, "themes")]
    p = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=180)
    return p.returncode, p.stdout


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "smashengine")
    if not os.path.exists(exe):
        print(f"skip: no smashengine ({exe})")
        return SKIP
    base = tempfile.mkdtemp(prefix="sm_launch_")
    try:
        themes = os.path.join(base, "themes")
        # a library song (songs.toml) both fixture themes name; its bytes are any (the hash is of the file)
        os.makedirs(os.path.join(themes, "songs"))
        with open(os.path.join(themes, "songs", "fixture.wav"), "wb") as f:
            f.write(bytes((i * 37 + 11) & 0xFF for i in range(200000)))
        write(os.path.join(themes, "songs.toml"), 'version = 1\n\n[song.fixture]\nfile = "songs/fixture.wav"\ntitle = "Fixture"\nartist = "Test"\n')
        write(os.path.join(themes, "playlist.toml"), 'version = 1\nnight = ["fixture"]\n')   # (every theme carries the night playlist's songs)
        for name in ("launch_fixture_a", "launch_fixture_b"):
            write(os.path.join(themes, name, "theme.toml"), f'name = "{name.upper()}"\nversion = 1\n')
        write(os.path.join(base, "library.txt"), "# smashengine game library v1\n")
        env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SM_LAUNCH_PROBE="menu", SM_CACHE_DIR=os.path.join(base, "cache"),
                   SMASHENGINE_SETTINGS=os.path.join(base, "settings.ini"))
        for k in ("SSB64_ROM", "MELEE_ISO", "BRAWL_ISO", "SM4SH_WUA", "SM4SH_IMG", "ULT_ARC", "SM_GAMEDATA_DIR", "SM_THEMES_DIR"):
            env.pop(k, None)
        logs = []
        for run in (1, 2):
            rc, out = launch(exe, base, env)
            logs.append(out)
            m = re.search(r"^themes: (\d+) from .* \((\d+) files read for their hashes\)", out, re.M)
            check(rc == 0, f"launch {run}: exits 0 (got {rc})")
            check(m is not None, f"launch {run}: the themes line says how many files were read for their hashes")
            check("load: launch probe" in out and "menu ready" in out, f"launch {run}: the load trace reaches the menu")
            if not m:
                print(out[-3000:])
                continue
            n, read = int(m.group(1)), int(m.group(2))
            if run == 1:
                first_n = n
                check(read > 0, f"launch 1: the theme files read for their hashes ({read})")
                check(glob.glob(os.path.join(base, "cache", "ui", "bgflames", "*.smc")) != [] or "prewarm:" not in out,
                      "launch 1: the room background's first flames kept in the cache")
            else:
                check(n == first_n, f"launch 2: the same {first_n} themes ({n})")
                check(read == 0, f"launch 2: no theme file read for its hash ({read})")
        if FAILS:
            for i, out in enumerate(logs):
                print(f"--- launch {i + 1}'s output (end)")
                print(out[-2500:])
    finally:
        shutil.rmtree(base, ignore_errors=True)
    print("test_app_launch: " + ("FAILED: " + "; ".join(FAILS) if FAILS else "ok"))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
