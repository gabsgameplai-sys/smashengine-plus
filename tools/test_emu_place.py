#!/usr/bin/env python3
"""test_emu_place.py: the router's place command in the emulator (docs/PLAYTEST.md "place"), headless (ctest tools_emu_place).

Melee in Dolphin (no window, no sound) through emu_match.py --padrouter on battlefield, the router on a scripted pad
(padrouter --fake idle, on its own ports), the probe logging the fighters after a place (--placelog):
  1. `padrouter place` (what the chord + Start sends): every fighter goes to its mark (data/playtest/marks.toml: the
     numbers emu_match.py passes as --marks) facing the centre, with no speed, and stands (Wait) on the floor within
     a few dozen ticks; the router's log holds the place event and its status counts it;
  2. P2's CPU is made to fight, and then, mid-action, a second place: P2 is back at its mark and in Wait again.
Brawl (--game brawl, ctest tools_emu_place_brawl): the same on battlefield with P1 (Fox) on a looping scripted pad (attacks,
specials, jumps: padrouter --fake) and P2 (Marth) a level 9 CPU; the router's place is sent until a fighter was in the
middle of something at the place (the probe logs the status each fighter was in), twice; the probe logs the fighters
after each place (--placelog: status, position, facing, situation, summed energy speeds) and the test shows they are at
the marks, facing the centre, in Wait (status 0) on the ground with no speed.
Ultimate (--game ultimate, ctest tools_emu_place_ultimate): the same through emu_match.py --padrouter --headless in an Eden
slot (Qt's offscreen platform: no window can exist; nothing audible) on Final Destination, P1 (Mario) on a looping scripted
pad, P2 (Fox) the play route's CPU; the plugin logs the fighters for 40 frames after each place (run/placelog), twice with a
fighter in the middle of something. --game ultimate-specials (ctest tools_emu_place_ultimate_specials): tick-exact places in
scripted traces (the scripts' `place` lines, probes/switch/plugin/src/place.rs) out of a grab, Yoshi's egg, a ledge hang, Samus's
grapple beam, Link's bow and held bomb, the air and a hitlag, each followed by moves that end through the game's own
transitions; and, with build-sim/ultimatesim, our app's place (sim_place_fighter on the same lines) against the game's.
Smash 4 (--game sm4sh, ctest tools_emu_place_sm4sh): the same through emu_match.py sm4sh --padrouter --headless (Cemu with its
window parked at opacity 0 and never focused, no audio device; under tools/cemulock.py) on Final Destination, P1 (Mario) on the
looping scripted pad, P2 (Fox) the play route's CPU; the probe logs the fighters for 40 frames after each place (placelog=1), twice
with a fighter in the middle of something. --game sm4sh-specials (ctest tools_emu_place_sm4sh_specials): tick-exact places in one
traced match (the script's `place` lines, probes/cemu/sm4sh_probe.c place_frame) out of a ledge hang, a grab (both fighters), a
jab's hitlag, a launch, Super Jump Punch, a held shield and a double jump, then a jump and double jump again.
Skips (77) without the game image, Dolphin's no-GUI build (Eden for Ultimate) or the padrouter binary. About a minute each
(Ultimate's specials: six Eden boots, about two minutes).

    tools/test_emu_place.py [--game melee|brawl|brawl-specials|ultimate|ultimate-specials|sm4sh|sm4sh-specials] [PADROUTER]
    (default: build-fe/padrouter; ports $TEST_ROUTER_PORT.., default 27870, brawl 27880, ultimate 27980, sm4sh 28000)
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
ISO = os.path.expandvars("$SM_GAMEDATA_DIR/melee_usa.iso")
NOGUI = os.path.expanduser("~/emulator_codebases/dolphin/build/Binaries/dolphin-emu-nogui")
CACHE_ROOT = os.environ.get("SMASHENGINE_CACHE", os.path.expandvars("$SM_CACHE_DIR"))
SKIP = 77
FAILS = []
PLACELOG = re.compile(r"placelog tick (\d+): P(\d) motion (\d+) pos (\S+) (\S+) facing (\S+) air (\d+) vel (\S+) (\S+) grvel (\S+) floor (-?\d+) hitlag (\d)")
WAIT = 14   # ftCo_MS_Wait


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


def main():
    args = [a for a in sys.argv[1:]]
    game = "melee"
    if "--game" in args:
        i = args.index("--game")
        game = args[i + 1]
        del args[i:i + 2]
    router = args[0] if args else os.path.join(ROOT, "build-fe", "padrouter")
    if game == "brawl-specials":
        return main_brawl_specials()
    if game == "brawl":
        return main_brawl(router)
    if game == "ultimate":
        return main_ultimate(router)
    if game == "ultimate-specials":
        return main_ultimate_specials()
    if game == "sm4sh":
        return main_sm4sh(router)
    if game == "sm4sh-specials":
        return main_sm4sh_specials()
    for f, what in ((ISO, "the Melee image"), (NOGUI, "Dolphin's no-GUI build"), (router, "padrouter")):
        if not os.path.exists(f):
            print(f"skip: no {what} ({f})")
            return SKIP
    import emu_match
    marks = [tuple(float(v) for v in m.split(",")) for m in emu_match.resolve_marks("melee", "battle").split(";")]
    base = int(os.environ.get("TEST_ROUTER_PORT", "27870"))
    dsu, client, control = base, base + 1, base + 2
    os.makedirs("/tmp/smashengine", exist_ok=True)
    tmp = tempfile.mkdtemp(prefix="emuplace_", dir="/tmp/smashengine")
    env = dict(os.environ, EMU_MATCH_TMP=tmp, SDL_AUDIO_DRIVER="dummy", PADROUTER_CONTROL_PORT=str(control),
               EMU_MATCH_CACHE=os.environ.get("EMU_MATCH_CACHE", os.path.join(CACHE_ROOT, "test", "emu_place")))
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
                                       "marth", "--cpu", "2", "--cpu-level", "9", "--cpu-idle", "--cpulog", "--placelog", "--stage",
                                       "battlefield", "--padrouter", "--dsu-port", str(dsu), "--router-port", str(client), "--headless",
                                       "--mute"], stdout=out, stderr=subprocess.STDOUT, env=env, start_new_session=True))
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

        def placelogs(ls, after):
            i = next((k for k, l in enumerate(ls) if after in l), len(ls))
            return [tuple(m.groups()) for l in ls[i:] for m in [PLACELOG.search(l)] if m]

        def router_cmd(*args):
            r = subprocess.run([router, *args], env=env, capture_output=True, text=True, timeout=10)
            return (r.stdout + r.stderr).strip()

        def verify(ls, after, label):
            rows = placelogs(ls, after)
            for port in (1, 2):
                mine = [r for r in rows if int(r[1]) == port]
                x, y, f = marks[port - 1]
                last = mine[-1]
                check(abs(float(last[3]) - x) < 0.05 and abs(float(last[4]) - y) < 0.05,
                      f"{label}: P{port} at its mark ({x:g}, {y:g}): ({last[3]}, {last[4]})")
                check(float(last[5]) == f, f"{label}: P{port} faces {f:+g} (the centre)")
                check(int(last[2]) == WAIT, f"{label}: P{port} in Wait (motion {last[2]})")
                check(int(last[6]) == 0 and float(last[7]) == 0 and float(last[9]) == 0, f"{label}: P{port} on the ground, no speed")
                first = next((r for r in mine if int(r[2]) != WAIT or abs(float(r[3]) - x) < 0.05), mine[0])
                t0 = int(mine[0][0])
                at_wait = next((int(r[0]) - t0 for r in mine if int(r[2]) == WAIT and abs(float(r[4]) - y) < 0.05), None)
                states = sorted({int(r[2]) for r in mine})
                print(f"     P{port}: first row tick {t0} in motion {mine[0][2]}; in Wait at the mark {at_wait} ticks later; states seen {states}")
                check(at_wait is not None and at_wait <= 30, f"{label}: P{port} stands within 30 ticks ({at_wait})")

        # the match runs: wait for ticks (the CPU log is on)
        ls = wait_for(lambda ls: sum("cpulog tick" in l for l in ls) >= 4, 180, "the match starts")
        if ls is None:
            return 1
        before = [l for l in ls if "cpulog tick" in l][-1]
        print("     before:", before.split("] ")[-1])
        check(router_cmd("place").startswith("ok place 1"), "padrouter place")
        ls = wait_for(lambda ls: len(placelogs(ls, "place command")) >= 70, 60, "the probe places both and logs 40 ticks")
        if ls:
            verify(ls, "place command", "place 1")
            st = router_cmd("status")
            check("places=1" in st, f"router status counts it ({st.split(' source')[0]})")
        # 2. the CPU fights, then a place in the middle of it
        router_cmd("bot", "2", "toggle")
        time.sleep(6)
        n = len([l for l in lines() if "place command" in l])
        router_cmd("bot", "2", "toggle")
        router_cmd("place")
        ls = wait_for(lambda ls: len([l for l in ls if "place command" in l]) > n and
                      len(placelogs(ls[max(i for i, l in enumerate(ls) if "place command" in l):], "place command")) >= 70,
                      60, "the second place is logged for 40 ticks")
        if ls:
            last = max(i for i, l in enumerate(ls) if "place command" in l)
            verify(ls[last:], "place command", "place 2 (mid-action)")
        evs = re.findall(r'"ev":"place"', open(rlog).read()) if os.path.exists(rlog) else []
        check(len(evs) == 2, f"router log: two place events ({len(evs)})")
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
    print("tools_emu_place: " + ("FAIL" if FAILS else "all passed"))
    return 1 if FAILS else 0


# --- Brawl ---
BRAWL_ISO = os.path.expandvars("$SM_GAMEDATA_DIR/brawl_rev2.iso")
BRAWL_LOG = re.compile(r"placelog tick (\d+): P(\d) status (-?\d+) pos (\S+) (\S+) facing (\S+) situation (\d+) vel (\S+) (\S+) hitlag (-?\d+)")
BRAWL_WAS = re.compile(r"brawl: tick (\d+): P(\d) was in status (\d+), situation (\d+), at \((\S+), (\S+)\)")
BRAWL_PAD = """# P1 (Fox) attacks, specials and jumps for 2.5 s of every 8 s, then stands still, so a place lands in the middle of
# something and the fighter is not driven again right after it (padrouter --fake)
0 1 - 0 0
300 1 A 0 0
400 1 - 0 0
700 1 B 0 80
1500 1 - 0 0
1700 1 X 0 0
1800 1 - 0 0
1950 1 B 80 0
2500 1 - 0 0
loop 8000
"""


def main_brawl(router):
    for f, what in ((BRAWL_ISO, "the Brawl image"), (NOGUI, "Dolphin's no-GUI build"), (router, "padrouter")):
        if not os.path.exists(f):
            print(f"skip: no {what} ({f})")
            return SKIP
    import emu_match
    marks = [tuple(float(v) for v in m.split(",")) for m in emu_match.resolve_marks("brawl", os.environ.get("TEST_STAGE", "battlefield")).split(";")]
    base = int(os.environ.get("TEST_ROUTER_PORT", "27880"))
    dsu, client, control = base, base + 1, base + 2
    os.makedirs("/tmp/smashengine", exist_ok=True)
    tmp = tempfile.mkdtemp(prefix="emuplacebrawl_", dir="/tmp/smashengine")
    env = dict(os.environ, EMU_MATCH_TMP=tmp, SDL_AUDIO_DRIVER="dummy", QT_QPA_PLATFORM="offscreen", PADROUTER_CONTROL_PORT=str(control),
               EMU_MATCH_CACHE=os.environ.get("EMU_MATCH_CACHE", os.path.join(CACHE_ROOT, "test", "emu_place_brawl")))
    pad = os.path.join(tmp, "p1.pad")
    open(pad, "w").write(BRAWL_PAD)
    rlog = os.path.join(tmp, "router.jsonl")
    procs = []
    try:
        procs.append(subprocess.Popen([router, "--fake", pad, "--mode", "emu", "--quiet", "--log", rlog, "--dsu-port", str(dsu),
                                       "--client-port", str(client), "--control-port", str(control)],
                                      stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True))
        time.sleep(0.5)
        if procs[0].poll() is not None:
            check(False, f"padrouter runs on ports {dsu}-{control}")
            return 1
        out = open(os.path.join(tmp, "emu_match.out"), "w")
        procs.append(subprocess.Popen([sys.executable, os.path.join(ROOT, "tools/emu_match.py"), "brawl", "--p1", "fox", "--p2",
                                       "marth", "--cpu", "2", "--cpu-level", "9", "--placelog", "--stage", os.environ.get("TEST_STAGE", "battlefield"), "--padrouter",
                                       "--dsu-port", str(dsu), "--router-port", str(client), "--headless", "--mute"],
                                      stdout=out, stderr=subprocess.STDOUT, env=env, start_new_session=True))
        log = os.path.join(tmp, "brawl.log")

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

        def router_cmd(*a):
            r = subprocess.run([router, *a], env=env, capture_output=True, text=True, timeout=10)
            return (r.stdout + r.stderr).strip()

        def place_once(nth, label):
            """One place command; the probe's rows after it. Returns (was, rows) with was[port] = (status, situation, x, y)."""
            n = sum("place command" in l for l in lines())
            router_cmd("place")
            ls = wait_for(lambda ls: sum("place command" in l for l in ls) > n and
                          len(rows_after(ls, n)) >= 70, 60, f"{label}: the probe places and logs 40 ticks")
            if ls is None:
                return None, None
            return was_after(ls, n), rows_after(ls, n)

        def after(ls, n):
            idx = [i for i, l in enumerate(ls) if "place command" in l]
            return ls[idx[n]:] if len(idx) > n else []

        def rows_after(ls, n):
            return [tuple(m.groups()) for l in after(ls, n) for m in [BRAWL_LOG.search(l)] if m]

        def was_after(ls, n):
            return {int(m.group(2)): (int(m.group(3)), int(m.group(4)), float(m.group(5)), float(m.group(6)))
                    for l in after(ls, n)[:40] for m in [BRAWL_WAS.search(l)] if m}

        def evaluate(rows, was):
            """Per fighter: the first row standing in Wait (status 0) on the ground, and what it shows. Returns (ok, [(ok, text)])."""
            res = []
            for port in (1, 2):
                mine = [r for r in rows if int(r[1]) == port]
                x, y, f = marks[port - 1]
                t0 = int(mine[0][0])
                # P1 is a quiet pad: it must stand in Wait. P2 is a CPU that may walk off the tick it lands: it must land.
                st = next((r for r in mine if (int(r[2]) == 0 or port == 2) and int(r[6]) == 0 and int(r[0]) > t0), None)   # (not the place tick's own row)
                states = []
                for r in mine:
                    if not states or states[-1] != int(r[2]):
                        states.append(int(r[2]))
                w = was.get(port, ("?",) * 4)
                print(f"     P{port}: was in status {w[0]} (situation {w[1]}) at ({w[2]}, {w[3]}); first row tick {t0}; statuses {states}", flush=True)
                what = "stands in Wait on the ground" if port == 1 else "lands on the ground"
                if st is None:
                    res.append((False, f"P{port} {what} within 40 ticks"))
                    continue
                dt = int(st[0]) - t0
                res.append((dt <= 30, f"P{port} {what} {dt} ticks after the place (within 30; status {st[2]})"))
                res.append((abs(float(st[3]) - x) < 0.05 and abs(float(st[4]) - y) < 0.05,
                            f"P{port} at its mark ({x:g}, {y:g}): ({st[3]}, {st[4]})"))
                res.append((float(st[5]) == f, f"P{port} faces {f:+g} (the centre): {st[5]}"))
                res.append((abs(float(st[8])) < 1e-6, f"P{port} has no vertical speed ({st[7]}, {st[8]})"))
            return all(r[0] for r in res), res

        ls = wait_for(lambda ls: any("match started" in l for l in ls), 240, "the match starts")
        if ls is None:
            return 1
        time.sleep(14)   # (the fighters have entered; P1's pad loop and P2's CPU are on)
        got = 0
        for nth in (1, 2):
            for attempt in range(10):   # until a fighter was in the middle of something at the place and all went well
                was, rows = place_once(got, f"place {nth}")
                if rows is None:
                    return 1
                got += 1
                mid = [p for p, w in was.items() if w[0] != 0 or w[1] != 0]
                ok, res = evaluate(rows, was)
                if (mid and ok) or attempt == 9:
                    break
                print(f"     (attempt {attempt + 1}: {'standing at the place' if not mid else 'not all ok'}; again)", flush=True)
                time.sleep(1.0)
            label = f"place {nth}" + (" (mid-action)" if mid else "")
            check(bool(mid), f"{label}: a fighter was not standing at the place (P{mid}: statuses {[was[p][0] for p in mid]}, situations {[was[p][1] for p in mid]}; attempt {attempt + 1})")
            for ok1, text in res:
                check(ok1, f"{label}: {text}")
            time.sleep(2)
        st = router_cmd("status")
        check(f"places={got}" in st, f"router status counts the places ({st.split(' source')[0]})")
        evs = re.findall(r'"ev":"place"', open(rlog).read()) if os.path.exists(rlog) else []
        check(len(evs) == got, f"router log: {got} place events ({len(evs)})")
    finally:
        for p in reversed(procs):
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
    print("tools_emu_place (brawl): " + ("FAIL" if FAILS else "all passed"))
    return 1 if FAILS else 0


# --- Brawl: specials after a place (a place leaves the status request queue as the game itself would) ---
# Tick-exact traces (probes/dolphin/run_probe.py with BRAWL_PLACE_AT / BRAWL_PLACE_MARKS: the probe places both fighters at
# tick 400 as the router's place does), no router. Each case: the fighter runs at P2, uses a special that ends through the
# status queue, and the trace must never show a status below 0 (the old probe left the queue's write cursor one slot behind
# the top, so the game's NEXT own request was never read and the fighter changed to 0xCCCCCCCC): Yoshi's Egg Lay (the egg
# escapes to Fall), Samus's Bomb (back to Wait) and Pit's Wings of Icarus (to Wait). About 30 s.
SPECIALS = (("yoshi", 0, 0, 14, 1), ("samus", 0, -127, 0, 0), ("pit", 127, 0, 0, 0))   # fighter, stick x, y, status it must reach, port


def specials_script(fighter, sx, sy):
    t0 = 450
    L = [f"# test_emu_place brawl-specials: {fighter}", f"fighters {fighter} marth", "stage final", "items off", "", "0 1 - 0 0",
         f"{t0} 0 - 127 0", f"{t0 + 30} 0 - 0 0", f"{t0 + 65} 0 B {sx} {sy}", f"{t0 + 95} 0 - 0 0"]
    t, d = t0 + 130, 1
    while t < t0 + 600:   # (the victim of Egg Lay mashes its way out)
        L.append(f"{t} 1 - {127 * d} 0")
        d, t = -d, t + 3
    L += [f"{t0 + 600} 1 - 0 0", f"{t0 + 620} 0 - 0 0"]
    return "\n".join(L) + "\n"


def main_brawl_specials():
    import json
    for f, what in ((BRAWL_ISO, "the Brawl image"), (NOGUI, "Dolphin's no-GUI build")):
        if not os.path.exists(f):
            print(f"skip: no {what} ({f})")
            return SKIP
    os.makedirs("/tmp/smashengine", exist_ok=True)
    tmp = tempfile.mkdtemp(prefix="emuplacespec_", dir="/tmp/smashengine")
    env = dict(os.environ, SMDEV_OUT=tmp, QT_QPA_PLATFORM="offscreen", SDL_AUDIO_DRIVER="dummy", BRAWL_PLACE_AT="400",
               BRAWL_PLACE_MARKS="-30,0.65,1;30,0.65,-1")
    for fighter, sx, sy, want, port in SPECIALS:
        script, out = os.path.join(tmp, fighter + ".txt"), os.path.join(tmp, fighter + ".jsonl")
        open(script, "w").write(specials_script(fighter, sx, sy))
        r = subprocess.run([sys.executable, os.path.join(ROOT, "probes/dolphin/run_probe.py"), "--iso", BRAWL_ISO, "--inputs", script,
                            "--out", out, "--ticks", "1000"], env=env, capture_output=True, text=True, timeout=600)
        if not os.path.exists(out):
            check(False, f"{fighter}: the probe ran ({(r.stdout + r.stderr)[-300:]})")
            continue
        states = {0: [], 1: []}   # per port: the status runs after the place
        for line in open(out):
            row = json.loads(line)
            if row["tick"] < 405:
                continue
            for ft in row["fighters"]:
                s = states[ft["port"]]
                if not s or s[-1] != ft["state"]:
                    s.append(ft["state"])
        check(all(st >= 0 for p in states for st in states[p]), f"{fighter}: no garbage status after the place (statuses P1 {states[0][:12]}, P2 {states[1][:12]})")
        if fighter == "yoshi":   # the victim: Yoshi_Egg (236), then the escape into Fall (14)
            ok = 236 in states[1] and want in states[1][states[1].index(236) + 1:]
            special = states[1]
        else:   # the user: its special's statuses, then Wait
            i = next((k for k, st in enumerate(states[0]) if st >= 270), None)
            ok = i is not None and 0 in states[0][i:]
            special = states[0]
        check(ok, f"{fighter}: the special ends (P{port + 1}: {special[:14]})")
    if not FAILS:
        shutil.rmtree(tmp, ignore_errors=True)
    else:
        print(f"logs kept in {tmp}")
    print("tools_emu_place (brawl-specials): " + ("FAIL" if FAILS else "all passed"))
    return 1 if FAILS else 0


# --- Ultimate (Eden, the Skyline plugin: probes/switch/plugin/src/place.rs) ---
ULT_NSP = os.path.expandvars("$SM_GAMEDATA_DIR/ultimate_13.0.2.nsp")
EDEN = os.path.expanduser("~/emulator_codebases/eden/build/bin/eden.app/Contents/MacOS/eden")
ULT_LOG = re.compile(r"placelog tick (\d+): P(\d) status (-?\d+) pos (\S+) (\S+) facing (\S+) situation (\d+) vel (\S+) (\S+) hitlag (\d+)")
ULT_WAS = re.compile(r"place: tick (\d+): P(\d) placed at \((\S+), (\S+)\) facing (\S+); was status (-?\d+) situation (\d+)")
ULT_PAD = """# P1 (Mario) attacks, specials and jumps for 2.5 s of every 8 s, then stands still (padrouter --fake)
0 1 - 0 0
300 1 A 0 0
400 1 - 0 0
700 1 B 0 80
1500 1 - 0 0
1700 1 X 0 0
1800 1 - 0 0
1950 1 B 80 0
2500 1 - 0 0
loop 8000
"""


def main_ultimate(router):
    """The router's place in a play session: emu_match.py ultimate --padrouter --headless (an Eden slot, offscreen)."""
    for f, what in ((ULT_NSP, "the Ultimate image"), (EDEN, "Eden's probes build"), (router, "padrouter")):
        if not os.path.exists(f):
            print(f"skip: no {what} ({f})")
            return SKIP
    import emu_match
    marks = [tuple(float(v) for v in m.split(",")) for m in emu_match.resolve_marks("ultimate", "end").split(";")]
    base = int(os.environ.get("TEST_ROUTER_PORT", "27980"))
    dsu, client, control = base, base + 1, base + 2
    os.makedirs("/tmp/smashengine", exist_ok=True)
    tmp = tempfile.mkdtemp(prefix="emuplaceult_", dir="/tmp/smashengine")
    env = dict(os.environ, EMU_MATCH_TMP=tmp, PADROUTER_CONTROL_PORT=str(control),
               EMU_MATCH_CACHE=os.environ.get("EMU_MATCH_CACHE", os.path.join(CACHE_ROOT, "test", "emu_place_ultimate")))
    pad = os.path.join(tmp, "p1.pad")
    open(pad, "w").write(ULT_PAD)
    rlog = os.path.join(tmp, "router.jsonl")
    procs = []
    try:
        procs.append(subprocess.Popen([router, "--fake", pad, "--mode", "emu", "--quiet", "--log", rlog, "--dsu-port", str(dsu),
                                       "--client-port", str(client), "--control-port", str(control)],
                                      stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True))
        time.sleep(0.5)
        if procs[0].poll() is not None:
            check(False, f"padrouter runs on ports {dsu}-{control}")
            return 1
        out_path = os.path.join(tmp, "emu_match.out")
        out = open(out_path, "w")
        procs.append(subprocess.Popen([sys.executable, os.path.join(ROOT, "tools/emu_match.py"), "ultimate", "--p1", "mario", "--p2", "fox",
                                       "--stage", "final_destination", "--placelog", "--padrouter", "--dsu-port", str(dsu),
                                       "--router-port", str(client), "--headless", "--mute"],
                                      stdout=out, stderr=subprocess.STDOUT, env=env, start_new_session=True))
        log = [None]

        def lines():
            if log[0] is None:   # the slot emu_match took: its probe folder holds the plugin's log (fresh once Eden is started)
                text = open(out_path, errors="replace").read()
                m = re.search(r"ultimate: Eden slot \d+ \((.+)\)", text)
                if not m or "emulator pid" not in text:
                    return []
                log[0] = os.path.join(m.group(1), "sdmc/smashprobe/debug.log")
            try:
                with open(log[0], errors="replace") as f:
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

        def router_cmd(*a):
            r = subprocess.run([router, *a], env=env, capture_output=True, text=True, timeout=10)
            return (r.stdout + r.stderr).strip()

        def after(ls, n):
            idx = [i for i, l in enumerate(ls) if "place command" in l]
            return ls[idx[n]:] if len(idx) > n else []

        def rows_after(ls, n):
            return [tuple(m.groups()) for l in after(ls, n) for m in [ULT_LOG.search(l)] if m]

        def was_after(ls, n):
            return {int(m.group(2)): (int(m.group(6)), int(m.group(7))) for l in after(ls, n)[:60] for m in [ULT_WAS.search(l)] if m}

        def evaluate(rows, was):
            res = []
            for port in (1, 2):
                mine = [r for r in rows if int(r[1]) == port]
                x, y, f = marks[port - 1]
                if not mine:
                    res.append((False, f"P{port} logged after the place"))
                    continue
                t0 = int(mine[0][0])
                # P1 is a quiet pad here: it must stand in Wait. P2 is the CPU, which may act the tick it stands: it must be on the ground.
                st = next((r for r in mine if (int(r[2]) == 0 or port == 2) and int(r[6]) == 0 and abs(float(r[3]) - x) < 0.05), None)
                states = []
                for r in mine:
                    if not states or states[-1] != int(r[2]):
                        states.append(int(r[2]))
                w = was.get(port, ("?", "?"))
                print(f"     P{port}: was in status {w[0]} (situation {w[1]}); first row tick {t0}; statuses {states}", flush=True)
                what = "stands in Wait on the ground at its mark" if port == 1 else "is on the ground at its mark"
                if st is None:
                    res.append((False, f"P{port} {what} within 40 ticks"))
                    continue
                dt = int(st[0]) - t0
                res.append((dt <= 3, f"P{port} {what} {dt} ticks after the place (within 3; status {st[2]})"))
                res.append((abs(float(st[3]) - x) < 0.05 and abs(float(st[4]) - y) < 0.05, f"P{port} at its mark ({x:g}, {y:g}): ({st[3]}, {st[4]})"))
                res.append((float(st[5]) == f, f"P{port} faces {f:+g} (the centre): {st[5]}"))
                res.append((abs(float(st[7])) < 1e-4 and abs(float(st[8])) < 1e-4, f"P{port} has no speed ({st[7]}, {st[8]})"))
            return all(r[0] for r in res), res

        ls = wait_for(lambda ls: any("place: marks" in l for l in ls), 300, "the match starts with the marks (run/place.txt)")
        if ls is None:
            return 1
        time.sleep(8)   # (the entrances)
        got = 0
        for nth in (1, 2):
            for attempt in range(10):   # until a fighter was in the middle of something at the place and all went well
                n = sum("place command" in l for l in lines())
                router_cmd("place")
                ls = wait_for(lambda ls: sum("place command" in l for l in ls) > n and len(rows_after(ls, n)) >= 80, 60,
                              f"place {nth}: the plugin places and logs 40 ticks")
                if ls is None:
                    return 1
                got += 1
                was, rows = was_after(ls, n), rows_after(ls, n)
                mid = [p for p, w in was.items() if w[0] != 0 or w[1] != 0]
                ok, res = evaluate(rows, was)
                if (mid and ok) or attempt == 9:
                    break
                print(f"     (attempt {attempt + 1}: {'standing at the place' if not mid else 'not all ok'}; again)", flush=True)
                time.sleep(1.0)
            label = f"place {nth}" + (" (mid-action)" if mid else "")
            check(bool(mid), f"{label}: a fighter was not standing at the place (P{mid}; attempt {attempt + 1})")
            for ok1, text in res:
                check(ok1, f"{label}: {text}")
            time.sleep(2)
        st = router_cmd("status")
        check(f"places={got}" in st, f"router status counts the places ({st.split(' source')[0]})")
        evs = re.findall(r'"ev":"place"', open(rlog).read()) if os.path.exists(rlog) else []
        check(len(evs) == got, f"router log: {got} place events ({len(evs)})")
        bridged = len(re.findall(r"place: router command", open(out_path, errors="replace").read()))
        check(bridged == got, f"emu_match's subscription handed the plugin {got} places ({bridged})")
    finally:
        for p in reversed(procs):   # (only the processes this test started; emu_match stops its Eden and frees the slot)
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
    print("tools_emu_place (ultimate): " + ("FAIL" if FAILS else "all passed"))
    return 1 if FAILS else 0


# --- Ultimate: tick-exact places in scripted traces (the scripts' `place` lines), then moves that end through the game's own
# transitions; our app's place (ultimatesim applies the same lines through sim_place_fighter) against the game's ---
FD_Y = 0.01026   # Final Destination's and Battlefield's floor under a standing fighter (data/playtest/marks.toml [ultimate])
ULT_SCENARIOS = {
    # Mario: standing; Fox held in a grab (the grab cut); Super Jump Punch after it (to its landing); a grab and throw after
    # that place; in a jump
    "mario": ("mario fox", "end", 720, f"""
place 200 0 -30 {FD_Y} 1
place 200 1 30 {FD_Y} -1
place 230 0 21.4 {FD_Y} 1
260 0 Z 0 0
262 0 - 0 0
place 290 0 -30 {FD_Y} 1
place 290 1 30 {FD_Y} -1
330 0 B 0 1
332 0 - 0 0
place 430 0 21.4 {FD_Y} 1
460 0 Z 0 0
462 0 - 0 0
490 0 - 1 0
495 0 - 0 0
600 0 X 0 0
602 0 - 0 0
place 610 0 -30 {FD_Y} 1
"""),
    # Yoshi: Fox in the egg (Egg Lay) when placed; a second Egg Lay the game ends by itself; a place during a jab's hitlag
    "yoshi": ("yoshi fox", "end", 900, f"""
place 200 0 21.4 {FD_Y} 1
place 200 1 30 {FD_Y} -1
260 0 B 0 0
262 0 - 0 0
place 300 0 -30 {FD_Y} 1
place 300 1 30 {FD_Y} -1
place 360 0 21.4 {FD_Y} 1
400 0 B 0 0
402 0 - 0 0
place 760 0 23 {FD_Y} 1
place 760 1 30 {FD_Y} -1
790 0 A 0 0
792 0 - 0 0
place 796 0 -30 {FD_Y} 1
place 796 1 30 {FD_Y} -1
"""),
    # Mario hanging on the right ledge when placed, then catching the same ledge again
    "ledge": ("mario fox", "end", 800, f"""
300 0 - 1 0
330 0 X -1 0
332 0 - 0 0
place 440 0 -30 {FD_Y} 1
place 500 0 36 {FD_Y} -1
600 0 - 1 0
630 0 X -1 0
632 0 - 0 0
"""),
    # Samus's grapple beam (a tether: articles 42 and 45) placed mid-reach; then a grab and a throw
    "samus": ("samus fox", "end", 560, f"""
place 200 0 -5 {FD_Y} 1
place 200 1 30 {FD_Y} -1
260 0 Z 0 0
262 0 - 0 0
place 268 0 -30 {FD_Y} 1
place 268 1 30 {FD_Y} -1
place 330 0 18 {FD_Y} 1
360 0 Z 0 0
362 0 - 0 0
420 0 - 1 0
425 0 - 0 0
"""),
    # Link holding a bomb (an item: it stays held) placed, then throws it; placed charging the bow (article 31), then an arrow
    "link": ("link fox", "end", 620, f"""
place 200 0 -30 {FD_Y} 1
place 200 1 30 {FD_Y} -1
260 0 B 0 -1
262 0 - 0 0
place 300 0 -30 {FD_Y} 1
340 0 A 0 0
342 0 - 0 0
420 0 B 0 0
place 440 0 -30 {FD_Y} 1
460 0 - 0 0
500 0 B 0 0
502 0 - 0 0
"""),
    # marks above the floor (another stage's floor height): the fighter falls and stands; on Battlefield, onto a platform
    "air": ("mario fox", "battlefield", 560, f"""
place 200 0 -30 12 1
place 200 1 30 {FD_Y} -1
300 0 X 0 0
302 0 - 0 0
place 340 0 -40 {FD_Y} 1
place 400 0 -40 30 1
place 470 0 -40 {FD_Y} 1
"""),
}
# (scenario, place tick): windows where our app's place is compared with the game's (the placed record, then the statuses up to
# the next place). Mario's grab after a place out of a grab and Yoshi's Egg Lay after a place out of the egg are compared since the
# wake lets a grab go (research/ultimate/divergences.toml ult.playtest.place-capture-stale, closed). Left out: Yoshi's jab
# after a place (the sim's jab misses where the game's hits, without a place in it) and the hitlag place (our app places at once,
# the probe when the hitlag ends, as Melee's and Brawl's), the marks in the air (our app stands the fighter on a floor near the mark)
ULT_COMPARE = {"mario": (200, 230, 290, 430),"yoshi": (200, 300, 360), "ledge": (440, 500), "samus": (200, 268, 330), "link": (200, 300, 440),
               "air": (340, 470)}


def ult_places(text):
    """{tick: {port: (x, y, facing)}} of a script's place lines."""
    out = {}
    for l in text.splitlines():
        f = l.split()
        if f and f[0] == "place":
            out.setdefault(int(f[1]), {})[int(f[2])] = (float(f[3]), float(f[4]), -1.0 if float(f[5]) < 0 else 1.0)
    return out


def main_ultimate_specials():
    import json
    for f, what in ((ULT_NSP, "the Ultimate image"), (EDEN, "Eden's probes build")):
        if not os.path.exists(f):
            print(f"skip: no {what} ({f})")
            return SKIP
    os.makedirs("/tmp/smashengine", exist_ok=True)
    tmp = tempfile.mkdtemp(prefix="emuplaceultspec_", dir="/tmp/smashengine")
    scripts = []
    for name, (fighters, stage, ticks, body) in ULT_SCENARIOS.items():
        path = os.path.join(tmp, f"place_{name}.txt")
        open(path, "w").write(f"# test_emu_place ultimate-specials: {name}\n#   probes/switch/run_probe.py --headless {os.path.basename(path)} "
                              f"out.jsonl --ticks {ticks}\nfighters {fighters}\nstage {stage}\nitems off\ndummy 1\n" + body)
        scripts.append(path)
    r = subprocess.run([sys.executable, os.path.join(ROOT, "probes/switch/run_probe.py"), "--headless", "--session", tmp, *scripts],
                       capture_output=True, text=True, timeout=1800)
    sim = os.environ.get("ULTIMATESIM", os.path.join(ROOT, "build-sim/ultimatesim"))
    if not os.path.exists(sim):
        print(f"     (no {sim}: our app's place is not compared)")
    for name, (fighters, stage, ticks, body) in ULT_SCENARIOS.items():
        script, out = os.path.join(tmp, f"place_{name}.txt"), os.path.join(tmp, f"place_{name}.jsonl")
        if not os.path.exists(out):
            check(False, f"{name}: the probe ran ({(r.stdout + r.stderr)[-300:]})")
            continue
        recs = [json.loads(l) for l in open(out)]
        fs = lambda t, p: next((x for x in recs[t]["fighters"] if x["port"] == p), None) if 0 <= t < len(recs) else None
        places = ult_places(body)
        check(all(x["state"] >= 0 and x.get("state_name") for rec in recs for x in rec["fighters"]), f"{name}: no garbage status")
        for T, ports in sorted(places.items()):
            for p, (x, y, f) in ports.items():
                # the placed record: the first after T at the mark with the facing (T + 1, or after a hitlag)
                t1 = next((t for t in range(T + 1, T + 30) if fs(t, p) and abs(fs(t, p)["pos"][0] - x) < 1e-3 and fs(t, p)["facing"] == f), None)
                if t1 is None:
                    check(False, f"{name} T{T} P{p + 1}: placed at ({x:g}, {y:g}) facing {f:+g}")
                    continue
                a = fs(t1, p)
                hit = any(fs(t, p)["hitlag"] > 0 for t in range(T, t1))
                check(t1 == T + 1 or hit, f"{name} T{T} P{p + 1}: placed in record {t1} (T + 1, or when its hitlag ended)")
                check(abs(a["pos"][1] - y) < 1e-3 and all(v == 0 for v in a["vel"]["sum"]),
                      f"{name} T{T} P{p + 1}: at the mark with no speed ({a['pos'][:2]}, {a['vel']['sum']})")
                stand = next((t for t in range(t1, t1 + 40) if fs(t, p)["state_name"] == "WAIT" and fs(t, p)["ground"]), None)
                check(stand is not None, f"{name} T{T} P{p + 1}: stands in Wait on the ground ({'record ' + str(stand) if stand else 'never'}; "
                      f"{'the mark is above the floor' if y > 1 else 'the floor'})")
                if hit:   # placed out of a hitlag: it stays where it was placed (no launch speed left over)
                    xs = [fs(t, p)["pos"][0] for t in range(t1, t1 + 10)]
                    check(max(xs) - min(xs) < 1e-3, f"{name} T{T} P{p + 1}: placed out of hitlag, it stays put ({min(xs):.3f} .. {max(xs):.3f})")

        def runs(p, a, b):
            out = []
            for t in range(a, min(b, len(recs))):
                s = fs(t, p)["state_name"]
                if not out or out[-1] != s:
                    out.append(s)
            return out

        def items(t):
            return {(i.get("kind"), i.get("owner")) for i in recs[t].get("items", [])}

        if name == "mario":
            check({"SPECIAL_HI", "FALL_SPECIAL", "LANDING_FALL_SPECIAL"} <= set(runs(0, 291, 430)), f"mario: Super Jump Punch after the grab's place lands ({runs(0, 291, 430)})")
            check({"CATCH_PULL", "THROW"} <= set(runs(0, 431, 600)) and "THROWN" in runs(1, 431, 600), f"mario: a grab and throw after it ({runs(0, 431, 600)})")
        elif name == "yoshi":
            r1 = runs(1, 361, 760)
            check("YOSHI_EGG" in r1 and "WAIT" in r1[r1.index("YOSHI_EGG"):] if "YOSHI_EGG" in r1 else False, f"yoshi: the second egg ends by itself ({r1})")
        elif name == "ledge":
            check(runs(0, 501, 800)[-2:] == ["CLIFF_CATCH", "CLIFF_WAIT"], f"ledge: the same ledge caught again ({runs(0, 501, 800)})")
        elif name == "samus":
            check(not any(k in (42, 45) for k, _ in items(269)), f"samus: the grapple beam is gone after the place ({sorted(items(269))})")
            check({"CATCH_PULL", "THROW"} <= set(runs(0, 331, 560)) and "THROWN" in runs(1, 331, 560), f"samus: a grab and throw after it ({runs(0, 331, 560)})")
        elif name == "link":
            check(any(k == 120 for k, _ in items(301)) and "ITEM_THROW" in runs(0, 301, 420), f"link: the bomb stays held and is thrown ({runs(0, 301, 420)})")
            check(not any(k == 31 for k, _ in items(441)), f"link: the bow is put away by the place ({sorted(items(441))})")
            check("DAMAGE" in runs(1, 501, 620), f"link: an arrow after it hits ({runs(1, 501, 620)})")
        # our app's place on the same lines (sim_place_fighter): the same fighter state
        if not os.path.exists(sim):
            continue
        so = os.path.join(tmp, f"place_{name}.sim.jsonl")
        rs = subprocess.run([sim, "--inputs", script, "--trace", out, "--out", so, "--ticks", str(ticks)], capture_output=True, text=True, timeout=600)
        if not os.path.exists(so):
            check(False, f"{name}: ultimatesim ran ({rs.stderr[-200:]})")
            continue
        srecs = [json.loads(l) for l in open(so)]
        sfs = lambda t, p: next((x for x in srecs[t]["fighters"] if x["port"] == p), None)
        ticks_sorted = sorted(places)
        for T in ULT_COMPARE[name]:
            nxt = next((u for u in ticks_sorted if u > T), len(recs) - 1)
            for p in (0, 1):
                g, s = fs(T + 1, p), sfs(T + 1, p)
                same = g["state"] == s["state"] and abs(g["pos"][0] - s["pos"][0]) < 0.01 and abs(g["pos"][1] - s["pos"][1]) < 0.01 and \
                    g["facing"] == s["facing"] and g["ground"] == s["ground"] and g["jumps_used"] == s["jumps_used"]
                check(same, f"{name} T{T} P{p + 1}: our app's place lands the same state (game {g['state']} {g['pos'][:2]} f{g['facing']} "
                      f"g{g['ground']} j{g['jumps_used']} | ours {s['state']} {s['pos'][:2]} f{s['facing']} g{s['ground']} j{s['jumps_used']})")
                gr, sr = [], []
                for t in range(T + 1, nxt + 1):
                    for lst, v in ((gr, fs(t, p)["state"]), (sr, sfs(t, p)["state"])):
                        if not lst or lst[-1] != v:
                            lst.append(v)
                check(gr == sr, f"{name} T{T}..{nxt} P{p + 1}: the same statuses after it (game {gr[:10]} | ours {sr[:10]})")
    if not FAILS and not os.environ.get("TEST_KEEP"):
        shutil.rmtree(tmp, ignore_errors=True)
    else:
        print(f"logs kept in {tmp}")
    print("tools_emu_place (ultimate-specials): " + ("FAIL" if FAILS else "all passed"))
    return 1 if FAILS else 0


# --- Smash 4 (Cemu; probes/cemu/sm4sh_probe.c place_frame, claims sm4sh.playtest.place-*) ---
S4_WUA = os.path.expandvars("$SM_GAMEDATA_DIR/smash_wiiu_dlc.wua")
CEMU = os.path.expanduser("~/emulator_codebases/cemu/bin/Cemu_release")
S4_LOG = re.compile(r"placelog tick (\d+): P(\d) status (-?\d+) pos (\S+) (\S+) facing (\S+) situation (\d+) vel (\S+) (\S+) hitlag (\d+)")
S4_WAS = re.compile(r"place: tick (\d+): P(\d) placed at \((\S+), (\S+)\) facing (\S+); was status (0x[0-9a-f]+|\d+) situation (\d+)")
S4_FD_Y = 0.01   # Final Destination's floor under a standing fighter (data/playtest/marks.toml [sm4sh])
# One traced match, tick-exact places (the script's `place` lines; record T shows the place of line T, or the first record after
# the fighter's hitlag): both fighters off the ledge they hang on; out of a grab (both); a jab's hitlag; a launch (Fox at 50%
# flying from a forward smash, its hitlag first); Super Jump Punch mid-rise; a held shield (L stays held: the game's GuardOn
# follows at the mark); a double jump's rise, then a jump and a double jump again.
S4_SCRIPT = f"""fighters mario fox
stage end
items off
300 0 - -0.6 0
300 1 - 0.6 0
400 0 - 0 0
400 1 - 0 0
410 0 - 0.4 0
410 1 - -0.4 0
411 0 - 0 0
411 1 - 0 0
440 0 X -1 0
440 1 X 1 0
442 0 - -1 0
442 1 - 1 0
460 0 - 1 0
460 1 - -1 0
520 0 - 0 0
520 1 - 0 0
place 560 0 -30 {S4_FD_Y} 1
place 560 1 30 {S4_FD_Y} -1
place 600 0 21.7 {S4_FD_Y} 1
620 0 Z 0 0
622 0 - 0 0
place 645 0 -30 {S4_FD_Y} 1
place 645 1 30 {S4_FD_Y} -1
place 650 0 22.7 {S4_FD_Y} 1
670 0 A 0 0
672 0 - 0 0
place 672 1 30 {S4_FD_Y} -1
percent 1 50 680
place 690 0 20 {S4_FD_Y} 1
720 0 A 1 0
722 0 - 0 0
place 736 0 -30 {S4_FD_Y} 1
place 736 1 30 {S4_FD_Y} -1
780 0 B 0 1
782 0 - 0 0
place 795 0 -30 {S4_FD_Y} 1
830 1 L 0 0
place 850 1 30 {S4_FD_Y} -1
870 1 - 0 0
900 0 X 0 0
902 0 - 0 0
910 0 X 0 0
912 0 - 0 0
place 920 0 -30 {S4_FD_Y} 1
950 0 X 0 0
952 0 - 0 0
962 0 X 0 0
964 0 - 0 0
"""
S4_HELD = {(850, 1)}   # places with a button held through them: the game's own status for it follows (GuardOn), at the mark
# Battlefield: from the platforms the fighters start on to the main floor (a floor of another height: the fighter is lifted off
# its platform and lands at the mark); a mark 30 up (another stage's floor height) above the left platform: the fighter falls
# onto the platform; from the main floor back onto a platform's height
S4_SCRIPT_BF = """fighters mario fox
stage battlefield
items off
dummy 1
place 240 0 -30 30 1
place 240 1 30 0.1213 -1
place 300 0 -40 0.1213 1
place 360 0 -40 24.24 1
"""
S4_LAND = {("bf", 240, 0): 24.24}   # marks above a floor: the y it stands at (Battlefield's left platform)


def main_sm4sh_specials():
    """Tick-exact places in traced Cemu matches (probes/cemu/run_probe.py, headless, its window parked, no audio device)."""
    for f, what in ((S4_WUA, "the Smash 4 image"), (CEMU, "Cemu's probes build")):
        if not os.path.exists(f):
            print(f"skip: no {what} ({f})")
            return SKIP
    os.makedirs("/tmp/smashengine", exist_ok=True)
    tmp = tempfile.mkdtemp(prefix="emuplaces4_", dir="/tmp/smashengine")
    for name, text in (("fd", S4_SCRIPT), ("bf", S4_SCRIPT_BF)):
        sm4sh_place_run(tmp, name, text)
    if not FAILS and not os.environ.get("TEST_KEEP"):
        shutil.rmtree(tmp, ignore_errors=True)
    else:
        print(f"logs kept in {tmp}")
    print("tools_emu_place (sm4sh-specials): " + ("FAIL" if FAILS else "all passed"))
    return 1 if FAILS else 0


def sm4sh_place_run(tmp, name, text):
    import json
    script, out = os.path.join(tmp, f"place_sm4sh_{name}.txt"), os.path.join(tmp, f"place_sm4sh_{name}.jsonl")
    open(script, "w").write(f"# test_emu_place sm4sh-specials {name}\n" + text)
    r = subprocess.run([sys.executable, os.path.join(ROOT, "probes/cemu/run_probe.py"), script, out, "--ticks", "1000" if name == "fd" else "420", "--hidden",
                        "--build-dir", os.path.join(tmp, "probe")], capture_output=True, text=True, timeout=900)
    if not os.path.exists(out) or os.path.getsize(out) == 0:
        check(False, f"the probe ran ({(r.stdout + r.stderr)[-400:]})")
        return
    recs = {}
    for l in open(out):
        d = json.loads(l)
        if "tick" in d:
            recs[d["tick"]] = {f["port"]: f for f in d["fighters"]}
    fs = lambda t, p: recs.get(t, {}).get(p)
    speed = lambda a: (sum(v[0] for v in a["vel"].values()), sum(v[1] for v in a["vel"].values()))
    places = ult_places(text)
    log = open(out + ".cemu.log", errors="replace").read() if os.path.exists(out + ".cemu.log") else ""
    placed = {}   # port: the ticks the probe placed it (a second place a few frames after, "placed again", is not counted)
    for m in re.finditer(r"place: tick (\d+): P(\d) placed at", log):
        placed.setdefault(int(m.group(2)) - 1, []).append(int(m.group(1)))
    for T, ports in sorted(places.items()):
        for p, (x, y, f) in ports.items():
            t1 = next((t for t in placed.get(p, []) if T <= t < T + 30), None)
            if t1 is None or not (abs(fs(t1, p)["pos"][0] - x) < 1e-3 and fs(t1, p)["facing"] == f) and \
                    not (abs(fs(t1 + 1, p)["pos"][0] - x) < 1e-3 and fs(t1 + 1, p)["facing"] == f):
                check(False, f"{name} T{T} P{p + 1}: placed at ({x:g}, {y:g}) facing {f:+g} (probe: {t1})")
                continue
            hit = any(fs(t, p)["hitlag"] > 0 for t in range(T - 1, t1))
            check(t1 == T or (hit and fs(t1 - 1, p)["hitlag"] == 0), f"{name} T{T} P{p + 1}: placed in record {t1} (T, or the first after its hitlag)")
            was = fs(T - 1, p)
            if name == "fd" and (T, p) in S4_HELD:
                a = fs(t1 + 2, p)
                check(a["ground"] and abs(a["pos"][0] - x) < 1e-3, f"{name} T{T} P{p + 1}: held input: on the ground at the mark, status {a['state']:#x}")
                continue
            ly, within = S4_LAND.get((name, T, p), y), 40 if (name, T, p) in S4_LAND else 3
            stand = next((t for t in range(t1, t1 + within) if fs(t, p)["state"] == 0 and fs(t, p)["ground"] and abs(fs(t, p)["pos"][0] - x) < 1e-3
                          and abs(fs(t, p)["pos"][1] - ly) < 1e-3 and speed(fs(t, p)) == (0, 0)), None)
            check(stand is not None, f"{name} T{T} P{p + 1}: stands in Wait on the ground at the mark (y {ly:g}) with no speed within {within - 1} "
                  f"records (was status {was['state']:#x}; then {[hex(fs(t, p)['state']) for t in range(t1, t1 + 3)]})")
            nxt = min([u for u, ps in places.items() if u > T and p in ps] + [stand + 10 if stand is not None else 0])
            if stand is not None and nxt > stand:
                # (a fighter placed next to the other is pushed apart by the game's jostle, a few tenths)
                xs = [fs(t, p)["pos"][0] for t in range(stand, nxt) if fs(t, p)]
                sts = {fs(t, p)["state"] for t in range(stand, nxt) if fs(t, p)}
                check(max(xs) - min(xs) < 0.5 and sts == {0}, f"{name} T{T} P{p + 1}: and stays standing there ({min(xs):.3f} .. {max(xs):.3f}, {sts})")
    if name == "fd":
        # what each place was out of (so a change in the script's timing shows): the ledge, the grab, the hitlags, the air
        want = {(560, 0): 0x74, (560, 1): 0x74, (645, 0): 0x3A, (645, 1): 0x40, (795, 0): None, (920, 0): 0xC}
        for (T, p), st in want.items():
            got = fs(T - 1, p)["state"]
            check(got == st if st is not None else not fs(T - 1, p)["ground"], f"{name} T{T} P{p + 1}: placed out of status {got:#x} "
                  f"({'CliffWait' if st == 0x74 else 'CatchWait' if st == 0x3A else 'CaptureWait' if st == 0x40 else 'JumpAerial' if st == 0xC else 'the air'})")
        check(any(fs(t, 1)["hitlag"] for t in range(672, 678)), "T672 P2: placed in a jab's hitlag")
        check(fs(735, 1)["state"] in (0x46, 0x47) or any(fs(t, 1)["state"] in (0x46, 0x47) for t in range(730, 760)), "T736 P2: launched (DamageFly) when placed")
        jumps = [fs(t, 0)["state"] for t in range(950, 1000) if fs(t, 0)]
        check(0xB in jumps and 0xC in jumps, f"after the place out of a double jump: a jump and a double jump again ({sorted(set(hex(j) for j in jumps))})")
    check("left alone" not in log, f"{name}: no fighter left alone")


def main_sm4sh(router):
    """The router's place in a play session: emu_match.py sm4sh --padrouter --headless (Cemu's window parked at opacity 0, never
    focused, muted; under tools/cemulock.py)."""
    for f, what in ((S4_WUA, "the Smash 4 image"), (CEMU, "Cemu's probes build"), (router, "padrouter")):
        if not os.path.exists(f):
            print(f"skip: no {what} ({f})")
            return SKIP
    import cemulock
    import emu_match
    marks = [tuple(float(v) for v in m.split(",")) for m in emu_match.resolve_marks("sm4sh", "end").split(";")]
    base = int(os.environ.get("TEST_ROUTER_PORT", "28000"))
    dsu, client, control = base, base + 1, base + 2
    os.makedirs("/tmp/smashengine", exist_ok=True)
    tmp = tempfile.mkdtemp(prefix="emuplaces4p_", dir="/tmp/smashengine")
    env = dict(os.environ, EMU_MATCH_TMP=tmp, PADROUTER_CONTROL_PORT=str(control), SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0",
               EMU_MATCH_CACHE=os.environ.get("EMU_MATCH_CACHE", os.path.join(CACHE_ROOT, "test", "emu_place_sm4sh")))
    pad = os.path.join(tmp, "p1.pad")
    open(pad, "w").write(ULT_PAD)
    rlog = os.path.join(tmp, "router.jsonl")
    log_path = os.path.join(tmp, "sm4sh.log")
    out_path = os.path.join(tmp, "emu_match.out")
    procs = []

    def lines():
        try:
            with open(log_path, errors="replace") as f:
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

    def router_cmd(*a):
        r = subprocess.run([router, *a], env=env, capture_output=True, text=True, timeout=10)
        return (r.stdout + r.stderr).strip()

    def after(ls, n):
        idx = [i for i, l in enumerate(ls) if "place command" in l]
        return ls[idx[n]:] if len(idx) > n else []

    def rows_after(ls, n):
        return [tuple(m.groups()) for l in after(ls, n) for m in [S4_LOG.search(l)] if m]

    def was_after(ls, n):
        return {int(m.group(2)): (int(m.group(6), 0), int(m.group(7))) for l in after(ls, n)[:200] for m in [S4_WAS.search(l)] if m}

    def evaluate(rows):
        res = []
        for port in (1, 2):
            mine = [r for r in rows if int(r[1]) == port]
            x, y, f = marks[port - 1]
            if not mine:
                res.append((False, f"P{port} logged after the place"))
                continue
            t0 = int(mine[0][0])
            # P1's pad is quiet most of the time; P2 is the play route's CPU, which may act the tick it stands: on the ground there
            st = next((r for r in mine if (int(r[2]) == 0 or port == 2) and int(r[6]) == 0 and abs(float(r[3]) - x) < 0.05), None)
            states = []
            for r in mine:
                if not states or states[-1] != int(r[2]):
                    states.append(int(r[2]))
            print(f"     P{port}: first row tick {t0}; statuses {[hex(s) for s in states]}", flush=True)
            what = "stands in Wait on the ground at its mark" if port == 1 else "is on the ground at its mark"
            if st is None:
                res.append((False, f"P{port} {what} within 40 ticks"))
                continue
            dt = int(st[0]) - t0
            res.append((dt <= 3, f"P{port} {what} {dt} ticks after the place (within 3; status {st[2]})"))
            res.append((abs(float(st[3]) - x) < 0.05 and abs(float(st[4]) - y) < 0.05, f"P{port} at its mark ({x:g}, {y:g}): ({st[3]}, {st[4]})"))
            res.append((float(st[5]) == f, f"P{port} faces {f:+g} (the centre): {st[5]}"))
            if port == 1:
                res.append((abs(float(st[7])) < 1e-4 and abs(float(st[8])) < 1e-4, f"P{port} has no speed ({st[7]}, {st[8]})"))
        return all(r[0] for r in res), res

    with cemulock.held("test_emu_place sm4sh"):
        try:
            procs.append(subprocess.Popen([router, "--fake", pad, "--mode", "emu", "--quiet", "--log", rlog, "--dsu-port", str(dsu),
                                           "--client-port", str(client), "--control-port", str(control)],
                                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True))
            time.sleep(0.5)
            if procs[0].poll() is not None:
                check(False, f"padrouter runs on ports {dsu}-{control}")
                return 1
            out = open(out_path, "w")
            procs.append(subprocess.Popen([sys.executable, os.path.join(ROOT, "tools/emu_match.py"), "sm4sh", "--p1", "mario", "--p2", "fox",
                                           "--placelog", "--padrouter", "--dsu-port", str(dsu), "--router-port", str(client), "--headless",
                                           "--mute"], stdout=out, stderr=subprocess.STDOUT, env=env, start_new_session=True))
            ls = wait_for(lambda ls: any("direct: starting the match" in l for l in ls), 240, "Cemu starts the match")
            if ls is None:
                return 1
            time.sleep(20)   # (the match's load and the entrances)
            got = 0
            for nth in (1, 2):
                for attempt in range(10):   # until a fighter was in the middle of something at the place and all went well
                    n = sum("place command" in l for l in lines())
                    router_cmd("place")
                    ls = wait_for(lambda ls: sum("place command" in l for l in ls) > n and len(rows_after(ls, n)) >= 80, 60,
                                  f"place {nth}: the probe places and logs 40 ticks")
                    if ls is None:
                        return 1
                    got += 1
                    was, rows = was_after(ls, n), rows_after(ls, n)
                    mid = [p for p, w in was.items() if w[0] != 0 or w[1] != 0]
                    ok, res = evaluate(rows)
                    if (mid and ok) or attempt == 9:
                        break
                    print(f"     (attempt {attempt + 1}: {'standing at the place' if not mid else 'not all ok'}; again)", flush=True)
                    time.sleep(1.0)
                label = f"place {nth}" + (" (mid-action)" if mid else "")
                check(bool(mid), f"{label}: a fighter was not standing at the place (P{mid}; attempt {attempt + 1})")
                for ok1, text in res:
                    check(ok1, f"{label}: {text}")
                time.sleep(2)
            st = router_cmd("status")
            check(f"places={got}" in st, f"router status counts the places ({st.split(' source')[0]})")
            evs = re.findall(r'"ev":"place"', open(rlog).read()) if os.path.exists(rlog) else []
            check(len(evs) == got, f"router log: {got} place events ({len(evs)})")
            text = open(out_path, errors="replace").read()
            bridged = len(re.findall(r"place: router command", text))
            check(bridged == got, f"emu_match's subscription handed the probe {got} places ({bridged})")
            check("sm4sh: place: tick" in text, "emu_match.out relays the probe's place lines")
        finally:
            for p in reversed(procs):   # (only the processes this test started; emu_match quits its Cemu)
                if p.poll() is None:
                    p.send_signal(2) if p is procs[-1] and len(procs) > 1 else p.terminate()
                    try:
                        p.wait(30)
                    except subprocess.TimeoutExpired:
                        os.killpg(p.pid, 9)
                        p.wait()
    if not FAILS and not os.environ.get("TEST_KEEP"):
        shutil.rmtree(tmp, ignore_errors=True)
    else:
        print(f"logs kept in {tmp}")
    print("tools_emu_place (sm4sh): " + ("FAIL" if FAILS else "all passed"))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
