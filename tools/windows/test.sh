#!/usr/bin/env bash
# test.sh — run the Windows cross build's ctest suite on a Windows machine over ssh.
#
#   tools/windows/test.sh [HOST] [ctest name regex]      (default host: $SM_WIN_HOST, every test)
#
# Copies the build tree's programs (tools/windows/build.sh engine), SDL3.dll and the source tree's
# fixtures (data/, data_night/, tests/, research/, engine/render/tests/data/) to $SM_WIN_DIR on HOST (default below,
# the path the build baked in as SM_RUNTIME_SOURCE_DIR's parent), then runs each ctest there, in the
# build tree's order, with the same arguments. Game data is whatever HOST has at the default paths
# or in its environment: tests that need a missing game SKIP (and pass), as on macOS.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
W="${SM_WIN_WORK:-${SM_CACHE_DIR:-/tmp/smashengine}/build/windows}"
HOST="${1:-${SM_WIN_HOST:?name the Windows machine: tools/windows/test.sh HOST, or set SM_WIN_HOST}}"
FILTER="${2:-}"
WIN_DIR="${SM_WIN_DIR:-C:/smashengine-build}"   # (no user name: the build bakes it in as SM_RUNTIME_SOURCE_DIR's parent)
B="${SM_WIN_BUILD_DIR:-$W/build}"   # (the build tree build.sh wrote: another checkout's has its own, as there)
STAGE="$B-test-stage"

rm -rf "$STAGE"
mkdir -p "$STAGE/bin" "$STAGE/src"
cp "$B"/*.exe "$W/deps/bin/SDL3.dll" "$STAGE/bin/"
# FFmpeg's DLLs: the app and app_video.exe link them unless the build was SM_VIDEO=OFF
if grep -q '^SM_VIDEO:BOOL=ON' "$B/CMakeCache.txt"; then cp "$W"/deps/bin/av*-[0-9]*.dll "$W"/deps/bin/sw*-[0-9]*.dll "$STAGE/bin/"; fi
cp -R "$ROOT/data" "$ROOT/data_night" "$ROOT/tests" "$ROOT/research" "$STAGE/src/"   # (data_night: the night themes the party tests read)
mkdir -p "$STAGE/src/engine/render/tests" && cp -R "$ROOT/engine/render/tests/data" "$STAGE/src/engine/render/tests/"   # (the camera tests' captures)

# One block per test: its program and arguments, from ctest's own list, with what ctest applies around them: ENVIRONMENT,
# SKIP_RETURN_CODE (a test without its game data exits 77: SKIP, not FAIL) and PASS/FAIL_REGULAR_EXPRESSION (plain strings
# here, found with findstr). Paths into the Mac's source and build trees become the Windows machine's src/ and bin/.
ctest --test-dir "$B" --show-only=json-v1 | python3 -c '
import json, re, sys, os
flt = re.compile(sys.argv[1]) if sys.argv[1] else None
root, build, stage = sys.argv[3], sys.argv[4], sys.argv[5]
def winpath(a):
    for frm, to in ((build, "%~dp0bin"), (root, "%~dp0src")):
        if frm in a: a = a.replace(frm, to).replace("/", "\\")
    return a
def bat(a): return a.replace("%", "%%").replace("%%~dp0", "%~dp0")
out = ["@echo off", "setlocal", "cd /d %~dp0bin", "set /a pass=0", "set /a fail=0", "set /a skip=0"]
for t in json.load(sys.stdin)["tests"]:
    if flt and not flt.search(t["name"]): continue
    n = t["name"]
    exe = os.path.basename(t["command"][0])
    if not exe.lower().endswith(".exe") and exe not in ("cmake",) or exe in ("bash", "python3", "sh"):
        # a host-side harness (the Mac Python or bash on the Mac tools/): not a Windows program
        out += ["echo ==== %s" % n, "echo SKIP %s (a host-side harness: %s)" % (n, exe), "set /a skip+=1"]
        continue
    if exe == "cmake":   # (cmake -E env ... python3 script: host-side too)
        out += ["echo ==== %s" % n, "echo SKIP %s (a host-side harness: cmake -E env)" % n, "set /a skip+=1"]
        continue
    props = {p["name"]: p["value"] for p in t.get("properties", [])}
    args = " ".join("\"%s\"" % bat(winpath(a)) for a in t["command"][1:])
    log = "..\\log_%s.txt" % n
    out += ["echo ==== %s" % n, "setlocal"]
    out += ["set \"%s\"" % bat(e) for e in props.get("ENVIRONMENT", [])]
    out += ["%s %s > %s 2>&1" % (exe, args, log), "endlocal & set rc=%errorlevel%"]
    skip = str(props.get("SKIP_RETURN_CODE", ""))
    if skip: out += ["if \"%%rc%%\"==\"%s\" (echo SKIP %s & set /a skip+=1 & goto :next_%s)" % (skip, n, n)]
    # (ctest: a PASS expression decides alone; a FAIL expression found fails whatever the exit code. The strings sit in a
    # file: findstr /g reads them without cmd quoting.)
    for key, then in (("PASS_REGULAR_EXPRESSION", "if errorlevel 1 (set rc=1) else (set rc=0)"), ("FAIL_REGULAR_EXPRESSION", "if not errorlevel 1 set rc=1")):
        if key in props:
            pat = "pat_%s_%s.txt" % (n, key[0])
            open(os.path.join(stage, pat), "w").write("\n".join(props[key]) + "\n")
            out += ["findstr /l /g:..\\%s %s >nul" % (pat, log), then]
    out += ["if \"%%rc%%\"==\"0\" (echo PASS %s & set /a pass+=1) else (echo FAIL %s & type %s & set /a fail+=1)" % (n, n, log),
            ":next_%s" % n]
out += ["echo passed %pass% failed %fail% skipped %skip%", "exit /b %fail%"]
open(sys.argv[2], "w", newline="\r\n").write("\n".join(out) + "\n")
' "$FILTER" "$STAGE/run_tests.bat" "$ROOT" "$B" "$STAGE"

tar -C "$STAGE" -czf "$STAGE.tgz" .
# Replace only what this script puts there (the unpacked package and other runs' files stay).
ssh "$HOST" "if not exist \"$WIN_DIR\" mkdir \"$WIN_DIR\""
ssh "$HOST" "cd /d \"$WIN_DIR\" && (if exist bin rmdir /s /q bin) & (if exist src rmdir /s /q src) & del /q log_*.txt run_tests.bat 2>nul" || true
scp -q "$STAGE.tgz" "$HOST:$WIN_DIR/test-stage.tgz"
ssh "$HOST" "cd /d \"$WIN_DIR\" && tar -xzf test-stage.tgz && del test-stage.tgz"
rm -f "$STAGE.tgz"
ssh "$HOST" "cd /d \"$WIN_DIR\" && run_tests.bat"
