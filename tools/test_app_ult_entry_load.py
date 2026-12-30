#!/usr/bin/env python3
"""test_app_ult_entry_load.py: on a slow load an Ultimate entrance's props and partner are posed on their first drawn frame (ctest
tools_app_ult_entry_load; claim ult.model.unposed-hidden).

The playtest of 2026-12-28 ran on a sanitized build, whose loads are slow: the Arwing, the Blue Falcon, Dedede's throne, Link's glider and
Rex were drawn at rest at their owner's feet for the first frames of the entrance (their motion files still being fetched), Lucas's table
came a third of a second late and then lay at rest, Nana was not there. $SM_ULT_SLOW_LOAD_MS makes every Ultimate model import and motion
fetch that much slower on any machine, and $SM_ULT_POSELOG logs each model's first drawn frame ("ult pose: NAME first drawn posed",
"... AT REST", "... left out waiting").

Three quick Ultimate matches, headless, loads slowed by 250 ms:
  1. Falco and Lucas: the Arwing and Lucas's table first drawn posed, on their owner's first drawn tick, never at rest.
  2. The Ice Climbers and Link: Nana first drawn on Popo's tick, the condor and Link's glider posed on their owner's.
  3. Falco and Lucas again with the fix off ($SM_ULT_DRAW_UNPOSED=1, $SM_ULT_NOLOADART=1): a prop is drawn at rest, so the slowed load
     still shows what the fix is for (else this test proves nothing).

SKIPs (77) without the binary or without Ultimate's data. SDL's dummy audio driver, --headless, an empty library, a temporary settings file
and log folder: no sound, no window, no user files. About a minute.

    tools/test_app_ult_entry_load.py [SMASHENGINE]   (default: build-fe/smashengine)
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SKIP = 77
POSE = re.compile(r"ult pose: (\S+) (first drawn posed|first drawn AT REST|left out waiting) \(motion -?\d+\) at session tick (\d+)")
fails = []


def check(ok, what):
    print(("ok   " if ok else "FAIL ") + what, flush=True)
    if not ok:
        fails.append(what)


def run(exe, tmp, tag, f1, f2, extra_env=None):
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SMASHENGINE_SETTINGS=os.path.join(tmp, "settings.ini"),
               SM_ULT_SLOW_LOAD_MS="250", SM_ULT_POSELOG="1")
    for k in ("SM_ULT_DRAW_UNPOSED", "SM_ULT_NOLOADART", "SM_ULT_NOAHEAD"):
        env.pop(k, None)
    env.update(extra_env or {})
    cmd = [exe, "--headless", "--library", os.path.join(tmp, "library.txt"), "--log-dir", os.path.join(tmp, "logs_" + tag), "--games", "ultimate",
           "--no-pads", "--quick", "--game", "ultimate", "--fighter", f1, "--fighter2", f2, "--window", "320x180", "--quit-at", "900"]
    r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=600)
    log = r.stdout + r.stderr
    if "match start:" not in log:
        return None
    first = {}   # name -> (state, tick)
    for m in POSE.finditer(log):
        name, state, tick = m.group(1), m.group(2), int(m.group(3))
        if state != "left out waiting":
            first.setdefault(name, (state, tick))
    return first


def posed_with(first, prop, owner):
    p, o = first.get(prop), first.get(owner)
    check(p is not None and p[0] == "first drawn posed", f"{prop} first drawn posed ({p})")
    check(p is not None and o is not None and p[1] == o[1], f"{prop} first drawn on {owner}'s first drawn tick ({p}, {o})")


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build-fe", "smashengine")
    if not os.path.exists(exe):
        print(f"skip: no smashengine ({exe})")
        return SKIP
    tmp = tempfile.mkdtemp(prefix="ultentry_", dir="/tmp/smashengine" if os.path.isdir("/tmp/smashengine") else None)
    open(os.path.join(tmp, "library.txt"), "w").close()
    try:
        a = run(exe, tmp, "a", "falco", "lucas")
        if a is None:
            print("skip: no Ultimate match (needs Ultimate's data)")
            return SKIP
        posed_with(a, "falco/arwing", "falco")
        posed_with(a, "lucas/doseitable", "lucas")
        check(not [n for n, (s, _) in a.items() if s != "first drawn posed" and "/" in n], f"no article first drawn at rest ({a})")

        b = run(exe, tmp, "b", "ice_climbers", "link")
        check(b is not None, "the Ice Climbers' match started")
        b = b or {}
        n, p = b.get("nana"), b.get("popo")
        check(n is not None and p is not None and n[1] == p[1], f"Nana first drawn on Popo's tick ({n}, {p})")
        posed_with(b, "popo/condor", "popo")
        posed_with(b, "link/parasail", "link")

        c = run(exe, tmp, "c", "falco", "lucas", {"SM_ULT_DRAW_UNPOSED": "1", "SM_ULT_NOLOADART": "1"}) or {}
        check(any(s == "first drawn AT REST" for n, (s, _) in c.items() if n in ("falco/arwing", "lucas/doseitable")),
              f"with the fix off the slowed load draws a prop at rest ({c})")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("FAILED: " + "; ".join(fails) if fails else "all passed")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
