#!/bin/bash
# oracle.sh SM4SHSIM [OUT]: the shared fighter code (engine/games/shared) against Smash 4's own MSC bytecode
# (research/crossgame.md §16). Each tests/sm4sh/shf/*.txt and each tests/sm4sh/proj_*.txt runs twice from its
# base trace's start state: once as the engine runs it (the shared code in place of the fighter's status
# scripts) and once with SM4SH_MSC_BYTECODE=1 (the fighter's own bytecode). The two outputs must be the same
# bytes. The shf/ scripts aren't traced on the console: they reach the branches the traced scenarios don't
# (air blasters and landings, the B-reverse, the air reflector's stall and turn, the exits from a reflect),
# and the bytecode is their reference. Prints the special statuses each run reached.
# SKIPs (passes) without the traces ($SM_TRACES, else the main checkout's build-sim) or the Smash 4 image.
SIM=${1:?usage: oracle.sh SM4SHSIM [OUT]}
OUT=${2:-/tmp/smashengine/sm4sh_shf_oracle}
HERE=$(cd "$(dirname "$0")" && pwd)
TR=${SM_TRACES:-$(dirname "$(git -C "$(dirname "$0")" rev-parse --path-format=absolute --git-common-dir)")/build-sim}
IMG=${SM4SH_IMG:-$SM_GAMEDATA_DIR/smash_wiiu_dlc.wua}
if [ ! -d "$TR/sm4sh" ] || [ ! -e "$IMG" ]; then echo "SKIP: no Smash 4 traces ($TR) or image ($IMG)"; exit 0; fi
mkdir -p "$OUT"
fail=0; n=0
for f in "$HERE"/*.txt "$HERE"/../proj_*.txt; do
    name=$(basename "$f" .txt)
    base=$(sed -n 's/^# base: *//p' "$f" | head -1)
    [ -z "$base" ] && base=projectiles/$name.jsonl
    tr=$TR/sm4sh/$base
    if [ ! -f "$tr" ]; then echo "SKIP $name: no $tr"; continue; fi
    n=$((n + 1))
    "$SIM" --img "$IMG" --inputs "$f" --trace "$tr" --out "$OUT/$name.shf.jsonl" > "$OUT/$name.shf.log" 2>&1
    a=$?
    SM4SH_MSC_BYTECODE=1 "$SIM" --img "$IMG" --inputs "$f" --trace "$tr" --out "$OUT/$name.msc.jsonl" > "$OUT/$name.msc.log" 2>&1
    b=$?
    seen=$(python3 - "$OUT/$name.shf.jsonl" <<'EOF'
import json, sys
seen = {}
for line in open(sys.argv[1]):
    try:
        t = json.loads(line)
    except ValueError:
        continue
    for p in t.get("players", t.get("fighters", [])):
        s = p.get("state")
        if isinstance(s, int) and (0x152 <= s <= 0x15C or s in (0x1F, 0x20, 0x21, 0xA)):
            seen.setdefault(p.get("port"), set()).add(s)
print(" ".join("p%s:%s" % (k, ",".join("%x" % s for s in sorted(v))) for k, v in sorted(seen.items())))
EOF
)
    if [ $a -ne 0 ] || [ $b -ne 0 ]; then
        echo "FAIL $name: sim exit $a / $b"; fail=1
    elif cmp -s "$OUT/$name.shf.jsonl" "$OUT/$name.msc.jsonl"; then
        echo "PASS $name: identical ($seen)"
    else
        echo "FAIL $name: the shared code and the bytecode differ ($seen)"
        python3 "$HERE/../../../tools/tracediff.py" --game sm4sh --exact-all --max 2 "$OUT/$name.msc.jsonl" "$OUT/$name.shf.jsonl" 2>&1 | head -8
        fail=1
    fi
done
echo "== sm4sh shf oracle: $n scripts, $([ $fail -eq 0 ] && echo all identical || echo FAILURES)"
exit $fail
