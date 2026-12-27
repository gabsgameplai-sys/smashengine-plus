#!/usr/bin/env python3
"""test_app_storage.py: SETTINGS > FOLDERS > STORAGE (app/storage.h, FRONTEND "Storage") in the real app, headless.

Runs smashengine headless (nothing audible, no window) with its settings, library and import cache in a fresh folder, the game
variables removed from its environment, Melee the only game. First portraitbake bakes a few of Melee's grid cells at LARGE (1152).
Then the app opens the STORAGE page, measures, switches PORTRAIT SIZE to MEDIUM and lets the background bake run ($SM_GAMEPREP=1):

  - the setting is saved (css.portrait_size = 768) and gameprep starts portraitbake with --res 768;
  - each baked item ends with one copy (the 1152 copy removed as its 768 one lands: sm_cache_put_sole), the old copies' files gone;
  - the size settles once every bake is made (css.portrait_size_from back to 0);
  - then RE-RENDER MELEE, confirmed in the page's own box, deletes Melee's portraits, says what it freed, and gameprep bakes them again.

    tools/test_app_storage.py SMASHENGINE PORTRAITBAKE [--keep DIR]

--keep DIR: work in DIR (kept, with the page's captures) instead of a temporary folder. Skips (77) without the binaries or $MELEE_ISO.
"""
import os
import shutil
import subprocess
import sys
import tempfile

UNSET = ("SSB64_ROM", "MELEE_ISO", "BRAWL_ISO", "SM4SH_WUA", "SM4SH_IMG", "ULT_ARC", "SM_GAMEDATA_DIR", "SM_CACHE_DIR", "SMASHDATA",
         "ULT_LABELS_DIR")
CRASH = ("Assertion failed", "AddressSanitizer", "Segmentation fault", "SIGSEGV", "SIGABRT", "crashlog: ")
FIGHTERS = "mario,kirby,peach,ganondorf,fox,samus"


def env_for(base, extra=None):
    env = {k: v for k, v in os.environ.items() if k not in UNSET and not k.startswith("DYLD_")}
    env.update(SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SMASHENGINE_SETTINGS=os.path.join(base, "settings.ini"),
               SM_CACHE_DIR=os.path.join(base, "cache"), SM_GAMEPREP_GAMES="melee")
    env.update(extra or {})
    return env


def bakes(base):
    """{item: [file names]} of Melee's bakes."""
    d = os.path.join(base, "cache", "melee", "bakeport")
    out = {}
    for n in sorted(os.listdir(d)) if os.path.isdir(d) else []:
        if n.endswith(".smc"):
            out.setdefault(n.rsplit(".", 2)[0], []).append(n)
    return out


def setting(base, key):
    try:
        with open(os.path.join(base, "settings.ini")) as f:
            for line in f:
                if line.startswith(key + "="): return line.split("=", 1)[1].strip()
    except OSError:
        pass
    return None


def app(exe, base, lib, nav, tag, timeout=240):
    cmd = [exe, "--library", lib, "--log-dir", os.path.join(base, "logs"), "--no-pads", "--headless", "--games", "melee",
           "--window", "960x540", "--shell-screen", "storage", "--shell-nav", nav, "--screenshot", os.path.join(base, tag + "_end.png")]
    p = subprocess.run(cmd, env=env_for(base, {"SM_GAMEPREP": "1"}), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                       errors="replace", timeout=timeout)
    with open(os.path.join(base, tag + ".log"), "w") as f: f.write(p.stdout)
    return p.returncode, p.stdout


def main():
    args = sys.argv[1:]
    keep = None
    if "--keep" in args:
        i = args.index("--keep")
        keep = args[i + 1]
        del args[i:i + 2]
    if len(args) < 2:
        print(__doc__)
        return 2
    exe, pb = args[0], args[1]
    iso = os.environ.get("MELEE_ISO", "")
    if not os.path.exists(exe) or not os.path.exists(pb): print("SKIP: no binaries"); return 77
    if not iso or not os.path.isfile(iso): print("SKIP: no $MELEE_ISO"); return 77
    base = keep or tempfile.mkdtemp(prefix="sm_storage_")
    if keep:
        shutil.rmtree(base, ignore_errors=True)
        os.makedirs(base)
    fails = []
    try:
        lib = os.path.join(base, "library.txt")
        with open(lib, "w") as f: f.write("source\t%s\n#game\tmelee\t%s\n" % (iso, iso))
        p = subprocess.run([pb, "--out", os.path.join(base, "out"), "--cache-dir", os.path.join(base, "cache"), "--library", lib,
                            "--games", "melee", "--fighters", FIGHTERS, "--costumes", "0", "--res", "1152"],
                           env=env_for(base, {"MELEE_ISO": iso}), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                           errors="replace", timeout=300)
        before = bakes(base)
        if p.returncode != 0 or len(before) < 6:
            print("FAIL: portraitbake at 1152 (exit %d, %d bakes)\n%s" % (p.returncode, len(before), p.stdout[-2000:]))
            return 1
        old_files = {n for v in before.values() for n in v}
        shot = lambda n: "shot:" + os.path.join(base, n + ".png")
        # 1) the page, the size to MEDIUM, the re-bake in the background (the grid: every Melee fighter's cell at 768)
        code, out = app(exe, base, lib, ";".join(["wait:1500", shot("storage_large"), "step:PORTRAIT SIZE:1", "wait:500",
                                                  shot("storage_moving"), "wait:40000", shot("storage_medium")]), "size")
        if code < 0 or any(c in out for c in CRASH): fails.append("crashed changing the size (exit %d)" % code)
        if "storage: the portrait size is 768 (from 1152)" not in out: fails.append("the size change isn't logged")
        if "gameprep: melee: the select screen's grid bakes" not in out: fails.append("no re-bake started")
        if setting(base, "css.portrait_size") != "768": fails.append("css.portrait_size is %s, not 768" % setting(base, "css.portrait_size"))
        with open(os.path.join(base, "cache", "prep", "portraitbake_melee.log"), errors="replace") as f: plog = f.read()
        after = bakes(base)
        dup = {k: v for k, v in after.items() if len(v) > 1}
        if dup: fails.append("items with more than one copy: %s" % dup)
        if old_files & {n for v in after.values() for n in v}: fails.append("1152 copies left: %s" % (old_files & {n for v in after.values() for n in v}))
        if len(after) < 20: fails.append("only %d of Melee's grid baked at 768 (%s)" % (len(after), plog[-600:]))
        settled = "the portraits at 768 are" in out
        if settled and setting(base, "css.portrait_size_from") != "0": fails.append("settled but css.portrait_size_from is %s" % setting(base, "css.portrait_size_from"))
        # 2) RE-RENDER MELEE, confirmed in the page's box: Melee's portraits deleted and baked again
        n0 = len(after)
        code, out2 = app(exe, base, lib, ";".join(["wait:1500", "press:RE-RENDER MELEE", shot("storage_confirm"), "press:DELETE", "wait:1500",
                                                   shot("storage_freed"), "wait:30000"]), "rerender")
        if code < 0 or any(c in out2 for c in CRASH): fails.append("crashed re-rendering (exit %d)" % code)
        if "storage: MELEE: " not in out2 or "OF PORTRAITS DELETED" not in out2: fails.append("the re-render didn't say what it freed")
        if "gameprep: melee: the select screen's grid bakes" not in out2: fails.append("the re-render's bakes didn't start")
        again = bakes(base)
        if len(again) < n0: fails.append("after the re-render %d bakes, before %d" % (len(again), n0))
        if not os.path.exists(os.path.join(base, "settings.ini")): fails.append("no settings file")
        for f in fails: print("FAIL: " + f)
        if fails:
            keys = ("storage:", "gameprep:", "shell-nav:")
            print("".join(l for l in (out + out2).splitlines(True) if any(k in l for k in keys))[-4000:])
            return 1
        print("test_app_storage: ok (%d bakes moved to 768%s, re-rendered)" % (len(after), ", settled" if settled else ""))
        return 0
    finally:
        if not keep: shutil.rmtree(base, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
