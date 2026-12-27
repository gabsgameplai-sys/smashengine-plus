#!/bin/sh
# portraitlight.sh — the portrait light's comparison sheets (research/ui/baked_portraits.md "Smash 4 and Ultimate
# against their renders"): the look studio's lineup of the original twelve of every game on its neutral grey, and for
# Smash 4 and Ultimate each fighter's composite beside its game's official render (read from the user's own files at run
# time, never written anywhere but OUT), with the measures (tools/bakeport/lightsheet.py).
#
#   tools/portraitlight.sh [-o OUT] [-b BUILD] NAME=LOOK.toml [NAME=LOOK.toml ...]
#
# OUT (default /tmp/smashengine/portraitlight/sheet): OUT/<NAME>_lineup.png (the look studio's stage 1, full portraits on
# grey, every game, the controls hidden), OUT/<game>_sheet.png (a row per look, the official render last),
# OUT/measures.tsv, OUT/summary.txt (the gaps to the renders per look), OUT/lineup_rows.txt (how much each game's row of
# the lineup differs from the first look's). BUILD: the frontend tree (default build-fe). Headless: the app's
# --screenshot and portraitbake's hidden window; no audio. PYTHON: a Python with Pillow and numpy (default python3).
set -eu
OUT=/tmp/smashengine/portraitlight/sheet
BUILD=build-fe
while getopts o:b: opt; do
    case $opt in
    o) OUT=$OPTARG ;;
    b) BUILD=$OPTARG ;;
    *) exit 2 ;;
    esac
done
shift $((OPTIND - 1))
[ $# -ge 1 ] || { echo "usage: $0 [-o OUT] [-b BUILD] NAME=LOOK.toml ..." >&2; exit 2; }
PY=${PYTHON:-python3}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
case $BUILD in /*) BIN=$BUILD ;; *) BIN=$ROOT/$BUILD ;; esac
mkdir -p "$OUT/looks" "$OUT/dump" "$OUT/logs"
: > "$OUT/library.txt"   # (an empty library: the games come from the environment, never the user's list)
TWELVE=mario,donkey_kong,link,samus,yoshi,kirby,fox,pikachu,luigi,ness,captain_falcon,jigglypuff
export SDL_AUDIO_DRIVER=dummy SDL_JOYSTICK_HIDAPI=0
LOOKARGS=""
NAMES=""
for nf in "$@"; do
    n=${nf%%=*}
    f=${nf#*=}
    cp "$f" "$OUT/looks/$n.toml"
    LOOKARGS="$LOOKARGS --look $OUT/looks/$n.toml"
    NAMES="$NAMES $n"
done
rm -f "$OUT"/dump/*.png
# shellcheck disable=SC2086
perl -e 'alarm 900; exec @ARGV' "$BIN/portraitbake" --out "$OUT/dump" --library "$OUT/library.txt" \
    --fighters $TWELVE --games sm4sh,ultimate --costumes 0 --dump-lean $LOOKARGS > "$OUT/logs/portraitbake.txt" 2>&1
LAS=""
SHEETLOOKS=""
for n in $NAMES; do
    SM_LOOK_LINEUP=full,grey SM_LOOK_PANEL=0 perl -e 'alarm 300; exec @ARGV' "$BIN/smashengine" \
        --library "$OUT/library.txt" --log-dir "$OUT/logs" --no-pads --look-studio --studio-view lineup \
        --look "$OUT/looks/$n.toml" --portrait-light portrait --window 1280x720 \
        --screenshot "$OUT/${n}_lineup.png" > "$OUT/logs/lineup_$n.txt" 2>&1
    LAS="$LAS --lineup $n=$OUT/${n}_lineup.png"
    SHEETLOOKS="$SHEETLOOKS --look $n"
done
# shellcheck disable=SC2086
"$PY" "$ROOT/tools/bakeport/lightsheet.py" --dump "$OUT/dump" --out "$OUT" --tile "${TILE:-200x240}" $SHEETLOOKS $LAS
rm -f "$OUT"/dump/*.png   # (the raw pictures: large, and the renders are the user's data)
