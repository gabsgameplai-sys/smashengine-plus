#!/bin/bash
# ssb64_music_check.sh BGM_ID [SECONDS] — our N64 sequence player's render of an SSB64 BGM against the game's own, in mupen64plus.
#
#   tools/music/ssb64_music_check.sh 16 6         # Fox's victory jingle, its first 6 s
#   tools/music/ssb64_music_check.sh 9 24         # Hyrule Castle
#
# Nothing is audible: the emulator runs headless with SDL's "disk" audio driver (a raw file) and our render goes to a WAV. The emulator
# plays a quiet match (two idle humans, Dream Land) with BGM_ID started by the probe ten seconds in (m64probe --bgm, EMU_MATCH_BGM);
# n64seq_cmp.py then slides our render along the capture and reports the offset, the loudness envelopes' correlation, the levels, the
# third-octave bands, the tuning and the pitch classes. Needs the SSB64 ROM, the emulator (~/emulator_codebases) and build-fe.
set -e
ID=${1:?usage: ssb64_music_check.sh BGM_ID [SECONDS]}
SECS=${2:-25}
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
OUT=${OUT:-/tmp/smashengine/ssb64_music_check}
mkdir -p "$OUT/tmp"
"$ROOT/build-fe/audio_ssb64_music" --ids "$ID" --seconds 60 --out "$OUT" | grep -v "^bank"
RAW="$OUT/bgm$ID.raw"
rm -f "$RAW"
EMU_MATCH_BGM=$ID EMU_MATCH_CACHE=${EMU_MATCH_CACHE:-$SM_CACHE_DIR/emu_music} EMU_MATCH_TMP="$OUT/tmp" EMU_MATCH_AUDIO=1 \
SDL_JOYSTICK_HIDAPI=0 QT_QPA_PLATFORM=offscreen SDL_AUDIO_DRIVER=disk SDL_AUDIODRIVER=disk SDL_DISKAUDIOFILE="$RAW" \
python3 "$ROOT/tools/emu_match.py" ssb64 --p1 captain_falcon --p2 pikachu --stage pupupu --stock 3 --headless --no-pads --music on \
    > "$OUT/emu.log" 2>&1 &
PID=$!
sleep 50
kill -TERM $PID 2>/dev/null || true
sleep 3
pkill -f m64probe 2>/dev/null || true
python3 "$ROOT/tools/music/n64seq_cmp.py" "$RAW" "$OUT/bgm_$ID.wav" --secs "$SECS" --emu-from 4 --max-lag 38
