#!/usr/bin/env python3
"""ultmodelshots.py: app frames of the models a move makes, on and off (PB-U-MODELS; contact sheets, nothing enters the repo).

    tools/ult/ultmodelshots.py FIGHTER:ARTICLE[:SCENARIO] ... [--out DIR] [--off] [--keep]

For each FIGHTER:ARTICLE (a script article of ult_wmodel_script_articles; the scenario defaults to the first the census found) it
  1. runs ultimatesim --census on the scenario for the tick the article first stands (a `script` row),
  2. cuts the scenario's inputs of that fighter's port to the start up to it, shifted 200 ticks later (the match starts at GO) (the app's match drifts from a
     recording; only the move's own inputs are replayed),
  3. runs the app headless (`--quick --screenshot`, SM_SHOT_WORLD: ticks from GO, dummy audio) at +6 and +16 ticks after the article appears,
     and with SM_ULT_NOSCRIPTART=1 (--off: the same frame without the rule) at +6,
  4. crops the middle of each frame and writes DIR/<fighter>_<article>.png (on +6 | on +16 | off +6) with ImageMagick.
Needs the build/ultimatesim and build-fe/smashengine of this worktree, ULT_ARC and SM_TRACES, ImageMagick (magick). No window opens.
"""
import argparse
import json
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
ARC = os.environ.get("ULT_ARC", "")
TRACES = os.environ.get("SM_TRACES", "")


def first_tick(scn, fighter, article, out):
    cen = os.path.join(out, "census_%s.jsonl" % scn)
    subprocess.run([os.path.join(ROOT, "build", "ultimatesim"), "--inputs", os.path.join(ROOT, "tests", "ultimate", scn + ".txt"), "--trace",
                    os.path.join(TRACES, "ultimate", scn + ".jsonl"), "--out", "/dev/null", "--census", cen], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    t = None
    for l in open(cen):
        if l.startswith('{"ev":"script"'):
            d = json.loads(l)
            if d["f"] == fighter and d["article"] == article:
                t = d["t"]
                break
    os.unlink(cen)
    return t


def cut_inputs(scn, t0, out, name):
    lines = open(os.path.join(ROOT, "tests", "ultimate", scn + ".txt")).read().split("\n")
    head = [l for l in lines if l.startswith(("fighters", "stage", "items", "dummy"))]
    lo = 0
    body = ["0 0 - 0 0"]
    for l in lines:
        m = re.match(r"^(\d+) (\d+) (\S+) (-?\d+) (-?\d+)(.*)$", l)
        if m and int(m.group(2)) == 0 and lo <= int(m.group(1)) <= t0 + 12:
            body.append("%d 0 %s %s %s%s" % (int(m.group(1)) - lo + 200, m.group(3), m.group(4), m.group(5), m.group(6)))
    p = os.path.join(out, name + ".txt")
    open(p, "w").write("\n".join(head + body) + "\n")
    return p, t0 - lo + 200


def shot(scn_path, fighter, fighter2, tick, png, off):
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SM_DEMO_SCRIPT=scn_path, SM_SHOT_WORLD="1", SM_MATCH_CAMERA="-25,10,95,-25,10,0,30")
    if off:
        env["SM_ULT_NOSCRIPTART"] = "1"
    subprocess.run([os.path.join(ROOT, "build-fe", "smashengine"), "--library", "/tmp/smashengine/pb_u_models/lib.txt", "--log-dir", "/tmp/smashengine/pb_u_models/logs",
                    "--games", "ultimate", "--ult-arc", ARC, "--no-pads", "--quick", "--game", "ultimate", "--fighter", fighter, "--game2", "ultimate", "--fighter2",
                    fighter2, "--stage", "end", "--interpolate", "0", "--screenshot", png, "--ticks", str(tick)], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=300)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("targets", nargs="+")
    ap.add_argument("--out", default="/tmp/smashengine/pb_u_models/sheets")
    ap.add_argument("--keep", action="store_true", help="keep the full-size frames")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    for tg in a.targets:
        parts = tg.split(":")
        fighter, article = parts[0], parts[1]
        scns = [parts[2]] if len(parts) > 2 else []
        if not scns:
            print("%s: give the scenario" % tg)
            continue
        scn = scns[0]
        t0 = first_tick(scn, fighter, article, a.out)
        if t0 is None:
            print("%s: the sim never stands that article in %s" % (tg, scn))
            continue
        name = "%s_%s" % (fighter, article)
        path, tick = cut_inputs(scn, t0, a.out, name)
        f2 = next((l.split()[2] for l in open(path) if l.startswith("fighters") and len(l.split()) > 2), "fox")
        crops = []
        for lab, dt, off in (("on6", 6, False), ("on16", 16, False), ("off6", 6, True)):
            png = os.path.join(a.out, "%s_%s_full.png" % (name, lab))
            shot(path, fighter, f2, tick + dt, png, off)
            c = os.path.join(a.out, "%s_%s.png" % (name, lab))
            subprocess.run(["magick", png, "-crop", "1700x956+430+240", "+repage", "-resize", "40%", c])
            if not a.keep:
                os.unlink(png)
            crops.append(c)
        sheet = os.path.join(a.out, name + ".png")
        subprocess.run(["magick", *crops, "+append", sheet])
        for c in crops:
            os.unlink(c)
        os.unlink(path)
        print("%s: %s (tick %d in %s)" % (tg, sheet, t0, scn))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
