#!/usr/bin/env python3
"""uiperf.py: the menus' and the character select's cost per frame, per theme and screen (research/perf/ui_perf.md).

Runs the app headless once per (theme, screen) as a screenshot run with --bench-frames N and $SM_GPU_PROF=1, then prints a
table: the bench's wall ms a frame (vsync off: the CPU's work and, through the swap, the GPU's), the main thread's render
submit and swap, the GPU's ms a frame (GL timer queries; the gpu backend has none) and both split by section: the select
screen's backdrop, grid, panels, cursors, post (stencils, the canvas blit) and text; the shell's backdrop and the rest.

  tools/dev/uiperf.py BUILD/smashengine --out DIR [--themes default,brawl,...] [--screens css,stage,home,games,settings]
                      [--frames 300] [--cache-dir DIR] [--gl] [--json FILE] [-- extra app options]

Screens: css (the select screen, --css-demo: four players' cursors sweeping, the lenses over cells), stage (--quick
--stage-select), home / games / settings (--shell-screen: the shell alone, no session; one run, not per theme).
Each run's log and screenshot go to DIR/<theme>_<screen>.{log,png}. --gl: SM_GFX=gl (the fallback backend). The theme is picked as
a player would ($SM_THEME_AT, two ticks in) and $SM_CSS_CLOCK stands the select screen's clock still, so two builds' pictures compare
(tools/dev/uiperf.py --compare A B: the pixels that differ, per picture; the live fighters in the panels animate on their own clock).
"""
import argparse, json, os, re, subprocess, sys

GROUPS = [("backdrop", ["css backdrop", "shell bg"]), ("grid", ["css grid"]), ("panels", ["css panels"]),
          ("cursors", ["css cursors"]), ("post", ["css post"]), ("text", ["text"])]
SHELL_SCREENS = ("home", "games", "settings")


def secs(line):
    return {m.group(1).strip(): float(m.group(2)) for m in re.finditer(r" ([a-z][a-z0-9 /]*?) (-?[\d.]+)(?=\s|$)", line)}


def parse(log):
    r = {}
    for l in open(log, errors="replace"):
        m = re.search(r"bench: ([\d.]+) ms/frame over", l)
        if m: r["frame"] = float(m.group(1))
        m = re.search(r"gpuprof bench: gpu ([\d.]+) ms/frame \(worst ([\d.]+), (\d+) frames, (\d+) dropped\):(.*)", l)
        if m: r["gpu"], r["gpu_worst"], r["gpu_sec"] = float(m.group(1)), float(m.group(2)), secs(m.group(5))
        m = re.search(r"gpuprof bench: cpu ms \(avg/worst\):(.*)", l)
        if m:
            for k, v in re.findall(r"(render submit|swap|sim tick) ([\d.]+)/", m.group(1)): r[k] = float(v)
        m = re.search(r"gpuprof bench: cpu ms/frame by section \(\d+ frames\):(.*)", l)
        if m: r["cpu_sec"] = secs(m.group(1))
    return r


def split(sec):
    out, used = {}, set()
    for g, names in GROUPS:
        out[g] = sum(sec.get(n, 0.0) for n in names)
        used.update(names)
    out["other"] = sum(v for k, v in sec.items() if k not in used)
    return out


def run(a, theme, screen):
    tag = f"{theme}_{screen}"
    log, png = os.path.join(a.out, tag + ".log"), os.path.join(a.out, tag + ".png")
    env = dict(os.environ)
    env.update(SDL_AUDIO_DRIVER="dummy", SM_GPU_PROF="1", SMASHENGINE_SETTINGS=os.path.join(a.out, "settings.ini"), SM_CSS_CLOCK="12.5")
    if screen in ("css", "stage"): env["SM_THEME_AT"] = f"{screen}:0:2:{theme}"   # (the room's theme, as a player picks it)
    if a.gl: env["SM_GFX"] = "gl"
    if a.cache_dir: env["SM_CACHE_DIR"] = a.cache_dir
    # (--audio-wav: the theme's player runs, which is what puts the room's theme on screen; the WAV is thrown away)
    cmd = [a.app, "--headless", "--no-pads", "--screenshot", png, "--bench-frames", str(a.frames), "--audio-wav", os.path.join(a.out, "a.wav")]
    if screen == "css": cmd += ["--css-demo", "--shot-at", "240"]
    elif screen == "stage": cmd += ["--quick", "--stage-select", "--shot-at", "120"]
    elif screen in SHELL_SCREENS: cmd += ["--shell-screen", screen]
    else: sys.exit(f"uiperf: no screen {screen}")
    cmd += a.extra
    if not a.report_only:
        with open(log, "w") as f:
            subprocess.run(cmd, env=env, stdout=f, stderr=subprocess.STDOUT, timeout=a.timeout)
    return parse(log)


def compare(da, db, fuzz):
    """Each picture in both folders: how many pixels differ by more than `fuzz` (ImageMagick's compare)."""
    for f in sorted(os.listdir(da)):
        if not f.endswith(".png") or not os.path.exists(os.path.join(db, f)): continue
        r = subprocess.run(["magick", "compare", "-metric", "AE", "-fuzz", fuzz, os.path.join(da, f), os.path.join(db, f),
                            os.path.join(db, f[:-4] + ".diff.png")], capture_output=True, text=True)
        print(f"{f}: {(r.stderr or r.stdout).strip()} pixels differ by more than {fuzz}")


def main():
    if len(sys.argv) > 1 and sys.argv[1] == "--compare":
        ap = argparse.ArgumentParser()
        ap.add_argument("--compare", nargs=2, metavar=("A", "B"))
        ap.add_argument("--fuzz", default="2%")
        a = ap.parse_args()
        return compare(a.compare[0], a.compare[1], a.fuzz)
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("app")
    ap.add_argument("--out", required=True)
    ap.add_argument("--themes", default="default")
    ap.add_argument("--screens", default="css")
    ap.add_argument("--frames", type=int, default=300)
    ap.add_argument("--cache-dir")
    ap.add_argument("--gl", action="store_true")
    ap.add_argument("--json")
    ap.add_argument("--timeout", type=int, default=900)
    ap.add_argument("--report-only", action="store_true", help="parse the logs already in --out")
    ap.add_argument("extra", nargs="*")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    rows = []
    for screen in a.screens.split(","):
        for theme in (["-"] if screen in SHELL_SCREENS else a.themes.split(",")):
            r = run(a, theme, screen)
            r.update(theme=theme, screen=screen)
            rows.append(r)
            c, g = split(r.get("cpu_sec", {})), split(r.get("gpu_sec", {})) if "gpu_sec" in r else None
            def cell(k):
                return f"{c[k]:.2f}" + (f" / {g[k]:.2f}" if g else "")
            print(f"| {screen} | {theme} | {r.get('frame', float('nan')):.2f} | {r.get('render submit', float('nan')):.2f} | "
                  f"{r.get('swap', float('nan')):.2f} | " + (f"{r['gpu']:.2f}" if "gpu" in r else "-") + " | "
                  + " | ".join(cell(k) for k, _ in GROUPS) + f" | {cell('other')} |", flush=True)
    if a.json:
        json.dump(rows, open(a.json, "w"), indent=1)


if __name__ == "__main__":
    main()
