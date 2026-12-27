#!/usr/bin/env python3
"""test_eden_mute.py: the emulator side of the playtest mute on Eden (docs/PLAYTEST.md "Sound"), headless (ctest
tools_eden_mute, label emulator).

A padrouter (--fake idle, private ports) with Eden's hook (--emu-sound file:<probe dir>/mute.req) and the probes build of Eden
booting Ultimate headless (Qt's offscreen platform, the null renderer, SDL's dummy audio on the volume-0 private config of
probes/switch/run_probe.py --headless: nothing audible, no window). `padrouter sound emu off`, `... on`, `... off` while Eden
runs: each time Eden takes the request within a second and writes the state it applied (mute.state), and the router's log
says the hook was sent. Takes the shared Eden lock (/tmp/smashengine/eden.lock.d) and skips (77) while any other Eden runs
(an interactive one may be the owner's), without the Eden build or the router.

    tools/test_eden_mute.py [PADROUTER]   (default: build-fe/padrouter; router ports $TEST_ROUTER_PORT.., default 27960)
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
sys.path.insert(0, os.path.join(ROOT, "probes/switch"))
import emu_bg  # noqa: E402
import run_probe  # noqa: E402

SKIP = 77
FAILS = []
LOCK = "/tmp/smashengine/eden.lock.d"
GAME = os.path.expandvars("$SM_GAMEDATA_DIR/ultimate_13.0.2.nsp")


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


def main():
    router = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "padrouter")
    eden = run_probe.EDEN_NORMAL
    if not os.path.exists(router) or not os.path.exists(eden):
        print(f"skip: no padrouter or Eden build ({router}, {eden})")
        return SKIP
    os.makedirs("/tmp/smashengine", exist_ok=True)
    for _ in range(30):   # the shared Eden lock (several agents and tests use the one probe folder)
        try:
            os.mkdir(LOCK)
            break
        except FileExistsError:
            time.sleep(20)
    else:
        print("skip: the Eden lock stayed taken for 10 minutes")
        return SKIP
    tmp = tempfile.mkdtemp(prefix="edenmute_", dir="/tmp/smashengine")
    req, state = os.path.join(run_probe.PROBE_DIR, "mute.req"), os.path.join(run_probe.PROBE_DIR, "mute.state")
    rproc = proc = None
    wstate = {"seen": 0, "bad": None, "stop": False}
    try:
        if emu_bg.eden_running():
            print("skip: an Eden is running (maybe the owner's): not touched")
            return SKIP
        os.makedirs(run_probe.PROBE_DIR, exist_ok=True)
        for f in (req, state):
            if os.path.exists(f):
                os.remove(f)
        port = int(os.environ.get("TEST_ROUTER_PORT", "27960"))
        rlog = os.path.join(tmp, "router.jsonl")
        renv = dict(os.environ, PADROUTER_CONTROL_PORT=str(port + 2))
        rproc = subprocess.Popen([router, "--fake", "idle", "--mode", "emu", "--quiet", "--log", rlog, "--dsu-port", str(port),
                                  "--client-port", str(port + 1), "--control-port", str(port + 2), "--emu-sound", "file:" + req],
                                 stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
        env = dict(os.environ, EDEN_PROBE_DIR=run_probe.PROBE_DIR, EDEN_NO_GC_ADAPTER="1", SDL_AUDIODRIVER="dummy",
                   SDL_JOYSTICK_HIDAPI="0", SMASH_NO_HID="1", QT_QPA_PLATFORM="offscreen",
                   XDG_CONFIG_HOME=emu_bg.eden_qt_headless_config())
        args = [eden] + (["-g", GAME] if os.path.exists(GAME) else [])
        elog = os.path.join(tmp, "eden.log")
        with open(elog, "w") as lf:
            proc = subprocess.Popen(args, env=env, stdout=lf, stderr=lf, start_new_session=True)
        winwatch = run_probe.ensure_winwatch()
        if winwatch:
            threading.Thread(target=run_probe.window_watchdog, args=(winwatch, proc, wstate), daemon=True).start()
        time.sleep(8)   # (Eden's window and its probe timer up; the game booting)
        check(proc.poll() is None, "Eden headless is running")

        def round_trip(op, want):
            t0 = time.time()
            r = subprocess.run([router, "sound", "emu", op], env=renv, capture_output=True, text=True, timeout=10).stdout.strip()
            got = None
            while time.time() - t0 < 5:
                if os.path.exists(state) and not os.path.exists(req):
                    got = open(state).read().strip()
                    if got == want:
                        break
                time.sleep(0.05)
            dt = time.time() - t0
            check(r.startswith("ok") and got == want and dt < 1.5,
                  f"padrouter sound emu {op}: Eden applied {got!r} (want {want!r}) in {dt:.2f} s ({r})")

        round_trip("off", "1")
        round_trip("on", "0")
        round_trip("off", "1")
        ev = [json.loads(l) for l in open(rlog) if '"ev":"sound"' in l]
        check(len(ev) == 3 and all(e["emu_hook"].startswith("sent (Eden's") for e in ev), f"the router's log: {[e['emu_hook'] for e in ev]}")
        check(proc.poll() is None, "Eden still running after the mutes")
        check(wstate["bad"] is None, f"no window on screen ({wstate['seen']} seen, {wstate['bad']})")
    finally:
        wstate["stop"] = True
        for p in (proc, rproc):   # (only the processes this test started, by their own handles)
            if p and p.poll() is None:
                p.kill()
                p.wait()
        for f in (req, state, req + ".tmp"):
            if os.path.exists(f):
                os.remove(f)
        os.rmdir(LOCK)
        if not FAILS:
            shutil.rmtree(tmp, ignore_errors=True)
        else:
            print(f"logs kept in {tmp}")
    print("tools_eden_mute: " + ("FAIL" if FAILS else "all passed"))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
