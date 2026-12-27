#!/usr/bin/env python3
"""test_emu_mute_ssb64.py: the emulator side of the playtest mute on mupen64plus (docs/PLAYTEST.md "Sound"), headless
(ctest tools_emu_mute_ssb64, label emulator).

SSB64 headless through emu_match.py --padrouter with the audio plugin on SDL's disk driver (EMU_MATCH_AUDIO: the mix goes
to a raw file, nothing audible) and a padrouter (--fake idle, private ports). Once the match runs: `padrouter sound emu off`,
a few seconds later `... on`. m64probe (which follows the router's stream) logs each change and sets the core's audio mute:
the captured mix is silent between the two commands (after the audio queue's lag) and has sound before and after.
Skips (77) without the ROM, mupen64plus or the router. About 45 s.

    tools/test_emu_mute_ssb64.py [PADROUTER]   (ports $TEST_ROUTER_PORT.., default 27970)
"""
import array
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SKIP = 77
FAILS = []
ROM = os.path.expandvars("$SM_GAMEDATA_DIR/smash_64.z64")
M64P = os.path.expanduser("~/emulator_codebases/n64/install/bin/mupen64plus")
CACHE_ROOT = os.environ.get("SMASHENGINE_CACHE", os.path.expandvars("$SM_CACHE_DIR"))
RATE = 44100 * 2 * 2   # bytes per second of the disk driver's stream (s16 stereo at 44.1 kHz)


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


def peak(raw, a, b):
    """The loudest sample between byte offsets a and b of the capture."""
    with open(raw, "rb") as f:
        f.seek(a & ~3)
        data = f.read(max(0, (b & ~3) - (a & ~3)))
    s = array.array("h")
    s.frombytes(data[:len(data) & ~1])
    return max((abs(x) for x in s), default=None)


def main():
    router = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "padrouter")
    for f, what in ((ROM, "the SSB64 ROM"), (M64P, "mupen64plus"), (router, "padrouter")):
        if not os.path.exists(f):
            print(f"skip: no {what} ({f})")
            return SKIP
    base = int(os.environ.get("TEST_ROUTER_PORT", "27970"))
    os.makedirs("/tmp/smashengine", exist_ok=True)
    tmp = tempfile.mkdtemp(prefix="emumute_ssb64_", dir="/tmp/smashengine")
    raw = os.path.join(tmp, "mix.raw")
    env = dict(os.environ, EMU_MATCH_TMP=tmp, EMU_MATCH_AUDIO="1", SDL_JOYSTICK_HIDAPI="0", SDL_AUDIO_DRIVER="disk",
               SDL_AUDIODRIVER="disk", SDL_DISKAUDIOFILE=raw, PADROUTER_CONTROL_PORT=str(base + 2),
               EMU_MATCH_CACHE=os.environ.get("EMU_MATCH_CACHE", os.path.join(CACHE_ROOT, "test", "emu_mute_ssb64")))
    procs = []
    try:
        procs.append(subprocess.Popen([router, "--fake", "idle", "--mode", "emu", "--quiet", "--dsu-port", str(base), "--client-port",
                                       str(base + 1), "--control-port", str(base + 2), "--emu-sound", "probe"],
                                      stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True))
        time.sleep(0.3)
        out = os.path.join(tmp, "emu_match.out")
        cmd = [sys.executable, os.path.join(ROOT, "tools/emu_match.py"), "ssb64", "--p1", "captain_falcon", "--p2", "pikachu",
               "--stage", "hyrule", "--cpu", "2", "--cpu-level", "9", "--padrouter", "--dsu-port", str(base), "--router-port",
               str(base + 1), "--headless", "--music", "on", "--no-tick-lock"]
        with open(out, "w") as o:
            procs.append(subprocess.Popen(cmd, stdout=o, stderr=subprocess.STDOUT, env=env, start_new_session=True))

        def text():
            t = ""
            for f in (out, os.path.join(tmp, "ssb64.log")):
                try:
                    t += open(f, errors="replace").read()
                except OSError:
                    pass
            return t

        end = time.time() + 180
        while time.time() < end and procs[1].poll() is None and not (os.path.exists(raw) and os.path.getsize(raw) > 8 * RATE):
            time.sleep(0.5)
        if not os.path.exists(raw) or os.path.getsize(raw) <= 8 * RATE:
            print(text()[-1500:])
            check(False, "the emulator's mix is captured (8 s of it)")
            return 1

        def sound(op):
            r = subprocess.run([router, "sound", "emu", op], env=env, capture_output=True, text=True, timeout=10).stdout.strip()
            return r, os.path.getsize(raw)

        r_off, at_off = sound("off")
        time.sleep(4)
        r_on, at_on = sound("on")
        time.sleep(4)
        at_end = os.path.getsize(raw)
        lag = RATE // 2   # (the audio queue between the core and the device: well under half a second)
        before, muted, after = peak(raw, at_off - 3 * RATE, at_off), peak(raw, at_off + lag, at_on), peak(raw, at_on + lag, at_end)
        check(r_off.startswith("ok") and r_on.startswith("ok"), f"padrouter sound emu off / on: {r_off} / {r_on}")
        check(before is not None and before > 500, f"sound before the mute (peak {before})")
        check(muted == 0, f"silent while muted (peak {muted} over {(at_on - at_off - lag) / RATE:.1f} s)")
        check(after is not None and after > 500, f"sound again after the unmute (peak {after})")
        t = text()
        got = re.findall(r"m64probe: sound: (.*)", t)
        print("     m64probe:", got, flush=True)
        check(got[-2:] == ["muted (the router)", "on (the router)"], "m64probe logged both changes from the router")
    finally:
        for p in reversed(procs):   # (only the processes this test started)
            if p.poll() is None:
                p.send_signal(signal.SIGTERM)
                try:
                    p.wait(15)
                except subprocess.TimeoutExpired:
                    p.kill()
                    p.wait()
        if not FAILS:
            shutil.rmtree(tmp, ignore_errors=True)
        else:
            print(f"logs kept in {tmp}")
    print("tools_emu_mute_ssb64: " + ("FAIL" if FAILS else "all passed"))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
