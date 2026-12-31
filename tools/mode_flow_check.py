#!/usr/bin/env python3
"""mode_flow_check.py: a weird theme's select screen into its match, frame by frame (ctest tools_mode_flow_check).

The flows checked are the ones reported on 2026-12-26 ("it flickers stage select when it shouldn't and during the 321 countdown there will
be a flicker of some other previous screen"). One app run, headless, nothing audible, an empty library, fresh settings:

  1. NIGHT on the main menu, PLAY LOCAL on the default theme, two players pick and START: its stage select (the last frame of this part
     is the reference picture of the stage select). The room is left there (STOP GAME).
  2. Downward Spiral DMCA picked on the theme list (a night-only theme with a set stage: START goes straight to LOADING, no stage
     select), PLAY LOCAL, the same picks and START, on into the match's countdown.

$SM_SHOT_SEQ_PACED=1: the session ticks by the wall clock, 60 a second, as the live app does however slow a captured frame is (the
transitions are timed by the clock, LOADING by ticks; one tick a frame made the flows run three times faster than the match's start).
$SM_FLOW_DEBUG=1: the view's background is pure black and the app logs each frame's phase, whether the view drew and the reveal's time.

Checks on part 2's frames:
  - no frame looks like part 1's stage select (before the fix: a room left at its stage select slid that list out over the next room's
    appearing select screen, and the straight start stenciled the old list into the loading text);
  - once the match's reveal is over, the view never draws again and no frame is mostly the view's black background (before the fix: a
    LOADING shorter than the select screen's out flow left the rest of the flow covering the match for a few frames of its countdown).

    tools/mode_flow_check.py [SMASHENGINE] [--keep DIR] [--window WxH]

Skips (77) without the binary, ImageMagick or Melee. Where data/tv/media is on the machine, a cursor crosses the Random button on its way and
its TV clip plays; START closes it (before 2026-12-26's fix the next frame drew the closed clip's picture: a crash, reported here).
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TW, TH = 64, 36
SSS_NEAR = 40.0   # mean grey difference (0..255) of 64x36 thumbnails under which a frame is the stage select (2026-12-26: the stale list 13..37, other frames 46 and up)


def thumbs(paths):
    raw = subprocess.run(["magick", *paths, "-resize", f"{TW}x{TH}!", "-colorspace", "gray", "-depth", "8", "gray:-"],
                         stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, check=True).stdout
    n = TW * TH
    return [raw[i * n:(i + 1) * n] for i in range(len(paths))]


def black_share(paths):
    out = subprocess.run(["magick", *paths, "-alpha", "off", "-fill", "white", "+opaque", "black", "-negate", "-format", "%[fx:mean]\n", "info:"],
                         stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, check=True).stdout.split()
    return [float(v) for v in out]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("exe", nargs="?", default=os.path.join(ROOT, "build-fe", "smashengine"))
    ap.add_argument("--keep", help="keep the frames in this folder")
    ap.add_argument("--window", default="320x180")
    a = ap.parse_args()
    if not os.path.exists(a.exe):
        print(f"skip: no smashengine ({a.exe})")
        return 77
    if not shutil.which("magick"):
        print("skip: no ImageMagick (magick)")
        return 77
    base = a.keep or tempfile.mkdtemp(prefix="modeflow_", dir="/tmp/smashengine" if os.path.isdir("/tmp/smashengine") else None)
    os.makedirs(os.path.join(base, "logs"), exist_ok=True)
    open(os.path.join(base, "library.txt"), "w").close()
    weird = "DOWNWARD SPIRAL DMCA"
    nav = ["live", "press:NIGHT", f"seq:10:{base}/w", "press:OK", f"seq:6:{base}/v", "playlocal", f"seq:70:{base}/a",
           "wait:3000", f"seq:1:{base}/r", "open:home", "press:STOP GAME", f"seq:3:{base}/h", f"focus:THEME:{weird}", f"seq:16:{base}/x", f"press:THEME:{weird}",
           f"seq:2:{base}/p", "playlocal", f"seq:130:{base}/f"]
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SM_FLOW_DEBUG="1", SM_SHOT_SEQ_PACED="1",
               SM_CSS_TARGETS="0:fox@1:lock,1:marth@1:lock40", SM_DEMO_START="90", SMASHENGINE_SETTINGS=os.path.join(base, "settings.ini"))
    for k in ("SM_SHOT_SEQ", "SM_NIGHT", "SM_DEMO_STAGE"):
        env.pop(k, None)
    # --seed: the local sessions' seed fixed, so the stage select's picker (party_draw: port 1 here) and the menu song are the same on
    # every run, and so is the reference picture.
    cmd = [a.exe, "--no-pads", "--headless", "--library", os.path.join(base, "library.txt"), "--log-dir", os.path.join(base, "logs"),
           "--seed", "5", "--games", "melee", "--window", a.window, "--screenshot", os.path.join(base, "final.png"), "--audio-wav", os.path.join(base, "audio.wav"),
           "--shell-screen", "home", "--shell-nav", ";".join(nav)]
    p = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=900)
    with open(os.path.join(base, "app.txt"), "w") as f:
        f.write(p.stdout)
    # (the app logs "game melee: ..." for a game it opened; without it PLAY LOCAL still logs its theme content, then shows nothing)
    if "game melee:" not in p.stdout or p.stdout.count("play local: theme content") < 2:
        print("skip: no local session started (no Melee on this machine?)")
        if not a.keep:
            shutil.rmtree(base, ignore_errors=True)
        return 77
    fails = []
    for l in p.stdout.splitlines():
        if "shell-nav: step" in l:
            fails.append(l.strip())
    if "crash:" in p.stdout or p.returncode < 0:   # (the app's crash handler: its stack, app.txt in a --keep folder)
        fails.append(f"the app crashed (exit {p.returncode}): " + " | ".join(l.strip() for l in p.stdout.splitlines() if l.startswith("crash:   #"))[:600])
    if f"{weird} picked as the current theme" not in p.stdout:
        fails.append(f"{weird} was not picked (is it offered at night?)")
    # each saved frame's phase line: the "flow: frame" line the render logged before its "screenshot:" line
    info, last = {}, None
    for l in p.stdout.splitlines():
        m = re.search(r"flow: frame tick (\d+) phase (\d+) view (\d) reveal (-?[\d.]+)", l)
        if m:
            last = (int(m.group(1)), int(m.group(2)), int(m.group(3)), float(m.group(4)))
        m = re.search(r"screenshot: (\S+\.png)", l)
        if m and last:
            info[os.path.basename(m.group(1))] = last
    a_frames = sorted(f for f in os.listdir(base) if re.fullmatch(r"a_\d{4}\.png", f))
    # The reference: the stage select 3 s after it opened (r_0000), its stage art in. The art is imported off the main thread (stagesel.c):
    # 70 frames in, a loaded machine (2026-12-30: the mini, six agents building) still drew the tiles' placeholders, a dark picture within
    # SSS_NEAR of the weird room's select screen, and every frame of part 2 "looked like" it.
    a_frames += sorted(f for f in os.listdir(base) if re.fullmatch(r"r_\d{4}\.png", f))
    f_frames = sorted(f for f in os.listdir(base) if re.fullmatch(r"f_\d{4}\.png", f))
    if not a_frames or not f_frames:
        fails.append(f"frames missing ({len(a_frames)} of the default room, {len(f_frames)} of the weird one)")
    elif info.get(a_frames[-1], (0, -1))[1] != 4:   # SESSION_STAGE
        fails.append(f"the default room did not reach its stage select (last frame's phase {info.get(a_frames[-1], (0, -1))[1]})")
    else:
        th = thumbs([os.path.join(base, f) for f in [a_frames[-1]] + f_frames])
        ref, px = th[0], th[1:]
        near = [(f, sum(abs(x - y) for x, y in zip(q, ref)) / len(ref)) for f, q in zip(f_frames, px)]
        sss = [(f, d) for f, d in near if d < SSS_NEAR]
        print("stage select distance per frame: " + " ".join(f"{d:.0f}" for _, d in near))
        for f, d in sss:
            fails.append(f"{f} (phase {info.get(f, (0, -1))[1]}): the stage select of the room before ({d:.1f} from it), in a flow without one")
        # the match: the reveal's end, then neither the view nor its black background over it
        phases = [info.get(f, (0, -1, 0, -1.0)) for f in f_frames]
        revealed = False
        after = []
        for f, (tk, ph, view, rv) in zip(f_frames, phases):
            if ph == 2 and rv >= 0.0:
                revealed = True
            elif ph == 2 and revealed:
                after.append(f)
                if view:
                    fails.append(f"{f} (tick {tk}): the select screen's view drew over the match after its reveal")
        if not any(ph == 2 for _, ph, _, _ in phases):
            fails.append("the weird room's match never started")
        elif not after:
            fails.append("no frame after the match's reveal")
        else:
            bs = black_share([os.path.join(base, f) for f in after])
            print("black share after the reveal: " + " ".join(f"{v:.2f}" for v in bs))
            for f, v in zip(after, bs):
                if v > 0.5:
                    fails.append(f"{f}: {v:.0%} pure black after the match's reveal (the view's background over the match)")
    for x in fails:
        print("FAIL " + x)
    print(f"frames in {base}" if a.keep else "")
    if not a.keep:
        shutil.rmtree(base, ignore_errors=True)
    print("FAILED" if fails else "all ok")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
