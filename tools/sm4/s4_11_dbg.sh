#!/bin/bash
# s4_11_dbg.sh NAME: run the sim on tests/sm4sh/NAME.txt with S4DBG=1 and keep stderr in $B/dbg.txt (debug prints in the source).
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
B=${B:-$SM_CACHE_DIR/s4_11}
S4DBG=1 "$B/build/sm4shsim" --img "${SM4SH_IMG:-$SM_GAMEDATA_DIR/smash_wiiu_dlc.wua}" --inputs "$ROOT/tests/sm4sh/$1.txt" \
    --trace "$B/rec/$1.jsonl" --out /dev/null --ticks "${2:-440}" 2> "$B/dbg.txt"
