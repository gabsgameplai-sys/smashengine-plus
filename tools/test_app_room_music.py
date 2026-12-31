"""test_app_room_music.py: the music a match and the select screens play (PT-MUSICFIX; ctest tools_app_room_music). Headless, nothing
audible (the dummy audio driver; the music checked in an offline WAV render or by the audio log's "music N frames into PHASE" lines),
scratch settings and library files.

Cases:
  - "cross-game on Melee's stage": a quick match on Melee's Final Destination whose first fighter is another game's (Ultimate's
    Mario against Melee's Fox, and Brawl's Mario against Ultimate's) renders its music (SM_AUDIO_SOLO=music: the music bus alone)
    above silence. Melee's stage music was started by the match's first fighter only when that fighter was Melee's, so these had none;
    a Melee fighter first is the control.
  - "the select screen after a match": a live local room (--bot-room) under the Brawl theme (menu_track brawl:X02, played by a
    music-only Brawl adapter) plays its select screen's track after each match, not only the first time. The match's adapters were
    dropped after that track had started and took the mixer's music with them.
  - "a held peer in a room": two peers over loopback (--direct), one holding its LOADING 6 s (SM_DEMO_LOAD_HOLD_MS: a slow load the
    room waits for at the barrier): the match's music is on at both 45 frames into the match.

Skips (77) without the binary or the games a case needs. About a minute and a half.

    tools/test_app_room_music.py [SMASHENGINE]     ($SM_TEST_KEEP=1 keeps the runs' folders and logs)
"""
import array, math, os, re, shutil, socket, subprocess, sys, tempfile, wave
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SKIP = 77
GAMES = "ssb64,melee,brawl,sm4sh,ultimate"
MUSIC = re.compile(r"audio: music \d+ frames into (\w+) \(session tick (\d+)\): (ON|OFF)")
FAILS = []


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


def env_for(out, **extra):
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SMASHENGINE_SETTINGS=os.path.join(out, "settings.ini"))
    for k in ("SM_AUDIO_SOLO", "SM_NIGHT", "SM_DEMO_LOAD_HOLD_MS", "SM_DEMO_LOAD_STALL_MS"):
        env.pop(k, None)
    env.update(extra)
    return env


def scratch(work, tag):
    out = os.path.join(work, tag)
    os.makedirs(out, exist_ok=True)
    lib = os.path.join(out, "lib.txt")
    open(lib, "w").close()
    return out, lib


def run(cmd, env, out, timeout=400):
    try:
        r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=timeout)
        log = r.stdout + r.stderr
    except subprocess.TimeoutExpired as e:
        log = e.stdout.decode(errors="replace") if isinstance(e.stdout, bytes) else (e.stdout or "")
    with open(os.path.join(out, "out.txt"), "w") as f:
        f.write(log)
    return log


def rms(path):
    """The second half's RMS of a 16-bit WAV, full scale 1 (None: no file)."""
    if not os.path.exists(path):
        return None
    with wave.open(path) as w:
        b = array.array("h", w.readframes(w.getnframes()))
    t = b[len(b) // 2:]
    return math.sqrt(sum(x * x for x in t) / max(1, len(t))) / 32768.0 if t else 0.0


def quick(exe, work, tag, p1, p2):
    out, lib = scratch(work, tag)
    wav = os.path.join(out, "a.wav")
    cmd = [exe, "--library", lib, "--log-dir", os.path.join(out, "logs"), "--no-pads", "--games", GAMES, "--quick", "--game", p1[0],
           "--fighter", p1[1], "--game2", p2[0], "--fighter2", p2[1], "--stage-game", "melee", "--stage", "last", "--seed", "3",
           "--screenshot", os.path.join(out, "a.png"), "--ticks", "400", "--audio-wav", wav]
    log = run(cmd, env_for(out, SM_AUDIO_SOLO="music"), out, 300)
    return log, rms(wav)


def bot_room(exe, work):
    out, lib = scratch(work, "bot_room")
    cmd = [exe, "--headless", "--library", lib, "--no-pads", "--games", GAMES, "--game", "melee", "--fighter", "fox", "--bot-room",
           "--stocks", "1", "--theme", "Brawl", "--window", "640x360", "--quit-at", "1800", "--log-dir", os.path.join(out, "logs")]
    return run(cmd, env_for(out, SM_DEMO_RAMP="150"), out)


def free_port():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(("127.0.0.1", 0))
    p = s.getsockname()[1]
    s.close()
    return p


def held_room(exe, work):
    out, lib = scratch(work, "room")
    port = free_port()
    common = ["--headless", "--library", lib, "--games", GAMES, "--window", "640x360", "--game", "melee", "--fighter", "fox",
              "--rounds", "1", "--match-ticks", "900", "--quit-at", "2000", "--bot", "--no-pads"]
    os.makedirs(os.path.join(out, "a"), exist_ok=True)
    os.makedirs(os.path.join(out, "b"), exist_ok=True)
    host = subprocess.Popen([exe, "--direct", ":%d" % port, "--log-dir", os.path.join(out, "la")] + common, env=env_for(os.path.join(out, "a")),
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    try:
        join = run([exe, "--direct", "127.0.0.1:%d" % port, "--log-dir", os.path.join(out, "lb")] + common,
                   env_for(os.path.join(out, "b"), SM_DEMO_LOAD_HOLD_MS="6000"), out)
        try:
            hlog, _ = host.communicate(timeout=120)
        except subprocess.TimeoutExpired:
            host.kill()
            hlog, _ = host.communicate()
    finally:
        if host.poll() is None:
            host.kill()
            host.wait()
    return hlog, join


def visits(log, phase):
    return [(int(m.group(2)), m.group(3)) for m in MUSIC.finditer(log) if m.group(1) == phase]


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "smashengine")
    if not os.path.exists(exe):
        print("SKIP: no binary at " + exe)
        return SKIP
    work = tempfile.mkdtemp(prefix="sm_room_music_")
    ran = 0
    with ThreadPoolExecutor(max_workers=3) as ex:
        fq = [ex.submit(quick, exe, work, "q%d" % i, p1, p2) for i, (p1, p2) in enumerate([
            (("melee", "fox"), ("ultimate", "mario")),     # (the control: a Melee fighter first)
            (("ultimate", "mario"), ("melee", "fox")),
            (("brawl", "mario"), ("ultimate", "mario"))])]
        fb = ex.submit(bot_room, exe, work)
        fr = ex.submit(held_room, exe, work)
        quicks = [f.result() for f in fq]
        blog = fb.result()
        hlog, jlog = fr.result()
    # cross-game on Melee's stage
    names = ["Melee's Fox first", "Ultimate's Mario first", "Brawl's Mario first (no Melee fighter)"]
    if all(lv is not None for _, lv in quicks) and "Melee sound for last" in quicks[0][0]:
        ran += 1
        for name, (log, lv) in zip(names, quicks):
            check(lv > 0.005, "cross-game on Melee's stage, %s: the music renders (RMS %.4f)" % (name, lv))
    else:
        print("skip cross-game on Melee's stage: the runs didn't render (Melee, Brawl and Ultimate needed)")
    # the select screen after a match
    css = visits(blog, "CSS")
    if "the theme's menu track brawl:X02 started" in blog and len(css) >= 2:
        ran += 1
        check(all(on == "ON" for _, on in css), "the Brawl theme's select-screen track plays on every visit (%s)" %
              ", ".join("tick %d %s" % v for v in css))
    else:
        print("skip the select screen after a match: the Brawl theme's track didn't start or no second visit (%d)" % len(css))
    # a held peer
    hm, jm = visits(hlog, "MATCH"), visits(jlog, "MATCH")
    if hm or jm:
        ran += 1
        check(bool(hm) and all(on == "ON" for _, on in hm), "a held peer in a room: the waiting host hears the match's music (%s)" % hm)
        check(bool(jm) and all(on == "ON" for _, on in jm), "a held peer in a room: the held joiner hears it (%s)" % jm)
        st = re.search(r"match start: (\d+) ms after the stage was drawn", hlog)
        check(bool(st) and int(st.group(1)) >= 5000, "a held peer in a room: the host's match began after the held peer's 6 s (%s ms)" %
              (st.group(1) if st else "?"))
    else:
        print("skip a held peer in a room: no match started (Melee needed)")
    if os.environ.get("SM_TEST_KEEP"):
        print("kept: " + work)
    else:
        shutil.rmtree(work, ignore_errors=True)
    if not ran:
        print("SKIP: no case could run")
        return SKIP
    print("%d failure(s)" % len(FAILS) if FAILS else "all passed")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
