#!/usr/bin/env python3
"""test_app_missing_data.py: game files and cache files going missing (FRONTEND "Game files and cache files going missing").

Runs smashengine headless (nothing audible, no window) with its settings, library and import cache in a fresh folder, the game
variables removed from its environment. Melee is the game used (its disc image is read through a FILE kept open, the case the
other games' layers share); the player's image is only read, never changed: a cut-short copy is made in the temporary folder.

    tools/test_app_missing_data.py CASE SMASHENGINE [IOFAULT_LIB]

CASE:
  startup-missing   the library names Melee's image at a path that is gone: the games page opens, the saved list keeps the
                    source's game (its #game line) and the source is reported missing, no crash
  startup-corrupt   the library names an empty file and a copy of Melee's image cut short: both refused with a reason (the import
                    reports say "cut short" and "empty"), no crash
  midmatch-missing  a room of bots on Melee; at the character select every read of the image starts failing (IOFAULT_LIB, an
                    interposer, tools/dev/iofault.c): the loss is said once, the LOADING that can't build goes back to the
                    character select (never LOADING for ever), and when reads work again the room's next match starts
  cache-damaged     a quick Melee match fills the cache; then every cached file is cut to half its size and some emptied, and the
                    match runs again: it starts (damaged entries rebuilt or refused, never trusted half-written), no crash

Skips (77) without the binary, without $MELEE_ISO, or (midmatch-missing) without the interposer.
"""
import os
import shutil
import subprocess
import sys
import tempfile
import time

UNSET = ("SSB64_ROM", "MELEE_ISO", "BRAWL_ISO", "SM4SH_WUA", "SM4SH_IMG", "ULT_ARC", "SM_GAMEDATA_DIR", "SM_CACHE_DIR", "SMASHDATA",
         "ULT_LABELS_DIR")
CRASH = ("Assertion failed", "AddressSanitizer", "Segmentation fault", "SIGSEGV", "SIGABRT", "crashlog: ")


def env_for(base, extra=None):
    env = {k: v for k, v in os.environ.items() if k not in UNSET and not k.startswith("DYLD_") and k != "LD_PRELOAD"}
    env.update(SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SMASHENGINE_SETTINGS=os.path.join(base, "settings.ini"),
               SM_CACHE_DIR=os.path.join(base, "cache"))
    env.update(extra or {})
    return env


def base_cmd(exe, base, lib):
    return [exe, "--library", lib, "--log-dir", os.path.join(base, "logs"), "--no-pads", "--headless"]


def run(cmd, env, timeout=60):
    p = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace", timeout=timeout)
    return p.returncode, p.stdout


def write_lib(path, sources):
    with open(path, "w") as f:
        for kind, src, game in sources:
            f.write("source\t%s\n" % src)
            if game: f.write("#game\t%s\t%s\n" % (game, src))


def crashed(code, out):
    return code < 0 or any(c in out for c in CRASH)


def reports_text(base):
    d = os.path.join(base, "cache", "import_reports")
    t = ""
    for n in sorted(os.listdir(d)) if os.path.isdir(d) else []:
        with open(os.path.join(d, n), errors="replace") as f: t += f.read()
    return t


def case_startup_missing(exe, iso, base, _lib_so):
    lib = os.path.join(base, "library.txt")
    gone = os.path.join(base, "gone", os.path.basename(iso))
    write_lib(lib, [("source", gone, "melee")])
    code, out = run(base_cmd(exe, base, lib) + ["--shell-screen", "games", "--screenshot", os.path.join(base, "games.png")], env_for(base))
    fails = []
    if crashed(code, out): fails.append("crashed (exit %d)" % code)
    if not os.path.exists(os.path.join(base, "games.png")): fails.append("no games page captured")
    with open(lib) as f: kept = f.read()
    if "#game\tmelee\t" + gone not in kept: fails.append("the list lost the missing source's game:\n" + kept)
    if "gamedata: Melee: not found" not in out: fails.append("Melee not reported not found")
    return fails, out


def case_startup_corrupt(exe, iso, base, _lib_so):
    lib = os.path.join(base, "library.txt")
    cut, empty = os.path.join(base, "melee_cut.iso"), os.path.join(base, "empty.iso")
    with open(iso, "rb") as src, open(cut, "wb") as dst: dst.write(src.read(2 << 20))
    open(empty, "w").close()
    write_lib(lib, [("source", cut, None), ("source", empty, None)])
    code, out = run(base_cmd(exe, base, lib) + ["--shell-screen", "games", "--screenshot", os.path.join(base, "games.png")], env_for(base))
    fails = []
    if crashed(code, out): fails.append("crashed (exit %d)" % code)
    rep = reports_text(base)
    if "cut short" not in rep: fails.append("the cut-short image isn't reported as cut short")
    if "an empty file" not in rep: fails.append("the empty file isn't reported as empty")
    if "gamedata: Melee: opened" in out or "melee: opened" in out.lower(): fails.append("the cut-short copy was opened")
    return fails, out


def case_midmatch_missing(exe, iso, base, lib_so):
    if not lib_so or not os.path.exists(lib_so): return None, "no interposer"
    lib = os.path.join(base, "library.txt")
    write_lib(lib, [("source", iso, "melee")])
    trig = os.path.join(base, "fault.on")
    pre = "DYLD_INSERT_LIBRARIES" if sys.platform == "darwin" else "LD_PRELOAD"
    env = env_for(base, {pre: lib_so, "IOFAULT_MATCH": os.path.basename(iso), "IOFAULT_TRIGGER": trig, "SM_DEMO_RAMP": "150"})
    cmd = base_cmd(exe, base, lib) + ["--games", "melee", "--bot-room", "--stocks", "1", "--window", "640x360", "--quit-at", "1500"]
    p = subprocess.Popen(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
    lines, t0, restored, stopped = [], time.time(), False, False
    try:
        for line in p.stdout:
            lines.append(line)
            if "audio: ui css_hover" in line and not os.path.exists(trig) and not restored:
                open(trig, "w").close()
            if "datamiss: the match can't load" in line and os.path.exists(trig):
                os.remove(trig)   # (the drive is back)
                restored = True
            if restored and "match start:" in line:   # (seen what it needs: the room's next match started)
                stopped = True
                p.terminate()
                break
            if time.time() - t0 > 60:
                p.kill()
                lines.append("(killed after 60 s)\n")
                break
        code = p.wait(timeout=30)
    finally:
        if p.poll() is None: p.kill()
    out = "".join(lines)
    fails = []
    if crashed(0 if stopped else code, out): fails.append("crashed (exit %d)" % code)
    if "iofault: on" not in out:
        if "match start:" in out or "css_hover" in out: return None, "the interposer has no effect here (%s)" % pre
        return ["the app didn't run with the interposer (exit %d)" % code], out
    lost = out.count("gamefile: Melee: its files can't be read")
    if lost != 1: fails.append("the loss said %d times (want once)" % lost)
    if "datamiss: the match can't load" not in out: fails.append("the LOADING that can't build didn't go back to the character select")
    if "STILL WAITING" in out: fails.append("LOADING waited")
    after = out.split("datamiss: the match can't load", 1)[-1]
    if "gamefile: Melee: its files can be read again" not in after: fails.append("the recovery isn't said")
    if "match start:" not in after: fails.append("no match started once the files were back")
    if out.count("NOT FOUND") > 20: fails.append("a missing file retried every frame (%d NOT FOUND lines)" % out.count("NOT FOUND"))
    return fails, out


def case_cache_damaged(exe, iso, base, _lib_so):
    lib = os.path.join(base, "library.txt")
    write_lib(lib, [("source", iso, "melee")])
    cmd = base_cmd(exe, base, lib) + ["--games", "melee", "--quick", "--ticks", "240", "--window", "640x360", "--screenshot",
                                      os.path.join(base, "match.png")]
    code, out = run(cmd, env_for(base))
    if crashed(code, out) or "match start:" not in out:
        return ["the first run (filling the cache) failed (exit %d)" % code], out
    n = 0
    for root, _dirs, files in os.walk(os.path.join(base, "cache")):
        if "import_reports" in root: continue
        for f in files:
            p = os.path.join(root, f)
            sz = os.path.getsize(p)
            with open(p, "r+b") as fh: fh.truncate(0 if n % 5 == 0 else sz // 2)
            n += 1
    code, out2 = run(cmd, env_for(base))
    fails = []
    if n == 0: fails.append("the first run cached nothing")
    if crashed(code, out2): fails.append("crashed on the damaged cache (exit %d)" % code)
    if "match start:" not in out2: fails.append("no match on the damaged cache")
    return fails, "(%d cached files damaged)\n" % n + out2


CASES = {"startup-missing": case_startup_missing, "startup-corrupt": case_startup_corrupt, "midmatch-missing": case_midmatch_missing,
         "cache-damaged": case_cache_damaged}


def main():
    if len(sys.argv) < 3 or sys.argv[1] not in CASES:
        print(__doc__)
        return 2
    case, exe = sys.argv[1], sys.argv[2]
    lib_so = sys.argv[3] if len(sys.argv) > 3 else None
    iso = os.environ.get("MELEE_ISO", "")
    if not os.path.exists(exe): print("SKIP: no %s" % exe); return 77
    if not iso or not os.path.isfile(iso): print("SKIP: no $MELEE_ISO"); return 77
    base = tempfile.mkdtemp(prefix="sm_missing_")
    try:
        fails, out = CASES[case](exe, iso, base, lib_so)
        if fails is None:
            print("SKIP: %s" % out)
            return 77
        for f in fails: print("FAIL %s: %s" % (case, f))
        if fails:
            keys = ("gamefile:", "datamiss:", "iofault:", "match start:", "STILL WAITING", "cache's copy", "exit")
            print("".join(l for l in out.splitlines(True) if any(k in l for k in keys))[-4000:])
            print("--- the output's end:\n" + out[-3000:])
            return 1
        print("test_app_missing_data %s: ok" % case)
        return 0
    finally:
        for root, dirs, files in os.walk(base):   # (a file made unreadable by a test is still removed)
            for d in dirs: os.chmod(os.path.join(root, d), 0o755)
        shutil.rmtree(base, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
