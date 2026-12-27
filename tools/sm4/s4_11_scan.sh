#!/bin/bash
# s4_11_scan.sh Z...: for each box reach Z (S4_ART_GRAB_Z in sm4sh_hit.c): rebuild, run pikmin_reach_* and print the capture ticks
# of game and sim side by side. Leaves the last Z in the source.
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
B=${B:-$SM_CACHE_DIR/s4_11}
for z in "$@"; do
    sed -i '' "s/#define S4_ART_GRAB_Z .*/#define S4_ART_GRAB_Z ${z}F/" "$ROOT/engine/games/sm4sh/sm4sh_hit.c"
    "$ROOT/tools/sm4/s4_11_build.sh" > /dev/null
    "$ROOT/tools/sm4/s4_11_sim.sh" pikmin_reach_350 pikmin_reach_353 pikmin_reach_356 pikmin_reach_359 pikmin_reach_362 pikmin_reach_365 pikmin_reach_368 pikmin_reach_370 > /dev/null 2>&1
    echo "Z=$z"
    paste <("$ROOT/tools/sm4/smgrab" $B/rec/pikmin_reach_*.jsonl | sed 's/.*capture//; s/it0.*//') <("$ROOT/tools/sm4/smgrab" $B/sim/pikmin_reach_*.jsonl | sed 's/.*capture//; s/it0.*//')
done
