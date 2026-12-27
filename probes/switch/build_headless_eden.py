#!/usr/bin/env python3
"""Build the headless Eden bundle (probes/switch/NOTES.md "Headless") without touching Eden's source tree or build dir.

Eden's source (~/emulator_codebases/eden, branch `probes`) and its ninja build are read-only here. This copies
src/qt_common/qt_common.cpp to a scratch folder, applies eden-offscreen.patch to the copy, compiles that one file with the
compile command ninja recorded for it, replaces its object in a copy of libqt_common.a, relinks the Qt app with the
recorded link command into the scratch folder, and puts the result into a copy of eden.app in the build cache:
    $SM_CACHE_DIR/switch_headless/EdenHL.app
Rerun after Eden is rebuilt or the patch changes. The patch itself belongs on the `probes` branch (`git apply
probes/switch/eden-offscreen.patch` in ~/emulator_codebases/eden, then ninja); this script is then unnecessary and
`run_probe.py --eden-headless` can point at eden.app.
"""
import os
import shlex
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
EDEN = os.path.expanduser("~/emulator_codebases/eden")
BUILD = os.path.join(EDEN, "build")
OUT = os.path.join(os.path.expandvars("$SM_CACHE_DIR"), "switch_headless")
WORK = "/tmp/smashengine/switch_headless/build"
# Homebrew keeps OpenSSL under a versioned Cellar path; the recorded link line may name an older version than is installed
OPENSSL_OLD = "/opt/homebrew/Cellar/openssl@3/"


def ninja_commands(target):
    return subprocess.run(["ninja", "-C", BUILD, "-t", "commands", target], capture_output=True, text=True,
                          check=True).stdout.strip().split("\n")


def fix(args):
    return ["/opt/homebrew/opt/openssl@3/lib/" + os.path.basename(x) if OPENSSL_OLD in x else x for x in args]


def main():
    os.makedirs(WORK, exist_ok=True)
    os.makedirs(OUT, exist_ok=True)
    src = os.path.join(WORK, "qt_common.cpp")
    shutil.copy(os.path.join(EDEN, "src/qt_common/qt_common.cpp"), src)
    subprocess.run(["patch", "-s", src, os.path.join(HERE, "eden-offscreen.patch")], check=True)

    cmds = ninja_commands("bin/eden.app/Contents/MacOS/eden")
    comp = next(c for c in cmds if c.rstrip().endswith("src/qt_common/qt_common.cpp") and " -c " in c)
    a = shlex.split(comp)
    obj = os.path.join(WORK, "qt_common.cpp.o")
    a = a[:a.index("-MD")] + ["-I" + os.path.join(EDEN, "src/qt_common"), "-o", obj, "-c", src]
    subprocess.run(a, cwd=BUILD, check=True)

    lib = os.path.join(WORK, "libqt_common.a")
    shutil.copy(os.path.join(BUILD, "src/qt_common/libqt_common.a"), lib)
    subprocess.run(["ar", "d", lib, "qt_common.cpp.o"], check=True)
    subprocess.run(["ar", "qc", lib, obj], check=True)
    subprocess.run(["ranlib", lib], check=True)

    link = cmds[-1].strip()
    if link.startswith(": && "):
        link = link[5:]
    if link.endswith(" && :"):
        link = link[:-5]
    a = fix(shlex.split(link))
    a = [lib if x == "src/qt_common/libqt_common.a" else x for x in a]
    exe = os.path.join(WORK, "eden-hl")
    a[a.index("-o") + 1] = exe
    subprocess.run(a, cwd=BUILD, check=True, stderr=subprocess.DEVNULL)

    app = os.path.join(OUT, "EdenHL.app")
    shutil.rmtree(app, ignore_errors=True)
    shutil.copytree(os.path.join(BUILD, "bin/eden.app"), app, symlinks=True)
    shutil.copy(exe, os.path.join(app, "Contents/MacOS/eden"))
    print("built", app)


if __name__ == "__main__":
    sys.exit(main())
