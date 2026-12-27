#!/usr/bin/env python3
"""launchtime.py: the app's launch phases, timed headless (research/perf/launch.md).

Runs BIN headless N times with $SM_LAUNCH_PROBE (menu: to the main menu drawn with its music; css: on to a select screen with every
portrait in), dummy audio, no pads, a scratch settings file and library copy, and prints each phase's median (and min..max) in ms
from the load trace's line. Nothing is written to the player's settings or library: pass copies (--settings, --library).

    tools/dev/launchtime.py BIN [--runs 5] [--probe css] [--settings FILE] [--library FILE] [--cache-dir DIR] [--label NAME] [--json OUT]
"""
import argparse, json, os, re, statistics, subprocess, sys


def run_once(args):
    env = dict(os.environ, SM_LAUNCH_PROBE=args.probe, SDL_AUDIO_DRIVER="dummy")
    if args.settings:
        env["SMASHENGINE_SETTINGS"] = args.settings
    if args.cache_dir:
        env["SM_CACHE_DIR"] = args.cache_dir
    cmd = [args.bin, "--headless", "--no-pads", "--no-log"]
    if args.library:
        cmd += ["--library", args.library]
    cmd += args.extra
    p = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=args.timeout)
    out = p.stdout + p.stderr
    m = None
    for line in out.splitlines():
        if line.startswith("load: launch probe"):
            m = line
    if not m:
        sys.stderr.write(out[-3000:])
        raise SystemExit("launchtime: no 'load: launch probe' line (exit %d)" % p.returncode)
    total = float(re.match(r"load: launch probe (\d+) ms", m).group(1))
    phases = []
    for part in m.split("|", 1)[1].split(","):
        part = part.strip()
        mm = re.match(r"(.*) \+(\d+)$", part)
        if mm:
            phases.append((mm.group(1), float(mm.group(2))))
    return total, phases, out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("bin")
    ap.add_argument("--runs", type=int, default=5)
    ap.add_argument("--probe", default="css", choices=["menu", "css"])
    ap.add_argument("--settings")
    ap.add_argument("--library")
    ap.add_argument("--cache-dir")
    ap.add_argument("--label", default="")
    ap.add_argument("--json")
    ap.add_argument("--timeout", type=float, default=120)
    ap.add_argument("--keep-log", help="the last run's whole output to this file")
    ap.add_argument("extra", nargs="*", help="more app arguments (after --)")
    args = ap.parse_args()
    runs = []
    for i in range(args.runs):
        total, phases, out = run_once(args)
        runs.append((total, phases))
        if args.keep_log:
            open(args.keep_log, "w").write(out)
    # phases by name (a name seen twice in one run, summed)
    names = []
    for _, ph in runs:
        for n, _ in ph:
            if n not in names:
                names.append(n)
    table = {}
    for n in names:
        vals = [sum(v for k, v in ph if k == n) for _, ph in runs]
        table[n] = vals
    totals = [t for t, _ in runs]
    print("launchtime %s: %d runs, probe %s" % (args.label, len(runs), args.probe))
    for n in names:
        v = table[n]
        print("  %-34s %7.0f  (%.0f..%.0f)" % (n, statistics.median(v), min(v), max(v)))
    print("  %-34s %7.0f  (%.0f..%.0f)" % ("TOTAL", statistics.median(totals), min(totals), max(totals)))
    if args.json:
        json.dump({"label": args.label, "probe": args.probe, "totals": totals, "phases": table}, open(args.json, "w"), indent=1)


if __name__ == "__main__":
    main()
