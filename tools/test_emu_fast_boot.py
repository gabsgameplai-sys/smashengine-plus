#!/usr/bin/env python3
"""test_emu_fast_boot.py: verify sessions' fast boot (docs/PLAYTEST.md §1), headless (ctest tools_emu_fast_boot).

Melee and Brawl in Dolphin (no window, no sound) through emu_match.py --padrouter as `smdev verify` starts them, on
their own Dolphin settings copy: for each game the match starts within BOUND seconds of the launch (instant disc
reads, unthrottled and muted until the match's first tick), and runs at speed 1.0 from then on (the probe's 180 ticks
take 3 s). Brawl's settings copy starts without a save the first time: emu_match makes it headless before the
match's boot, which then never meets the game's save prompt. Brawl runs once more with every present taking 16 ms
(DOLPHIN_PROBE_SIM_PRESENT_MS, a display-paced window's presenter, the windowed sessions' old 17 s boot): the boot must
stay unthrottled (Dolphin presents at most 10 frames/s meanwhile). Each run's emu_match must end within 5 s of SIGTERM.
Skips (77) without the game images or Dolphin's no-GUI build. About 30 s.

    tools/test_emu_fast_boot.py     (DSU/router ports $TEST_ROUTER_PORT.., default 27870; no router needed)
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
STUFF = os.path.expandvars("$SM_GAMEDATA_DIR")
ISOS = {"melee": os.path.join(STUFF, "melee_usa.iso"), "brawl": os.path.join(STUFF, "brawl_rev2.iso")}
NOGUI = os.path.expanduser("~/emulator_codebases/dolphin/build/Binaries/dolphin-emu-nogui")
CACHE_ROOT = os.environ.get("SMASHENGINE_CACHE", os.path.expandvars("$SM_CACHE_DIR"))
BOUND = 20.0   # seconds from launch to the match's first tick (about 1-2 s warm; a probe build or Brawl's save on top)
SKIP = 77
FAILS = []


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


def run(game, tmp, env, base, present_ms=0):
    """present_ms: every frame Dolphin presents takes that long (DOLPHIN_PROBE_SIM_PRESENT_MS), as a window's presenter
    paced by the display would; the boot must stay fast (Dolphin thins presents out while unthrottled)."""
    what = f"{game} (presents paced at {present_ms} ms)" if present_ms else game
    if present_ms:
        env = dict(env, DOLPHIN_PROBE_SIM_PRESENT_MS=str(present_ms))
        tmp = os.path.join(tmp, f"paced{present_ms}")
        os.makedirs(tmp, exist_ok=True)
        env["EMU_MATCH_TMP"] = tmp
    log = os.path.join(tmp, f"{game}.log")
    cmd = [sys.executable, os.path.join(ROOT, "tools/emu_match.py"), game, "--p1", "fox", "--p2", "marth", "--padrouter",
           "--dsu-port", str(base), "--router-port", str(base + 1), "--headless", "--mute"]
    t0 = time.time()
    with open(os.path.join(tmp, f"{game}.out"), "w") as out:
        p = subprocess.Popen(cmd, stdout=out, stderr=subprocess.STDOUT, env=env, start_new_session=True)
    started = rate = None
    text = ""
    try:
        while time.time() - t0 < 120 and p.poll() is None:
            text = open(log, errors="replace").read() if os.path.exists(log) else ""
            if started is None and "match started" in text:
                started = time.time() - t0
            m = re.search(r"match: 180 ticks in (\S+) s", text)
            if m:
                rate = float(m.group(1))
                break
            time.sleep(0.1)
    finally:
        stop = None
        if p.poll() is None:   # (emu_match stops Dolphin on SIGTERM)
            p.terminate()
            t1 = time.time()
            try:
                p.wait(20)
                stop = time.time() - t1
            except subprocess.TimeoutExpired:
                p.kill()
    check("fast boot: unthrottled and muted" in text, f"{what}: the probe runs the boot unthrottled and muted")
    check(started is not None and started < BOUND,
          f"{what}: the match starts within {BOUND:.0f} s of the launch ({started and round(started, 2)} s)")
    # (the probe's boot rate: about 60 fields/s would be a boot at speed 1, the windowed sessions' old 17 s)
    # (Melee's boot is about 50 fields, mostly disc loads: only a long boot's rate says anything)
    m = re.search(r"boot: (\d+) fields in (\S+) s", text)
    check(m is not None, f"{what}: the probe logs the boot's field rate")
    if m and int(m.group(1)) >= 300:
        fps = int(m.group(1)) / max(float(m.group(2)), 1e-3)
        check(fps > 200, f"{what}: the boot runs unthrottled ({fps:.0f} fields/s)")
    if not present_ms:   # (paced presents slow the match itself: every frame is presented there)
        check(rate is not None and 2.7 < rate < 3.3,
              f"{what}: speed 1.0 in the match (180 ticks in {rate} s, 3.0 expected)")
    check(stop is not None and stop < 5, f"{what}: emu_match ends within 5 s of SIGTERM ({stop and round(stop, 2)} s)")
    return text


def main():
    for path in list(ISOS.values()) + [NOGUI]:
        if not os.path.exists(path):
            print(f"skip: no {path}")
            return SKIP
    base = int(os.environ.get("TEST_ROUTER_PORT", "27870"))
    os.makedirs("/tmp/smashengine", exist_ok=True)
    tmp = tempfile.mkdtemp(prefix="emufast_", dir="/tmp/smashengine")
    # (its own Dolphin settings copy and probe build, never the sessions' ones)
    cache = os.environ.get("EMU_MATCH_CACHE", os.path.join(CACHE_ROOT, "test", "emu_fast_boot"))
    env = dict(os.environ, EMU_MATCH_TMP=tmp, EMU_MATCH_CACHE=cache, SDL_AUDIO_DRIVER="dummy")
    try:
        run("melee", tmp, env, base)
        text = run("brawl", tmp, env, base)
        save = os.path.join(cache, "dolphin-padrouter/Wii/title/00010000/52534245/data")
        check(os.path.isdir(save) and any(f.startswith("advsv") for f in os.listdir(save)),
              "brawl: the game's save is in the settings copy")
        m = re.search(r"boot took (\d+) pad reads", text)
        # (with a save the boot reaches the title in about 960 pad reads; the save prompt adds 700 or more)
        check(m is not None and int(m.group(1)) < 1300, f"brawl: no save prompt at boot ({m and m.group(1)} pad reads)")
        # a windowed DolphinQt presents every frame to a display that paces it (16.7 ms at 60 Hz): without thinning
        # presents out, the unthrottled boot ran at speed 1 (1060 fields, about 17 s)
        run("brawl", tmp, env, base, present_ms=16)
    finally:
        if not FAILS:
            shutil.rmtree(tmp, ignore_errors=True)
        else:
            print(f"logs kept in {tmp}")
    print("tools_emu_fast_boot: " + ("FAIL" if FAILS else "all passed"))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
