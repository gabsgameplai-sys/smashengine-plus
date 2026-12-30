#!/usr/bin/env python3
"""test_padrouter_dsu.py: the router's DSU server as Cemu's client uses it, no emulator and no game (ctest tools_padrouter_dsu).

Cemu's DSU client (src/input/api/DSU/DSUControllerProvider.cpp) asks for its pad once, when its controller profile loads, and
then only again for each packet it receives. A pad the router had nothing to send for (the adapter found late, no controller
in that port yet) lost Cemu for the whole session: its request timed out and Cemu never asked again, so Smash 4 played with
no input (docs/PLAYTEST.md §15). Checked here, with a client that behaves as Cemu's does:
  - port 1 unplugged for the first 6.5 s (longer than the router's 5 s request timeout): the client still gets port 1's
    presses once it is plugged in (the keep-alive: a disconnected slot's packet answers each request until then), and the
    log says when pad 1 began streaming ("ev":"dsu_stream");
  - --expect-dsu 1 with no DSU client at all: the router warns, on stderr and in the log ("ev":"dsu_unread"), that pad 1 is
    pressed for the emulator and nothing reads it; not while the Cemu-like client reads it;
  - Smash 4's GamePad layout from tools/emu_match.py (the router's profile and the adapter's): L / R shield (the GamePad's L / R),
    Z grab (ZR), as the game's own defaults and our app's Smash 4 map have them.

    tools/test_padrouter_dsu.py [PADROUTER]   (default: build-fe/padrouter; ports $TEST_ROUTER_PORT.., default 27970)
"""
import json
import os
import socket
import struct
import subprocess
import sys
import tempfile
import time
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SKIP = 77
FAILS = []
DSU_MSG_DATA = 0x100002
# port 1 unplugged until 6.5 s, then A pressed and released every 0.4 s
SCRIPT = "0 1 unplug\n6500 1 - 0 0\n" + "".join(f"{t} 1 A 0 0\n{t + 200} 1 - 0 0\n" for t in range(7000, 12000, 400))


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


def request(client_id, pad):
    """A DSU data request by slot (flags 1), as Cemu's DataRequest(uid, index) is."""
    body = struct.pack("<I", DSU_MSG_DATA) + bytes([1, pad]) + bytes(6)
    msg = bytearray(b"DSUC" + struct.pack("<HHII", 1001, len(body), 0, client_id) + body)
    struct.pack_into("<I", msg, 8, zlib.crc32(bytes(msg)) & 0xFFFFFFFF)
    return bytes(msg)


def pad_data(b):
    """(pad, slot state, Cross pressed) of a DSU pad data packet, or None."""
    if len(b) < 100 or b[:4] != b"DSUS" or struct.unpack_from("<I", b, 16)[0] != DSU_MSG_DATA:
        return None
    return b[20], b[21], bool(b[31 + 6] & 0x40)


class CemuLike:
    """One request at the start, then one per packet received: Cemu's DSU client."""

    def __init__(self, port):
        self.s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.s.setblocking(False)
        self.to = ("127.0.0.1", port)
        self.id = os.getpid() & 0xFFFF
        self.got = []   # (time, state, pressed) of pad 0
        self.s.sendto(request(self.id, 0), self.to)

    def pump(self, t):
        while True:
            try:
                b = self.s.recv(256)
            except BlockingIOError:
                return
            d = pad_data(b)
            if d and d[0] == 0:
                self.got.append((t, d[1], d[2]))
                self.s.sendto(request(self.id, 0), self.to)


def run_router(router, tmp, name, base, extra, seconds, client):
    fake = os.path.join(tmp, "fake.txt")
    with open(fake, "w") as f:
        f.write(SCRIPT)
    log = os.path.join(tmp, f"{name}.jsonl")
    err = open(os.path.join(tmp, f"{name}.err"), "w")
    p = subprocess.Popen([router, "--fake", fake, "--mode", "emu", "--log", log, "--dsu-port", str(base), "--client-port",
                          str(base + 1), "--control-port", str(base + 2)] + extra, stdout=err, stderr=subprocess.STDOUT)
    c = None
    try:
        time.sleep(0.2)
        c = CemuLike(base) if client else None
        t0 = time.time()
        while time.time() - t0 < seconds:
            if c:
                c.pump(time.time() - t0)
            time.sleep(0.002)
    finally:
        p.terminate()
        p.wait(5)
        err.close()
    events = [json.loads(l) for l in open(log)] if os.path.exists(log) else []
    return c, events, open(os.path.join(tmp, f"{name}.err")).read()


def mapping():
    sys.path.insert(0, os.path.join(ROOT, "tools"))
    import emu_match as em
    v = em.VPAD
    d = em.cemu_dsu_map()
    check(d.get(v["L"]) == em.DSU_CEMU["L2"] and d.get(v["R"]) == em.DSU_CEMU["R2"],
          "router profile: the GameCube L / R (DSU L2 / R2: the click or past 30%) are the GamePad's L / R (shield)")
    check(d.get(v["ZR"]) == em.DSU_CEMU["R1"] and v["ZL"] not in d and list(d.values()).count(em.DSU_CEMU["R1"]) == 1,
          "router profile: Z (DSU R1) is ZR (grab) and nothing else")
    g = em.CEMU_GC
    check(g.get(v["L"]) == em.TRIG_XP and g.get(v["R"]) == em.TRIG_YP and g.get(v["ZR"]) == 9 and v["ZL"] not in g,
          "adapter profile: L / R analog are L / R, Z is ZR")
    check(em.cemu_profile_before_1228() != em.cemu_profile(True), "the adapter profile from before the fix is told apart (and replaced)")


def main():
    router = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe/padrouter")
    if not os.path.exists(router):
        print(f"skip: no {router}")
        return SKIP
    base = int(os.environ.get("TEST_ROUTER_PORT", "27970"))
    mapping()
    with tempfile.TemporaryDirectory(prefix="padrouter_dsu_") as tmp:
        c, ev, err = run_router(router, tmp, "late", base, ["--expect-dsu", "1"], 9.5, True)
        before = [g for g in c.got if g[0] < 6.0]
        check(any(g[0] > 5.5 for g in before), f"the unplugged pad's keep-alive kept the Cemu-like client asking past 5 s ({len(before)} packets before 6 s)")
        check(all(g[1] == 0 and not g[2] for g in before), "...as a disconnected slot, nothing pressed")
        pressed = [g for g in c.got if g[2]]
        check(bool(pressed) and pressed[0][0] < 7.5, f"the client got port 1's A once it was plugged in (first at {pressed[0][0]:.2f} s)" if pressed
              else "the client got port 1's A once it was plugged in (never)")
        check(any(e.get("ev") == "dsu_stream" and e.get("pad") == 1 for e in ev), "the log says when pad 1 began streaming (ev dsu_stream)")
        check(not any(e.get("ev") == "dsu_client_gone" for e in ev), "the client never timed out")
        check(not any(e.get("ev") == "dsu_unread" for e in ev) and "WARNING" not in err, "no warning while the client reads pad 1")
        _, ev, err = run_router(router, tmp, "none", base, ["--expect-dsu", "1"], 8.5, False)
        warn = [e for e in ev if e.get("ev") == "dsu_unread"]
        check(len(warn) == 1 and warn[0]["pad"] == 1 and warn[0]["t"] > 6.5, f"no DSU client and pad 1 pressed: one warning in the log ({warn})")
        check("WARNING: pad 1 is pressed but the emulator isn't reading it" in err, "...and on stderr")
        _, ev, err = run_router(router, tmp, "noexpect", base, [], 8.0, False)
        check(not any(e.get("ev") == "dsu_unread" for e in ev), "without --expect-dsu no warning")
    if FAILS:
        print(f"test_padrouter_dsu: {len(FAILS)} failed")
        return 1
    print("test_padrouter_dsu: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
