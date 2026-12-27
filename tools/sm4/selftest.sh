#!/bin/bash
# Self test of tools/sm4: runs each tool once on known scenarios and checks the output sections. Needs a built sm4shsim (BUILD,
# default $SM4_BUILD or ROOT/build) and the expected traces (SM_TRACES). Usage: tools/sm4/selftest.sh [BUILD]
set -u
D=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$D/../.." && pwd)
BUILD=${1:-${SM4_BUILD:-$ROOT/build}}
FAIL=0
check() {   # check NAME PATTERN TEXT
    if grep -Eq -- "$2" <<<"$3"; then echo "ok   $1"; else echo "FAIL $1 (no match for: $2)"; FAIL=1; fi
}
out=$("$D/sminfo" proj_laser_hit); check "sminfo scenario" '== scenario proj_laser_hit .*trace present' "$out"; check "sminfo suite lines" '-- tools/suite.sh' "$out"; check "sminfo claims" '^-- claims: [1-9]' "$out"; check "sminfo docs" 'docs/porting/sm4sh.md: [1-9]' "$out"
out=$("$D/sminfo" fox); check "sminfo fighter" '== fighter fox .*fighters.toml:' "$out"; check "sminfo fighter scenarios" 'scenarios running the fighter: [1-9]' "$out"
out=$("$D/sminfo" sm4sh.msc.approx-natives); check "sminfo claim id" 'sm4sh.msc.approx-natives \[' "$out"
out=$("$D/sminfo" --toc); check "sminfo toc" 'docs/porting/sm4sh.md \([0-9]+ lines\)' "$out"
out=$("$D/smdiff" proj_laser_hit -b "$BUILD"); check "smdiff pass" 'smdiff proj_laser_hit: PASS' "$out"
out=$("$D/smdiff" movement_mario -b "$BUILD"); check "smdiff pass 2" 'smdiff movement_mario: PASS' "$out"
out=$("$D/smdiff" hits_shield -b "$BUILD" --open); check "smdiff fail" 'smdiff hits_shield: FAIL' "$out"; check "smdiff fields" 'p1\.hurtboxes\.\*\.a +371 ' "$out"; check "smdiff table" '^p1.hurtboxes.6.a +G ' "$out"
out=$("$D/smdiff" hits_shield --no-run --open); check "smdiff open" 'FAIL \(open' "$out"
out=$("$D/smdiff" movement_mario -b "$BUILD" --around 400 --fields 'vel.*'); check "smdiff around" 'ticks 397\.\.405' "$out"
out=$("$D/smfit" movement_mario --build-dir "$BUILD" --also proj_laser_hit); check "smfit" 'delta' "$out"; check "smfit also" 'also: proj_laser_hit: PASS' "$out"
# smsysdiff: synthetic call logs, one flag at a time (no build needed)
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
SD="$D/smsysdiff"
printf '%s\n' '5 c1 f1 10 5: 1 2 -> 3' '5 c1 f1 14 e: a 0 -> 1' '5 c1 f1 18 7: 4 -> 5' '6 c1 f1 10 5: 1 2 -> 3' '6 c1 f1 14 18: 3 7 -> 0' '6 c1 f1 18 9: 1 -> 1' >"$T/g.sys"
printf '%s\n' '5 0 f1 10 5: 1 2 -> 3' '5 0 f1 18 7: 4 -> 5' '6 0 f1 10 5: 1 2 -> 3' '6 0 f1 14 18: 3 7 -> 0' >"$T/s.sys"
"$SD" "$T/g.sys" "$T/s.sys" >/dev/null; r=$?; [ $r = 1 ] && echo "ok   smsysdiff plain finds the extra calls" || { echo "FAIL smsysdiff plain (exit $r)"; FAIL=1; }
out=$("$SD" "$T/g.sys" "$T/s.sys" --align); check "smsysdiff --align" 'calls only the game makes.*sys9 sel 1 x1' "$out"; check "smsysdiff --align counts e" 'sys[e] sel a x1' "$out"
out=$("$SD" "$T/g.sys" "$T/s.sys" --align --ignore e:a,9:1); check "smsysdiff --ignore" 'none' "$out"
out=$("$SD" "$T/g.sys" "$T/s.sys" --drop e:a,9:1); check "smsysdiff --drop" 'none' "$out"
out=$("$SD" "$T/g.sys" "$T/s.sys" --upto-change --ignore e:a); check "smsysdiff --upto-change" 'none' "$out"
printf '%s\n' '5 c1 f1 10 5: 1 2 -> 3f800000' >"$T/g2.sys"; printf '%s\n' '5 0 f1 10 5: 1 2 -> 3f800123' >"$T/s2.sys"
"$SD" "$T/g2.sys" "$T/s2.sys" >/dev/null; r=$?; [ $r = 1 ] && echo "ok   smsysdiff float words differ" || { echo "FAIL smsysdiff float words (exit $r)"; FAIL=1; }
out=$("$SD" "$T/g2.sys" "$T/s2.sys" --ftol 1); check "smsysdiff --ftol" 'none' "$out"
out=$("$SD" "$T/g2.sys" "$T/s2.sys" --ulp 1000); check "smsysdiff --ulp" 'none' "$out"
printf '%s\n' '5 c1 f1 10 5: 1 -> 1' '5 c1 f1 14 6: 2 -> 2' '5 c1 f1 18 7: 3 -> 3' >"$T/g3.sys"; printf '%s\n' '5 0 f1 0 5: 1 -> 1' '5 0 f1 0 7: 3 -> 3' '5 0 f1 0 6: 2 -> 2' >"$T/s3.sys"
out=$("$SD" "$T/g3.sys" "$T/s3.sys"); check "smsysdiff shared-C set compare" 'none' "$out"
out=$("$SD" "$T/g3.sys" "$T/s3.sys" --ordered); check "smsysdiff --ordered" 'native' "$out"
printf '%s\n' '5 c1 f1 10 5: 1 -> 1' '5 c1 f1 14 2: 1 0 5 -> 0' '5 c1 f1 18 7: 1 -> 1' >"$T/g4.sys"; printf '%s\n' '5 0 f1 10 5: 1 -> 1' >"$T/s4.sys"
out=$("$SD" "$T/g4.sys" "$T/s4.sys"); check "smsysdiff handover stop" 'none' "$out"
out=$("$SD" "$T/g4.sys" "$T/s4.sys" --no-handover); check "smsysdiff --no-handover" 'sim-missing' "$out"
exit $FAIL
