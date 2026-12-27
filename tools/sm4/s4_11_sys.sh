#!/bin/bash
# s4_11_sys.sh NAME...: the native-call diff (smsysdiff) of each recording against the sim run of s4_11_sim.sh, first 14 lines each.
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
B=${B:-$SM_CACHE_DIR/s4_11}
for n in "$@"; do
    echo "== $n"
    "$ROOT/tools/sm4/smsysdiff" "$B/rec/$n.jsonl.sys" "$B/sim/$n.sys" --sim-trace "$B/sim/$n.jsonl" 2>&1 | head -${LINES_MAX:-14} | cut -c1-170
done
