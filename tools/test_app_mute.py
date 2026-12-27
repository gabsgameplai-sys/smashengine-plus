#!/usr/bin/env python3
"""test_app_mute.py: our app's playtest mute (docs/PLAYTEST.md "Sound"), headless, nothing audible (ctest tools_app_mute).

1. --muted on a scripted Melee fox-vs-fox run rendered offline (--screenshot --audio-wav): the WAV is all zeros, while the same
   run unmuted is not, and the mixer's totals (sound events, voices started) are the same in both: the mute zeroes the
   output only, the voices run on.
2. Live, through a padrouter (--fake idle, private ports): `padrouter sound engine off`, `... emu off`, `... engine on` while the
   app plays; its log follows each change ("playtest: sound: our app muted, the emulator ... (the router's state)").

Skips (77) without the binaries or a Melee match to start. SDL's dummy audio driver and --headless: no sound, no window.

    tools/test_app_mute.py [SMASHENGINE [PADROUTER]]   (default: build-fe/...; router ports $TEST_ROUTER_PORT.., default 27950)
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
import wave

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SKIP = 77
FAILS = []
TOTALS = re.compile(r"audio: (\d+) frames; (\d+) sound events .*?, (\d+) voices started")


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


def peak(path):
    w = wave.open(path)
    data = w.readframes(w.getnframes())
    if w.getsampwidth() != 2:
        return None
    return max((abs(int.from_bytes(data[i:i + 2], "little", signed=True)) for i in range(0, len(data), 2)), default=0)


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "smashengine")
    router = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(exe), "padrouter")
    if not os.path.exists(exe) or not os.path.exists(router):
        print(f"skip: no smashengine / padrouter ({exe}, {router})")
        return SKIP
    tmp = tempfile.mkdtemp(prefix="appmute_", dir="/tmp/smashengine" if os.path.isdir("/tmp/smashengine") else None)
    lib = os.path.join(tmp, "library.txt")
    open(lib, "w").close()
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SMASHENGINE_SETTINGS=os.path.join(tmp, "settings.ini"))
    base = [exe, "--headless", "--library", lib, "--log-dir", os.path.join(tmp, "logs"), "--no-pads", "--players", "melee:fox,melee:fox"]
    rproc = app = None
    try:
        # 1. offline: muted output is zero, the mixer the same
        runs = {}
        for name, extra in (("plain", []), ("muted", ["--muted"])):
            wav = os.path.join(tmp, name + ".wav")
            r = subprocess.run(base + ["--ticks", "300", "--screenshot", os.path.join(tmp, name + ".png"), "--audio-wav", wav] + extra,
                               env=env, capture_output=True, text=True, timeout=300)
            out = r.stdout + r.stderr
            m = TOTALS.search(out)
            if not m or not os.path.exists(wav):
                print(out[-1500:])
                print("skip: no match to render (needs the Melee image)")
                return SKIP
            runs[name] = (peak(wav), m.groups(), out)
        check(runs["plain"][0] and runs["plain"][0] > 1000, f"unmuted: sound in the WAV (peak {runs['plain'][0]})")
        check(runs["muted"][0] == 0, f"--muted: the WAV is silent (peak {runs['muted'][0]})")
        check(runs["plain"][1] == runs["muted"][1] and int(runs["muted"][1][2]) > 0,
              f"the mixer ran the same: frames, events, voices {runs['plain'][1]} vs {runs['muted'][1]}")
        check("playtest: sound: our app muted, the emulator unknown (this side's own)" in runs["muted"][2], "--muted logged")
        # 2. live, through the router
        port = int(os.environ.get("TEST_ROUTER_PORT", "27950"))
        renv = dict(env, PADROUTER_CONTROL_PORT=str(port + 2))
        rproc = subprocess.Popen([router, "--fake", "idle", "--mode", "engine", "--quiet", "--dsu-port", str(port), "--client-port",
                                  str(port + 1), "--control-port", str(port + 2)], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                 start_new_session=True)
        time.sleep(0.3)
        log = os.path.join(tmp, "live.log")
        with open(log, "w") as lf:
            app = subprocess.Popen(base + ["--padrouter-port", str(port + 1), "--speed-at", "9000:quit"], env=env, stdout=lf,
                                   stderr=subprocess.STDOUT, start_new_session=True)
        end = time.time() + 120
        while time.time() < end and "router connected" not in open(log).read() and app.poll() is None:
            time.sleep(0.2)

        def sound(*a):
            r = subprocess.run([router, "sound", *a], env=renv, capture_output=True, text=True, timeout=10)
            time.sleep(0.6)
            return r.stdout.strip()

        check(sound("engine", "off").startswith("ok sound=emu only"), "padrouter sound engine off")
        sound("emu", "off")
        sound("engine", "on")
        app.wait(200)
        out = open(log).read()
        got = re.findall(r"playtest: sound: (.*)", out)
        print("     app log:", got, flush=True)
        want = ["our app muted, the emulator on (the router's state)", "our app muted, the emulator muted (the router's state)",
                "our app on, the emulator muted (the router's state)"]
        check(got[-3:] == want, "the app follows the router: muted, the emulator muted too, our app on again")
        m = TOTALS.search(out)
        check(m and int(m.group(3)) > 0, f"the session's sound ran meanwhile ({m.group(0) if m else 'no totals'})")
    finally:
        for p in (app, rproc):
            if p and p.poll() is None:
                p.terminate()
                try:
                    p.wait(5)
                except subprocess.TimeoutExpired:
                    p.kill()
        if not FAILS:
            shutil.rmtree(tmp, ignore_errors=True)
        else:
            print(f"logs kept in {tmp}")
    print("tools_app_mute: " + ("FAIL" if FAILS else "all passed"))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
