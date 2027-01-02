#!/usr/bin/env python3
"""The rollback pacing bench (research/perf/rollback_pacing.md).

Two modes:

  netpace.py summary CSV [CSV ...]
      Summarise $SM_NETPACE_CSV files (one per peer): the match's frame intervals (p50/p95/p99/max), the on-time frames
      that still repeated or skipped a tick (judder), slow frames, time-sync holds, stalls on a peer's input, rollbacks
      (per second, depth histogram), resim time (p50/p99/max per frame) and the input delay.

  netpace.py room [options]
      A local two-peer room on this machine: a host and a joiner, both headless, bots playing a cross-game match, each
      with its own settings, library and log folder under --out, each writing its CSV; then the summary of both.
        --exe PATH           the app (default build-fe/smashengine)
        --out DIR            scratch folder (required)
        --p1 GAME:FIGHTER    the host's pick (default ultimate:mario)
        --p2 GAME:FIGHTER    the joiner's (default melee:fox)
        --latency MS --jitter MS --loss PCT   artificial network, applied on both peers' outgoing datagrams
        --delay N|auto       the room's input delay (default: the app's default, auto)
        --vsync1 HZ --vsync2 HZ   each peer's simulated display (--vsync-sim; default 60 and 59.94)
        --match-ticks N      (default 2400)
        --port N             (default 43501)
        --only host          run the host alone (a remote machine joins: --join - --relay THIS_MACHINE:PORT)
        --env K=V            extra environment for both (repeatable); --env1 / --env2 the host's / the joiner's only
        --args1 "..." --args2 "..."   extra app options for the host / the joiner

Headless runs draw every frame offscreen, so the draw's cost is real; the swap is not (no compositor, no GPU queue),
which --vsync-sim stands in for: each frame waits for the next boundary of its HZ grid.
"""
import csv
import os
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def pct(xs, p):
    if not xs:
        return 0.0
    xs = sorted(xs)
    return xs[min(len(xs) - 1, int(len(xs) * p / 100.0))]


def summarise(path, skip_s=2.0):
    rows = list(csv.DictReader(open(path)))
    m = [r for r in rows if r["where"] == "match"]
    if not m:
        return None
    t0 = float(m[0]["t_ms"])
    m = [r for r in m if float(r["t_ms"]) - t0 >= skip_s * 1000.0]   # (the match's first frames: its loads)
    if len(m) < 10:
        return None
    dt = [float(r["dt_ms"]) for r in m]
    secs = (float(m[-1]["t_ms"]) - float(m[0]["t_ms"])) / 1000.0
    adv = [int(r["adv"]) for r in m]
    def k_of(d):
        k = int(d / 16.6667 + 0.5)
        return k if 1 <= k <= 3 and abs(d - k * 16.6667) < 4.17 else 0
    # a frame whose tick() calls went idle (neither advanced, held nor stalled: the room's gap pause and its countdown, a
    # pause screen) is paused, not judder
    paused = [int(r["calls"]) > int(r["adv"]) + int(r["held"]) + int(r["stalled"]) for r in m]
    ontime = [(k_of(d), a) for d, a, p in zip(dt, adv, paused) if k_of(d) and not p]   # (about k ticks long: should show k new ticks)
    rep = sum(1 for k, a in ontime if a < k)
    skp = sum(1 for k, a in ontime if a > k)
    slow = sum(1 for d in dt if d >= 20.8)
    holds = sum(int(r["held"]) for r in m)
    gives = sum(int(r.get("gives") or 0) for r in m)
    stalls = sum(int(r["stalled"]) for r in m)
    stall_frames = sum(1 for r in m if int(r["stalled"]) > 0)
    rb = sum(int(r["rollbacks"]) for r in m)
    rt = sum(int(r["resim_ticks"]) for r in m)
    depths = {}
    for r in m:
        d = int(r["depth_max"])
        if d:
            depths[d] = depths.get(d, 0) + 1
    resim = [float(r["resim_ms"]) for r in m if int(r["rollbacks"])]
    step = [float(r["step_ms"]) / max(1, int(r["adv"])) for r in m if int(r["adv"])]
    render = [float(r["render_ms"]) for r in m]
    ticks_ms = [float(r["ticks_ms"]) for r in m]
    ahead = [float(r["ahead"]) for r in m]
    ticks = int(m[-1]["tick"]) - int(m[0]["tick"])
    # the tick shown each frame against a perfect 60 Hz clock: how far the picture's game time strays from the wall's
    # (an even cadence keeps it within a tick; holds and catch-ups move it)
    return {
        "frames": len(m), "secs": secs, "fps": len(m) / secs if secs else 0, "speed": ticks / 60.0 / secs if secs else 0,
        "dt_p50": pct(dt, 50), "dt_p95": pct(dt, 95), "dt_p99": pct(dt, 99), "dt_max": max(dt),
        "repeat": rep, "skip": skp, "judder_per_min": (rep + skp) * 60.0 / secs if secs else 0, "slow": slow, "paused": sum(paused),
        "holds": holds, "gives": gives, "stalls": stalls, "stall_frames": stall_frames,
        "rb_per_s": rb / secs if secs else 0, "resim_ticks": rt, "depths": dict(sorted(depths.items())),
        "resim_p50": pct(resim, 50), "resim_p99": pct(resim, 99), "resim_max": max(resim) if resim else 0.0,
        "step_p50": pct(step, 50), "step_p99": pct(step, 99), "render_p50": pct(render, 50), "render_p99": pct(render, 99),
        "ticks_p99": pct(ticks_ms, 99), "ahead_p50": pct(ahead, 50), "ahead_min": min(ahead), "ahead_max": max(ahead),
        "delay": m[-1]["delay"],
    }


def show(name, s):
    if not s:
        print(f"{name}: no match frames")
        return
    print(f"{name}: {s['frames']} frames over {s['secs']:.1f} s ({s['fps']:.1f} fps, game speed {s['speed']:.3f}), delay {s['delay']}")
    print(f"  interval p50 {s['dt_p50']:.2f}  p95 {s['dt_p95']:.2f}  p99 {s['dt_p99']:.2f}  max {s['dt_max']:.1f} ms; slow frames {s['slow']}")
    print(f"  on-time frames repeating a tick {s['repeat']}, skipping one {s['skip']} ({s['judder_per_min']:.1f} a minute); paused frames {s['paused']}")
    print(f"  holds {s['holds']}, ticks given back {s['gives']}, stalls {s['stalls']} (on {s['stall_frames']} frames); ahead p50 {s['ahead_p50']:.2f} "
          f"[{s['ahead_min']:.2f}, {s['ahead_max']:.2f}]")
    print(f"  rollbacks {s['rb_per_s']:.2f}/s, {s['resim_ticks']} ticks resimulated, depths {s['depths']}")
    print(f"  resim per rollback frame p50 {s['resim_p50']:.2f} p99 {s['resim_p99']:.2f} max {s['resim_max']:.2f} ms; "
          f"a new tick p50 {s['step_p50']:.2f} p99 {s['step_p99']:.2f}; ticks p99 {s['ticks_p99']:.2f}; render p50 {s['render_p50']:.2f} "
          f"p99 {s['render_p99']:.2f} ms")


def room(argv):
    o = {"exe": os.path.join(ROOT, "build-fe", "smashengine"), "out": None, "p1": "ultimate:mario", "p2": "melee:fox",
         "latency": "0", "jitter": "0", "loss": "0", "delay": None, "vsync1": "60", "vsync2": "59.94", "match-ticks": "2400",
         "port": "43501", "only": ""}
    env_extra = {"env": {}, "env1": {}, "env2": {}}
    extra = {"args1": [], "args2": []}
    i = 0
    while i < len(argv):
        k = argv[i].lstrip("-")
        if k in env_extra:
            kv = argv[i + 1].split("=", 1)
            env_extra[k][kv[0]] = kv[1]
        elif k in extra:
            extra[k] += argv[i + 1].split()
        else:
            o[k] = argv[i + 1]
        i += 2
    if not o["out"]:
        sys.exit("room: --out DIR")
    os.makedirs(o["out"], exist_ok=True)
    mt = int(o["match-ticks"])
    procs = []
    for who in ("host", "join"):
        if o["only"] and who != o["only"]:
            continue
        d = os.path.join(o["out"], who)
        os.makedirs(os.path.join(d, "logs"), exist_ok=True)
        os.makedirs(os.path.join(d, "settings"), exist_ok=True)
        open(os.path.join(d, "library.txt"), "w").close()
        g, f = o["p1" if who == "host" else "p2"].split(":")
        cmd = [o["exe"], "--library", os.path.join(d, "library.txt"), "--log-dir", os.path.join(d, "logs"), "--no-pads",
               "--headless", "--bot", "--game", g, "--fighter", f, "--rounds", "1", "--match-ticks", str(mt),
               "--vsync-sim", o["vsync1" if who == "host" else "vsync2"], "--quit-at", str(mt + 3000)]
        cmd += ["--sums", os.path.join(d, "sums.txt")]
        if who == "host":
            cmd += ["--host-room", o["port"]]
            if o["delay"]:
                cmd += ["--delay", o["delay"]]
        else:
            cmd += ["--join", "-", "--relay", "127.0.0.1:" + o["port"]]
        cmd += extra["args1" if who == "host" else "args2"]
        for k in ("latency", "jitter", "loss"):
            if o[k] != "0":
                cmd += ["--" + k, o[k]]
        env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0",
                   SMASHENGINE_SETTINGS=os.path.join(d, "settings", "settings.ini"),
                   SM_NETPACE_CSV=os.path.join(d, "netpace.csv"), **env_extra["env"],
                   **env_extra["env1" if who == "host" else "env2"])
        log = open(os.path.join(d, "out.txt"), "w")
        procs.append((who, subprocess.Popen(cmd, env=env, stdout=log, stderr=subprocess.STDOUT), log))
        if who == "host":
            time.sleep(1.5)
    deadline = time.time() + 60 + mt / 60.0 * 2 + 120
    for who, p, log in procs:
        try:
            p.wait(timeout=max(1, deadline - time.time()))
        except subprocess.TimeoutExpired:
            p.kill()
            p.wait()
            print(f"{who}: killed at the deadline")
        log.close()
        print(f"{who}: exit {p.returncode}")
    for who, _, _ in procs:
        show(who, summarise(os.path.join(o["out"], who, "netpace.csv")))
    if o["only"]:
        return
    # the peers' confirmed checksums, tick by tick, and the logs' desync reports
    sums = []
    for who in ("host", "join"):
        p = os.path.join(o["out"], who, "sums.txt")
        sums.append(dict(l.split()[:2] for l in open(p) if len(l.split()) >= 2) if os.path.exists(p) else {})
    common = set(sums[0]) & set(sums[1])
    differ = sorted((int(t) for t in common if sums[0][t] != sums[1][t]))
    desync = [who for who in ("host", "join")
              if any(l.startswith("DESYNC") for l in open(os.path.join(o["out"], who, "out.txt"), errors="replace"))]
    print(f"sums: {len(sums[0])} / {len(sums[1])} confirmed ticks, {len(common)} in common, "
          f"{len(differ)} differ{' (first ' + str(differ[0]) + ')' if differ else ''}; desync reported by: {desync or 'none'}")


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    if sys.argv[1] == "summary":
        for p in sys.argv[2:]:
            show(os.path.basename(os.path.dirname(p)) or p, summarise(p))
    elif sys.argv[1] == "room":
        room(sys.argv[2:])
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
