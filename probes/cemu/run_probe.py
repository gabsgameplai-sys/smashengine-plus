#!/usr/bin/env python3
"""Run the Super Smash Bros. for Wii U probe unattended.

One script, one boot:
    probes/cemu/run_probe.py tests/sm4sh/movement_mario.txt /tmp/mario.jsonl --ticks 960

Many scripts, one boot:
    probes/cemu/run_probe.py --batch /tmp/traces tests/sm4sh/*.txt
    -> /tmp/traces/<script name>.jsonl; ticks per script from its "--ticks N" usage line
       (default 960). With --systrace auto each test also gets <name>.jsonl.sys (every MSC native call).

The match is set up directly by default (probe arg direct=1, v304 only): at boot the probe starts
the title's demo battle and rewrites its setup into the script's VS match (~20 s per test). A direct
batch is one Cemu launch per script, each under the lock; --one-boot (experimental) leaves each match by a
scene request instead (sm4sh_probe.c "Direct-route batches") and re-runs what did not finish.
--menu drives the menus instead (character and stage select; v16 and v304); with --menu,
--batch runs every script in one boot, quitting through the pause menu between them.

Cemu is started under the lock tools/cemulock.py (/tmp/smashengine/cemu.lock.d; `tools/cemuwait --lock` waits for
it), after any other Cemu process has exited, and the lock is released when the run ends. If the run's log says the
Vulkan pipeline cache is corrupted, the cache files are moved aside (Cemu rebuilds them) and the run repeats once.

Boots the game in Cemu (branch `probes`, ~/emulator_codebases/cemu) with the probe library
(built by build.sh), lets the probe drive the menus into the scripted match (sm4sh_menu.c),
traces the ticks and exits. Cemu's own log goes next to the trace(s) as *.cemu.log.
The game image and Cemu's keys stay where they are; nothing is copied. The probe supports cross_f
v16 and v304 (1.1.7) and picks the layout by the module checksum (sm4sh_layout.c).
Run one Cemu at a time: parallel runs corrupt its shader cache (ADDRESSES.md).
"""
import argparse
import contextlib
import os
import re
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../tools"))
import cemulock  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
HOME = os.path.expanduser("~")


def script_ticks(path, default=960):
    m = re.search(r"--ticks (\d+)", open(path).read())
    return int(m.group(1)) if m else default


def script_fighters(path):
    m = re.search(r"(?m)^fighters (.*)$", open(path).read())
    return m.group(1).split() if m else []


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("script", nargs="?")
    ap.add_argument("out", nargs="?")
    ap.add_argument("--batch", metavar="OUTDIR", help="run every script given after it in one boot, traces to OUTDIR")
    ap.add_argument("scripts", nargs="*", help=argparse.SUPPRESS)
    ap.add_argument("--ticks", type=int, default=960, help="ticks to trace before quitting (default 960)")
    ap.add_argument("--seed", default="0x5EED5EED", help="RNG seed, or 'keep' for the game's own")
    ap.add_argument("--raw", help="also write raw fighter memory per tick to this file (research; not with --batch)")
    ap.add_argument("--systrace", help="also log every MSC native call (sys) to this file (v304); with --batch use 'auto': "
                                       "<trace>.sys per test")
    ap.add_argument("--fxlog", help="also log every effect request and effect-manager slot (v304; the FX sweep, sm4sh_probe.c "
                                     "fxlog=) to this file; with --batch use 'auto': <trace>.fx per test")
    ap.add_argument("--sndlog", help="also log the sound rows alone (v304): the ACMD sound commands and the sound module's play / "
                                     "stop calls, whoever makes them (sm4sh_probe.c sndlog=); with --batch use 'auto': <trace>.snd")
    ap.add_argument("--wav", help="also capture the game's audio (the TV mix, 48 kHz 16-bit) to this WAV, with no audio device opened "
                                  "(the probes build's CEMU_AUDIO_WAV), and <wav>.ticks: each traced tick's first sample frame; with "
                                  "--batch use 'auto': <trace>.wav. Keep WAVs out of the repo (the cache, $SM_CACHE_DIR)")
    ap.add_argument("--probe-arg", action="append", default=[], metavar="K=V", help="extra probe argument (sm4sh_probe.c), repeatable")
    ap.add_argument("--one-boot", action="store_true",
                    help="EXPERIMENTAL, with --batch and the direct route: all scripts in one Cemu boot (the probe leaves each "
                         "match by a scene request and starts the next); the second match's load crashes today "
                         "(ADDRESSES.md, \"Leaving a direct-route match\"), and the scripts that did not finish are "
                         "run again one boot each")
    ap.add_argument("--dev", type=int, help="start the research server on this port")
    ap.add_argument("--no-menu", action="store_true", help="don't drive the menus (start the match yourself)")
    ap.add_argument("--menu", action="store_true",
                    help="drive the menus into the match instead of the direct setup (needed for v16)")
    ap.add_argument("--timeout", type=float, help="seconds before giving up (default 600, or 120 + 60 per batch test)")
    ap.add_argument("--cemu", default=os.path.join(HOME, "emulator_codebases/cemu/bin/Cemu_release"))
    ap.add_argument("--game", default=os.path.join(os.path.expandvars("$SM_GAMEDATA_DIR"), "smash_wiiu_dlc.wua"),
                    help="image Cemu boots with -g: the .wua (base + 1.1.7 update + DLC, the target; default) "
                         "or the v16 .wux")
    ap.add_argument("--build-dir", default=os.path.join(HOME, "emulator_codebases/probe-build/cemu"))
    ap.add_argument("--no-build", action="store_true", help="use the already built probe library")
    ap.add_argument("--hid", action="store_true",
                    help="leave SDL's joystick/HID init on (default: the run sets SMASH_NO_HID=1 and Cemu skips it; a wedged "
                         "macOS gamecontrollerd otherwise hangs every Cemu boot)")
    ap.add_argument("--bg", action="store_true", default=True, help="the default (since 2026-11-14): Cemu runs from the muted background copy and never takes the focus; --fg turns it off")
    ap.add_argument("--hidden", action="store_true", help="launch the background copy hidden (open -j): no window is shown and the "
                                                          "focus is not touched at all (see ADDRESSES.md, \"Running unattended\")")
    ap.add_argument("--no-focus-guard", dest="focus_guard", action="store_false",
                    help="do not hand the focus back to the app that had it while Cemu starts (tools/cemulock.py FocusGuard)")
    ap.add_argument("--fg", dest="bg", action="store_false",
                    help="run Cemu directly (it opens and focuses a window, with the user's own settings). Without it Cemu "
                         "never takes the focus: it runs from its background agent copy (tools/emu_bg.py, `open -g`, no Dock "
                         "icon) with private, muted settings (emu_bg.cemu_trace_config) and the GameCube adapter left alone")
    args = ap.parse_args()
    args.direct = not args.menu and not args.no_menu

    if not args.no_build:
        subprocess.run([os.path.join(HERE, "build.sh"), args.build_dir], check=True, stdout=subprocess.DEVNULL)
    lib = os.path.join(args.build_dir, "sm4sh_probe.dylib")

    def per_boot(scripts, outdir):
        """One Cemu launch (under the lock, with the cache recovery) per script; the exit code."""
        os.makedirs(outdir, exist_ok=True)
        rc = 0
        start = time.time()
        for sc in scripts:
            o = os.path.join(outdir, os.path.splitext(os.path.basename(sc))[0] + ".jsonl")
            cmd = [sys.executable, os.path.abspath(__file__), sc, o, "--ticks", str(script_ticks(sc)),
                   "--no-build", "--build-dir", args.build_dir, "--game", args.game, "--cemu", args.cemu,
                   "--seed", args.seed, "--timeout", str(args.timeout or 300)] + (["--bg"] if args.bg else ["--fg"]) + (["--hid"] if args.hid else []) \
                  + (["--systrace", o + ".sys"] if args.systrace else []) \
                  + (["--fxlog", o + ".fx"] if args.fxlog else []) \
                  + (["--sndlog", o + ".snd"] if args.sndlog else []) \
                  + (["--wav", o + ".wav"] if args.wav else []) \
                  + [x for pa in args.probe_arg for x in ("--probe-arg", pa)]
            r = subprocess.run(cmd, capture_output=True, text=True)
            lines = [ln for ln in r.stdout.strip().splitlines() if ln.startswith("run_probe:")]
            print("\n".join(lines[:-1]) if len(lines) > 1 else (lines[0] if lines else r.stderr[-200:]))
            rc |= r.returncode
        print(f"run_probe: {len(scripts)} test(s), one boot each, in {time.time() - start:.0f} s")
        return rc

    if args.batch and args.direct and not args.one_boot:
        # One boot per script (the direct route knows no clean way out of a demo-route match yet, ADDRESSES.md).
        return per_boot([s for s in [args.script, args.out] + args.scripts if s], os.path.abspath(args.batch))

    probe_args = [f"seed={args.seed}"]
    if args.batch:
        scripts = [s for s in [args.script, args.out] + args.scripts if s]
        if not scripts:
            sys.exit("run_probe: --batch needs scripts")
        # stable order, grouped by fighters so the character select changes as little as possible
        if not args.direct:
            scripts.sort(key=lambda s: (script_fighters(s) != ["mario", "fox"], script_fighters(s), s))
        outdir = os.path.abspath(args.batch)
        os.makedirs(outdir, exist_ok=True)
        tests = [(os.path.abspath(s), os.path.join(outdir, os.path.splitext(os.path.basename(s))[0] + ".jsonl"),
                  script_ticks(s)) for s in scripts]
        listfile = os.path.join(outdir, "batch.txt")
        with open(listfile, "w") as f:
            for sc, o, t in tests:
                f.write(f"{sc} {o} {t}\n")
        probe_args.append(f"batch={listfile}")
        log_path = os.path.join(outdir, "batch.cemu.log")
        timeout = args.timeout or (120 + (30 if args.direct else 60) * len(tests))
        if args.systrace and args.systrace != "auto":
            sys.exit("run_probe: --batch takes --systrace auto")
        if args.systrace:
            probe_args.append("systrace=auto")
        if args.fxlog and args.fxlog != "auto":
            sys.exit("run_probe: --batch takes --fxlog auto")
        if args.fxlog:
            probe_args.append("fxlog=auto")
        if args.sndlog or args.wav:
            sys.exit("run_probe: --sndlog / --wav with --batch need the direct route without --one-boot (one boot per script)")
    else:
        if not args.script or not args.out:
            ap.error("need SCRIPT OUT, or --batch OUTDIR SCRIPT...")
        out = os.path.abspath(args.out)
        tests = [(os.path.abspath(args.script), out, args.ticks)]
        probe_args += [f"script={tests[0][0]}", f"out={out}", f"ticks={args.ticks}"]
        if args.raw:
            probe_args.append(f"raw={os.path.abspath(args.raw)}")
        if args.systrace:
            if args.systrace == "auto":
                sys.exit("run_probe: --systrace auto needs --batch")
            probe_args.append(f"systrace={os.path.abspath(args.systrace)}")
        if args.fxlog:
            if args.fxlog == "auto":
                sys.exit("run_probe: --fxlog auto needs --batch")
            probe_args.append(f"fxlog={os.path.abspath(args.fxlog)}")
        if args.sndlog:
            if args.sndlog == "auto":
                sys.exit("run_probe: --sndlog auto needs --batch")
            probe_args.append(f"sndlog={os.path.abspath(args.sndlog)}")
        if args.wav:
            if args.wav == "auto":
                sys.exit("run_probe: --wav auto needs --batch")
            probe_args.append(f"wavticks={os.path.abspath(args.wav)}.ticks")
        log_path = out + ".cemu.log"
        timeout = args.timeout or 600
    probe_args += args.probe_arg
    if args.direct:
        probe_args.append("direct=1")
    elif not args.no_menu:
        probe_args.append("menu=1")
    if args.dev:
        probe_args.append(f"dev={args.dev}")
    for a in probe_args:
        if " " in a:
            sys.exit(f"run_probe: paths must not contain spaces ({a})")
    env = dict(os.environ, CEMU_PROBE=lib, CEMU_PROBE_ARGS=" ".join(probe_args))
    wav = os.path.abspath(args.wav) if args.wav and not args.batch else None
    if wav:
        # (the probes build: the TV mix to this file and no audio device opened at all, IAudioAPI::CreateDeviceFromConfig)
        env["CEMU_AUDIO_WAV"] = wav
    if not args.hid:
        env["SMASH_NO_HID"] = "1"

    def launch(timeout):
        """One Cemu run, under the lock; the exit code (-1: timed out)."""
        for _, o, _ in tests:
            for f in (o, o + ".sys", o + ".fx") + ((wav, wav + ".ticks") if wav else ()) + ((os.path.abspath(args.sndlog),) if args.sndlog and not args.batch else ()):
                if os.path.exists(f):
                    os.remove(f)
        with cemulock.held("run_probe " + " ".join(os.path.basename(t[0]) for t in tests)[:120]):
            if args.bg:
                # the agent copy, launched in the background with `open -g`: no Dock icon, never activated (tools/emu_bg.py)
                import emu_bg
                app = emu_bg.cemu_bundle()
                extra = {"CEMU_PROBE": lib, "CEMU_PROBE_ARGS": env["CEMU_PROBE_ARGS"], "CEMU_CONFIG_DIR": emu_bg.cemu_trace_config(),
                         "CEMU_PROBE_PARK_WINDOW": "1",   # the probes build: the window at opacity 0, never activated or focused
                         "CEMU_NO_GC_ADAPTER": "1"}
                if wav:
                    extra["CEMU_AUDIO_WAV"] = wav
                # the probes build's draw log (LatteDrawLog.h: CEMU_DRAWLOG_DIR, _TRIGGER, _FRAMES, ...) when the caller sets it
                extra.update({k: v for k, v in os.environ.items() if k.startswith("CEMU_DRAWLOG_")})
                if not args.hid:
                    extra["SMASH_NO_HID"] = "1"   # no SDL joystick/HID init (probes branch): a wedged gamecontrollerd cannot hang the boot
                guard = cemulock.FocusGuard() if args.focus_guard else contextlib.nullcontext()
                guard.__enter__()
                pid = None
                for _ in range(4):   # launchd now and then refuses a spawn (error 162): try again
                    try:
                        pid = emu_bg.launch(app, ["-g", args.game], extra, log_path, hidden=args.hidden)
                        break
                    except subprocess.CalledProcessError:
                        time.sleep(3)
                if not pid:
                    guard.__exit__(None, None, None)
                    sys.exit(f"run_probe: Cemu didn't start (log {log_path})")
                proc = emu_bg.Proc(pid)
                try:
                    proc.wait(timeout=timeout)
                    return 0   # (open hides the exit status; the trace's length decides below)
                except subprocess.TimeoutExpired:
                    emu_bg.stop(pid, wait=5)
                    return -1
                finally:
                    guard.__exit__(None, None, None)
            # Run from a scratch directory: Cemu may write files (e.g. a keys.txt template) into its cwd.
            with tempfile.TemporaryDirectory(prefix="sm4sh_probe_") as cwd, open(log_path, "w") as log:
                proc = subprocess.Popen([args.cemu, "-g", args.game], env=env, cwd=cwd, stdout=log, stderr=subprocess.STDOUT)
                try:
                    return proc.wait(timeout=timeout)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait()
                    return -1

    def complete(rc):
        # the probe traces ticks 4 .. ticks-1 (sm4sh_probe.c on_tick: tick = battle frame + 3)
        return rc == 0 and all(os.path.exists(o) and sum(1 for _ in open(o)) == t - 4 for _, o, t in tests)

    start = time.time()
    rc = launch(timeout)
    if not complete(rc):
        # A corrupt Vulkan pipeline cache (two Cemus at once, a killed run) leaves the game stuck before the menus:
        # move it aside and run once more.
        text = open(log_path, errors="replace").read() if os.path.exists(log_path) else ""
        moved = cemulock.recover_shader_cache(text)
        if moved:
            print("run_probe: Cemu's pipeline cache was corrupted; moved aside: " + ", ".join(os.path.basename(m) for m in moved))
            rc = launch(timeout)
    ok = complete(rc)
    if args.batch and args.direct and not ok:   # --one-boot: what did not finish runs again, one boot each
        todo = [sc for sc, o, t in tests if not (os.path.exists(o) and sum(1 for _ in open(o)) == t - 4)]
        print(f"run_probe: {len(todo)} of {len(tests)} test(s) incomplete after the one-boot batch; running them one boot each")
        per_boot(todo, os.path.dirname(tests[0][1]))
        ok = all(os.path.exists(o) and sum(1 for _ in open(o)) == t - 4 for sc, o, t in tests)
    for sc, o, t in tests:
        lines = sum(1 for _ in open(o)) if os.path.exists(o) else 0
        print(f"run_probe: {os.path.basename(sc)}: {lines} ticks -> {o}" + ("" if lines == t - 4 else f"  (EXPECTED {t - 4})"))
    print(f"run_probe: exit {rc}, {len(tests)} test(s) in {time.time() - start:.0f} s; Cemu log {log_path}")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
