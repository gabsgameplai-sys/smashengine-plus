#!/usr/bin/env python3
"""test_cemu_pool.py: Smash 4's warm pool through the playtest launcher, headless (ctest tools_cemu_pool, label emulator;
docs/PLAYTEST.md "Warm pool").

The queue is two Smash 4 fighters (`playtest --select sm4sh:mario --pool --pool-depth 1 --fighters 2`): the first session
starts through the pool (cold, in pool slot 0) and the second fighter's Cemu boots in slot 1 meanwhile and waits at its
match's start. Every pooled Cemu runs from its slot's agent copy with its window at opacity 0 and never activated (it is
never shown: a headless session), with no audio device at all (CEMU_AUDIO_WAV to a scratch file). Our app is left out
(--no-engine); the router runs on a scripted pad (--fake demo) on its own ports, never the GameCube adapter.
  1. the lifecycle: the second item is started warm while the first session runs (pool: starting, booting, ready); its parked
     Cemu is never visible (winwatch, read-only) and costs little CPU; Next fighter (--next-after) ends the first session and
     starts the second from the pool: its smdev was told to go, its session ran (session.json `warm`, emu_match.out
     `park: go (from the match start)`), the router's pads reach the game after the go (the probe's padlog), the router's
     live mute reaches the pooled Cemu (mute.state), and after the go it is what a cold Cemu is while another app has the
     focus (EMU_MATCH_TEST_ORDINARY: the show's changes without opacity, activation or focus; window.state's "state" line:
     a regular app, not hidden, its window on screen at the normal level, not hidden on deactivation); after the session's End no Cemu, emu_match or smdev of the run is left
     and the pool slots are free;
  2. a quit while the item is warm: the launcher stops the warm smdev (its Cemu by pid, the slot freed) before it exits;
  3. a crash: the launcher killed (SIGKILL) while the item is warm: the warm smdev, its emu_match and its Cemu end by
     themselves (each sees its parent gone) and the slot is freed;
  4. a boot whose Cemu dies (EMU_MATCH_TEST_BOOT=die) is relaunched once in its slot and gets warm, the launcher showing
     "(retried)".
  5. (--trace only, about a minute more) a traced match held 20 s at its first fighter frame (run_probe.py --probe-arg
     parksecs=20) equals a cold one byte for byte (claim sm4sh.probe.park-match-start).
Skips (77) without the Smash 4 image, Cemu with the pool's probes-branch changes (tools/emu_bg.py cemu_has_pool) or the
launcher, or while a Cemu pool slot is taken (a playtest's pool is running). About four minutes.

    tools/test_cemu_pool.py [PLAYTEST] [--trace]   (default build-fe/playtest; router ports $TEST_ROUTER_PORT.., default
                                                    27990; the pool slots of CEMU_POOL_SLOT_BASE (default 20 here) /
                                                    CEMU_POOL_SLOTS in CEMU_POOL_DIR, default <cache>/cemupool-test)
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
# Pool slots of the test's own (20, 21, 22) in a pool folder of its own, so a run never takes or counts the slots of a
# playtest's pool or of another run on this machine (the slot locks are machine-wide, /tmp/smashengine/cemu.pool<n>.lock.d);
# the launcher, smdev and emu_match below inherit these
os.environ.setdefault("CEMU_POOL_SLOT_BASE", "20")
os.environ.setdefault("CEMU_POOL_DIR", os.path.join(os.environ.get("EMU_MATCH_CACHE", os.path.expandvars("$SM_CACHE_DIR/emu")),
                                                    "cemupool-test"))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import emu_bg  # noqa: E402

WUA = os.path.expandvars("$SM_GAMEDATA_DIR/smash_wiiu_dlc.wua")
CEMU = os.path.expanduser("~/emulator_codebases/cemu/bin/Cemu_release")
LAUNCHER_LOGS = "/tmp/smashengine/launcher"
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
    """The Cemu pool slots' locks that exist now."""
    return [n for n in emu_bg.cemu_pool_slots() if os.path.isdir(emu_bg.cemu_slot_lock(n))]


class Launcher:
    """build-fe/playtest headless, its stderr read line by line in the background."""

    def __init__(self, exe, port, playtest_dir, extra, env_extra=None):
        cmd = [exe, "--headless", "--select", "sm4sh:mario", "--pool", "--pool-depth", "1", "--fighters", "2", "--start",
               "--fake", "demo", "--session-headless", "--no-engine", "--dsu-port", str(port), "--no-arrange"] + extra
        env = dict(os.environ, SMDEV_PLAYTEST_DIR=playtest_dir, SDL_AUDIO_DRIVER="dummy", EMU_MATCH_CEMU_ARGS="padlog=1",
                   **(env_extra or {}))
        self.t0 = time.time()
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


def warm_pids(launcher, fighter):
    """(smdev pid, emu_match pid, Cemu pid) of the second item's warm run, from the launcher's lines and smdev's log."""
    _, m = launcher.wait_for(rf"pool: 2 sm4sh {fighter}: starting \(pid (\d+)\)", 5)
    smdev = int(m.group(1)) if m else None
    emu = cemu = None
    for f in sorted(os.listdir(LAUNCHER_LOGS), key=lambda n: os.path.getmtime(os.path.join(LAUNCHER_LOGS, n))):
        if f.endswith(f"-sm4sh-{fighter}-warm.log") and os.path.getmtime(os.path.join(LAUNCHER_LOGS, f)) >= launcher.t0 - 1:
            text = open(os.path.join(LAUNCHER_LOGS, f)).read()
            mm = re.search(r"emu_match pid (\d+)", text)
            if mm:
                emu = int(mm.group(1))
            mm = re.search(r"warm: slot \d+ \(Cemu pid (\d+)", text)
            if mm:
                cemu = int(mm.group(1))
    return smdev, emu, cemu


def locks_free(timeout=20):
    t0 = time.time()
    while pool_locks() and time.time() - t0 < timeout:
        time.sleep(0.5)
    return not pool_locks()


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
    return sorted(dp for dp, _, fs in os.walk(os.path.join(tmp, "sm4sh")) if "session.json" in fs)


def cpu_seconds(pid):
    r = subprocess.run(["ps", "-o", "time=", "-p", str(pid)], capture_output=True, text=True)
    try:
        return emu_bg._secs(r.stdout.strip())
    except ValueError:
        return None


def rss_mb(pid):
    r = subprocess.run(["ps", "-o", "rss=", "-p", str(pid)], capture_output=True, text=True)
    return int(r.stdout.strip() or 0) / 1024


def trace_check():
    """--trace: a match held 20 s at its first fighter frame traces the same as a cold one (run_probe.py, one Cemu at a time
    under tools/cemulock.py)."""
    script = os.path.join(ROOT, "tests/sm4sh/movement_mario.txt")
    with tempfile.TemporaryDirectory(prefix="cemu_pool_trace_") as tmp:
        outs = {}
        for name, extra in (("cold", []), ("held", ["--probe-arg", "parksecs=20"])):
            o = os.path.join(tmp, name + ".jsonl")
            r = subprocess.run([sys.executable, os.path.join(ROOT, "probes/cemu/run_probe.py"), script, o, "--ticks", "400",
                                "--timeout", "240"] + extra, capture_output=True, text=True)
            outs[name] = o
            print("     " + " | ".join(l for l in r.stdout.splitlines() if l.startswith("run_probe:")), flush=True)
            if name == "held":
                log = open(o + ".cemu.log", errors="replace").read() if os.path.exists(o + ".cemu.log") else ""
                check("park: held 20" in log, "the traced match was held 20 s at its first fighter frame")
        same = all(os.path.exists(o) for o in outs.values()) and open(outs["cold"], "rb").read() == open(outs["held"], "rb").read()
        n = sum(1 for _ in open(outs["cold"])) if os.path.exists(outs["cold"]) else 0
        check(same and n == 396, f"the held trace equals the cold one byte for byte ({n} ticks)")


def main():
    args = [x for x in sys.argv[1:] if not x.startswith("--")]
    exe = args[0] if args else os.path.join(ROOT, "build-fe", "playtest")
    for need, what in ((WUA, "the Smash 4 image"), (CEMU, "Cemu"), (exe, "the launcher")):
        if not os.path.exists(need):
            print(f"skip: no {what} ({need})")
            return SKIP
    if not emu_bg.cemu_has_pool(CEMU):
        print("skip: Cemu has no CEMU_USER_DIR / CEMU_MUTE_REQ / CEMU_PROBE_WINDOW_REQ / CEMU_GPU_IDLE_NAP / CEMU_DSU_KEEPALIVE (rebuild it from its "
              "probes branch: probes/emulators/cemu.patch)")
        return SKIP
    if pool_locks():
        print(f"skip: Cemu pool slot(s) {pool_locks()} taken (a playtest's warm pool is running)")
        return SKIP
    sys.path.insert(0, os.path.join(ROOT, "probes/switch"))
    import run_probe   # noqa: E402  (winwatch: read-only CGWindowListCopyWindowInfo by pid)
    winwatch = run_probe.ensure_winwatch()
    port = int(os.environ.get("TEST_ROUTER_PORT", "27990"))
    second = None
    with tempfile.TemporaryDirectory(prefix="cemu_pool_") as tmp:
        # 1. the lifecycle: warm while the first session runs, Next fighter, the pooled session, its end
        print("== 1. warm, Next fighter, the pooled session", flush=True)
        la = Launcher(exe, port, tmp, ["--next-after", "90", "--end-after", "25", "--exit-when-done"],
                      {"EMU_MATCH_TEST_ORDINARY": "1"})
        t_ready, m = la.wait_for(r"pool: 2 sm4sh (\w+): ready after ([\d.]+) s", 240)
        second = m.group(1) if m else None
        check(t_ready is not None, f"the second item ({second}) is warm while the first session runs "
              f"({m.group(2) if m else '-'} s to ready)")
        smdev, emu, cemu = warm_pids(la, second) if second else (None, None, None)
        check(bool(smdev and emu and cemu), f"its smdev, emu_match and Cemu are known (pids {smdev}, {emu}, {cemu})")
        if cemu:
            time.sleep(10)   # (its background shader compiles settle first)
            print(f"     parked Cemu: {rss_mb(cemu):.0f} MB resident", flush=True)
            c0, seen, visible = cpu_seconds(cemu), 0, None
            for _ in range(25):   # (5 s, read-only: the parked window must never be visible)
                if winwatch:
                    r = subprocess.run([winwatch, "--visible", str(cemu)], capture_output=True, text=True)
                    mm = re.search(r"onscreen=(\d+)", r.stdout)
                    seen = max(seen, int(mm.group(1)) if mm else 0)
                    if r.returncode:
                        visible = r.stdout.strip()
                        os.kill(cemu, signal.SIGKILL)
                        break
                time.sleep(0.2)
            c1 = cpu_seconds(cemu)
            check(visible is None, f"the parked Cemu's window was never visible ({visible or f'{seen} on screen at opacity 0'})")
            # (a slot's first boot with an empty shader cache compiles on in the background for a while after it parked:
            # up to four more 5 s windows for it to settle)
            for _ in range(4):
                if c0 is None or c1 is None or c1 - c0 < 1.5:
                    break
                c0 = c1
                time.sleep(5)
                c1 = cpu_seconds(cemu)
            if c0 is not None and c1 is not None:
                check(c1 - c0 < 1.5, f"the parked Cemu used {c1 - c0:.2f} s of CPU in 5 s")
        t_next, _ = la.wait_for(r"next fighter \(--next-after; the next is ready\)", 90)
        t_start, _ = la.wait_for(r"session 2/2 started \(pid \d+\) from the pool \(ready\)", 60)
        check(t_start is not None, "Next fighter started the second session from the pool (ready)")
        t_run, m = la.wait_for(r"session 2 running ([\d.]+) s after its go", 60)
        check(t_run is not None and float(m.group(1)) < 3.0, f"its session ran {m.group(1) if m else '-'} s after the go")
        if t_next and t_start:
            print(f"     Next fighter to the pooled start: {t_start - t_next:.1f} s (the first session's end included)", flush=True)
        # the router's live mute reaches the pooled Cemu (its probe folder's mute.req, which Cemu answers in mute.state)
        router = os.path.join(os.path.dirname(exe), "padrouter")
        probe = None
        if t_run:
            env = dict(os.environ, PADROUTER_CONTROL_PORT=str(port + 2))
            time.sleep(4.0)
            for d in session_dirs(tmp):
                info = json.load(open(os.path.join(d, "session.json")))
                if info.get("warm") and info["fighter"] == second:
                    probe = emu_bg.cemu_slot_paths(info["warm"]["slot"])["probe"]
            state = lambda: open(os.path.join(probe, "mute.state")).read().strip() if probe and os.path.exists(os.path.join(probe, "mute.state")) else None
            # (a headless session's emulator starts muted while the router takes it as heard: off, on, off again)
            seq = [state()]
            for cmd in ("off", "on", "off"):
                subprocess.run([router, "sound", "emu", cmd], env=env, capture_output=True, timeout=10)
                time.sleep(1.5)
                seq.append(state())
            check(seq == ["1", "1", "0", "1"], f"the router's live mute reaches the pooled Cemu (mute.state {' -> '.join(map(str, seq))})")
            # after the go the pooled Cemu is what a cold one is, with another app frontmost (it never had the focus here:
            # the go's "ordinary" request does the show's app and window changes without the opacity, activation or focus):
            # a regular app (Dock, app switcher), not hidden, its window on screen at the normal level and not hidden on
            # deactivation. (The go used to leave it an accessory app with its window's hidesOnDeactivate on, as parked: the window
            # vanished whenever it lost the focus.)
            st = open(os.path.join(probe, "window.state")).read() if probe and os.path.exists(os.path.join(probe, "window.state")) else ""
            m = re.search(r"^state (.*)$", st, re.M)
            props = dict(kv.split("=", 1) for kv in m.group(1).split()) if m else {}
            want = {"policy": "0", "hidden": "0", "active": "0", "visible": "1", "level": "0", "hides_on_deactivate": "0",
                    "collection": "0"}
            bad = {k: props.get(k) for k in want if props.get(k) != want[k]}
            check(bool(props) and not bad, f"the pooled Cemu after its go, unfocused: a regular app with its window on screen "
                  f"({m.group(1) if m else 'no state line in window.state'}{'; off: ' + str(bad) if bad else ''})")
            info_ls = subprocess.run(["lsappinfo", "info", "-only", "ApplicationType", "-app",
                                      f"local.smashengine.cemu-pool.slot{os.path.basename(os.path.dirname(probe))[4:]}"],
                                     capture_output=True, text=True).stdout if probe else ""
            ls_type = re.search(r'type="(\w+)"', info_ls)
            check(ls_type is not None and ls_type.group(1) == "Foreground",
                  f"LaunchServices takes it as a foreground app, as a cold Cemu (type {ls_type.group(1) if ls_type else '-'})")
            if winwatch and cemu:
                r = subprocess.run([winwatch, "--visible", str(cemu)], capture_output=True, text=True)
                check(r.returncode == 0, f"and nothing of it appeared on the display (opacity 0; winwatch {r.stdout.strip() or '-'})")
        la.proc.wait(timeout=240)
        check(la.proc.returncode == 0, f"the launcher exited when the queue was done (exit {la.proc.returncode})")
        sessions = session_dirs(tmp)
        check(len(sessions) == 2, f"two Smash 4 session folders ({len(sessions)})")
        for d in sessions:
            info = json.load(open(os.path.join(d, "session.json")))
            if info["fighter"] != second:
                continue
            check(bool(info.get("warm")) and info["warm"].get("emu") == "Cemu",
                  f"session.json: from the pool (warm {info.get('warm')})")
            emo = open(os.path.join(d, "emu_match.out")).read()
            check("park: go (from the match start)" in emo, "the emulator went from the match's start (emu_match.out)")
            log = open(info["emu_log"], errors="replace").read() if os.path.exists(info["emu_log"]) else ""
            go_at = log.find("[probe] park: go after")
            pads = re.findall(r"padlog read \d+: hold ([0-9a-f]{8})", log[go_at:] if go_at >= 0 else "")
            if not (go_at >= 0 and any(h != "00000000" for h in pads)) and os.environ.get("TEST_KEEP_LOGS"):
                import shutil
                shutil.copy(info["emu_log"], os.environ["TEST_KEEP_LOGS"])
                shutil.copytree(d, os.environ["TEST_KEEP_LOGS"] + ".session", dirs_exist_ok=True)
            check(go_at >= 0 and any(h != "00000000" for h in pads),
                  f"the router's pads reach the pooled Cemu after the go ({len(pads)} pad changes, "
                  f"{sum(h != '00000000' for h in pads)} with a button held)")
            # the booting Cemu read no pad of the playing session (its own DSU port, held by its smdev until the go)
            early = re.findall(r"padlog read \d+: hold ([0-9a-f]{8})", log[:go_at] if go_at >= 0 else log)
            rargs = info.get("router", [])
            dsu = int(rargs[rargs.index("--dsu-port") + 1]) if "--dsu-port" in rargs else None
            check(dsu is not None and dsu != port and not any(h != "00000000" for h in early),
                  f"the pooled Cemu had a DSU port of its own ({dsu}, the shared one {port}) and read no pad before the go "
                  f"({sum(h != '00000000' for h in early)} held before it)")
        check(gone([smdev, emu, cemu], 15), "no smdev, emu_match or Cemu of the run is left")
        check(locks_free(), "the pool slots are free")
        # a pooled Cemu never became the frontmost app, not even for the moment wx's launch activation took (it took the
        # keyboard from our app and gave the front to the launcher; the probes build skips it for a parked run)
        if cemu:
            r = subprocess.run(["/usr/bin/log", "show", "--start", time.strftime("%Y-%m-%d %H:%M:%S", time.localtime(la.t0)),
                                "--style", "compact", "--predicate",
                                f'process == "launchservicesd" AND eventMessage CONTAINS "SETFRONT: pid={cemu} "'],
                               capture_output=True, text=True, timeout=300)
            fronts = [l for l in r.stdout.splitlines() if f"SETFRONT: pid={cemu} " in l]
            if r.returncode == 0:
                check(not fronts, f"the pooled Cemu was never the frontmost app before its go ({len(fronts)} times: "
                      f"{fronts[0][:19] if fronts else '-'})")
        print(la.text()[-3000:] if FAILS else "", flush=True)

        # 2. quit while warm
        print("== 2. quit while the item is warm", flush=True)
        lb = Launcher(exe, port, tmp, ["--seconds", "300"])
        t, _ = lb.wait_for(r"pool: 2 sm4sh \w+: ready", 240)
        check(t is not None, "the second item is warm")
        smdev, emu, cemu = warm_pids(lb, second)
        check(quit_launcher(lb) == 0, "the launcher quit")
        check(re.search(r"pool: 2 sm4sh \w+: stopping", lb.text()) is not None, "it stopped the warm item")
        check(gone([smdev, emu, cemu], 15), f"its smdev, emu_match and Cemu are gone (pids {smdev}, {emu}, {cemu})")
        check(locks_free(), "the pool slots are free")

        # 3. a crash while warm
        print("== 3. the launcher killed while the item is warm", flush=True)
        lc = Launcher(exe, port, tmp, ["--seconds", "300"])
        t, _ = lc.wait_for(r"pool: 2 sm4sh \w+: ready", 240)
        check(t is not None, "the second item is warm")
        smdev, emu, cemu = warm_pids(lc, second)
        _, m = lc.wait_for(r"session 1/2 started \(pid (\d+)\)", 5)
        first = int(m.group(1)) if m else None
        lc.proc.kill()
        lc.proc.wait()
        t0 = time.time()
        ok = gone([smdev, emu, cemu], 20)
        check(ok, f"the warm smdev, emu_match and Cemu ended by themselves ({time.time() - t0:.1f} s)")
        if first and alive(first):   # (the first session's smdev is an ordinary orphan: it would run to --seconds)
            os.kill(first, signal.SIGINT)
            gone([first], 20)
        check(locks_free(), "the pool slots are free")

        # 4. a boot whose Cemu dies is relaunched once in its slot and reaches the match start
        print("== 4. a crashed boot relaunched", flush=True)
        ld = Launcher(exe, port, tmp, ["--seconds", "300"], {"EMU_MATCH_TEST_BOOT": "die"})
        t, _ = ld.wait_for(r"pool: 2 sm4sh \w+: ready after", 240)
        check(t is not None, "the item whose first boot died is warm")
        check("(retried)" in ld.text(), "the launcher showed the relaunched boot's progress (retried)")
        smdev, emu, cemu = warm_pids(ld, second)
        _, m = ld.wait_for(r"session 1/2 started \(pid (\d+)\)", 1)
        first = int(m.group(1)) if m else None
        check(quit_launcher(ld) == 0, "the launcher quit")
        check(gone([smdev, emu, cemu, first], 20) and locks_free(), "nothing left, the slots free")
        print(ld.text()[-3000:] if FAILS else "", flush=True)

    if "--trace" in sys.argv:
        print("== 5. a held traced match equals a cold one", flush=True)
        trace_check()
    print("tools_cemu_pool: " + ("PASS" if not FAILS else f"FAIL ({len(FAILS)})"))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
