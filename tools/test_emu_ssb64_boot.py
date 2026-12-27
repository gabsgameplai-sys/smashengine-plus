#!/usr/bin/env python3
"""test_emu_ssb64_boot.py: SSB64 in mupen64plus boots into the match (ctest tools_emu_ssb64_boot), headless.

m64probe --play (no window, no sound, unthrottled) through emu_match.py: each run must reach the match's first tick,
where the probe logs the rules the game built the match with ("ssb64 probe: match started: ..."), and the game must
not crash (mupen64plus's "reserved opcode" or the core's other errors). Runs:

  - Final Destination (the probe's NOP over the 1P overlay call in grWallpaperMakeDecideKind:
    without it the VS scene jumps into other code at once), with --stock 10 --time 10 as `smdev verify` passes them:
    a stock match with a 10-minute timer, 10 stocks each;
  - Dream Land with the padrouter's input plugin and a CPU P2, as `smdev verify` starts the emulator (router ports
    nobody listens on: the plugin's pads stay neutral);
  - (with PADROUTER, the router binary, and smashengine beside it) `smdev verify ssb64 fox --headless --no-engine`
    with the router's --fake pad: the session's emulator reaches the match too.

Never opens the GameCube adapter (input plugins without SDL joysticks, a --fake router). Its own emulator settings
and probe build under the cache, its session folders and logs under /tmp. Skips (77) without the ROM or mupen64plus.
About 15 s.

    tools/test_emu_ssb64_boot.py [PADROUTER]     (router ports $TEST_ROUTER_PORT.., default 27880)
"""
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROM = os.path.expandvars("$SM_GAMEDATA_DIR/smash_64.z64")
CORE = os.path.expanduser("~/emulator_codebases/n64/install/lib/libmupen64plus.dylib")
CACHE_ROOT = os.environ.get("SMASHENGINE_CACHE", os.path.expandvars("$SM_CACHE_DIR"))
BOUND = 60.0   # seconds from launch to the match's first tick (a few seconds; a probe build on top)
SKIP = 77
FAILS = []
STARTED = re.compile(r"ssb64 probe: match started: (.*)")


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


def wait_started(log, proc, bound):
    """The probe's match-started line from the log (None if the process ended or the bound passed first)."""
    t0 = time.time()
    while time.time() - t0 < bound:
        text = open(log, errors="replace").read() if os.path.exists(log) else ""
        m = STARTED.search(text)
        if m:
            return m.group(1), time.time() - t0, text
        if proc.poll() is not None or "reserved opcode" in text:
            break
        time.sleep(0.2)
    return None, time.time() - t0, open(log, errors="replace").read() if os.path.exists(log) else ""


def stop(proc, what):
    if proc.poll() is None:
        proc.send_signal(signal.SIGINT)   # (emu_match and smdev verify stop on SIGINT, as a session's end)
        try:
            proc.wait(20)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
            check(False, f"{what}: stops within 20 s of SIGINT")


def emu_match(what, tmp, env, args, expect):
    os.makedirs(tmp, exist_ok=True)
    env = dict(env, EMU_MATCH_TMP=tmp)
    cmd = [sys.executable, os.path.join(ROOT, "tools/emu_match.py"), "ssb64", "--headless", "--mute"] + args
    with open(os.path.join(tmp, "emu_match.out"), "w") as out:
        p = subprocess.Popen(cmd, stdout=out, stderr=subprocess.STDOUT, env=env, start_new_session=True)
    try:
        line, took, text = wait_started(os.path.join(tmp, "ssb64.log"), p, BOUND)
        time.sleep(1.0)   # (a crash right after the first tick shows in the log by then)
        text = open(os.path.join(tmp, "ssb64.log"), errors="replace").read()
    finally:
        stop(p, what)
    check(line is not None, f"{what}: the match's first tick within {BOUND:.0f} s ({round(took, 1)} s)")
    check("reserved opcode" not in text and "m64probe:" not in text.replace("m64probe: window", ""),
          f"{what}: no emulator crash or probe error in the log")
    if line is not None:
        check(all(e in line for e in expect), f"{what}: the match is {', '.join(expect)} (probe: {line})")
    return line


def main():
    for path in (ROM, CORE):
        if not os.path.exists(path):
            print(f"skip: no {path}")
            return SKIP
    router = sys.argv[1] if len(sys.argv) > 1 else None
    base = int(os.environ.get("TEST_ROUTER_PORT", "27880"))
    os.makedirs("/tmp/smashengine", exist_ok=True)
    tmp = tempfile.mkdtemp(prefix="emussb64_", dir="/tmp/smashengine")
    # (its own mupen64plus settings and probe build, never the sessions' ones)
    cache = os.environ.get("EMU_MATCH_CACHE", os.path.join(CACHE_ROOT, "test", "emu_ssb64_boot"))
    env = dict(os.environ, EMU_MATCH_CACHE=cache, SDL_AUDIO_DRIVER="dummy")
    try:
        emu_match("final destination, 10 stocks 10 min", os.path.join(tmp, "fd"), env,
                  ["--p1", "fox", "--p2", "fox", "--stage", "last", "--no-pads", "--stock", "10", "--time", "10"],
                  ["stage 16", "rules stock+time", "10 min", "P1 10 stocks", "P2 10 stocks"])
        emu_match("dream land, padrouter plugin, CPU P2", os.path.join(tmp, "pupupu"), env,
                  ["--p1", "fox", "--p2", "mario", "--stage", "pupupu", "--padrouter", "--dsu-port", str(base),
                   "--router-port", str(base + 1), "--cpu", "2", "--cpu-level", "3", "--stock", "3"],
                  ["stage 6", "rules stock, no time limit", "P1 3 stocks", "P2 3 stocks"])
        app = os.path.join(os.path.dirname(router), "smashengine") if router else None
        if router and os.path.isfile(router) and os.path.isfile(app):
            what = "smdev verify ssb64 fox --headless --no-engine"
            vtmp = os.path.join(tmp, "verify")
            os.makedirs(vtmp)
            venv = dict(env, EMU_MATCH_TMP=vtmp, SMDEV_BUILD=os.path.dirname(router),
                        SMDEV_PLAYTEST_DIR=os.path.join(vtmp, "playtest"))
            cmd = [sys.executable, os.path.join(ROOT, "tools/dev/smdev.py"), "verify", "ssb64", "fox", "--solo",
                   "--headless", "--no-engine", "--fake", "idle", "--dsu-port", str(base + 4), "--seconds", "90"]
            with open(os.path.join(vtmp, "smdev.out"), "w") as out:
                p = subprocess.Popen(cmd, stdout=out, stderr=subprocess.STDOUT, env=venv, start_new_session=True)
            try:
                line, took, text = wait_started(os.path.join(vtmp, "ssb64.log"), p, BOUND)
            finally:
                stop(p, what)
            check(line is not None, f"{what}: the match's first tick within {BOUND:.0f} s ({round(took, 1)} s)")
            check("reserved opcode" not in text, f"{what}: no emulator crash in the log")
            if line is not None:
                check("rules stock+time" in line and "10 min" in line and "P1 10 stocks" in line,
                      f"{what}: smdev's default 10 stocks and 10 minutes (probe: {line})")
        else:
            print("skip: smdev verify run (no padrouter and smashengine build given)")
    finally:
        if not FAILS:
            shutil.rmtree(tmp, ignore_errors=True)
        else:
            print(f"logs kept in {tmp}")
    print("tools_emu_ssb64_boot: " + ("FAIL" if FAILS else "all passed"))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
