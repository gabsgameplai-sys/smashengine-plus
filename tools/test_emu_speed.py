#!/usr/bin/env python3
"""test_emu_speed.py: the router's speed, pause and step in the emulator (docs/PLAYTEST.md "Speed, pause and step"), headless
(ctest tools_emu_speed, tools_emu_speed_brawl; label emulator, not routine).

Melee or Brawl in Dolphin, or SSB64 in mupen64plus (no window, no sound) through emu_match.py --padrouter on battlefield, the router
on a scripted idle pad (padrouter --fake idle, on its own ports), the probe logging every game tick with its time (--speedlog).
(SSB64 has no place command yet, and mupen64plus takes whole percent: 12% for 0.125x; its checks of the place are left out.) Through the
router's commands (what the C-stick combos send):
  1. 1x: about 60 ticks a second; `speed 0.5`, `0.25`, `0.125`: about 30, 15, 7.5 (measured over a few wall-clock seconds each);
  2. `pause`: the probe's tick counter stops and stays stopped; `step 5` advances it by exactly 5, then `step` by exactly 1;
  3. a place command while paused waits for the next step (it is a tick's work); `resume` and `speed 1` bring the rate back;
  4. the router's log holds the speed events and its status shows the state; ending the emulator while it is paused works
     (the probe's wait ends when the emulator stops).
Skips (77) without the game image, Dolphin's no-GUI build or the padrouter binary. Several minutes (the Brawl save is made
once in the test's own Dolphin user dir).

    tools/test_emu_speed.py [--game melee|brawl] [PADROUTER]  (default: build-fe/padrouter; ports $TEST_ROUTER_PORT.., default 27890, brawl 27895)
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
NOGUI = os.path.expanduser("~/emulator_codebases/dolphin/build/Binaries/dolphin-emu-nogui")
CACHE_ROOT = os.environ.get("SMASHENGINE_CACHE", os.path.expandvars("$SM_CACHE_DIR"))
ISOS = {"melee": os.path.expandvars("$SM_GAMEDATA_DIR/melee_usa.iso"), "brawl": os.path.expandvars("$SM_GAMEDATA_DIR/brawl_rev2.iso"),
        "ssb64": os.path.expandvars("$SM_GAMEDATA_DIR/smash_64.z64")}
M64P = os.path.expanduser("~/emulator_codebases/n64/install/bin/mupen64plus")
SKIP = 77
FAILS = []
TICK = re.compile(r"speedlog tick (\d+) ms (\d+)")


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


def main():
    args = sys.argv[1:]
    game = "melee"
    if "--game" in args:
        i = args.index("--game")
        game = args[i + 1]
        del args[i:i + 2]
    router = args[0] if args else os.path.join(ROOT, "build-fe", "padrouter")
    for f, what in ((ISOS[game], f"the {game} image"), (M64P if game == "ssb64" else NOGUI, "the emulator"), (router, "padrouter")):
        if not os.path.exists(f):
            print(f"skip: no {what} ({f})")
            return SKIP
    base = int(os.environ.get("TEST_ROUTER_PORT", {"melee": "27890", "brawl": "27895", "ssb64": "27900"}[game]))
    dsu, client, control = base, base + 1, base + 2
    os.makedirs("/tmp/smashengine", exist_ok=True)
    tmp = tempfile.mkdtemp(prefix=f"emuspeed_{game}_", dir="/tmp/smashengine")
    env = dict(os.environ, EMU_MATCH_TMP=tmp, SDL_AUDIO_DRIVER="dummy", QT_QPA_PLATFORM="offscreen", PADROUTER_CONTROL_PORT=str(control),
               EMU_MATCH_CACHE=os.environ.get("EMU_MATCH_CACHE", os.path.join(CACHE_ROOT, "test", f"emu_speed_{game}")))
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
        cmd = [sys.executable, os.path.join(ROOT, "tools/emu_match.py"), game, "--p1", "fox", "--p2", "marth" if game != "ssb64" else "kirby", "--cpu", "2", "--cpu-level", "9",
               "--speedlog", "--placelog", "--stage", "battlefield" if game != "ssb64" else "last", "--padrouter", "--dsu-port", str(dsu), "--router-port", str(client),
               "--headless", "--mute"]
        if game == "melee":
            cmd += ["--cpu-idle"]
        if game == "ssb64":
            cmd.remove("--placelog")
        procs.append(subprocess.Popen(cmd, stdout=out, stderr=subprocess.STDOUT, env=env, start_new_session=True))
        log = os.path.join(tmp, f"{game}.log")

        def lines():
            try:
                with open(log, errors="replace") as f:
                    return f.read().splitlines()
            except OSError:
                return []

        def ticks():
            return [(int(m.group(1)), int(m.group(2))) for l in lines() for m in [TICK.search(l)] if m]

        def router_cmd(*a):
            r = subprocess.run([router, *a], env=env, capture_output=True, text=True, timeout=10)
            return (r.stdout + r.stderr).strip()

        def rate(seconds):
            """Game ticks per second of the emulator's own clock over `seconds` of wall time."""
            n0 = len(ticks())
            time.sleep(seconds)
            t = ticks()[n0:]
            if len(t) < 2:
                return 0.0
            return (t[-1][0] - t[0][0]) / ((t[-1][1] - t[0][1]) / 1000.0)

        end = time.time() + 300
        while time.time() < end and len(ticks()) < 120 and procs[1].poll() is None:
            time.sleep(0.5)
        if len(ticks()) < 120:
            check(False, "the match starts and the probe logs its ticks")
            return 1
        time.sleep(3)
        # 1. the rates
        base = 60.0
        for word, factor in (("1", 1.0), ("0.5", 0.5), ("0.25", 0.25), ("0.125", 0.125 if game != "ssb64" else 0.12)):
            r = router_cmd("speed", word)
            check(r.startswith("ok"), f"padrouter speed {word}: {r}")
            time.sleep(1.5 if factor > 0.2 else 2.5)
            got = rate(4.0 if factor > 0.2 else 6.0)
            if word == "1":
                base = got
                check(54.0 <= got <= 66.0, f"1x runs {got:.2f} ticks/s (about 60)")
                continue
            want = base * factor
            print(f"     {word}x: {got:.2f} ticks/s (want {want:.2f})", flush=True)
            check(abs(got - want) <= want * 0.12, f"{word}x runs {got:.2f} ticks/s (about {want:.2f})")
        # 2. pause and step (at 0.125x: the slowest, so a free-running tick would show)
        router_cmd("pause")
        time.sleep(1.5)
        t0 = ticks()[-1][0]
        time.sleep(3.0)
        t1 = ticks()[-1][0]
        check(t0 == t1, f"paused: the tick counter stops ({t0} -> {t1} over 3 s)")
        check(any(f"speed: paused before tick {t0 + 1}" in l for l in lines()), f"the probe waits before tick {t0 + 1}")
        r = router_cmd("step", "5")
        check(r.startswith("ok"), f"padrouter step 5: {r}")
        time.sleep(2.0)
        t2 = ticks()[-1][0]
        check(t2 == t0 + 5, f"step 5: exactly 5 ticks ({t0} -> {t2})")
        time.sleep(2.0)
        check(ticks()[-1][0] == t2, "and it stays stopped after them")
        router_cmd("step")
        time.sleep(1.5)
        t3 = ticks()[-1][0]
        check(t3 == t2 + 1, f"step: exactly 1 tick ({t2} -> {t3})")
        # every logged tick once, in order, no gaps: the steps ran no tick twice or skipped one
        seq = [t for t, _ in ticks()]
        check(all(b == a + 1 for a, b in zip(seq, seq[1:])), "the ticks logged run 1 by 1 with no gap or repeat")
        # 3. a place while paused waits for a step (SSB64 has no place command yet)
        n = sum("place command" in l for l in lines())
        if game != "ssb64":
            router_cmd("place")
            time.sleep(1.5)
            check(sum("place command" in l for l in lines()) == n, "paused: a place command waits (nothing placed while no tick runs)")
        router_cmd("step", "3")
        time.sleep(2.0)
        if game != "ssb64":
            check(sum("place command" in l for l in lines()) == n + 1, "the place command is taken at the next step's tick")
        check(ticks()[-1][0] == t3 + 3, f"and 3 steps ran 3 ticks ({t3} -> {ticks()[-1][0]})")
        st = router_cmd("status")
        check("speed=0.125x paused=1" in st, f"router status: {st[:80]}")
        # resume at 0.125x, then back to 1x
        router_cmd("resume")
        time.sleep(1.5)
        got = rate(6.0)
        check(abs(got - base * 0.125) <= base * 0.125 * 0.2, f"resumed at 0.125x: {got:.2f} ticks/s")
        router_cmd("speed", "1")
        time.sleep(1.5)
        got = rate(4.0)
        check(abs(got - base) <= base * 0.12, f"back to 1x: {got:.2f} ticks/s")
        ev = re.findall(r'"ev":"speed"[^}]*"what":"(\w+)"', open(rlog).read()) if os.path.exists(rlog) else []
        check(ev.count("step") == 3 and "pause" in ev and "resume" in ev, f"router log: the speed events ({ev})")
        # 4. ended while paused
        router_cmd("pause")
        time.sleep(1.0)
        t_end = time.time()
        procs[1].terminate()
        try:
            procs[1].wait(30)
            check(True, f"the emulator ends while paused ({time.time() - t_end:.1f} s)")
        except subprocess.TimeoutExpired:
            check(False, "the emulator ends while paused")
    finally:
        for p in reversed(procs):   # (only the processes this test started; emu_match stops Dolphin on SIGTERM)
            if p.poll() is None:
                p.terminate()
                try:
                    p.wait(20)
                except subprocess.TimeoutExpired:
                    p.kill()
        if not FAILS and not os.environ.get("TEST_KEEP"):
            shutil.rmtree(tmp, ignore_errors=True)
        else:
            print(f"logs kept in {tmp}")
    print(f"tools_emu_speed ({game}): " + ("FAIL" if FAILS else "all passed"))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
