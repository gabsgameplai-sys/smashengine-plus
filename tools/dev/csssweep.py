#!/usr/bin/env python3
"""csssweep.py: the character select's load latencies, measured headless (FRONTEND §3.13 "Load latency").

Runs the app live and headless (--css-demo --no-pads, dummy audio, a scratch settings file) with P1's cursor driven
by $SM_CSS_SWEEP over a list of fighters per game (main.c), cssview's $SM_CSS_LOADLOG lines and the stutter log's
per-frame CSV, then prints per game: the time from a hover to its picture and to its live model, the placeholder
frames, and the longest frames while the cursor moved.

  tools/dev/csssweep.py BUILD/smashengine --out DIR [--games 0,1,2,3,4] [--dwell 90] [--flick 4 --flicks 8]
                        [--cache-dir DIR] [--ids mario,link,...]

--cache-dir: an import cache root for the run (the app writes its cell cache there; default $SM_CACHE_DIR).
--restore SNAPSHOT PACK: the cell cache pack copied from SNAPSHOT before each game's run, so runs compare.
"""
import argparse, csv, os, re, subprocess, sys, statistics

IDS = ["mario", "link", "samus", "kirby", "fox", "pikachu", "ness", "donkey_kong"]
GAMES = ["ssb64", "melee", "brawl", "sm4sh", "ultimate"]


def run(app, out, game, ids, a):
    tag = f"g{game}"
    log, st = os.path.join(out, f"{tag}.log"), os.path.join(out, f"{tag}.csv")
    env = dict(os.environ)
    env.update(SDL_AUDIO_DRIVER="dummy", SMASHENGINE_SETTINGS=os.path.join(out, "settings.ini"), SM_CSS_LOADLOG="1",
               SM_STUTTER_CSV=st, SM_CSS_SWEEP=",".join(f"{i}@{game}" for i in ids), SM_CSS_SWEEP_DWELL=str(a.dwell),
               SM_CSS_SWEEP_FLICK=str(a.flick), SM_CSS_SWEEP_FLICKS=str(a.flicks))
    if a.cache_dir: env["SM_CACHE_DIR"] = a.cache_dir
    cmd = [app, "--headless", "--css-demo", "--no-pads", "--quit-at", "100000", "--notes-dir", os.path.join(out, "notes")] + a.extra
    with open(log, "w") as f:
        subprocess.run(cmd, env=env, stdout=f, stderr=subprocess.STDOUT, timeout=a.timeout)
    return log, st


def report(game, log, st):
    lines = open(log, errors="replace").read().splitlines()
    loads, steps = [], []
    for l in lines:
        m = re.search(r"cssload: P1 game (\d+) kind (\d+) c(\d+).*image (-?[\d.]+) ms, model (-?[\d.]+) ms, (\d+) placeholder frames \((\d+) after", l)
        if m:
            h = re.search(r"(\d+) held, (\d+) empty", l)
            loads.append(tuple(float(x) for x in m.groups()) + ((int(h.group(1)), int(h.group(2))) if h else (0, 0)))
        m = re.search(r"cssweep: tick (\d+): (on|flicking|leaving|done)", l)
        if m: steps.append((int(m.group(1)), m.group(2)))
    rows = list(csv.DictReader(open(st)))
    css = [r for r in rows if r["where"] == "css"]
    # the frames while the cursor moves: between a "leaving" (or the join) and the next "on"
    moving, cur = [], None
    for t, what in steps:
        if what == "leaving": cur = t
        elif what == "on" and cur is not None: moving.append((cur, t)); cur = None
    mv = [float(r["dt_ms"]) for r in css if any(a <= int(r["tick"]) <= b for a, b in moving)]
    allf = [float(r["dt_ms"]) for r in css]
    hov = [l for l in loads]
    img = [l[3] for l in hov if l[3] >= 0]
    mdl = [l[4] for l in hov if l[4] >= 0]
    ph = sum(int(l[5]) for l in hov)
    pha = sum(int(l[6]) for l in hov)
    held = sum(l[7] for l in hov)
    empty = sum(l[8] for l in hov)
    def q(v, k):
        if not v: return float("nan")
        v = sorted(v); return v[min(len(v) - 1, int(k * len(v)))]
    print(f"{GAMES[game]:9s} hovers {len(hov):3d}  image med {q(img,.5):6.1f} max {max(img) if img else float('nan'):6.1f} ms (none {len(hov)-len(img)})  "
          f"model med {q(mdl,.5):6.1f} p90 {q(mdl,.9):6.1f} max {max(mdl) if mdl else float('nan'):6.1f} ms (none {len(hov)-len(mdl)})  "
          f"placeholder frames {ph} ({pha} after an image), held {held}, empty {empty}  moving: frames {len(mv)} worst {max(mv) if mv else 0:6.1f} p99 {q(mv,.99):5.1f} ms "
          f">25ms {sum(1 for x in mv if x > 25)}  all css worst {max(allf) if allf else 0:6.1f} ms")
    # every frame of the sweep (from the first hover on: the select screen's own start is not a hover), and what ran on the render
    # thread: the synchronous model loads, the slow live-panel frames
    t0 = steps[0][0] if steps else 0
    sw = [float(r["dt_ms"]) for r in css if int(r["tick"]) >= t0]
    sync = [float(m.group(1)) for m in (re.search(r"loaded on the render thread: ([\d.]+) ms", l) for l in lines) if m]
    slow = [float(m.group(1)) for m in (re.search(r"slow live panel: .*: ([\d.]+) ms", l) for l in lines) if m]
    print(f"            sweep: frames {len(sw)} worst {max(sw) if sw else 0:6.1f} ms  >16.7ms {sum(1 for x in sw if x > 16.7)}  >25ms {sum(1 for x in sw if x > 25)}  "
          f"render-thread loads {len(sync)} ({sum(sync):.1f} ms, max {max(sync) if sync else 0:.1f})  slow live-panel frames {len(slow)} (max {max(slow) if slow else 0:.1f} ms)")
    # the worst frames' phases
    worst = sorted(css, key=lambda r: -float(r["dt_ms"]))[:3]
    for r in worst:
        print(f"            worst: tick {r['tick']} {float(r['dt_ms']):.1f} ms (render {float(r['render']):.1f}, assets {float(r['assets']):.1f}, tick {float(r['tick_ms']):.1f}, swap {float(r['swap']):.1f})")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("app"); ap.add_argument("--out", required=True)
    ap.add_argument("--games", default="0,1,2,3,4"); ap.add_argument("--ids", default=",".join(IDS))
    ap.add_argument("--dwell", type=int, default=90); ap.add_argument("--flick", type=int, default=0); ap.add_argument("--flicks", type=int, default=8)
    ap.add_argument("--cache-dir"); ap.add_argument("--timeout", type=int, default=600)
    ap.add_argument("--report-only", action="store_true")
    ap.add_argument("--restore", nargs=2, metavar=("SNAPSHOT", "PACK"), help="copy SNAPSHOT over PACK before each game's run (the same cell cache each time)")
    ap.add_argument("extra", nargs="*")
    a = ap.parse_args()
    os.makedirs(os.path.join(a.out, "notes"), exist_ok=True)
    for g in [int(x) for x in a.games.split(",")]:
        if a.restore and not a.report_only:
            import shutil; shutil.copyfile(a.restore[0], a.restore[1])
        log, st = (os.path.join(a.out, f"g{g}.log"), os.path.join(a.out, f"g{g}.csv")) if a.report_only else run(a.app, a.out, g, a.ids.split(","), a)
        report(g, log, st)


if __name__ == "__main__":
    main()
