#!/usr/bin/env python3
"""test_ticklock.py: the verify sessions' tick lock (ctest tools_ticklock), headless, no game images, no emulator.

tools/padrouter fixes the pads of each match tick once for both sides (docs/PLAYTEST.md §10): the first side to ask
for tick k samples what the router routes, the other side gets that row when it reaches k. Here two stand-ins for the
sides (tools/padrouter/padlock_client.c, built on the real client engine/frontend/padlock.c) play a match each on their
own clocks against the router's --fake pad, which a script changes at awkward sub-frame times (1-40 ms apart, never on
the sides' tick boundaries), and every line they log is compared with the router's own table (router.jsonl):

  1. mirror, 60 Hz against 57 Hz, the slower side starting 1.5 s late: both sides consume the table, tick for tick,
     identical pads for identical ticks; the sides start together (the faster waits for the slower at tick 0) and stay
     within a few ticks (the faster is paced down to the slower); modes switched mid-match (emu, engine, mirror) give
     each side its routed pad or the neutral one; the L+R+Z chord with a D-pad key reads neutral on both sides.
  2. engine mode, our app's way of asking (once per frame, a held tick skipped) against a probe's (blocking): the same.
  3. a 250 ms hitch of one side: the other waits for it (a hold), nothing is lost.
  4. a 1.2 s hitch: the lock is lost (the router says so), both sides finish, the late side plays on live pads.
  5. two matches in a row: a new epoch each, both consumed from the table.
  6. the router dies in mid-match: the sides notice within 1.3 s, play on (live) and take the router up again when it
     returns; nothing hangs.
  7. no side expected (--lock-expect none): a lone side's ticks come at once; --no-lock: every row is flagged live.

Prints the leader's round trip and the follower's row age (the lock's added latency). Own router ports from
$TEST_ROUTER_PORT (default 27900, 4 per case). Never touches the adapter (a --fake router) or an emulator.

    tools/test_ticklock.py [PADROUTER [PADLOCK_CLIENT]]
"""
import json
import os
import random
import re
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time

from ticklock_report import parse_log, rows_of, table_side  # noqa: E402 (tools/ticklock_report.py: the same parsing the session report uses)

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BUILD_DIRS = ("build-fe", "build")
FAILS = []
KEEP = False
BUTTONS = ["A", "B", "X", "Y", "Z", "L", "R", "START", "UP", "DOWN", "LEFT", "RIGHT"]


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)
    return cond


def find_tool(name, given):
    if given and os.path.isfile(given):
        return given
    for d in BUILD_DIRS:
        p = os.path.join(ROOT, d, name)
        if os.path.isfile(p):
            return p
    sys.exit(f"no {name} (build it: cmake --build build-fe --target {name})")


# ------------------------------------------------------------------------------------------------ the router

def fake_script(path, seed, seconds, chord=None, buttons=None):
    """Port 1 and 2 change at random times 1-40 ms apart (so most changes fall between two ticks, whatever the clock)."""
    rnd = random.Random(seed)
    lines = ["0 1 - 0 0", "0 2 - 0 0"]
    t = 150.0
    while t < seconds * 1000:
        t += rnd.uniform(1.0, 40.0)
        if chord and chord[0] - 150 <= t <= chord[1] + 150:
            continue
        port = rnd.choice((1, 1, 2))
        names = rnd.sample(buttons or BUTTONS, rnd.choice((0, 0, 1, 1, 2)))
        if {"L", "R", "Z"} <= set(names):
            names.remove("Z")
        # (no D-pad key / face button held with L, R and Z: that is the router's combo, which has its own segment)
        b = "+".join(names) or "-"
        sx, sy, cx, cy = (rnd.randint(-80, 80) for _ in range(4))
        l, r = rnd.randint(0, 255), rnd.randint(0, 255)
        lines.append(f"{t:.0f} {port} {b} {sx} {sy} {cx} {cy} {l} {r}")
    if chord:   # the router chord with LEFT (a marker after 0.5 s): the port reads neutral from the first report on
        lines.append(f"{chord[0]} 1 L+R+Z+LEFT 0 0 0 0 255 255")
        lines.append(f"{chord[1]} 1 - 0 0")
    lines.sort(key=lambda s: float(s.split()[0]))
    with open(path, "w") as f:
        f.write("\n".join(lines) + "\n")


class Router:
    def __init__(self, exe, tmp, base, fake, mode="mirror", extra=()):
        self.exe, self.tmp, self.base = exe, tmp, base
        self.log = os.path.join(tmp, "router.jsonl")
        self.args = [exe, "--fake", fake, "--mode", mode, "--log", self.log, "--dsu-port", str(base), "--client-port", str(base + 1),
                     "--control-port", str(base + 2)] + list(extra)
        self.proc = None

    def start(self):
        env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0")
        self.err = open(os.path.join(self.tmp, "router.err"), "a")
        self.proc = subprocess.Popen(self.args, stdout=self.err, stderr=subprocess.STDOUT, env=env, start_new_session=True)
        for _ in range(100):
            if self.cmd("status", 0.2).startswith("ok"):
                return self
            time.sleep(0.05)
        sys.exit("the router did not start: " + open(os.path.join(self.tmp, "router.err")).read())

    def cmd(self, text, timeout=1.0):
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.settimeout(timeout)
        try:
            s.sendto(text.encode(), ("127.0.0.1", self.base + 2))
            return s.recvfrom(1024)[0].decode()
        except OSError:
            return ""
        finally:
            s.close()

    def kill(self):   # (only this router, by its exact pid)
        if self.proc and self.proc.poll() is None:
            self.proc.kill()
            self.proc.wait()

    def stop(self):
        if self.proc and self.proc.poll() is None:
            self.cmd("quit")
            try:
                self.proc.wait(5)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait()
        self.err.close()

    def events(self):
        out = []
        for line in open(self.log):
            try:
                out.append(json.loads(line))
            except ValueError:
                pass
        return out


# ------------------------------------------------------------------------------------------------ the sides

def client(exe, base, role, log, hz=60.0, start_ms=0, ticks=600, async_=False, stall=None, matches=1):
    cmd = [exe, "--port", str(base + 1), "--role", role, "--hz", str(hz), "--start-ms", str(start_ms), "--ticks", str(ticks),
           "--log", log, "--matches", str(matches)]
    if async_:
        cmd.append("--async")
    if stall:
        cmd += ["--stall-tick", str(stall[0]), "--stall-ms", str(stall[1])]
    return subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, start_new_session=True)


def finish(procs, timeout):
    outs = []
    for p in procs:
        try:
            out, _ = p.communicate(timeout=timeout)
        except subprocess.TimeoutExpired:
            p.kill()
            out, _ = p.communicate()
            out += "\n(killed: still running after %ss)" % timeout
        outs.append(out.strip())
    return outs


def compare(name, ev_rows, log, side, allow_stale=0):
    """Every line of one side's log equals the router's table row for (epoch, tick), for the side's routed pads."""
    bad = stale = missing = 0
    first = None
    for l in log:
        row = ev_rows.get((l["e"], l["k"]))
        if row is None:
            missing += 1
            continue
        if l["how"] == "STALE":
            stale += 1   # (live pads, not the table's: allowed only where the case says so)
            continue
        if l["how"] == "LIVE":
            continue
        if l["pads"] != table_side(row, side):
            bad += 1
            first = first or (l["e"], l["k"], l["pads"], table_side(row, side))
    check(bad == 0 and missing == 0, f"{name}: the {side} consumed the router's table on every tick ({len(log)} ticks, {bad} differ, {missing} not in the table"
          + (f"; first: {first}" if first else "") + ")")
    check(stale <= allow_stale, f"{name}: the {side} got at most {allow_stale} live (stale) rows ({stale})")


def same_tick_identical(name, a, b):
    """Mirror mode: the same pads for the same tick on both sides."""
    bk = {(l["e"], l["k"]): l for l in b}
    n = diff = 0
    for l in a:
        o = bk.get((l["e"], l["k"]))
        if o is None or "STALE" in (l["how"], o["how"]):
            continue
        n += 1
        diff += l["pads"] != o["pads"]
    check(n > 0 and diff == 0, f"{name}: identical pads for identical ticks on both sides ({n} ticks, {diff} differ)")


def span(log):
    return log[-1]["t"] - log[0]["t"] if len(log) > 1 else 0.0


def summary(label, out):
    print(f"     {label}: {out.splitlines()[-1] if out else '(no output)'}")


# ------------------------------------------------------------------------------------------------ the cases

def case_mirror_drift(rt, cl, tmp, base, lat):
    d = os.path.join(tmp, "mirror")
    os.makedirs(d)
    fake = os.path.join(d, "fake.txt")
    chord = (2000, 2900)
    fake_script(fake, 1, 15, chord)
    r = Router(rt, d, base, fake, "mirror", ["--lock-expect", "engine,emu"]).start()
    n = 800
    eng = client(cl, base, "engine", os.path.join(d, "eng.log"), hz=60.0, ticks=n)
    emu = client(cl, base, "emu", os.path.join(d, "emu.log"), hz=57.0, start_ms=1500, ticks=n)
    # modes switched mid-match, by the control port (the table records each row's mode)
    time.sleep(4.5)
    r.cmd("switch emu")
    time.sleep(3.0)
    r.cmd("switch engine")
    time.sleep(3.0)
    r.cmd("switch mirror")
    outs = finish([eng, emu], 60)
    stats = r.cmd("lock")
    r.stop()
    summary("engine", outs[0])
    summary("emu", outs[1])
    ev = r.events()
    rows = rows_of(ev)
    le, lm = parse_log(os.path.join(d, "eng.log")), parse_log(os.path.join(d, "emu.log"))
    check(len(le) == n and len(lm) == n, f"mirror: both sides took all {n} ticks ({len(le)}, {len(lm)})")
    compare("mirror", rows, le, "engine")
    compare("mirror", rows, lm, "emu")
    # identical where both sides are live (mirror mode); neutral for the side that is not live in the single-side modes
    mir = {k: v for k, v in rows.items() if v["mode"] == "mirror"}
    check(len(mir) > 100, f"mirror: a good share of the ticks were in mirror mode ({len(mir)} rows)")
    same_tick_identical("mirror", [l for l in le if (l["e"], l["k"]) in mir], [l for l in lm if (l["e"], l["k"]) in mir])
    modes = {v["mode"] for v in rows.values()}
    check({"mirror", "emu", "engine"} <= modes, f"mirror: the table recorded the mode switches ({sorted(modes)})")
    for v in rows.values():
        if v["mode"] in ("emu", "engine"):
            dead = "engine" if v["mode"] == "emu" else "emu"
            if any(p not in (None, [0, 0, 0, 0, 0, 0, 0]) for p in v[dead]):
                check(False, f"mirror: the side that is not live reads neutral (tick {v['k']}, {dead}: {v[dead]})")
                break
    else:
        check(True, "mirror: the side that is not live reads neutral in the single-side modes")
    # the chord + LEFT: neutral on both sides while held (masking), the marker after 0.5 s
    chord_rows = [v for v in rows.values() if chord[0] / 1000 + 0.1 <= v["t"] <= chord[1] / 1000 - 0.1 and v["mode"] == "mirror"]
    neutral = all(p in (None, [0, 0, 0, 0, 0, 0, 0]) for v in chord_rows for p in (v["engine"][0], v["emu"][0]))
    check(chord_rows and neutral, f"mirror: the chord + a D-pad key reads neutral on both sides ({len(chord_rows)} ticks)")
    check(any(e.get("ev") == "marker" for e in ev), "mirror: the chord's marker was logged")
    # start together and stay together: the faster side is paced down to the slower
    t0e, t0m = le[0]["t"], lm[0]["t"]
    check(abs(t0e - t0m) < 0.05, f"mirror: the sides' first ticks are together although one started 1.5 s late ({abs(t0e - t0m) * 1000:.1f} ms apart)")
    be, bm = {l["k"]: l["t"] for l in le}, {l["k"]: l["t"] for l in lm}
    lags = sorted(abs(be[k] - bm[k]) for k in be if k in bm)
    lag = lags[int(len(lags) * 0.95)]
    check(lag < 3 / 57.0, f"mirror: the sides stay within a few ticks of each other (95% within {lag * 1000:.1f} ms = {lag * 57:.1f} ticks) although they run 60 and 57 Hz")
    rate = (len(le) - 1) / span(le)
    check(56.0 < rate < 58.5, f"mirror: the faster side was paced to the slower's rate ({rate:.2f} ticks/s for a 60 Hz side)")
    check("timeouts=0" in stats and len(re.findall(r"stale=[0-3] ", stats)) == 2, f"mirror: no hold timed out, next to nothing stale ({stats})")
    m = re.findall(r"engine\[asks=(\d+) lead=(\d+) follow=(\d+)", stats)
    check(m and int(m[0][2]) > 0, f"mirror: the engine followed on some ticks and led on others ({m})")
    # the lock's added latency: a leader's answer (the ticks the router did not hold: a hold is the pacing, the side waiting
    # for the slower one, not delay), and the age of a follower's row (how long ago the leader's pad was fixed)
    allr = le + lm
    lead_rtt = sorted(l["rtt"] for l in allr if l["how"] == "FIRST" and l["rtt"] < 3000)
    foll = sorted(l["age"] for l in allr if l["how"] == "FOLLOW" and l["age"] < 300000)
    lat["rtt_p50_us"], lat["rtt_p99_us"] = lead_rtt[len(lead_rtt) // 2], lead_rtt[int(len(lead_rtt) * 0.99)]
    lat["follow_p50_us"], lat["follow_p95_us"], lat["follow_avg_us"] = foll[len(foll) // 2], foll[int(len(foll) * 0.95)], sum(foll) / len(foll)
    check(lat["follow_p95_us"] < 8000, f"mirror: the follower's row is at most {lat['follow_p95_us'] / 1000:.1f} ms old (95%; the sides run in step, lead 0)")
    check(lat["rtt_p99_us"] < 3000, f"mirror: a leader's answer takes {lat['rtt_p50_us']:.0f} us (99%: {lat['rtt_p99_us']:.0f} us)")


def case_engine_async(rt, cl, tmp, base, lat):
    d = os.path.join(tmp, "async")
    os.makedirs(d)
    fake = os.path.join(d, "fake.txt")
    fake_script(fake, 2, 10)
    r = Router(rt, d, base, fake, "engine", ["--lock-expect", "engine,emu"]).start()
    n = 500
    eng = client(cl, base, "engine", os.path.join(d, "eng.log"), hz=60.0, start_ms=800, ticks=n, async_=True)
    emu = client(cl, base, "emu", os.path.join(d, "emu.log"), hz=60.5, ticks=n)
    outs = finish([eng, emu], 60)
    r.stop()
    summary("engine (async, as the app asks)", outs[0])
    summary("emu (blocking, as a probe asks)", outs[1])
    rows = rows_of(r.events())
    le, lm = parse_log(os.path.join(d, "eng.log")), parse_log(os.path.join(d, "emu.log"))
    check(len(le) == n and len(lm) == n, f"async: both sides took all {n} ticks ({len(le)}, {len(lm)})")
    compare("async", rows, le, "engine")
    compare("async", rows, lm, "emu")
    check(all(p in ("-", "0,0,0,0,0,0,0") for l in lm for p in l["pads"]), "async: the emulator side (not live) got neutral pads on every tick")
    check(any(p not in ("-", "0,0,0,0,0,0,0") for l in le for p in l["pads"]), "async: the engine side got the pad")
    check(abs(le[0]["t"] - lm[0]["t"]) < 0.05, f"async: the sides' first ticks are together ({abs(le[0]['t'] - lm[0]['t']) * 1000:.1f} ms apart)")


def case_stall(rt, cl, tmp, base, name, ms, expect_lost):
    d = os.path.join(tmp, name)
    os.makedirs(d)
    fake = os.path.join(d, "fake.txt")
    fake_script(fake, 3, 12)
    r = Router(rt, d, base, fake, "mirror", ["--lock-expect", "engine,emu"]).start()
    n = 420
    eng = client(cl, base, "engine", os.path.join(d, "eng.log"), hz=60.0, ticks=n)
    emu = client(cl, base, "emu", os.path.join(d, "emu.log"), hz=60.0, ticks=n, stall=(150, ms))
    outs = finish([eng, emu], 60)
    stats = r.cmd("lock")
    r.stop()
    ev = r.events()
    rows = rows_of(ev)
    le, lm = parse_log(os.path.join(d, "eng.log")), parse_log(os.path.join(d, "emu.log"))
    check(len(le) == n and len(lm) == n, f"{name}: both sides took all {n} ticks despite a {ms} ms hitch ({len(le)}, {len(lm)})")
    lost = any(e.get("ev") == "lockhold_timeout" for e in ev)
    stale = sum(1 for l in lm if l["how"] == "STALE")
    if expect_lost:
        check(lost, f"{name}: a hitch past the hold limit loses the lock, and the router says so")
        check(stale > 0, f"{name}: the late side plays on live pads where the table's are stale ({stale} ticks)")
        # the side that was not stalled is held at most the hold limit
        be = {l["k"]: l["t"] for l in le}
        gap = max((be[k + 1] - be[k] for k in range(n - 1) if k + 1 in be), default=0)
        check(gap < 0.6, f"{name}: the side that waited waited at most the hold limit ({gap * 1000:.0f} ms)")
        compare(name, rows, le, "engine")
        compare(name, rows, lm, "emu", allow_stale=n)
    else:
        check(not lost, f"{name}: a hitch inside the hold limit keeps the lock")
        compare(name, rows, le, "engine")
        compare(name, rows, lm, "emu", allow_stale=6)   # (the rows fixed just before the hitch are as old as it)
        be = {l["k"]: l["t"] for l in le}
        gap = max((be[k + 1] - be[k] for k in range(n - 1) if k + 1 in be), default=0)
        check(gap > ms / 1000 * 0.5, f"{name}: the other side waited for the hitch ({gap * 1000:.0f} ms between two ticks)")
        same_tick_identical(name, [l for l in le], [l for l in lm])
    return stats


def case_matches(rt, cl, tmp, base):
    d = os.path.join(tmp, "matches")
    os.makedirs(d)
    fake = os.path.join(d, "fake.txt")
    fake_script(fake, 4, 8)
    r = Router(rt, d, base, fake, "mirror", ["--lock-expect", "engine,emu"]).start()
    n = 150
    eng = client(cl, base, "engine", os.path.join(d, "eng.log"), hz=60.0, ticks=n, matches=2)
    emu = client(cl, base, "emu", os.path.join(d, "emu.log"), hz=58.0, ticks=n, matches=2)
    finish([eng, emu], 60)
    r.stop()
    rows = rows_of(r.events())
    le, lm = parse_log(os.path.join(d, "eng.log")), parse_log(os.path.join(d, "emu.log"))
    check(len(le) == 2 * n and len(lm) == 2 * n, f"matches: two matches of {n} ticks on both sides ({len(le)}, {len(lm)})")
    check({e for e, _ in rows} == {1, 2}, f"matches: a table epoch per match ({sorted({e for e, _ in rows})})")
    compare("matches", rows, le, "engine")
    compare("matches", rows, lm, "emu", allow_stale=3)
    same_tick_identical("matches", le, lm)


def case_router_dies(rt, cl, tmp, base):
    d = os.path.join(tmp, "dies")
    os.makedirs(d)
    fake = os.path.join(d, "fake.txt")
    fake_script(fake, 5, 14)
    r = Router(rt, d, base, fake, "mirror", ["--lock-expect", "engine,emu"]).start()
    n = 540
    eng = client(cl, base, "engine", os.path.join(d, "eng.log"), hz=60.0, ticks=n)
    emu = client(cl, base, "emu", os.path.join(d, "emu.log"), hz=60.0, ticks=n)
    time.sleep(2.0)
    t_kill = time.monotonic()
    r.kill()
    time.sleep(3.5)
    r2 = Router(rt, d, base, fake, "mirror", ["--lock-expect", "none"]).start()   # a router back (same ports)
    t_back = time.monotonic()
    outs = finish([eng, emu], 60)
    r2.stop()
    le, lm = parse_log(os.path.join(d, "eng.log")), parse_log(os.path.join(d, "emu.log"))
    for name, log in (("engine", le), ("emu", lm)):
        check(len(log) == n, f"router dies: the {name} still took all {n} ticks, nothing hung ({len(log)})")
        hows = [l["how"] for l in log]
        first_live = hows.index("LIVE") if "LIVE" in hows else None
        check(first_live is not None, f"router dies: the {name} noticed (live ticks: {hows.count('LIVE')})")
        if first_live is not None:
            lag = log[first_live]["t"] - log[first_live - 1]["t"]
            check(lag < 1.4, f"router dies: the {name} gave up on the router within 1.4 s ({lag:.2f} s)")
        back = [l for l in log[first_live or 0:] if l["how"] in ("FIRST", "FOLLOW")]
        check(bool(back), f"router dies: the {name} took the router up again when it returned ({len(back)} ticks)")


def case_alone_and_off(rt, cl, tmp, base):
    d = os.path.join(tmp, "alone")
    os.makedirs(d)
    fake = os.path.join(d, "fake.txt")
    fake_script(fake, 6, 6)
    r = Router(rt, d, base, fake, "emu", ["--lock-expect", "none"]).start()
    t0 = time.monotonic()
    emu = client(cl, base, "emu", os.path.join(d, "emu.log"), hz=120.0, ticks=240)
    finish([emu], 30)
    took = time.monotonic() - t0
    r.stop()
    log = parse_log(os.path.join(d, "emu.log"))
    check(len(log) == 240 and all(l["how"] == "FIRST" for l in log), "alone: a lone side leads every tick (no side expected, nothing held)")
    check(took < 4.0, f"alone: ...and it ran at its own pace ({took:.1f} s for 240 ticks at 120 Hz)")
    # --no-lock: every row is live, flagged
    d = os.path.join(tmp, "nolock")
    os.makedirs(d)
    fake = os.path.join(d, "fake.txt")
    fake_script(fake, 7, 4)
    r = Router(rt, d, base + 4, fake, "emu", ["--no-lock"]).start()
    emu = client(cl, base + 4, "emu", os.path.join(d, "emu.log"), hz=120.0, ticks=120)
    finish([emu], 30)
    r.stop()
    log = parse_log(os.path.join(d, "emu.log"))
    check(len(log) == 120 and all(l["how"] == "STALE" for l in log), "no-lock: every row is the live pad, flagged")


def main():
    global KEEP
    router = find_tool("padrouter", sys.argv[1] if len(sys.argv) > 1 else None)
    client_exe = find_tool("padlock_client", sys.argv[2] if len(sys.argv) > 2 else None)
    base = int(os.environ.get("TEST_ROUTER_PORT", "27900"))
    os.makedirs("/tmp/smashengine", exist_ok=True)
    tmp = tempfile.mkdtemp(prefix="ticklock_", dir="/tmp/smashengine")
    lat = {}
    try:
        case_mirror_drift(router, client_exe, tmp, base, lat)
        case_engine_async(router, client_exe, tmp, base + 4, lat)
        case_stall(router, client_exe, tmp, base + 8, "stall_short", 250, False)
        case_stall(router, client_exe, tmp, base + 12, "stall_long", 1200, True)
        case_matches(router, client_exe, tmp, base + 16)
        case_router_dies(router, client_exe, tmp, base + 20)
        case_alone_and_off(router, client_exe, tmp, base + 24)
    finally:
        if FAILS:
            KEEP = True
            print(f"logs kept in {tmp}")
        else:
            shutil.rmtree(tmp, ignore_errors=True)
    if lat:
        print(f"latency: the side that asks first (the leader) waits {lat['rtt_p50_us']:.0f} us for its row (median request to answer, 99%: "
              f"{lat['rtt_p99_us']:.0f} us); a follower's row is {lat['follow_avg_us'] / 1000:.2f} ms old on average (median "
              f"{lat['follow_p50_us'] / 1000:.2f}, 95%: {lat['follow_p95_us'] / 1000:.2f} ms)")
    print("tools_ticklock: " + ("FAIL" if FAILS else "all passed"))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
