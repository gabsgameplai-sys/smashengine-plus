#!/usr/bin/env python3
"""The move audit's grabs under two process environments: the same JSON lines, and the grabs catch.

The 2026-12-20 Ultimate move audit read Ryu's, Ken's, Terry's, Kazuya's and Bayonetta's grabs as catching or whiffing
with the process environment (research/ultimate/audit/moves-2026-12-20.md, "Determinism"). Two machines that disagree
on a grab desync in netplay, so this runs the same moves under a minimal environment and under a padded, reordered
one with the allocator's scribbling on (macOS MallocPreScribble / MallocScribble, harmless elsewhere), and requires
the lines to be equal. It also requires the grabs to catch: the audit's setup left Ryu and Ken facing away
from the copy (R6-U-DETERMINISM), and Bayonetta's catch did not take the legs' hurtboxes.

    tools/dev/test_moveaudit_env.py BUILD_DIR      (ctest: tools_moveaudit_env; SKIPs without the game data)
"""
import json
import os
import subprocess
import sys

# the variables the tools read their data paths from; everything else is left out of the minimal environment
KEEP = ("HOME", "PATH", "SM_CACHE_DIR", "SM_TRACES", "SM_GAMEDATA_DIR", "ULT_ARC", "ULT_LABELS_DIR", "ULTX", "SM",
        "SM4SH_WUA", "SM4SH_IMG", "TMPDIR")

CASES = [
    ("ultimate", "ryu,ken,dolly,demon,bayonetta", "fthrow"),
    ("ultimate", "ryu,ken", "dash_attack"),
    ("sm4sh", "ryu,bayonetta", "fthrow"),
]


def envs():
    base = {k: os.environ[k] for k in KEEP if k in os.environ}
    base["SDL_AUDIO_DRIVER"] = "dummy"
    small = dict(base)
    big = {"ZZ_PAD": "x" * 5000, "MallocPreScribble": "1", "MallocScribble": "1", "A_PAD": "y" * 777}
    big.update(reversed(list(base.items())))   # (another size and another order)
    return small, big


def run(build, game, fighters, move, env):
    exe = os.path.join(build, f"frontend_{game}_moveaudit")
    p = subprocess.run([exe, "--fighter", fighters, "--move", move], env=env, capture_output=True, text=True, timeout=600)
    if "SKIP" in p.stdout:
        return None
    return [ln for ln in p.stdout.splitlines() if ln.startswith("{")]


def main():
    build = sys.argv[1] if len(sys.argv) > 1 else "build-fe"
    small, big = envs()
    bad = 0
    ran = 0
    for game, fighters, move in CASES:
        a = run(build, game, fighters, move, small)
        b = run(build, game, fighters, move, big)
        if a is None or b is None:
            print(f"SKIP: {game}: no game data")
            continue
        ran += 1
        if a != b:
            print(f"FAIL: {game} {fighters} {move}: the lines differ between the two environments")
            for x, y in zip(a, b):
                if x != y:
                    print("  small:", x[:200])
                    print("  big:  ", y[:200])
                    break
            bad += 1
        for ln in a:
            d = json.loads(ln)
            if d.get("header"):
                continue
            if not d.get("entered") or not d.get("hit"):
                print(f"FAIL: {game} {d['fighter']} {d['move']}: entered {d.get('entered')}, hit {d.get('hit')}")
                bad += 1
    print(f"{ran} cases, {bad} failures")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
