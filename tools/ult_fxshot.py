#!/usr/bin/env python3
"""Reference frames of Ultimate's effects from the game (Eden with a real renderer, never taking the focus).

    tools/ult_fxshot.py SCRIPT OUTDIR TICK_A-TICK_B [--speed PCT]

Runs the probe script (tests/ultimate/hits_jab.txt ...) once through probes/switch/run_probe.py --bg (the agent copy of Eden,
launched with `open -g`: no activation, no Dock icon) with a private config: audio on SDL's dummy driver at volume 0 and muted,
no rumble, the emulation speed limited to PCT percent (default 4: about 2.4 ticks a second), and saves the emulated screen into
OUTDIR/shot_<tick before>_<tick after>.png whenever the trace's tick is in the range. One Eden at a time: the lock directory
/tmp/smashengine/eden.lock.d is taken (waiting up to 40 minutes) and released at the end, also on failure.
The frames are game data: OUTDIR may be inside or outside the repo (default under $SM_CACHE_DIR/ultfx/...).
"""
import argparse
import os
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import emu_bg  # noqa: E402

LOCK = "/tmp/smashengine/eden.lock.d"


def take_lock(wait_s=2400):
    t0 = time.time()
    os.makedirs(os.path.dirname(LOCK), exist_ok=True)
    while True:
        try:
            os.mkdir(LOCK)
            return True
        except FileExistsError:
            if time.time() - t0 > wait_s:
                return False
            time.sleep(0.5)


def eden_running():
    return emu_bg.eden_running()


def wait_idle(wait_s=2400):
    """Another agent's run may not use the lock directory: also wait for no Eden process to exist."""
    t0 = time.time()
    while eden_running():
        if time.time() - t0 > wait_s:
            return False
        time.sleep(1)
    return True


def make_config(speed):
    src = emu_bg.eden_trace_config()
    xdg = os.path.join(os.path.dirname(emu_bg.CACHE), "eden-ultfx-config")
    ini = os.path.join(xdg, "eden/qt-config.ini")
    os.makedirs(os.path.dirname(ini), exist_ok=True)
    text = open(os.path.join(src, "eden/qt-config.ini")).read()
    text = emu_bg._ini_set(text, "Core", {"use_speed_limit\\default": "false", "use_speed_limit": "true",
                                         "speed_limit\\default": "false", "speed_limit": str(speed)})
    text = emu_bg._ini_set(text, "Audio", {"output_engine\\default": "false", "output_engine": "2",
                                          "volume\\default": "false", "volume": "0",
                                          "audio_muted\\default": "false", "audio_muted": "true"})
    open(ini, "w").write(text)
    return xdg


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("script")
    ap.add_argument("outdir")
    ap.add_argument("ticks", help="A-B: the trace ticks to capture")
    ap.add_argument("--speed", type=int, default=100)
    ap.add_argument("--fxlog", action="store_true", help="also log the game's effect requests (run_probe --fxlog)")
    ap.add_argument("--soundlog", action="store_true", help="also log the game's sound requests (run_probe --soundlog)")
    ap.add_argument("--wlog", metavar="FLAGS", help="pass run_probe --wlog FLAGS (research hooks, e.g. \"@menu @vkmenu @vk=0\" for the Hero's Hocus Pocus scenarios, \"@critforce\" for the critical smash; see the scenario's header)")
    ap.add_argument("--have-lock", action="store_true", help="the caller (a batch script) already holds the lock directory: do not take or release it")
    ap.add_argument("--fx-suppress", metavar="HASHES", help="turn the game's requests for these effects (0x102ceebe25,...) into `null`: the same scene without the effect, a background for tools/ult_fxdiff.py (run_probe --fx-suppress)")
    ap.add_argument("--build", action="store_true", help="touch the plugin's sources and rebuild it (the shared target dir trusts mtimes: another worktree's build would be installed otherwise)")
    ap.add_argument("--run-ticks", type=int, default=0, help="the script's tick count (default: B + 20)")
    a = ap.parse_args()
    b = int(a.ticks.split("-")[1])
    t0 = time.time()
    while True:
        # the lock directory first; then, since another agent's runs may not look at it, no Eden process either (run_probe refuses to start
        # beside one): on a race release the lock and try again
        if a.have_lock:
            pass
        elif not take_lock(max(0, 2400 - (time.time() - t0))):
            sys.exit("ult_fxshot: Eden is busy (lock held for 40 minutes)")
        try:
            if eden_running():
                time.sleep(0.5)
                continue
            xdg = make_config(a.speed)
            os.makedirs(a.outdir, exist_ok=True)
            out = os.path.join(a.outdir, "trace.jsonl")
            if a.build:
                src = os.path.join(HERE, "../probes/switch/plugin/src")
                for fn in os.listdir(src):
                    if fn.endswith(".rs"):
                        os.utime(os.path.join(src, fn), None)
            cmd = [sys.executable, os.path.join(HERE, "../probes/switch/run_probe.py"), "--bg"] + ([] if a.build else ["--no-build"]) + (["--fxlog"] if a.fxlog else []) + (["--soundlog"] if a.soundlog else []) + (["--wlog", a.wlog] if a.wlog else []) + (["--fx-suppress", a.fx_suppress] if a.fx_suppress else []) + ["--xdg", xdg,
                   "--shots", a.outdir, "--shot-ticks", a.ticks, "--ticks", str(a.run_ticks or b + 20), "--timeout", "1500",
                   a.script, out]
            r = subprocess.run(cmd, capture_output=True, text=True)
            sys.stdout.write(r.stdout)
            if r.returncode and "already running" in r.stdout + r.stderr and time.time() - t0 < 2400:
                continue   # lost a race with another agent's launch
            sys.exit(r.returncode)
        finally:
            if not a.have_lock:
                shutil.rmtree(LOCK, ignore_errors=True)
            time.sleep(0.2)


if __name__ == "__main__":
    main()
