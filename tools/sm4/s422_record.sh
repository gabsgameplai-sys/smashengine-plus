#!/bin/bash
# S4-22: record the nrm_hold_* / nrm_kd_* / nrm_thr_* / nrm_*_vs_* scripts (tools/sm4/gen_s422_scripts.py, tools/sm4/smnrm --foe), one Cemu boot each
# (probes/cemu/run_probe.py takes the lock), a script retried when Cemu does not start (launchd error 162) or its trace is short.
#   tools/sm4/s422_record.sh OUTDIR [SCRIPT.txt ...]     (default: every S4-22 script)
OUT=${1:?OUTDIR}; shift
cd "$(dirname "$0")/../.." || exit 2
mkdir -p "$OUT"
S="$*"
[ -n "$S" ] || S=$(ls tests/sm4sh/nrm_hold_*.txt tests/sm4sh/nrm_kd_*.txt tests/sm4sh/nrm_thr_*.txt tests/sm4sh/nrm_*_vs_*.txt)
for sc in $S; do
  n=$(basename "$sc" .txt)
  t=$(grep -o -e '--ticks [0-9]*' "$sc" | head -1 | awk '{print $2}')
  for try in 1 2 3 4 5 6; do
    python3 probes/cemu/run_probe.py "$sc" "$OUT/$n.jsonl" --ticks "$t" --no-build --build-dir "${PROBE_BUILD:-$HOME/emulator_codebases/probe-build/cemu}" \
      --game "${SM4SH_WUA:-$SM_GAMEDATA_DIR/smash_wiiu_dlc.wua}" --cemu "$HOME/emulator_codebases/cemu/bin/Cemu_release" --seed 0x5EED5EED --timeout 300 --bg \
      --systrace "$OUT/$n.jsonl.sys" > "$OUT/$n.out" 2>&1
    if [ -s "$OUT/$n.jsonl" ] && [ "$(wc -l < "$OUT/$n.jsonl")" -ge $((t-4)) ]; then echo "$n ok"; break; fi
    echo "$n fail try $try"; sleep 30
  done
done
