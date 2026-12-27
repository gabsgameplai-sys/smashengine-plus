#!/usr/bin/env python3
"""test_app_split_fx.py: Half n Half's second bodies play their own game's effects (ctest tools_app_split_fx; research/crossgame.md
§18.13). Headless, nothing audible.

A Half n Half player is a pair (MatchDesc.slot the first pick, MatchDesc.rot the pair). The match's effect adapters were built from
the first picks alone, so a second body of a game no first pick had played no effects at all (the playtest of 2026-12-23: Ultimate
Roy beside Melee Link, his up smash and Blazer with nothing on them). For each case two players play a script ($SM_DEMO_SCRIPT,
cross_script): each walks over the line into the other half, jabs and smashes there, and walks home, ten times; each pair's second
fighter is of a game that is neither a first pick's nor a stage's, so the second bodies play. For every such game: its adapter is
built, the bodies' effect events reach it and it starts effects. (--demo-fight's players only close in: they met in one half and
one second body never played once a revival came back in its own half, research/crossgame.md §18.14.)

Skips (77) without the binary or when a case's games aren't open. About 15 s.

    tools/test_app_split_fx.py [SMASHENGINE]
"""
import os, re, shutil, subprocess, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SKIP = 77
FAILS = []

# (the --split argument, the games whose effects only the second bodies can play)
CASES = [
    ("melee:link+ultimate:roy@ssb64:dl,melee:fox+brawl:mario@melee:fd", ["ultimate", "brawl"]),
    ("ultimate:mario+ssb64:link@ultimate:fd,brawl:fox+sm4sh:mario@brawl:bf", ["ssb64", "sm4sh"]),
    ("ssb64:mario+melee:fox@ultimate:fd,sm4sh:mario+melee:marth@brawl:bf", ["melee"]),
]
# each adapter's ready line and its end-of-match stats: (events, started)
READY = {"ssb64": r"effects: SSB64 effects for \d+ fighters: ready", "melee": r"effects: Melee effects for .* fighters: ready",
         "brawl": r"effects: Brawl effects for \d+ fighters.*: ready", "sm4sh": r"effects: Smash 4 effects: ready",
         "ultimate": r"effects: Ultimate effects for \d+ fighters: ready"}
STATS = {"ssb64": r"effects: SSB64: (\d+) effect events .*?, (\d+) particle effects",
         "melee": r"effects: match: (\d+) effect events .*?, (\d+) model effects",
         "brawl": r"effects: Brawl: (\d+) effect events .*?, (\d+) effects started",
         "sm4sh": r"effects: Smash 4: (\d+) effect requests .*?, (\d+) started",
         "ultimate": r"effects: Ultimate: (\d+) effect events .*?, (\d+) effects started"}


def cross_script(path):
    """The players' script: each walks over the line (P1 right, P2 left), jabs eight times and forward smashes in the other half,
    then walks home and jabs; every 300 ticks from GO (75-tick walks: 45 left Ultimate Mario standing on the line), P2 half a cycle after P1 (crossing together, the two bodies met at the line and
    pushed each other back, so neither always got over it)."""
    lines = []
    for c in range(10):
        for port, d in ((0, 1), (1, -1)):
            b = c * 300 + (150 if port else 0)
            lines += [f"{b} {port} - {80 * d} 0", f"{b + 75} {port} - 0 0"]
            for k in range(8):
                lines += [f"{b + 80 + k * 12} {port} A 0 0", f"{b + 82 + k * 12} {port} - 0 0"]
            lines += [f"{b + 180} {port} - 0 0 {127 * d} 0", f"{b + 183} {port} - 0 0", f"{b + 200} {port} - {-80 * d} 0",
                      f"{b + 275} {port} - 0 0", f"{b + 285} {port} A 0 0", f"{b + 287} {port} - 0 0"]
    lines.sort(key=lambda ln: int(ln.split()[0]))
    with open(path, "w") as f:
        f.write("\n".join(lines) + "\n")


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "smashengine")
    if not os.path.isfile(exe):
        print(f"SKIP: no {exe}")
        return SKIP
    tmp = tempfile.mkdtemp(prefix="sm_split_fx_")
    ran = 0
    try:
        lib, ini = os.path.join(tmp, "library.txt"), os.path.join(tmp, "settings.ini")
        open(lib, "w").close()
        open(ini, "w").close()
        script = os.path.join(tmp, "cross.txt")
        cross_script(script)
        env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SMASHENGINE_SETTINGS=ini, SM_DEMO_SCRIPT=script)
        for i, (split, games) in enumerate(CASES):
            cmd = [exe, "--library", lib, "--log-dir", os.path.join(tmp, "logs"), "--no-pads", "--split", split,
                   "--screenshot", os.path.join(tmp, f"case{i}.png"), "--ticks", "3000"]
            r = subprocess.run(cmd, cwd=ROOT, env=env, capture_output=True, text=True, timeout=300)
            log = r.stdout + r.stderr
            if r.returncode != 0 and ("isn't open" in log or "isn't runnable" in log or "no such playable" in log):
                print(f"skip {split}: its games aren't all open")
                continue
            check(r.returncode == 0, f"{split}: the run ends cleanly (exit {r.returncode})")
            if r.returncode != 0:
                print("\n".join(log.splitlines()[-15:]))
                continue
            ran += 1
            for g in games:
                check(re.search(READY[g], log) is not None, f"{split}: the {g} adapter is built for the second bodies")
                m = re.search(STATS[g], log)
                ev, st = (int(m.group(1)), int(m.group(2))) if m else (0, 0)
                check(ev > 0 and st > 0, f"{split}: the {g} second body's effects play ({ev} events, {st} started)")
    finally:
        if not os.environ.get("SM_TEST_KEEP"):
            shutil.rmtree(tmp, ignore_errors=True)
        else:
            print(f"kept {tmp}")
    if not ran:
        print("SKIP: no case's games open")
        return SKIP
    print(f"{'FAIL' if FAILS else 'ok'}: {ran} cases, {len(FAILS)} failures")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
