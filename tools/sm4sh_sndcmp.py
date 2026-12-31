#!/usr/bin/env python3
"""Compare Smash 4's sound with ours for one scenario: the sound calls tick by tick, and the two mixes' onsets and energy.

    tools/sm4sh_sndcmp.py tests/sm4sh/SCENARIO.txt [--ref DIR] [--sim build/sm4shsim] [--out DIR] [--shift N]
                          [--from T] [--to T] [--ports 0,1] [--all] [--no-wav] [--music]

The game's side is a Cemu recording of the scenario made with the audio capture (probes/cemu/run_probe.py):

    probes/cemu/run_probe.py tests/sm4sh/X.txt $SM_CACHE_DIR/sm4sh/sndref/X.jsonl --ticks N \\
        --sndlog $SM_CACHE_DIR/sm4sh/sndref/X.jsonl.snd --wav $SM_CACHE_DIR/sm4sh/sndref/X.jsonl.wav

(DIR, default $SM_CACHE_DIR/sm4sh/sndref, holds X.jsonl, X.jsonl.snd, X.jsonl.wav, X.jsonl.wav.ticks; the WAVs are the
game's audio: they stay in the cache, never in the repo). Ours is sm4shsim run on the same script against that trace,
with --sfx-out (the sound events, names resolved as the app resolves them) and --wav-out (Smash 4's sound through the
app's mixer, offline; --music keeps the stage's song, off by default: the game's song is in its mix whatever we do).

1. Calls. The game's rows are the sound module's play / stop calls (sm4sh_probe.c on_sndmod_hook: every caller, the
   scripts, the MSC and the game's own code) and their results: a play's handle, or -1 when nothing started (a
   sequence that picked no variant, a sound refused); a stop's 0 (stopped) or -1 (nothing of that id was playing).
   Ours are sm4shsim's events (play, stop by id, hit, the game code's common sounds). Each side is reduced to
   (tick, port, play/stop, id); the offset of our ticks to the game's is searched over -3..3 (or --shift). Stops by
   flags (ours, id 0) and the game's stop_status_se are listed with --all only.
2. Mixes. Each tick's slice of the game's WAV (its .ticks file: the sample frame at each tick's update start, moved by
   the mixer's latency, measured on the first sound played: 240 frames, 5 ms, in the recordings of 2026-12-28) and of
   ours (800 frames a tick from tick -1) is high-passed (first difference: the song's low end drops out) and reduced
   to its energy in dB, with the envelopes' correlation where both are audible and the level difference. Onsets (a rise of --rise dB over the last three ticks' minimum, above -50 dB) are
   listed for both, matched within 2 ticks, each with the calls around it.
3. Spectrograms: ffmpeg's showspectrumpic of the same tick range of both, SCENARIO.game.png / .ours.png and the
   two stacked (game on top) in SCENARIO.spec.png, in --out (default $SM_CACHE_DIR/scratch/sndcmp).

The report goes to stdout and to --out/SCENARIO.sndcmp.txt.
"""
import argparse
import array
import collections
import json
import math
import os
import re
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
CACHE = os.environ.get("SM_CACHE_DIR", os.path.join(ROOT, "cache"))   # ($SM_CACHE_DIR: the import cache folder, as the other tools take it)
PER = 800   # frames a tick at 48 kHz, 60 ticks a second
RATE = 48000


# --- WAV reading (16-bit PCM or 32-bit float; no numpy) ----------------------------------------------------------------
def read_wav(path):
    """-> (rate, channels, mono samples as an array('f') in -1..1)"""
    with open(path, "rb") as f:
        data = f.read()
    if data[:4] != b"RIFF" or data[8:12] != b"WAVE":
        sys.exit(f"{path}: not a WAV")
    pos, fmt, pcm = 12, None, None
    while pos + 8 <= len(data):
        cid, size = data[pos:pos + 4], struct.unpack("<I", data[pos + 4:pos + 8])[0]
        body = data[pos + 8:pos + 8 + size]
        if cid == b"fmt ":
            fmt = struct.unpack("<HHIIHH", body[:16])
        elif cid == b"data":
            pcm = body
        pos += 8 + size + (size & 1)
    if not fmt or pcm is None:
        sys.exit(f"{path}: no fmt / data chunk")
    tag, ch, rate, _, _, bits = fmt
    if tag == 1 and bits == 16:
        a = array.array("h")
        a.frombytes(pcm[:len(pcm) // 2 * 2])
        scale = 1.0 / 32768.0
    elif tag == 3 and bits == 32:
        a = array.array("f")
        a.frombytes(pcm[:len(pcm) // 4 * 4])
        scale = 1.0
    else:
        sys.exit(f"{path}: format {tag}/{bits} bits not read")
    if sys.byteorder == "big":
        a.byteswap()
    n = len(a) // ch
    mono = array.array("f", (sum(a[i * ch + c] for c in range(ch)) * scale / ch for i in range(n)))
    return rate, ch, mono


def tick_energy(mono, start, end):
    """dB of the first difference's RMS over [start, end)"""
    start, end = max(1, start), min(len(mono), end)
    if end <= start:
        return -100.0
    s = 0.0
    prev = mono[start - 1]
    for i in range(start, end):
        d = mono[i] - prev
        prev = mono[i]
        s += d * d
    rms = math.sqrt(s / (end - start))
    return 20 * math.log10(rms) if rms > 1e-6 else -100.0


def onsets(env, ticks, rise, floor=-50.0):
    out = []
    for i in range(3, len(env)):
        base = min(env[i - 3:i])
        if env[i] > floor and env[i] - base >= rise and not (out and out[-1] >= ticks[i] - 2):
            out.append(ticks[i])
    return out


def corr(x, y):
    n = len(x)
    if n < 3:
        return 0.0
    mx, my = sum(x) / n, sum(y) / n
    sxy = sum((a - mx) * (b - my) for a, b in zip(x, y))
    sx = math.sqrt(sum((a - mx) ** 2 for a in x))
    sy = math.sqrt(sum((b - my) ** 2 for b in y))
    return sxy / (sx * sy) if sx > 0 and sy > 0 else 0.0


# --- the calls ----------------------------------------------------------------------------------------------------------
def owner_port(own):
    if "f" in own:
        return own["f"]
    if "port" in own:
        return own["port"]
    return -1


def owner_text(own):
    if "f" in own:
        return f"p{own['f']}"
    if "w" in own:
        return f"p{own.get('port', '?')}/wpn{own.get('kind', '?')}"
    return "-"


def load_game(path):
    rows = []
    for line in open(path, errors="replace"):
        try:
            r = json.loads(line)
        except ValueError:
            continue
        if r.get("ev") != "sndmod":
            continue
        fn = r["fn"]
        if fn.startswith("play"):
            kind = "play"
        elif fn == "stop_se":
            kind = "stop"
        elif fn == "stop_status_se":
            kind = "stop_status"
        else:
            continue
        ret = r.get("ret")
        # one sound, two entries: Villager's footsteps go play_se -> play_se2 (the same handle back from both); keep the outer call
        if kind == "play" and ret not in (None, "FFFFFFFF") and any(o["kind"] == "play" and o["t"] == r["t"] and o["ret"] == int(ret, 16)
                                                                  for o in rows[-4:]):
            continue
        rows.append({"t": r["t"], "port": owner_port(r["own"]), "who": owner_text(r["own"]), "kind": kind, "fn": fn,
                     "id": int(r["id"], 16), "ret": None if ret is None else int(ret, 16)})
    return rows


def load_ours(path):
    rows, names = [], {}
    for line in open(path):
        r = json.loads(line)
        if r["type"] == "name":
            names[int(r["id"], 16)] = r["name"]
            continue
        if "tick" not in r:
            continue
        if r["type"] == "play":
            idv = int(r["id"], 16)
            # a sequence: the variant it picked (none: nothing plays), as the game's handle says
            kind, pick = "play", int(r["pick"], 16) if "pick" in r else None
            rows.append({"t": r["tick"], "port": r["port"], "who": f"p{r['port']}" + (f"/{r['weapon']}" if "weapon" in r else ""),
                         "kind": kind, "fn": "play", "id": idv, "pick": pick, "name": r.get("name", ""),
                         "unique": bool(r.get("flags", 0) & 0x400)})
            if r.get("name"):
                names.setdefault(idv if pick is None else pick, r["name"])
        elif r["type"] == "stop":
            idv = int(r["id"], 16)
            rows.append({"t": r["tick"], "port": r["port"], "who": f"p{r['port']}", "kind": "stop" if idv else "stop_status",
                         "fn": "stop", "id": idv, "name": ""})
        elif r["type"] in ("hit", "common"):
            idv = int(r.get("id", "0xffffffff"), 16)
            rows.append({"t": r["tick"], "port": r["port"], "who": f"p{r['port']}", "kind": "play", "fn": r["type"], "id": idv,
                         "name": r.get("name", "")})
            if r.get("name") and idv != 0xFFFFFFFF:
                names.setdefault(idv, r["name"])
    return rows, names


def key(r):
    return (r["port"], r["kind"], r["id"])


def match_calls(game, ours, shift):
    """-> list of (game row or None, ours row or None, dt) with dt = game tick - (ours tick + shift)"""
    pool = collections.defaultdict(list)
    for o in ours:
        pool[key(o)].append(o)
    used, out = set(), []
    for g in game:
        best = None
        for o in pool.get(key(g), []):
            if id(o) in used:
                continue
            dt = g["t"] - (o["t"] + shift)
            if abs(dt) <= 3 and (best is None or abs(dt) < abs(best[1])):
                best = (o, dt)
        if best:
            used.add(id(best[0]))
            out.append((g, best[0], best[1]))
        else:
            out.append((g, None, None))
    for o in ours:
        if id(o) not in used:
            out.append((None, o, None))
    out.sort(key=lambda x: (x[0]["t"] if x[0] else x[1]["t"] + shift))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("script")
    ap.add_argument("--ref", default=os.path.join(CACHE, "sm4sh", "sndref"), help="the game's recording folder")
    ap.add_argument("--sim", default=os.path.join(ROOT, "build", "sm4shsim"))
    ap.add_argument("--out", default=os.path.join(CACHE, "scratch", "sndcmp"))
    ap.add_argument("--shift", type=int, help="our tick + SHIFT = the game's (default: searched over -3..3)")
    ap.add_argument("--from", dest="t0", type=int, help="first tick compared (default: the trace's first)")
    ap.add_argument("--to", dest="t1", type=int, help="last tick compared")
    ap.add_argument("--ports", help="only these owners' calls, e.g. 0,1")
    ap.add_argument("--all", action="store_true", help="also the stops by flags / by status and the -1 results")
    ap.add_argument("--rise", type=float, default=8.0, help="an onset's rise in dB (default 8)")
    ap.add_argument("--no-wav", action="store_true", help="the calls only")
    ap.add_argument("--music", action="store_true", help="our mix with the stage's song")
    args = ap.parse_args()

    name = os.path.splitext(os.path.basename(args.script))[0]
    base = os.path.join(args.ref, name + ".jsonl")
    for f in (base, base + ".snd"):
        if not os.path.exists(f):
            sys.exit(f"sm4sh_sndcmp: {f} missing: record the scenario with run_probe.py --sndlog --wav (see --help)")
    os.makedirs(args.out, exist_ok=True)
    ours_sfx = os.path.join(args.out, name + ".ours.sfx.jsonl")
    ours_wav = os.path.join(args.out, name + ".ours.wav")
    game = load_game(base + ".snd")
    game_all = list(game)
    ntrace = sum(1 for _ in open(base))
    ids = sorted({g["id"] for g in game if not g["id"] >> 31})
    cmd = [args.sim, "--inputs", args.script, "--trace", base, "--out", "/dev/null", "--sfx-out", ours_sfx,
           "--sfx-names", ",".join(f"0x{i:x}" for i in ids) or "0"]
    if not args.no_wav:
        cmd += ["--wav-out", ours_wav] + ([] if args.music else ["--wav-no-music"])
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        sys.exit(f"sm4sh_sndcmp: {' '.join(cmd)} failed:\n{r.stderr[-2000:]}")
    ours, names = load_ours(ours_sfx)

    if args.ports:
        keep = {int(p) for p in args.ports.split(",")}
        game = [g for g in game if g["port"] in keep]
        ours = [o for o in ours if o["port"] in keep]
    t0 = args.t0 if args.t0 is not None else 4
    t1 = args.t1 if args.t1 is not None else 4 + ntrace - 1
    game = [g for g in game if t0 <= g["t"] <= t1]
    ours = [o for o in ours if t0 - 3 <= o["t"] <= t1 + 3]
    if not args.all:
        # (a stop that found nothing is left out, and so is our stop of the same id within 3 ticks of one: both stopped nothing)
        void = [g for g in game if g["kind"] == "stop" and g["ret"] == 0xFFFFFFFF]
        game = [g for g in game if g["kind"] != "stop_status" and not (g["kind"] == "stop" and g["ret"] == 0xFFFFFFFF)]
        ours = [o for o in ours if o["kind"] != "stop_status"
                and not (o["kind"] == "stop" and any(g["port"] == o["port"] and g["id"] == o["id"] and abs(g["t"] - o["t"]) <= 3 for g in void))]
    # (a play whose result is -1 started nothing: it stays in the list, marked, since ours may start something there)

    shift = args.shift
    if shift is None:
        best = None
        for s in range(-3, 4):
            m = sum(1 for g, o, dt in match_calls(game, ours, s) if g and o and dt == 0)
            if best is None or m > best[1] or (m == best[1] and abs(s) < abs(best[0])):
                best = (s, m)
        shift = best[0]

    lines = []
    out = lines.append

    def nm(i):
        return names.get(i, "")

    out(f"# {name}: game {base}.snd, ours {ours_sfx}")
    out(f"# ticks {t0}..{t1}; our tick + {shift} = the game's")
    rows = match_calls(game, ours, shift)
    both = sum(1 for g, o, _ in rows if g and o)
    exact = sum(1 for g, o, dt in rows if g and o and dt == 0)
    gonly = [g for g, o, _ in rows if g and not o]
    # (a unique play, S4SE_F_UNIQUE, is the presentation's to drop while the owner's sound of that id plays on: listed, not counted)
    oonly = [o for g, o, _ in rows if o and not g and not o.get("unique")]
    out(f"calls: game {len(game)}, ours {len(ours)}; both {both} ({exact} on the tick), GAME ONLY {len(gonly)}, OURS ONLY {len(oonly)}")
    out("")
    out("  tick  who        call        id          name                                    result / ours")
    for g, o, dt in rows:
        if g:
            res = "-" if g["ret"] is None else ("-1 (nothing)" if g["ret"] == 0xFFFFFFFF else f"{g['ret']:#x}")
            mark = "both" if o and dt == 0 else (f"{'LATE' if dt < 0 else 'EARLY'} {abs(dt)}" if o else "GAME ONLY")
            extra = ""
            if o and o.get("pick") is not None:
                extra = f" ours picked {o['pick']:#010x}" + (f" {nm(o['pick'])}" if o['pick'] != 0xFFFFFFFF else " (nothing)")
            out(f"  {g['t']:4d}  {g['who']:<10} {g['fn']:<11} {g['id']:#010x}  {nm(g['id']) or (o['name'] if o else ''):<40} {res:<14} {mark}{extra}")
        else:
            extra = ""
            if o.get("pick") is not None:
                extra = f" (picked {o['pick']:#010x}" + (f" {nm(o['pick'])})" if o['pick'] != 0xFFFFFFFF else ": nothing)")
            out(f"  {o['t'] + shift:4d}  {o['who']:<10} {o['fn']:<11} {o['id']:#010x}  {o.get('name') or nm(o['id']):<40} {'':<14} {'UNIQUE (dropped while it plays)' if o.get('unique') else 'OURS ONLY'} (our tick {o['t']}){extra}")

    if not args.no_wav and os.path.exists(base + ".wav") and os.path.exists(base + ".wav.ticks"):
        out("")
        grate, gch, gm = read_wav(base + ".wav")
        orate, och, om = read_wav(ours_wav)
        if grate != RATE or orate != RATE:
            sys.exit("sm4sh_sndcmp: 48 kHz WAVs expected")
        tmap = {}
        for ln in open(base + ".wav.ticks"):
            p = ln.split()
            if len(p) == 2:
                tmap[int(p[0])] = int(p[1])
        tl = [t for t in range(t0, t1) if t in tmap and t + 1 in tmap]
        if not tl:
            sys.exit("sm4sh_sndcmp: the .ticks file covers none of the ticks")
        # the game's mixer latency: from the first play's tick to the first 3 ms its mix rises 10x over the 30 ms before it
        lat = 0
        firsts = [g for g in game_all if g["kind"] == "play" and g["ret"] != 0xFFFFFFFF and g["t"] in tmap]
        if firsts:
            s_req = tmap[firsts[0]["t"]]

            def rms(a, b):
                seg = gm[max(0, a):max(0, b)]
                return math.sqrt(sum(x * x for x in seg) / len(seg)) if seg else 0.0
            floor = rms(s_req - 1440, s_req)
            for k in range(0, 4800, 48):
                if rms(s_req + k, s_req + k + 144) > max(10 * floor, 1e-3):
                    lat = k
                    break
        genv = {t: tick_energy(gm, tmap[t] + lat, tmap[t + 1] + lat) for t in tl}
        oenv = {t: tick_energy(om, (t - shift + 1) * PER, (t - shift + 2) * PER) for t in tl}
        sel = [t for t in tl if oenv[t] > -60 and genv[t] > -60]
        c = corr([genv[t] for t in sel], [oenv[t] for t in sel])
        out(f"mixes: game {base}.wav ({gch} ch), ours {ours_wav} ({och} ch){' with the song' if args.music else ', no song'}")
        out(f"  the game's mix starts a sound {lat} frames ({lat / RATE * 1000:.1f} ms) after its tick's update (the first play, "
            f"{nm(firsts[0]['id']) if firsts else '-'}); its windows are moved by that")
        out(f"  envelope (high-passed, dB a tick) correlation where both are audible: {c:.3f} over {len(sel)} ticks (the game's song "
            f"sits under its whole mix)")
        g_db = [genv[t] for t in tl]
        o_db = [oenv[t] for t in tl]
        aud = [(a, b) for a, b in zip(g_db, o_db) if a > -50 and b > -50]
        if aud:
            out(f"  level where both are audible: ours - game = {sum(b - a for a, b in aud) / len(aud):+.1f} dB (mean over {len(aud)} ticks)")
        gon = onsets(g_db, tl, args.rise)
        oon = onsets(o_db, tl, args.rise)
        out(f"  onsets (rise >= {args.rise:g} dB): game {len(gon)}, ours {len(oon)}")
        calls_at = collections.defaultdict(list)
        for g in game:
            if g["kind"] == "play" and g["ret"] != 0xFFFFFFFF:
                calls_at[g["t"]].append(f"game {g['who']} {nm(g['id']) or hex(g['id'])}")
        for o in ours:
            if o["kind"] == "play" and o.get("pick") != 0xFFFFFFFF:
                calls_at[o["t"] + shift].append(f"ours {o['who']} {o.get('name') or hex(o['id'])}")

        def near(t):
            return "; ".join(x for d in range(-3, 2) for x in calls_at.get(t + d, []))
        listed, taken = [], set()
        for t in gon:
            m = [x for x in oon if abs(t - x) <= 2 and x not in taken]
            if m:
                taken.add(m[0])
                listed.append((t, f"both{'' if m[0] == t else f' ({m[0] - t:+d})'}"))
            else:
                listed.append((t, "GAME ONLY"))
        listed += [(x, "OURS ONLY") for x in oon if x not in taken]
        for t, kind in sorted(listed):
            ge, oe = genv.get(t, -100), oenv.get(t, -100)
            out(f"  {t:4d}  {kind:<9}  game {ge:6.1f} dB  ours {oe:6.1f} dB   {near(t)}")
        # spectrograms of the same range
        try:
            g_ss = tmap[tl[0]] / RATE
            g_len = (tmap[tl[-1]] - tmap[tl[0]]) / RATE
            o_ss = (tl[0] - shift + 1) * PER / RATE
            gp, op, both_png = (os.path.join(args.out, f"{name}.{k}.png") for k in ("game", "ours", "spec"))
            spec = "showspectrumpic=s=1200x300:legend=0:scale=log:fscale=log:color=intensity"
            for src, ss, dst in ((base + ".wav", g_ss, gp), (ours_wav, o_ss, op)):
                subprocess.run(["ffmpeg", "-nostdin", "-loglevel", "error", "-y", "-ss", f"{ss:.4f}", "-t", f"{g_len:.4f}", "-i", src,
                                "-lavfi", spec, dst], check=True)
            subprocess.run(["ffmpeg", "-nostdin", "-loglevel", "error", "-y", "-i", gp, "-i", op, "-filter_complex", "vstack", both_png],
                           check=True)
            out(f"  spectrograms (ticks {tl[0]}..{tl[-1]}, game on top): {both_png}")
        except (OSError, subprocess.CalledProcessError) as e:
            out(f"  (no spectrograms: {e})")
    text = "\n".join(lines)
    print(text)
    with open(os.path.join(args.out, name + ".sndcmp.txt"), "w") as f:
        f.write(text + "\n")


if __name__ == "__main__":
    main()
