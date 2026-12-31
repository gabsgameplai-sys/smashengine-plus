#!/usr/bin/env python3
"""flow_check.py: the select screen's in transition, measured (ctest tools_flow_check).

The app runs headless with $SM_FLOW_DEBUG=1: the screens the select screen opens over (the shell, the main menu's snapshot under the
appearing hexes) are pure white and the view's background pure black (main.c / cssview.c flow_debug). --shell-nav drives it as a person
would ("live" first: the transitions animate and PLAY LOCAL takes the live app's prewarm hold), a frame at a time ("seq:N:PREFIX"), and
each frame's share of white pixels (the old screen still showing) is read back with ImageMagick.

The scenario is the one reported on 2026-12-17: PLAY LOCAL, STOP GAME, another theme picked on the main menu, PLAY LOCAL, and again, so
each entry after the first opens with a theme other than the one the app (and the view) started with. Per entry the white share must
start at the whole screen, never come back once covered (no flash of the finished select screen, no snap back), take several frames
(an animation, not a cut) and end with none left.

Before 2026-12-17's fix every entry after the first failed here: the frame's vertices outgrew the GPU's vertex ring and the draws after
that were skipped, the stencil's holes among them (gfx_gpu.c; $SM_GFX_STREAM_MB is set small so the ring overflows on every entry).

    tools/flow_check.py [SMASHENGINE] [--games ssb64,melee] [--themes SSB64,DEFAULT] [--keep DIR] [--frames N] [--window WxH]
                        [--pads] [--settings FILE] [--stream-mb N] [--show]

Nothing audible, no window, an empty library, the settings in a fresh folder. Skips (77) without the binary, ImageMagick or a game.
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def white_share(paths):
    """Each picture's share of pure white pixels (alpha ignored), in one ImageMagick call."""
    out = subprocess.run(["magick", *paths, "-alpha", "off", "-fill", "black", "+opaque", "white", "-format", "%[fx:mean]\n", "info:"],
                         stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, check=True).stdout.split()
    return [float(v) for v in out]


def check_entry(name, w, fails):
    """The white share of one entry's frames (the first frame after PLAY LOCAL onwards)."""
    curve = " ".join(f"{v:.2f}" for v in w)
    print(f"{name}: white per frame: {curve}")
    bad = []
    if not w or w[0] < 0.95:
        bad.append(f"the first frame is not the old screen (white {w[0] if w else -1:.3f})")
    low = 1.0
    for i, v in enumerate(w):
        if v > low + 0.02:
            bad.append(f"frame {i}: the old screen came back (white {v:.3f} after {low:.3f}): a flash of the select screen, or a snap")
            break
        low = min(low, v)
    mid = sum(1 for v in w if 0.03 < v < 0.97)
    if mid < 3:
        bad.append(f"only {mid} frames between covered and uncovered: a cut, not an animation")
    if w and w[-1] > 0.01:
        bad.append(f"the old screen is still there at the end (white {w[-1]:.3f})")
    for b in bad:
        print(f"FAIL {name}: {b}")
    if not bad:
        print(f"ok   {name}")
    fails.extend(f"{name}: {b}" for b in bad)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("exe", nargs="?", default=os.path.join(ROOT, "build-fe", "smashengine"))
    ap.add_argument("--games", default="ssb64")
    ap.add_argument("--themes", default="SSB64,DEFAULT,SSB64", help="the themes picked before the second, third, ... PLAY LOCAL")
    ap.add_argument("--frames", type=int, default=60)
    ap.add_argument("--window", default="480x270")
    ap.add_argument("--pads", action="store_true", help="keep the real pads (they join mid-transition); default --no-pads")
    ap.add_argument("--keep", help="keep the frames in this folder")
    ap.add_argument("--show", action="store_true", help="a real window (no focus taken), for the live frame pacing; never in ctest")
    ap.add_argument("--stream-mb", type=int, default=6, help="the GPU vertex ring's chunk size, MB (the app's default is 8)")
    ap.add_argument("--settings", help="start from a copy of this settings file (night mode, the theme rotation, ...)")
    a = ap.parse_args()
    if not os.path.exists(a.exe):
        print(f"skip: no smashengine ({a.exe})")
        return 77
    if not shutil.which("magick"):
        print("skip: no ImageMagick (magick)")
        return 77
    base = a.keep or tempfile.mkdtemp(prefix="flowcheck_", dir="/tmp/smashengine" if os.path.isdir("/tmp/smashengine") else None)
    os.makedirs(os.path.join(base, "logs"), exist_ok=True)
    open(os.path.join(base, "library.txt"), "w").close()
    if a.settings:
        shutil.copyfile(a.settings, os.path.join(base, "settings.ini"))
    themes = [t for t in a.themes.split(",") if t]
    entries = ["e0"] + [f"e{i + 1}" for i in range(len(themes))]
    nav = ["live", "playlocal", f"seq:{a.frames}:{base}/e0"]
    for i, t in enumerate(themes):
        # back to the main menu, the theme picked on its list (focused first: the list fades in), PLAY LOCAL again
        nav += ["open:home", "press:STOP GAME", f"seq:3:{base}/h{i}", f"focus:THEME:{t}", f"seq:16:{base}/f{i}", f"press:THEME:{t}",
                f"seq:2:{base}/p{i}", "playlocal", f"seq:{a.frames}:{base}/e{i + 1}"]
    # $SM_GFX_STREAM_MB small: the frame's vertices outgrow a chunk of the GPU's vertex ring on every entry, as the live app's did on the
    # user's machine (gfx_gpu.c; when the ring could not grow, the draws after it were skipped: the stencil's holes, a flash of the screen)
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SM_FLOW_DEBUG="1", SM_GFX_STREAM_MB=str(a.stream_mb),
               SMASHENGINE_SETTINGS=os.path.join(base, "settings.ini"))
    env.pop("SM_SHOT_SEQ", None)
    cmd = [a.exe, "--library", os.path.join(base, "library.txt"), "--log-dir", os.path.join(base, "logs"), "--headless", "--games", a.games,
           "--window", a.window, "--screenshot", os.path.join(base, "final.png"), "--audio-wav", os.path.join(base, "audio.wav"), "--shell-screen", "home", "--shell-nav", ";".join(nav)]
    if a.show:
        cmd.remove("--headless")
        cmd.insert(1, "--show")
    if not a.pads:
        cmd.insert(1, "--no-pads")
    p = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=600)
    with open(os.path.join(base, "app.txt"), "w") as f:
        f.write(p.stdout)
    # (the app logs "game KEY: ..." for each game it opened; without one PLAY LOCAL still logs its theme content, then shows nothing:
    # every frame stayed the white shell on a machine without the game's data, 2026-12-30)
    missing = [g for g in a.games.split(",") if g and f"game {g}:" not in p.stdout]
    if missing or "play local: theme content" not in p.stdout:
        print(f"skip: no local session started (no {','.join(missing) or a.games} data on this machine?)")
        if not a.keep:
            shutil.rmtree(base, ignore_errors=True)
        return 77
    fails = []
    for l in p.stdout.splitlines():
        if "shell-nav: step" in l:
            fails.append(l.strip())
            print("FAIL " + l.strip())
        if "picked as the current theme" in l or "theme: first" in l:
            print("     " + l.strip())
    for e in entries:
        frames = [os.path.join(base, f"{e}_{k:04d}.png") for k in range(a.frames)]
        frames = [f for f in frames if os.path.exists(f)]
        if len(frames) != a.frames:
            fails.append(f"{e}: {len(frames)} of {a.frames} frames captured")
            print(f"FAIL {e}: {len(frames)} of {a.frames} frames captured")
            continue
        check_entry(e, white_share(frames), fails)
    print(f"frames in {base}" if a.keep else "")
    if not a.keep:
        shutil.rmtree(base, ignore_errors=True)
    print("FAILED" if fails else "all ok")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
