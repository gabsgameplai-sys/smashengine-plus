#!/bin/bash
# ssb64fx_compare.sh — SSB64's visual effects next to the emulator's, scenario by scenario (FRONTEND §3.5).
#
#   tools/ssb64fx_compare.sh [-b BUILD] [-o OUT] [--emu] [--house] [NAME...]
#
# For each tests/ssb64/fx_*.txt scenario below (all, or the NAMEs given):
#   1. the emulator (mupen64plus with GLideN64, muted: probes/n64 m64probe), only when its trace or frames
#      aren't in OUT yet or with --emu: a headless trace run (OUT/traces/NAME.exp.jsonl) and a frames run
#      (OUT/emu/NAME/tick_<T>.png: the presented frame showing each listed tick, m64probe --frames --offscreen: no window);
#   2. ours: BUILD/ssb64fxshot runs the scenario as ssb64sim does against that trace and draws the same
#      ticks with the game's camera (the trace's "camera") into OUT/ours/NAME/ (--house: the house effects);
#   3. tools/fxcompare.py: OUT/sheets/NAME/side_<T>.png (emulator | ours, the difference below), the
#      strip, and OUT/sheets/NAME.png, the strip cropped to the action, labelled, about 2000 px wide.
# BUILD defaults to ./build-fe (an SM_FRONTEND build), OUT to /tmp/smashengine/ssb64fx. Needs Pillow and
# numpy for the python in $SM_PY (default python3). No audio is ever played (the emulator has no audio
# plugin, SDL's audio driver is the dummy).
set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BUILD=$ROOT/build-fe
OUT=/tmp/smashengine/ssb64fx
ROM=${SSB64_ROM:-${SM_GAMEDATA_DIR:-}/smash_64.z64}
EMU_FORCE=0
HOUSE=()
PY=${SM_PY:-python3}
NAMES=()
while [ $# -gt 0 ]; do
    case $1 in
    -b) BUILD=$2; shift 2 ;;
    -o) OUT=$2; shift 2 ;;
    --emu) EMU_FORCE=1; shift ;;
    --house) HOUSE=(--house); shift ;;
    -h|--help) sed -n '2,20p' "$0"; exit 0 ;;
    *) NAMES+=("$1"); shift ;;
    esac
done
export SDL_AUDIO_DRIVER=dummy

# name, the ticks traced, the ticks drawn (m64probe --frames SPEC), the sheet's crop (x0,y0,x1,y1 of 640x480)
SCENARIOS="
fx_normal   640 489-499,533-548,616-628,630,635 0,0,640,480
fx_fire     650 495,505,515,520-545,612-645     120,140,520,380
fx_electric 760 522-534,582-650/4,680-690,742-750 40,20,600,420
fx_slash    660 503-512,547-558,620-650         120,140,520,380
fx_shield   640 470-476,513-524,585-605         120,140,520,380
fx_purin    780 556-590,600-720/20,738-750      120,140,520,380
fx_kirby    640 530-565,580-600                 60,20,580,410
"

M64=$OUT/emubuild/m64probe
if [ ! -x "$M64" ]; then
    mkdir -p "$OUT/emubuild"
    cc -O2 -I "$HOME/emulator_codebases/n64/install/include/mupen64plus" -I "$ROOT/probes/n64" -I "$ROOT/engine/frontend" \
        -I "$ROOT/engine/session" -I "$ROOT/tools/padrouter" -o "$M64" "$ROOT/probes/n64/m64probe.c" "$ROOT/probes/n64/m64offscreen.c" \
        "$ROOT/probes/n64/ssb64_probe.c" "$ROOT/engine/frontend/padlock.c" "$ROOT/engine/frontend/padlink.c" \
        "$ROOT/tools/padrouter/prcpu.c" -framework OpenGL || exit 1
fi
[ -x "$BUILD/ssb64fxshot" ] || { echo "no $BUILD/ssb64fxshot (an SM_FRONTEND build: cmake --build $BUILD --target ssb64fxshot)" >&2; exit 1; }
mkdir -p "$OUT/traces" "$OUT/emu" "$OUT/ours" "$OUT/sheets" "$OUT/m64cfg"

echo "$SCENARIOS" | while read -r NAME TICKS SPEC CROP; do
    [ -z "$NAME" ] && continue
    if [ ${#NAMES[@]} -gt 0 ]; then
        keep=0; for n in "${NAMES[@]}"; do [ "$n" = "$NAME" ] && keep=1; done
        [ $keep = 1 ] || continue
    fi
    IN=$ROOT/tests/ssb64/$NAME.txt
    TR=$OUT/traces/$NAME.exp.jsonl
    if [ $EMU_FORCE = 1 ] || [ ! -s "$TR" ]; then
        "$M64" --rom "$ROM" --inputs "$IN" --out "$TR" --ticks "$TICKS" --headless --config "$OUT/m64cfg" > "$OUT/emu/$NAME.trace.log" 2>&1
    fi
    if [ $EMU_FORCE = 1 ] || [ ! -f "$OUT/emu/$NAME/frames.log" ]; then
        rm -rf "${OUT:?}/emu/$NAME"
        "$M64" --rom "$ROM" --inputs "$IN" --out "$OUT/emu/$NAME.frames.jsonl" --ticks "$TICKS" --mute --offscreen --config "$OUT/m64cfg" \
            --frames "$SPEC" --frames-out "$OUT/emu/$NAME" > "$OUT/emu/$NAME.frames.log" 2>&1
    fi
    rm -rf "${OUT:?}/ours/$NAME"; mkdir -p "$OUT/ours/$NAME"
    "$BUILD/ssb64fxshot" --frames "$SPEC" --frames-out "$OUT/ours/$NAME" ${HOUSE[@]+"${HOUSE[@]}"} -- --rom "$ROM" --inputs "$IN" \
        --trace "$TR" > "$OUT/ours/$NAME.log" 2>&1
    rm -rf "${OUT:?}/sheets/$NAME"
    res=$("$PY" "$ROOT/tools/fxcompare.py" --dolphin "$OUT/emu/$NAME" --ours "$OUT/ours/$NAME" --out "$OUT/sheets/$NAME" \
        --crop "$CROP" --strip 6 --sheet "$OUT/sheets/$NAME.png" --sheet-width 2000)
    echo "$NAME: $(ls "$OUT/emu/$NAME" | grep -c tick_) emulator frames, $(ls "$OUT/ours/$NAME" | grep -c tick_) ours;" \
         "$(echo "$res" | grep overall); $(grep 'effects CPU' "$OUT/ours/$NAME.log" | sed 's/ssb64fxshot: //')"
done
