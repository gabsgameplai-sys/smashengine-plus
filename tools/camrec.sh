#!/bin/bash
# camrec.sh: record the game's match camera for Brawl scenarios (Dolphin probe, headless), run our camera over our own sim and diff the two.
#
#   tools/camrec.sh [-b BUILD] [-o OUTDIR] [-k] [--from T] SCENARIO...
#
# SCENARIO is a path to a scenario file or the name of one in tests/brawl_cam/ (camera scenarios; not part of the suite) or tests/brawl/.
# Output (default OUTDIR /tmp/smashengine/cam): dev/traces/brawl/NAME.exp.jsonl (+ .exp.cam.jsonl, the probe's camera sidecar:
# BRAWL_PROBE_CAM=1), ours/NAME.cam.jsonl (brawlsim --cam-out), the diff on stdout (tools/camdiff.py). BUILD (default ./build-fe, else
# ./build) must hold brawlsim. An existing recording is reused with -k. docs/porting/brawl-facts.md "Camera".
set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BUILD=$ROOT/build-fe
[ -x "$BUILD/brawlsim" ] || BUILD=$ROOT/build
OUT=/tmp/smashengine/cam
KEEP=0
FROM=209
while [ $# -gt 0 ]; do
    case $1 in
    -b) BUILD=$2; shift 2 ;;
    -o) OUT=$2; shift 2 ;;
    -k) KEEP=1; shift ;;
    --from) FROM=$2; shift 2 ;;
    -*) echo "usage: camrec.sh [-b BUILD] [-o OUTDIR] [-k] [--from T] SCENARIO..." >&2; exit 2 ;;
    *) break ;;
    esac
done
ISO=${BRAWL_ISO:-${SM_CACHE_DIR:-}/brawl_extract}
export SMDEV_OUT=$OUT/dev SMDEV_BUILD=$BUILD
mkdir -p "$OUT/ours" "$SMDEV_OUT"
export BRAWL_PROBE_CAM=1 QT_QPA_PLATFORM=offscreen SDL_AUDIO_DRIVER=dummy SDL_JOYSTICK_HIDAPI=0
rc=0
for s in "$@"; do
    if [ -f "$s" ]; then script=$s
    elif [ -f "$ROOT/tests/brawl_cam/$s.txt" ]; then script=$ROOT/tests/brawl_cam/$s.txt
    else script=$ROOT/tests/brawl/$s.txt; fi
    n=$(basename "$script" .txt)
    tr=$SMDEV_OUT/traces/brawl/$n.exp.jsonl
    if [ $KEEP = 0 ] || [ ! -f "$tr.cam.jsonl" ] && [ ! -f "${tr%.jsonl}.cam.jsonl" ]; then
        python3 "$ROOT/tools/dev/smdev.py" trace brawl "$script" --no-sim 2>&1 | tail -1 | cut -c1-110
    fi
    "$BUILD/brawlsim" --iso "$ISO" --inputs "$script" --trace "$tr" --out "$OUT/ours/$n.jsonl" --cam-out "$OUT/ours/$n.cam.jsonl" \
        > "$OUT/ours/$n.log" 2>&1 || echo "brawlsim $n: exit $?"
    echo "== $n"
    python3 -I "$ROOT/tools/camdiff.py" "${tr%.jsonl}.cam.jsonl" "$OUT/ours/$n.cam.jsonl" --from "$FROM" || rc=1
done
exit $rc
