#!/usr/bin/env python3
"""test_app_sfx_pitch.py: a weird theme's [stage_mod] sfx_pitch (data/themes/README.md "Weird themes"; ctest tools_app_sfx_pitch) lowers the
games' sounds on its set stage and leaves the music alone. Headless, nothing audible: offline renders (--screenshot --audio-wav) only.

For a fighter of each game whose data opens, the same quick night match on WEEB TRASH's set stage (SM_NIGHT=1, --theme "WEEB TRASH", two
level 9 CPUs, the same seed), rendered four times: the theme's own value (0.8) against $SM_SFX_PITCH=1 (the key off), each once with the
music bus at 0 (the games' sounds alone) and once with the others at 0 (the music alone: $SM_AUDIO_SOLO). $SM_AUDIO_VOICELOG gives each voice's rate:
  - with the key every game voice (an adapter's, not the narrator's, the menus' or the frontend's own) starts at rate 0.8, the narrator's
    at 1; with it off every voice is at 1;
  - the games' sounds: their spectral centroid (energy-weighted, over the loud 2048-frame blocks) and zero-crossing rate drop, the ratio
    between 0.72 and 0.95 (0.8 for the pitched voices alone; the narrator's lines stay put and pull it toward 1);
  - the music alone renders the same with and without the key (bit for bit, or within 1e-4 peak where a stage's own sound rides the music
    bus, as Ultimate's Final Destination hum: that one is a game sound and is pitched, so the music-alone render is only compared there
    when no such voice started).
Prints the numbers for each game ($SM_TEST_KEEP=1 keeps the renders). Skips (77) without the binary or a game to start. A few minutes.

    tools/test_app_sfx_pitch.py [SMASHENGINE]
"""
import array, cmath, math, os, re, shutil, subprocess, sys, tempfile, wave

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SKIP = 77
FAILS = []
CASES = [("ssb64", "mario"), ("melee", "mario"), ("brawl", "mario"), ("sm4sh", "mario"), ("ultimate", "mario")]
VOICE = re.compile(r"audio: voice \d+ started: bus (\d+) label (\S+) keep (\d) owner -?\d+, phase \d+ results tick \d+.* rate ([\d.]+) tag (\d+)")
SET_STAGE = re.compile(r"quick: the theme's set stage, (.*)")
PITCH = 0.8   # data_night/themes/weeb_trash/theme.toml [stage_mod] sfx_pitch


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


def read_mono(path):
    w = wave.open(path)
    ch, n = w.getnchannels(), w.getnframes()
    a = array.array("h", w.readframes(n))
    if ch == 1:
        return list(a), w.getframerate()
    return [(a[i] + a[i + 1]) * 0.5 for i in range(0, len(a) - 1, 2)], w.getframerate()


def fft(x):
    n = len(x)
    if n == 1:
        return x
    even, odd = fft(x[0::2]), fft(x[1::2])
    t = [cmath.exp(-2j * math.pi * k / n) * odd[k] for k in range(n // 2)]
    return [even[k] + t[k] for k in range(n // 2)] + [even[k] - t[k] for k in range(n // 2)]


def measure(path):
    """(spectral centroid Hz, zero crossings per second over the loud blocks, peak)."""
    x, rate = read_mono(path)
    N = 2048
    win = [0.5 - 0.5 * math.cos(2 * math.pi * i / N) for i in range(N)]
    blocks = []
    for b in range(0, len(x) - N, N):
        seg = x[b:b + N]
        e = sum(v * v for v in seg) / N
        blocks.append((e, b))
    if not blocks:
        return 0.0, 0.0, 0.0
    top = max(e for e, _ in blocks)
    loud = [b for e, b in blocks if e > top * 1e-3 and e > 100.0]
    num = den = 0.0
    zc = 0
    for b in loud:
        seg = x[b:b + N]
        zc += sum(1 for i in range(1, N) if (seg[i - 1] < 0) != (seg[i] < 0))
        sp = fft([seg[i] * win[i] for i in range(N)])
        for k in range(1, N // 2):
            m = abs(sp[k]) ** 2
            num += m * k * rate / N
            den += m
    cent = num / den if den else 0.0
    return cent, zc * rate / (len(loud) * N) if loud else 0.0, max(abs(v) for v in x) / 32768.0


def max_diff(p, q):
    a = array.array("h", wave.open(p).readframes(1 << 30))
    b = array.array("h", wave.open(q).readframes(1 << 30))
    n = min(len(a), len(b))
    return max((abs(a[i] - b[i]) for i in range(n)), default=0) / 32768.0, len(a) == len(b)


def run(exe, tmp, game, fighter, name, pitch_off, music_only):
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SMASHENGINE_SETTINGS=os.path.join(tmp, "settings.ini"), SM_NIGHT="1",
               SM_MLG="0", SM_NIGHT_HEXTV="0", SM_AUDIO_VOICELOG="1", SM_AUDIO_SOLO="music" if music_only else "sounds")
    env.pop("SM_SFX_PITCH", None)
    if pitch_off:
        env["SM_SFX_PITCH"] = "1"
    wav = os.path.join(tmp, name + ".wav")
    cmd = [exe, "--headless", "--library", os.path.join(tmp, "library.txt"), "--log-dir", os.path.join(tmp, "logs_" + name), "--no-pads",
           "--quick", "--game", game, "--fighter", fighter, "--fighter2", "mario", "--theme", "WEEB TRASH", "--cpus", "2", "--cpu-level", "9",
           "--seed", "7", "--ticks", "1200", "--screenshot", os.path.join(tmp, name + ".png"), "--audio-wav", wav]
    r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=400)
    return r.stdout + r.stderr, wav


def voices(out):
    return [(int(m.group(1)), m.group(2), int(m.group(3)), float(m.group(4)), int(m.group(5))) for m in VOICE.finditer(out)]


def game_voice(v):
    bus, label, keep, rate, tag = v
    return not keep and (tag or label != "none") and label not in ("narrator", "ui")


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "smashengine")
    if not os.path.exists(exe):
        print("skip: no smashengine")
        return SKIP
    tmp = tempfile.mkdtemp(prefix="appsfxpitch_", dir="/tmp/smashengine" if os.path.isdir("/tmp/smashengine") else None)
    open(os.path.join(tmp, "library.txt"), "w").close()
    ran = 0
    try:
        for game, fighter in CASES:
            tag = f"{game} {fighter}"
            out_on, wav_on = run(exe, tmp, game, fighter, f"{game}_on", False, False)
            st = SET_STAGE.search(out_on)
            v_on = voices(out_on)
            if not st or not [v for v in v_on if game_voice(v)]:
                print(f"skip {tag}: no WEEB TRASH match here")
                continue
            ran += 1
            out_off, wav_off = run(exe, tmp, game, fighter, f"{game}_off", True, False)
            v_off = voices(out_off)
            g_on = [v for v in v_on if game_voice(v)]
            bad_on = [v for v in g_on if abs(v[3] - PITCH) > 1e-3]
            check(not bad_on, f"{tag} ({st.group(1)}): every game voice at rate {PITCH} ({len(g_on)} voices, {len(bad_on)} not)")
            kept = [v for v in v_on if not game_voice(v)]
            check(all(abs(v[3] - 1.0) < 1e-3 for v in kept),
                  f"{tag}: the narrator's and the frontend's own voices at rate 1 ({len(kept)}: {sorted(set(v[1] for v in kept))})")
            check(v_off and all(abs(v[3] - 1.0) < 1e-3 for v in v_off), f"{tag}: with the key off every voice at rate 1 ({len(v_off)})")
            c_on, z_on, p_on = measure(wav_on)
            c_off, z_off, p_off = measure(wav_off)
            rc = c_on / c_off if c_off else 0.0
            rz = z_on / z_off if z_off else 0.0
            print(f"     {tag}: sounds alone: centroid {c_off:.0f} -> {c_on:.0f} Hz (x{rc:.3f}), zero crossings {z_off:.0f} -> {z_on:.0f}/s (x{rz:.3f}), "
                  f"peak {p_off:.3f} -> {p_on:.3f}")
            check(0.72 <= rc <= 0.95, f"{tag}: the games' sounds' spectral centroid lower (x{rc:.3f})")
            check(0.72 <= rz <= 0.95, f"{tag}: their zero-crossing rate lower (x{rz:.3f})")
            mo_on, mw_on = run(exe, tmp, game, fighter, f"{game}_mus_on", False, True)
            mo_off, mw_off = run(exe, tmp, game, fighter, f"{game}_mus_off", True, True)
            beds = [v for v in voices(mo_on) if v[0] == 2 and game_voice(v)]
            d, same_len = max_diff(mw_on, mw_off)
            _, _, mp = measure(mw_off)
            print(f"     {tag}: music alone: peak {mp:.3f}, the two renders differ by {d:.6f} peak ({len(beds)} stage sound(s) on the music bus)")
            if beds:
                check(same_len, f"{tag}: the music-alone renders are as long (a stage sound on the music bus is pitched: not compared)")
            else:
                check(same_len and d <= 1e-4, f"{tag}: the music alone is the same with and without the key (peak difference {d:.6f})")
    finally:
        if os.environ.get("SM_TEST_KEEP"):
            print("kept: " + tmp)
        else:
            shutil.rmtree(tmp, ignore_errors=True)
    if not ran:
        print("skip: no game opened")
        return SKIP
    print("FAILED: %d" % len(FAILS) if FAILS else "all ok")
    return 1 if FAILS else 0


sys.exit(main())
