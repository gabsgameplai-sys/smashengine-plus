#!/usr/bin/env python3
"""test_padrouter_sound.py: the router's sound state (docs/PLAYTEST.md "Sound"), no emulator and no game (ctest tools_padrouter_sound).

A padrouter on a scripted pad (--fake: the chord L+R+Z with D-pad right, three times) and two clients that speak the router's
wire (our app's role and the emulator probe's) check:
  - the automatic rule before any sound command: routing to the emulator mutes our app's side only;
  - the chord + D-pad right held 0.5 s cycles both heard -> the emulator alone -> our app alone -> both, once per hold;
  - the stream carries it per client: PL_F_SOUND_OFF (0x20) for the client's own side, PL_F_OTHER_SOUND_OFF (0x40) for the other;
  - the emulator's hook (--emu-sound file:PATH, Eden's): "1" / "0" written to PATH at each change of the emulator's side only;
  - our app's mute keys (the SMPC commands PL_CMD_SOUND_ENGINE / _EMU: toggles), `padrouter sound ...` and `status`;
  - --sound-start emu: explicit from the start (our app heard although the emulator is live alone, the hook not written);
  - --emu-sound none:WHY: the change is logged as not applied, with the reason.

    tools/test_padrouter_sound.py [PADROUTER]   (default: build-fe/padrouter; ports $TEST_ROUTER_PORT.., default 27940)
"""
import json
import os
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SKIP = 77
FAILS = []
SCRIPT = """\
0 1 - 0 0
800 1 L+R+Z 0 0
900 1 L+R+Z+RIGHT 0 0
1600 1 - 0 0
1800 1 L+R+Z+RIGHT 0 0
2500 1 - 0 0
2700 1 L+R+Z+RIGHT 0 0
3400 1 - 0 0
"""
SOUND_OFF, OTHER_OFF = 0x20, 0x40
CMD_SOUND_ENGINE, CMD_SOUND_EMU = 9, 10


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


class Client:
    """A router client on the wire: hello every 0.2 s, the newest SMPR's flags kept."""

    def __init__(self, port, role):
        self.s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.s.connect(("127.0.0.1", port))
        self.s.setblocking(False)
        self.role, self.id, self.last_hello = role, (os.getpid() ^ (role << 8) ^ int(time.time() * 1000)) & 0xFFFFFF, 0.0
        self.flags = None
        self.seen = []   # the (own off, other off) states in order

    def send(self, cmd=0):
        self.s.send(b"SMPC" + bytes([1, self.role, cmd, 0]) + struct.pack("<I", self.id))

    def poll(self):
        if time.time() - self.last_hello > 0.2:
            self.send()
            self.last_hello = time.time()
        while True:
            try:
                d = self.s.recv(256)
            except (BlockingIOError, ConnectionRefusedError):
                return
            if len(d) != 64 or d[:4] != b"SMPR":
                continue
            self.flags = d[5]
            st = (bool(d[5] & SOUND_OFF), bool(d[5] & OTHER_OFF))
            if not self.seen or self.seen[-1] != st:
                self.seen.append(st)

    def state(self):
        return (bool(self.flags & SOUND_OFF), bool(self.flags & OTHER_OFF)) if self.flags is not None else None


def run(clients, seconds):
    end = time.time() + seconds
    while time.time() < end:
        for c in clients:
            c.poll()
        time.sleep(0.004)


def start(router, tmp, ports, extra, script=None):
    dsu, client, control = ports
    start.n = getattr(start, "n", 0) + 1
    rlog = os.path.join(tmp, f"router{start.n}.jsonl")
    cmd = [router, "--fake", script or "idle", "--mode", "emu", "--quiet", "--log", rlog, "--dsu-port", str(dsu), "--client-port",
           str(client), "--control-port", str(control)] + extra
    proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
    time.sleep(0.3)
    return proc, rlog


def stop(proc):
    if proc and proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(5)
        except subprocess.TimeoutExpired:
            proc.kill()


def events(rlog):
    return [json.loads(l) for l in open(rlog) if '"ev":"sound"' in l]


def main():
    router = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "padrouter")
    if not os.path.exists(router):
        print(f"skip: no padrouter ({router})")
        return SKIP
    base = int(os.environ.get("TEST_ROUTER_PORT", "27940"))
    ports = (base, base + 1, base + 2)
    tmp = tempfile.mkdtemp(prefix="padsound_", dir="/tmp/smashengine" if os.path.isdir("/tmp/smashengine") else None)
    env = dict(os.environ, PADROUTER_CONTROL_PORT=str(ports[2]))
    script = os.path.join(tmp, "pad.txt")
    open(script, "w").write(SCRIPT)
    hook = os.path.join(tmp, "mute.req")
    open(hook, "w").write("1\n")   # a stale request of an earlier session: the router removes it at its start
    proc = None

    def cmd(*a):
        r = subprocess.run([router, *a], env=env, capture_output=True, text=True, timeout=10)
        return (r.stdout + r.stderr).strip()

    def hook_value():
        try:
            v = open(hook).read().strip()
        except OSError:
            return None
        os.remove(hook)   # (as Eden does: it takes the request)
        return v

    try:
        # 1. the pad combo, the automatic rule, the file hook
        proc, rlog = start(router, tmp, ports, ["--emu-sound", "file:" + hook], script)
        check(not os.path.exists(hook), "a stale mute request is removed at the start")
        eng, emu = Client(ports[1], 0), Client(ports[1], 2)
        run([eng, emu], 0.4)
        check(eng.state() == (True, False) and emu.state() == (False, True),
              f"automatic: routing to the emulator mutes our app only (engine {eng.state()}, emu {emu.state()})")
        hooks = []
        end = time.time() + 3.4
        while time.time() < end:
            run([eng, emu], 0.05)
            v = hook_value()
            if v is not None:
                hooks.append(v)
        ev = events(rlog)
        heard = [e["heard"] for e in ev]
        print("     router log:", heard, flush=True)
        check(heard == ["engine only", "both", "emu only"], f"D-pad right cycles from the emulator alone: our app alone, both, the emulator alone ({heard})")
        check(all(e["by"] == "pad combo" and not e["auto"] for e in ev), "each logged as the pad combo's, explicit")
        check(ev and 0.49 <= ev[0]["t"] - 0.9 <= 0.62, f"the first fired {ev[0]['t'] - 0.9:.3f} s after the press (0.5)" if ev else "no event")
        check(hooks == ["1", "0"], f"the emulator's hook written at its side's changes only: {hooks} (muted, then heard)")
        check(ev and "sent (Eden's" in ev[0]["emu_hook"] and ev[2]["emu_hook"] == "unchanged", "the log says what the hook did")
        check(eng.seen[-3:] == [(False, True), (False, False), (True, False)], f"our app's stream: {eng.seen}")
        check(emu.seen[-3:] == [(True, False), (False, False), (False, True)], f"the emulator probe's stream: {emu.seen}")
        # 2. our app's mute keys: toggles of either side, through the router
        eng.send(CMD_SOUND_ENGINE)
        run([eng, emu], 0.2)
        check(eng.state() == (False, False) and hook_value() is None, f"our app's key: our app heard again ({eng.state()}), the hook untouched")
        eng.send(CMD_SOUND_EMU)
        run([eng, emu], 0.2)
        check(eng.state() == (False, True) and emu.state() == (True, False) and hook_value() == "1", "Ctrl+F9's command: the emulator muted")
        # 3. the CLI
        check(cmd("sound").startswith("ok sound=engine only engine=on emu=off emu_hook=file"), f"padrouter sound: {cmd('sound')}")
        check(cmd("sound", "emu", "on").startswith("ok sound=both") and hook_value() == "0", "padrouter sound emu on")
        check(cmd("sound", "both", "off").startswith("ok sound=none") and hook_value() == "1", "padrouter sound both off")
        check(cmd("sound", "cycle").startswith("ok sound=both"), "padrouter sound cycle (from none: both)")
        check(cmd("sound", "engine", "toggle").startswith("ok sound=emu only"), "padrouter sound engine toggle")
        check(cmd("sound", "engine").startswith("error") and cmd("sound", "nobody", "off").startswith("error"), "bad sound commands refused")
        check("sound_engine=off sound_emu=on" in cmd("status"), "status names the sound")
        hook_value()
        cmd("switch", "engine")
        run([eng, emu], 0.2)
        check(eng.state() == (True, False) and hook_value() is None, "explicit now: a switch leaves the sound alone")
        cmd("quit")
        proc.wait(5)
        # 4. --sound-start emu: explicit from the start (the emulator live alone, our app still heard); the hook not written
        proc, rlog = start(router, tmp, ports, ["--emu-sound", "file:" + hook, "--sound-start", "emu"])
        eng, emu = Client(ports[1], 0), Client(ports[1], 2)
        run([eng, emu], 0.4)
        check(eng.state() == (False, True) and emu.state() == (True, False) and hook_value() is None,
              f"--sound-start emu: our app heard, the emulator muted, no request written (engine {eng.state()})")
        start_ev = json.loads(open(rlog).readline())
        check(start_ev.get("sound") == "engine only" and start_ev.get("sound_auto") is False and start_ev.get("emu_sound") == "file",
              f"the log's start line: {start_ev}")
        cmd("quit")
        proc.wait(5)
        # 5. --emu-sound none:WHY: no live hook, said so
        proc, rlog = start(router, tmp, ports, ["--emu-sound", "none:Dolphin (melee)"])
        r = cmd("sound", "emu", "off")
        check(r.startswith("ok sound=none") and r.endswith("emu_hook=none"), f"padrouter sound emu off without a hook: {r}")
        ev = events(rlog)
        check(ev and ev[-1]["emu_hook"].startswith("not applied: no live mute for Dolphin (melee)"), f"none:WHY logged: {ev[-1]['emu_hook'] if ev else None}")
        cmd("quit")
        proc.wait(5)
    finally:
        stop(proc)
        if not FAILS:
            shutil.rmtree(tmp, ignore_errors=True)
        else:
            print(f"logs kept in {tmp}")
    print("tools_padrouter_sound: " + ("FAIL" if FAILS else "all passed"))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
