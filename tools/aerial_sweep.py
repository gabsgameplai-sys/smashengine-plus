#!/usr/bin/env python3
"""The aerial-direction sweep: every fighter of a game jumps (short hop and full hop, facing right and left) and attacks
toward a direction relative to its facing (the C-stick; the main stick then the attack button; both on one tick), and
the aerial it plays must be the one asked for: the back air for an input away from the facing, never the forward or the
neutral air. The playtest of 2026-12-30 (note 8) asked for it after back airs came out wrong in Smash 4.

  aerial_sweep.py [GAME ...] [--dir b|f|n|hi|lw|all] [--fighters a,b] [--delays 4,14] [-j N] [--bin SMAERIAL]

GAME defaults to sm4sh and ultimate (melee, brawl, ssb64 work too). One smaerial process per fighter (tools/specials/
smaerial.c, our own sim, headless, nothing audible). Prints each wrong run and a summary per game; exit 1 when any run
was wrong, 77 when no game's data is there.
"""
import argparse
import concurrent.futures as cf
import os
import subprocess
import sys
import re
import tomllib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools", "dev"))
import smdev_lib as L  # noqa: E402


def roster(game):
    """Every playable pick of the game, forms included and partners left out (fuzz.py's / specials.py's roster)."""
    with open(os.path.join(ROOT, "data", "fighters.toml"), "rb") as f:
        m = tomllib.load(f)["fighter"]
    partners = {e[game].get("partner") for e in m.values() if isinstance(e.get(game), dict)}
    out = []
    for e in m.values():
        g = e.get(game)
        if not isinstance(g, dict) or "kind" not in g:
            continue
        if e.get("playable", True) is False or g["kind"] in partners or g.get("status") == "broken":
            continue
        if game == "brawl" and g["kind"] == "poketrainer":
            continue
        if g["kind"] not in out:
            out.append(g["kind"])
    return out


# The fighters whose aerial toward a direction is their own status, not the common air attack's motion: what smaerial prints for it
# instead (its [status, motion] note) is right when it matches. Min Min's forward and back airs are her ARMS statuses, the back one
# the "twist" (lua2cpp_tantan, run by the interpreter); Mega Man's neutral air is the Mega Buster; Steve's up and down airs are his own.
EXPECTED = {
    ("ultimate", "tantan", "f"): r"\[attack_legs_jump_",
    ("ultimate", "tantan", "b"): r"\[attack_legs_twist_jump_",
    ("ultimate", "rockman", "n"): r"got other",
    ("sm4sh", "rockman", "n"): r"got other",
    ("ultimate", "pickel", "n"): r"got other",
    ("ultimate", "pickel", "hi"): r"got other",
    ("ultimate", "pickel", "lw"): r"got none",
}


def expected(game, kind, line):
    m = re.search(r" want (\w+) ", line)
    pat = EXPECTED.get((game, kind, m.group(1) if m else ""))
    return bool(pat and re.search(pat, line))


def run_one(binp, game, kind, d, delay):
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0")
    r = subprocess.run([binp, "--game", game, "--p", kind, "--dir", d, "--delay", str(delay)], capture_output=True, text=True, env=env,
                       timeout=600)
    return kind, delay, r.returncode, r.stdout, r.stderr[-300:]


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("games", nargs="*", default=["sm4sh", "ultimate"])
    ap.add_argument("--dir", default="b", help="the aerial asked for: b (default), f, n, hi, lw or all")
    ap.add_argument("--fighters", help="a comma list instead of the roster")
    ap.add_argument("--delays", default="4,14", help="ticks after leaving the floor the input comes (default 4,14: the rise and the fall)")
    ap.add_argument("-j", type=int, default=3)
    ap.add_argument("--bin")
    a = ap.parse_args()
    binp = a.bin or L.tool("smaerial")
    bad = 0
    skipped = 0
    for game in a.games:
        kinds = a.fighters.split(",") if a.fighters else roster(game)
        wrong, failed, runs, game_skipped = [], [], 0, False
        jobs = [(k, int(dl)) for k in kinds for dl in a.delays.split(",")]
        with cf.ThreadPoolExecutor(max_workers=a.j) as ex:
            for kind, delay, rc, out, err in ex.map(lambda kd: run_one(binp, game, kd[0], a.dir, kd[1]), jobs):
                if rc == 77:
                    game_skipped = True
                    continue
                for line in out.splitlines():
                    if ": " in line and line.endswith(" wrong"):
                        runs += int(line.rsplit(": ", 1)[1].split()[0])
                    elif "FAIL" in line and not expected(game, kind, line):
                        wrong.append(f"{line} (input {delay} ticks after the take-off)")
                if rc not in (0, 1) or (rc == 1 and not any("FAIL" in x for x in out.splitlines())):
                    failed.append(f"{game} {kind}: exit {rc} {err.strip()}")
        if game_skipped:
            skipped += 1
            print(f"{game}: SKIP (no game data)")
            continue
        for line in wrong + failed:
            print(line)
        print(f"{game}: {len(kinds)} fighters, {runs} runs, {len(wrong)} wrong, {len(failed)} failed")
        bad += len(wrong) + len(failed)
    if skipped == len(a.games):
        return 77
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
