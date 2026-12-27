#!/usr/bin/env python3
"""test_padrouter_rotate.py: the router's rotation command (docs/PLAYTEST.md "Rotating the opponents"), no emulator and no game
(ctest tools_padrouter_rotate).

A padrouter on a scripted pad (--fake: the chord L+R+Z with the C-stick pushed up-right, then up-left) and a client that speaks
the router's wire (an "SMPC" hello, the "SMPR" stream back) check:
  - the chord + the C-stick's up-right held 0.5 s = the next three opponents (rotate=1 in `status`), up-left = the previous
    three (rotate=0); the pad reads neutral for the games while it is held; the router's log has each with its direction;
  - the stream carries it: rotate_seq in bits 2-3 of the four ports' bot-op bytes and the direction in the flags' bit 7;
  - `padrouter rotate [next|prev]` and our app's hello command (PL_CMD_ROTATE_NEXT / _PREV) do the same.

    tools/test_padrouter_rotate.py [PADROUTER]   (default: build-fe/padrouter; ports $TEST_ROUTER_PORT.., default 27920)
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
600 1 L+R+Z 0 0 60 60
1300 1 - 0 0
1500 1 L+R+Z 0 0
1600 1 L+R+Z 0 0 -60 60
2300 1 - 0 0
2500 1 L+R+Z 0 0
2600 1 L+R+Z 0 0 60 -60
3300 1 - 0 0
"""


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


class Client:
    """A router client on the wire: hello every 0.2 s, the newest SMPR kept; rotation steps counted as our app counts them."""

    def __init__(self, port, role=0):
        self.s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.s.connect(("127.0.0.1", port))
        self.s.setblocking(False)
        self.role, self.id, self.last_hello = role, os.getpid() ^ (role << 8) ^ int(time.time() * 1000) & 0xFFFF, 0.0
        self.prev_seq, self.net, self.neutral_seen = None, 0, False

    def hello(self, cmd=0):
        self.s.send(b"SMPC" + bytes([1, self.role, cmd, 0]) + struct.pack("<I", self.id))

    def poll(self):
        if time.time() - self.last_hello > 0.2:
            self.hello()
            self.last_hello = time.time()
        while True:
            try:
                d = self.s.recv(256)
            except (BlockingIOError, ConnectionRefusedError):
                return
            if len(d) != 64 or d[:4] != b"SMPR":
                continue
            prev = bool(d[5] & 0x80)
            seq = sum(((d[24 + 10 * i + 9] >> 2) & 3) << (2 * i) for i in range(4))
            if self.prev_seq is not None:
                self.net += (-1 if prev else 1) * ((seq - self.prev_seq) & 0xFF)
            self.prev_seq = seq

    def run(self, seconds):
        end = time.time() + seconds
        while time.time() < end:
            self.poll()
            time.sleep(0.004)


def main():
    router = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "padrouter")
    if not os.path.exists(router):
        print(f"skip: no padrouter ({router})")
        return SKIP
    base = int(os.environ.get("TEST_ROUTER_PORT", "27920"))
    dsu, client, control = base, base + 1, base + 2
    tmp = tempfile.mkdtemp(prefix="padrotate_", dir="/tmp/smashengine" if os.path.isdir("/tmp/smashengine") else None)
    env = dict(os.environ, PADROUTER_CONTROL_PORT=str(control))
    script = os.path.join(tmp, "pad.txt")
    open(script, "w").write(SCRIPT)
    rlog = os.path.join(tmp, "router.jsonl")
    proc = None

    def cmd(*a):
        r = subprocess.run([router, *a], env=env, capture_output=True, text=True, timeout=10)
        return (r.stdout + r.stderr).strip()

    def pos():
        for w in cmd("status").split():
            if w.startswith("rotate="):
                return int(w[7:])
        return None

    try:
        proc = subprocess.Popen([router, "--fake", script, "--mode", "emu", "--quiet", "--log", rlog, "--dsu-port", str(dsu),
                                 "--client-port", str(client), "--control-port", str(control)],
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
        time.sleep(0.3)
        c = Client(client)
        c.run(0.1)   # (subscribed before the script's first press, at 0.5 s)
        check(pos() == 0, "status: rotate=0 at the start")
        c.run(1.4)   # (the first combo fires at 1.1 s of the script)
        check(pos() == 1 and c.net == 1, f"up-right = next: status rotate={pos()}, the stream's steps {c.net}")
        c.run(1.0)   # (the second at 2.1 s)
        check(pos() == 0 and c.net == 0, f"up-left = previous: status rotate={pos()}, the stream's steps {c.net}")
        c.run(1.4)   # (the lower diagonal at 3.1 s: no combo)
        check(pos() == 0 and c.net == 0, "down-right is no combo")
        evs = [json.loads(l) for l in open(rlog) if '"ev":"rotate"' in l]
        check([e["dir"] for e in evs] == ["next", "prev"] and [e["net"] for e in evs] == [1, 0] and all(e["by"] == "pad" for e in evs),
              f"the log has each with its direction and the position ({[(e['dir'], e['net']) for e in evs]})")
        # the CLI and our app's hello
        check("ok rotate=1" in cmd("rotate"), "padrouter rotate = next")
        check("ok rotate=0" in cmd("rotate", "prev"), "padrouter rotate prev")
        check("ok rotate=1" in cmd("rotate", "next"), "padrouter rotate next")
        check(cmd("rotate", "sideways").startswith("error"), "a bad direction is refused")
        c.run(0.3)
        check(c.net == 1, f"the stream follows the CLI ({c.net})")
        c.hello(11)   # PL_CMD_ROTATE_NEXT
        c.run(0.3)
        c.hello(12)   # PL_CMD_ROTATE_PREV
        c.run(0.3)
        c.hello(12)
        c.run(0.3)
        check(pos() == 0 and c.net == 0, f"our app's keys: next, prev, prev -> position {pos()}, steps {c.net}")
        check(cmd("rotate").startswith("ok") and pos() == 1, "and the router goes on")
    finally:
        if proc:
            cmd("quit")
            try:
                proc.wait(5)
            except subprocess.TimeoutExpired:
                proc.kill()
        shutil.rmtree(tmp, ignore_errors=True)
    print("tools_padrouter_rotate: " + ("FAIL" if FAILS else "ok"))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
