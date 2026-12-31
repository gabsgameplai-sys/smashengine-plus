"""smdev_verify.py: `smdev verify`, a playtest of a fighter against the original game (docs/PLAYTEST.md).

    smdev verify GAME FIGHTER [--opponent F] [--stage S] [--opponents G:F,...] [--solo] [--bots-on | --dummies]
                              [--human-port 2] [--emu-cpu LEVEL] [--no-emu-cpu-idle] [--start emu|engine|mirror]
                              [--record] [--engine-window X,Y,W,H] [--emu-window X,Y,W,H]
    smdev verify GAME FIGHTER --rotate [--rotate-list G:F,...] [--rotate-cpus]   (the opponents rotate through a list: §"Rotating")
    smdev verify --replay SESSION [--marker N]

One session: tools/padrouter takes the GameCube adapter; the original game boots in its emulator straight into a match
with FIGHTER (tools/emu_match.py --padrouter: its pads from the router, its settings tool-managed); our app boots the
same fighter in a four-player cross-game testbed (three fighters of other games, the app's bots, unless --solo; they
stand until toggled with a pad combo, --bots-on: fighting from the start; the emulator's CPU opponent too, in Melee,
from the same combo); the pads go to the emulator first, and the
user plays both, switching with the pad combo; markers drop notes into the logs. At the end the session's facts
(the setup, the markers, the CPUs' changes) go into the session folder's session.json, from which a report is written
afterwards (no template: docs/PLAYTEST.md §5). With --record our side is recorded too (engine.smr), and replays
exactly (--replay), a marker's moment first (--marker N).
"""
import datetime
import json
import os
import random
import re
import shutil
import signal
import subprocess
import sys
import time

import smdev_lib as L

ROOT = L.ROOT
PLAYTEST_DIR = os.environ.get("SMDEV_PLAYTEST_DIR", os.path.join(L.CACHE_ROOT, "playtest"))
EMU_GAMES = ("ssb64", "melee", "brawl", "sm4sh", "ultimate")
# The emulator's live mute (docs/PLAYTEST.md "Sound"; padrouter --emu-sound): Eden's probes build takes a request file in its
# probe folder (tools/emu_match.py PROBE_DIR); mupen64plus's probe (m64probe) reads the router's stream itself; Cemu's probes
# build (CEMU_MUTE_REQ, since 2026-12-28) a request file in emu_match's play settings folder, or in a warm pool slot's probe
# folder; Dolphin has no live hook yet (the router keeps its state and says so; --mute emu still starts it muted).
EDEN_MUTE_REQ = os.path.expanduser("~/.local/share/eden/sdmc/smashprobe/mute.req")
CEMU_MUTE_REQ = os.path.join(os.environ.get("EMU_MATCH_CACHE", os.path.join(L.CACHE_ROOT, "emu")), "cemu-padrouter", "mute.req")
EMU_SOUND = {"ultimate": "file:" + EDEN_MUTE_REQ, "ssb64": "probe", "melee": "none:Dolphin (Melee)",
             "brawl": "none:Dolphin (Brawl)", "sm4sh": "none:Cemu (Smash 4)"}
# the pool games (docs/PLAYTEST.md "Warm pool"): smdev --warm, emu_match --park
POOL_GAMES = ("sm4sh", "ultimate")


def cemu_live_mute():
    """True when Cemu's build has the live mute (CEMU_MUTE_REQ; tools/emu_bg.py cemu_has_pool)."""
    sys.path.insert(0, os.path.join(ROOT, "tools"))
    import emu_bg
    return emu_bg.cemu_has_pool(os.path.expanduser("~/emulator_codebases/cemu/bin/Cemu_release"))
# The cross-game testbed's opponents: well-ported fighters (DESIGN §1.1, docs/PORTING.md §1), so a problem points at
# the fighter under test. One game from each group, never the tested fighter's own.
WELL_PORTED = {"ssb64": ["fox", "mario"], "melee": ["fox", "falco", "marth", "captain_falcon", "jigglypuff"],
               "brawl": ["fox"], "sm4sh": ["fox", "mario"], "ultimate": ["fox", "mario"]}
GROUPS = (("ssb64",), ("melee", "brawl"), ("sm4sh", "ultimate"))
# The emulator side's default opponent (1v1; Smash 4's and Ultimate's play route make it a CPU)
DEFAULT_OPPONENT = "fox"


TITLEBAR = 28   # a macOS window's title bar in points (tools/playtest/plan.h PT_TITLEBAR)


# the stage Ultimate playtests use when --stage is not given (the game's own stage folder name, which our app also takes)
ULT_DEFAULT_STAGE = "end"


def window_rect(text):
    """X,Y,W,H (a window's frame in screen points)."""
    try:
        r = [int(v) for v in text.split(",")]
    except ValueError:
        r = []
    if len(r) != 4 or r[2] <= 0 or r[3] <= TITLEBAR:
        raise __import__("argparse").ArgumentTypeError(f"'{text}' is not X,Y,W,H (W > 0, H > {TITLEBAR})")
    return r


def choose_opponents(game, fighter, seed):
    """Three (game, fighter) of other games than `game`, one per group where it can (seeded: the same session seed
    gives the same testbed)."""
    rng = random.Random(seed)
    used, out = {game}, []
    for grp in GROUPS:
        cands = [g for g in grp if g not in used]
        if not cands:
            continue
        g = rng.choice(cands)
        used.add(g)
        out.append((g, rng.choice(WELL_PORTED[g])))
    rest = [g for g in EMU_GAMES if g not in used]
    while len(out) < 3 and rest:   # (the tested game was a group of its own: another game fills its place)
        g = rng.choice(rest)
        rest.remove(g)
        out.append((g, rng.choice(WELL_PORTED[g])))
    return out


def parse_opponents(text):
    out = []
    for item in text.split(","):
        item = item.strip()
        if not item:
            continue
        if ":" not in item:
            L.die(f"--opponents: '{item}' is not GAME:FIGHTER")
        g, f = item.split(":", 1)
        if g not in EMU_GAMES:
            L.die(f"--opponents: no game '{g}' ({', '.join(EMU_GAMES)})")
        out.append((g, f))
    if len(out) > 3:
        L.die("--opponents: three at most (the testbed is four players)")
    return out


def read_markers(session):
    """The session's markers: the router's log (time, live side, who dropped it, a note) joined with our app's ticks
    (the recording's engine.smr.markers, else the app's log: "playtest: marker N at tick T")."""
    marks = {}
    rlog = os.path.join(session, "router.jsonl")
    if os.path.exists(rlog):
        with open(rlog) as f:
            for line in f:
                try:
                    e = json.loads(line)
                except ValueError:
                    continue
                if e.get("ev") == "marker":
                    marks[e["n"]] = {"n": e["n"], "t": e["t"], "mode": e.get("mode", "?"), "by": e.get("by", "?"),
                                     "note": e.get("note", ""), "tick": None}
    ticks = {}
    emk = os.path.join(session, "engine.smr.markers")
    elog = os.path.join(session, "engine.log")
    if os.path.exists(emk):
        with open(emk) as f:
            for line in f:
                p = line.split()
                if len(p) == 2:
                    ticks[int(p[0])] = int(p[1])
    elif os.path.exists(elog):
        with open(elog, errors="replace") as f:
            for line in f:
                m = MARKER_LOG.search(line)
                if m:
                    ticks[int(m.group(1))] = int(m.group(2))
    for n, t in ticks.items():
        marks.setdefault(n, {"n": n, "t": None, "mode": "?", "by": "engine", "note": "", "tick": None})["tick"] = t
    return [marks[k] for k in sorted(marks)]


MARKER_LOG = re.compile(r"playtest: marker (\d+) at tick (\d+)")


def emu_p2_text(info):
    """What the emulator's P2 is in a session (session.json)."""
    if info.get("emu_cpu") is None:   # (sessions before 2026-10-12, and Smash 4's / Ultimate's routes)
        return "the route's CPU" if info["game"] in ("sm4sh", "ultimate") else "a CPU"
    if not info["emu_cpu"]:
        return "a second player: the router's pad 2"
    state = ("idle until toggled (router.jsonl `bot` / `emu_cpus` events)" if info.get("emu_cpu_idle")
             else "fighting from the start")
    return f"a level-{info['emu_cpu']} CPU, {state}"


def read_cpu_changes(session, ev="cpus"):
    """Our app's CPUs as it reported them to the router (router.jsonl "cpus" events: "2:on,3:off,..."), with the time;
    ev="emu_cpus": the emulator's, as its probe reported them."""
    out = []
    rlog = os.path.join(session, "router.jsonl")
    if os.path.exists(rlog):
        with open(rlog) as f:
            for line in f:
                try:
                    e = json.loads(line)
                except ValueError:
                    continue
                if e.get("ev") == ev:
                    out.append((e.get("t", 0.0), e.get("cpus", "?")))
    return out


def read_places(session):
    """The session's place commands (router.jsonl "place" events): [time, who sent it]."""
    out = []
    rlog = os.path.join(session, "router.jsonl")
    if os.path.exists(rlog):
        with open(rlog) as f:
            for line in f:
                try:
                    e = json.loads(line)
                except ValueError:
                    continue
                if e.get("ev") == "place":
                    out.append([e.get("t", 0.0), e.get("by", "?")])
    return out


def read_speeds(session):
    """The session's speed changes (router.jsonl "speed" events): [time, speed, paused, what, who]. what: slower, faster,
    normal, pause, resume, step."""
    out = []
    rlog = os.path.join(session, "router.jsonl")
    if os.path.exists(rlog):
        with open(rlog) as f:
            for line in f:
                try:
                    e = json.loads(line)
                except ValueError:
                    continue
                if e.get("ev") == "speed":
                    out.append([e.get("t", 0.0), e.get("speed", "?"), bool(e.get("paused")), e.get("what", "?"), e.get("by", "?")])
    return out


def session_facts(info):
    """What a report needs that the session only learns as it runs (session.json at its end): the markers, both sides'
    CPU changes, the recording if any."""
    session = info["session"]
    rec = os.path.join(session, "engine.smr")
    return dict(markers=read_markers(session),
                cpus=[[t, c] for t, c in read_cpu_changes(session)],
                emu_cpus=[[t, c] for t, c in read_cpu_changes(session, "emu_cpus")],
                places=read_places(session),
                speeds=read_speeds(session),
                emu_p2=emu_p2_text(info),
                recording=rec if info.get("record") and os.path.exists(rec) else None)


# --- the rotating opponents (docs/PLAYTEST.md "Rotating the opponents") ----------------------------------------------------
#
# P1 is the fighter under test; P2-P4 are the next three of a list (the tested game's roster, or --rotate-list). The router holds
# the batch position (`padrouter rotate`, the C-stick's upper diagonals, Shift/Ctrl+F8 in our app: `status` says rotate=N, next
# commands minus previous ones); our app restarts its match with the batch's fighters itself (engine/frontend/rotation.h has the
# same arithmetic, checked against rotation_batch here by tools/dev/test_smdev.py), and this process restarts the emulator's match.

ROT_OPPONENTS = 3


def rotation_batches(n):
    """The batches of a list of n entries: three each, the last wrapping round (rotation.h rot_batches)."""
    return 0 if n < 1 else (n + ROT_OPPONENTS - 1) // ROT_OPPONENTS


def rotation_batch_of(n, net):
    """The batch a router position (any integer) is on (rotation.h rot_batch_of)."""
    b = rotation_batches(n)
    return 0 if b < 1 else net % b


def rotation_batch(entries, net):
    """The three entries (P2, P3, P4) a router position stands (rotation.h rot_batch_entries)."""
    n = len(entries)
    b = rotation_batch_of(n, net)
    return [entries[(b * ROT_OPPONENTS + i) % n] for i in range(ROT_OPPONENTS)] if n else []


def roster_list(game, exclude=None):
    """The game's fighters in data/fighters.toml's order as [(game, id)]: the manifest's ids for the game, without the broken
    ones, bosses and test fighters (playable = false), the forms of another fighter (Sheik's Zelda, a trainer's Pokemon) and `exclude`."""
    import tomllib
    with open(os.path.join(ROOT, "data/fighters.toml"), "rb") as f:
        m = tomllib.load(f)["fighter"]
    out = []
    for fid, e in m.items():
        g = e.get(game)
        if not isinstance(g, dict) or g.get("status") == "broken" or e.get("playable") is False or "forms_of" in e or fid == exclude:
            continue
        out.append((game, fid))
    return out


def parse_rotate_list(text):
    """--rotate-list G:F,G:F,...: any number of (game, fighter)."""
    out = []
    for item in text.split(","):
        item = item.strip()
        if not item:
            continue
        if ":" not in item:
            L.die(f"--rotate-list: '{item}' is not GAME:FIGHTER")
        g, f = item.split(":", 1)
        if g not in EMU_GAMES:
            L.die(f"--rotate-list: no game '{g}' ({', '.join(EMU_GAMES)})")
        out.append((g, f))
    if not out:
        L.die("--rotate-list: empty")
    return out


def router_rotate_pos(sock, control_port):
    """The router's batch position from its `status` (None when it doesn't answer or is an older one)."""
    try:
        sock.sendto(b"status", ("127.0.0.1", control_port))
        m = re.search(r" rotate=(-?\d+)", sock.recv(2048).decode("ascii", "replace"))
        return int(m.group(1)) if m else None
    except OSError:
        return None


def _router_cmd(router, args, port):
    env = dict(os.environ, PADROUTER_CONTROL_PORT=str(port))
    r = subprocess.run([router] + args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=env, timeout=10)
    return r.returncode, r.stdout.strip()


def _stop_all(procs):
    """Signal each (proc, signal, seconds) at once (its process group: what it started too) and wait for them
    together; one still running past its seconds gets SIGKILL. Returns each one's seconds to exit (None: wasn't
    running)."""
    t0 = time.time()
    took, live = [None] * len(procs), []
    for k, (proc, sig, wait) in enumerate(procs):
        if proc is None or proc.poll() is not None:
            continue
        try:
            os.killpg(proc.pid, sig)
        except OSError:
            proc.send_signal(sig)
        live.append((k, proc, t0 + wait))
    while live:
        for item in list(live):
            k, proc, deadline = item
            if proc.poll() is None and time.time() > deadline:
                try:
                    os.killpg(proc.pid, signal.SIGKILL)
                except OSError:
                    proc.kill()
                proc.wait()
            if proc.poll() is not None:
                took[k] = round(time.time() - t0, 3)
                live.remove(item)
        if live:
            time.sleep(0.02)
    return took


def wait_router(rproc, control_port, timeout):
    """Wait until the router's control port answers `status` (or it exits, or `timeout` s): True when it answered."""
    import socket
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.settimeout(0.02)
    t0 = time.time()
    try:
        while time.time() - t0 < timeout and rproc.poll() is None:
            try:
                sock.sendto(b"status", ("127.0.0.1", control_port))
                if sock.recv(1024).startswith(b"ok"):
                    return True
            except OSError:   # (not bound yet: refused, or no reply in time)
                time.sleep(0.01)
        return False
    finally:
        sock.close()


SIDE_NAMES = {"emu": "the EMULATOR (the original game)", "engine": "OUR APP (smashengine)",
              "mirror": "BOTH (mirror: the emulator and our app)"}


def session_instructions(a, start, bots, ports, emu_cpu=0, emu_cpu_idle=False):
    """What the player needs at the start of a session: what is open, where the pad goes, the combos."""
    open_ = "our app (smashengine)" if a.no_emulator else (
        "the emulator" if a.no_engine else "TWO games: the emulator (the original game) AND our app (smashengine)")
    lines = [f"  open now: {open_}",
             f"  your pad goes to {SIDE_NAMES[start]} first; switch with L + R (clicked) + Z, then D-pad up for 0.5 s",
             "  other combos (L + R + Z, then hold 0.5 s): D-pad down = mirror (both), D-pad left = marker"]
    lines += sound_lines(a)
    if bots:
        state = "fighting" if a.bots_on else "STANDING STILL (idle) until you toggle them"
        lines.append(f"  our app's CPUs (P{bots.replace(',', ', P')}) are {state}: L + R + Z, then B = P2, X = P3, Y = P4, "
                     "A = all (or Shift+F2/F3/F4, F10 in our app)")
    if emu_cpu and not a.no_emulator:
        if getattr(a, "game", None) == "melee":
            lines.append(f"  the emulator's CPU (P2, level {emu_cpu}) is "
                         + ("STANDING STILL (idle) until you toggle it: the same L + R + Z, then B (or A)" if emu_cpu_idle
                            else "fighting; L + R + Z, then B (or A) makes it stand"))
        elif getattr(a, "game", None) in ("ssb64", "brawl"):
            lines.append(f"  the emulator's CPU (P2, level {emu_cpu}) fights from the start ({a.game}: no idle toggle yet)")
    elif 2 in getattr(a, "human_ports", []) and not a.no_emulator:
        lines.append("  P2 is the router's pad 2 on both sides (--human-port 2): a second controller, no CPU")
    if getattr(a, "tick_lock", False):
        lines.append("  tick lock: both games take the same pad on the same match tick; the match starts on both together "
                     "(the first to be ready waits), and the sides keep in step (docs/PLAYTEST.md §10)")
    lines += ["  slow motion, pause and step of BOTH sides (line them up with place first): L + R + Z, then the C-stick: left = slower, "
              "right = faster, down = 1x, up = pause / resume; while paused, C-stick right = one game tick (hold: repeats)",
              f"  `PADROUTER_CONTROL_PORT={ports['control']} padrouter switch engine|emu|mirror` / `... mark NOTE` / "
              "`... bot 3 on|off|toggle` / `... speed 0.25` / `... pause` / `... step 5` / `... sound emu off` work too; "
              "F9 in our app = marker, F12 = pause, Shift+F12 = step, Ctrl+F12 = slower (docs/PLAYTEST.md)",
              "  quit our app (or Ctrl-C here) to end the session"]
    return lines


def sound_lines(a):
    """The session's sound: its start state and the live controls (docs/PLAYTEST.md "Sound")."""
    mute = getattr(a, "mute", None)
    if getattr(a, "headless", False):
        return ["  sound: none (headless: both sides silent)"]
    start = {"emu": "the emulator MUTED, our app heard", "engine": "our app MUTED, the emulator heard",
             "both": "both MUTED"}.get(mute, "both heard (our app quiet while the emulator is live alone, until you change it)")
    lines = [f"  sound: {start}; L + R + Z, then D-pad right (0.5 s) cycles: both -> the emulator alone -> our app alone -> both",
             "  our app: Shift+F9 mutes / unmutes our app, Ctrl+F9 the emulator; the APP / EMU buttons on its F1 settings page"]
    hook = EMU_SOUND.get(getattr(a, "game", None), "none")
    if getattr(a, "game", None) == "sm4sh" and (getattr(a, "warm", False) or getattr(a, "dry_run", False) or cemu_live_mute()):
        hook = "file"   # (the probes build's live mute: the pool's Cemu always, a cold one with that build)
    if not getattr(a, "no_emulator", False) and hook.startswith("none"):
        lines.append(f"  the emulator ({hook[5:]}) has no live mute yet: the router logs the state only; --mute emu starts it muted")
    return lines


def app_env(a, game_env):
    """Our app's environment: the tools' (game_env), but with its sound on in a session you play or watch (its sound
    is judged too; the emulator plays its own). Headless runs keep the dummy driver: nothing audible."""
    env = dict(os.environ, **game_env())
    if not a.headless:
        env.pop("SDL_AUDIO_DRIVER", None)
        if os.environ.get("SDL_AUDIO_DRIVER"):
            env["SDL_AUDIO_DRIVER"] = os.environ["SDL_AUDIO_DRIVER"]
    return env


def rotate_emu_ports(a, batch):
    """A rotation batch as the emulator's ports 2-4: [fighter id or None], only the fighters of the emulator's own game (the
    emulator runs one game) and, where its route takes one opponent (Smash 4, Ultimate), the first of them. With none of the
    batch's fighters in its game it stands the default opponent on P2, so the match doesn't end at once."""
    mine = [f if g == a.game else None for g, f in batch]
    if a.game in ("sm4sh", "ultimate"):
        first = next((f for f in mine if f), None)
        mine = [first, None, None]
    if not any(mine):
        mine[0] = a.opponent or DEFAULT_OPPONENT
    return mine


def emu_command(a, lock, session, batch=None):
    """The emulator side's command (tools/emu_match.py --padrouter) and its P2: (command, emu_cpu, emu_cpu_idle, emu_human2).
    `batch` (a rotation's three (game, fighter)): its fighters on ports 2-4 (rotate_emu_ports)."""
    ports = dict(dsu=getattr(a, "emu_dsu_port", None) or a.dsu_port, client=a.dsu_port + 1)
    emu_opp = a.opponent or DEFAULT_OPPONENT
    rot_ports = rotate_emu_ports(a, batch) if batch else None
    emu = [sys.executable, os.path.join(ROOT, "tools/emu_match.py"), a.game, "--p1", a.fighter]
    for k, f in enumerate(rot_ports if rot_ports else [emu_opp]):
        if f:
            emu += [f"--p{k + 2}", f]
    emu += ["--padrouter", "--dsu-port", str(ports["dsu"]), "--router-port", str(ports["client"])]
    if a.stage:
        emu += ["--stage", a.stage]
    if a.costume is not None:
        emu += ["--costume1", str(a.costume)]
    # a long match so a session isn't cut short (the games' VS defaults: 2-3 minutes, a few stocks); Smash 4's and
    # Ultimate's play routes take a time but no stock count (emu_match.py)
    if a.game in ("ssb64", "melee", "brawl") and a.stocks:
        emu += ["--stock", str(a.stocks)]
    if a.minutes is not None and (a.minutes > 0 or a.game in ("ssb64", "melee", "brawl")):
        emu += ["--time", str(a.minutes)]
    # the emulator's P2: a CPU of level --emu-cpu (Melee's idle until toggled, like our app's: --emu-cpu-idle, the
    # default unless --bots-on), or with --emu-cpu 0 or --human-port 2 the router's pad 2, as our app's P2 is then
    emu_cpu = a.emu_cpu if a.game in ("ssb64", "melee", "brawl") and 2 not in a.human_ports and (not rot_ports or a.rotate_cpus) else 0
    emu_cpu_idle = bool(emu_cpu) and (a.emu_cpu_idle if a.emu_cpu_idle is not None else not a.bots_on)
    # Smash 4's and Ultimate's play routes: player 2 stays human on the emulator's second controller (Cemu's Pro Controller,
    # Eden's player 2), the router's pad 2 (emu_match.py --human 2)
    emu_human2 = a.game in ("sm4sh", "ultimate") and 2 in a.human_ports
    if emu_human2:
        emu += ["--human", "2"]
    if emu_cpu:
        cports = [str(k + 2) for k in range(3) if rot_ports and rot_ports[k]] if rot_ports else ["2"]
        emu += ["--cpu", ",".join(cports), "--cpu-level", str(emu_cpu)]
        if emu_cpu_idle and a.game == "melee":
            emu += ["--cpu-idle"]
    if a.headless:
        emu += ["--headless", "--mute"]
    elif a.mute in ("emu", "both"):   # --mute emu: the emulator's audio at volume 0 (emu_match --mute), our app stays audible
        emu += ["--mute"]
    emu += ["--music", a.music]   # the original game's music is off by default (the emulator's sound is audible here)
    if a.padlog:
        emu += ["--padlog"]
    if not lock:
        emu += ["--no-tick-lock"]
    elif a.lock_logs:
        emu += ["--lock-log", os.path.join(session, "emu.lock.log")]
    if a.console_timing:
        emu += ["--console-timing"]
    if a.emu_window:
        emu += ["--window", ",".join(map(str, a.emu_window))]
    if getattr(a, "warm", False):   # the warm pool (docs/PLAYTEST.md "Warm pool"): held at the match's start until the go
        emu += ["--park"]
    return emu, emu_cpu, emu_cpu_idle, emu_human2


POOL_DIR = "/tmp/smashengine/edenpool"


def _read(path):
    try:
        with open(path, errors="replace") as f:
            return f.read()
    except OSError:
        return ""


def warm_wait(a, emu):
    """--warm (docs/PLAYTEST.md "Warm pool"): start the emulator side alone, parked at the match's start in a pool slot
    (emu_match.py --park), and wait. SIGUSR1 is the go: returns (emulator process, its slot.json, its output file) for the
    session to take over. SIGINT / SIGTERM, or the parent (the launcher) gone, stops it: returns "stopped" ("failed": the
    emulator side ended by itself). Prints `warm: slot N`,
    `warm: ready` and `warm: stopped` lines for the launcher."""
    pool = os.path.join(POOL_DIR, str(os.getpid()))
    shutil.rmtree(pool, ignore_errors=True)
    os.makedirs(pool)
    slot_file, out = os.path.join(pool, "slot.json"), os.path.join(pool, "emu_match.out")
    flags = {"go": False, "stop": False}
    signal.signal(signal.SIGUSR1, lambda *_: flags.__setitem__("go", True))
    signal.signal(signal.SIGINT, lambda *_: flags.__setitem__("stop", True))
    signal.signal(signal.SIGTERM, lambda *_: flags.__setitem__("stop", True))
    with open(out, "w") as f:
        eproc = subprocess.Popen(emu + ["--slot-file", slot_file], stdout=f, stderr=subprocess.STDOUT, start_new_session=True)
    t0, parent = time.time(), os.getppid()
    print(f"warm {a.game} {a.fighter}: booting (emu_match pid {eproc.pid}); SIGUSR1 starts the session", flush=True)
    slot, ready = None, False
    try:
        while True:
            if slot is None and os.path.exists(slot_file):
                try:
                    slot = json.loads(_read(slot_file))
                    print(f"warm: slot {slot['slot']} ({slot.get('emu', 'Eden')} pid {slot.get('emu_pid', slot['eden_pid'])}"
                          f"{', windowed' if slot.get('windowed') else ''})", flush=True)
                except (ValueError, KeyError):
                    slot = None
            if not ready and "park: ready" in _read(out):
                ready = True
                print(f"warm: ready ({time.time() - t0:.1f} s): the match waits at its start", flush=True)
            if eproc.poll() is not None:
                print(f"warm: the emulator side ended before the session (exit {eproc.returncode}): "
                      + " | ".join(_read(out).strip().splitlines()[-3:]), flush=True)
                shutil.rmtree(pool, ignore_errors=True)
                return "failed"
            if flags["stop"] or os.getppid() != parent:
                took = _stop_all([(eproc, signal.SIGINT, 20)])[0]
                print(f"warm: stopped ({'-' if took is None else f'{took:.1f} s'})", flush=True)
                shutil.rmtree(pool, ignore_errors=True)
                return "stopped"
            if flags["go"] and slot is not None:
                break
            time.sleep(0.05)
    finally:
        signal.signal(signal.SIGINT, signal.default_int_handler)
        signal.signal(signal.SIGTERM, signal.SIG_DFL)
        signal.signal(signal.SIGUSR1, signal.SIG_DFL)
    print(f"warm: go ({'ready' if ready else 'still booting'}, {time.time() - t0:.1f} s after the start)", flush=True)
    return eproc, slot, out


def cmd_verify(a, game_env):
    if a.replay:
        return replay(a, game_env)
    if not a.game or not a.fighter:
        L.die("verify GAME FIGHTER (or --replay SESSION)")
    if a.game not in EMU_GAMES:
        L.die(f"verify: {a.game} has no emulator route (one of {', '.join(EMU_GAMES)})")
    if a.game == "ultimate" and not a.stage:
        a.stage = ULT_DEFAULT_STAGE   # Ultimate playtests are on Final Destination (the owner's choice, 2026-11-21; Dream Land before)
    rot_list = None
    if a.rotate or a.rotate_list or a.rotate_cpus:
        a.rotate = True
        if a.warm or a.solo or a.opponents or a.human_ports:
            L.die("--rotate: not with --warm, --solo, --opponents or --human-port (the opponents are the rotation's)")
        rot_list = parse_rotate_list(a.rotate_list) if a.rotate_list else roster_list(a.game, exclude=a.fighter)
        if not rot_list:
            L.die(f"--rotate: no fighters in {a.game}'s roster to rotate through")
        if not a.rotate_cpus:
            a.dummies = True   # (the opponents stand: no bot on our side, no CPU on the emulator's)
    if a.warm and (a.game not in POOL_GAMES or a.no_emulator):
        L.die("--warm: Smash 4's and Ultimate's emulator side only (the warm pool, docs/PLAYTEST.md \"Warm pool\")")
    warm = None
    if a.warm and not a.dry_run:
        # the emulator first, parked; the session (its folder, the router, our app) only from the go (the tools are looked
        # up first, so a missing one fails before an Eden boots)
        L.tool("padrouter")
        if not a.no_engine:
            L.tool("smashengine")
        if a.game == "sm4sh":
            # a DSU port of the warm session's own (this socket holds it until the router takes it at the go): a pooled Cemu
            # asks for its pads from its launch, and on the shared port it would read the playing session's router, the
            # player's pad reaching a game that is still booting (our app and the launcher keep the shared client and
            # control ports)
            import socket
            dsu_hold = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            dsu_hold.bind(("127.0.0.1", 0))
            a.emu_dsu_port, a.dsu_hold = dsu_hold.getsockname()[1], dsu_hold
        emu0 = emu_command(a, False, None)[0]   # (Smash 4 and Ultimate have no tick lock)
        warm = warm_wait(a, emu0)
        if isinstance(warm, str):
            return 0 if warm == "stopped" else 1
        import atexit
        atexit.register(shutil.rmtree, os.path.dirname(warm[2]), True)   # (the pool's folder for this run, however it ends)
    now = datetime.datetime.now()
    stamp = now.strftime("%Y-%m-%d-%H%M%S")
    seed = a.seed if a.seed is not None else int(now.strftime("%Y%m%d%H%M%S"))
    if a.solo:
        opps = parse_opponents(a.opponents)[:1] if a.opponents else [(a.game, a.opponent or DEFAULT_OPPONENT)]
    else:
        opps = parse_opponents(a.opponents) if a.opponents else choose_opponents(a.game, a.fighter, seed)
    if rot_list:
        opps = rotation_batch(rot_list, 0)   # (our app's first batch; it follows the router from there)
    emu_opp = a.opponent or DEFAULT_OPPONENT
    session = os.path.join(PLAYTEST_DIR, a.game, a.fighter, stamp)
    players = [f"{a.game}:{a.fighter}" + (f":{a.costume}" if a.costume is not None else "")] + [f"{g}:{f}" for g, f in opps]
    # our side's other players: the app's bot (CPUs), standing until toggled (--bots-on: fighting from the start), or with
    # --dummies no bot at all; --human-port P is the router's pad P
    bots = ",".join(str(i + 2) for i in range(len(opps)) if (i + 2) not in a.human_ports) if not a.dummies else ""
    # the pads go to the original game first (the emulator), unless there's none
    start = a.start or ("engine" if a.no_emulator else "emu")
    router = "padrouter" if a.dry_run else L.tool("padrouter")   # (a plan needs no build: ctest tools_smdev)
    app = "smashengine" if a.dry_run or a.no_engine else L.tool("smashengine")
    ports = dict(dsu=getattr(a, "emu_dsu_port", None) or a.dsu_port, client=a.dsu_port + 1, control=a.dsu_port + 2)
    rcmd = [router, "--log", os.path.join(session, "router.jsonl"), "--dsu-port", str(ports["dsu"]), "--client-port",
            str(ports["client"]), "--control-port", str(ports["control"]), "--mode", start]
    if a.fake:
        rcmd += ["--fake", a.fake]
    # the sound (docs/PLAYTEST.md "Sound"): the router holds both sides' mutes (--mute: the start state) and tells the emulator
    # through its live hook
    if a.mute:
        rcmd += ["--sound-start", a.mute]
    emu_sound = EMU_SOUND[a.game]
    if a.game == "sm4sh" and not a.headless and (a.dry_run or cemu_live_mute()):
        emu_sound = "file:" + CEMU_MUTE_REQ
    if warm:   # (a pooled emulator's probe folder is its slot's)
        emu_sound = "file:" + os.path.join(warm[1]["probe"], "mute.req")
    elif a.warm:
        emu_sound = "file:<the pool slot's probe folder>/mute.req"
    rcmd += ["--emu-sound", "none:no emulator (--no-emulator)" if a.no_emulator else emu_sound]
    # Smash 4: Cemu reads its pads over DSU by slot; the router says so when a pad pressed for it isn't being read (docs/PLAYTEST.md
    # §15): pad 1, and pad 2 when it is a second human
    if a.game == "sm4sh" and not a.no_emulator:
        rcmd += ["--expect-dsu", "1,2" if 2 in a.human_ports else "1"]
    # The tick lock (docs/PLAYTEST.md §10): with both sides open and an emulator route whose probe has it (SSB64, Melee,
    # Brawl; not Smash 4 / Ultimate: those stay on the live stream), the router fixes each match tick's pads
    # once for both and the sides wait for each other at the match's first tick.
    # (not with a rotation: a restarted emulator counts its matches from 1 again while our app's count goes on, so the lock's rows
    # would not pair up; both sides take the live stream)
    lock = (not a.no_tick_lock and not a.no_emulator and not a.no_engine and a.game in ("ssb64", "melee", "brawl") and not rot_list)
    a.tick_lock = lock
    if lock:
        rcmd += ["--lock-expect", "engine,emu"] + (["--lock-lead", str(a.lock_lead)] if a.lock_lead is not None else [])
    emu, emu_cpu, emu_cpu_idle, emu_human2 = emu_command(a, lock, session, opps if rot_list else None)
    eng = [app, "--players", ",".join(players), "--padrouter", "--padrouter-port", str(ports["client"])]
    if rot_list:
        eng += ["--rotate-list", ",".join(f"{g}:{f}" for g, f in rot_list)]
    if lock:
        eng += ["--tick-lock"] + (["--lock-log", os.path.join(session, "engine.lock.log")] if a.lock_logs else [])
    if a.stocks:   # (the same long match as the emulator's)
        eng += ["--stocks", str(a.stocks)]
    if a.mute in ("engine", "both"):   # (muted until the router is heard; then the router's state, which starts the same)
        eng += ["--muted"]
    if a.record:   # (opt-in: our side's recording, for --replay)
        eng += ["--record", os.path.join(session, "engine.smr")]
    if bots:
        eng += ["--bots", bots] + ([] if a.bots_on else ["--bots-idle"])
    if a.stage:
        eng += ["--stage", a.stage]
    if a.engine_window:   # (a frame; SDL places the content, below the title bar)
        x, y, w, h = a.engine_window
        eng += ["--window-pos", f"{x},{y + TITLEBAR}", "--window", f"{w}x{max(1, h - TITLEBAR)}"]
    if a.headless:   # (nothing audible or focused, no controller taken, the app's log in the session folder)
        eng += ["--headless", "--no-pads", "--log-dir", session]
    if a.library:   # another game library list (tests: an empty file; the games' images by SSB64_ROM / MELEE_ISO / ... instead)
        eng += ["--library", a.library]
    info = dict(game=a.game, fighter=a.fighter, costume=a.costume, opponents=opps, emu_opponent=emu_opp, stage=a.stage,
                rotate=[f"{g}:{f}" for g, f in rot_list] if rot_list else None, rotations=[],
                solo=a.solo, dummies=a.dummies, session=session, seed=seed, date=stamp, started=time.time(),
                emu_log=(f"/tmp/smashengine/emumatch/{a.game}.slot{warm[1]['slot']}.log" if warm
                         else f"/tmp/smashengine/emumatch/{a.game}.log"), router=rcmd, emulator=emu, engine=eng, bots=bots,
                bots_on=bool(bots and a.bots_on), start=start, human_ports=sorted(a.human_ports),
                emu_cpu=emu_cpu if a.game in ("ssb64", "melee", "brawl") or emu_human2 else None,
                emu_cpu_idle=emu_cpu_idle and a.game == "melee", record=bool(a.record), tick_lock=lock,
                warm=dict(slot=warm[1]["slot"], emu=warm[1].get("emu", "Eden"), emu_pid=warm[1].get("emu_pid", warm[1]["eden_pid"]),
                          eden_pid=warm[1]["eden_pid"], windowed=bool(warm[1].get("windowed")))
                if warm else None)
    print(f"verify {a.game} {a.fighter}: session {session}")
    cpus = "none (--dummies: they stand)" if not bots else f"P{bots.replace(',', ', P')}, " + (
        "fighting" if a.bots_on else "standing until you toggle them")
    print(f"  our app (smashengine): {' '.join(players)}  (CPUs: {cpus})")
    if rot_list:
        mine = rotate_emu_ports(a, opps)
        print(f"  emulator: {a.game} {a.fighter} vs " + ", ".join(f"P{k + 2} {f}" for k, f in enumerate(mine) if f)
              + (f" on {a.stage}" if a.stage else "") + (" (not started: --no-emulator)" if a.no_emulator else ""))
        nb = rotation_batches(len(rot_list))
        print(f"  rotation: {len(rot_list)} opponents in {nb} batches of three (batch 1 now); L + R + Z, then the C-stick up-right = "
              "the next three, up-left = the previous three (`padrouter rotate [next|prev]`, Shift+F8 / Ctrl+F8 in our app)")
    else:
        print(f"  emulator: {a.game} {a.fighter} vs {emu_opp} ({emu_p2_text(info)})" + (f" on {a.stage}" if a.stage else "")
              + (" (not started: --no-emulator)" if a.no_emulator else ""))
    if a.dry_run:
        for line in session_instructions(a, start, bots, ports, emu_cpu, info["emu_cpu_idle"]):
            print(line)
        for k in ("router", "emulator", "engine"):
            print(f"  {k}: {' '.join(info[k])}")
        return 0
    os.makedirs(session, exist_ok=True)
    with open(os.path.join(session, "session.json"), "w") as f:
        json.dump(info, f, indent=1)
    rlog = open(os.path.join(session, "router.err"), "w")
    t_router = time.time()
    if getattr(a, "dsu_hold", None):   # (the warm session's own DSU port, held since the boot: the router takes it now)
        a.dsu_hold.close()
    rproc = subprocess.Popen(rcmd, stdout=rlog, stderr=subprocess.STDOUT, start_new_session=True)
    # the router up: its control port answers (a few ms; this was a fixed 0.5 s wait); one that exits at once ends here
    up = wait_router(rproc, ports["control"], 0.5 if a.dry_run else 2.0)
    if rproc.poll() is not None:
        L.die(f"padrouter exited at once: {open(os.path.join(session, 'router.err')).read().strip()}")
    eproc = None
    if warm:   # the pooled emulator: the go (the match runs on, its window comes on screen, the sound and place start)
        eproc = warm[0]
        os.kill(eproc.pid, signal.SIGUSR1)
        print(f"warm: emulator go {time.time() - t_router:.2f} s after the router's start"
              + ("" if up else " (the router had not answered yet)"), flush=True)
    elif not a.no_emulator:
        elog = open(os.path.join(session, "emu_match.out"), "w")
        eproc = subprocess.Popen(emu, stdout=elog, stderr=subprocess.STDOUT, start_new_session=True, env=dict(os.environ))
    aproc = None
    if not a.no_engine:
        alog = open(os.path.join(session, "engine.log"), "w")
        aproc = subprocess.Popen(eng, stdout=alog, stderr=subprocess.STDOUT, start_new_session=True, env=app_env(a, game_env))
    for line in session_instructions(a, start, bots, ports, emu_cpu, info["emu_cpu_idle"]):
        print(line)
    t0 = time.time()
    rot_pos, rot_sock = 0, None
    if rot_list:
        import socket
        rot_sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        rot_sock.settimeout(0.05)
    rot_next = 0.0
    try:
        while True:
            time.sleep(0.1)
            if a.seconds and time.time() - t0 >= a.seconds:
                break
            if rot_sock and time.time() >= rot_next:   # the emulator side follows the router's batch position
                rot_next = time.time() + 0.25
                pos = router_rotate_pos(rot_sock, ports["control"])
                if pos is not None and pos != rot_pos:
                    rot_pos = pos
                    batch = rotation_batch(rot_list, pos)
                    nb = rotation_batches(len(rot_list))
                    info["rotations"].append(dict(t=round(time.time() - t0, 2), pos=pos, batch=rotation_batch_of(len(rot_list), pos) + 1,
                                                  opponents=[f"{g}:{f}" for g, f in batch]))
                    print(f"rotate: position {pos}: batch {rotation_batch_of(len(rot_list), pos) + 1}/{nb}: "
                          + ", ".join(f"P{k + 2} {g}:{f}" for k, (g, f) in enumerate(batch)), flush=True)
                    if eproc is not None and not a.no_emulator:
                        # the emulator's match again with the batch: the old one stopped as a session's end stops it
                        _stop_all([(eproc, signal.SIGINT, 20)])
                        emu, _, _, _ = emu_command(a, lock, session, batch)
                        elog.close()
                        elog = open(os.path.join(session, "emu_match.out"), "a")
                        elog.write(f"\n--- rotation: position {pos}\n")
                        elog.flush()
                        eproc = subprocess.Popen(emu, stdout=elog, stderr=subprocess.STDOUT, start_new_session=True, env=dict(os.environ))
                        info["emulator"] = emu
            if aproc is not None and aproc.poll() is not None:
                break
            if aproc is None and eproc is not None and eproc.poll() is not None:
                break
            if rproc.poll() is not None:
                L.note("padrouter stopped; ending the session")
                break
    except KeyboardInterrupt:
        pass
    # The end: our app and the emulator stopped together (each only what this session started), then the router (it
    # logs to the end); then the session's facts into session.json, each stage's time too.
    t_end = time.time()
    # (the app's grace covers its own quit: the voice notes' queued clips are written and transcribed first, which it caps at
    # 60 s (notes.c notes_shutdown); a SIGKILL before that would lose a clip still waiting for whisper)
    took_app, took_emu = _stop_all([(aproc, signal.SIGTERM, 75), (eproc, signal.SIGINT, 20)])
    t_router = time.time()
    if lock:   # the tick lock's totals (the router's own table is in router.jsonl)
        info["lock_stats"] = _router_cmd(router, ["lock"], ports["control"])[1]
    _router_cmd(router, ["quit"], ports["control"])
    _stop_all([(rproc, signal.SIGTERM, 5)])
    info.update(session_facts(info))
    if warm:   # (the pooled emulator's output was written before the session folder existed)
        shutil.copy(warm[2], os.path.join(session, "emu_match.out"))
        shutil.rmtree(os.path.dirname(warm[2]), ignore_errors=True)
    info["ended"] = time.time()
    info["end_seconds"] = dict(engine=took_app, emulator=took_emu, router=round(info["ended"] - t_router, 3),
                               total=round(info["ended"] - t_end, 3))
    with open(os.path.join(session, "session.json"), "w") as f:
        json.dump(info, f, indent=1)
    sec = lambda t: "-" if t is None else f"{t:.1f} s"
    markers = info["markers"]
    print(f"session over: {len(markers)} markers; session folder {session}")
    print(f"  ended in {info['end_seconds']['total']:.1f} s (our app {sec(took_app)}, the emulator {sec(took_emu)}, "
          f"the router {info['end_seconds']['router']:.1f} s)")
    if info["recording"]:
        print(f"  replay our side: smdev verify --replay {session}" + (" --marker 1" if markers else ""))
    return 0


def replay(a, game_env):
    session = a.replay
    if not os.path.isdir(session):
        cands = sorted(d for d in [os.path.join(PLAYTEST_DIR, session)] if os.path.isdir(d))
        if not cands:
            L.die(f"--replay {session}: no such session folder")
        session = cands[0]
    rec = os.path.join(session, "engine.smr")
    if not os.path.exists(rec):
        L.die(f"{session}: our side wasn't recorded (no engine.smr): recording is opt-in, `smdev verify --record` "
              "(the launcher's \"Record our side\"); the markers and both sides' pads are in router.jsonl")
    cmd = [L.tool("smashengine"), "--replay", rec]
    if a.marker is not None:
        m = [x for x in read_markers(session) if x["n"] == a.marker]
        if not m or m[0]["tick"] is None:
            L.die(f"marker {a.marker} has no engine tick in {session} (markers: "
                  f"{', '.join(str(x['n']) for x in read_markers(session)) or 'none'})")
        cmd += ["--replay-seek", str(max(0, m[0]["tick"] - a.lead))]
    if a.headless:
        cmd += ["--screenshot", os.path.join(session, f"replay_{a.marker or 0}.png"), "--ticks",
                str((m[0]["tick"] if a.marker is not None else 600))]
    print(" ".join(cmd))
    return subprocess.run(cmd, env=app_env(a, game_env)).returncode


def add_parser(sub, fn):
    p = sub.add_parser("verify", help="a playtest: the original game in its emulator and our app side by side through the pad "
                                      "router; the session's facts in its folder (docs/PLAYTEST.md)",
                       description=__doc__, formatter_class=__import__("argparse").RawDescriptionHelpFormatter)
    p.add_argument("game", nargs="?", choices=EMU_GAMES)
    p.add_argument("fighter", nargs="?")
    p.add_argument("--opponent", help="the emulator side's opponent (default fox; a CPU on Smash 4's and Ultimate's route)")
    p.add_argument("--opponents", metavar="G:F,...", help="our side's other fighters (default: three of other games, seeded)")
    p.add_argument("--solo", action="store_true", help="our side 1v1 too (against --opponents' first, else --opponent)")
    p.add_argument("--bots-on", action="store_true", help="our side's CPUs (the app's bot) fight from the start (default: "
                   "they stand until toggled: L + R + Z, then B / X / Y = P2 / P3 / P4, A = all)")
    p.add_argument("--dummies", action="store_true", help="our side's other fighters stand still with no bot at all")
    p.add_argument("--rotate", action="store_true", help="the opponents rotate: P1 the fighter under test, P2-P4 the next three of "
                   "--rotate-list (default: the game's roster without the fighter); L + R + Z, then the C-stick up-right = the next "
                   "three, up-left = the previous three (padrouter rotate [next|prev], Shift+F8 / Ctrl+F8 in our app); both sides "
                   "restart their match with the batch (a Kirby session tries every copy: docs/PLAYTEST.md \"Rotating the "
                   "opponents\"); they stand still (a dummy: no bot, no emulator CPU) unless --rotate-cpus; no tick lock")
    p.add_argument("--rotate-list", metavar="G:F,...", help="--rotate: the list to rotate through (any games; the emulator stands "
                   "only those of its own game; default: the tested game's roster in data/fighters.toml order, without the fighter)")
    p.add_argument("--rotate-cpus", action="store_true", help="--rotate: the opponents are CPUs (our app's bots, standing until "
                   "toggled as in a plain session, --bots-on fighting from the start; the emulator's at --emu-cpu) instead of dummies")
    p.add_argument("--human-port", dest="human_ports", type=int, action="append", default=[], metavar="P",
                   help="our side's player P (2-4) is the router's pad P, not a bot (repeat for more); 2: the emulator's P2 "
                   "too (a second player there, as --emu-cpu 0)")
    p.add_argument("--stage", help="both sides' stage (the probe's name or an alias; our app matches ids and labels; Ultimate defaults to end, Final Destination)")
    p.add_argument("--costume", type=int, help="the fighter's costume")
    p.add_argument("--emu-cpu", type=int, default=3, metavar="LEVEL", help="SSB64/Melee/Brawl: the emulator's opponent "
                   "is a CPU of this level (0: a second player, the router's pad 2; so is --human-port 2)")
    p.add_argument("--emu-cpu-idle", action=__import__("argparse").BooleanOptionalAction, default=None,
                   help="Melee: the emulator's CPU stands still until toggled with our app's P2 combo (L + R + Z, then B; "
                   "A = all); default on, off with --bots-on (--no-emu-cpu-idle: it fights from the start)")
    p.add_argument("--seed", type=int, help="the testbed's draw (default: the session's time)")
    p.add_argument("--start", choices=("engine", "emu", "mirror"), help="the side the pads go to first (default emu, the "
                   "original game; engine with --no-emulator)")
    p.add_argument("--dsu-port", type=int, default=26760, help="the router's ports: DSU, then +1 clients, +2 control")
    p.add_argument("--library", metavar="FILE", help="our app's game library list (--library; tests give an empty file and name "
                   "the images with SSB64_ROM, MELEE_ISO, BRAWL_ISO; $SMASHENGINE_SETTINGS keeps the user's settings.ini untouched)")
    p.add_argument("--no-tick-lock", action="store_true", help="both sides take the live stream (the old behaviour) instead of the "
                   "router's pads per match tick (SSB64, Melee, Brawl with both games open; docs/PLAYTEST.md §10)")
    p.add_argument("--lock-lead", type=int, metavar="TICKS", help="the tick lock lets the earlier side run this many ticks ahead of "
                   "the other (default 0: in step, neither side has added input delay; 1-2 absorb jitter at the cost of that "
                   "many ticks of delay for the later side)")
    p.add_argument("--lock-logs", action="store_true", help="each side writes a line per locked tick into the session folder "
                   "(emu.lock.log, engine.lock.log; tools/ticklock_report.py compares them with router.jsonl's table)")
    p.add_argument("--record", action="store_true", help="record our side (SESSION/engine.smr, for --replay); off by default")
    p.add_argument("--engine-window", type=window_rect, metavar="X,Y,W,H", help="our app's window frame (screen points, the "
                   "main display's top-left 0,0; tools/playtest's layout: top-left)")
    p.add_argument("--emu-window", type=window_rect, metavar="X,Y,W,H", help="the emulator's window frame (emu_match.py "
                   "--window: written into its tool-managed settings; tools/playtest's layout: bottom-left)")
    p.add_argument("--replay", metavar="SESSION", help="replay a session's engine recording (a folder; recorded with --record)")
    p.add_argument("--marker", type=int, help="with --replay: start a little before marker N")
    p.add_argument("--lead", type=int, default=180, help="with --marker: ticks before it (default 180, 3 s)")
    # tests and unattended runs
    p.add_argument("--fake", metavar="SCRIPT", help="padrouter --fake (no adapter): idle, demo or a script")
    p.add_argument("--headless", action="store_true", help="no windows, no sound (tests)")
    p.add_argument("--stocks", type=int, default=10, metavar="N",
                   help="stocks per player, both sides (default 10; the emulator: SSB64/Melee/Brawl; 0 = each side's default)")
    p.add_argument("--minutes", type=int, default=10, metavar="M",
                   help="the emulator's match: time limit in minutes (default 10; 0 = no timer where the game allows it)")
    p.add_argument("--seconds", type=float, help="end the session after this long (tests)")
    p.add_argument("--no-emulator", action="store_true", help="our side only")
    p.add_argument("--no-engine", action="store_true", help="the emulator only")
    p.add_argument("--music", choices=("on", "off"), default="off",
                   help="the original game's music in the emulator (default off: its music volume is set to 0 by the probe, "
                   "sound effects and voices stay; SSB64, Melee, Brawl; emu_match --music; docs/PLAYTEST.md §1)")
    p.add_argument("--mute", choices=("emu", "engine", "both"),
                   help="start muted (one side, to judge the other's sound effect coverage): emu = the emulator, engine = "
                   "our app, both. Only the start state: the chord + D-pad right, Shift+F9 / Ctrl+F9 in our app and "
                   "`padrouter sound` mute and unmute each side live (docs/PLAYTEST.md \"Sound\"; default: both heard, "
                   "headless runs always silent)")
    p.add_argument("--padlog", action="store_true", help="the emulator logs port 1's pad as the game read it (emu_match --padlog)")
    p.add_argument("--console-timing", action="store_true", help="Melee/Brawl: the emulator boots at the console's speed "
                   "instead of the fast boot (emu_match --console-timing; docs/PLAYTEST.md §1)")
    p.add_argument("--warm", action="store_true", help="Smash 4, Ultimate: the warm pool (docs/PLAYTEST.md \"Warm pool\"; tools/playtest): boot "
                   "the emulator alone in a pool slot, parked at the match's start, and wait; SIGUSR1 starts the session "
                   "(the router, our app, the match runs on), SIGINT / SIGTERM or the parent gone stop it")
    p.add_argument("--dry-run", action="store_true", help="print the plan (the testbed, the commands) and stop")
    p.set_defaults(fn=fn)
    return p
