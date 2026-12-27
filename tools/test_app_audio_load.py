#!/usr/bin/env python3
"""test_app_audio_load.py: a load doesn't starve the sound (audio.c's device side, audioown.h; ctest tools_app_audio_load).

The app tops the device's queue up once a frame (about 50 ms). A frame that runs long empties it and the device plays silence:
an underrun, the stutter a player hears while something loads. While the main thread is in a stretch that touches no audio
(an "away" section: the frame's draw with its loads and the swap, LOADING's status modules), the device's own thread mixes the
next piece itself. Live, headless, nothing audible: SDL's disk driver (the device's output to a file) or the dummy one.

1. A scripted load: a Melee quick match with a 150 ms stall every 2 s inside an away section (--hitch 150:2, $SM_HITCH_LOAD=1).
   With the device's thread kept from mixing ($SM_AUDIO_RESCUE=0, the old push model) the device runs short (the check sees the
   stutter); as shipped it never does: 0 underruns in the app's count, mixes made on the device's thread, and the device's output
   (the disk driver's file) has no silent gap while the music plays.
2. A real load, as shipped: an Ultimate quick match's LOADING (the fighters' status modules, the asset deliveries, the uploads:
   100-300 ms frames here), else Melee's: 0 underruns.

Skips (77) without the binary or a Melee match to start.

    tools/test_app_audio_load.py [SMASHENGINE]   (default: build-fe/smashengine)
"""
import array
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SKIP = 77
FAILS = []
DEV = re.compile(r"audio: device: (\d+) pulls, (\d+) underruns \(([\d.]+) ms of silence\), (\d+) mixed on the device's thread")
WIN = 480   # 10 ms at 48 kHz


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


def gaps(path):
    """The device's output (f32 stereo, 48 kHz): its silent 10 ms windows between the first sound and the last, and the longest run."""
    a = array.array("f")
    with open(path, "rb") as f:
        a.frombytes(f.read())
    loud = []
    for i in range(0, len(a) // 2 - WIN, WIN):
        seg = a[2 * i:2 * (i + WIN)]
        loud.append(max(seg) > 1e-4 or -min(seg) > 1e-4)
    if True not in loud:
        return None
    first, last = loud.index(True), len(loud) - 1 - loud[::-1].index(True)
    silent = run = longest = 0
    for k in range(first, last + 1):
        run = 0 if loud[k] else run + 1
        silent += not loud[k]
        longest = max(longest, run)
    return silent, longest * 10, (last - first) * 10


def run(exe, tmp, name, args, extra):
    env = dict(os.environ, SDL_JOYSTICK_HIDAPI="0", SMASHENGINE_SETTINGS=os.path.join(tmp, "settings.ini"), **extra)
    r = subprocess.run([exe, "--headless", "--library", os.path.join(tmp, "library.txt"), "--log-dir", os.path.join(tmp, "logs"), "--no-pads"] + args,
                       env=env, capture_output=True, text=True, timeout=300)
    out = r.stdout + r.stderr
    with open(os.path.join(tmp, name + ".log"), "w") as f:
        f.write(out)
    m = DEV.search(out)
    return out, (int(m.group(2)), float(m.group(3)), int(m.group(4))) if m else None


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "smashengine")
    if not os.path.exists(exe):
        print(f"skip: no smashengine ({exe})")
        return SKIP
    tmp = tempfile.mkdtemp(prefix="audioload_", dir="/tmp/smashengine" if os.path.isdir("/tmp/smashengine") else None)
    open(os.path.join(tmp, "library.txt"), "w").close()
    try:
        # 1. the scripted load, with the device's thread kept out of the mixing and as shipped
        hitch = ["--players", "melee:fox,melee:fox", "--quit-at", "600", "--hitch", "150:2"]
        res = {}
        for mode in ("0", "1"):
            raw = os.path.join(tmp, f"device_{mode}.raw")
            out, dev = run(exe, tmp, f"load_{mode}", hitch, {"SDL_AUDIO_DRIVER": "disk", "SDL_AUDIO_DISK_OUTPUT_FILE": raw, "SM_HITCH_LOAD": "1",
                                                            "SM_AUDIO_RESCUE": mode})
            if "audio: Melee sound for" not in out:
                print(out[-1500:])
                print("skip: no Melee match to start (needs the Melee image)")
                return SKIP
            if not dev:
                print(out[-1500:])
                print("skip: no audio device opened (SDL's disk driver)")
                return SKIP
            res[mode] = (dev, gaps(raw) if os.path.exists(raw) else None)
            print(f"     $SM_AUDIO_RESCUE={mode}: {dev[0]} underruns ({dev[1]:.1f} ms of silence), {dev[2]} mixes on the device's thread; "
                  f"output gaps {res[mode][1]}", flush=True)
        (u0, s0, _), g0 = res["0"]
        (u1, s1, r1), g1 = res["1"]
        check(u0 > 0 and s0 >= 50.0, f"the old push model: the stalls starve the device ({u0} underruns, {s0:.0f} ms of silence)")
        check(g0 is not None and g0[1] >= 50, f"...and its output has the gaps (the longest {g0[1] if g0 else '?'} ms)")
        check(u1 == 0, f"as shipped: no underrun through the stalls ({u1}, {s1:.1f} ms)")
        check(r1 > 0, f"...the device's thread mixed while the main thread was away ({r1} times)")
        check(g1 is not None and g1[0] == 0 and g1[2] > 5000, f"...and the output has no silent gap while the music plays ({g1})")
        # 2. a real load as shipped: Ultimate's LOADING, else Melee's
        for game, players in (("ultimate", "ultimate:mario,ultimate:link"), ("melee", "melee:fox,melee:marth")):
            out, dev = run(exe, tmp, f"real_{game}", ["--players", players, "--quit-at", "400"], {"SDL_AUDIO_DRIVER": "dummy"})
            if not dev or f"audio: {'Ultimate' if game == 'ultimate' else 'Melee'} sound for" not in out:
                print(f"     ({game}: no match to start)")
                continue
            hitch_ms = [float(x) for x in re.findall(r"stutter: HITCH: frame took ([\d.]+) ms", out)]
            check(dev[0] == 0, f"{game}'s match load: no underrun ({dev[0]}, {dev[1]:.1f} ms; frames up to {max(hitch_ms, default=0):.0f} ms, "
                               f"{dev[2]} mixes on the device's thread)")
            break
    finally:
        if not FAILS:
            shutil.rmtree(tmp, ignore_errors=True)
        else:
            print(f"(logs kept in {tmp})")
    print("FAIL" if FAILS else "PASS")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
