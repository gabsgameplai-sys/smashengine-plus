#!/usr/bin/env python3
"""test_app_witch_clock.py: Smash 4 Bayonetta's Witch Time on a fighter of another game shows its clock on that fighter (ctest
tools_app_witch_clock; claims sm4sh.bayonetta.witch-time-fx, sm4sh.bayonetta.witch-time-clock-turn, divergence
sm4sh.bayonetta.witch-time-fx-xgame). Headless, nothing audible.

SSB64 Pikachu jumps at Bayonetta and neutral-airs into her Witch Time on SSB64's Meta Crystal (trailer shot 8's script: the app's
--trailer places and $SM_DEMO_SCRIPT pads), with $SM_S4FX_LOG (the Smash 4 presenter's requests, and each status code request's model
as it is drawn) and --trailer-log (the bodies per tick, Pikachu's cross-game slow among them). Checked:
  - Pikachu is slowed for the game's 180 ticks;
  - the clock (WitchTimeClock 0x0338001D) is asked at a world point, under a handle of another body's (S4CODE_H_OTHER), and drawn on
    every tick of the slow but a few, past Bayonetta's own clock's end (30 ticks on: her clock's kill by its kind once took his too),
    and not after it;
  - it stands on his side of her, as far from her as he is (in her units against the log's canonical ones; facing left she once put it
    on her other side);
  - its hand turns once over the slow: the model's frame at the slow's middle is half its frames (61);
  - with the trailer's `param` line lengthening the slow (Bayonetta's vl group 15 column 9) the slow and the clock last that long and
    the hand still turns once.
Skips (77) without the binary or SSB64's and Smash 4's data. About 30 s.

    tools/test_app_witch_clock.py [SMASHENGINE]
"""
import json, os, re, shutil, subprocess, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SKIP = 77
FAILS = []
CLOCK = "0338001D"
H_OTHER = 0x04000000
FRAMES = 61   # EffBayonettaWitchTimeClock's animation
# ticks from GO (tools/trailer/shots/shot8.toml wt_nair, nair_roll_usmash without the up smash): Pikachu at -16 jumps at her and
# neutral-airs on his first airborne tick, she presses B down 2 ticks before his nair: Witch Time at about 377
PADS = """0 0 - 0 0
0 1 - 0 0
370 0 X 0 0
371 0 - 127 0
374 0 A 0 0
375 0 - -127 0
410 0 - 0 0
372 1 B 0 -127
374 1 - 0 0
"""


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


def run(exe, tmp, name, ticks, edits, frames=None):
    pads = os.path.join(tmp, name + ".pads")
    with open(pads, "w") as f:
        f.write(PADS)
    tr = os.path.join(tmp, name + ".edits")
    with open(tr, "w") as f:
        f.write("\n".join(edits) + "\n")
    log = os.path.join(tmp, name + ".log")
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SMASHENGINE_SETTINGS=os.path.join(tmp, "settings.ini"),
               SM_NO_HUD="1", SDL_ASSERT="abort", SM_DEMO_SCRIPT=pads, SM_S4FX_LOG="1", SM_FRAMES_ENC="-f null")
    cmd = [exe, "--headless", "--library", os.path.join(tmp, "library.txt"), "--log-dir", os.path.join(tmp, "logs_" + name), "--no-pads",
           "--games", "sm4sh,ssb64", "--window", "320x180", "--players", "ssb64:pikachu,sm4sh:bayonetta", "--seed", "1", "--stocks", "4",
           "--ticks", str(ticks), "--screenshot", os.path.join(tmp, name + ".png"), "--stage", "metal", "--stage-game", "ssb64",
           "--trailer-log", log, "--trailer", tr]
    if frames:   # (every frame drawn: --screenshot alone draws only its last)
        cmd += ["--frames-out", os.path.join(tmp, name + ".mp4"), "--frames-from", str(frames[0]), "--frames-to", str(frames[1])]
    r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=300)
    out = r.stdout + r.stderr
    ticks_log = {}
    if os.path.exists(log):
        with open(log) as f:
            for ln in f:
                if ln.startswith("#"):
                    continue
                head, _, rest = ln.partition("|")
                h = head.split()
                ports = {}
                for part in rest.split(";"):
                    v = part.split()
                    if len(v) >= 14:
                        ports[int(v[0])] = dict(x=float(v[2]), y=float(v[3]), xslow=int(v[13]))
                ticks_log[int(h[0])] = dict(go=int(h[1]), ports=ports)
    fx = [json.loads(ln) for ln in out.splitlines() if ln.startswith("{")]
    return r.returncode, out, ticks_log, fx


def slow_of(tl):
    """(H: the first tick Pikachu (port 0) is slowed, the ticks it lasts)."""
    ts = sorted(t for t, d in tl.items() if d["ports"].get(0, {}).get("xslow", 0) > 0)
    if not ts:
        return None, 0
    return ts[0], tl[ts[0]]["ports"][0]["xslow"] + 1


def case(exe, tmp, name, go, extra, want_len):
    tag = f"{name}:"
    end = go + 377 + want_len + 60
    rc, out, tl, fx = run(exe, tmp, name, end, [f"place {go + 300} 0 -16 0 1", f"place {go + 300} 1 2 0 -1"] + extra, (go + 360, end - 1))
    if rc != 0:
        check(False, f"{tag} the app exited {rc}: {out.splitlines()[-3:]}")
        return
    H, n = slow_of(tl)
    check(H is not None and abs(n - want_len) <= 1, f"{tag} Pikachu slowed for {n} ticks from {H} (want {want_len})")
    if H is None:
        return
    req = [e for e in fx if e.get("fx") == "place" and e.get("id") == CLOCK and e.get("joint") == -1]
    check(len(req) == 1, f"{tag} his clock asked once at a world point ({len(req)})")
    his = [e for e in fx if e.get("fx_draw") == CLOCK and int(e["h"], 16) & H_OTHER]
    hers = [e for e in fx if e.get("fx_draw") == CLOCK and not int(e["h"], 16) & H_OTHER]
    drawn = sorted({e["tick"] for e in his})
    inside = [t for t in drawn if H - 1 <= t < H + want_len]
    check(len(inside) >= want_len - 6, f"{tag} his clock drawn on {len(inside)} of the slow's {want_len} ticks")
    check(drawn and max(drawn) >= H + want_len - 4, f"{tag} ... to {max(drawn) - H if drawn else None} ticks on, past her own clock's end (30)")
    check(not drawn or max(drawn) <= H + want_len + 2, f"{tag} ... and not after the slow ({max(drawn) - H if drawn else None})")
    check(all(e["parts"] > 0 for e in his), f"{tag} ... with its parts shown")
    # (his side of her, as far as he is: her clock's place is her top in her units, the log's x canonical)
    t = H + 10
    hm = next((e for e in his if e["tick"] == t), None)
    hh = next((e for e in hers if e["tick"] == t), None)
    lp = tl.get(t, {}).get("ports", {})
    if hm and hh and 0 in lp and 1 in lp:
        dx_fx, dx_log = hm["at"][0] - hh["at"][0], lp[0]["x"] - lp[1]["x"]
        check(dx_fx * dx_log > 0 and 0.5 < abs(dx_fx) / max(abs(dx_log), 1e-3) < 2.0,
              f"{tag} his clock {dx_fx:.1f} from her clock, he {dx_log:.1f} from her (canonical) at H+10")
    else:
        check(False, f"{tag} both clocks drawn at H+10 ({bool(hm)}, {bool(hh)})")
    mid = next((e for e in his if e["tick"] == H + want_len // 2), None)
    check(mid is not None and abs(mid["frame"] - FRAMES / 2) < 3.0, f"{tag} the hand half way round at the slow's middle (frame {mid['frame'] if mid else None})")


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "smashengine")
    if not os.path.exists(exe):
        print("skip: no smashengine")
        return SKIP
    tmp = tempfile.mkdtemp(prefix="appwtclock_", dir="/tmp/smashengine" if os.path.isdir("/tmp/smashengine") else None)
    open(os.path.join(tmp, "library.txt"), "w").close()
    try:
        rc, out, tl, _ = run(exe, tmp, "go", 140, [])
        go = next(iter(tl.values()))["go"] if tl else 0
        if rc != 0 or not go or not any(len(d["ports"]) == 2 for d in tl.values()):
            print("skip: no SSB64 or Smash 4 data (or no match)")
            return SKIP
        case(exe, tmp, "plain", go, [], 180)
        case(exe, tmp, "param", go, [f"param {go + 1} sm4sh.vl.15.9@bayonetta 300"], 300)
    finally:
        if os.environ.get("SM_TEST_KEEP"):
            print("kept", tmp)
        else:
            shutil.rmtree(tmp, ignore_errors=True)
    print(f"{len(FAILS)} failures" if FAILS else "all ok")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
