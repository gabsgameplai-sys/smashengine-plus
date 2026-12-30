#!/usr/bin/env python3
"""test_app_theme_switch.py: a room that switches its theme shows exactly what a room started on that theme shows (FRONTEND "The theme
switch"; ctest tools_app_theme_switch). Headless, nothing audible (the dummy audio driver), a scratch settings file.

Each case is two live local rooms (--bot-room: P1's bot plays from the character select through the stage select, the match and its
victory screen, against a CPU), the same but for the theme:
  - switched: started on one theme, $SM_THEME_AT switches the room's theme to another at a set point (the character select, the stage
    select, the victory screen: the switch a player's theme popup or the rotation makes);
  - fresh: started on that other theme.
At points after the switch ($SM_THEME_STATE) each logs the theme state it draws that frame: the room's theme, the theme player's, its
background request, the select screen's background (preset, palette, image, video, game backdrop, flag, cell window, disco, the per-theme
look and style, the resolved look), the Random button's art, the costume rules and props, the credits' theme. Every value must be the same
in both rooms (a value the switched room kept from its first theme is a bleed). The points sit a few frames after the switch, never on it:
a switch shows from the frame it lands on (themeplay_apply before the draw).

The cases cover a picture background after a game backdrop (the preset under the picture was the last theme's), backdrop to backdrop at
the stage select, and switches on the victory screen (the next character select and victory screen). Then the held ones (FRONTEND "The
theme switch": a pick or a day / night from LOADING to the match's end waits for the results): a pick during LOADING and one during the
match (the match keeps the theme it was set up on; the results are the new one's), and day asked for during an MLG match's LOADING (the match
stays on MLG at night; the results are a day room's on the Default theme). And DAY on a night-only theme: the room goes to the Default
theme and draws what a day room started on it draws (no night-only theme's props left on the fighters). WEEB TRASH's picture is git-ignored:
without it the theme shows the default background, and the case still checks that nothing of the last theme stays.

Skips (77) without the binary or when the room offers neither theme of every case. About a minute.

    tools/test_app_theme_switch.py [SMASHENGINE]     ($SM_TEST_KEEP=1 keeps the runs' folders and logs)
"""
import os, re, shutil, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SKIP = 77
GAMES = "ssb64,melee,brawl,sm4sh,ultimate"
# (name, start theme, switch "PHASE:VISIT:TICKS:THEME" (THEME @day / @night: the shell's DAY / NIGHT), target theme, night, the points
# compared, --quit-at: a cap; the run ends at its last point[, the fresh room's night when it differs, {point: the switched room's theme
# there, when it isn't the target}])
CASES = [
    ("picture after a backdrop", "Ultimate", "css:0:30:WEEB TRASH", "WEEB TRASH", True, "css:0:60,css:0:90", 3000),
    ("backdrop to backdrop at the stage select", "Default", "stage:0:3:Ultimate", "Ultimate", False, "stage:0:12,loading:0:5", 3000),
    ("on the victory screen", "Melee", "results:1:30:WEEB TRASH", "WEEB TRASH", True, "results:1:60,css:1:5", 3000),
    ("from a picture on the victory screen", "WEEB TRASH", "results:1:30:Ultimate", "Ultimate", True, "results:1:60,css:1:5", 3000),
    ("day on a night-only theme", "WEEB TRASH", "css:0:30:@day", "Default", True, "css:0:60,stage:0:5,results:1:30", 3000, False),
    ("a pick during LOADING waits for the results", "Default", "loading:0:3:Smash 4", "Smash 4", False, "results:1:5,css:1:5", 3000, None,
     {"loading:0:25": "Default", "match:1:60": "Default"}),
    ("a pick during the match waits for the results", "Melee", "match:1:100:Ultimate", "Ultimate", False, "results:1:5,css:1:5", 3000, None,
     {"match:1:110": "Melee"}),
    ("day asked during LOADING waits for the results", "MLG 420 BLAZE IT", "loading:0:3:@day", "Default", True, "results:1:5,css:1:5", 5000, False,
     {"match:1:60": "MLG 420 BLAZE IT"}),
]
STATE = re.compile(r"themestate (\S+): (.*)")
ROOM_LIST = re.compile(r"themes: SM_THEME_AT: the room's themes: (.*)")
FAILS = []


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what, flush=True)
    if not cond:
        FAILS.append(what)


def fields(text):
    """'k=v k=v ...' (values without spaces, except the last image path is a single token too) -> dict."""
    out = {}
    for tok in text.split(" "):
        k, sep, v = tok.partition("=")
        if sep:
            out[k] = v
        elif out:   # (a label with a space: "room=WEEB TRASH")
            last = list(out)[-1]
            out[last] += " " + tok
    return out


def run(exe, work, tag, start, switch, night, points, quit_at):
    out = os.path.join(work, tag)
    os.makedirs(out, exist_ok=True)
    lib = os.path.join(out, "lib.txt")
    open(lib, "w").close()
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SMASHENGINE_SETTINGS=os.path.join(out, "settings.ini"),
               SM_DEMO_RAMP="150", SM_THEME_STATE=points, SM_THEME_STATE_QUIT="1", SM_THEME_AT=switch or "")
    env.pop("SM_THEME_STATE_SHOT", None)
    if night:
        env["SM_NIGHT"] = "1"
    else:
        env.pop("SM_NIGHT", None)
    cmd = [exe, "--headless", "--library", lib, "--no-pads", "--games", GAMES, "--game", "ssb64", "--fighter", "mario", "--bot-room",
           "--stocks", "1", "--theme", start, "--window", "640x360", "--quit-at", str(quit_at), "--log-dir", os.path.join(out, "logs")]
    try:
        r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=600)
        log = r.stdout + r.stderr
    except subprocess.TimeoutExpired as e:
        log = (e.stdout or b"").decode(errors="replace") if isinstance(e.stdout, bytes) else (e.stdout or "")
    with open(os.path.join(out, "out.txt"), "w") as f:
        f.write(log)
    states = {}
    for line in log.splitlines():
        m = STATE.search(line)
        if m and not m.group(1) == "phase":
            states[m.group(1)] = fields(m.group(2))
    rooms = ROOM_LIST.search(log)
    return states, rooms.group(1).split(", ") if rooms else None, log


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "smashengine")
    if not os.path.exists(exe):
        print("SKIP: no binary at " + exe)
        return SKIP
    work = tempfile.mkdtemp(prefix="sm_theme_switch_")
    jobs = []
    cases = [c + (None, {})[len(c) - 7:] for c in CASES]   # (the optional fields' defaults)
    for i, (name, start, switch, target, night, points, quit_at, fresh_night, held) in enumerate(cases):
        jobs.append((i, "switched", start, switch, night, ",".join(list(held) + points.split(",")), quit_at))
        jobs.append((i, "fresh", target, "", night if fresh_night is None else fresh_night, points, quit_at))
    with ThreadPoolExecutor(max_workers=4) as ex:
        res = list(ex.map(lambda j: run(exe, work, "%d_%s" % (j[0], j[1]), *j[2:]), jobs))
    ran = 0
    for i, (name, start, switch, target, night, points, quit_at, fresh_night, held) in enumerate(cases):
        (sw, rooms, swlog), (fr, _, frlog) = res[2 * i], res[2 * i + 1]
        if rooms is None or not any(target.upper() == r.upper() for r in rooms) or not any(start.upper() == r.upper() for r in rooms):
            print("skip %s: %s -> %s isn't in this room's themes (%s)" % (name, start, target, ", ".join(rooms or ["none: no room"])))
            continue
        ran += 1
        sw_name = switch.split(":", 3)[3]
        said = ("asks for " + sw_name[1:]) if sw_name.startswith("@") else ("picks %s (in the room's list)" % target)
        check(said.upper() in swlog.upper(), "%s: %s -> %s: the switch happened" % (name, start, target))
        for p, room in held.items():   # (held: the match keeps the theme it was set up on)
            a = sw.get(p)
            check(a is not None and a.get("room", "").upper() == room.upper(), "%s: %s: still on %s (%s)" % (name, p, room, a and a.get("room")))
        for p in points.split(","):
            a, b = sw.get(p), fr.get(p)
            check(a is not None and b is not None, "%s: point %s reached in both rooms" % (name, p))
            if a is None or b is None:
                continue
            check(a.get("room", "").upper() == target.upper(), "%s: %s: the switched room is on %s (%s)" % (name, p, target, a.get("room")))
            diff = ["%s: %s (switched) vs %s (fresh)" % (k, a.get(k), b.get(k)) for k in sorted(set(a) | set(b)) if a.get(k) != b.get(k)]
            check(not diff, "%s: %s: %s -> %s draws what a fresh %s room draws%s" % (name, p, start, target, target, "" if not diff else "; " + "; ".join(diff)))
    if os.environ.get("SM_TEST_KEEP"):
        print("kept: " + work)
    else:
        shutil.rmtree(work, ignore_errors=True)
    if not ran:
        print("SKIP: no case's themes in the room")
        return SKIP
    print("%d failure(s)" % len(FAILS) if FAILS else "all passed")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
