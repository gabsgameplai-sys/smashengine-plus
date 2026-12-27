#!/usr/bin/env python3
"""test_app_rhythm_audio.py: the Rhythm Game mode's sound in a Melee match (ctest tools_app_rhythm_audio), headless, nothing audible.

A scratch content folder: the contest test chart (data/rhythm/contest_test.toml) whose song is a 1 kHz tone, and a song library (songs.toml) with
a 440 Hz tone, the night playlist's one song (playlist.toml), so at night the match's track draw takes it on a seed whose coin lands on the playlist
(--seed 27: FRONTEND §3.12 "Music (2026-12-23)"; the theme player plays it on its own mixer).
Each match is rendered offline (--screenshot --audio-wav, the dummy device) with two bot players (SM_RHG_BOT):
  - the fighters standing (studio.toml `fight = false`): over the song the library tone is silent (the theme's music hushed by the mode's
    music_quiet) and the chart's song plays;
  - the fight on, studio.toml `fighter_sfx_gain = 1.0` against the default (0.7): everything but the song is 3.1 dB quieter (the same match:
    the bots and the conductor are deterministic).
Skips (77) without the binary or Melee's data.

    tools/test_app_rhythm_audio.py [SMASHENGINE]
"""
import array, math, os, shutil, struct, subprocess, sys, tempfile, wave

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SKIP = 77
FAILS = []
RATE = 48000


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


def tone_wav(path, hz, seconds, amp=3277):
    w = wave.open(path, "wb")
    w.setnchannels(2), w.setsampwidth(2), w.setframerate(RATE)
    one = [int(amp * math.sin(2 * math.pi * hz * i / RATE)) for i in range(RATE // math.gcd(RATE, hz))]   # (a whole number of cycles)
    period = struct.pack("<%dh" % (2 * len(one)), *[v for s in one for v in (s, s)])
    w.writeframes(period * (seconds * RATE // len(one)))
    w.close()


def content(tmp, name, library, studio):
    d = os.path.join(tmp, name)
    os.makedirs(os.path.join(d, "rhythm"))
    chart = open(os.path.join(ROOT, "data/rhythm/contest_test.toml")).read()
    chart = chart.replace('title = "Contest area test"\n', 'title = "Contest area test"\nmusic = "song.wav"\n', 1)
    open(os.path.join(d, "rhythm", "contest.toml"), "w").write(chart)
    shutil.copy(os.path.join(tmp, "song.wav"), os.path.join(d, "rhythm", "song.wav"))
    open(os.path.join(d, "rhythm", "studio.toml"), "w").write(studio)
    if library:
        os.makedirs(os.path.join(d, "songs"))
        shutil.copy(os.path.join(tmp, "lib.wav"), os.path.join(d, "songs", "lib.wav"))
        open(os.path.join(d, "songs.toml"), "w").write('version = 1\n\n[song.libtone]\nfile = "songs/lib.wav"\ntitle = "Library Tone"\n'
                                                      'artist = "Test"\n')
        open(os.path.join(d, "playlist.toml"), "w").write('version = 1\nnight = ["libtone"]\n')
    return d


def run(exe, tmp, themes_dir, name):
    lib = os.path.join(tmp, "library.txt")
    open(lib, "w").close()
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SM_NIGHT="1", SMASHENGINE_SETTINGS=os.path.join(tmp, "settings_" + name + ".ini"),
               SM_RHG_STEPCLOCK="1", SM_CSS_TARGETS="0:fox@1:lock,1:marth@1:lock40", SM_DEMO_START="90", SM_RHG_SCRIPT="40:p", SM_RHG_BOT="8:0,30:15")
    wav = os.path.join(tmp, name + ".wav")
    cmd = [exe, "--headless", "--library", lib, "--log-dir", os.path.join(tmp, "logs_" + name), "--no-pads", "--games", "melee", "--themes-dir", themes_dir,
           "--theme", "Rhythm Game", "--seed", "27", "--ticks", "1700", "--screenshot", os.path.join(tmp, name + ".png"), "--audio-wav", wav]
    r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=400)
    return r.stdout + r.stderr, wav


def levels(path):
    """Per second: (the 1 kHz song's power, the 440 Hz library tone's, the rest's), mono, full scale 1."""
    w = wave.open(path)
    ch = w.getnchannels()
    a = array.array("h")
    a.frombytes(w.readframes(w.getnframes()))
    r = w.getframerate()
    basis = {hz: ([math.cos(2 * math.pi * hz * i / r) for i in range(r)], [math.sin(2 * math.pi * hz * i / r) for i in range(r)]) for hz in (1000, 440)}
    out = []
    for sec in range(len(a) // (ch * r)):
        s = [(a[(sec * r + i) * ch] + a[(sec * r + i) * ch + ch - 1]) / 65536.0 for i in range(r)]
        tot = sum(v * v for v in s) / r
        p = {}
        for hz, (c, sn) in basis.items():
            ca = 2.0 / r * sum(x * y for x, y in zip(s, c))
            sa = 2.0 / r * sum(x * y for x, y in zip(s, sn))
            p[hz] = (ca * ca + sa * sa) / 2
        out.append((p[1000], p[440], max(tot - p[1000] - p[440], 0.0)))
    return out


def channel_tone(path, sec, hz=1000):
    """The tone's power in each channel over one second (left, right), full scale 1."""
    w = wave.open(path)
    ch, r = w.getnchannels(), w.getframerate()
    w.setpos(sec * r)
    a = array.array("h")
    a.frombytes(w.readframes(r))
    out = []
    for c in range(min(ch, 2)):
        s = [a[i * ch + c] / 32768.0 for i in range(r)]
        ca = 2.0 / r * sum(x * math.cos(2 * math.pi * hz * i / r) for i, x in enumerate(s))
        sa = 2.0 / r * sum(x * math.sin(2 * math.pi * hz * i / r) for i, x in enumerate(s))
        out.append((ca * ca + sa * sa) / 2)
    return out


def db(p):
    return 10 * math.log10(max(p, 1e-20))


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "smashengine")
    if not os.path.exists(exe) or not os.path.exists(os.path.join(ROOT, "data/rhythm/contest_test.toml")):
        print("skip: no smashengine or no contest test chart")
        return SKIP
    tmp = tempfile.mkdtemp(prefix="apprhga_", dir="/tmp/smashengine" if os.path.isdir("/tmp/smashengine") else None)
    try:
        tone_wav(os.path.join(tmp, "song.wav"), 1000, 26)
        tone_wav(os.path.join(tmp, "lib.wav"), 440, 60)
        out, wav = run(exe, tmp, content(tmp, "stand", True, "fight = false\n"), "stand")
        if "rhythm game: the song starts" not in out:
            print("skip: no Rhythm Game match here (Melee's data?)")
            return SKIP
        check("theme: music" in out, "the night playlist's song is drawn for the match (the case under test)")
        lv = levels(wav)
        song = [k for k, (s, _, _) in enumerate(lv) if db(s) > -34.0]   # (the tone at the music bus: about -32 dBFS; the menus' sounds stay under)
        check(len(song) >= 15, f"the chart's song plays ({len(song)} seconds of it)")
        lib_db = max((db(lv[k][1]) for k in song), default=-200.0)
        check(lib_db < -80.0, f"no library song over the chart's song (its loudest second {lib_db:.1f} dBFS)")
        if song:   # (2026-12-26: the mode's voices were panned hard left, pan 0: the right channel had none of the song)
            lr = channel_tone(wav, song[len(song) // 2])
            check(len(lr) == 2 and abs(db(lr[0]) - db(lr[1])) < 1.0, f"the song is in both channels (left {db(lr[0]):.1f}, right {db(lr[-1]):.1f} dBFS)")
        first = song[0] if song else 0
        early = max((db(l) for _, l, _ in lv[max(first - 2, 0):first]), default=-200.0)   # (the countdown, the song's lead-in; the menus' sounds before leak into 440 Hz)
        check(early < -80.0, f"none in the countdown before the song either ({early:.1f} dBFS)")
        # the fighters' level: the same fight at fighter_sfx_gain 1.0 and at the default
        _, wav1 = run(exe, tmp, content(tmp, "full", False, "fighter_sfx_gain = 1.0\n"), "full")
        _, wav7 = run(exe, tmp, content(tmp, "quiet", False, ""), "quiet")
        l1, l7 = levels(wav1), levels(wav7)
        secs = [k for k in range(min(len(l1), len(l7))) if db(l1[k][0]) > -34.0 and l1[k][2] > 1e-7]
        r1 = sum(l1[k][2] for k in secs)
        r7 = sum(l7[k][2] for k in secs)
        d = db(r7) - db(r1) if r1 > 0 and r7 > 0 else 0.0
        # (not exactly -3.10: the mixer's safety limiter holds the loudest hits at 1.0 a little)
        check(len(secs) >= 10 and abs(d - 20 * math.log10(0.7)) < 0.75, f"the fighters' sounds at the default are {d:.2f} dB against 1.0 (want -3.10; {len(secs)} seconds)")
        s1 = db(sum(l1[k][0] for k in secs) / max(len(secs), 1))
        s7 = db(sum(l7[k][0] for k in secs) / max(len(secs), 1))
        check(abs(s1 - s7) < 0.3, f"the song's level is untouched ({s1:.1f} / {s7:.1f} dBFS)")
        if os.environ.get("RHGA_VERBOSE"):
            for name, l in (("stand", lv), ("full", l1), ("quiet", l7)):
                for k, (a, b, c) in enumerate(l):
                    print(f"  {name} {k:3d}s  song {db(a):6.1f}  library {db(b):6.1f}  rest {db(c):6.1f}")
    finally:
        if not os.environ.get("RHGA_KEEP"):
            shutil.rmtree(tmp, ignore_errors=True)
        else:
            print("kept", tmp)
    print("FAILED: " + "; ".join(FAILS) if FAILS else "all ok")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
