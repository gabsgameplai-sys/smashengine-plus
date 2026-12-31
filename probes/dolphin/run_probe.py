#!/usr/bin/env python3
"""Run a Dolphin probe headlessly: one script in, one JSONL trace out.

    probes/dolphin/run_probe.py --iso $SM_GAMEDATA_DIR/melee_usa.iso \
        --inputs tests/melee/fox_movement.txt --out /tmp/fox.jsonl [--ticks N]

Uses ~/emulator_codebases/dolphin (branch `probes`, built with -DENABLE_NOGUI=ON) and the probe
module from build-dolphin/ (cmake -S probes/dolphin -B build-dolphin -G Ninja). Every run gets
a fresh private Dolphin user directory with settings chosen for determinism and speed:
single-core, no speed limit, Null video, no audio output, no memory cards, fixed RTC, cheats
off, standard controllers in all four ports (the probe overwrites their data every tick).

Frame capture (Melee):

    run_probe.py --iso ... --inputs tests/melee/hits_jab.txt --out DIR/trace.jsonl \
        --frames 196-236,250 --frames-out DIR [--scale 2]

saves DIR/tick_<T>.png (T in decimal, not padded) for every listed tick T: the frame the game
drew right after tick T's logic, i.e. the picture of the state that trace line "tick": T
describes. The probe pairs each EFB->XFB copy (GXCopyDisp, tagged with the tick whose logic just
ran) with the VI present of that XFB and saves it there; DIR/frames.log lists every present with
its tick, plus ticks that had no frame (lag frames) or were requested past the traced ticks
(raise --ticks). Video runs on Metal with no window (Dolphin's headless platform), at the
game's own XFB size (640x480 at --scale 1, 1280x960 at --scale 2), without post-processing,
widescreen hack or OSD; the copy filter (deflicker) and dithering are left as the hardware does
them. The trace is byte-identical to a run without capture.

Gecko codes (research; e.g. Melee with a controller-fix codeset, tests/melee/ucf/):

    run_probe.py --iso ... --inputs tests/melee/ucf/ucf_dashback_30.txt --out /tmp/t.jsonl --gecko CODES

writes CODES (Dolphin's [Gecko] lines: `$Name`, then the code's lines) as the game's ini in the private user dir with every
code enabled and cheats on, and runs the nogui binary from a bundle-shaped folder so Dolphin finds Sys/codehandler.bin.
Code lists may live inside or outside the repo.
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
DOLPHIN = os.path.expanduser("~/emulator_codebases/dolphin/build/Binaries/dolphin-emu-nogui")
MODULE = os.path.join(ROOT, "build-dolphin", "libdprobe.so")
BUILD_DEFAULT = os.path.join(os.environ.get("SMDEV_OUT", "/tmp/smashengine/dev"), "build-dolphin")


def fresh_module():
    """The probe module, built from THIS checkout's probes/dolphin into $SMDEV_OUT/build-dolphin when missing or older than
    its sources. A shared or stale libdprobe.so fails with "dprobe: ABI mismatch" (or rejects `dummy` lines); a worktree has
    no build-dolphin of its own (docs/PORTING.md section 10)."""
    so = os.path.join(BUILD_DEFAULT, "libdprobe.so")
    srcs = [os.path.join(HERE, f) for f in os.listdir(HERE) if f.endswith((".c", ".h", ".txt"))]
    if not os.path.exists(so) or any(os.path.getmtime(x) > os.path.getmtime(so) for x in srcs):
        print("building the Dolphin probe module into " + BUILD_DEFAULT, file=sys.stderr)
        subprocess.run(["cmake", "-S", HERE, "-B", BUILD_DEFAULT, "-G", "Ninja"], check=True, stdout=subprocess.DEVNULL)
        subprocess.run(["cmake", "--build", BUILD_DEFAULT], check=True, stdout=subprocess.DEVNULL)
    return so


DOLPHIN_INI = """[Core]
CPUThread = False
EmulationSpeed = 0.00000000
SlotA = 255
SlotB = 255
SerialPort1 = 255
SIDevice0 = 6
SIDevice1 = 6
SIDevice2 = 6
SIDevice3 = 6
EnableCustomRTC = True
CustomRTCValue = 0x386D4380
EnableCheats = False
SkipIPL = True
DSPHLE = True
MMU = False
FastDiscSpeed = False
[DSP]
Backend = No Audio Output
Volume = 0
[Interface]
ConfirmStop = False
UsePanicHandlers = False
OnScreenDisplayMessages = False
[Analytics]
PermissionAsked = True
Enabled = False
[AutoUpdate]
UpdateTrack =
[General]
UseDiscordPresence = False
"""

# Only written for a real video backend (frame capture). Settings chosen for faithfulness: native
# or 2x internal resolution, no MSAA/SSAA, no widescreen hack, no post-processing, hardware copy
# filter and color depth, synchronous shader compilation (nothing skipped while shaders build),
# VI-timed XFB presentation (no immediate XFB).
GFX_INI = """[Settings]
InternalResolution = {scale}
MSAA = 1
SSAA = False
wideScreenHack = False
ShaderCompilationMode = 0
WaitForShadersBeforeStarting = False
ShowFPS = False
[Enhancements]
PostProcessingShader =
ForceTrueColor = False
DisableCopyFilter = False
[Hacks]
ImmediateXFBEnable = False
SkipDuplicateXFBs = True
"""


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--iso", required=True)
    ap.add_argument("--inputs", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--ticks", type=int)
    ap.add_argument("--symbols", help="symbol map for naming RNG call sites")
    ap.add_argument("--dolphin", default=DOLPHIN)
    ap.add_argument("--module", default=None, help="libdprobe.so (default: built fresh from this checkout into $SMDEV_OUT/build-dolphin)")
    ap.add_argument("--cpu-core", type=int, help="Dolphin CPUCore (0 interpreter, 4 JIT arm64, 5 cached interp)")
    ap.add_argument("--timeout", type=float, default=600, help="kill Dolphin after this many seconds")
    ap.add_argument("--keep-user", action="store_true", help="keep the temporary Dolphin user dir")
    ap.add_argument("--dump-audio", metavar="DIR",
                    help="dump the DSP's mixed output (Dolphin's DumpAudio, silence kept) to DIR/<inputs>.dsp.wav")
    ap.add_argument("--video", help="Dolphin video backend (default Null; Metal when capturing frames)")
    ap.add_argument("--frames", metavar="SPEC",
                    help="capture the frames of these ticks, e.g. 200-235,250,260-262 (needs --frames-out)")
    ap.add_argument("--frames-out", metavar="DIR", help="directory for tick_<T>.png and frames.log")
    ap.add_argument("--scale", type=int, choices=(1, 2), default=1,
                    help="internal resolution for frame capture: 1 = native (640x480), 2 = 2x")
    ap.add_argument("--menu", choices=("full", "bare"), nargs="?", const="full",
                    help="Melee: boot to the main menu instead of a match; ticks count from its backdrop (frames only); "
                         "bare: the backdrop alone (panels, cursor and text hidden)")

    ap.add_argument("--css-hold", type=int, metavar="N",
                    help="Brawl: stay N scene frames on the character select, then stop (--frames: its frames, css_<N>.png)")
    ap.add_argument("--challenger", type=int, metavar="K",
                    help="Brawl: the \"challenger approaching\" screen with hidden fighter K (1-14), then stop (--frames: its scene frames, chal_<N>.png)")
    ap.add_argument("--challenger-press", type=int, default=150, metavar="F", help="Brawl --challenger: A is pressed at scene frame F")
    ap.add_argument("--adventure", type=int, metavar="FIELDS",
                    help="Brawl: boot the Subspace Emissary instead of the title screen and run FIELDS fields, the probe pressing A (and "
                         "Start now and then) through its menus; with --frames-out, a frame every --adventure-every fields (adv_<F>.png). "
                         "--inputs names any Brawl script (unused); --out gets one line per game frame in the level: the fighters and the "
                         "Subspace enemies (status, motion, position, hit points)")
    ap.add_argument("--adventure-every", type=int, default=300, metavar="FIELDS")
    ap.add_argument("--adventure-stick", type=int, default=0, metavar="X",
                    help="Brawl --adventure: the control stick x held in the level (100 = right, so a scrolling level's enemies come on screen)")
    ap.add_argument("--no-music", action="store_true", help="Brawl --adventure: the game's music held at volume 0 (its sound effects play)")
    ap.add_argument("--adventure-level", metavar="AABBCCDD",
                    help="Brawl --adventure: the level file the first stage loads instead, by its step id in hex (03000100 = stage/adventure/030001.pac; "
                         "the file prints each byte in decimal: 16000300 = 220003.pac). BRAWL_PROBE_ADVWARP=F:X,Y[;X,Y..] carries the fighters through the level "
                         "from its frame F (brawl_probe.c)")
    ap.add_argument("--config", action="append", default=[], metavar="SYSTEM.SECTION.KEY=VALUE",
                    help="a Dolphin -C setting for this run, e.g. SYSCONF.IPL.AR=False (the Wii's 4:3 screen)")
    ap.add_argument("--gecko", metavar="FILE",
                    help="apply a Gecko code list (Dolphin's [Gecko] format: one `$Name` line per code, then its lines) "
                         "to this run: written as the game's ini in the private user dir, every code enabled, cheats on. "
                         "Research (e.g. Melee with a controller-fix codeset: research/ui/controls_plan.md 4.2.1); the "
                         "codes may live inside or outside the repo")
    ap.add_argument("--game-id", default="GALE01", help="--gecko: the game's id, the ini's name (default Melee NTSC)")
    ap.add_argument("-v", action="store_true")
    a = ap.parse_args()

    if a.module is None:
        a.module = fresh_module()
    for p in (a.inputs, a.iso, a.dolphin, a.module):
        if not os.path.exists(p):
            sys.exit(f"missing: {p}")
    if bool(a.frames) != bool(a.frames_out) and not (a.adventure and a.frames_out):
        sys.exit("--frames and --frames-out go together")
    if a.frames and not re.fullmatch(r"\d+(-\d+)?(,\d+(-\d+)?)*", a.frames):
        sys.exit(f"bad --frames spec: {a.frames}")
    video = a.video or ("Metal" if a.frames or a.frames_out else "Null")
    if a.frames and video == "Null":
        sys.exit("frame capture needs a real video backend (--video Metal or Vulkan)")
    if a.frames_out:
        os.makedirs(a.frames_out, exist_ok=True)
    for p in (a.inputs, a.out) + ((a.symbols,) if a.symbols else ()) + ((a.frames_out,) if a.frames_out else ()):
        if " " in os.path.abspath(p):
            sys.exit(f"paths with spaces aren't supported in probe args: {p}")

    user = tempfile.mkdtemp(prefix="dprobe-user-")
    os.makedirs(os.path.join(user, "Config"))
    ini = DOLPHIN_INI
    if a.cpu_core is not None:
        ini = ini.replace("[Core]\n", f"[Core]\nCPUCore = {a.cpu_core}\n")
    if a.dump_audio:
        ini = ini.replace("[DSP]\n", "[DSP]\nDumpAudio = True\nDumpAudioSilent = True\n")
    boot = a.iso
    if a.gecko:
        # (Dolphin reads <user>/GameSettings/<id>.ini: [Gecko] holds the codes, [Gecko_Enabled] names the enabled ones)
        codes = open(a.gecko).read().splitlines()
        names = [l for l in codes if l.startswith("$")]
        if not names:
            sys.exit(f"--gecko: no `$Name` code lines in {a.gecko}")
        os.makedirs(os.path.join(user, "GameSettings"))
        open(os.path.join(user, "GameSettings", a.game_id + ".ini"), "w").write(
            "[Gecko]\n" + "\n".join(codes) + "\n[Gecko_Enabled]\n" + "\n".join(names) + "\n")
        ini = ini.replace("EnableCheats = False", "EnableCheats = True")
        # Dolphin installs its Gecko handler from <Sys>/codehandler.bin, and on macOS the Sys folder is <bundle>/Contents/Resources/Sys:
        # for the bare nogui binary that is next to the binary, where the build has none (the codes are silently not applied). The run
        # gets a private bundle-shaped folder: a hard link of the binary and a link to the Qt app's Sys folder.
        sysdir = os.path.join(os.path.dirname(a.dolphin), "Dolphin.app", "Contents", "Resources", "Sys")
        if not os.path.exists(os.path.join(sysdir, "codehandler.bin")):
            sys.exit(f"--gecko: no codehandler.bin in {sysdir}")
        gbin = os.path.join(user, "gecko-bin")
        os.makedirs(os.path.join(gbin, "Contents", "Resources"))
        os.symlink(sysdir, os.path.join(gbin, "Contents", "Resources", "Sys"))
        exe = os.path.join(gbin, os.path.basename(a.dolphin))
        try:
            os.link(a.dolphin, exe)
        except OSError:
            shutil.copy2(a.dolphin, exe)
        a.dolphin = exe
        print(f"gecko: {len(names)} code(s) from {a.gecko} enabled for {a.game_id}", file=sys.stderr)
    open(os.path.join(user, "Config", "Dolphin.ini"), "w").write(ini)
    if video != "Null":
        open(os.path.join(user, "Config", "GFX.ini"), "w").write(GFX_INI.format(scale=a.scale))

    args = f"--inputs {os.path.abspath(a.inputs)} --out {os.path.abspath(a.out)}"
    if a.ticks:
        args += f" --ticks {a.ticks}"
    if a.symbols:
        args += f" --symbols {os.path.abspath(a.symbols)}"
    if a.frames:
        args += f" --frames {a.frames} --frames-out {os.path.abspath(a.frames_out)}"
    if a.menu:
        args += " --menu" if a.menu == "full" else " --menu-bare"

    if a.css_hold:
        args += f" --css-hold {a.css_hold}"
    if a.challenger:
        args += f" --challenger {a.challenger} --challenger-press {a.challenger_press}"
    if a.adventure:
        args += f" --adventure {a.adventure} --adventure-every {a.adventure_every}"
        if a.adventure_level:
            args += f" --adventure-level {a.adventure_level}"
        if a.adventure_stick:
            args += f" --adventure-stick {a.adventure_stick}"
        if a.no_music:
            args += " --no-music"
        if a.frames_out and not a.frames:
            args += f" --frames-out {os.path.abspath(a.frames_out)}"
    if a.v:
        args += " -v"
    env = dict(os.environ, DOLPHIN_PROBE=os.path.abspath(a.module), DOLPHIN_PROBE_ARGS=args)
    cmd = [a.dolphin, "-p", "headless", "-u", user, "-v", video] + [x for c in a.config for x in ("-C", c)] + ["-e", boot]
    t0 = time.time()
    try:
        r = subprocess.run(cmd, env=env, stdout=None if a.v else subprocess.DEVNULL, timeout=a.timeout)
    except subprocess.TimeoutExpired:
        print(f"timed out after {a.timeout}s", file=sys.stderr)
        r = subprocess.CompletedProcess(cmd, 124)
    dt = time.time() - t0
    if a.dump_audio:
        import glob
        dumps = sorted(glob.glob(os.path.join(user, "Dump", "Audio", "*dspdump.wav")))
        if dumps:
            os.makedirs(a.dump_audio, exist_ok=True)
            dst = os.path.join(a.dump_audio, os.path.splitext(os.path.basename(a.inputs))[0] + ".dsp.wav")
            shutil.copyfile(dumps[-1], dst)
            print(f"audio: {dst}", file=sys.stderr)
        else:
            print("audio: no DSP dump written", file=sys.stderr)
    if not a.keep_user:
        shutil.rmtree(user, ignore_errors=True)
    else:
        print(f"user dir: {user}", file=sys.stderr)
    n = sum(1 for _ in open(a.out)) if os.path.exists(a.out) else 0
    print(f"{n} ticks traced in {dt:.1f}s (dolphin exit {r.returncode})", file=sys.stderr)
    if a.frames:
        import glob
        got = len(glob.glob(os.path.join(a.frames_out, "chal_*.png" if a.challenger else "css_*.png" if a.css_hold else "tick_*.png")))
        print(f"frames: {got} PNGs in {a.frames_out} (see frames.log)", file=sys.stderr)
    if a.adventure and a.frames_out:
        import glob
        print(f"frames: {len(glob.glob(os.path.join(a.frames_out, 'adv_*.png')))} PNGs in {a.frames_out}", file=sys.stderr)
    sys.exit(r.returncode if r.returncode else (0 if n or a.css_hold or a.adventure or a.challenger else 1))


if __name__ == "__main__":
    main()
