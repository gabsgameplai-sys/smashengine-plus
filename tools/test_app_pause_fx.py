#!/usr/bin/env python3
"""The match's pause stops the effects and the games' sounds: nothing the fighters' moves show or play goes on while it is open.

    tools/test_app_pause_fx.py SMASHENGINE [--games ultimate,melee,...] [--only F,F] [-j N] [--keep DIR]

The app runs offline (--screenshot, tick by tick) with four fighters of one game at a time on a stage without hazards, every one of them
playing the same script ($SM_DEMO_SCRIPT, World ticks from GO): the neutral special held, the up special held up, the down special
held, the side special held, the shield held, a dash, an up smash charged: the moves with loops (a charge's glow and hum, a jetpack's
smoke and engine, a shield's bubble). The match is paused in the middle of each ($SM_PAUSE_AT, PAUSE_LEN session ticks each), and every
tick's state is written ($SM_PAUSE_PROBE): the effects as a fixed camera draws them (a hash of the draw list), the effects' steps, the
games' voices heard and held, and the tick's rendered sound ($SM_AUDIO_SOLO=games: the games' own sounds alone, the menus' and the
music off: the pause's own sound is the menus'). Nothing is played aloud: the sound is rendered into a WAV and measured.

For every pause it fails when:
  - the effects' draw list changes from the tick before the pause to its last tick (an effect moved, emitted, faded or ended);
  - the effects stepped during it;
  - a game voice is still heard after the pause's first tick (a loop playing on);
  - the games' sound isn't silent over the pause's last TAIL ticks, nor ten times below its first ticks (anything a ticker or a frame
    started; a stage's reverb rings out from the sounds the pause cut, falling away as the game's own effect bus does);
  - the effects don't step again after it (the resume).
And when a pause is shorter than PAUSE_LEN (the run cut it: judged, its last ticks would be its first, the cut's own tick among them).
And for the whole run when no pause held anything at all (no live effect and no voice held: the script missed its moves).

Every Ultimate fighter by default (the roster of data/fighters.toml), and four of each other game (SAMPLE). Exit 77 without the app or
the games' data. Each run writes into a temporary folder (or --keep DIR) and is removed afterwards.
"""
import argparse
import concurrent.futures as cf
import os
import shutil
import subprocess
import sys
import tempfile
import tomllib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SKIP = 77
PAUSE_LEN = 45
TAIL = 15
SILENT_RMS = 1e-4
FALL = 0.1          # ... or this much below the pause's first ticks (a reverb's tail falling away)
# (World tick from GO, buttons, stick x, stick y); each line holds until the next
SCRIPT = [(0, "-", 0, 0), (20, "B", 0, 0), (140, "-", 0, 0), (180, "B", 0, 127), (300, "-", 0, 0), (320, "B", 0, -127),
          (420, "-", 0, 0), (440, "B", 127, 0), (520, "-", 0, 0), (540, "R", 0, 0), (600, "-", 0, 0), (620, "-", 127, 0),
          (680, "-", 0, 0), (700, "A", 0, 127), (706, "A", 0, 0), (760, "-", 0, 0)]
PAUSES = [80, 220, 360, 470, 570, 650, 730]   # World ticks from GO: inside each move above
SAMPLE = {
    "ssb64": ["ssb64:fox", "ssb64:samus", "ssb64:ness", "ssb64:kirby"],
    "melee": ["melee:fox", "melee:samus", "melee:link", "melee:peach"],
    "brawl": ["brawl:pikachu", "brawl:robot", "brawl:snake", "brawl:pit"],
    "sm4sh": ["sm4sh:mario", "sm4sh:samus", "sm4sh:rosetta", "sm4sh:rockman"],
}
STAGE = {"melee": "final destination", "brawl": "final destination", "sm4sh": "final destination", "ultimate": "final destination"}   # (SSB64: its default stage)


def roster(game):
    """Every playable pick of the game, forms included and partners left out (spawn_sweep.py's roster)."""
    with open(os.path.join(ROOT, "data", "fighters.toml"), "rb") as f:
        m = tomllib.load(f)["fighter"]
    partners = {e[game].get("partner") for e in m.values() if isinstance(e.get(game), dict)}
    out = []
    for e in m.values():
        g = e.get(game)
        if not isinstance(g, dict) or "kind" not in g:
            continue
        if e.get("playable", True) is False or g["kind"] in partners or g.get("status") == "broken":
            continue
        if g["kind"] not in out:
            out.append(g["kind"])
    return [f"{game}:{k}" for k in out]


def run_group(exe, base, n, fighters):
    d = os.path.join(base, f"g{n:02d}")
    os.makedirs(d, exist_ok=True)
    script = os.path.join(d, "demo.txt")
    with open(script, "w") as f:
        for t, b, sx, sy in SCRIPT:
            for p in range(len(fighters)):
                f.write(f"{t} {p} {b} {sx} {sy}\n")
    lib = os.path.join(d, "library.txt")
    open(lib, "a").close()
    settings = os.path.join(d, "settings.ini")
    open(settings, "a").close()
    probe = os.path.join(d, "probe.txt")
    # (the app's LOADING waits on the models and programs in wall time, so GO's session tick moves with the machine's load: with
    #  $SM_PAUSE_AT the app runs on past --ticks until the last pause has resumed, so this is a floor, not the run's length)
    ticks = 1100 + len(PAUSES) * PAUSE_LEN
    game = fighters[0].split(":")[0]
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SMASHENGINE_SETTINGS=settings, SM_NOTES="off", SM_DEMO_SCRIPT=script,
               SM_PAUSE_AT=",".join(f"{w}:{PAUSE_LEN}" for w in PAUSES), SM_PAUSE_PROBE=probe, SM_AUDIO_SOLO="games")
    cmd = [exe, "--no-pads", "--library", lib, "--log-dir", os.path.join(d, "logs"), "--players", ",".join(fighters),
           *(["--stage", STAGE[game]] if game in STAGE else []), "--stocks", "99", "--screenshot", os.path.join(d, "end.png"), "--ticks", str(ticks),
           "--audio-wav", os.path.join(d, "sound.wav")]
    try:
        r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=900)
    except subprocess.TimeoutExpired:
        return fighters, None, "timed out"
    if not os.path.exists(probe) or os.path.getsize(probe) < 100:
        return fighters, None, f"no probe lines (exit {r.returncode}): {(r.stdout + r.stderr)[-600:]}"
    rows = []
    with open(probe) as f:
        for ln in f:
            if ln.startswith("#"):
                continue
            p = ln.split()
            rows.append({"tick": int(p[0]), "world": int(p[1]), "paused": p[2] == "1", "hash": p[3], "nv": int(p[4]),
                         "live": int(p[6]), "steps": int(p[7]), "rms": float(p[9]), "voices": int(p[10]), "vheld": int(p[11])})
    return fighters, rows, None


def judge(fighters, rows):
    """The findings of one run (empty: it passed) and what its pauses held (live effects, voices)."""
    bad, held_fx, held_voices = [], 0, 0
    spans, i = [], 0
    while i < len(rows):
        if rows[i]["paused"]:
            j = i
            while j < len(rows) and rows[j]["paused"]:
                j += 1
            spans.append((i, j))
            i = j
        else:
            i += 1
    if len(spans) != len(PAUSES):
        bad.append(f"{len(spans)} pauses seen, {len(PAUSES)} asked for")
    for k, (a, b) in enumerate(spans):
        before, first, last = rows[a - 1] if a else rows[a], rows[a], rows[b - 1]
        where = f"pause {k + 1} (World tick {first['world']}, session {first['tick']}..{last['tick']})"
        if b - a < PAUSE_LEN:   # (the app runs on past --ticks until the last pause has resumed: a short one is the run cut, not judged)
            bad.append(f"{where}: {b - a} ticks long, {PAUSE_LEN} asked for (the run ended {'inside it' if b == len(rows) else 'early'})")
            continue
        held_fx = max(held_fx, first["live"])
        held_voices = max(held_voices, first["vheld"])
        if len({r["hash"] for r in rows[a:b]} | {before["hash"]}) > 1:
            n = next(r["tick"] for r in rows[a:b] if r["hash"] != before["hash"])
            bad.append(f"{where}: the effects changed while paused (first at session tick {n})")
        if last["steps"] != first["steps"] or first["steps"] != before["steps"]:
            bad.append(f"{where}: the effects stepped {last['steps'] - before['steps']} time(s) while paused")
        heard = [r["tick"] for r in rows[a + 1:b] if r["voices"]]
        if heard:
            bad.append(f"{where}: game voices still heard while paused (session ticks {heard[0]}..{heard[-1]})")
        # (a stage's reverb rings out from the sounds the pause cut, as the game's own effect bus does: falling, not held)
        early = rows[a + 1:a + 6]
        late = rows[max(a, b - TAIL):b]
        e_rms = sum(r["rms"] for r in early) / max(1, len(early))
        l_rms = sum(r["rms"] for r in late) / max(1, len(late))
        if l_rms > SILENT_RMS and l_rms > FALL * e_rms:
            bad.append(f"{where}: the games' sound not silent at its end (rms {l_rms:.5f} over its last {len(late)} ticks, {e_rms:.5f} at its start)")
        after = rows[b:b + 4]
        if len(after) >= 2 and after[-1]["steps"] <= last["steps"]:
            bad.append(f"{where}: the effects didn't step again after the resume")
    if spans and not held_fx and not held_voices:
        bad.append("no pause held a live effect or a game voice: the script missed its moves")
    return bad, held_fx, held_voices


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("exe")
    ap.add_argument("--games", default="ultimate,ssb64,melee,brawl,sm4sh", help="the games (Ultimate: its whole roster; the others: SAMPLE)")
    ap.add_argument("--only", help="these fighters only (game:kind,...), in groups of four")
    ap.add_argument("-j", type=int, default=4)
    ap.add_argument("--keep", help="write the runs here and keep them")
    a = ap.parse_args()
    if not os.path.exists(a.exe):
        print(f"SKIP: no {a.exe}")
        return SKIP
    if not os.environ.get("SM_CACHE_DIR") and not os.environ.get("SM_GAMEDATA_DIR"):
        print("SKIP: no game data")
        return SKIP
    picks = []
    if a.only:
        picks = a.only.split(",")
    else:
        for g in a.games.split(","):
            picks += roster("ultimate") if g == "ultimate" else SAMPLE.get(g, [])
    groups, by_game = [], {}
    for f in picks:
        by_game.setdefault(f.split(":")[0], []).append(f)
    for fs in by_game.values():
        groups += [fs[i:i + 4] for i in range(0, len(fs), 4)]
    base = a.keep or tempfile.mkdtemp(prefix="pausefx_", dir=os.path.join(os.environ.get("SM_CACHE_DIR", tempfile.gettempdir()), "scratch")
                                      if os.path.isdir(os.path.join(os.environ.get("SM_CACHE_DIR", ""), "scratch")) else None)
    os.makedirs(base, exist_ok=True)
    fails, skipped = 0, 0
    try:
        with cf.ThreadPoolExecutor(max_workers=max(1, a.j)) as ex:
            futs = [ex.submit(run_group, a.exe, base, n, g) for n, g in enumerate(groups)]
            for fu in cf.as_completed(futs):
                fighters, rows, err = fu.result()
                name = ",".join(fighters)
                if err:
                    if "data" in err.lower() and "missing" in err.lower():
                        print(f"skip {name}: {err}")
                        skipped += 1
                        continue
                    print(f"FAIL {name}: {err}")
                    fails += 1
                    continue
                bad, fx, vo = judge(fighters, rows)
                if bad:
                    fails += 1
                    print(f"FAIL {name}")
                    for b in bad:
                        print(f"     {b}")
                else:
                    print(f"ok   {name}: {len(PAUSES)} pauses, up to {fx} live effects and {vo} game voices held, nothing moved or played")
                sys.stdout.flush()
    finally:
        if not a.keep:
            shutil.rmtree(base, ignore_errors=True)
    if skipped == len(groups):
        print("SKIP: no game data for any group")
        return SKIP
    print(f"{len(groups) - fails - skipped} of {len(groups)} groups passed" + (f" ({skipped} skipped)" if skipped else ""))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
