#!/usr/bin/env python3
"""test_app_rotate.py: our app's rotating opponents (docs/PLAYTEST.md "Rotating the opponents"), headless (ctest tools_app_rotate).

smashengine --headless on a Melee match of four (Kirby and the first three of --rotate-list, as `smdev verify --rotate` starts it):
  1. scripted: --rotate-at steps to the next three at two session ticks, with screenshots (--shot-at) of each batch: the log
     names each batch (the list wraps: 8 entries, batches of three, the last one 6, 7, 0), the match restarts and loads each time;
  2. through a router (padrouter --fake idle on private ports, never the default ones): `padrouter rotate` = the next three,
     `rotate prev` = back, and `status` says rotate=N while the app follows it.
Nothing audible (SDL's dummy audio driver), no window (headless), no adapter (--fake), the app's own empty library and log folder.
Skips (77) without the binaries or a Melee match to start. About 45 s.

    tools/test_app_rotate.py [SMASHENGINE [PADROUTER]]   (default: build-fe/...; ports $TEST_ROUTER_PORT.., default 27930)
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SKIP = 77
FAILS = []
LIST = "melee:mario,melee:donkey_kong,melee:link,melee:samus,melee:yoshi,melee:fox,melee:pikachu,melee:luigi"
PLAYERS = "melee:kirby,melee:mario,melee:donkey_kong,melee:link"
ROT = re.compile(r"playtest: rotate \((\w+)\): batch (\d+)/(\d+) \(position (-?\d+)\) at tick (\d+): P2 (\S+), P3 (\S+), P4 (\S+)")


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


def wait_for(path, pattern, count, timeout):
    """Wait until the file has `count` lines matching pattern; True when it does."""
    end = time.time() + timeout
    while time.time() < end:
        try:
            if len(re.findall(pattern, open(path, errors="replace").read())) >= count:
                return True
        except OSError:
            pass
        time.sleep(0.2)
    return False


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "smashengine")
    router = sys.argv[2] if len(sys.argv) > 2 else os.path.join(ROOT, "build-fe", "padrouter")
    if not os.path.exists(exe) or not os.path.exists(router):
        print(f"skip: no smashengine or padrouter ({exe}, {router})")
        return SKIP
    base = int(os.environ.get("TEST_ROUTER_PORT", "27930"))
    dsu, client, control = base, base + 1, base + 2
    tmp = tempfile.mkdtemp(prefix="approtate_", dir="/tmp/smashengine" if os.path.isdir("/tmp/smashengine") else None)
    lib = os.path.join(tmp, "library.txt")
    open(lib, "w").close()
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", QT_QPA_PLATFORM="offscreen")
    common = ["--headless", "--library", lib, "--no-pads", "--games", "melee", "--players", PLAYERS, "--rotate-list", LIST]
    procs = []
    try:
        # 1. scripted
        out = os.path.join(tmp, "scripted.txt")
        shots = os.path.join(tmp, "shot")
        with open(out, "w") as f:
            r = subprocess.run([exe, *common, "--log-dir", os.path.join(tmp, "logs1"), "--rotate-at", "600,1500", "--shot-at", "500,1100,1800",
                                "--shot-prefix", shots, "--quit-at", "1900"], env=env, stdout=f, stderr=subprocess.STDOUT, timeout=300)
        text = open(out, errors="replace").read()
        if "match start:" not in text:
            print(text[-1500:])
            print("skip: no match to run on (needs the Melee image)")
            return SKIP
        rot = [ROT.search(l) for l in text.splitlines()]
        rot = [m.groups() for m in rot if m]
        check(r.returncode == 0, f"the scripted run exits cleanly ({r.returncode})")
        check([x[1:5] for x in rot] == [("2", "3", "1", "600"), ("3", "3", "2", "1500")], f"two rotations: batches 2/3 and 3/3 ({[x[1:5] for x in rot]})")
        check(rot and rot[0][5:] == ("melee:samus", "melee:yoshi", "melee:fox") and rot[1][5:] == ("melee:pikachu", "melee:luigi", "melee:mario"),
              f"the batches are the list's next three, the last wrapping ({[x[5:] for x in rot]})")
        check(text.count("match start:") == 3, f"the match loaded three times ({text.count('match start:')})")
        check(all(os.path.getsize(f"{shots}_{t}.png") > 10000 for t in (500, 1100, 1800) if os.path.exists(f"{shots}_{t}.png"))
              and all(os.path.exists(f"{shots}_{t}.png") for t in (500, 1100, 1800)), "a screenshot of each batch")
        # 2. through a router
        rproc = subprocess.Popen([router, "--fake", "idle", "--mode", "engine", "--quiet", "--dsu-port", str(dsu), "--client-port", str(client),
                                  "--control-port", str(control)], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
        procs.append(rproc)
        renv = dict(env, PADROUTER_CONTROL_PORT=str(control))

        def cmd(*a):
            return subprocess.run([router, *a], env=renv, capture_output=True, text=True, timeout=10).stdout.strip()

        time.sleep(0.4)
        out2 = os.path.join(tmp, "router.txt")
        with open(out2, "w") as f:
            aproc = subprocess.Popen([exe, *common, "--log-dir", os.path.join(tmp, "logs2"), "--padrouter", "--padrouter-port", str(client)],
                                     env=env, stdout=f, stderr=subprocess.STDOUT, start_new_session=True)
        procs.append(aproc)
        check(wait_for(out2, r"match start:", 1, 120), "the app started its first match")
        time.sleep(1.0)
        for what, args, n, batch in (("next", ["rotate"], 2, 2), ("prev", ["rotate", "prev"], 3, 1), ("prev again", ["rotate", "prev"], 4, 3)):
            cmd(*args)
            ok = wait_for(out2, r"match start:", n, 60)
            time.sleep(1.0)
            text2 = open(out2, errors="replace").read()
            got = [m.groups() for l in text2.splitlines() for m in [ROT.search(l)] if m]
            check(ok and got and got[-1][0] == "router" and int(got[-1][1]) == batch,
                  f"the router's rotate {what}: the app restarts its match on batch {batch} ({got[-1][:5] if got else None})")
        pos = re.search(r"rotate=(-?\d+)", cmd("status"))
        check(pos and int(pos.group(1)) == -1, f"status says the position ({pos.group(0) if pos else None})")
    finally:
        for p in reversed(procs):   # (the ones this test started, by pid)
            if p.poll() is None:
                p.terminate()
                try:
                    p.wait(10)
                except subprocess.TimeoutExpired:
                    p.kill()
        shutil.rmtree(tmp, ignore_errors=True)
    print("tools_app_rotate: " + ("FAIL" if FAILS else "ok"))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
