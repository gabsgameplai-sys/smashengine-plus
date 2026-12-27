#!/usr/bin/env python3
"""camtl.py: read the Brawl camera probe's sidecar (<trace>.cam.jsonl, BRAWL_PROBE_CAM=1; docs/porting/brawl-facts.md "Camera").

    camtl.py TRACE.cam.jsonl [--rows A-B] [--every N]     one line per tick: eye, target, fovy (degrees), fighters' positions
    camtl.py TRACE.cam.jsonl --tick N                      every decoded field of one tick (camera objects, controller, subjects)

Words are big-endian hex; floats decode as f32. The trace (TRACE.jsonl next to the sidecar) supplies the fighters' positions.
"""
import json, struct, sys, math, os, argparse


def words(h):
    return [int(h[i:i + 8], 16) for i in range(0, len(h), 8)]


def f32(w):
    return struct.unpack(">f", struct.pack(">I", w))[0]


class Row:
    """One tick of the sidecar with accessors by object offset."""
    def __init__(self, d):
        self.tick = d["tick"]
        self.m0 = words(d["m0"])
        self.m1 = words(d["m1"])
        self.mg = words(d["mg"])
        self.ai = words(d["ai"])
        self.cc = words(d["cc"])          # CameraController +0x40..
        self.sj = [words(s[8:]) for s in d["sj"]]
        self.sjaddr = [int(s[:8], 16) for s in d["sj"]]

    @staticmethod
    def _f(ws, off, base=0):
        return f32(ws[(off - base) // 4])

    def cam(self, which=0):
        m = self.m0 if which == 0 else self.m1
        f = lambda o: f32(m[o // 4])
        return dict(eye=(f(0x6c), f(0x70), f(0x74)), at=(f(0x60), f(0x64), f(0x68)), fovy=math.degrees(f(0xd0)),
                    aspect=f(0xe4), near=f(0xdc), far=f(0xe0), dist=f(0xcc), quake=(f(0x9c), f(0xa0), f(0xa4)),
                    rot=(f(0xb4), f(0xb8)), roll=f(0xc8), asp_mul=f(0xd4))

    def aif(self, off):
        return f32(self.ai[off // 4])

    def ccf(self, off):
        return f32(self.cc[(off - 0x40) // 4])

    def ccw(self, off):
        return self.cc[(off - 0x40) // 4]

    def sjf(self, i, off):
        return f32(self.sj[i][off // 4])


def load(path):
    rows = []
    for l in open(path):
        l = l.strip()
        if l:
            rows.append(Row(json.loads(l)))
    return rows


def fighters(trace):
    """tick -> [(x, y)] per port from the trace's rows (best effort: the first two numbers of each fighter's pos)."""
    out = {}
    if not os.path.exists(trace):
        return out
    for l in open(trace):
        try:
            d = json.loads(l)
        except Exception:
            continue
        t = d.get("tick")
        fs = d.get("fighters") or d.get("f")
        if t is None or not fs:
            continue
        ps = []
        for f in fs:
            p = f.get("pos") or f.get("p")
            ps.append((p[0], p[1]) if p else None)
        out[t] = ps
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("sidecar")
    ap.add_argument("--rows")
    ap.add_argument("--every", type=int, default=10)
    ap.add_argument("--tick", type=int)
    ap.add_argument("--fixture", help="FROM-TO: print the camera's inputs (stage block, shown subjects) and the game's pose, one line a tick, for engine/render/tests/brawl_camera.c")
    a = ap.parse_args()
    rows = load(a.sidecar)
    tr = a.sidecar.replace(".cam.jsonl", ".jsonl")
    fp = fighters(tr)
    if a.fixture:
        lo, hi = [int(x) for x in a.fixture.split("-")]
        r0 = next(r for r in rows if r.tick == lo)
        c = r0.ccf
        print("# Brawl match camera fixture (tools/camtl.py --fixture): the game's camera and its inputs per tick (recorded with BRAWL_PROBE_CAM)")
        print("stage", " ".join(f"{c(o):.9g}" for o in (0x148, 0x14c, 0x150, 0x154, 0x158, 0x15c, 0x160, 0x164, 0x94, 0x98, 0x9c, 0xa0, 0xa4, 0xa8, 0xac, 0xb0, 0xb4, 0xb8, 0xbc)))
        for r in rows:
            if r.tick < lo or r.tick > hi:
                continue
            g = r.cam(0)
            subs = []
            for addr, s in zip(r.sjaddr, r.sj):
                if (s[2] >> 16) & 1:
                    subs.append(f"{addr & 0xffff} " + " ".join(f"{f32(s[o // 4]):.9g}" for o in (0x10, 0x14, 0x3c, 0x40, 0x44, 0x48)))
            print(f"t {r.tick} eye {g['eye'][0]:.6f} {g['eye'][1]:.6f} {g['eye'][2]:.6f} at {g['at'][0]:.6f} {g['at'][1]:.6f} {g['at'][2]:.6f} fov {g['fovy']:.6f} n {len(subs)} " + " ".join(subs))
        return
    if a.tick is not None:
        r = next(r for r in rows if r.tick == a.tick)
        for w in (0, 1):
            print("cam", w, r.cam(w))
        print("mg", [round(f32(x), 5) for x in r.mg])
        print("ai", " ".join(f"{4*i:03x}={f32(x):.5g}" if (x >> 23) & 255 not in (0, 255) or x == 0 else f"{4*i:03x}=#{x:x}" for i, x in enumerate(r.ai)))
        print("cc", " ".join(f"{0x40+4*i:03x}={f32(x):.5g}" if (x >> 23) & 255 not in (0, 255) or x == 0 else f"{0x40+4*i:03x}=#{x:x}" for i, x in enumerate(r.cc)))
        for i, s in enumerate(r.sj):
            print("sj", i, hex(r.sjaddr[i]), " ".join(f"{4*k:02x}={f32(x):.5g}" if (x >> 23) & 255 not in (0, 255) or x == 0 else f"{4*k:02x}=#{x:x}" for k, x in enumerate(s)))
        return
    lo, hi = 0, 10 ** 9
    if a.rows:
        lo, hi = [int(x) for x in a.rows.split("-")]
    for r in rows:
        if r.tick < lo or r.tick > hi or r.tick % a.every:
            continue
        c = r.cam(0)
        fs = fp.get(r.tick) or fp.get(r.tick + 1) or []
        print(f"t{r.tick:5d} eye {c['eye'][0]:8.2f} {c['eye'][1]:8.2f} {c['eye'][2]:8.2f} at {c['at'][0]:8.2f} {c['at'][1]:8.2f} {c['at'][2]:6.2f} fov {c['fovy']:6.3f}"
              + "  " + " ".join(f"({p[0]:.1f},{p[1]:.1f})" for p in fs if p))


if __name__ == "__main__":
    main()
