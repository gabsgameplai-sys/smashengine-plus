#!/bin/bash
# Self test of tools/ult: runs each tool once on known scenarios and checks the output sections. Needs a built
# ultimatesim (BUILD, default ROOT/build) and the expected traces (SM_TRACES). Usage: tools/ult/selftest.sh [BUILD]
set -u
D=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$D/../.." && pwd)
BUILD=${1:-$ROOT/build}
FAIL=0
check() {   # check NAME PATTERN TEXT
    if grep -Eq -- "$2" <<<"$3"; then echo "ok   $1"; else echo "FAIL $1 (no match for: $2)"; FAIL=1; fi
}
out=$("$D/ultidx"); check "ultidx rows" '^ *[0-9]+-[0-9]+ +43c ' "$out"; check "ultidx summary" '[0-9]+ sections, [0-9]+ lines' "$out"
out=$("$D/ultinfo" sp_luigi_cyclone_mash); check "ultinfo scenario" '== scenario sp_luigi_cyclone_mash' "$out"; check "ultinfo suite lines" 'suite.sh:[0-9]+: ' "$out"; check "ultinfo sections" 'status_interpreter.md sections: [1-9]' "$out"
out=$("$D/ultinfo" donkey); check "ultinfo fighter" '== fighter donkey_kong .*fighters.toml:' "$out"; check "ultinfo claims" '^-- claims: [1-9]' "$out"
out=$("$D/ultinfo" ult.dk.cargo); check "ultinfo claim id" 'ult.dk.cargo \[' "$out"
out=$("$D/ultdiff" sp_luigi_cyclone_mash -b "$BUILD"); check "ultdiff pass" 'ultdiff sp_luigi_cyclone_mash: PASS' "$out"; check "ultdiff windows" 'windows: .*--to-tick 367' "$out"
out=$("$D/ultdiff" sp_luigi_cyclone_mash --open --no-run); check "ultdiff open" 'FAIL \(open' "$out"; check "ultdiff fields" 'p0\.vel\.control +368 ' "$out"; check "ultdiff table" '^p0.vel.control +G ' "$out"
out=$("$D/ultdiff" mv_pivot_fox -b "$BUILD" --around 400 --fields 'vel.*'); check "ultdiff around" 'ticks 397\.\.405' "$out"
out=$("$D/ultfit" sp_luigi_cyclone_mash --build-dir "$BUILD" --also mv_pivot_fox); check "ultfit" 'delta' "$out"; check "ultfit also" 'also: mv_pivot_fox: PASS' "$out"
out=$("$D/edenwait" --lock); check "edenwait lock" '^(free|eden.lock.d held)' "$out"
f=$(mktemp); printf 'a\nb\n' >"$f"; out=$("$D/edenwait" "$f" --timeout 5); check "edenwait file" ' after [0-9]+s' "$out"; rm -f "$f"
"$D/edenwait" /nonexistent/x --timeout 2 >/dev/null; [ $? -eq 2 ] && echo "ok   edenwait timeout exit 2" || { echo "FAIL edenwait timeout"; FAIL=1; }
exit $FAIL
