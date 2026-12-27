#!/bin/bash
# s4_11_sim.sh NAME...: run the sim on tests/sm4sh/NAME.txt against the recording in $REC (default the S4-11 cache) as its trace,
# output to $SIMOUT, then print smmotions of the game and the sim side by side. Build: $B/build/sm4shsim.
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
B=${B:-$SM_CACHE_DIR/s4_11}
REC=${REC:-$B/rec}; SIMOUT=${SIMOUT:-$B/sim}
IMG=${SM4SH_IMG:-$SM_GAMEDATA_DIR/smash_wiiu_dlc.wua}
mkdir -p "$SIMOUT"
for n in "$@"; do
    t=$(sed -n 's/.*--ticks \([0-9]*\).*/\1/p' "$ROOT/tests/sm4sh/$n.txt" | head -1)
    "$B/build/sm4shsim" --img "$IMG" --inputs "$ROOT/tests/sm4sh/$n.txt" --trace "$REC/$n.jsonl" --out "$SIMOUT/$n.jsonl" \
        --msc-trace "$SIMOUT/$n.sys" --ticks "${t:-480}" > "$SIMOUT/$n.log" 2>&1
    echo "G $("$ROOT/tools/sm4/smmotions" "$REC/$n.jsonl" --to 520 | head -1)"
    echo "S $("$ROOT/tools/sm4/smmotions" "$SIMOUT/$n.jsonl" --to 520 | head -1)"
done
