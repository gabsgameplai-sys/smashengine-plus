#!/usr/bin/env python3
"""ctest tools_smdev: every tools/dev/smdev.py subcommand's --help, the trace runners' --help (their --bg flag), and
`smdev selftest` (the parsers and writers on built-in samples). Needs no game data and no emulator; output goes to a
temporary folder."""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
SMDEV = os.path.join(HERE, "smdev.py")
SUBS = ("env", "moves", "script", "ref", "extract", "params", "stage", "sim", "shot", "trace", "claims", "verify", "fuzz", "selftest")


def run(args, env, want=None, not_want=None):
    r = subprocess.run([sys.executable] + args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=env,
                       stdin=subprocess.DEVNULL, timeout=120)
    ok = r.returncode == 0 and (want is None or want in r.stdout) and (not_want is None or not_want not in r.stdout)
    print(f"{'ok  ' if ok else 'FAIL'} {' '.join(os.path.relpath(a, ROOT) if a.startswith(ROOT) else a for a in args)}")
    if not ok:
        print(r.stdout[-2000:])
    return ok


def main():
    with tempfile.TemporaryDirectory(prefix="smdev_test_") as tmp:
        env = dict(os.environ, SMDEV_OUT=tmp, SDL_AUDIO_DRIVER="dummy")
        ok = run([SMDEV, "--help"], env, "smdev")
        for s in SUBS:
            ok &= run([SMDEV, s, "--help"], env, "usage: smdev " + s)
        ok &= run([os.path.join(ROOT, "probes/cemu/run_probe.py"), "--help"], env, "--bg")
        ok &= run([os.path.join(ROOT, "probes/switch/run_probe.py"), "--help"], env, "--bg")
        ok &= run([SMDEV, "selftest"], env, "all passed")
        ok &= run([SMDEV, "verify", "melee", "fox", "--dry-run", "--seed", "1"], env, "our app (smashengine): melee:fox")
        # the defaults: the pads to the emulator first, both games said to be open, our side's CPUs idle until toggled
        ok &= run([SMDEV, "verify", "melee", "fox", "--dry-run", "--seed", "1"], env, "--mode emu")
        ok &= run([SMDEV, "verify", "melee", "fox", "--dry-run", "--seed", "1"], env, "TWO games")
        ok &= run([SMDEV, "verify", "melee", "fox", "--dry-run", "--seed", "1"], env, "--bots 2,3,4 --bots-idle")
        ok &= run([SMDEV, "verify", "melee", "fox", "--dry-run", "--seed", "1", "--bots-on", "--no-emulator"], env,
                  "--bots 2,3,4\n")
        ok &= run([SMDEV, "verify", "melee", "fox", "--dry-run", "--seed", "1", "--no-emulator"], env, "--mode engine")
        # our side's recording is opt-in (--record: the app's --record SESSION/engine.smr)
        ok &= run([SMDEV, "verify", "melee", "fox", "--dry-run", "--seed", "1"], env, "--padrouter-port", "--record")
        ok &= run([SMDEV, "verify", "melee", "fox", "--dry-run", "--seed", "1", "--record"], env, "/engine.smr")
        # the sound (docs/PLAYTEST.md "Sound"): the live combos printed, --mute the router's start state, each emulator's hook
        ok &= run([SMDEV, "verify", "ultimate", "fox", "--dry-run", "--seed", "1"], env, "then D-pad right (0.5 s) cycles")
        ok &= run([SMDEV, "verify", "ultimate", "fox", "--dry-run", "--seed", "1"], env, "Shift+F9 mutes / unmutes our app, Ctrl+F9")
        ok &= run([SMDEV, "verify", "ultimate", "fox", "--dry-run", "--seed", "1", "--mute", "emu"], env,
                  "--sound-start emu --emu-sound file:")
        ok &= run([SMDEV, "verify", "ultimate", "fox", "--dry-run", "--seed", "1", "--mute", "emu"], env, None, "--muted")
        # Ultimate playtests default to Final Destination on both sides (the probe's `end`, our app's FD); --stage overrides
        ok &= run([SMDEV, "verify", "ultimate", "fox", "--dry-run", "--seed", "1"], env, "--stage end --time 10")
        ok &= run([SMDEV, "verify", "ultimate", "fox", "--dry-run", "--seed", "1"], env, "--bots-idle --stage end\n")
        ok &= run([SMDEV, "verify", "ultimate", "fox", "--dry-run", "--seed", "1", "--stage", "kirby_pupupu64"], env,
                  "--bots-idle --stage kirby_pupupu64\n", "--stage end")
        # the warm pool (docs/PLAYTEST.md "Warm pool"): the emulator side parked; Smash 4 and Ultimate only
        ok &= run([SMDEV, "verify", "ultimate", "fox", "--dry-run", "--seed", "1", "--warm"], env, "--no-tick-lock --park")
        ok &= run([SMDEV, "verify", "sm4sh", "fox", "--dry-run", "--seed", "1", "--warm"], env, "--no-tick-lock --park")
        ok &= run([SMDEV, "verify", "sm4sh", "fox", "--dry-run", "--seed", "1", "--warm"], env,
                  "--emu-sound file:<the pool slot's probe folder>/mute.req")
        # Smash 4's live mute (Cemu's CEMU_MUTE_REQ): a request file in emu_match's play settings folder
        ok &= run([SMDEV, "verify", "sm4sh", "fox", "--dry-run", "--seed", "1"], env, "/cemu-padrouter/mute.req")
        ok &= run([SMDEV, "verify", "ultimate", "fox", "--dry-run", "--seed", "1"], env, None, "--park")
        r = subprocess.run([sys.executable, SMDEV, "verify", "melee", "fox", "--dry-run", "--warm"], stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, text=True, env=env, timeout=60)
        print(f"{'ok  ' if r.returncode and '--warm' in r.stdout else 'FAIL'} smdev verify melee fox --warm is refused")
        ok &= bool(r.returncode and "--warm" in r.stdout)
        ok &= run([SMDEV, "verify", "ssb64", "mario", "--dry-run", "--seed", "1"], env, "--emu-sound probe")
        ok &= run([SMDEV, "verify", "melee", "fox", "--dry-run", "--seed", "1", "--mute", "engine"], env, "--stocks 10 --muted")
        ok &= run([SMDEV, "verify", "melee", "fox", "--dry-run", "--seed", "1"], env, "has no live mute yet")
        ok &= run([SMDEV, "verify", "melee", "fox", "--dry-run", "--seed", "1"], env, None, "--sound-start")
        # the playtest launcher's layout (tools/playtest): our app's content below its title bar, the emulator's frame
        ok &= run([SMDEV, "verify", "sm4sh", "fox", "--dry-run", "--seed", "1", "--engine-window", "0,37,790,472",
                   "--emu-window", "0,509,790,473"], env, "--window 0,509,790,473")
        ok &= run([SMDEV, "verify", "sm4sh", "fox", "--dry-run", "--seed", "1", "--engine-window", "0,37,790,472"], env,
                  "--window-pos 0,65 --window 790x444")
        # the rotating opponents (docs/PLAYTEST.md "Rotating the opponents"): the plan
        ok &= run([SMDEV, "verify", "melee", "kirby", "--rotate", "--dry-run", "--seed", "1"], env, "rotation: ")
        ok &= run([SMDEV, "verify", "melee", "kirby", "--rotate", "--dry-run", "--seed", "1"], env, "--rotate-list melee:")
        ok &= run([SMDEV, "verify", "melee", "kirby", "--rotate", "--dry-run", "--seed", "1"], env, "--p3 ")
        ok &= run([SMDEV, "verify", "melee", "kirby", "--rotate", "--dry-run", "--seed", "1"], env, None, "--tick-lock")
        ok &= run([SMDEV, "verify", "melee", "kirby", "--rotate", "--dry-run", "--seed", "1"], env, None, "--bots")
        ok &= run([SMDEV, "verify", "melee", "kirby", "--rotate", "--dry-run", "--seed", "1"], env, None, "--cpu ")
        ok &= run([SMDEV, "verify", "melee", "kirby", "--rotate", "--rotate-cpus", "--dry-run", "--seed", "1"], env, "--cpu 2,3,4 --cpu-level 3 --cpu-idle")
        ok &= run([SMDEV, "verify", "melee", "kirby", "--rotate", "--rotate-cpus", "--dry-run", "--seed", "1"], env, "--bots 2,3,4 --bots-idle")
        ok &= run([SMDEV, "verify", "melee", "kirby", "--rotate-list", "melee:fox,ssb64:mario,melee:falco,melee:marth", "--dry-run"], env,
                  "--p2 fox --p4 falco --padrouter")
        ok &= run([SMDEV, "verify", "ultimate", "kirby", "--rotate-list", "ultimate:fox,ultimate:mario", "--dry-run"], env, "--p2 fox --padrouter")
        ok &= run([SMDEV, "verify", "--help"], env, "--rotate-list G:F")
    print("tools_smdev: " + ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
