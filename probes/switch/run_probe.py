#!/usr/bin/env python3
"""Run the Super Smash Bros. Ultimate probe unattended: one input script in, one JSONL trace out.

    probes/switch/run_probe.py tests/ultimate/movement_mario.txt /tmp/mario.jsonl --ticks 960

Builds the Skyline plugin (plugin/, cargo-skyline), installs it and the Skyline loader into Eden's
mod folders, restores the save, boots the game in Eden's Qt app (branch `probes`,
~/emulator_codebases/eden) and collects the trace from the emulated SD card when the plugin reports
done. Default (demo route): on the first title frame the plugin launches the attract demo and turns
it into the scripted VS match (NOTES.md "Demo route"). --menu drives the menus instead
(menu_ultimate.txt), the fallback.
The plugin's log goes next to the trace as <out>.log. --headless runs in an isolated Eden slot (its own profile: NOTES.md
"Slots"), several at once; every other mode uses the shared profile and refuses to start while an Eden runs on it.
Nothing from the game is copied anywhere; the keys stay in Eden's own folder.
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
HOME = os.path.expanduser("~")
TITLE = "01006A800016E000"
BUILD = os.path.join(HOME, "emulator_codebases/probe-build/switch")


def set_profile(eden_data):
    """Point the run at an Eden user profile: the shared one (~/.local/share/eden, the default) or an isolated slot's
    (tools/emu_bg.py eden_slot_*, NOTES.md "Slots")."""
    global EDEN_DATA, SD, PROBE_DIR, RUN_DIR, PLUGIN_DIR, EXEFS_MOD, SAVE
    EDEN_DATA = eden_data
    SD = os.path.join(EDEN_DATA, "sdmc")
    PROBE_DIR = os.path.join(SD, "smashprobe")
    RUN_DIR = os.path.join(PROBE_DIR, "run")
    PLUGIN_DIR = os.path.join(SD, "atmosphere/contents", TITLE, "romfs/skyline/plugins")
    EXEFS_MOD = os.path.join(EDEN_DATA, "load", TITLE, "skyline/exefs")
    # The save the menu script was calibrated against (NOTES.md "Save"): restored before every run.
    SAVE = os.path.join(EDEN_DATA, "nand/user/save/0000000000000000/E664EF6C3EE7C5E9407CEED33065AE41", TITLE, "save_data")


set_profile(os.path.join(HOME, ".local/share/eden"))
# SMASHPROBE_TARGET: a private cargo target dir (parallel agents build different plugins)
PLUGIN_TARGET = os.environ.get("SMASHPROBE_TARGET", os.path.join(BUILD, "target"))
SAVE_BACKUP = os.path.join(BUILD, "save_backup/save_data")
# The demo route's VS patch (NOTES.md "Demo route"), made from the game's memory, so kept out of the repo.
VS_PATCH = os.path.join(BUILD, "vs_patch.bin")
# The Qt Eden with the offscreen patch: the normal build (the patch is committed on Eden's `probes` branch), else the scratch bundle
# probes/switch/build_headless_eden.py makes in the emulator build cache.
EDEN_NORMAL = os.path.expanduser("~/emulator_codebases/eden/build/bin/eden.app/Contents/MacOS/eden")
EDEN_SCRATCH = os.path.join(os.path.expandvars("$SM_CACHE_DIR"), "switch_headless/EdenHL.app/Contents/MacOS/eden")
EDEN_HEADLESS = EDEN_NORMAL if os.path.exists(EDEN_NORMAL) else EDEN_SCRATCH


def build():
    env = dict(os.environ, CARGO_TARGET_DIR=PLUGIN_TARGET,
               PATH=os.path.join(HOME, ".cargo/bin") + ":" + os.environ.get("PATH", ""))
    subprocess.run([os.path.join(HOME, ".cargo/bin/cargo-skyline"), "skyline", "build", "--release"],
                   cwd=os.path.join(HERE, "plugin"), env=env, check=True, stdout=subprocess.DEVNULL)


def install():
    """Skyline loader as an ExeFS mod, plus the nro_hook and probe plugins (downloads: NOTES.md)."""
    os.makedirs(EXEFS_MOD, exist_ok=True)
    os.makedirs(PLUGIN_DIR, exist_ok=True)
    for name in ("subsdk9", "main.npdm"):
        dst = os.path.join(EXEFS_MOD, name)
        if not os.path.exists(dst):
            subprocess.run(["unzip", "-o", "-j", "-q", os.path.join(BUILD, "dl/skyline.zip"), "exefs/" + name,
                            "-d", EXEFS_MOD], check=True)
    shutil.copy(os.path.join(BUILD, "dl/libnro_hook.nro"), PLUGIN_DIR)
    shutil.copy(os.path.join(PLUGIN_TARGET, "aarch64-skyline-switch/release/libsmashprobe.nro"), PLUGIN_DIR)


def menu_section(name):
    sections, cur = {}, None
    for line in open(os.path.join(HERE, "menu_ultimate.txt")):
        m = re.match(r"\[(.+)\]\s*$", line)
        if m:
            cur = m.group(1)
            sections[cur] = []
        elif cur:
            sections[cur].append(line)
    return "".join(sections[name])


def menu_for(script_text):
    """Join the menu sections for the script's fighters and stage."""
    fighters, stage = [], None
    for line in script_text.splitlines():
        f = line.split("#")[0].split()
        if f and f[0] == "fighters":
            fighters = f[1:]
        elif f and f[0] == "stage":
            stage = f[1]
    sections, cur = {}, None
    for line in open(os.path.join(HERE, "menu_ultimate.txt")):
        m = re.match(r"\[(.+)\]\s*$", line)
        if m:
            cur = m.group(1)
            sections[cur] = []
        elif cur:
            sections[cur].append(line)
    want = ["pre", f"stage {stage}", f"p1 {fighters[0]}"]
    if len(fighters) > 1:
        want += ["cpu_token", f"cpu {fighters[1]}"]
    want.append("post")
    if len(fighters) > 2:
        sys.exit("run_probe: the menu script handles two fighters (P1 and one CPU)")
    missing = [w for w in want if w not in sections]
    if missing:
        sys.exit(f"run_probe: menu_ultimate.txt has no section for {missing}")
    return "".join(l for w in want for l in sections[w])


def eden_running():
    # (an Eden stuck in the kernel, unkillable, is not "running": emu_bg.live_procs)
    sys.path.insert(0, os.path.join(HERE, "../../tools"))
    import emu_bg
    return emu_bg.eden_running()


def stop_eden(proc):
    """Kill the Eden this run launched, by its exact pid (never any other Eden: the owner's, another agent's, another slot's)."""
    proc.kill()
    proc.wait()


def build_and_install(no_build):
    """Build the plugin (unless no_build) and install it into the profile's SD card, holding a lock on the cargo target dir
    across both so a parallel run from another worktree can't swap the .nro between our build and our copy."""
    import fcntl
    os.makedirs(PLUGIN_TARGET, exist_ok=True)
    with open(os.path.join(PLUGIN_TARGET, ".smashprobe-install.lock"), "w") as lk:
        fcntl.flock(lk, fcntl.LOCK_EX)
        if not no_build:
            build()
        install()


def window_watchdog(winwatch, proc, state):
    """Every 0.1 s: read-only CGWindowList check of the headless process (winwatch.c); kills that PID the moment it owns
    a window on screen."""
    while not state["stop"] and proc.poll() is None:
        r = subprocess.run([winwatch, str(proc.pid)], capture_output=True, text=True)
        if "windows=" in r.stdout:
            state["seen"] = max(state["seen"], int(r.stdout.split("windows=")[1].split()[0]))
        if r.returncode == 1:
            state["bad"] = r.stdout.strip()
            proc.kill()
            return
        time.sleep(0.1)


def ensure_winwatch():
    """winwatch (winwatch.c) built into the emulator build cache; None if it can't be built."""
    exe = os.path.join(BUILD, "winwatch")
    src = os.path.join(HERE, "winwatch.c")
    if not os.path.exists(exe) or os.path.getmtime(exe) < os.path.getmtime(src):
        r = subprocess.run(["clang", "-O1", "-framework", "CoreGraphics", "-framework", "CoreFoundation", src, "-o", exe],
                           capture_output=True)
        if r.returncode:
            print("run_probe: warning: winwatch didn't build; no window check")
            return None
    return exe


def script_key(text):
    """(fighters, stage): scripts with the same key can share one boot (rematch between them)."""
    fighters, stage = (), None
    for line in text.splitlines():
        f = line.split("#")[0].split()
        if f and f[0] == "fighters":
            fighters = tuple(f[1:])
        elif f and f[0] == "stage":
            stage = f[1]
    return fighters, stage


def script_ticks(text, default):
    """The script's own tick count, from the usage line in its header ("... --ticks N")."""
    m = re.search(r"^#.*--ticks (\d+)", text, re.M)
    return int(m.group(1)) if m else default


def read_text(path):
    try:
        with open(path) as f:
            return f.read()
    except OSError:
        return ""


def run_boot(args, jobs):
    """Boot once and run jobs [(script_path, out_path, ticks)] back to back. Returns [(status, lines, secs)]."""
    if os.path.isdir(SAVE_BACKUP):
        shutil.rmtree(SAVE, ignore_errors=True)
        shutil.copytree(SAVE_BACKUP, SAVE)
    else:
        print(f"run_probe: warning: no save backup at {SAVE_BACKUP}; menus may differ")
    shutil.rmtree(PROBE_DIR, ignore_errors=True)
    os.makedirs(RUN_DIR)
    texts = [open(j[0]).read() for j in jobs]
    with open(os.path.join(RUN_DIR, "args.txt"), "w") as f:
        f.write(f"scripts={len(jobs)}\nseed={args.seed}\n")
        for k, j in enumerate(jobs):
            f.write(f"ticks_{k}={j[2]}\n")
    for k, t in enumerate(texts):
        with open(os.path.join(RUN_DIR, f"script_{k}.txt"), "w") as f:
            f.write(t)
    with open(os.path.join(RUN_DIR, "menu.txt"), "w") as f:
        f.write(menu_section(f"hold {args.menu_hold}") if getattr(args, "menu_hold", None)
                else "" if args.demo else menu_for(texts[0]))
    if args.demo:
        open(os.path.join(RUN_DIR, "demo"), "w").close()
        if args.vs_patch and os.path.exists(args.vs_patch):
            shutil.copy(args.vs_patch, os.path.join(RUN_DIR, "vs_patch.bin"))
    for flag in getattr(args, "flags", []):
        open(os.path.join(RUN_DIR, flag), "w").close()
    if getattr(args, "fx_suppress", None):
        with open(os.path.join(RUN_DIR, "fxsuppress"), "w") as f:
            f.write(args.fx_suppress.replace(" ", "") + "\n")
    if getattr(args, "shots", None):
        with open(os.path.join(RUN_DIR, "hold"), "w") as f:
            f.write(f"{args.shot_ticks.split('-')[0]} {args.shot_ms}")
    if args.research:
        open(os.path.join(RUN_DIR, "research"), "w").close()
    if getattr(args, "park_secs", None) is not None:   # the warm pool's wait at the match's start (plugin/src/park.rs; NOTES.md "Warm pool")
        open(os.path.join(RUN_DIR, "park"), "w").close()
    if args.hooklist:
        shutil.copy(args.hooklist, os.path.join(RUN_DIR, "hooklist.txt"))
    if getattr(args, "wlog", None) is not None:
        with open(os.path.join(RUN_DIR, "wlog"), "w") as f:
            f.write(args.wlog + "\n")
    if getattr(args, "rdump", None):
        shutil.copy(args.rdump, os.path.join(RUN_DIR, "rdump.txt"))
    if getattr(args, "rsearch", None):
        shutil.copy(args.rsearch, os.path.join(RUN_DIR, "rsearch.txt"))
    if getattr(args, "gdb", None):
        shutil.copy(args.gdb, os.path.join(RUN_DIR, "rgdb.txt"))
    if getattr(args, "ik", None):
        with open(os.path.join(RUN_DIR, "ik.txt"), "w") as f:
            f.write(args.ik.replace("-", " ") + "\n")
    if getattr(args, "pair", None):
        with open(os.path.join(RUN_DIR, "pair.txt"), "w") as f:
            f.write(args.pair.replace("-", " ") + "\n")
    with open(os.path.join(RUN_DIR, "rematch.txt"), "w") as f:
        try:
            f.write(menu_section("rematch") + menu_section(f"p1 {script_key(texts[0])[0][0]}") + menu_section("post"))
        except KeyError:
            # the demo route needs no menu: a fighter without a [p1 <name>] section (wolf, mariod ...) has no rematch script
            if not args.demo and not getattr(args, "menu_hold", None):
                raise
    for j in jobs:
        if os.path.exists(j[1]):
            os.remove(j[1])

    results = []
    start = last = time.time()
    env = dict(os.environ, EDEN_PROBE_DIR=PROBE_DIR)
    headless = getattr(args, "headless", False)
    wstate = {"seen": 0, "bad": None, "stop": False}
    if headless:
        # The Qt app on Qt's offscreen platform (no native window can exist: the Cocoa platform plugin isn't loaded), the
        # null GPU renderer, SDL's dummy audio driver on a volume-0 sink, private settings, the GameCube adapter left
        # alone. Needs the patched build (probes/switch/eden-offscreen.patch, NOTES.md "Headless"). winwatch (read-only
        # CGWindowList check, every 0.1 s) kills the run if the process ever owns a window on screen.
        sys.path.insert(0, os.path.join(HERE, "../../tools"))
        import emu_bg
        gdb_port = None
        if getattr(args, "slot", None) is not None:
            # an isolated slot (NOTES.md "Slots"): its own profile, config and gdb port; the paced null audio sink and,
            # without --gpu, EDEN_TRACE_FAST (null renderer, no frame limiter, no Vulkan probe) when the build has them
            extra = {}
            if getattr(args, "gdb", None):
                gdb_port = emu_bg.eden_slot_paths(args.slot)["gdb_port"]
                extra["Debugging"] = {"use_gdbstub\\default": "false", "use_gdbstub": "true",
                                      "gdbstub_port\\default": "false", "gdbstub_port": str(gdb_port)}
            for kv in getattr(args, "eden_set", None) or []:   # --eden-set Section/key=value (experiments)
                key, _, value = kv.partition("=")
                section, _, key = key.partition("/")
                extra.setdefault(section, {}).update({key + "\\default": "false", key: value})
            if args.gpu and getattr(args, "dump_shaders", False):
                extra.setdefault("Debugging", {}).update({"gpu_log_shader_dumps\\default": "false", "gpu_log_shader_dumps": "true"})
            env = dict(os.environ, **emu_bg.eden_slot_env(args.slot, gpu=args.gpu, fast=args.fast, extra=extra))
            if not args.hid:
                env["SMASH_NO_HID"] = "1"
            if args.gpu:   # the probes build renders into a window-less Vulkan surface (draw log EDEN_DRAWLOG*, --shot-at)
                env["EDEN_HEADLESS_VK"] = "1"
        else:
            # the shared profile (--shared): as before the slots, SDL's dummy driver on a volume-0 sink
            env = dict(os.environ, EDEN_PROBE_DIR=PROBE_DIR, EDEN_NO_GC_ADAPTER="1", SDL_AUDIODRIVER="dummy",
                       SDL_JOYSTICK_HIDAPI="0", **({} if args.hid else {"SMASH_NO_HID": "1"}), QT_QPA_PLATFORM="offscreen",
                       XDG_CONFIG_HOME=emu_bg.eden_qt_headless_config(gpu=args.gpu))
            if args.gpu:
                env["EDEN_HEADLESS_VK"] = "1"
                if getattr(args, "dump_shaders", False):   # gpu_log_shader_dumps in a private copy of the headless config (no window needed)
                    xdg = os.path.join(os.path.dirname(env["XDG_CONFIG_HOME"]), "eden-headless-qt-gpu-dump")
                    os.makedirs(os.path.join(xdg, "eden"), exist_ok=True)
                    with open(os.path.join(env["XDG_CONFIG_HOME"], "eden/qt-config.ini")) as f:
                        text = f.read()
                    text = emu_bg._ini_set(text, "Debugging", {"gpu_log_shader_dumps\\default": "false", "gpu_log_shader_dumps": "true"})
                    with open(os.path.join(xdg, "eden/qt-config.ini"), "w") as f:
                        f.write(text)
                    env["XDG_CONFIG_HOME"] = xdg
            if getattr(args, "gdb", None):
                # Eden's -d option has no argument in its getopt string (it crashes): the stub is switched on in a private config copy
                gdb_port = 6571
                xdg = os.path.join(os.path.dirname(env["XDG_CONFIG_HOME"]), "eden-headless-qt-gdb")
                os.makedirs(os.path.join(xdg, "eden"), exist_ok=True)
                with open(os.path.join(env["XDG_CONFIG_HOME"], "eden/qt-config.ini")) as f:
                    text = f.read()
                text = emu_bg._ini_set(text, "Debugging", {"use_gdbstub\\default": "false", "use_gdbstub": "true",
                                                           "gdbstub_port\\default": "false", "gdbstub_port": "6571"})
                with open(os.path.join(xdg, "eden/qt-config.ini"), "w") as f:
                    f.write(text)
                env["XDG_CONFIG_HOME"] = xdg
        log = jobs[0][1] + ".eden.log"
        with open(log, "w") as lf:
            proc = subprocess.Popen([args.eden_headless, "-g", args.game], env=env, stdout=lf, stderr=lf,
                                    start_new_session=True)
        if getattr(args, "slot", None) is not None:
            emu_bg.eden_slot_set_pid(args.slot, proc.pid)
        if gdb_port:
            subprocess.Popen([sys.executable, os.path.join(HERE, "gdbwatch.py"), str(gdb_port), PROBE_DIR, jobs[0][1] + ".gdb"],
                             stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT, start_new_session=True)
        winwatch = ensure_winwatch()
        if not winwatch:
            proc.kill()
            sys.exit("run_probe: --headless needs winwatch (clang) for its window check")
        watchdog = threading.Thread(target=window_watchdog, args=(winwatch, proc, wstate), daemon=True)
        watchdog.start()
    elif getattr(args, "bg", False):
        # the agent copy, launched in the background with `open -g` (never activated, no Dock icon), with private
        # settings muted at volume 0 and the GameCube adapter left alone (tools/emu_bg.py)
        sys.path.insert(0, os.path.join(HERE, "../../tools"))
        import emu_bg
        xdg = emu_bg.eden_trace_config()
        if getattr(args, "dump_shaders", False):
            xdg = emu_bg.eden_shaderdump_config()
        extra = {"EDEN_PROBE_DIR": PROBE_DIR, "XDG_CONFIG_HOME": xdg, "EDEN_NO_GC_ADAPTER": "1", "SDL_AUDIODRIVER": "dummy"}
        if not args.hid:
            extra["SMASH_NO_HID"] = "1"   # no SDL joystick/HID init (probes branch), so a wedged game-controller daemon cannot hang the boot
        if os.environ.get("EDEN_DRAWLOG"):   # probes branch: the draw log and its options (EDEN_DRAWLOG_EVERY / _DETAIL / _FROM / _TO / _FS / _CAM)
            extra.update({k: v for k, v in os.environ.items() if k.startswith("EDEN_DRAWLOG")})
        if getattr(args, "xdg", None):   # a private config (tools/ult_fxshot.py: speed limit, SDL dummy audio)
            extra.update({"XDG_CONFIG_HOME": args.xdg, "SDL_AUDIODRIVER": "dummy", "SDL_JOYSTICK_HIDAPI": "0"})
        log = jobs[0][1] + ".eden.log"
        pid = emu_bg.launch(emu_bg.eden_bundle(), ["-g", args.game], extra, log, hidden=False)
        if not pid:
            print(f"run_probe: Eden didn't start (log {log})")
            return [("failed", 0, 0.0)] * len(jobs)
        proc = emu_bg.Proc(pid)
    else:
        if not args.hid:
            env["SMASH_NO_HID"] = "1"
        proc = subprocess.Popen([args.eden, "-g", args.game], env=env, stdout=subprocess.DEVNULL,
                                stderr=subprocess.DEVNULL, start_new_session=True)
    failed = os.path.join(RUN_DIR, "failed")
    shots_taken = set()
    hold = {"at": None, "shots": sorted(float(s) for s in (getattr(args, "hold_shots", None) or "").split(",") if s), "n": 0}
    keep = False
    park = {"at": None, "go": False}   # --park-secs: when the plugin said it waits, and whether it was told to go
    try:
        while len(results) < len(jobs) and time.time() - last < args.timeout:
            k = len(results)
            if getattr(args, "menu_hold", None):
                status = hold_step(args, hold, proc)
                if status:
                    results.append((status, jobs[k][2] if status == "done" else 0, time.time() - last))
                    continue
                time.sleep(0.05)
                continue
            if getattr(args, "park_secs", None) is not None and not park["go"]:
                if park["at"] is None and read_text(os.path.join(PROBE_DIR, "parked")).strip() == "1":
                    park["at"] = time.time()
                    print(f"run_probe: parked at the match's start {park['at'] - start:.1f} s after the launch", flush=True)
                if park["at"] is not None and time.time() - park["at"] >= args.park_secs:
                    open(os.path.join(RUN_DIR, "park.go"), "w").close()
                    park["go"] = True
                    print(f"run_probe: go after {time.time() - park['at']:.1f} s parked", flush=True)
            if os.path.exists(os.path.join(RUN_DIR, f"done_{k}")):
                # the plugin closes the trace before it writes done_<k>; a trace still short of its ticks gets a moment
                # (this used to be a fixed 0.5 s wait on every script)
                out = jobs[k][1]
                for _ in range(20):
                    shutil.copy(os.path.join(RUN_DIR, f"trace_{k}.jsonl"), out)
                    lines = sum(1 for _ in open(out))
                    if lines >= jobs[k][2]:
                        break
                    time.sleep(0.1)
                now = time.time()
                results.append(("done", lines, now - last))
                print(f"run_probe: {jobs[k][0]}: {lines} ticks in {now - last:.0f} s -> {out}", flush=True)
                last = now
                continue
            shots_pending = shots_due(args, jobs[k][1], RUN_DIR, k, shots_taken)
            if os.path.exists(failed):
                print("run_probe: " + open(failed).read().strip())
                break
            if proc.poll() is not None:
                print(f"run_probe: eden exited ({proc.returncode})")
                break
            if getattr(args, "shots", None) and shot_loop(args, k):
                continue
            time.sleep(0.05 if shots_pending else 0.1)   # (a few stat calls: 0.5 s here cost 0.25 s a run on average)
        if len(results) == len(jobs) and args.keep_open:
            keep = True
            print("run_probe: Eden left running")
    finally:
        if not keep:
            stop_eden(proc)
        if headless:
            wstate["stop"] = True
            if wstate["bad"]:
                print(f"run_probe: ABORT: the headless process owned an on-screen window ({wstate['bad']})")
                sys.exit(2)
            print(f"run_probe: headless: at most {wstate['seen']} window(s) of the process seen, none on screen")
    log = os.path.join(PROBE_DIR, "debug.log")
    if os.path.exists(log):
        shutil.copy(log, jobs[0][1] + ".log")
    rd = os.path.join(PROBE_DIR, "rd")
    if getattr(args, "rdump", None) and os.path.isdir(rd):
        shutil.rmtree(jobs[0][1] + ".rd", ignore_errors=True)
        shutil.copytree(rd, jobs[0][1] + ".rd")
    while len(results) < len(jobs):
        results.append(("failed" if os.path.exists(failed) else "timeout", 0, time.time() - last))
    return results


HOLD_NEEDLE = {"rules": "MeleeRuleScene", "css": "CharaSelectScene"}   # --menu-hold: the scene registration that marks the screen ([hold <screen>])


def hold_step(args, hold, proc):
    """--menu-hold: wait for the plugin's `scene+` line naming the screen's scene (debug.log), then take a screenshot
    `--hold-shots` seconds after it (<--shot-dir>/hold_<screen>_<S>s.png). Returns "done" after the last one (Eden is
    stopped by the caller), "failed" if Eden exits, else None. The draw log (EDEN_DRAWLOG*) runs meanwhile; nothing ties a
    shot to a logged frame, so match them by content (research/ui_backdrops.md, the Smash mode's triangles)."""
    if proc.poll() is not None:
        print(f"run_probe: eden exited ({proc.returncode})")
        return "failed"
    if hold["at"] is None:
        needle = HOLD_NEEDLE.get(args.menu_hold, args.menu_hold)
        if any(l.startswith("scene+ [") and needle in l for l in read_text(os.path.join(PROBE_DIR, "debug.log")).splitlines()):
            hold["at"] = time.time()
            print(f"run_probe: {needle} registered; holding", flush=True)
        return None
    if hold["n"] >= len(hold["shots"]):
        return "done" if time.time() - hold["at"] >= (args.hold_secs or 0) else None
    s = hold["shots"][hold["n"]]
    if time.time() - hold["at"] < s:
        return None
    png = os.path.join(PROBE_DIR, "shot.png")
    if os.path.exists(png):
        os.remove(png)
    open(os.path.join(PROBE_DIR, "shot.req"), "w").close()
    for _ in range(300):
        time.sleep(0.05)
        try:
            with open(png, "rb") as pf:   # complete once its IEND chunk is there
                pf.seek(-12, 2)
                if pf.read(12)[4:8] == b"IEND":
                    break
        except OSError:
            pass
    else:
        print(f"run_probe: no shot at {s} s")
    if os.path.exists(png):
        os.makedirs(args.shot_dir, exist_ok=True)
        dst = os.path.join(args.shot_dir, f"hold_{args.menu_hold}_{s:g}s.png")
        shutil.copy(png, dst)
        print(f"run_probe: hold shot {time.time() - hold['at']:.2f} s after the scene -> {dst}", flush=True)
    hold["n"] += 1
    return None


def shot_loop(args, k):
    """--shots OUTDIR --shot-ticks A-B: save Eden's screen into OUTDIR (real renderer: --bg with --xdg a config of one) once for every
    trace tick in A..B, OUTDIR/shot_<tick>.png. The run flags `flush` (the plugin flushes its trace every tick) and `hold` ("A ms": from
    tick A the plugin waits ms after every traced tick, plugin/src/trace.rs) make a tick last longer than a shot takes (Eden writes the
    PNG in about 3 s): when a new tick's line is there the host asks for the screen (the probe's shot.req) and files the shot under the
    tick the trace had when it asked. Past B it creates run/release, which ends the waits. Returns True when it did something."""
    a, b = (int(x) for x in args.shot_ticks.split("-"))
    tp = os.path.join(RUN_DIR, f"trace_{k}.jsonl")
    try:
        with open(tp, "rb") as f:
            lines = f.read().count(b"\n")
    except OSError:
        return False
    st = shot_loop.__dict__.setdefault("st", {"done": -1})
    tick = lines - 1
    if tick < a or tick == st["done"]:
        return False
    if tick > b:
        open(os.path.join(RUN_DIR, "release"), "w").close()
        return False
    png, req = os.path.join(PROBE_DIR, "shot.png"), os.path.join(PROBE_DIR, "shot.req")
    if os.path.exists(png):
        os.remove(png)
    open(req, "w").close()
    st["done"] = tick
    for _ in range(3000):
        time.sleep(0.01)
        try:
            with open(png, "rb") as f:   # complete once its IEND chunk is there
                f.seek(-12, 2)
                if f.read(12)[4:8] == b"IEND":
                    break
        except OSError:
            pass
    else:
        print(f"run_probe: no shot at tick {tick}")
        return True
    os.makedirs(args.shots, exist_ok=True)
    shutil.copy(png, os.path.join(args.shots, f"shot_{tick:04d}.png"))
    return True


def shots_due(args, out, run_dir, k, taken):
    """--shot-at: take the screenshots whose tick the trace has reached. True while some are still to come."""
    ticks = sorted(int(t) for t in (getattr(args, "shot_at", None) or "").split(",") if t)
    if not ticks or not args.shot_dir:
        return False
    todo = [t for t in ticks if (k, t) not in taken]
    if not todo:
        return False
    try:
        n = sum(1 for _ in open(os.path.join(run_dir, f"trace_{k}.jsonl")))
    except OSError:
        return True
    if n >= todo[0]:
        png = os.path.join(PROBE_DIR, "shot.png")
        if os.path.exists(png):
            os.remove(png)
        open(os.path.join(PROBE_DIR, "shot.req"), "w").close()
        for _ in range(100):
            time.sleep(0.1)
            if os.path.exists(png) and os.path.getsize(png) > 0:
                # Eden writes the PNG slowly: wait until it ends with its IEND chunk (a copy taken before is cut off)
                for _ in range(100):
                    try:
                        with open(png, "rb") as pf:
                            pf.seek(-12, 2)
                            if pf.read(12)[4:8] == b"IEND":
                                break
                    except OSError:
                        pass
                    time.sleep(0.1)
                os.makedirs(args.shot_dir, exist_ok=True)
                dst = os.path.join(args.shot_dir, f"{os.path.splitext(os.path.basename(out))[0]}_t{todo[0]}.png")
                shutil.copy(png, dst)
                print(f"run_probe: frame at trace line {n} (asked for tick {todo[0]}) -> {dst}", flush=True)
                break
        taken.add((k, todo[0]))
    return True


def make_vs_patch(args):
    """One menu-route run dumps the settings global at the hand-over to the match; one demo-route run
    dumps it where the title launches the demo; make_vs_patch.py diffs them."""
    import copy
    print("run_probe: making the demo route's VS patch (one menu run, one demo run)", flush=True)
    script = os.path.join(HERE, "../../tests/ultimate/movement_mario.txt")
    tmp = os.path.join(BUILD, "vs_patch_work")
    os.makedirs(tmp, exist_ok=True)
    a = copy.copy(args)
    a.demo, a.flags, a.keep_open = False, ["menu_dump"], False
    run_boot(a, [(script, os.path.join(tmp, "menu.jsonl"), 5)])
    shutil.copy(os.path.join(PROBE_DIR, "menu_handover.bin"), os.path.join(tmp, "menu_handover.bin"))
    a.demo, a.flags, a.vs_patch = True, ["baseline"], None
    run_boot(a, [(script, os.path.join(tmp, "demo.jsonl"), 5)])
    shutil.copy(os.path.join(PROBE_DIR, "baseline.bin"), os.path.join(tmp, "baseline.bin"))
    subprocess.run([sys.executable, os.path.join(HERE, "make_vs_patch.py"), os.path.join(tmp, "menu_handover.bin"),
                    os.path.join(tmp, "baseline.bin"), args.vs_patch], check=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("paths", nargs="+", help="SCRIPT OUT.jsonl, or with --session: SCRIPT...")
    ap.add_argument("--session", metavar="OUTDIR",
                    help="run every SCRIPT, writing OUTDIR/<name>.jsonl (one Eden launch each; with --menu, scripts "
                         "with the same fighters and stage share a boot and the match is restarted between them)")
    ap.add_argument("--ticks", type=int, default=960, help="ticks per script unless its header says --ticks N")
    ap.add_argument("--seed", default="0x5EED5EED", help="match RNG seed, or 'keep' for the game's own")
    ap.add_argument("--timeout", type=float, default=600, help="seconds allowed per script (boot included)")
    ap.add_argument("--eden", default=os.path.join(HOME, "emulator_codebases/eden/build/bin/eden.app/Contents/MacOS/eden"))
    ap.add_argument("--game", default=os.path.join(os.path.expandvars("$SM_GAMEDATA_DIR"), "ultimate_13.0.2.nsp"))
    ap.add_argument("--retries", type=int, default=2, help="demo route: launches again after Eden exits or times out")
    ap.add_argument("--no-build", action="store_true", help="use the already built plugin")
    ap.add_argument("--menu", action="store_true", help="drive the menus (the fallback route) instead of taking over the attract demo")
    ap.add_argument("--demo", action="store_true", help=argparse.SUPPRESS)
    ap.add_argument("--menu-hold", metavar="SCREEN",
                    help="drive the menus to a screen ([hold SCREEN] in menu_ultimate.txt; 'rules' = the Smash mode screen) and stay "
                         "there, no match: for the draw log (EDEN_DRAWLOG*) and --hold-shots. SCRIPT is ignored, OUT names the logs")
    ap.add_argument("--hold-shots", metavar="S1,S2,...", help="--menu-hold: screenshots S seconds after the screen's scene "
                    "registration, into --shot-dir (a real renderer: --headless --gpu)")
    ap.add_argument("--hold-secs", type=float, default=0, help="--menu-hold: stay at least this long after the registration")
    ap.add_argument("--vs-patch", default=VS_PATCH, help="demo route: settings patch applied when the demo launches (made once if missing)")
    ap.add_argument("--hooklist", help="research: file of main offsets to watch the melee settings from")
    ap.add_argument("--rsearch", help="research: lines `<tick> <port> <x> <y> <z> <tol> <depth> <scan hex>` walk the fighter's pointers for a float triple (plugin/src/research.rs), hits in <out>.log")
    ap.add_argument("--rdump", help="research: memory dump lines for the plugin (plugin/src/research.rs); copied to <out>.rd/")
    ap.add_argument("--gdb", metavar="FILE", help="research: lines `<tick> <port> <expr> <len hex>` (plugin/src/research.rs tick_gdb): at that tick a GDB client (gdbwatch.py) puts a write watchpoint on the address; needs --headless; hits go to <out>.gdb")
    ap.add_argument("--ik", metavar="T0-T1", help="research: log the leg IK operator's calls on these ticks (plugin/src/ik.rs)")
    ap.add_argument("--pair", metavar="T0-T1", help="research: log the hit loop's pair tests on these ticks into <out>.log as `pl` lines (plugin/src/pairlog.rs)")
    ap.add_argument("--wlog", metavar="NAMES", nargs="?", const="",
                    help="research: log every AttackModule power_mul_status write (`wl.pms`) and the WorkModule::get_param_float calls for these param names (space separated, `wl.pf`) into <out>.log (plugin/src/wlog.rs)")
    ap.add_argument("--soundlog", action="store_true",
                    help="log the game's sound module calls (play_se, play_status_se, play_hit_se ...) per tick into <out>.log as `snd {json}` lines (plugin/src/soundlog.rs)")
    ap.add_argument("--fxlog", action="store_true",
                    help="log the game's effect requests (EffectModule req / req_on_joint / req_follow / kill ...) per tick into <out>.log as `fxl {json}` lines (plugin/src/fxlog.rs)")
    ap.add_argument("--fx-suppress", metavar="HASHES",
                    help="research: comma-separated effect hashes (0x102ceebe25 ...) whose requests the plugin turns into `null`, for a recording of the scene without them (a background for tools/ult_fxdiff.py); implies the fx hooks")
    ap.add_argument("--research", action="store_true", help="enable the plugin's research hooks (scene framework logging)")
    ap.add_argument("--keep-open", action="store_true", help="leave Eden running after the last trace (research; dev.py)")
    ap.add_argument("--hid", action="store_true",
                    help="leave SDL's joystick/HID init on (default: the run sets SMASH_NO_HID=1 and Eden skips it; a wedged "
                         "macOS gamecontrollerd otherwise hangs every Eden boot)")
    ap.add_argument("--headless", action="store_true",
                    help="no window at all: the patched Qt Eden on Qt's offscreen platform in an isolated slot (NOTES.md 'Slots', "
                         "several at once), the trace mode (EDEN_TRACE_FAST: null renderer, paced null audio sink, no frame "
                         "limiter); private settings, a read-only window check while it runs")
    ap.add_argument("--gpu", action="store_true",
                    help="--headless with the real (Vulkan) renderer on a window-less surface (probes build of Eden, EDEN_HEADLESS_VK): "
                         "nothing on screen, but the draw log (EDEN_DRAWLOG*, NOTES.md 'Draw log') and --shot-at work")
    ap.add_argument("--slot", type=int, metavar="N",
                    help="--headless: run in isolated slot N (default: the first free one, waiting while all are busy; "
                         "NOTES.md 'Slots')")
    ap.add_argument("--shared", action="store_true",
                    help="--headless on the shared profile (~/.local/share/eden) as before the slots: one Eden at a time, "
                         "hold /tmp/smashengine/eden.lock.d; SDL's dummy audio driver, the frame limiter on")
    ap.add_argument("--slot-wait", type=float, default=1800, help="--headless: seconds to wait for a free slot")
    ap.add_argument("--eden-set", action="append", metavar="SECTION/KEY=VALUE",
                    help="--headless in a slot: one more Eden setting in the slot's config (qt-config.ini), e.g. "
                         "Core/use_multi_core=false; repeatable")
    ap.add_argument("--no-fast", dest="fast", action="store_false",
                    help="--headless in a slot without EDEN_TRACE_FAST and the null audio sink: the frame limiter on, SDL's "
                         "dummy driver (comparisons with the old mode)")
    ap.add_argument("--eden-headless", default=EDEN_HEADLESS,
                    help="--headless: the patched Eden bundle's executable (built by build_headless_eden.sh)")
    ap.add_argument("--bg", action="store_true",
                    help="never take the focus: run Eden from its background agent copy (tools/emu_bg.py) with private "
                         "settings muted at volume 0 (emu_bg.eden_trace_config) and the GameCube adapter left alone")
    ap.add_argument("--xdg", help="--bg: a private XDG_CONFIG_HOME (an Eden config) in place of the muted trace one; SDL's dummy audio")
    ap.add_argument("--shots", metavar="OUTDIR", help="--bg: save Eden's screen into OUTDIR while the tick is in --shot-ticks (shot_loop)")
    ap.add_argument("--shot-ticks", metavar="A-B")
    ap.add_argument("--shot-ms", type=int, default=3500, help="--shots: the plugin's wait after every tick from A on (a shot takes about 3 s)")
    ap.add_argument("--shot-at", metavar="T1,T2,...",
                    help="reference frames (a real renderer: use with --bg, or the plain windowed run): when the trace reaches "
                         "each tick, ask Eden for shot.req and copy the emulated screen to <--shot-dir>/<out>_t<T>.png. "
                         "With --headless only together with --gpu (the null renderer draws nothing)")
    ap.add_argument("--shot-dir", help="--shot-at: where the PNGs go (game data: keep it out of the repo)")
    ap.add_argument("--park-secs", type=float, metavar="S",
                    help="the warm pool's wait (plugin/src/park.rs): the match waits at its first fighter frame, and is told to "
                         "go S seconds after the plugin says it waits (tests: a parked match must trace as a cold one)")
    ap.add_argument("--dump-shaders", action="store_true",
                    help="--bg: also turn on Eden's gpu_log_shader_dumps (SPIR-V of every shader it builds, into Eden's dump "
                         "folder); uses its own private settings copy")
    args = ap.parse_args()
    if args.shots:
        args.flags = []

    if args.session:
        os.makedirs(args.session, exist_ok=True)
        pairs = [(p, os.path.join(os.path.abspath(args.session), os.path.splitext(os.path.basename(p))[0] + ".jsonl"))
                 for p in args.paths]
    else:
        if len(args.paths) != 2:
            sys.exit("run_probe: give SCRIPT OUT.jsonl, or --session OUTDIR SCRIPT...")
        pairs = [(args.paths[0], os.path.abspath(args.paths[1]))]
        args.ticks = args.ticks if "--ticks" in sys.argv else script_ticks(open(pairs[0][0]).read(), args.ticks)

    sys.path.insert(0, os.path.join(HERE, "../../tools"))
    import emu_bg
    import signal
    for sig in (signal.SIGTERM, signal.SIGHUP):   # (so the finally blocks stop our Eden and free the slot when we are stopped)
        signal.signal(sig, lambda signum, frame: sys.exit(128 + signum))
    if args.headless and not args.shared:
        # an isolated slot: its own profile, so neither the owner's Eden nor other runs (other slots) are in the way
        if args.slot is None and args.keep_open:
            sys.exit("run_probe: --keep-open with a slot needs --slot N (so dev.py knows the profile), or --shared")
        args.slot = emu_bg.eden_slot_acquire(args.slot, wait=args.slot_wait)
        if args.slot is None:
            sys.exit("run_probe: no Eden slot came free")
        set_profile(emu_bg.eden_slot_prepare(args.slot)["eden"])
        args.fast = args.fast and emu_bg.eden_has_fast(args.eden_headless)
        print(f"run_probe: slot {args.slot} ({EDEN_DATA}){' fast' if args.fast and not args.gpu else ''}", flush=True)
    else:
        args.slot = None
        if eden_running():
            sys.exit("run_probe: an Eden instance is already running on the shared profile (one at a time; --headless runs "
                     "use an isolated slot instead)")
    try:
        return run_all(args, pairs)
    finally:
        if args.slot is not None and not args.keep_open:
            emu_bg.eden_slot_release(args.slot)


def run_all(args, pairs):
    build_and_install(args.no_build)
    args.demo = not args.menu and not args.menu_hold
    args.flags = ["flush"] if args.shots else []
    if args.fxlog:
        args.flags.append("fxlog")
    if args.soundlog:
        args.flags.append("soundlog")
    if args.demo and not os.path.exists(args.vs_patch):
        make_vs_patch(args)

    boots = []
    for p, out in pairs:
        text = open(p).read()
        ticks = args.ticks if not args.session else script_ticks(text, args.ticks)
        # menu route: scripts with the same fighters and stage share a boot (rematch between them);
        # demo route: one launch per script (the takeover happens straight from boot)
        if args.menu and boots and boots[-1][0] == script_key(text):
            boots[-1][1].append((p, out, ticks))
        else:
            boots.append((script_key(text), [(p, out, ticks)]))
    ok = True
    t0 = time.time()
    for key, jobs in boots:
        results = run_boot(args, jobs)
        # Eden on macOS occasionally aborts during boot (exit -6, about one launch in eight); a
        # demo-route script is simply launched again
        for attempt in range(args.retries):
            if args.menu or args.menu_hold or all(r[0] == "done" for r in results) or os.path.exists(os.path.join(RUN_DIR, "failed")):
                break
            print(f"run_probe: retrying {jobs[0][0]} ({attempt + 1}/{args.retries})", flush=True)
            results = run_boot(args, jobs)
        for (p, out, ticks), (status, lines, secs) in zip(jobs, results):
            if status != "done" or lines != ticks:
                print(f"run_probe: {p}: {status}, {lines}/{ticks} ticks")
                ok = False
    print(f"run_probe: {len(pairs)} script(s), {len(boots)} boot(s), {time.time() - t0:.0f} s")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
