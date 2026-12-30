#!/usr/bin/env python3
"""test_emu_sm4sh_pads.py: Smash 4 in Cemu takes the router's pad (ctest tools_emu_sm4sh_pads, label emulator; docs/PLAYTEST.md §15).

A padrouter on a scripted pad and tools/emu_match.py sm4sh --padrouter --headless --padlog (Cemu's agent copy with its window
parked at opacity 0, never focused, muted; under tools/cemulock.py). Port 1 is unplugged for the first 15 s (an adapter the
router found late, a controller plugged in late: longer than the router's 5 s DSU request timeout, after which Cemu used to never
ask again), then the match gets A, the L trigger past 30% (no click), Z and the R click in turn. Checked:
  - the GamePad as the game read it (the probe's padlog): A, L (0x20), R (0x10) and ZR (0x40) for A, L, R and Z: the triggers
    shield and Z grabs, as in the game's own GamePad layout and our app's Smash 4;
  - the router streamed pad 1 to Cemu once it was plugged in ("ev":"dsu_stream") and gave no "not read" warning;
  - the probe's input watch: "player 1 takes the GamePad's input", no WARNING.
About 90 s; skips without Cemu or the game image.

    tools/test_emu_sm4sh_pads.py [PADROUTER]   (default: build-fe/padrouter; ports $TEST_ROUTER_PORT.., default 27860)
"""
import json
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
SKIP = 77
FAILS = []
CACHE_ROOT = os.path.expandvars("$SM_CACHE_DIR")
LATE_MS, PRESS_MS = 15000, 40000
# what each press is in the GamePad's hold (Cemu VPADController.cpp's bits)
EXPECT = {"A": 0x8000, "L": 0x0020, "R": 0x0010, "Z (ZR)": 0x0040}


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)
    return cond


def fake_script(path):
    lines = ["0 1 unplug", f"{LATE_MS} 1 - 0 0"]
    t = PRESS_MS
    while t < PRESS_MS + 20000:   # A; the L trigger at 200 of 255 (no click); Z; the R click
        lines += [f"{t} 1 A 0 0", f"{t + 300} 1 - 0 0", f"{t + 600} 1 - 0 0 0 0 200 0", f"{t + 900} 1 - 0 0",
                  f"{t + 1200} 1 Z 0 0", f"{t + 1500} 1 - 0 0", f"{t + 1800} 1 R 0 0 0 0 0 255", f"{t + 2100} 1 - 0 0"]
        t += 2400
    with open(path, "w") as f:
        f.write("\n".join(lines) + "\n")


def main():
    router = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe/padrouter")
    cemu = os.path.expanduser("~/emulator_codebases/cemu/bin/Cemu_release")
    image = os.path.join(os.path.expandvars("$SM_GAMEDATA_DIR"), "smash_wiiu_dlc.wua")
    for need in (router, cemu, image):
        if not os.path.exists(need):
            print(f"skip: no {need}")
            return SKIP
    import cemulock
    base = int(os.environ.get("TEST_ROUTER_PORT", "27860"))
    tmp = tempfile.mkdtemp(prefix="emu_sm4sh_pads_", dir=os.path.join(CACHE_ROOT, "test") if os.path.isdir(os.path.join(CACHE_ROOT, "test")) else None)
    fake = os.path.join(tmp, "fake.txt")
    fake_script(fake)
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", EMU_MATCH_TMP=tmp,
               EMU_MATCH_CACHE=os.environ.get("EMU_MATCH_CACHE", os.path.join(CACHE_ROOT, "test", "emu_sm4sh_pads")))
    rlog = os.path.join(tmp, "router.jsonl")
    rerr = open(os.path.join(tmp, "router.err"), "w")
    eout = open(os.path.join(tmp, "emu_match.out"), "w")
    with cemulock.held("test_emu_sm4sh_pads"):
        r = subprocess.Popen([router, "--fake", fake, "--mode", "emu", "--expect-dsu", "1", "--log", rlog, "--dsu-port", str(base),
                              "--client-port", str(base + 1), "--control-port", str(base + 2)], stdout=rerr, stderr=subprocess.STDOUT)
        em = subprocess.Popen([sys.executable, os.path.join(ROOT, "tools/emu_match.py"), "sm4sh", "--p1", "mario", "--p2", "fox",
                               "--padrouter", "--dsu-port", str(base), "--router-port", str(base + 1), "--headless", "--mute", "--padlog"],
                              stdout=eout, stderr=subprocess.STDOUT, env=env, start_new_session=True)
        t0 = time.time()
        try:
            while time.time() - t0 < PRESS_MS / 1000 + 22 and em.poll() is None:
                time.sleep(1)
        finally:
            if em.poll() is None:
                em.send_signal(signal.SIGINT)   # (emu_match quits its Cemu)
                try:
                    em.wait(30)
                except subprocess.TimeoutExpired:
                    os.killpg(em.pid, signal.SIGKILL)
                    em.wait()
            r.terminate()
            r.wait(5)
            rerr.close()
            eout.close()
    log = open(os.path.join(tmp, "sm4sh.log"), errors="replace").read() if os.path.exists(os.path.join(tmp, "sm4sh.log")) else ""
    if not check("direct: starting the match" in log, f"Cemu reached the match (logs in {tmp})"):
        return 1
    holds = set()
    for line in log.splitlines():
        if "padlog read" in line and " hold " in line:
            holds.add(int(line.split(" hold ")[1].split()[0], 16) & 0xFFFF)
    for name, bit in EXPECT.items():
        check(bit in holds, f"the game read {name} as GamePad bit {bit:#06x} (holds seen: {sorted(hex(h) for h in holds)})")
    check(not any(h & 0x0080 for h in holds), "nothing read as ZL (the triggers no longer go there)")
    ev = [json.loads(l) for l in open(rlog)]
    st = [e for e in ev if e.get("ev") == "dsu_stream" and e.get("pad") == 1]
    check(bool(st) and st[0]["t"] >= LATE_MS / 1000 - 0.1, f"the router streamed pad 1 to Cemu once it was plugged in ({st[:1]})")
    check(not any(e.get("ev") in ("dsu_unread", "dsu_client_gone") for e in ev), "no 'not read' warning and Cemu never stopped asking")
    out = open(os.path.join(tmp, "emu_match.out")).read()
    check("player 1 takes the GamePad's input" in out, "the probe's input watch: player 1 takes the GamePad's input (emu_match repeats it)")
    check("WARNING" not in out, "...and no warning")
    if FAILS:
        print(f"test_emu_sm4sh_pads: {len(FAILS)} failed (logs in {tmp})")
        return 1
    shutil.rmtree(tmp, ignore_errors=True)
    print("test_emu_sm4sh_pads: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
