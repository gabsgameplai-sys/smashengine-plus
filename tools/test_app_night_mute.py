#!/usr/bin/env python3
"""test_app_night_mute.py: nothing the sim makes is heard on the night victory screen (FRONTEND.md "The night victory screen", "The games'
sounds held off"; ctest tools_app_night_mute), headless, nothing audible.

For a fighter of each game whose data opens (Ridley and Charizard among them: Smash 4's Flamethrower was the player's loud noise), a quick
night match decided for P1 at session tick 500 ($SM_DECIDE_AT), the winner's pad scripted on the victory screen ($SM_RES_PAD: B held, A,
an up smash, B with the stick), rendered offline (--screenshot --audio-wav, $SM_AUDIO_VOICELOG's voice starts):
  - with the screen's hold switched off ($SM_NIGHT_MUTE_OFF=1, the old behaviour) the winner's fighter makes sounds there: the scenario
    reaches the leak (else the check below would prove nothing);
  - as shipped: the screen logs its takeover, no voice without `keep` (a game adapter's) starts after it, and with the song left out
    ($SM_NIGHT_NO_SONG=1) the render is silent from 0.4 s after it opens (the match's last sounds' 50 ms fade and the stage music's 0.25 s);
  - with the song (one game): its voice starts (`keep`, the music bus) and the render isn't silent.
Skips (77) without the binary or a game to start. About a minute.

    tools/test_app_night_mute.py [SMASHENGINE]
"""
import os, re, shutil, subprocess, sys, tempfile, wave, array

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SKIP = 77
FAILS = []
CASES = [("ssb64", "mario"), ("melee", "mario"), ("brawl", "charizard"), ("sm4sh", "charizard"), ("ultimate", "ridley"), ("ultimate", "charizard")]
PAD = "60:2:0:0;200:0:0:0;260:1:0:0;263:0:0:0;300:2:0:0;420:0:0:0;480:0:0:100;485:0:0:0;540:2:100:0;700:0:0:0"
OPEN = re.compile(r"audio: night victory screen: the match's sounds stopped .*\(session tick (\d+), (\d+) frames rendered\)")
VOICE = re.compile(r"audio: voice \d+ started: bus (\d+) label (\S+) keep (\d) owner -?\d+, phase (\d+) results tick (\d+)")
RESULTS = 3   # (fsession.h SessionPhase)


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


def peak_from(path, frame):
    w = wave.open(path)
    ch = w.getnchannels()
    if w.getsampwidth() != 2:
        return None
    w.setpos(min(frame, w.getnframes()))
    a = array.array("h", w.readframes(w.getnframes() - w.tell()))
    return max((abs(x) for x in a), default=0) / 32768.0, len(a) // ch


def run(exe, tmp, game, fighter, name, off, song):
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SMASHENGINE_SETTINGS=os.path.join(tmp, "settings.ini"),
               SM_NIGHT="1", SM_MLG="0", SM_NIGHT_HEXTV="0", SM_AUDIO_VOICELOG="1", SM_DECIDE_AT="500", SM_RES_PAD=PAD,
               SM_NIGHT_MUTE_OFF="1" if off else "0", SM_NIGHT_NO_SONG="0" if song else "1")
    wav = os.path.join(tmp, name + ".wav")
    cmd = [exe, "--headless", "--library", os.path.join(tmp, "library.txt"), "--log-dir", os.path.join(tmp, "logs_" + name), "--no-pads",
           "--quick", "--game", game, "--fighter", fighter, "--fighter2", "mario", "--ticks", "1500",
           "--screenshot", os.path.join(tmp, name + ".png"), "--audio-wav", wav]
    r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=300)
    return r.stdout + r.stderr, wav


def screen_voices(out):
    """The voices started on the victory screen (phase RESULTS): (bus, label, keep)."""
    return [(int(m.group(1)), m.group(2), int(m.group(3))) for m in VOICE.finditer(out) if int(m.group(4)) == RESULTS]


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "smashengine")
    if not os.path.exists(exe):
        print("skip: no smashengine")
        return SKIP
    tmp = tempfile.mkdtemp(prefix="appnightmute_", dir="/tmp/smashengine" if os.path.isdir("/tmp/smashengine") else None)
    open(os.path.join(tmp, "library.txt"), "w").close()
    ran = 0
    song_done = False
    try:
        for game, fighter in CASES:
            tag = f"{game} {fighter}"
            out_off, _ = run(exe, tmp, game, fighter, f"{game}_{fighter}_off", True, False)
            leak = [v for v in screen_voices(out_off) if not v[2]]
            if "audio: voice" not in out_off or not re.search(r"audio: night victory (narrator|jingle)", out_off):
                print(f"skip {tag}: no night match here")
                continue
            ran += 1
            check(len(leak) > 0, f"{tag}: with the hold off the winner's fighter is heard on the screen ({len(leak)} game voices: the scenario reaches the leak)")
            out, wav = run(exe, tmp, game, fighter, f"{game}_{fighter}", False, False)
            m = OPEN.search(out)
            check(m is not None, f"{tag}: the screen's takeover is logged")
            if not m:
                continue
            games = [v for v in screen_voices(out) if not v[2]]
            check(not games, f"{tag}: no game voice starts on the screen ({len(games)}: {sorted(set(l for _, l, _ in games))})")
            pk = peak_from(wav, int(m.group(2)) + 48000 * 4 // 10)
            check(pk is not None and pk[1] > 48000 * 5 and pk[0] == 0.0,
                  f"{tag}: silent from 0.4 s after it opens, the song left out (peak {pk[0] if pk else '?'} over {pk[1] / 48000.0 if pk else 0:.1f} s)")
            if not song_done:   # the screen's own song still plays
                song_done = True
                out_s, wav_s = run(exe, tmp, game, fighter, f"{game}_{fighter}_song", False, True)
                ms = OPEN.search(out_s)
                kept = [v for v in screen_voices(out_s) if v[2] and v[0] == 2]
                pks = peak_from(wav_s, int(ms.group(2)) + 48000) if ms else None
                if "night victory jingle" in out_s and "doesn't decode" not in out_s:
                    check(len(kept) >= 1, f"{tag}: the song's voice starts on the screen (keep, the music bus: {len(kept)})")
                    check(pks is not None and pks[0] > 0.001, f"{tag}: with the song the screen isn't silent (peak {pks[0] if pks else '?'})")
                    check(not [v for v in screen_voices(out_s) if not v[2]], f"{tag}: with the song still no game voice on the screen")
                else:
                    print(f"note {tag}: no night song on this machine (the song check left out)")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    if not ran:
        print("skip: no game opened")
        return SKIP
    print("FAILED: %d" % len(FAILS) if FAILS else "all ok")
    return 1 if FAILS else 0


sys.exit(main())
