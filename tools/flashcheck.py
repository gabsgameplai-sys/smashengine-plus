#!/usr/bin/env python3
"""How much of the screen flashes: general and saturated-red flashes, over a video or a CPU match played for it.

  tools/flashcheck.py clip.mp4 ...                       measure 60 fps videos
  tools/flashcheck.py --play melee melee:falco,melee:marth --theme "MLG 420 BLAZE IT" --seed 2 [--seconds 60] [--keep clip.mp4]

The rule is WCAG 2.2's (success criterion 2.3.1) on a grid of 32 by 18 cells, each cell's mean colour. A general flash is a pair of opposing changes of relative
luminance by 0.1 or more with the darker state under 0.8. A red flash is a pair of opposing changes to and from a saturated red (R/(R+G+B) >= 0.8 in linear light)
by more than 0.2 in CIE 1976 u'v'. "share" is the largest part of the screen with more than three flashes in any one second (the limit in use here is 25 %);
"third" is the same within the worst third-by-third of the screen, the rule's own 10 degree field at a normal viewing distance, which is stricter.
"""
import argparse, os, shutil, subprocess, sys, tempfile

W, H, N = 32, 18, 32 * 18
LUT = [(a / 255 / 12.92 if a / 255 <= .04045 else ((a / 255 + .055) / 1.055) ** 2.4) for a in range(256)]
WHITE = (0.1978, 0.4683)


def uv(r, g, b):
    if r + g + b < 0.006:
        return WHITE   # (no colour of its own)
    x, y, z = .4124 * r + .3576 * g + .1805 * b, .2126 * r + .7152 * g + .0722 * b, .0193 * r + .1192 * g + .9505 * b
    d = x + 15 * y + 3 * z
    return 4 * x / d, 9 * y / d


def swings(raw, n):
    """Each cell's moments of opposing change: general, red."""
    gen, red = [[] for _ in range(N)], [[] for _ in range(N)]
    for c in range(N):
        lo, hi, d, on, ref = 9., -9., 0, None, WHITE
        for t in range(n):
            i = (t * N + c) * 3
            r, g, b = LUT[raw[i]], LUT[raw[i + 1]], LUT[raw[i + 2]]
            y = .2126 * r + .7152 * g + .0722 * b
            lo, hi = min(lo, y), max(hi, y)
            if d <= 0 and y - lo >= .1 and lo < .8:
                d, lo, hi = 1, y, y
                gen[c].append(t)
            elif d >= 0 and hi - y >= .1 and y < .8:
                d, lo, hi = -1, y, y
                gen[c].append(t)
            # red: in it or out of it, and how far from the last state the colour has gone
            is_red, q = r >= .8 * (r + g + b) and r > .006, uv(r, g, b)
            if on is None:
                on, ref = is_red, q
            elif is_red != on:
                if (q[0] - ref[0]) ** 2 + (q[1] - ref[1]) ** 2 > .04:
                    on, ref = is_red, q
                    red[c].append(t)
            elif (q[0] > ref[0]) == on:
                ref = q   # (the state's extreme: the reddest red, the least red other)
    return gen, red


def windows(sw, n):
    """(share, worst third's share) of cells with 7 or more changes (more than three flashes) in the second from each moment, every third frame."""
    out, hot = [], []
    for t in range(0, max(1, n - 59), 3):
        k = [1 if len(s) >= 7 and sum(t <= q < t + 60 for q in s) >= 7 else 0 for s in sw]
        third = max(sum(sum(k[(y + j) * W + x:(y + j) * W + x + 11]) for j in range(6)) for y in range(H - 5) for x in range(W - 10)) if any(k) else 0
        out.append((t, 100 * sum(k) / N, 100 * third / 66))
        hot.append(k)
    return out, hot


def measure(path, name, hist, where):
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", path, "-vf", f"scale={W}:{H}:flags=area", "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], capture_output=True, check=True).stdout
    n = len(raw) // (N * 3)
    print(f"{name}: {n / 60:.0f} s")
    for kind, sw in zip(("general", "red"), swings(raw, n)):
        win, hot = windows(sw, n)
        top = max(win, key=lambda w: w[1])
        over = [100 * sum(w[1] > lim for w in win) / len(win) for lim in (10, 20, 25)]
        print(f"  {kind:8} share {top[1]:4.1f} % at {top[0] / 60:.1f} s; over 10 / 20 / 25 % for {over[0]:.1f} / {over[1]:.1f} / {over[2]:.1f} % of the time; "
              f"mean {sum(w[1] for w in win) / len(win):.1f} %; third {max(w[2] for w in win):.0f} %, over 25 % for {100 * sum(w[2] > 25 for w in win) / len(win):.0f} % of the time")
        if hist:
            print("   ", " ".join(f"{w[0] / 60:.0f}s:{max(v[1] for v in win[i:i + 20]):.0f}" for i, w in enumerate(win) if i % 20 == 0))
        if where and top[1] > 0:
            k = hot[win.index(top)]
            print("\n".join("    " + "".join("#" if v else "." for v in k[y * W:y * W + W]) for y in range(H)))
    sys.stdout.flush()


def play(a, players, tmp):
    app = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), a.build, "smashengine")
    n, pics = int(a.seconds * 60), os.path.join(tmp, "pics")
    os.mkdir(pics)
    open(os.path.join(tmp, "library.txt"), "w").close()
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SM_SHOT_SEQ=",".join(str(a.start + 1 + i) for i in range(n)))
    cmd = [app, "--headless", "--library", os.path.join(tmp, "library.txt"), "--log-dir", os.path.join(tmp, "logs"), "--no-pads", "--games", a.play, "--quick", "--players", players,
           "--ticks", str(a.start), "--screenshot", os.path.join(pics, "f.png"), "--window", "160x90", "--cpus", "1,2,3,4", "--cpu-level", "9", "--seed", str(a.seed), "--stocks", str(a.stocks)]
    cmd += ["--theme", a.theme] if a.theme else []
    with open(os.path.join(tmp, "log.txt"), "w") as log:
        code = subprocess.run(cmd, env=env, stdout=log, stderr=log).returncode
    got = len(os.listdir(pics))
    if code or got < n:
        print(f"the match gave {got} of {n} pictures (exit {code}):\n" + "".join(open(os.path.join(tmp, "log.txt"), errors="replace").readlines()[-5:]), file=sys.stderr)
        if got < 60:
            sys.exit(1)
    out = os.path.join(tmp, "clip.mp4")
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-framerate", "60", "-start_number", str(a.start + 1), "-i", os.path.join(pics, "f_%d.png"), "-c:v", "libx264", "-crf", "8", "-pix_fmt", "yuv420p", out], check=True)
    if a.keep:
        shutil.copy(out, a.keep)
    return out


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("what", nargs="+", help="videos, or with --play the players")
    p.add_argument("--play", metavar="GAME", help="play a CPU match of this game and measure that (needs the frontend build and ffmpeg)")
    p.add_argument("--theme"), p.add_argument("--keep", help="keep the clip here")
    p.add_argument("--seed", type=int, default=1), p.add_argument("--seconds", type=float, default=60), p.add_argument("--start", type=int, default=250)
    p.add_argument("--stocks", type=int, default=10), p.add_argument("--build", default="build-fe")
    p.add_argument("--hist", action="store_true", help="the share second by second"), p.add_argument("--where", action="store_true", help="a map of the worst second")
    a = p.parse_args()
    if not a.play:
        for f in a.what:
            measure(f, os.path.basename(f), a.hist, a.where)
        return
    with tempfile.TemporaryDirectory(prefix="flashcheck_") as tmp:
        measure(play(a, a.what[0], tmp), f"{a.play} {a.what[0]} seed {a.seed}", a.hist, a.where)


if __name__ == "__main__":
    main()
