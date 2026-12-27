#!/usr/bin/env python3
"""test_app_notes.py: every match recorded and a push-to-talk voice note on its tick (docs/PLAYTEST.md "Voice notes"), headless
(ctest tools_app_notes).

For an Ultimate match and a Melee match (whichever game data is there): smashengine --headless --players G:F,G:F with the notes'
test hooks: --note-wav (whisper.cpp's sample, jfk.wav, in place of the microphone: the real one is never opened), --note-at (the
key held over match ticks 120..540), --pause-quit-at (the pause menu's START, then Z: back to the select screen). Then:
  - the match's folder under --notes-dir: match.smrep (+ .markers with note 1 at its press tick), snapshot.bin, match.desc,
    setup.json (the players), notes.jsonl (note 1: its ticks, its clip, status done, a transcript with "fellow americans"),
    note_001.wav;
  - the recording ended at the pause-menu quit, and a headless --replay of the folder from a few seconds before the note reaches
    the note's tick with the recorded checksum (every checksum matched) and builds assets that hash as the recording's;
  - smdev notes lists the note and --export writes it into the day's markdown.
Nothing audible (SDL's dummy audio driver), no window (headless). Skips (77) without the smashengine binary, whisper.cpp's sample
or any of the games. The transcript check needs whisper-cli and a model in <cache>/whisper (else only the note's audio is checked).
About a minute per game.

    tools/test_app_notes.py [SMASHENGINE]   (default: build-fe/smashengine)
"""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SKIP = 77
MAX_TICKS_PER_FRAME = 8   # app/main.c: the most ticks one frame steps (its catch-up cap)
FAILS = []
WAV = "/opt/homebrew/share/whisper-cpp/jfk.wav"
MATCHES = [("ultimate", "ultimate:mario,ultimate:fox"), ("melee", "melee:fox,melee:marth")]
NOTE_AT = (120, 540)
QUIT_AT = 700


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


def run_game(exe, tmp, game, players, env):
    notes = os.path.join(tmp, game, "notes")
    lib = os.path.join(tmp, "library.txt")
    log = os.path.join(tmp, game, "logs")
    cmd = [exe, "--headless", "--library", lib, "--log-dir", log, "--no-pads", "--players", players, "--notes-dir", notes,
           "--note-wav", WAV, "--note-at", f"{NOTE_AT[0]}:{NOTE_AT[1]}", "--pause-quit-at", str(QUIT_AT), "--quit-at", str(QUIT_AT + 300)]
    r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=600)
    out = r.stdout + r.stderr
    if "notes: recording this match into" not in out:
        print(out[-1500:])
        print(f"skip {game}: no match was recorded (no {game} data?)")
        return None
    print(f"--- {game}")
    check(r.returncode == 0, f"{game}: the app exits cleanly ({r.returncode})")
    dirs = [os.path.join(notes, d) for d in os.listdir(notes)] if os.path.isdir(notes) else []
    check(len(dirs) == 1, f"{game}: one match folder ({[os.path.basename(d) for d in dirs]})")
    if len(dirs) != 1:
        return False
    d = dirs[0]
    check(re.match(r"\d{4}-\d\d-\d\d_\d{6}_" + game + "_", os.path.basename(d)) is not None, f"{game}: folder named date_time_game_fighters ({os.path.basename(d)})")
    for f in ("match.smrep", "match.smrep.markers", "snapshot.bin", "match.desc", "setup.json", "notes.jsonl", "note_001.wav"):
        check(os.path.isfile(os.path.join(d, f)) and (f == "match.smrep.markers" or os.path.getsize(os.path.join(d, f)) > 0), f"{game}: {f} written")
    check("quit to the select screen" in out, f"{game}: the recording ended at the pause menu's quit")
    m = re.search(r"notes: recording .* closed \((\d+) ticks\)", out)
    check(m is not None and int(m.group(1)) >= QUIT_AT, f"{game}: the recording closed with the match's ticks ({m.group(1) if m else '?'})")
    with open(os.path.join(d, "setup.json")) as f:
        setup = json.load(f)
    check(len(setup.get("players", [])) == 2 and all(p["game"] == game for p in setup["players"]), f"{game}: setup.json has both players")
    with open(os.path.join(d, "notes.jsonl")) as f:
        notes_l = [json.loads(line) for line in f if line.strip()]
    check(len(notes_l) == 1, f"{game}: one note in notes.jsonl ({len(notes_l)})")
    if not notes_l:
        return False
    n = notes_l[0]
    start = setup.get("start_tick", 0)
    # (the hook looks once a frame, as a held key is seen: a loaded machine's frame catches up as many as MAX_TICKS_PER_FRAME ticks
    # (app/main.c), so the press lands up to that many minus one past the asked tick)
    check(n["n"] == 1 and 0 <= n["match_tick"] - NOTE_AT[0] < MAX_TICKS_PER_FRAME and n["tick"] == start + n["match_tick"],
          f"{game}: note 1 at match tick {n['match_tick']} (session tick {n['tick']}; asked {NOTE_AT[0]})")
    check(0 <= n["match_tick_release"] - NOTE_AT[1] < MAX_TICKS_PER_FRAME,
          f"{game}: released at match tick {n['match_tick_release']} (asked {NOTE_AT[1]})")
    check(n["clip"] == "note_001.wav" and n["seconds"] > 5.0, f"{game}: the clip holds the held seconds ({n['seconds']} s)")
    check(len(n.get("players", [])) == 2 and all("percent" in p and "state" in p and p.get("state_name") for p in n["players"]),
          f"{game}: the players' state at the press, with the state's name ({n.get('players')})")
    whisper = "transcribed by" in out and "NO MODEL" not in out
    if whisper:
        check(n["status"] == "done" and "fellow americans" in n["transcript"].lower(), f"{game}: transcript: {n['transcript']!r}")
    else:
        print(f"note: no whisper model: the transcript isn't checked ({n['status']})")
    with open(os.path.join(d, "match.smrep.markers")) as f:
        mk = f.read().split()
    check(mk == ["1", str(n["tick"])], f"{game}: the note is marker 1 at its tick ({mk})")
    # the replay: from a few seconds before the note, through it, to the recording's end (a headless replay quits there)
    r2 = subprocess.run([exe, "--headless", "--library", lib, "--log-dir", log, "--no-pads", "--replay", d, "--replay-seek",
                         str(max(start, n["tick"] - 60))], env=env, capture_output=True, text=True, timeout=600)
    out2 = r2.stdout + r2.stderr
    m2 = re.search(r"replay reached marker 1 at tick (\d+) \(checksum (\w+), recorded (\w+)", out2)
    check(m2 is not None and int(m2.group(1)) == n["tick"] and m2.group(2) == m2.group(3),
          f"{game}: the replay reaches note 1's tick with the recorded checksum ({m2.group(0) if m2 else out2[-600:]})")
    check("the same)" in out2, f"{game}: the snapshot's checksum is the recording's")
    check("every checksum matched" in out2 and "DIVERGED" not in out2, f"{game}: every replayed checksum matched")
    # (a new process builds the match's assets again: the same data hashes the same; Ultimate's did not before 2026-12-05)
    check("assets hash differs from the recording's" not in out2, f"{game}: the replay's assets hash is the recording's")
    # the tools
    senv = dict(env, SM_NOTES_DIR=notes)
    smdev = os.path.join(ROOT, "tools", "dev", "smdev.py")
    r3 = subprocess.run([sys.executable, smdev, "notes", "latest"], env=senv, capture_output=True, text=True, timeout=60)
    check(r3.returncode == 0 and f"tick {n['tick']}" in r3.stdout, f"{game}: smdev notes lists note 1 ({r3.stdout.strip().splitlines()[-1:]})")
    md = os.path.join(tmp, game, "notes.md")
    r4 = subprocess.run([sys.executable, smdev, "notes", "--export", "-o", md], env=senv, capture_output=True, text=True, timeout=60)
    text = open(md).read() if os.path.exists(md) else ""
    check(r4.returncode == 0 and f"**tick {n['tick']}**" in text and "## " in text, f"{game}: smdev notes --export writes the day's markdown")
    return True


def run_silent(exe, tmp, env):
    """A silent clip (what macOS gives an app without microphone permission) is marked silent, not sent to whisper."""
    import struct, wave
    wav = os.path.join(tmp, "silent.wav")
    with wave.open(wav, "wb") as w:
        w.setnchannels(1), w.setsampwidth(2), w.setframerate(16000)
        w.writeframes(struct.pack("<h", 0) * 16000 * 3)
    notes = os.path.join(tmp, "silent", "notes")
    log = os.path.join(tmp, "silent", "logs")
    cmd = [exe, "--headless", "--library", os.path.join(tmp, "library.txt"), "--log-dir", log, "--no-pads", "--players", "melee:fox,melee:marth",
           "--notes-dir", notes, "--note-wav", wav, "--note-at", f"{NOTE_AT[0]}:{NOTE_AT[1]}", "--pause-quit-at", str(QUIT_AT), "--quit-at", str(QUIT_AT + 300)]
    r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=600)
    out = r.stdout + r.stderr
    if "notes: recording this match into" not in out:
        print("skip silent: no Melee match was recorded")
        return
    print("--- silent clip")
    dirs = [os.path.join(notes, d) for d in os.listdir(notes)] if os.path.isdir(notes) else []
    check(len(dirs) == 1, "silent: one match folder")
    if len(dirs) != 1:
        return
    with open(os.path.join(dirs[0], "notes.jsonl")) as f:
        nl = [json.loads(line) for line in f if line.strip()]
    check(len(nl) == 1 and nl[0].get("status") == "silent" and not nl[0].get("transcript"),
          f"silent: the note is marked silent with no transcript ({nl[0].get('status') if nl else '?'}, {nl[0].get('transcript') if nl else ''!r})")
    check("is silent (peak 0 of 32767)" in out and "Microphone" in out, "silent: the log names the microphone permission")


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "smashengine")
    if not os.path.exists(exe):
        print(f"skip: no smashengine ({exe})")
        return SKIP
    if not os.path.exists(WAV):
        print(f"skip: no {WAV} (whisper.cpp's sample: brew install whisper-cpp)")
        return SKIP
    tmp = tempfile.mkdtemp(prefix="appnotes_", dir="/tmp/smashengine" if os.path.isdir("/tmp/smashengine") else None)
    open(os.path.join(tmp, "library.txt"), "w").close()
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0")
    env.pop("SM_NOTES", None)
    ran = 0
    try:
        for game, players in MATCHES:
            res = run_game(exe, tmp, game, players, env)
            if res is not None:
                ran += 1
        if ran:
            run_silent(exe, tmp, env)
        if not ran:
            print("skip: no game to record a match of (needs Ultimate's or Melee's data)")
            return SKIP
    finally:
        if not FAILS:
            shutil.rmtree(tmp, ignore_errors=True)
        else:
            print(f"(kept {tmp})")
    print(f"{'FAILED' if FAILS else 'passed'}: {ran} game(s), {len(FAILS)} failure(s)")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
