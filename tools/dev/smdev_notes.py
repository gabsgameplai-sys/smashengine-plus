"""smdev notes: the playtest notes of our app's matches (docs/PLAYTEST.md "Voice notes").

Developer builds of the app record every local match into its own folder under $SM_NOTES_DIR (default
$SM_CACHE_DIR/playtest_notes): match.smrep (+ .markers), snapshot.bin, match.desc, setup.json, notes.jsonl and each note's
note_NNN.wav. A note is a push-to-talk voice note pinned to the match tick, transcribed by whisper.cpp.

    smdev notes [FOLDER|latest]              a match's notes: tick, seconds into the match, transcript
    smdev notes --list [DAY]                 the match folders (of a day, YYYY-MM-DD), each with its note count
    smdev notes --replay FOLDER N            replay that match to a few seconds before note N (the app's --replay path)
    smdev notes --export [DAY] [-o FILE]     every note of a day as markdown: a section per match, its setup, then its notes

FOLDER is a path or a folder name under the root. A replay plays on the build that recorded it (the app warns when the
build id differs).
"""
import json
import os
import subprocess
import sys

import smdev_lib as L

TICKS_PER_S = 60.0


def root():
    return os.environ.get("SM_NOTES_DIR") or os.path.join(L.CACHE_ROOT, "playtest_notes")


def folders(base=None, day=None):
    """Match folders under the root, oldest first (their names start with the date and time)."""
    base = base or root()
    if not os.path.isdir(base):
        return []
    out = [os.path.join(base, d) for d in sorted(os.listdir(base))
           if os.path.isfile(os.path.join(base, d, "match.smrep")) or os.path.isfile(os.path.join(base, d, "notes.jsonl"))]
    if day:
        out = [d for d in out if os.path.basename(d).startswith(day)]
    return out


def resolve(arg, base=None):
    base = base or root()
    if not arg or arg == "latest":
        fs = folders(base)
        if not fs:
            L.die(f"no match folders under {base}")
        return fs[-1]
    if os.path.isdir(arg):
        return arg
    if os.path.isdir(os.path.join(base, arg)):
        return os.path.join(base, arg)
    cands = [d for d in folders(base) if os.path.basename(d).startswith(arg)]
    if len(cands) == 1:
        return cands[0]
    L.die(f"{arg}: no such match folder under {base}" + (f" ({len(cands)} start so)" if cands else ""))


def read_notes(folder):
    notes = []
    p = os.path.join(folder, "notes.jsonl")
    if os.path.exists(p):
        with open(p) as f:
            for line in f:
                try:
                    notes.append(json.loads(line))
                except ValueError:
                    pass
    return sorted(notes, key=lambda n: n.get("n", 0))


def read_setup(folder):
    try:
        with open(os.path.join(folder, "setup.json")) as f:
            return json.load(f)
    except (OSError, ValueError):
        return {}


def setup_line(st):
    if not st:
        return "(no setup.json)"
    ps = ", ".join(f"P{p.get('port')} {p.get('fighter')} ({p.get('game')}"
                   + (f", costume {p.get('costume')}" if p.get("costume") else "")
                   + (f", CPU {p.get('cpu')}" if p.get("cpu") else "") + ")" for p in st.get("players", []))
    stage = st.get("stage", {})
    return f"{ps} on {stage.get('label') or stage.get('index')} ({stage.get('game')}); {st.get('stocks') or 'default'} stocks; build {st.get('build_id')}"


def players_line(n):
    """Each player at the press: fighter (the body in play after a form swap), percent, state (id, name) and its frame."""
    def one(p):
        body = f" as {p['body']}" if p.get("body") else ""
        name = f" {p['state_name']}" if p.get("state_name") else ""
        return f"P{p.get('port')} {p.get('fighter')}{body} {p.get('percent', 0):.0f}% state {p.get('state')}{name} f{p.get('state_frame')}"
    return "; ".join(one(p) for p in n.get("players", []) if "percent" in p)


def note_line(n):
    t = n.get("match_tick", 0)
    text = n.get("transcript") or ("(" + (n.get("error") or n.get("status", "?")) + ")")
    after = " (after the match)" if n.get("after_match") else ""
    who = players_line(n)
    return f"{n.get('n'):>3}  tick {n.get('tick')}  {t / TICKS_PER_S:6.1f} s{after}  {text}" + (f"\n       {who}" if who else "")


def export_md(fs):
    """Markdown for the coordinator: a section per match (its setup, then its notes with their ticks)."""
    out = []
    for d in fs:
        notes = read_notes(d)
        st = read_setup(d)
        out.append(f"## {os.path.basename(d)}\n")
        out.append(f"- Setup: {setup_line(st)}")
        out.append(f"- Folder: `{os.path.basename(d)}` (replay: `smdev notes --replay {os.path.basename(d)} N`)\n")
        if not notes:
            out.append("_No notes._\n")
            continue
        for n in notes:
            t = n.get("match_tick", 0)
            text = n.get("transcript") or f"_(no transcript: {n.get('error') or n.get('status', '?')})_"
            who = players_line(n)
            out.append(f"{n.get('n')}. **tick {n.get('tick')}** ({t / TICKS_PER_S:.1f} s in{', after the match' if n.get('after_match') else ''}): "
                       f"{text}" + (f"  \n   <sub>{who}; clip {n.get('clip')}</sub>" if who else f"  \n   <sub>clip {n.get('clip')}</sub>"))
        out.append("")
    return "\n".join(out) + "\n"


def cmd_notes(a):
    if a.replay:
        folder = resolve(a.replay)
        notes = read_notes(folder)
        if a.n is None and a.folder and a.folder.isdigit():   # (`--replay FOLDER N`: N lands in the first positional)
            a.n = int(a.folder)
        if a.n is None:
            L.die("--replay FOLDER N: which note")
        m = [n for n in notes if n.get("n") == a.n]
        if not m:
            L.die(f"note {a.n} isn't in {folder} (notes: {', '.join(str(n.get('n')) for n in notes) or 'none'})")
        start = read_setup(folder).get("start_tick", 0)
        seek = max(start, m[0]["tick"] - a.lead)
        cmd = [L.tool("smashengine"), "--replay", folder, "--replay-seek", str(seek)]
        if a.headless:
            out = os.path.join(os.environ.get("SMDEV_OUT", "/tmp/smashengine/dev"), "notes")
            os.makedirs(out, exist_ok=True)
            lib = os.path.join(out, "library.txt")
            open(lib, "a").close()
            cmd += ["--headless", "--library", lib, "--log-dir", os.path.join(out, "logs"), "--no-pads",
                    "--quit-at", str(m[0]["tick"] + 30)]
        print(f"note {a.n}: tick {m[0]['tick']}: {m[0].get('transcript') or '(no transcript)'}")
        print(" ".join(cmd))
        env = dict(os.environ)
        if a.headless:
            env["SDL_AUDIO_DRIVER"] = "dummy"
        return subprocess.run(cmd, env=env).returncode
    if a.export is not None:
        day = a.export or None
        fs = folders(day=day)
        if not day and fs:   # (the newest folder's day)
            day = os.path.basename(fs[-1])[:10]
            fs = folders(day=day)
        if not fs:
            L.die(f"no match folders{' of ' + day if day else ''} under {root()}")
        md = f"# Playtest notes {day}\n\n" + export_md(fs)
        if a.out:
            with open(a.out, "w") as f:
                f.write(md)
            print(f"{a.out}: {len(fs)} matches, {sum(len(read_notes(d)) for d in fs)} notes")
        else:
            sys.stdout.write(md)
        return 0
    if a.list is not None:
        fs = folders(day=a.list or None)
        for d in fs:
            print(f"{len(read_notes(d)):>3} notes  {os.path.basename(d)}")
        if not fs:
            print(f"no match folders under {root()}")
        return 0
    folder = resolve(a.folder)
    st = read_setup(folder)
    print(f"{os.path.basename(folder)}: {setup_line(st)}")
    notes = read_notes(folder)
    for n in notes:
        print(note_line(n))
    if not notes:
        print("  (no notes)")
    return 0


def add_parser(sub):
    p = sub.add_parser("notes", help="our app's match recordings and their voice notes: list, replay to a note, export a day "
                                     "as markdown (docs/PLAYTEST.md \"Voice notes\")", description=__doc__,
                       formatter_class=__import__("argparse").RawDescriptionHelpFormatter)
    p.add_argument("folder", nargs="?", default="latest", help="a match folder (a path or a name under the root), or latest")
    p.add_argument("n", nargs="?", type=int, help="with --replay: the note")
    p.add_argument("--list", nargs="?", const="", metavar="DAY", help="the match folders (of a day: YYYY-MM-DD)")
    p.add_argument("--replay", metavar="FOLDER", help="replay that match to a few seconds before note N")
    p.add_argument("--lead", type=int, default=180, help="with --replay: ticks before the note (default 180, 3 s)")
    p.add_argument("--headless", action="store_true", help="with --replay: no window; quits 30 ticks past the note")
    p.add_argument("--export", nargs="?", const="", metavar="DAY", help="every note of a day (default: the newest folder's) as markdown")
    p.add_argument("-o", "--out", help="with --export: write the markdown here")
    p.set_defaults(fn=cmd_notes)
