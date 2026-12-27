#!/bin/sh
# Our side of the Ultimate reference comparison (research/ultimate/graphics.md, "How the comparison works").
# needs ULTX / ULT_ARC set as for the app, an empty $GFX/lib.txt and $GFX/settings.ini. The camera is the game's own per scene (tools/gfxref/cams.txt,
# claim ult.stage.camera); CAM_BF / CAM_END (SM_MATCH_CAMERA strings) override it. Overrides in the env list ("$@") win over everything.
# usage: ours.sh OUTDIR [env assignments...]  -> OUTDIR/<pair>_<stage>.png and OUTDIR/<pair>_<stage>_f.png (fighters only)
# pairs: mario:kirby peach:zelda marth:captain pikachu:cloud; stages: battlefield end
cd "$(dirname "$0")/../.."
OUT=$1; shift
mkdir -p $OUT
for pair in mario:kirby peach:zelda marth:captain pikachu:cloud; do
  b=${pair%%:*}; a=${pair##*:}   # P1 stands on the right in the game (x=+40), so the second name is P1... see below
  for st in battlefield end; do
    for mode in full only; do
      suf=""; [ $mode = only ] && suf="_f"
      if [ $mode = only ]; then ex="SM_FIGHTERS_ONLY=1"; else ex="SM_X=1"; fi
      cam=$(grep "^${b}_${a}_${st} " tools/gfxref/cams.txt | cut -d' ' -f2)
      [ -n "$CAM_BF" ] && [ $st = battlefield ] && cam=$CAM_BF
      [ -n "$CAM_END" ] && [ $st = end ] && cam=$CAM_END
      env $ex SM_MATCH_CAMERA=$cam "$@" ULTX=${ULTX:-tools/import/ultimate/target/release/ultx} ULT_ARC=${ULT_ARC:-$SM_GAMEDATA_DIR/ultimate_work/romfs_patched/data.arc} \
        SDL_AUDIO_DRIVER=dummy SDL_JOYSTICK_HIDAPI=0 SMASHENGINE_SETTINGS=${GFX:-/tmp/smashengine/ultgfx}/settings.ini SM_SHOT_IDLE=1 \
        ./build-fe/smashengine --library ${GFX:-/tmp/smashengine/ultgfx}/lib.txt --log-dir ${GFX:-/tmp/smashengine/ultgfx}/logs --no-pads --interpolate 0 --games ultimate \
        --quick --game ultimate --fighter $a --game2 ultimate --fighter2 $b --stage $st --window 1920x1080 --screenshot $OUT/${b}_${a}_${st}${suf}.png --ticks 400 --headless > /dev/null 2>&1
    done
  done
done
ls $OUT | wc -l
