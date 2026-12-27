#!/usr/bin/env python3
"""Client for the Cemu probe's research server (devserver.c, probe arg dev=<port>).

The server exists only while a Cemu started by `run_probe.py --dev PORT` runs; that run holds the one-Cemu lock
(tools/cemulock.py, /tmp/smashengine/cemu.lock.d) until it exits, so close the session (`dev.py quit`) when done.
As a library:  from dev import Dev; d = Dev(); d.r32(0x10000000); d.pad(A); d.step(10)
As a CLI:      dev.py <command...>   sends one raw command and prints the reply
"""
import socket
import struct
import sys

# VPAD button bits (Cemu src/Cafe/OS/libs/vpad/vpad.h)
A, B, X, Y = 0x8000, 0x4000, 0x2000, 0x1000
LEFT, RIGHT, UP, DOWN = 0x0800, 0x0400, 0x0200, 0x0100
ZL, ZR, L, R = 0x0080, 0x0040, 0x0020, 0x0010
PLUS, MINUS, HOME = 0x0008, 0x0004, 0x0002


class Dev:
    def __init__(self, port=7777):
        try:
            self.s = socket.create_connection(("127.0.0.1", port))
        except OSError as e:
            # the server lives only inside a Cemu that run_probe.py --dev launched (and holds the one-Cemu lock for)
            import os
            sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../tools"))
            import cemulock
            held = f"lock held: {cemulock.info()}" if os.path.exists(cemulock.LOCK) else "lock free (no Cemu running)"
            raise ConnectionError(f"no dev server on port {port} ({e}); start one with run_probe.py --dev {port}; {held}") from e
        self.f = self.s.makefile("rw")

    def cmd(self, line, multi=False):
        self.f.write(line + "\n")
        self.f.flush()
        if not multi:
            return self.f.readline().strip()
        out = []
        while True:
            ln = self.f.readline().strip()
            if ln == "end":
                return out
            out.append(ln)

    def read(self, addr, n):
        r = self.cmd(f"r {addr:#x} {n}")
        if r.startswith("err"):
            raise RuntimeError(r)
        return bytes.fromhex(r)

    def write(self, addr, data):
        return self.cmd(f"w {addr:#x} {data.hex()}")

    def r32(self, a): return struct.unpack(">I", self.read(a, 4))[0]
    def rf(self, a): return struct.unpack(">f", self.read(a, 4))[0]
    def w32(self, a, v): return self.write(a, struct.pack(">I", v))
    def wf(self, a, v): return self.write(a, struct.pack(">f", v))

    def dump(self, addr, n, path): return self.cmd(f"dump {addr:#x} {n} {path}")
    def pad(self, hold=0, lx=0.0, ly=0.0, rx=0.0, ry=0.0): return self.cmd(f"pad {hold:x} {lx} {ly} {rx} {ry}")
    def padoff(self): return self.cmd("padoff")
    def hook(self, a, n=64): return self.cmd(f"hook {a:#x} {n}")
    def unhook(self, a): return self.cmd(f"unhook {a:#x}")
    def freeze(self): return self.cmd("freeze")
    def thaw(self): return self.cmd("thaw")
    def step(self, n=1): return self.cmd(f"step {n}")
    def frames(self): return int(self.cmd("frames"))

    def hits(self):
        out = []
        for ln in self.cmd("hits", multi=True):
            d = {}
            for kv in ln.split():
                k, v = kv.split("=")
                d[k] = float(v) if k.startswith("f") else int(v, 16)
            out.append(d)
        return out

    def wait_frames(self, n):
        import time
        start = self.frames()
        while self.frames() < start + n:
            time.sleep(0.005)

    def press(self, hold, frames=4, release=4, lx=0.0, ly=0.0):
        """Hold buttons for some VPAD reads, then release, without freezing the game."""
        self.pad(hold, lx, ly)
        self.wait_frames(frames)
        self.pad(0)
        self.wait_frames(release)

if __name__ == "__main__":
    d = Dev()
    line = " ".join(sys.argv[1:])
    if line.split()[0] == "hits":
        for h in d.cmd("hits", multi=True):
            print(h)
    else:
        print(d.cmd(line))
