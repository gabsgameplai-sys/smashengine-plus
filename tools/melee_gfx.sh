#!/bin/bash
# melee_gfx.sh — Melee graphics against Dolphin: for each scenario the probe's run capturing the
# frames of the chosen ticks (probes/dolphin/run_probe.py --frames), our render of the same scenario
# and ticks with the game's camera (build-fe/meleegfx), then side-by-side PNGs and scores
# (tools/melee_gfx_compare.py).
#
#   tools/melee_gfx.sh [-b BUILD_FE] [-o OUT] [-f] NAME:T1,T2,...[:SCRIPT] ...
#
# SCRIPT defaults to tests/melee_gfx/gfx_NAME.txt. The probe runs to the last tick + 10 and its trace
# and frames are reused unless -f (rerun) is given. Everything goes to OUT/NAME/ (default
# /tmp/smashengine/melee-gfx): trace.jsonl, frames/, ours/, cmp/NAME_<tick>.png.
set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BUILD=$ROOT/build-fe
OUT=/tmp/smashengine/melee-gfx
FORCE=0
ISO=${MELEE_ISO:-${SM_GAMEDATA_DIR:-}/melee_usa.iso}
while getopts "b:o:f" opt; do
    case $opt in b) BUILD=$OPTARG ;; o) OUT=$OPTARG ;; f) FORCE=1 ;; *) exit 2 ;; esac
done
shift $((OPTIND - 1))
[ $# -eq 0 ] && { echo "usage: melee_gfx.sh [-b BUILD_FE] [-o OUT] [-f] NAME:T1,T2,...[:SCRIPT] ..." >&2; exit 2; }
for spec in "$@"; do
    IFS=: read -r name ticks script <<< "$spec"
    [ -z "${script:-}" ] && script=$ROOT/tests/melee_gfx/gfx_$name.txt
    dir=$OUT/$name
    mkdir -p "$dir"
    last=$(echo "$ticks" | tr ',' '\n' | sort -n | tail -1)
    if [ $FORCE = 1 ] || [ ! -s "$dir/trace.jsonl" ] || [ ! -f "$dir/frames/frames.log" ]; then
        rm -rf "$dir/frames"
        python3 "$ROOT/probes/dolphin/run_probe.py" --iso "$ISO" --inputs "$script" --out "$dir/trace.jsonl" \
            --ticks $((last + 10)) --frames "$ticks" --frames-out "$dir/frames" --timeout 1800 2> "$dir/probe.log" ||
            { echo "$name: probe failed (see $dir/probe.log)"; continue; }
    fi
    rm -rf "$dir/ours"
    "$BUILD/meleegfx" --shots "$ticks" --out "$dir/ours" -- --iso "$ISO" --inputs "$script" --trace "$dir/trace.jsonl" \
        2> "$dir/ours.log" || { echo "$name: meleegfx failed (see $dir/ours.log)"; continue; }
    python3 "$ROOT/tools/melee_gfx_compare.py" --frames "$dir/frames" --ours "$dir/ours" \
        --ticks "$ticks" --out "$dir/cmp" --name "$name" | tee "$dir/score.txt" | tail -1
done
