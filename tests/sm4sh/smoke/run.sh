#!/bin/bash
# run.sh SM4SHSIM [OUT]: the smoke scenarios of tests/sm4sh/smoke/*.txt, inputs only (no game trace of their own:
# Ryu's light and strong normals and Olimar's grab and throws, claims sm4sh.ryu.* and sm4sh.pikmin.stub). Each runs
# on the sim from the match flow of its `# base:` trace (the entrance and the tap-jump bit; hits/hits_jab.jsonl) and
# check.py reads its `# expect:` lines (statuses and motions reached, damage dealt, sounds emitted) off the output. A
# `# opts:` line sets the players' input options (the controls scenarios ctl_*: buffer frames, tap jump).
# SKIPs (passes) without the traces ($SM_TRACES, else the main checkout's build-sim) or the Smash 4 image.
SIM=${1:?usage: run.sh SM4SHSIM [OUT]}
OUT=${2:-/tmp/smashengine/sm4sh_smoke}
HERE=$(cd "$(dirname "$0")" && pwd)
TR=${SM_TRACES:-$(dirname "$(git -C "$(dirname "$0")" rev-parse --path-format=absolute --git-common-dir)")/build-sim}
IMG=${SM4SH_IMG:-$SM_GAMEDATA_DIR/smash_wiiu_dlc.wua}
if [ ! -d "$TR/sm4sh" ] || [ ! -e "$IMG" ]; then echo "SKIP: no Smash 4 traces ($TR) or image ($IMG)"; exit 0; fi
mkdir -p "$OUT"
fail=0; n=0
for f in "$HERE"/*.txt; do
    name=$(basename "$f" .txt)
    base=$(sed -n 's/^# base: *//p' "$f" | head -1)
    tr=$TR/sm4sh/$base
    # `# opts: P1:buffer=5 ...`: the players' input options (sm_inopts.h; the controls scenarios ctl_*), one --input-opts each
    opts=()
    for o in $(sed -n 's/^# opts: *//p' "$f" | head -1); do opts+=(--input-opts "$o"); done
    if [ ! -f "$tr" ]; then echo "SKIP $name: no $tr"; continue; fi
    n=$((n + 1))
    "$SIM" --img "$IMG" --inputs "$f" --trace "$tr" --out "$OUT/$name.jsonl" --sfx-out "$OUT/$name.sfx" --ticks "${SMOKE_TICKS:-560}" "${opts[@]}" > "$OUT/$name.log" 2>&1
    rc=$?
    if [ $rc -ne 0 ]; then echo "FAIL $name: sim exit $rc"; fail=1; continue; fi
    if python3 "$HERE/check.py" "$f" "$OUT/$name.jsonl" "$OUT/$name.sfx"; then echo "PASS $name"; else echo "FAIL $name"; fail=1; fi
done
echo "== sm4sh smoke: $n scenarios, $([ $fail -eq 0 ] && echo all pass || echo FAILURES)"
exit $fail
