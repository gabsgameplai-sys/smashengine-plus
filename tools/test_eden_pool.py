#!/usr/bin/env python3
"""test_eden_pool.py: Ultimate's warm pool through the playtest launcher, headless (ctest tools_eden_pool, label emulator;
docs/PLAYTEST.md "Warm pool").

Never more than one Eden at a time: the queue is Melee then Ultimate (`playtest --select melee:fox --queue melee,ultimate
--pool --pool-depth 1`), so the session that runs while the pool warms is Dolphin's (no window, no sound) and the pool's one
Eden boots in a pool slot on Qt's offscreen platform (no window can exist; null renderer, nothing audible). Our app is left
out (--no-engine); the router runs on a scripted pad (--fake idle) on its own ports.
  1. the lifecycle: the Ultimate item is started warm while the Melee session runs (pool: starting, booting, ready); Next
     fighter (--next-after) ends the Melee session and starts the Ultimate one from the pool: its smdev was told to go, its
     session ran (session.json `warm`, the emulator's `park: go (from the match start)`), the router's place reached the pooled
     Eden (emu_match's subscription starts at the go); after the session's End no Eden, emu_match or smdev of the run is left and
     the pool slot is free;
  2. a quit while the item is warm: the launcher stops the warm smdev (its Eden by pid, the slot freed) before it exits;
  3. a crash: the launcher killed (SIGKILL) while the item is warm: the warm smdev, its emu_match and its Eden end by themselves
     (each sees its parent gone) and the slot is freed.
Skips (77) without the Ultimate or Melee image, Eden, Dolphin's no-GUI build or the launcher. About five minutes.

  4. a warm item stopped before its Eden booted is started again; a boot whose Eden dies (EMU_MATCH_TEST_BOOT=die) is
     relaunched once in its slot and gets warm, the launcher showing "(retried)";
  5. Next fighter while the next Eden still boots and that boot stalls (EMU_MATCH_TEST_BOOT=stall, EMU_MATCH_BOOT_TIMEOUT=12):
     the session starts at once and shows the boot, the frozen Eden is killed by its pid and relaunched, the match starts;
  6. (--windowed only: needs the display and the pool's Eden) a parked windowed boot timed, its window never visible.

    tools/test_eden_pool.py [PLAYTEST] [--windowed]   (default build-fe/playtest; router ports $TEST_ROUTER_PORT.., default
                                                       27970; the pool slots of EDEN_POOL_SLOT_BASE / EDEN_POOL_SLOTS)
"""
import json
import os
import re
import signal
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import emu_bg  # noqa: E402

NSP = os.path.expandvars("$SM_GAMEDATA_DIR/ultimate_13.0.2.nsp")
ISO = os.path.expandvars("$SM_GAMEDATA_DIR/melee_usa.iso")
EDEN = os.path.expanduser("~/emulator_codebases/eden/build/bin/eden.app/Contents/MacOS/eden")
NOGUI = os.path.expanduser("~/emulator_codebases/dolphin/build/Binaries/dolphin-emu-nogui")
SKIP = 77
FAILS = []


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


def alive(pid):
    try:
        os.kill(pid, 0)
        return True
    except OSError:
        return False


def pool_locks():
    """The pool slots' locks that exist now."""
    return [n for n in emu_bg.eden_pool_slots() if os.path.isdir(emu_bg.eden_slot_lock(n))]


class Launcher:
    """build-fe/playtest headless, its stderr read line by line in the background."""

    def __init__(self, exe, port, playtest_dir, extra, env_extra=None):
        cmd = [exe, "--headless", "--select", "melee:fox", "--queue", "melee,ultimate", "--pool", "--pool-depth", "1", "--start",
               "--fake", "idle", "--session-headless", "--no-engine", "--dsu-port", str(port), "--no-arrange"] + extra
        env = dict(os.environ, SMDEV_PLAYTEST_DIR=playtest_dir, SDL_AUDIO_DRIVER="dummy", **(env_extra or {}))
        self.proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True, env=env)
        self.lines = []
        import threading
        threading.Thread(target=self._read, daemon=True).start()
        print("launcher: " + " ".join(cmd), flush=True)

    def _read(self):
        for line in self.proc.stderr:
            self.lines.append((time.time(), line.rstrip("\n")))

    def wait_for(self, pattern, timeout):
        rx = re.compile(pattern)
        t0 = time.time()
        while time.time() - t0 < timeout:
            for t, line in list(self.lines):
                m = rx.search(line)
                if m:
                    return t, m
            if self.proc.poll() is not None and time.time() - t0 > 1:
                break
            time.sleep(0.2)
        return None, None

    def text(self):
        return "\n".join(l for _, l in self.lines)


def warm_pids(launcher):
    """(smdev pid, emu_match pid, Eden pid) of the Ultimate item's warm run, from the launcher's lines and smdev's log."""
    _, m = launcher.wait_for(r"pool: 2 ultimate fox: starting \(pid (\d+)\)", 5)
    smdev = int(m.group(1)) if m else None
    emu = eden = None
    for f in sorted(os.listdir("/tmp/smashengine/launcher"), key=lambda n: os.path.getmtime(os.path.join("/tmp/smashengine/launcher", n))):
        if f.endswith("-ultimate-fox-warm.log"):
            text = open(os.path.join("/tmp/smashengine/launcher", f)).read()
            mm = re.search(r"emu_match pid (\d+)", text)
            if mm:
                emu = int(mm.group(1))
            mm = re.search(r"warm: slot \d+ \(Eden pid (\d+)", text)
            if mm:
                eden = int(mm.group(1))
    return smdev, emu, eden


def gone(pids, timeout):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if not any(p and alive(p) for p in pids):
            return True
        time.sleep(0.2)
    return False


def quit_launcher(la):
    la.proc.send_signal(signal.SIGTERM)   # (SDL: a quit event; the launcher ends the session and stops the pool first)
    try:
        la.proc.wait(timeout=60)
    except subprocess.TimeoutExpired:
        la.proc.kill()
    return la.proc.returncode


def session_dirs(tmp):
    return sorted(dp for dp, _, fs in os.walk(os.path.join(tmp, "ultimate")) if "session.json" in fs)


def windowed_check():
    """--windowed: one parked pool boot from the slot's agent copy with the window park, timed, its window watched (read-only,
    every 0.1 s: never visible, though on screen at opacity 0) and the Eden killed by its pid if it ever were. The go is given
    without the show (EMU_MATCH_TEST_NO_SHOW: nothing appears on the display) and the match must run on. Needs a display and
    the pool's Eden (probes/switch/build_pool_eden.py); a slot's first boot builds its Metal cache (about a minute more)."""
    sys.path.insert(0, os.path.join(ROOT, "probes/switch"))
    import run_probe   # noqa: E402
    winwatch = run_probe.ensure_winwatch()
    bundle, why = emu_bg.eden_pool_bundle()
    if not bundle or not winwatch:
        print(f"skip: windowed: {why or 'no winwatch'}")
        return
    slot = emu_bg.eden_pool_slots()[0]
    warm = emu_bg.eden_pool_metal_warm(slot, os.path.join(emu_bg.CACHE, f"EdenPool-slot{slot}.app"))
    with tempfile.TemporaryDirectory(prefix="eden_pool_win_") as tmp:
        sf, out = os.path.join(tmp, "slot.json"), os.path.join(tmp, "emu_match.out")
        env = dict(os.environ, EMU_MATCH_TEST_NO_SHOW="1")
        cmd = [sys.executable, os.path.join(ROOT, "tools/emu_match.py"), "ultimate", "--p1", "mario", "--p2", "fox", "--stage",
               "end", "--mute", "--park", "--pool-slots", str(slot), "--slot-file", sf]
        t0 = time.time()
        with open(out, "w") as f:
            p = subprocess.Popen(cmd, stdout=f, stderr=subprocess.STDOUT, env=env, start_new_session=True)
        eden, seen, visible, ready, running = None, 0, None, None, False
        try:
            while p.poll() is None and time.time() - t0 < 300:
                if eden is None and os.path.exists(sf):
                    try:
                        eden = json.load(open(sf))["eden_pid"]
                    except (ValueError, KeyError):
                        pass
                if eden:
                    r = subprocess.run([winwatch, "--visible", str(eden)], capture_output=True, text=True)
                    m = re.search(r"onscreen=(\d+)", r.stdout)
                    seen = max(seen, int(m.group(1)) if m else 0)
                    if r.returncode:
                        visible = r.stdout.strip()
                        os.kill(eden, signal.SIGKILL)
                        break
                if ready is None and "park: ready" in open(out).read():
                    ready = time.time() - t0
                    p.send_signal(signal.SIGUSR1)
                    time.sleep(3)
                    running = p.poll() is None and alive(eden)
                    break
                time.sleep(0.1)
        finally:
            if p.poll() is None:
                p.send_signal(signal.SIGINT)
                try:
                    p.wait(30)
                except subprocess.TimeoutExpired:
                    p.kill()
        text = open(out).read()
        check(visible is None, f"windowed: the parked window was never visible ({visible or f'{seen} on screen at opacity 0'})")
        limit = 30 if warm else 200
        check(ready is not None and ready < limit, f"windowed: parked and ready {'-' if ready is None else f'{ready:.1f}'} s "
              f"after the start ({'warm' if warm else 'the slot first boot'}; limit {limit} s)")
        check("park: go (from the match start)" in text and running, "windowed: the go; the match runs on (no show)")
        boot = re.search(r"park: boot: (.*)", text)
        print("     " + (boot.group(1) if boot else text[-800:]), flush=True)
        check(gone([eden], 10), "windowed: its Eden is gone")


def main():
    args = [x for x in sys.argv[1:] if not x.startswith("--")]
    exe = args[0] if args else os.path.join(ROOT, "build-fe", "playtest")
    for need, what in ((NSP, "the Ultimate image"), (ISO, "the Melee image"), (EDEN, "Eden"), (NOGUI, "Dolphin's no-GUI build"),
                       (exe, "the launcher")):
        if not os.path.exists(need):
            print(f"skip: no {what} ({need})")
            return SKIP
    if pool_locks():
        print(f"skip: pool slot(s) {pool_locks()} taken (a playtest's warm pool is running)")
        return SKIP
    port = int(os.environ.get("TEST_ROUTER_PORT", "27970"))
    with tempfile.TemporaryDirectory(prefix="eden_pool_") as tmp:
        # 1. the lifecycle: warm while Melee runs, Next fighter, the pooled session, its end
        print("== 1. warm, Next fighter, the pooled session", flush=True)
        la = Launcher(exe, port, tmp, ["--next-after", "8", "--end-after", "10", "--exit-when-done"])
        t_ready, m = la.wait_for(r"pool: 2 ultimate fox: ready after ([\d.]+) s", 240)
        check(t_ready is not None, f"the Ultimate item is warm while the Melee session runs ({m.group(1) if m else '-'} s to ready)")
        smdev, emu, eden = warm_pids(la)
        check(bool(smdev and emu and eden), f"its smdev, emu_match and Eden are known (pids {smdev}, {emu}, {eden})")
        t_next, _ = la.wait_for(r"next fighter \(--next-after; the next is ready\)", 60)
        t_start, m = la.wait_for(r"session 2/2 started \(pid \d+\) from the pool \(ready\)", 60)
        check(t_start is not None, "Next fighter started the Ultimate session from the pool (ready)")
        t_run, m = la.wait_for(r"session 2 running ([\d.]+) s after its go", 60)
        check(t_run is not None and float(m.group(1)) < 3.0, f"its session ran {m.group(1) if m else '-'} s after the go")
        if t_next and t_start:
            print(f"     Next fighter to the pooled start: {t_start - t_next:.1f} s (the Melee session's end included)")
        # the router's place during the pooled session reaches its Eden (the subscription starts at the go)
        if t_run:
            env = dict(os.environ, PADROUTER_CONTROL_PORT=str(port + 2))
            router = os.path.join(os.path.dirname(exe), "padrouter")
            if os.path.exists(router):
                time.sleep(1.0)
                subprocess.run([router, "place"], env=env, capture_output=True, timeout=10)
        la.proc.wait(timeout=180)
        check(la.proc.returncode == 0, f"the launcher exited when the queue was done (exit {la.proc.returncode})")
        sessions = []
        for dp, _, fs in os.walk(os.path.join(tmp, "ultimate")):
            if "session.json" in fs:
                sessions.append(dp)
        check(len(sessions) == 1, f"one Ultimate session folder ({len(sessions)})")
        if sessions:
            info = json.load(open(os.path.join(sessions[0], "session.json")))
            check(bool(info.get("warm")) and info["stage"] == "end",
                  f"session.json: from the pool (warm {info.get('warm')}), on Final Destination ({info.get('stage')})")
            emo = open(os.path.join(sessions[0], "emu_match.out")).read()
            check("park: go (from the match start)" in emo, "the emulator went from the match's start (emu_match.out)")
            check("place: router command (count 1)" in emo, "the router's place reached the pooled Eden's subscription")
            check(any(e[1] == "cli" for e in info.get("places", [])), "the router logged the place")
        check(gone([smdev, emu, eden], 10), "no smdev, emu_match or Eden of the run is left")
        check(not pool_locks(), "the pool slots are free")
        print(la.text()[-3000:] if FAILS else "", flush=True)

        # 2. quit while warm
        print("== 2. quit while the item is warm", flush=True)
        lb = Launcher(exe, port, tmp, ["--seconds", "300"])
        t, _ = lb.wait_for(r"pool: 2 ultimate fox: ready", 240)
        check(t is not None, "the Ultimate item is warm")
        smdev, emu, eden = warm_pids(lb)
        lb.proc.send_signal(signal.SIGTERM)   # (SDL: a quit event; the launcher ends the session and stops the pool first)
        try:
            lb.proc.wait(timeout=60)
        except subprocess.TimeoutExpired:
            lb.proc.kill()
        check(lb.proc.returncode == 0, f"the launcher quit (exit {lb.proc.returncode})")
        check("pool: 2 ultimate fox: stopping" in lb.text(), "it stopped the warm item")
        check(gone([smdev, emu, eden], 10), f"its smdev, emu_match and Eden are gone (pids {smdev}, {emu}, {eden})")
        check(not pool_locks(), "the pool slots are free")

        # 3. a crash while warm
        print("== 3. the launcher killed while the item is warm", flush=True)
        lc = Launcher(exe, port, tmp, ["--seconds", "300"])
        t, _ = lc.wait_for(r"pool: 2 ultimate fox: ready", 240)
        check(t is not None, "the Ultimate item is warm")
        smdev, emu, eden = warm_pids(lc)
        _, m = lc.wait_for(r"session 1/2 started \(pid (\d+)\)", 5)
        melee = int(m.group(1)) if m else None
        lc.proc.kill()
        lc.proc.wait()
        t0 = time.time()
        ok = gone([smdev, emu, eden], 20)
        check(ok, f"the warm smdev, emu_match and Eden ended by themselves ({time.time() - t0:.1f} s)")
        check(not pool_locks(), "the pool slots are free")
        if melee and alive(melee):   # (the Melee session's smdev is an ordinary orphan: it would run to --seconds)
            os.kill(melee, signal.SIGINT)
            gone([melee], 20)

        # 4. a warm item stopped before its Eden booted is started again (the queue is not left stuck), and a boot whose Eden
        # dies is relaunched once in its slot and reaches the match start
        print("== 4. stopped before its boot, then a crashed boot relaunched", flush=True)
        ld = Launcher(exe, port, tmp, ["--seconds", "300", "--test-stop-warm", "0.3"], {"EMU_MATCH_TEST_BOOT": "die"})
        t, _ = ld.wait_for(r"pool: 2 ultimate fox: ready after", 240)
        check(t is not None, "the item stopped before its boot was started again and is warm")
        text = ld.text()
        check("stopping (--test-stop-warm" in text and len(re.findall(r"pool: 2 ultimate fox: starting \(pid", text)) == 2,
              "it was stopped while starting, then started once more (one instance at a time)")
        check("(retried)" in text, "the launcher showed the relaunched boot's progress (retried)")
        smdev, emu, eden = warm_pids(ld)
        check(quit_launcher(ld) == 0, "the launcher quit")
        check(gone([smdev, emu, eden], 10) and not pool_locks(), "nothing left, the slot free")
        print(ld.text()[-3000:] if FAILS else "", flush=True)

        # 5. Next fighter before the next one is ready, its boot stalled: the session starts at once, says where the boot is,
        # the frozen Eden is killed by its pid and relaunched, and the match starts from its first frame
        print("== 5. Next fighter onto a stalled boot", flush=True)
        n_before = len(session_dirs(tmp))
        le = Launcher(exe, port, tmp, ["--next-after", "2", "--next-early", "--end-after", "45", "--exit-when-done"],
                      {"EMU_MATCH_TEST_BOOT": "stall", "EMU_MATCH_BOOT_TIMEOUT": "12"})
        t, _ = le.wait_for(r"session 2/2 started \(pid \d+\) (from the pool \(still booting\)|through the pool)", 60)
        check(t is not None, "Next fighter started the Ultimate session while its Eden was still booting")
        t2, _ = le.wait_for(r"session 2: emulator booting \d+ s \(retried\)", 60)
        check(t2 is not None, "the session showed its emulator's boot, relaunched after the stall")
        try:
            le.proc.wait(timeout=180)
        except subprocess.TimeoutExpired:
            le.proc.kill()
        new = session_dirs(tmp)[n_before:]
        check(len(new) == 1, f"one more Ultimate session folder ({len(new)})")
        if new:
            emo = open(os.path.join(new[0], "emu_match.out")).read()
            check("park: go (while still booting)" in emo and "park: retry: no match start 12 s" in emo,
                  "emu_match.out: the go came while it booted; the stalled boot was retried")
            check("park: the match started" in emo, "the relaunched Eden reached the match and went on from its start")
        check(not pool_locks(), "the pool slot is free")
        print(le.text()[-3000:] if FAILS else "", flush=True)

    if "--windowed" in sys.argv:
        print("== 6. windowed: a parked boot on the display, never visible", flush=True)
        windowed_check()
    print("tools_eden_pool: " + ("PASS" if not FAILS else f"FAIL ({len(FAILS)})"))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
