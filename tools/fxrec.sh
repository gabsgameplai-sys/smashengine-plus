#!/bin/bash
# fxrec.sh: record the game's effect spawns for Brawl scenarios (Dolphin probe, headless), run our sim's equivalent list and print the diff.
#
#   tools/fxrec.sh [-b BUILD] [-o OUTDIR] [-t A-B] [--ctx] [--ec] SCENARIO...
#
# SCENARIO is a tests/brawl/NAME.txt (or tests/brawl_fx/NAME.txt) name. Output (default OUTDIR /tmp/smashengine/fxprobe): dev/traces/brawl/NAME.exp.jsonl (+ .exp.fx.jsonl,
# the probe's effect sidecar), ours/NAME.fx.jsonl, diff/NAME.txt. BUILD (default ./build) must hold brawlsim; the probe module is built by
# smdev into $SMDEV_OUT/build-dolphin. docs/porting/brawl-facts.md "Effect-spawn probe". An existing trace is reused with -k.
set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BUILD=$ROOT/build
OUT=/tmp/smashengine/fxprobe
KEEP=0
FXA=()
TICKS=()
while [ $# -gt 0 ]; do
    case $1 in
    -b) BUILD=$2; shift 2 ;;
    -o) OUT=$2; shift 2 ;;
    -t) TICKS=(--ticks "$2"); shift 2 ;;
    -k) KEEP=1; shift ;;
    --ctx|--ec) FXA+=("$1"); shift ;;
    -*) echo "usage: fxrec.sh [-b BUILD] [-o OUTDIR] [-t A-B] [-k] [--ctx] [--ec] SCENARIO..." >&2; exit 2 ;;
    *) break ;;
    esac
done
ISO=${BRAWL_ISO:-${SM_CACHE_DIR:-}/brawl_extract}
export SMDEV_OUT=$OUT/dev
mkdir -p "$OUT/ours" "$OUT/diff" "$SMDEV_OUT"
export BRAWL_PROBE_FX=${BRAWL_PROBE_FX:-ec,life} QT_QPA_PLATFORM=offscreen SDL_AUDIO_DRIVER=dummy SDL_JOYSTICK_HIDAPI=0
for n in "$@"; do
    script=$ROOT/tests/brawl/$n.txt
    [ -f "$script" ] || script=$ROOT/tests/brawl_fx/$n.txt   # (effects-only scenarios, not in the suite)
    tr=$SMDEV_OUT/traces/brawl/$n.exp.jsonl
    if [ $KEEP = 0 ] || [ ! -f "$tr" ]; then
        python3 "$ROOT/tools/dev/smdev.py" trace brawl "$script" --no-sim 2>&1 | tail -1 | cut -c1-110
    fi
    "$BUILD/brawlsim" --iso "$ISO" --inputs "$script" --trace "$tr" --out "$OUT/ours/$n.jsonl" \
        --fx-out "$OUT/ours/$n.fx.jsonl" --fx-life-out "$OUT/ours/$n.life.jsonl" > "$OUT/ours/$n.log" 2>&1 || echo "brawlsim $n: exit $?"
    python3 "$ROOT/tools/fxdiff.py" "$SMDEV_OUT/traces/brawl/$n.exp.fx.jsonl" "$OUT/ours/$n.fx.jsonl" --life "$OUT/ours/$n.life.jsonl" ${TICKS[@]+"${TICKS[@]}"} ${FXA[@]+"${FXA[@]}"} > "$OUT/diff/$n.txt"
    echo "== $n -> $OUT/diff/$n.txt"
done
