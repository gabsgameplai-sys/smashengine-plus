#!/bin/bash
# fxdrawrec.sh SCENARIO NAME A B [ENV=VALUE ...]: both sides of an effect draw comparison (tools/gfxref/fxdrawdiff.py, docs/porting/ult-effects/drawdiff.md)
# for the game's trace ticks A..B of a tests/ultimate-style input script on Final Destination.
#   the game: one headless Eden boot at a third of full speed (the draw log makes the game late, and a late game drops rendered frames), its
#             effect draws extracted and put into world space by their own vertex programs  -> $FXDD_DIR/g/NAME.rows.jsonl.gz, NAME.jsonl (+ .log)
#   ours:     the app's draw log of the same ticks under the extra environment                -> $FXDD_DIR/o/NAME.dl.txt, NAME.log
# then:  fxdrawdiff.py diff --game g/NAME.rows.jsonl.gz --ours o/NAME.dl.txt --texhash o/NAME.log --trace g/NAME.jsonl --moves move:A-B,...
# FXDD_DIR (required) is a scratch folder (inside or outside the repo): the logs, the decompiled vertex programs ($FXDD_DIR/vs) and the list of effect fragment
# shaders ($FXDD_DIR/fs_eff.txt, grown by `extract`: a boot that meets a new one is recorded again) describe game data.
# GAME=0 / OURS=0 skip a side (ours again after a fix: GAME=0). APP: the app binary (default build-fe/smashengine). SPEED: Eden's speed limit, percent.
# Headless: no window on either side, dummy audio. One Eden at a time (run_probe.py takes a free slot).
set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
: "${FXDD_DIR:?set FXDD_DIR to a scratch folder (inside or outside the repo)}"
SC=$1; NAME=$2; A=$3; B=$4; shift 4
T=$ROOT/tools/gfxref/fxdrawdiff.py
APP=${APP:-$ROOT/build-fe/smashengine}
mkdir -p "$FXDD_DIR/g" "$FXDD_DIR/o" "$FXDD_DIR/vs" "$FXDD_DIR/logs" "$FXDD_DIR/lib"
touch "$FXDD_DIR/fs_eff.txt" "$FXDD_DIR/lib/library.txt"
export SDL_AUDIO_DRIVER=dummy SDL_AUDIODRIVER=dummy SDL_JOYSTICK_HIDAPI=0
if [ "${GAME:-1}" = 1 ]; then
  for try in 1 2 3; do
    RAW=$FXDD_DIR/g/$NAME.dl.txt
    : > "$RAW"
    (cd "$ROOT" && QT_QPA_PLATFORM=offscreen EDEN_DRAWLOG=$RAW EDEN_DRAWLOG_EVERY=1 EDEN_DRAWLOG_DETAIL=1 EDEN_DRAWLOG_TFROM=$A EDEN_DRAWLOG_TTO=$((B + 2)) \
       EDEN_DRAWLOG_FS=$(paste -sd, "$FXDD_DIR/fs_eff.txt") EDEN_DRAWLOG_NINST=32 EDEN_DRAWLOG_NVERT=96 \
       python3 probes/switch/run_probe.py --headless --gpu --dump-shaders --no-fast --eden-set Core/use_speed_limit=true --eden-set Core/speed_limit="${SPEED:-33}" \
       --fxlog --ticks $((B + 16)) "$SC" "$FXDD_DIR/g/$NAME.jsonl") > "$FXDD_DIR/g/$NAME.out" 2>&1
    python3 "$T" extract "$RAW" --out "$FXDD_DIR/g/$NAME.rows.jsonl.gz" --fs-list "$FXDD_DIR/fs_eff.txt" > "$FXDD_DIR/g/$NAME.extract.log" 2>&1
    rm -f "$RAW"
    NEW=$(grep '^NEWFS ' "$FXDD_DIR/g/$NAME.extract.log" | cut -d' ' -f2 | tr ',' '\n')
    [ -z "$NEW" ] && break
    echo "$NEW" >> "$FXDD_DIR/fs_eff.txt"
    echo "fxdrawrec: $(echo "$NEW" | wc -l | tr -d ' ') new effect fragment shaders, recording again"
  done
  head -1 "$FXDD_DIR/g/$NAME.extract.log"
  # (the vertex programs' SPIR-V: Eden's shared dump folder and the slots' own; SPV overrides. STRIP=1 drops the raw buffers after: a tenth of the size)
  SPV=${SPV:-$(ls -d ~/.local/share/eden/dump ~/emulator_codebases/probe-build/switch/slots/*/data/eden/dump 2>/dev/null | paste -sd, -)}
  python3 "$T" world "$FXDD_DIR/g/$NAME.rows.jsonl.gz" --vsdir "$FXDD_DIR/vs" --spv "$SPV" ${STRIP:+--strip} 2>&1 | tail -2
fi
if [ "${OURS:-1}" = 1 ]; then
  python3 "$T" demo "$SC" > "$FXDD_DIR/o/$NAME.demo.txt"
  F1=$(awk '/^fighters/{print $2}' "$SC"); F2=$(awk '/^fighters/{print $3}' "$SC")
  # (a --quick match: the script's port 0 is --fighter and stands where the game's port 0 does; ticks since GO = the trace's ticks - 221 on Final
  #  Destination; the match's GO comes about 380 app ticks in, so the run lasts 500 past the window)
  env SM_SHOT_WORLD=1 SM_DEMO_SCRIPT="$FXDD_DIR/o/$NAME.demo.txt" SM_DRAWLOG="$FXDD_DIR/o/$NAME.dl.txt" SM_DRAWLOG_EVERY=1 SM_DRAWLOG_FROM=$((A - 221)) \
      SM_DRAWLOG_TO=$((B - 221)) SM_ULT_TEXHASH=1 "$@" \
    "$APP" --library "$FXDD_DIR/lib/library.txt" --log-dir "$FXDD_DIR/logs" --games ultimate --quick --game ultimate --fighter "$F1" --fighter2 "$F2" --stage end \
      --no-pads --interpolate 0 --headless --window 1280x720 --quit-at $((B - 221 + 500)) > "$FXDD_DIR/o/$NAME.log" 2>&1
  echo "fxdrawrec: ours $(grep -c '^E' "$FXDD_DIR/o/$NAME.dl.txt") emitter lines"
fi
