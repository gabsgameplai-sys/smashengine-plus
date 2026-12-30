#!/usr/bin/env python3
"""test_app_sm4sh_matches.py: several Smash 4 matches with different fighters in ONE app process, each the same as a fresh one
(ctest tools_app_sm4sh_matches).

The 2026-12-28 playtest found the same fighter behaving differently from one launch to the next (Luigi T-posed and gone at the
start, Mario's Fireball without gravity and a wall on Final Destination, Samus not launching): the match's assets had been built
from bytes of other files, because the .wua archive's reader was shared by threads without a lock (docs/PLAYTEST.md §16). This
runs what a playtest's app does across matches, with the main thread's HUD, signs, names and effects reading the archive while the
importer builds each match: one headless process, a four-player Smash 4 match whose opponents change twice (--rotate-list,
--rotate-at: a restart with three new fighters, loaded as any match is), the app's bot on every lane, every match recorded
(--notes-dir). Then each recorded match is replayed in a fresh process, which builds its assets again from nothing:
  - the replay's assets hash is the recording's (the long-running process loaded the same data a fresh one does),
  - the snapshot and every tick's checksum match (it played the same).
Nothing audible (SDL's dummy audio driver), no window (headless), no pads, the app's own empty library, log and notes folders.
Skips (77) without the binary or Smash 4's data. About two minutes.

    tools/test_app_sm4sh_matches.py [SMASHENGINE]   (default: build-fe/smashengine)
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SKIP = 77
FAILS = []
PLAYERS = "sm4sh:luigi,sm4sh:fox,sm4sh:mario,sm4sh:pikachu"
ROTATE = "sm4sh:samus,sm4sh:kirby,sm4sh:yoshi,sm4sh:donkey_kong,sm4sh:sheik,sm4sh:ness"
ROTATE_AT = (700, 1400)
QUIT_AT = 2100


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "smashengine")
    if not os.path.exists(exe):
        print(f"skip: no smashengine ({exe})")
        return SKIP
    tmp = tempfile.mkdtemp(prefix="sm4shmatches_", dir="/tmp/smashengine" if os.path.isdir("/tmp/smashengine") else None)
    lib = os.path.join(tmp, "library.txt")
    open(lib, "w").close()
    notes = os.path.join(tmp, "notes")
    log = os.path.join(tmp, "logs")
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SMASHENGINE_SETTINGS=os.path.join(tmp, "settings.ini"))
    env.pop("SM_NOTES", None)
    base = [exe, "--headless", "--library", lib, "--log-dir", log, "--no-pads"]
    try:
        r = subprocess.run(base + ["--players", PLAYERS, "--bots", "1,2,3,4", "--rotate-list", ROTATE, "--rotate-at",
                                   ",".join(str(t) for t in ROTATE_AT), "--notes-dir", notes, "--quit-at", str(QUIT_AT)],
                           env=env, capture_output=True, text=True, timeout=900)
        out = r.stdout + r.stderr
        if "notes: recording this match into" not in out:
            print(out[-1500:])
            print("skip: no Smash 4 match was recorded (no Smash 4 data?)")
            return SKIP
        check(r.returncode == 0, f"the app exits cleanly ({r.returncode})")
        check(out.count("playtest: rotate (script): batch") == len(ROTATE_AT), "both rotations restarted the match")
        dirs = sorted(os.path.join(notes, d) for d in os.listdir(notes)) if os.path.isdir(notes) else []
        check(len(dirs) == 1 + len(ROTATE_AT), f"one recorded folder per match ({[os.path.basename(d) for d in dirs]})")
        fighters = set()
        for d in dirs:
            with open(os.path.join(d, "setup.json")) as f:
                setup = json.load(f)
            names = [p["fighter"] for p in setup["players"]]
            fighters.update(names)
            check(all(p["game"] == "sm4sh" for p in setup["players"]) and len(names) == 4, f"{os.path.basename(d)}: four Smash 4 fighters")
            r2 = subprocess.run(base + ["--replay", d], env=dict(env, SM_NOTES="off"), capture_output=True, text=True, timeout=600)
            o2 = r2.stdout + r2.stderr
            tag = f"{'-'.join(n.lower() for n in names)}"
            check("assets hash differs" not in o2, f"{tag}: a fresh process builds the assets the long-running one did ({setup['assets_hash']})")
            check("the same)" in o2, f"{tag}: the snapshot's checksum is the recording's")
            check("every checksum matched" in o2 and "DIVERGED" not in o2,
                  f"{tag}: every tick's checksum matched" + ("" if "every checksum matched" in o2 else
                                                           f" ({[l for l in o2.splitlines() if 'DIVERGED' in l][:1]})"))
        check(len(fighters) == 10, f"ten different fighters over the matches ({sorted(fighters)})")
    finally:
        if not FAILS:
            shutil.rmtree(tmp, ignore_errors=True)
        else:
            print(f"(kept {tmp})")
    print(f"{'FAILED' if FAILS else 'passed'}: {len(FAILS)} failure(s)")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
