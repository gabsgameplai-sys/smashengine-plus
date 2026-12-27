#!/usr/bin/env python3
"""test_padrouter_speed.py: the router's speed state (docs/PLAYTEST.md "Speed, pause and step"), no emulator and no game (ctest tools_padrouter_speed).

A padrouter on a scripted pad (--fake: the chord L+R+Z with the C-stick pushed left, up, right, down) and a client that speaks the
router's wire (an "SMPC" hello, the "SMPR" stream back) check:
  - C-stick left held 0.5 s = slower one step (0.5x); up = pause; right while paused = a step after 0.15 s and again every 0.16 s
    while held; down = back to 1x and running; the pad reads neutral for the games while the combo is held;
  - the stream carries it: the flags' speed step and paused bit and the step counter in the ports' high nibbles; a client that
    subscribes late gets the current state and no old step;
  - `padrouter speed|pause|resume|step N` and `status`; the router's log holds every change.

    tools/test_padrouter_speed.py [PADROUTER]   (default: build-fe/padrouter; ports $TEST_ROUTER_PORT.., default 27910)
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
500 1 L+R+Z 0 0
600 1 L+R+Z 0 0 -76 0
1300 1 - 0 0
1500 1 L+R+Z 0 0
1600 1 L+R+Z 0 0 0 80
2300 1 - 0 0
2500 1 L+R+Z 0 0
2600 1 L+R+Z 0 0 76 0
3300 1 - 0 0
3500 1 L+R+Z 0 0
3600 1 L+R+Z 0 0 0 -80
4300 1 - 0 0
"""


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


class Client:
    """A router client on the wire (the emulator probe's role): hello every 0.2 s, the newest SMPR kept."""

    def __init__(self, port, role=2):
        self.s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.s.connect(("127.0.0.1", port))
        self.s.setblocking(False)
        self.role, self.id, self.last_hello = role, os.getpid() ^ (role << 8) ^ int(time.time() * 1000) & 0xFFFF, 0.0
        self.state = None
        self.steps_seen = 0
        self.prev_seq = None
        self.log = []   # (time, speed, paused, step_seq)

    def hello(self):
        self.s.send(b"SMPC" + bytes([1, self.role, 0, 0]) + struct.pack("<I", self.id))

    def poll(self):
        if time.time() - self.last_hello > 0.2:
            self.hello()
            self.last_hello = time.time()
        while True:
            try:
                d = self.s.recv(256)
            except BlockingIOError:
                return
            except ConnectionRefusedError:
                return
            if len(d) != 64 or d[:4] != b"SMPR":
                continue
            flags = d[5]
            speed, paused = (flags >> 2) & 3, bool(flags & 0x10)
            seq = (d[24 + 20 + 9] >> 4) | (d[24 + 30 + 9] & 0xF0)
            if self.prev_seq is not None:
                self.steps_seen += (seq - self.prev_seq) & 0xFF
            self.prev_seq = seq
            if not self.log or self.log[-1][1:] != (speed, paused, seq):
                self.log.append((time.time(), speed, paused, seq))
            self.state = (speed, paused, seq)

    def run(self, seconds):
        end = time.time() + seconds
        while time.time() < end:
            self.poll()
            time.sleep(0.004)


LATE = 0.12   # s: how late a loaded machine may run the router's report thread (the timing checks' late side only)


def main():
    router = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "padrouter")
    if not os.path.exists(router):
        print(f"skip: no padrouter ({router})")
        return SKIP
    base = int(os.environ.get("TEST_ROUTER_PORT", "27910"))
    dsu, client, control = base, base + 1, base + 2
    tmp = tempfile.mkdtemp(prefix="padspeed_", dir="/tmp/smashengine" if os.path.isdir("/tmp/smashengine") else None)
    env = dict(os.environ, PADROUTER_CONTROL_PORT=str(control))
    script = os.path.join(tmp, "pad.txt")
    open(script, "w").write(SCRIPT)
    rlog = os.path.join(tmp, "router.jsonl")
    proc = None

    def cmd(*a):
        r = subprocess.run([router, *a], env=env, capture_output=True, text=True, timeout=10)
        return (r.stdout + r.stderr).strip()

    try:
        proc = subprocess.Popen([router, "--fake", script, "--mode", "emu", "--quiet", "--log", rlog, "--dsu-port", str(dsu),
                                 "--client-port", str(client), "--control-port", str(control)],
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
        time.sleep(0.3)
        c = Client(client)
        c.run(0.1)   # (subscribed before the script's first press, at 0.5 s)
        t0 = time.time()
        c.run(5.2)
        evs = [json.loads(l) for l in open(rlog) if '"ev":"speed"' in l]
        whats = [e["what"] for e in evs]
        print("     router log:", whats, flush=True)
        check(whats[:2] == ["slower", "pause"], f"left = slower, up = pause ({whats[:2]})")
        n_steps = whats.count("step")
        # (the router fires a step on its first pad report at or past the time, so a loaded machine's late report makes a step late,
        # never early: the windows below are exact on the early side and allow LATE on the other; a late step can cost the hold's last one)
        ts = [e["t"] for e in evs if e["what"] == "step"]
        gaps = [b - a for a, b in zip(ts, ts[1:])]
        late = bool(ts) and (ts[0] - 2.6 > 0.25 or any(g > 0.185 for g in gaps))
        check((3 if late else 4) <= n_steps <= 5,
              f"right held while paused steps about 6 a second: {n_steps} steps in 0.7 s of hold (0.15 s, then every 0.16 s)")
        check(whats[-1] == "normal" and "slower" not in whats[2:], f"down = back to 1x and running ({whats[-1]})")
        check(evs[0]["speed"] == "0.5x" and not evs[0]["paused"] and evs[1]["paused"], "the log names the state")
        # the first step 0.15 s into the hold (hold began at 2.6 s of the script; the pad is read at 125 Hz)
        check(0.14 <= ts[0] - 2.6 <= 0.25 + LATE, f"the first step {ts[0] - 2.6:.3f} s after the press (about 0.15)")
        check(all(0.150 <= g <= 0.185 + LATE for g in gaps), f"then every 0.16 s: gaps {[round(g, 3) for g in gaps]}")
        # slower fired 0.5 s after its press at 0.6 s
        check(0.49 <= evs[0]["t"] - 0.6 <= 0.62 + LATE, f"slower fired {evs[0]['t'] - 0.6:.3f} s after the press (0.5)")
        # the client's view of the stream
        seen = [(s, p) for _, s, p, _ in c.log]
        check((1, False) in seen and (1, True) in seen and seen[-1] == (0, False), f"the stream carried 0.5x, paused, then 1x running ({seen})")
        check(c.steps_seen == n_steps, f"the stream's step counter advanced {c.steps_seen} times for {n_steps} steps")
        # masked pads: the neutral pad reached the clients during the combo (checked by the unit test padlink); the status line
        st = cmd("status")
        check("speed=1x paused=0" in st, f"status: {st[:90]}")
        # the CLI
        check(cmd("speed", "0.25").startswith("ok speed=0.25x"), "padrouter speed 0.25")
        check(cmd("speed", "3").startswith("error"), "padrouter speed 3: refused")
        check(cmd("pause").startswith("ok speed=0.25x paused=1"), "padrouter pause")
        c.run(0.3)
        s0 = c.steps_seen
        check(cmd("step", "7").startswith("ok") and cmd("step").startswith("ok"), "padrouter step 7, step")
        c.run(0.4)
        check(c.steps_seen - s0 == 8 and c.state[:2] == (2, True), f"8 steps asked: the stream counted {c.steps_seen - s0}; state {c.state[:2]}")
        # a client that subscribes late: the current state, no old step
        late = Client(client)
        late.run(0.6)
        check(late.state and late.state[:2] == (2, True) and late.steps_seen == 0, f"a late client gets the state ({late.state}) and no step ({late.steps_seen})")
        cmd("step", "3")
        late.run(0.3)
        c.run(0.1)
        check(late.steps_seen == 3, f"and then counts new steps ({late.steps_seen})")
        check(cmd("step", "0").startswith("error") and cmd("step", "999").startswith("error"), "step 0 and step 999 refused")
        check(cmd("resume").startswith("ok speed=0.25x paused=0"), "padrouter resume")
        c.run(0.3)
        check(c.state[:2] == (2, False), "the stream: running at 0.25x")
        # the router starts a session at 1x: the first client of an empty router resets a left-over state
        c.s.send(b"SMPC" + bytes([1, c.role, 2, 0]) + struct.pack("<I", c.id))   # bye
        late.s.send(b"SMPC" + bytes([1, late.role, 2, 0]) + struct.pack("<I", late.id))
        time.sleep(0.3)
        fresh = Client(client, role=0)
        fresh.run(0.5)
        check(fresh.state and fresh.state[:2] == (0, False), f"a new session (no client left) starts at 1x running ({fresh.state})")
        st = cmd("status")
        check("speed=1x paused=0" in st, f"status after it: {st[:90]}")
        cmd("quit")
        proc.wait(5)
    finally:
        if proc and proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(5)
            except subprocess.TimeoutExpired:
                proc.kill()
        if not FAILS:
            shutil.rmtree(tmp, ignore_errors=True)
        else:
            print(f"logs kept in {tmp}")
    print("tools_padrouter_speed: " + ("FAIL" if FAILS else "all passed"))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
