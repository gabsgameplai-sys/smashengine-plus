#!/usr/bin/env python3
"""test_app_narrator.py: the MLG theme's narrator in a scripted match of each game (ctest tools_app_narrator), headless, nothing audible.

For each game whose data opens, a quick match on the theme (night: SM_NIGHT=1) rendered offline (--screenshot --audio-wav):
  - every call of the game's countdown (sm_start.c) is spoken by the theme's narrator ("audio: narrator Daniel (theme): ..."), once, and none by
    the game's own announcer ("audio: narrator <game>: ..."): the games' announcer voices never started;
  - the output isn't silent;
  - with the voice's clips missing (the theme names a voice this machine lacks), the same match plays the game's own announcer and nothing
    from the theme's.
The WAV of each match is kept under $NARRATOR_OUT (the countdown, offline) when set.
Skips (77) without the Daniel clips, the binary or a game to start.

    tools/test_app_narrator.py [SMASHENGINE]
"""
import os, re, shutil, subprocess, sys, tempfile, wave

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SKIP = 77
FAILS = []
# (game key, --games name, ticks to render: past GO and the "go" call, calls the countdown makes): sm_start.c's tables
GAMES = [("ssb64", 460, ["3", "2", "1", "go"]), ("melee", 330, ["ready", "go"]), ("brawl", 330, ["3", "2", "1", "go"]),
         ("sm4sh", 360, ["3", "2", "1", "go"]), ("ultimate", 360, ["3", "2", "1", "go"])]
THEME = "MLG 420 BLAZE IT"


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


def peak(path):
    w = wave.open(path)
    data = w.readframes(w.getnframes())
    return max((abs(int.from_bytes(data[i:i + 2], "little", signed=True)) for i in range(0, len(data), 2)), default=0) if w.getsampwidth() == 2 else None


def run(exe, tmp, game, ticks, themes_dir, name):
    lib = os.path.join(tmp, "library.txt")
    open(lib, "w").close()
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SM_NIGHT="1", SMASHENGINE_SETTINGS=os.path.join(tmp, "settings.ini"))
    wav = os.path.join(tmp, name + ".wav")
    cmd = [exe, "--headless", "--library", lib, "--log-dir", os.path.join(tmp, "logs_" + name), "--no-pads", "--games", game, "--quick", "--theme", THEME,
           "--ticks", str(ticks), "--screenshot", os.path.join(tmp, name + ".png"), "--audio-wav", wav]
    if themes_dir:
        cmd += ["--themes-dir", themes_dir]
    r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=300)
    return r.stdout + r.stderr, wav


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "smashengine")
    # (the voices are the night pack's, data_night/victory/voice; a checkout from before it keeps them in data/victory/voice)
    voice = any(os.path.exists(os.path.join(ROOT, d, "victory/voice/Daniel/calls/go.wav")) for d in ("data_night", "data"))
    if not os.path.exists(exe) or not voice or not os.path.exists(os.path.join(ROOT, "data_night/themes/mlg/theme.toml")):
        print("skip: no smashengine, no Daniel clips (tools/voice/render_voice.py --voice Daniel) or no MLG theme")
        return SKIP
    tmp = tempfile.mkdtemp(prefix="appnarr_", dir="/tmp/smashengine" if os.path.isdir("/tmp/smashengine") else None)
    keep = os.environ.get("NARRATOR_OUT")
    ran = 0
    try:
        # a themes folder whose MLG theme names a voice this machine lacks
        nov = os.path.join(tmp, "themes_novoice", "mlg")
        os.makedirs(nov)
        shutil.copy(os.path.join(ROOT, "data_night/themes/mlg/theme.toml"), nov)
        shutil.copy(os.path.join(ROOT, "data_night/themes/mlg/pack.toml"), nov)
        t = open(os.path.join(nov, "theme.toml")).read().replace('narrator = "Daniel"', 'narrator = "NoSuchVoice"')
        open(os.path.join(nov, "theme.toml"), "w").write(t)
        for game, ticks, want in GAMES:
            out, wav = run(exe, tmp, game, ticks, None, game)
            if "narrator Daniel" not in out and "theme narrator Daniel" not in out:
                print(f"skip {game}: no match / theme here")
                continue
            ran += 1
            spoken = re.findall(r'audio: narrator Daniel \(theme\): "([^"]+)" at tick (\d+)', out)
            own = re.findall(r'audio: narrator (ssb64|melee|brawl|sm4sh|ultimate): "([^"]+)"', out)
            check([c for c, _ in spoken] == want, f"{game}: the theme's narrator speaks {want}: {spoken}")
            check(not own, f"{game}: no game announcer started ({own})")
            check((peak(wav) or 0) > 0, f"{game}: the render isn't silent")
            if keep:
                os.makedirs(keep, exist_ok=True)
                shutil.copy(wav, os.path.join(keep, f"{game}_countdown.wav"))
                open(os.path.join(keep, f"{game}_calls.txt"), "w").write("".join(f"{c}\ttick {tk}\t{int(tk) / 60:.3f} s\n" for c, tk in spoken))
            # the clips missing: the game's own announcer, nothing from the theme's
            out2, _ = run(exe, tmp, game, ticks, os.path.join(tmp, "themes_novoice"), game + "_novoice")
            spoken2 = re.findall(r'audio: narrator [A-Za-z]+ \(theme\)', out2)
            own2 = re.findall(r'audio: narrator (ssb64|melee|brawl|sm4sh|ultimate): "([^"]+)"', out2)
            check(not spoken2 and len(own2) >= len(want) - 1, f"{game}: without the clips the game's own announcer speaks ({len(own2)} calls, theme {len(spoken2)})")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    if not ran:
        print("skip: no game opened")
        return SKIP
    print("FAILED: %d" % len(FAILS) if FAILS else "all ok")
    return 1 if FAILS else 0


sys.exit(main())
