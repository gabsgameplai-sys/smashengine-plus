#!/usr/bin/env python3
"""test_app_rhythm_pause.py: the Rhythm Game's pause (ctest tools_app_rhythm_pause), headless, nothing audible.

FRONTEND "The Rhythm Game's pause". A Melee match of the contest test chart (data/rhythm/contest_test.toml) with two bot players
(SM_RHG_BOT), rendered offline (--screenshot --audio-wav, the dummy device), as tools/test_app_rhythm_audio.py does:
  - quit: the pause menu's quit (--pause-quit-at: START, then Z) leaves the match for the character select: the mode drops its match, and the
    chart's song (a 1 kHz tone) is not heard after it;
  - resume: the pause (--pause-resume-at 600:120, two seconds) holds the song where it was, and on RESUME the song starts again 1.5 s before
    that point while the match waits (the 3-2-1); play goes on on the tick after the last one judged before the pause, with the song's clock
    there. The song is a chirp (300 Hz + 80 Hz a second), so the render says which song second is heard when: the song stops for the pause's
    two seconds and comes back 1.5 s earlier in the song.
Skips (77) without the binary or Melee's data.

    tools/test_app_rhythm_pause.py [SMASHENGINE]
"""
import array, math, os, re, shutil, struct, subprocess, sys, tempfile, wave

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import test_app_rhythm_audio as rha  # noqa: E402 (its content folder, tone and levels)

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SKIP = 77
FAILS = []
RATE = 48000
F0, K = 300.0, 80.0


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


def chirp_wav(path, seconds, amp=3277):
    w = wave.open(path, "wb")
    w.setnchannels(2), w.setsampwidth(2), w.setframerate(RATE)
    v = [int(amp * math.sin(2 * math.pi * (F0 * (i / RATE) + K * (i / RATE) ** 2 / 2))) for i in range(int(seconds * RATE))]
    w.writeframes(struct.pack("<%dh" % (2 * len(v)), *[x for s in v for x in (s, s)]))
    w.close()


def run(exe, tmp, themes_dir, name, extra, ticks):
    lib = os.path.join(tmp, "library.txt")
    open(lib, "w").close()
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SM_NIGHT="1", SMASHENGINE_SETTINGS=os.path.join(tmp, "settings_" + name + ".ini"),
               SM_CSS_TARGETS="0:fox@1:lock,1:marth@1:lock40", SM_DEMO_START="90", SM_RHG_SCRIPT="40:p", SM_RHG_BOT="8:0,30:15")
    wav = os.path.join(tmp, name + ".wav")
    cmd = [exe, "--headless", "--library", lib, "--log-dir", os.path.join(tmp, "logs_" + name), "--no-pads", "--games", "melee", "--themes-dir", themes_dir,
           "--theme", "Rhythm Game", "--seed", "27", "--window", "640x360", "--ticks", str(ticks), "--screenshot", os.path.join(tmp, name + ".png"),
           "--audio-wav", wav] + extra
    r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=500)
    return r.stdout + r.stderr, wav


def song_runs(path, win=0.02, quiet=200.0):
    """The chirp heard: [(wav start s, wav end s, song second - wav second)] over the stretches it plays steadily."""
    w = wave.open(path)
    ch, r = w.getnchannels(), w.getframerate()
    a = array.array("h")
    a.frombytes(w.readframes(w.getnframes()))
    n = len(a) // ch
    m = [(a[i * ch] + a[i * ch + ch - 1]) * 0.5 for i in range(n)]
    W = int(win * r)
    runs, cur = [], []
    for s0 in range(0, n - W, W):
        seg = m[s0:s0 + W]
        rms = math.sqrt(sum(v * v for v in seg) / W)
        xs = [i - 1 + seg[i - 1] / (seg[i - 1] - seg[i]) for i in range(1, W) if (seg[i - 1] < 0) != (seg[i] < 0) and seg[i] != seg[i - 1]]
        pos = ((len(xs) - 1) / 2.0 / ((xs[-1] - xs[0]) / r) - F0) / K if len(xs) > 3 else None
        t = s0 / r
        if rms > quiet and pos is not None and pos > 0.2:
            d = pos - t
            if cur and abs(d - cur[-1][1]) > 0.08:   # (a jump in the song: a new stretch)
                runs.append(cur)
                cur = []
            cur.append((t, d))
        elif cur:
            runs.append(cur)
            cur = []
    if cur:
        runs.append(cur)
    out = []
    for c in runs:
        if len(c) < 10:
            continue
        ds = sorted(d for _, d in c)
        out.append((c[0][0], c[-1][0] + win, ds[len(ds) // 2]))
    return out


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "smashengine")
    if not os.path.exists(exe) or not os.path.exists(os.path.join(ROOT, "data/rhythm/contest_test.toml")):
        print("skip: no smashengine or no contest test chart")
        return SKIP
    tmp = tempfile.mkdtemp(prefix="apprhgp_", dir="/tmp/smashengine" if os.path.isdir("/tmp/smashengine") else None)
    try:
        # --- quit from the pause menu ---------------------------------------------------------------------------------------------
        rha.tone_wav(os.path.join(tmp, "song.wav"), 1000, 26)
        out, wav = run(exe, tmp, rha.content(tmp, "quit", False, "fight = false\n"), "quit", ["--pause-quit-at", "720"], 1300)
        if "rhythm game: the song starts" not in out:
            print("skip: no Rhythm Game match here (Melee's data?)")
            return SKIP
        check("rhythm game: paused after song tick" in out, "the pause holds the song")
        check("notes: --pause-quit-at: Z (quit)" in out and "rhythm game: the match dropped (left from the pause menu)" in out,
              "the pause menu's quit leaves the match: the mode drops it")
        lv = rha.levels(wav)
        song = [k for k, (s, _, _) in enumerate(lv) if rha.db(s) > -34.0]
        check(len(song) >= 3, f"the song played before the pause ({len(song)} seconds)")
        tail = max((rha.db(s) for s, _, _ in lv[-4:]), default=0.0)
        check(len(lv) > 8 and tail < -80.0, f"nothing of the song after the quit (its loudest of the last 4 seconds {tail:.1f} dBFS)")

        # --- resume: the hold, the 3-2-1, the song back in time -------------------------------------------------------------------
        chirp_wav(os.path.join(tmp, "song.wav"), 26)
        out, wav = run(exe, tmp, rha.content(tmp, "resume", False, "fight = false\n"), "resume", ["--pause-resume-at", "600:120"], 1300)
        mp = re.search(r"rhythm game: paused after song tick (-?[\d.]+) \(match tick (\d+)\)", out)
        mr = re.search(r"rhythm game: resumed: the song from song tick (-?[\d.]+), the 3-2-1 to song tick (-?[\d.]+)", out)
        mg = re.search(r"rhythm game: play goes on at song tick (-?[\d.]+) \(match tick (\d+)\)", out)
        check(bool(mp and mr and mg), "paused, resumed with the countdown, and play goes on")
        if mp and mr and mg:
            last, wt0 = float(mp.group(1)), int(mp.group(2))
            frm, at = float(mr.group(1)), float(mr.group(2))
            go, wt1 = float(mg.group(1)), int(mg.group(2))
            check(at == last + 1 and frm == at - 90, f"the song again from 90 ticks before the tick after the last judged ({last} -> from {frm} to {at})")
            check(abs(go - at) < 0.5 and wt1 == wt0 + 1, f"play goes on with the song's clock at that tick ({go}) and the World one step on ({wt0} -> {wt1})")
        rs = song_runs(wav)
        for a, b, d in rs:
            print(f"     the song heard wav {a:6.2f}..{b:6.2f} s, song second = wav second {d:+.3f}")
        if len(rs) >= 2:
            (a0, b0, d0), (a1, b1, d1) = rs[0], rs[-1]
            check(abs((a1 - b0) - 2.0) < 0.1, f"the song stops for the pause's two seconds ({a1 - b0:.2f} s)")
            check(abs((d0 - d1) - 3.5) < 0.06, f"and comes back 1.5 s earlier in the song ({d0 - d1 - 2.0:+.3f} s past the pause's 2.0)")
            check(b1 - a1 > 5.0, f"then plays on ({b1 - a1:.1f} s)")
        else:
            check(False, f"the song heard in two stretches around the pause ({len(rs)})")
    finally:
        if not os.environ.get("RHGP_KEEP"):
            shutil.rmtree(tmp, ignore_errors=True)
        else:
            print("kept", tmp)
    print("FAILED: " + "; ".join(FAILS) if FAILS else "all ok")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
