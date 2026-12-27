#!/bin/bash
# loadstress.sh — start many headless local matches and report the ones that never leave LOADING (or crash).
#
#   tools/loadstress.sh [-n JOBS] [-j PARALLEL] [-t TIMEOUT_S] [-s SEED] [-g "brawl melee ssb64"] [-o OUTDIR]
#
# Each job is `smashengine --quick --headless --demo-fight --quit-at 240` on a random pair of fighters and a random stage of
# one game (images from $BRAWL_ISO (a folder) / $MELEE_ISO / $SSB64_ROM, else the default image folder below), with its own library,
# log and settings, the default cache. A match that has not started within TIMEOUT_S (60) is STUCK: its log (with the
# app's "loading: STILL WAITING" lines, main.c match_ready) is kept in OUTDIR (default /tmp/smashengine/loadstress). A job
# that exits by signal is CRASH (its log is kept too). `--quit-at` counts session ticks, LOADING included, so it is long
# enough for a slow load. -j above the core count makes the loads contend, which is where races show.
set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN=${SMASHENGINE_BIN:-$ROOT/build-fe/smashengine}
N=40; P=4; T=60; SEED=1; GAMES="brawl melee ssb64"; OUT=/tmp/smashengine/loadstress
while getopts "n:j:t:s:g:o:" o; do case $o in n) N=$OPTARG;; j) P=$OPTARG;; t) T=$OPTARG;; s) SEED=$OPTARG;; g) GAMES=$OPTARG;; o) OUT=$OPTARG;; *) exit 2;; esac; done
mkdir -p "$OUT"
STUFF=${SM_GAMEDATA_DIR:-}
export BRAWL_ISO=${BRAWL_ISO:-${SM_CACHE_DIR:-}/brawl_extract} MELEE_ISO=${MELEE_ISO:-$STUFF/melee_usa.iso} SSB64_ROM=${SSB64_ROM:-$STUFF/smash_64.z64}
export SDL_AUDIO_DRIVER=dummy SDL_JOYSTICK_HIDAPI=0 BIN OUT T
python3 - "$ROOT" "$N" "$SEED" $GAMES > "$OUT/jobs.txt" <<'PY'
import sys, tomllib, random
root, n, seed, games = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4:]
d = tomllib.load(open(root + "/data/fighters.toml", "rb"))["fighter"]
L = {g: [k for k, v in d.items() if isinstance(v.get(g), dict) and v[g].get("status") in ("unverified", "verified")] for g in games}
games = [g for g in games if L[g]]
rnd = random.Random(seed)
for i in range(n):
    g = rnd.choice(games)
    print(g, rnd.choice(L[g]), rnd.choice(L[g]), rnd.randrange(0, 9), i)
PY
one() {
  g=$1; f1=$2; f2=$3; st=$4; i=$5
  case $g in brawl) ISO=(--brawl-iso "$BRAWL_ISO");; melee) ISO=(--iso "$MELEE_ISO");; ssb64) ISO=(--rom "$SSB64_ROM");; esac
  W=$OUT/w$i; mkdir -p "$W"
  export SMASHENGINE_SETTINGS=$W/settings.ini
  t0=$(date +%s)
  timeout "$T" "$BIN" --library "$W/library.txt" --log-dir "$W/logs" --no-pads --headless --quick --game "$g" "${ISO[@]}" \
      --fighter "$f1" --fighter2 "$f2" --stage "$st" --demo-fight --quit-at 240 > "$OUT/job$i.log" 2>&1
  rc=$?
  t1=$(date +%s)
  if [ $rc -eq 124 ]; then echo "STUCK $g $f1 $f2 stage $st: job$i.log"
  elif [ $rc -gt 128 ]; then echo "CRASH(signal $((rc-128))) $g $f1 $f2 stage $st: job$i.log"
  elif ! grep -q "match start:" "$OUT/job$i.log"; then echo "NOSTART(rc $rc) $g $f1 $f2 stage $st: job$i.log"
  else echo "ok $((t1-t0))s"; rm -f "$OUT/job$i.log"; fi
  rm -rf "$W"
}
export -f one
xargs -P "$P" -L 1 bash -c 'one $0 $1 $2 $3 $4' < "$OUT/jobs.txt" 2>/dev/null | tee "$OUT/result.txt" | grep -v '^ok'
echo "loadstress: $(grep -c '^ok' "$OUT/result.txt") ok of $N; logs of the others in $OUT"
