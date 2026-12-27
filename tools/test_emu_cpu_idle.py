#!/usr/bin/env python3
"""test_emu_cpu_idle.py: the emulator's CPU in a verify session (docs/PLAYTEST.md §2), headless (ctest tools_emu_cpu_idle).

Melee in Dolphin (no window, no sound) through emu_match.py --padrouter with a level-9 CPU on port 2 started idle
(--cpu-idle), the router on a scripted pad (padrouter --fake idle, on its own ports), the probe logging the CPU
(--cpulog: its CPU kind, state, place every 30 ticks):
  1. idle: kind 0 (training mode's Stop), standing in Wait at one place; the router's status says emu_cpus=2:off;
  2. `padrouter bot 2 toggle` (what the chord + B sends): kind 4 at level 9, and it moves and acts;
  3. `padrouter bot all toggle` (the chord + A): kind 0 again, back to standing;
and the router's log holds the probe's reports (emu_cpus 2:off, 2:on, 2:off). Skips (77) without the game image,
Dolphin's no-GUI build or the padrouter binary. About a minute.

    tools/test_emu_cpu_idle.py [PADROUTER]     (default: build-fe/padrouter; ports $TEST_ROUTER_PORT.., default 27860)
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ISO = os.path.expandvars("$SM_GAMEDATA_DIR/melee_usa.iso")
NOGUI = os.path.expanduser("~/emulator_codebases/dolphin/build/Binaries/dolphin-emu-nogui")
CACHE_ROOT = os.environ.get("SMASHENGINE_CACHE", os.path.expandvars("$SM_CACHE_DIR"))
SKIP = 77
FAILS = []
CPULOG = re.compile(r"cpulog tick (\d+): P2 kind (\d+) level (\d+) motion (\d+) pos (\S+) (\S+)")
WAIT = 14   # ftCo_MS_Wait


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


def main():
    router = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "padrouter")
    for f, what in ((ISO, "the Melee image"), (NOGUI, "Dolphin's no-GUI build"), (router, "padrouter")):
        if not os.path.exists(f):
            print(f"skip: no {what} ({f})")
            return SKIP
    base = int(os.environ.get("TEST_ROUTER_PORT", "27860"))
    dsu, client, control = base, base + 1, base + 2
    os.makedirs("/tmp/smashengine", exist_ok=True)
    tmp = tempfile.mkdtemp(prefix="emucpu_", dir="/tmp/smashengine")
    env = dict(os.environ, EMU_MATCH_TMP=tmp, SDL_AUDIO_DRIVER="dummy", PADROUTER_CONTROL_PORT=str(control),
               # (its own Dolphin settings copy and probe build: never the sessions' ones)
               EMU_MATCH_CACHE=os.environ.get("EMU_MATCH_CACHE", os.path.join(CACHE_ROOT, "test", "emu_cpu_idle")))
    rlog = os.path.join(tmp, "router.jsonl")
    procs = []
    try:
        procs.append(subprocess.Popen([router, "--fake", "idle", "--mode", "emu", "--quiet", "--log", rlog, "--dsu-port", str(dsu),
                                       "--client-port", str(client), "--control-port", str(control)],
                                      stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True))
        time.sleep(0.5)
        if procs[0].poll() is not None:
            check(False, f"padrouter runs on ports {dsu}-{control}")
            return 1
        out = open(os.path.join(tmp, "emu_match.out"), "w")
        procs.append(subprocess.Popen([sys.executable, os.path.join(ROOT, "tools/emu_match.py"), "melee", "--p1", "fox", "--p2",
                                       "marth", "--cpu", "2", "--cpu-level", "9", "--cpu-idle", "--cpulog", "--padrouter",
                                       "--dsu-port", str(dsu), "--router-port", str(client), "--headless", "--mute"],
                                      stdout=out, stderr=subprocess.STDOUT, env=env, start_new_session=True))
        log = os.path.join(tmp, "melee.log")

        def lines():
            try:
                with open(log, errors="replace") as f:
                    return f.read().splitlines()
            except OSError:
                return []

        def wait_for(pred, seconds, what):
            end = time.time() + seconds
            while time.time() < end:
                ls = lines()
                if pred(ls):
                    return ls
                if procs[1].poll() is not None:
                    break
                time.sleep(0.5)
            check(False, what)
            return None

        def cpulogs(ls, after=None):
            i = 0
            if after:
                i = next((k for k, l in enumerate(ls) if after in l), len(ls))
            return [tuple(m.groups()) for l in ls[i:] for m in [CPULOG.search(l)] if m]

        def router_cmd(*args):
            r = subprocess.run([router, *args], env=env, capture_output=True, text=True, timeout=10)
            return (r.stdout + r.stderr).strip()

        # 1. idle from the start
        ls = wait_for(lambda ls: len(cpulogs(ls)) >= 10, 180, "the match starts and the probe logs the CPU (10 lines)")
        if ls is None:
            return 1
        idle = cpulogs(ls)[-6:]
        check(all(k == "0" and lv == "9" for _, k, lv, *_ in idle), "idle: CPU kind 0 (Stop), level 9")
        check(all(int(m) == WAIT for *_, m, _, _ in idle), "idle: standing (Wait) the whole time")
        check(len({(x, y) for *_, x, y in idle}) == 1, "idle: at one place")
        st = router_cmd("status")
        check("probe_clients=1" in st and "emu_cpus=2:off" in st, f"router status: the probe and its idle CPU ({st})")
        # 2. the chord + B's command: fighting at level 9
        check(router_cmd("bot", "2", "toggle").startswith("ok bot 2 toggle"), "padrouter bot 2 toggle")
        ls = wait_for(lambda ls: len(cpulogs(ls, "P2 CPU fighting")) >= 10, 30, "the probe switches it and logs 10 lines")
        if ls:
            on = cpulogs(ls, "P2 CPU fighting")[:10]
            check(all(k == "4" and lv == "9" for _, k, lv, *_ in on), "fighting: CPU kind 4 (VS), level 9")
            check(len({(x, y) for *_, x, y in on}) > 3 and len({m for *_, m, _, _ in on}) > 3,
                  f"fighting: it moves and acts ({len({(x, y) for *_, x, y in on})} places, "
                  f"{len({m for *_, m, _, _ in on})} states)")
            check("emu_cpus=2:on" in router_cmd("status"), "router status: emu_cpus=2:on")
        # 3. the chord + A's command (every CPU): back to standing
        check(router_cmd("bot", "all", "toggle").startswith("ok bot all toggle"), "padrouter bot all toggle")
        ls = wait_for(lambda ls: len(cpulogs(ls, "P2 CPU idle")) >= 14, 30, "the probe switches it back and logs 14 lines")
        if ls:
            back = cpulogs(ls, "P2 CPU idle")
            check(all(k == "0" for _, k, *_ in back), "idle again: CPU kind 0")
            # (it may be mid-air or mid-move when switched: the last few seconds must be standing at one place)
            last = back[-5:]
            check(all(int(m) == WAIT for *_, m, _, _ in last) and len({(x, y) for *_, x, y in last}) == 1,
                  "idle again: standing (Wait) at one place")
        evs = re.findall(r'"ev":"emu_cpus","cpus":"([^"]+)"', open(rlog).read()) if os.path.exists(rlog) else []
        check(evs[:3] == ["2:off", "2:on", "2:off"], f"router log: the probe's reports off, on, off ({evs})")
    finally:
        for p in reversed(procs):   # (only the processes this test started; emu_match stops Dolphin on SIGTERM)
            if p.poll() is None:
                p.terminate()
                try:
                    p.wait(20)
                except subprocess.TimeoutExpired:
                    p.kill()
        if not FAILS:
            shutil.rmtree(tmp, ignore_errors=True)
        else:
            print(f"logs kept in {tmp}")
    print("tools_emu_cpu_idle: " + ("FAIL" if FAILS else "all passed"))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
