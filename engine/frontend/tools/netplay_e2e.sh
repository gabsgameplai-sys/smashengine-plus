#!/bin/sh
# netplay_e2e.sh — M3 end to end (FRONTEND §3.8): two smpeers play the real frontend session
# (character select -> LOADING -> an SSB64 match -> back, per round) in a room the host's smpeer runs
# (--host-room: the embedded room server, hostrelay.h) on loopback, with artificial latency, jitter and
# loss so rollbacks happen.
# Runs:
#   1. normal: both peers import from the ROM; two rounds on two stages (the second match's assets
#      are rebuilt from the new descriptor); every confirmed checksum both peers logged must agree
#      tick for tick, the latch must stay clear, and the host's recording must replay clean;
#   3. direct: the same over a direct UDP socket between the two peers, no room;
#   4. the negative control: one peer flips an input bit inside its step; both must latch a desync;
#   5. melee (M6): the same as 1 with Melee fighters (Fox, the game picker set to Melee) on Final
#      Destination then Battlefield, hits and grabs included; its recording must replay clean;
#   7. melee-mutate: the negative control during a Melee match;
#   7a. melee-multibody, melee-partner, ssb64-partner: players with two fighters (the Ice Climbers
#      against Zelda transforming, and the --partner testbed); see below;
#   7b. melee-specials: Fox (host) against Sheik (client) with the bot's special moves (--specials:
#      lasers, the reflector, needles thrown and charged), so projectiles (item entities) spawn, hit,
#      reflect and despawn under rollback; both peers must have seen items alive, and its recording
#      must replay clean;
#   8. brawl (M6b): the same as 5 with Brawl's Fox on Final Destination then Battlefield; its
#      recording must replay clean;
#  10. brawl-mutate: the negative control during a Brawl match;
#  11. sm4sh (M6e): the same as 5 with Smash 4's Fox on Final Destination then Battlefield; its
#      recording must replay clean;
#  13. sm4sh-mutate: the negative control during a Smash 4 match;
#  14. ultimate (M6f): two rounds of Ultimate's Fox on Final Destination (its one stage), replay;
#  16. ultimate-mutate: the negative control during an Ultimate match;
#  16a. brawl-multibody, ultimate-multibody, ultimate-luma, sm4sh-luma: players with
#      several bodies in the later games (Nana, forms, Luma); see below;
#  17. xgame (M7a): Melee Fox against Brawl Meta Knight on Melee's Final Destination, played out; replay.
#  18. xgame-m7c (M7c): SSB64 Fox against Melee Falco with grabs, lasers and reflectors across games; replay.
# The content is every game whose image is present (each run picks its game on the game picker).
#
# usage: engine/frontend/tools/netplay_e2e.sh [BUILD_DIR]
#   ROM=/path/smash_64.z64  ISO=/path/melee.iso  BRAWL_ISO=/path/brawl_folder  SM4SH_WUA=/path/smash.wua
#   ULT_ARC=/path/data.arc
#   NET="--latency 40 --jitter 30 --loss 5"  (artificial conditions for every run but direct)
#   ONLY=brawl,brawl-mutate  (run only these; the replays go with their runs)
#   KEEP=1  (keep the work directory: both peers' logs, the checksums)
set -u
BUILD=${1:-build}
ROM=${ROM:-${SSB64_ROM:-${SM_GAMEDATA_DIR:-}/smash_64.z64}}
ISO=${ISO:-${MELEE_ISO:-${SM_GAMEDATA_DIR:-}/melee_usa.iso}}
BRAWL_ISO=${BRAWL_ISO:-${SM_CACHE_DIR:-}/brawl_extract}
SM4SH_WUA=${SM4SH_WUA:-${SM_GAMEDATA_DIR:-}/smash_wiiu_dlc.wua}
ULT_ARC=${ULT_ARC:-${SM_GAMEDATA_DIR:-}/ultimate_work/romfs_patched/data.arc}
NET=${NET:---latency 40 --jitter 30 --loss 5}
PEER="$BUILD/smpeer"
WORK=$(mktemp -d "${TMPDIR:-/tmp}/sm_netplay_e2e.XXXXXX")
cleanup() { if [ -n "${KEEP:-}" ]; then echo "kept $WORK"; else rm -rf "$WORK"; fi; }
trap cleanup EXIT INT TERM

[ -x "$PEER" ] || { echo "no $PEER: cmake --build $BUILD --target smpeer"; exit 1; }
PORT=$((40000 + $$ % 20000))

fails=0
# Every tick both peers confirmed must carry the same checksum. Prints the count compared.
compare_sums() {
  sort -n "$1" >"$1.s"; sort -n "$2" >"$2.s"
  common=$(join "$1.s" "$2.s" | wc -l | tr -d ' ')
  bad=$(join "$1.s" "$2.s" | awk '$2 != $3' | head -1)
  if [ -n "$bad" ]; then echo "  first differing tick: $bad"; return 1; fi
  [ "$common" -gt 0 ] || return 1
  echo "  $common confirmed ticks compared, all equal"
}

# Whether ONLY (a comma list) selects run NAME; every run when ONLY is empty.
want() { [ -z "${ONLY:-}" ] || case ",$ONLY," in *",$1,"*) true ;; *) false ;; esac; }

# replay NAME FILE: the recording must verify clean.
replay() {
  if "$PEER" --replay "$2" $G 2>"$WORK/$1.err" | tee "$WORK/$1.out" | grep -q 'status=ok'; then
    echo "e2e[$1] $(cat "$WORK/$1.out") -> ok"
  else
    echo "e2e[$1] $(cat "$WORK/$1.out") -> FAIL"; fails=$((fails+1))
  fi
}

# run NAME EXPECT(clean|desync) HOST_ARGS JOIN_ARGS [direct]
run() {
  name=$1; expect=$2; hargs=$3; jargs=$4; mode=${5:-room}
  want "$name" || return 0
  rm -f "$WORK/code"
  if [ "$mode" = direct ]; then
    dport=$((PORT + 1))
    # shellcheck disable=SC2086
    "$PEER" --direct ":$dport" --rom "$ROM" --iso "$ISO" --brawl-iso "$BRAWL_ISO" --sm4sh-wua "$SM4SH_WUA" --ult-arc "$ULT_ARC" --sums "$WORK/$name.hsum" $hargs >"$WORK/$name.host" 2>&1 &
    hp=$!
    sleep 0.3
    # shellcheck disable=SC2086
    "$PEER" --direct "127.0.0.1:$dport" --sums "$WORK/$name.jsum" $jargs >"$WORK/$name.join" 2>&1
    jrc=$?
  else
    # shellcheck disable=SC2086
    "$PEER" --host-room "$PORT" --code-file "$WORK/code" --rom "$ROM" --iso "$ISO" --brawl-iso "$BRAWL_ISO" --sm4sh-wua "$SM4SH_WUA" --ult-arc "$ULT_ARC" \
      --sums "$WORK/$name.hsum" $hargs >"$WORK/$name.host" 2>&1 &
    hp=$!
    i=0; while [ ! -s "$WORK/code" ] && [ $i -lt 100 ]; do sleep 0.1; i=$((i+1)); done
    code=$(cat "$WORK/code" 2>/dev/null)
    jport=$(sed -n 's/^HOSTING on UDP \([0-9]*\).*/\1/p' "$WORK/$name.host" | head -1)   # (a taken port moves to the next free one)
    # shellcheck disable=SC2086
    "$PEER" --relay "127.0.0.1:${jport:-$PORT}" --join "$code" --sums "$WORK/$name.jsum" $jargs >"$WORK/$name.join" 2>&1
    jrc=$?
  fi
  wait $hp; hrc=$?
  echo "e2e[$name]"
  grep -h '^ASSETS\|^CONTENT' "$WORK/$name.host" "$WORK/$name.join" |
    sed 's/ at [0-9]* ms//' | sort | uniq -c | sed 's/^/  /'
  echo "  host: $(grep '^RESULT' "$WORK/$name.host")"
  echo "  join: $(grep '^RESULT' "$WORK/$name.join")"
  ok=0
  if [ "$expect" = clean ]; then
    [ $hrc -eq 0 ] && [ $jrc -eq 0 ] && compare_sums "$WORK/$name.hsum" "$WORK/$name.jsum" && ok=1
  else
    [ $hrc -eq 2 ] && [ $jrc -eq 2 ] && ok=1
    grep -h '^RESULT' "$WORK/$name.host" "$WORK/$name.join" | sed 's/.*desync_tick=\([0-9]*\).*/  desync latched at tick \1/'
  fi
  if [ $ok -eq 1 ]; then echo "  -> ok"; else echo "  -> FAIL (host rc $hrc, join rc $jrc)"; tail -20 "$WORK/$name.host" "$WORK/$name.join"; fails=$((fails+1)); fi
}

ROUNDS="--rounds 2 --stages 6,0 --match-ticks 420"
G="--rom $ROM --iso $ISO --brawl-iso $BRAWL_ISO --sm4sh-wua $SM4SH_WUA --ult-arc $ULT_ARC"
run normal clean "$ROUNDS $NET --record $WORK/host.rep" "$G $ROUNDS $NET"
want normal && replay replay "$WORK/host.rep"
run direct clean "$ROUNDS" "$G $ROUNDS" direct
# The game library (FRONTEND §3.8): peers with different games play what they all have (content round 0
# intersects them: the client has only SSB64, so the host's other games' cells are hidden on both). A room's games
# are fixed when it is made: there is no mid-room import (the local play run below still has one).
LIB="--game ssb64 --fighter mario --rounds 2 --stages 0,1 --match-ticks 420"
run library-split clean "$LIB $NET" "--games ssb64 --rom $ROM $LIB $NET"
if want library-split; then
  hc=$(sed -n 's/^RESULT.* epoch=\([0-9]*\) cells=\([0-9]*\) games=\([0-9a-f]*\).*/\1 \2 \3/p' "$WORK/library-split.host")
  jc=$(sed -n 's/^RESULT.* epoch=\([0-9]*\) cells=\([0-9]*\) games=\([0-9a-f]*\).*/\1 \2 \3/p' "$WORK/library-split.join")
  if [ "$hc" = "0 12 1" ] && [ "$jc" = "$hc" ]; then echo "  both peers on SSB64's 12 cells only -> ok"
  else echo "  content (epoch cells games): host '$hc' client '$jc' -> FAIL"; fails=$((fails+1)); fi
fi
# Local play: the same import during the first match (smpeer --local), in effect when the select screen returns.
if want library-local; then
  "$PEER" --local --games ssb64 --rom "$ROM" --import-at 200:"$ISO" $LIB >"$WORK/library-local.out" 2>&1
  lrc=$?
  echo "e2e[library-local]"
  grep '^IMPORT\|^CONTENT\|^LOCAL' "$WORK/library-local.out" | sed 's/^/  /'
  # (the cell count is SSB64's and Melee's roster together, whatever the manifest has: the import's own count)
  nc=$(sed -n 's/^IMPORTED .*: \([0-9]*\) cells scheduled.*/\1/p' "$WORK/library-local.out" | head -1)
  if [ $lrc -eq 0 ] && [ -n "$nc" ] && [ "$nc" -gt 12 ] && grep -q '^IMPORT .* (phase 2)' "$WORK/library-local.out" &&
     grep -q "^CONTENT epoch 1 .* (phase 0), $nc cells" "$WORK/library-local.out" &&
     grep -q "^LOCAL epoch=1 cells=$nc games=3" "$WORK/library-local.out"; then echo "  imported mid-match, applied at the select screen -> ok"
  else echo "  -> FAIL"; fails=$((fails+1)); fi
fi
# The stage picks (data/picks.toml, picks.h; FRONTEND §3.16): only the host has them, and they govern the room:
# both peers agree on the host's stage lists (SSB64: Castle, Hyrule, Dream Land; Smash 4's Omega forms; Ultimate's
# Battlefield first) and play the third SSB64 stage, Dream Land.
PICKS_FILE=$(cd "$(dirname "$0")/../../.." && pwd)/data/picks.toml
PK="--game ssb64 --fighter mario --rounds 1 --stages 2 --match-ticks 420"
run picks clean "$PK $NET --picks $PICKS_FILE" "$G $PK $NET"
if want picks; then
  hs=$(sed -n 's/^STAGES round 0: //p' "$WORK/picks.host")
  js=$(sed -n 's/^STAGES round 0: //p' "$WORK/picks.join")
  echo "  stages: $hs"
  case "$hs" in
    "ssb64:CASTLE|ssb64:HYRULE|"*"ssb64:DREAM LAND|melee:"*"sm4sh:FLAT ZONE X OMEGA|sm4sh:MIIVERSE OMEGA|sm4sh:BOXING RING OMEGA|"*"ultimate:BATTLEFIELD|ultimate:FINAL DEST."*) pk=1 ;;
    *) pk=0 ;;
  esac
  case "$hs" in *"ssb64:SECTOR Z"*|*"(no)"*) pk=0 ;; esac
  if [ $pk -eq 1 ] && [ "$hs" = "$js" ]; then echo "  the client took the host's picks -> ok"
  else echo "  client: $js -> FAIL"; fails=$((fails+1)); fi
fi
# (the mutation starts after every game's countdown: inputs before GO are neutral by design, sm_start.h)
run mutate desync "--rounds 1 --match-ticks 800 $NET" "$G --rounds 1 --match-ticks 800 --mutate 650 $NET"
MELEE="--game melee --fighter fox --rounds 2 --stages 0,1 --match-ticks 600"
run melee clean "$MELEE $NET --record $WORK/melee.rep" "$G $MELEE $NET"
want melee && replay melee-replay "$WORK/melee.rep"
SPECIALS="--game melee --rounds 1 --stages 0 --match-ticks 1200 --specials"
run melee-specials clean "--fighter fox $SPECIALS $NET --record $WORK/specials.rep" "$G --fighter sheik $SPECIALS $NET"
if want melee-specials; then
  # The projectiles must have been there: each peer's bot reports the most items it saw at once.
  hi=$(sed -n 's/^RESULT.* items=\([0-9]*\).*/\1/p' "$WORK/melee-specials.host"); ji=$(sed -n 's/^RESULT.* items=\([0-9]*\).*/\1/p' "$WORK/melee-specials.join")
  if [ "${hi:-0}" -gt 0 ] && [ "${ji:-0}" -gt 0 ]; then echo "  items alive at once: host saw $hi, client $ji -> ok"
  else echo "  no items seen (host ${hi:-?}, client ${ji:-?}) -> FAIL"; fails=$((fails+1)); fi
  replay melee-specials-replay "$WORK/specials.rep"
fi
# Players with two fighters (ARCHITECTURE §2.9): the Ice Climbers (host: Nana follows Popo) against Zelda
# (client, the bot's down B transforms her to Sheik and back); its recording must replay clean.
MULTI="--game melee --rounds 1 --stages 0 --match-ticks 900 --specials"
run melee-multibody clean "--fighter ice_climbers $MULTI $NET --record $WORK/multibody.rep" "$G --fighter zelda $MULTI $NET"
want melee-multibody && replay melee-multibody-replay "$WORK/multibody.rep"
# The double-fruit testbed: every player gets a partner copy (both peers pass --partner; the content
# table carries it). Melee's Fox pair, then SSB64's Mario pair.
PARTNER="--rounds 1 --stages 0 --match-ticks 900 --partner"
run melee-partner clean "--game melee --fighter fox $PARTNER $NET --record $WORK/partner.rep" "$G --game melee --fighter fox $PARTNER $NET"
want melee-partner && replay melee-partner-replay "$WORK/partner.rep"
run ssb64-partner clean "--game ssb64 --fighter mario $PARTNER $NET" "$G --game ssb64 --fighter mario $PARTNER $NET"
run melee-mutate desync "--game melee --fighter fox --rounds 1 --match-ticks 800 $NET" \
  "$G --game melee --fighter fox --rounds 1 --match-ticks 800 --mutate 650 $NET"
BRAWL="--game brawl --fighter fox --rounds 2 --stages 0,1 --match-ticks 600"
run brawl clean "$BRAWL $NET --record $WORK/brawl.rep" "$G $BRAWL $NET"
want brawl && replay brawl-replay "$WORK/brawl.rep"
run brawl-mutate desync "--game brawl --fighter fox --rounds 1 --match-ticks 800 $NET" \
  "$G --game brawl --fighter fox --rounds 1 --match-ticks 800 --mutate 650 $NET"
SM4SH="--game sm4sh --fighter fox --rounds 2 --stages 0,1 --match-ticks 600"
run sm4sh clean "$SM4SH $NET --record $WORK/sm4sh.rep" "$G $SM4SH $NET"
want sm4sh && replay sm4sh-replay "$WORK/sm4sh.rep"
run sm4sh-mutate desync "--game sm4sh --fighter fox --rounds 1 --match-ticks 800 $NET" \
  "$G --game sm4sh --fighter fox --rounds 1 --match-ticks 800 --mutate 650 $NET"
ULT="--game ultimate --fighter fox --rounds 2 --stages 0,0 --match-ticks 600"
run ultimate clean "$ULT $NET --record $WORK/ultimate.rep" "$G $ULT $NET"
want ultimate && replay ultimate-replay "$WORK/ultimate.rep"
run ultimate-mutate desync "--game ultimate --fighter fox --rounds 1 --match-ticks 800 $NET" \
  "$G --game ultimate --fighter fox --rounds 1 --match-ticks 800 --mutate 650 $NET"
# Several bodies in Brawl, Smash 4 and Ultimate (ARCHITECTURE §2.9): the Ice Climbers (Nana on the generic
# follow) against Zelda and against Squirtle (the bot's down B swaps forms), Rosalina and Luma (a companion
# body) in Smash 4 and Ultimate.
MB="--rounds 1 --stages 0 --match-ticks 900 --specials"
run brawl-multibody clean "--game brawl --fighter ice_climbers $MB $NET --record $WORK/bmb.rep" "$G --game brawl --fighter zelda $MB $NET"
want brawl-multibody && replay brawl-multibody-replay "$WORK/bmb.rep"
run ultimate-multibody clean "--game ultimate --fighter ice_climbers $MB $NET --record $WORK/umb.rep" "$G --game ultimate --fighter squirtle $MB $NET"
want ultimate-multibody && replay ultimate-multibody-replay "$WORK/umb.rep"
run ultimate-luma clean "--game ultimate --fighter rosalina $MB $NET --record $WORK/uluma.rep" "$G --game ultimate --fighter pyra $MB $NET"
want ultimate-luma && replay ultimate-luma-replay "$WORK/uluma.rep"
run sm4sh-luma clean "--game sm4sh --fighter rosalina $MB $NET --record $WORK/sluma.rep" "$G --game sm4sh --fighter mario $MB $NET"
want sm4sh-luma && replay sm4sh-luma-replay "$WORK/sluma.rep"
# M7a: a mixed match, Melee Fox (host) against Brawl Meta Knight (client) on Melee's Final Destination,
# both bots fighting (--fight) until the stock rules end it; the recording must replay clean (its
# REPLAY line counts the hits that crossed the game boundary: xhits=).
XG="--rounds 1 --match-ticks 0 --fight --timeout 600"
run xgame clean "--game melee --fighter fox $XG $NET --record $WORK/xgame.rep" "$G --game brawl --fighter metaknight $XG $NET"
want xgame && replay xgame-replay "$WORK/xgame.rep"
# M7c: grabs and projectiles across games, SSB64 Fox (host) against Melee Falco (client), both bots fighting with
# their specials too (lasers from a distance, reflectors) and grabbing; the recording must replay clean (its
# REPLAY line counts the grabs, throws and articles' hits across games: xgrabs=, xthrows=, xproj=).
run xgame-m7c clean "--game ssb64 --fighter fox $XG --specials $NET --record $WORK/xgame7c.rep" "$G --game melee --fighter falco $XG --specials $NET"
want xgame-m7c && replay xgame-m7c-replay "$WORK/xgame7c.rep"
[ $fails -eq 0 ] && echo "PASS" || echo "FAIL ($fails)"
exit $fails
