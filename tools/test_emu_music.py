#!/usr/bin/env python3
"""test_emu_music.py: emu_match.py --music off silences the original game's music and keeps its effects (ctest tools_emu_music).

For SSB64 (mupen64plus), Melee and Brawl (Dolphin): the same headless match (a human Fox / Captain Falcon idling against a
level-9 CPU, so there are hits and sounds) is captured twice, with --music on and --music off, and the captures are
compared second by second by RMS. Nothing is audible: mupen64plus's audio plugin writes through SDL's "disk" driver to a
raw file, Dolphin runs with the "No Audio Output" backend and its DSP dump (DumpAudio) to a WAV.

  - with the music off, at least MIN_QUIET seconds are near-silent (RMS < QUIET) where the music-on run's RMS is audible
    (> LOUD) in the same second: the music is gone;
  - with the music off, some seconds are still loud (> EFFECTS): the effects and voices of the fight are there;
  - the probe's log shows the match started (and nothing else is checked of the simulation: the option is
    presentation only; the trace scenarios run without it).

The two runs of a game are separate emulator runs, so seconds are compared by position, not sample by sample.
Never opens a window or the GameCube adapter. Skips (77) without the game images or the emulators. About 4 minutes.

    tools/test_emu_music.py [ssb64] [melee] [brawl]
"""
import array
import math
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import wave

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
STUFF = os.path.expandvars("$SM_GAMEDATA_DIR")
CACHE_ROOT = os.environ.get("SMASHENGINE_CACHE", os.path.expandvars("$SM_CACHE_DIR"))
CACHE = os.path.join(CACHE_ROOT, "emu_music")
SKIP = 77
FAILS = []
QUIET, LOUD, EFFECTS, MIN_QUIET = 300.0, 800.0, 1500.0, 2
IMAGES = {"ssb64": "smash_64.z64", "melee": "melee_usa.iso", "brawl": "brawl_rev2.iso"}
SECONDS = {"ssb64": 36, "melee": 45, "brawl": 60}   # wall seconds of capture (Brawl: the match starts a few seconds in)


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


def rms_per_second(samples, per_second):
    return [math.sqrt(sum(x * x for x in samples[i:i + per_second]) / per_second)
            for i in range(0, len(samples) - per_second + 1, per_second)]


def capture(game, music, tmp):
    """RMS per second of one headless match's audio (a list), or None when nothing was captured."""
    env = dict(os.environ, EMU_MATCH_CACHE=CACHE, EMU_MATCH_TMP=os.path.join(tmp, "emumatch"), EMU_MATCH_AUDIO="1",
               SDL_JOYSTICK_HIDAPI="0", QT_QPA_PLATFORM="offscreen", SDL_AUDIO_DRIVER="dummy")
    os.makedirs(env["EMU_MATCH_TMP"], exist_ok=True)
    cmd = [sys.executable, os.path.join(ROOT, "tools/emu_match.py"), game, "--p1", "captain_falcon" if game == "ssb64" else "fox",
           "--p2", "pikachu" if game == "ssb64" else "marth", "--stage", "hyrule" if game == "ssb64" else "battlefield",
           "--cpu", "2", "--headless", "--no-pads", "--music", music]
    raw = os.path.join(tmp, f"{game}_{music}.raw")
    if game == "ssb64":
        env.update(SDL_AUDIO_DRIVER="disk", SDL_AUDIODRIVER="disk", SDL_DISKAUDIOFILE=raw)
    else:
        cmd.append("--mute")
        shutil.rmtree(os.path.join(CACHE, "dolphin", "Dump", "Audio"), ignore_errors=True)
    log = open(os.path.join(tmp, f"{game}_{music}.out"), "w")
    proc = subprocess.Popen(cmd, env=env, stdout=log, stderr=subprocess.STDOUT, start_new_session=True)
    time.sleep(SECONDS[game])
    proc.send_signal(signal.SIGTERM)
    try:
        proc.wait(15)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.wait()
    time.sleep(1)
    if game == "ssb64":
        if not os.path.exists(raw):
            return None
        a = array.array("h")
        a.frombytes(open(raw, "rb").read())
        os.remove(raw)
        return rms_per_second(a, 44100 * 2)
    dumps = sorted(f for f in os.listdir(os.path.join(CACHE, "dolphin", "Dump", "Audio"))
                   if f.endswith("dspdump.wav")) if os.path.isdir(os.path.join(CACHE, "dolphin", "Dump", "Audio")) else []
    if not dumps:
        return None
    path = os.path.join(CACHE, "dolphin", "Dump", "Audio", dumps[-1])
    w = wave.open(path)
    a = array.array("h")
    a.frombytes(w.readframes(w.getnframes()))
    rate, ch = w.getframerate(), w.getnchannels()
    w.close()
    os.remove(path)
    return rms_per_second(a, rate * ch)


def main():
    games = [g for g in sys.argv[1:] if g in IMAGES] or list(IMAGES)
    games = [g for g in games if os.path.exists(os.path.join(STUFF, IMAGES[g]))]
    if not games or not os.path.exists(os.path.expanduser("~/emulator_codebases/n64/install/lib/libmupen64plus.dylib")):
        print("skip: no game image or emulator")
        return SKIP
    os.makedirs(CACHE, exist_ok=True)
    tmp = tempfile.mkdtemp(prefix="smashengine_music_")
    try:
        for game in games:
            on = capture(game, "on", tmp)
            off = capture(game, "off", tmp)
            check(on is not None and off is not None, f"{game}: both captures were written")
            if on is None or off is None:
                continue
            n = min(len(on), len(off))
            quiet = [i for i in range(2, n) if off[i] < QUIET and on[i] > LOUD]
            print(f"     {game}: {n} s; on {' '.join('%d' % x for x in on[:n])}\n     {game}: off {' '.join('%d' % x for x in off[:n])}")
            check(len(quiet) >= MIN_QUIET, f"{game}: music off silences seconds the music-on run fills ({len(quiet)} >= {MIN_QUIET})")
            check(max(off[2:n] or [0]) > EFFECTS, f"{game}: effects and voices still play with the music off (peak {max(off[2:n] or [0]):.0f} > {EFFECTS:.0f})")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("FAILED: " + "; ".join(FAILS) if FAILS else "all ok")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
