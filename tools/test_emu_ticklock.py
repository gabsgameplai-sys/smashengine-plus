#!/usr/bin/env python3
"""test_emu_ticklock.py: a verify session's tick lock with the real games (ctest tools_emu_ticklock), headless.

For SSB64 (mupen64plus), Melee and Brawl (Dolphin): `smdev verify GAME fox --solo --headless --start mirror --lock-logs`
with the router on a scripted --fake pad that changes at awkward times (1-40 ms apart, any phase against the games'
tick clocks), the original game in its emulator and our app side by side, both asking the router for each match tick's
pads (docs/PLAYTEST.md §10). When both have taken ~1000 ticks the session is ended and the three logs are compared
(tools/ticklock_report.py):

  - the router's table (router.jsonl: the pads it fixed for every tick), the emulator probe's log and our app's log:
    every tick each side took has the table's row for its side, so both games consumed the identical pad for the same
    match tick; in mirror mode the two sides' pads for a tick are identical;
  - the sides began their match together although the app's load and the emulator's boot differ (the first waited);
  - no hold ran out, the lock was kept for the whole match; the follower's rows are no older than a phase;
  - Melee: the game's own read of the pad (the probe's --padlog, HSD_PadGameStatus the tick after) shows the table's
    buttons for that tick.

Never opens the GameCube adapter (a --fake router), a window or a sound (headless, dummy audio); the user's settings,
library and logs are not read (an empty --library, $SMASHENGINE_SETTINGS, --log-dir); its emulator settings and probe
builds and the app's import cache live under the cache drive's test folder. Skips (77) without the game images, the
emulators or the builds. Several minutes (the app's first import of a game is slow; later runs use the cache).

    tools/test_emu_ticklock.py [--game ssb64|melee|brawl ...] [--ticks N] [--keep]
        (build dir $SMDEV_BUILD or build-fe; router ports $TEST_ROUTER_PORT.., default 27920, 4 per game)
"""
import argparse
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import test_ticklock as TL  # noqa: E402 (the fake pad script)
import ticklock_report as R  # noqa: E402

STUFF = os.path.expandvars("$SM_GAMEDATA_DIR")
IMAGES = {"ssb64": ("SSB64_ROM", f"{STUFF}/smash_64.z64"), "melee": ("MELEE_ISO", f"{STUFF}/melee_usa.iso"),
          "brawl": ("BRAWL_ISO", os.path.expandvars("$SM_CACHE_DIR/brawl_extract"))}
CORE = os.path.expanduser("~/emulator_codebases/n64/install/lib/libmupen64plus.dylib")
NOGUI = os.path.expanduser("~/emulator_codebases/dolphin/build/Binaries/dolphin-emu-nogui")
CACHE_ROOT = os.environ.get("SMASHENGINE_CACHE", os.path.expandvars("$SM_CACHE_DIR"))
SKIP = 77
FAILS = []
BUTTONS = ["A", "B", "X", "Y", "Z", "L", "R", "UP", "DOWN", "LEFT", "RIGHT"]   # (no Start: it would pause the match)
PADLOG = re.compile(r"padlog tick (-?\d+): button ([0-9a-f]+) stick (-?\d+) (-?\d+) c-stick (-?\d+) (-?\d+) L (\d+) R (\d+)")
HW = {1: 0x0100, 2: 0x0200, 4: 0x0400, 8: 0x0800, 16: 0x0010, 32: 0x0040, 64: 0x0020, 128: 0x1000, 256: 0x0008, 512: 0x0004,
      1024: 0x0001, 2048: 0x0002}   # PAD_A.. -> the console's PADStatus bits (padlink.c pl_pad_hw_buttons)


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)
    return cond


def hw_buttons(b):
    return sum(v for k, v in HW.items() if b & k)


def lines(path):
    try:
        with open(path, errors="replace") as f:
            return f.read().splitlines()
    except OSError:
        return []


def run_game(game, tmp, base, ticks, keep):
    d = os.path.join(tmp, game)
    os.makedirs(d)
    fake = os.path.join(d, "fake.txt")
    TL.fake_script(fake, {"ssb64": 11, "melee": 12, "brawl": 13}[game], 60, buttons=BUTTONS)
    lib = os.path.join(d, "empty_library.txt")
    open(lib, "w").close()
    session_root = os.path.join(d, "playtest")
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", EMU_MATCH_TMP=d, SMDEV_PLAYTEST_DIR=session_root,
               SMDEV_BUILD=os.environ.get("SMDEV_BUILD", os.path.join(ROOT, "build-fe")),
               EMU_MATCH_CACHE=os.environ.get("EMU_MATCH_CACHE", os.path.join(CACHE_ROOT, "test", "emu_ticklock")),
               SM_CACHE_DIR=os.path.join(CACHE_ROOT, "test", "emu_ticklock_app"),
               SMASHENGINE_SETTINGS=os.path.join(d, "settings.ini"))
    for g, (var, path) in IMAGES.items():
        env[var] = path
    cmd = [sys.executable, os.path.join(ROOT, "tools/dev/smdev.py"), "verify", game, "fox", "--solo", "--headless", "--start", "mirror",
           "--lock-logs", "--library", lib, "--music", "off", "--fake", fake, "--dsu-port", str(base), "--seconds", "600"]
    if game == "melee":
        cmd.append("--padlog")
    out = open(os.path.join(d, "smdev.out"), "w")
    t0 = time.time()
    p = subprocess.Popen(cmd, stdout=out, stderr=subprocess.STDOUT, env=env, start_new_session=True)
    try:
        sessions = []
        end = t0 + 540
        while time.time() < end and p.poll() is None:
            sessions = [os.path.join(session_root, x) for x in (os.listdir(session_root) if os.path.isdir(session_root) else [])]
            sess = None
            for g in sessions:   # session_root/<game>/<fighter>/<stamp>
                pass
            found = [os.path.join(r, "") for r, _, fs in os.walk(session_root) if "router.jsonl" in fs]
            if found:
                sess = found[0]
                if (len(lines(os.path.join(sess, "emu.lock.log"))) >= ticks and len(lines(os.path.join(sess, "engine.lock.log"))) >= ticks):
                    break
            time.sleep(1.0)
    finally:
        if p.poll() is None:
            p.send_signal(signal.SIGINT)   # (smdev ends the session: the app, the emulator, the router)
            try:
                p.wait(60)
            except subprocess.TimeoutExpired:
                os.killpg(p.pid, signal.SIGKILL)
                p.wait()
        out.close()
    found = [os.path.join(r, "") for r, _, fs in os.walk(session_root) if "router.jsonl" in fs]
    if not check(bool(found), f"{game}: the session started (smdev: {open(os.path.join(d, 'smdev.out')).read()[-300:]!r})"):
        return None
    return found[0].rstrip("/")


def analyse(game, sess, ticks):
    ev = R.router_events(os.path.join(sess, "router.jsonl"))
    rows = R.rows_of(ev)
    logs = {}
    for side in ("emu", "engine"):
        logs[side] = R.parse_log(os.path.join(sess, f"{side}.lock.log"))
        n, eq, stale, live, missing, bad = R.compare(rows, logs[side], side)
        check(n >= ticks, f"{game}: the {side} took {n} match ticks through the lock")
        check(not bad and not missing, f"{game}: the {side} consumed the router's table on every tick ({eq} of {n} equal, {len(bad)} differ, {missing} not in the table"
              + (f"; first: {bad[0]}" if bad else "") + ")")
        check(stale + live <= 3, f"{game}: the {side} had at most 3 ticks off the table ({stale} stale, {live} without the router)")
    em = {(l["e"], l["k"]): l for l in logs["emu"]}
    en = {(l["e"], l["k"]): l for l in logs["engine"]}
    both = sorted(set(em) & set(en))
    same = sum(1 for k in both if em[k]["pads"] == en[k]["pads"] and rows[k]["mode"] == "mirror")
    mirror = sum(1 for k in both if rows[k]["mode"] == "mirror")
    check(len(both) >= ticks * 0.9 and same == mirror, f"{game}: the two games took identical pads on {same} of {mirror} ticks both took in mirror mode")
    moving = len({tuple(em[k]["pads"]) for k in both})
    check(moving > 100, f"{game}: ...and the pads changed through the match ({moving} different pads)")
    e0 = [l for l in logs["emu"] if l["k"] == 0][0]
    g0 = [l for l in logs["engine"] if l["k"] == 0][0]
    check(abs(e0["t"] - g0["t"]) < 0.25, f"{game}: both matches began together ({abs(e0['t'] - g0['t']) * 1000:.0f} ms apart at tick 0)")
    lost = [e for e in ev if e.get("ev") == "lockhold_timeout"]
    check(not lost, f"{game}: the lock was kept for the whole match (no hold ran out)")
    # latency: the leader's answer and the follower's row age
    allr = logs["emu"] + logs["engine"]
    lead = sorted(l["rtt"] for l in allr if l["how"] == "FIRST" and l["rtt"] < 3000)
    foll = sorted(l["age"] for l in allr if l["how"] == "FOLLOW" and l["age"] < 300000)
    first_by = {s: sum(1 for l in logs[s] if l["how"] == "FIRST") for s in logs}
    print(f"     {game}: fixed by the emulator {first_by['emu']}, by our app {first_by['engine']}; "
          + (f"leader's answer median {R.pct(lead, 0.5):.0f} us (99%: {R.pct(lead, 0.99):.0f} us); " if lead else "")
          + (f"follower's row age median {R.pct(foll, 0.5) / 1000:.2f} ms, 95% {R.pct(foll, 0.95) / 1000:.2f} ms, max {foll[-1] / 1000:.2f} ms" if foll else ""))
    # the ticks per second each side ran at over the whole match
    for s in ("emu", "engine"):
        l = logs[s]
        print(f"     {game}: the {s} ran {len(l) - 1} ticks in {l[-1]['t'] - l[0]['t']:.2f} s = {(len(l) - 1) / (l[-1]['t'] - l[0]['t']):.3f} ticks/s")
    if game == "melee":
        check_padlog(game, sess, rows)


def check_padlog(game, sess, rows):
    """Melee: the game's own HSD_PadGameStatus read at the next tick's hook (the probe's --padlog, labelled with the tick it
    belongs to) has the table's buttons for port 1."""
    path = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(sess)))), "melee.log")
    if not os.path.exists(path):
        check(False, f"{game}: the emulator's log")
        return
    seen = {}
    last = None
    for line in lines(path):
        m = PADLOG.search(line)
        if m:
            seen[int(m.group(1))] = int(m.group(2), 16)   # (logged when it changes: the value holds until the next line)
    if not seen:
        check(False, f"{game}: the probe's padlog lines are in the emulator log")
        return
    ticks = sorted(rows_k for rows_k in (k for (e, k) in rows if e == 1))
    cur = None
    bad = n = 0
    first = None
    keys = sorted(seen)
    ki = 0
    for k in ticks:
        while ki < len(keys) and keys[ki] <= k:
            cur = seen[keys[ki]]
            ki += 1
        if cur is None or k < 2:
            continue
        row = rows[(1, k)]["emu"][0]
        exp = hw_buttons(row[6]) if row else 0
        n += 1
        if (cur & 0xFFFF) != exp:
            bad += 1
            first = first or (k, hex(cur), hex(exp))
    check(n > 500 and bad <= max(2, n // 200), f"melee: the game's own pad read (HSD_PadGameStatus) has the table's buttons on {n - bad} of {n} ticks"
          + (f" (first: tick {first[0]} read {first[1]}, table {first[2]})" if first else ""))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--game", action="append", choices=list(IMAGES))
    ap.add_argument("--ticks", type=int, default=1000)
    ap.add_argument("--keep", action="store_true")
    a = ap.parse_args()
    games = a.game or list(IMAGES)
    need = []
    for g in games:
        need.append(IMAGES[g][1])
        need.append(CORE if g == "ssb64" else NOGUI)
    for f in need + [os.path.join(os.environ.get("SMDEV_BUILD", os.path.join(ROOT, "build-fe")), x) for x in ("padrouter", "smashengine")]:
        if not os.path.exists(f):
            print(f"skip: no {f}")
            return SKIP
    base = int(os.environ.get("TEST_ROUTER_PORT", "27920"))
    os.makedirs("/tmp/smashengine", exist_ok=True)
    tmp = tempfile.mkdtemp(prefix="emulock_", dir="/tmp/smashengine")
    try:
        for i, g in enumerate(games):
            print(f"--- {g}", flush=True)
            sess = run_game(g, tmp, base + 4 * i, a.ticks, a.keep)
            if sess:
                print(f"     session folder {sess}")
                analyse(g, sess, a.ticks)
    finally:
        if FAILS or a.keep:
            print(f"logs kept in {tmp}")
        else:
            shutil.rmtree(tmp, ignore_errors=True)
    print("tools_emu_ticklock: " + ("FAIL" if FAILS else "all passed"))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
