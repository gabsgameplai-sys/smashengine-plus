#!/bin/sh
# menu_e2e.sh — PLAY LAN from the app's menus on loopback (research/ui/netplay_hosting_plan.md phase 2): the app,
# headless (--screenshot with --shell-nav: the shell driven a step at a time, `wait:MS` runs the room), against smpeers.
#
#   host     the app hosts from PLAY LAN > HOST A ROOM (a room of three on its own UDP port); an smpeer joins by the
#            address alone; the host presses START NOW on the room screen with two players in: both reach the select
#            screen (the smpeer's PLAYING line, stream 1 of 2), then the host kicks it (CLOSED the host removed you).
#            Before the start the host sets INPUT DELAY to 3 frames on the room screen: both play 3 (DELAY 3 fixed).
#   links    the app hosts a room of four (automatic input delay); two smpeers join by address. Before the start the room
#            screen lists the link between the two joiners, through the host and direct (their probes: LINKS p2-p3 ... direct
#            N ms in the app's log); the host starts the room: all three agree on the automatic delay (DELAY N auto).
#   join     an smpeer hosts a room with a password (--host-room); the app joins it from JOIN A ROOM by address and
#            password: the smpeer's PLAYING line (stream 0 of 2) and the app's own (stream 1 of 2).
#   refuse   the app joins the same kind of room with the wrong password: it says so (netplay: ... wrong room password).
#   noreply  the app joins an address nobody listens on: after 5 s it says so (netplay: no reply from ...).
# Every run's pictures (the room screens) are kept under the work folder with KEEP=1.
#
# usage: engine/frontend/tools/menu_e2e.sh [BUILD_DIR]     (SSB64 content only: $SSB64_ROM or --rom's default)
#   ONLY=host,join  KEEP=1
set -u
BUILD=${1:-build-fe}
APP="$BUILD/smashengine"
PEER="$BUILD/smpeer"
mkdir -p /tmp/smashengine
WORK=$(mktemp -d /tmp/smashengine/menu_e2e.XXXXXX)
PIDS=
cleanup() {
  for p in $PIDS; do kill "$p" 2>/dev/null; done
  if [ -n "${KEEP:-}" ]; then echo "kept $WORK"; else rm -rf "$WORK"; fi
}
trap cleanup EXIT
: >"$WORK/library.txt"
export SDL_AUDIO_DRIVER=dummy SDL_JOYSTICK_HIDAPI=0
PORT=$((41000 + $$ % 18000))   # (well clear of 26760-26762)
FAILS=0
want() {   # want NAME FILE PATTERN
  if grep -q "$3" "$2"; then echo "  ok   $1"; else echo "  FAIL $1 (no '$3' in $(basename "$2"))"; FAILS=$((FAILS + 1)); fi
}
on() { [ -z "${ONLY:-}" ] || echo ",$ONLY," | grep -q ",$1,"; }
app() {   # app NAME NAV: one headless run of the app, its own settings, library and logs
  SMASHENGINE_SETTINGS="$WORK/$1.ini" "$APP" --library "$WORK/library.txt" --log-dir "$WORK/logs" --games ssb64 --no-pads \
    --screenshot "$WORK/$1.png" --shell-screen online --shell-nav "$2" >"$WORK/$1.log" 2>&1
}
peer() { "$PEER" --games ssb64 --library "$WORK/library.txt" --idle --timeout 40 "$@"; }

if on host; then
  P=$PORT
  (   # the joiner: once the app says it hosts, by the address alone
    i=0; while ! grep -q "HOSTING on UDP" "$WORK/host.log" 2>/dev/null && [ $i -lt 900 ]; do sleep 0.1; i=$((i + 1)); done
    JP=$(sed -n 's/^HOSTING on UDP \([0-9]*\).*/\1/p' "$WORK/host.log" | head -1)
    peer --relay "127.0.0.1:$JP" --join - >"$WORK/host.p1" 2>&1
  ) &
  PIDS="$PIDS $!"
  app host "press:HOST A ROOM;press:UDP PORT;bs:8;type:$P;enter;step:MAX PLAYERS:+1;press:START HOSTING;wait:6000;step:INPUT DELAY:+1;step:INPUT DELAY:+1;step:INPUT DELAY:+1;wait:200;shot:$WORK/host_room.png;press:START NOW;wait:9000;open:room;shot:$WORK/host_playing.png;press:KICK P2;wait:3000"
  wait
  echo "e2e[host] the app hosts on UDP $(sed -n 's/^HOSTING on UDP \([0-9]*\).*/\1/p' "$WORK/host.log" | head -1)"
  want "the joiner plays (stream 1 of 2)" "$WORK/host.p1" "^PLAYING stream 1 of 2"
  want "the host started the room with two of three" "$WORK/host.log" "starting, 3 lanes, 2 streams"
  want "the kicked joiner is told" "$WORK/host.p1" "CLOSED the host removed you"
  want "the host's delay (3 frames, set on the room screen)" "$WORK/host.log" "^DELAY 3 fixed"
  want "is the joiner's" "$WORK/host.p1" "^DELAY 3 fixed"
fi

if on links; then
  P=$((PORT + 80))
  for k in 1 2; do
    (
      i=0; while ! grep -q "HOSTING on UDP" "$WORK/links.log" 2>/dev/null && [ $i -lt 900 ]; do sleep 0.1; i=$((i + 1)); done
      JP=$(sed -n 's/^HOSTING on UDP \([0-9]*\).*/\1/p' "$WORK/links.log" | head -1)
      peer --relay "127.0.0.1:$JP" --join - --timeout 25 >"$WORK/links.p$k" 2>&1
    ) &
    PIDS="$PIDS $!"
  done
  app links "press:HOST A ROOM;press:UDP PORT;bs:8;type:$P;enter;step:MAX PLAYERS:+1;step:MAX PLAYERS:+1;press:START HOSTING;wait:8000;shot:$WORK/links_room.png;press:START NOW;wait:9000"
  wait
  echo "e2e[links] a room of three: $(grep -h '^LINKS p2-p3' "$WORK/links.log" | tail -1)"
  want "the joiners' direct link was measured" "$WORK/links.log" "^LINKS p2-p3 via host [0-9]* ms direct [0-9]* ms"
  D=$(sed -n 's/^DELAY \([0-9]*\) auto.*/\1/p' "$WORK/links.log" | head -1)
  echo "  the host's automatic delay: ${D:-none}"
  want "the host's delay is automatic" "$WORK/links.log" "^DELAY [0-9]* auto"
  want "the first joiner's is the same" "$WORK/links.p1" "^DELAY ${D:-x} auto"
  want "and the second's" "$WORK/links.p2" "^DELAY ${D:-x} auto"
fi

if on join; then
  P=$((PORT + 20))
  peer --host-room $P --password monday >"$WORK/join.p0" 2>&1 &
  PP=$!
  PIDS="$PIDS $PP"
  app join "press:JOIN A ROOM;press:HOST ADDRESS (HOST[:PORT]);type:127.0.0.1:$P;enter;press:PASSWORD (IF THE ROOM HAS ONE);type:monday;enter;press:JOIN;wait:9000;open:room;shot:$WORK/join_room.png"
  kill $PP 2>/dev/null; wait $PP 2>/dev/null   # (the idle host would wait out its timeout)
  echo "e2e[join] the app joins 127.0.0.1:$P"
  want "the host plays (stream 0 of 2)" "$WORK/join.p0" "^PLAYING stream 0 of 2"
  want "the app plays (stream 1 of 2)" "$WORK/join.log" "^PLAYING stream 1 of 2"
fi

if on refuse; then
  P=$((PORT + 40))
  peer --host-room $P --password monday --timeout 15 >"$WORK/refuse.p0" 2>&1 &
  PP=$!
  PIDS="$PIDS $PP"
  app refuse "press:JOIN A ROOM;press:HOST ADDRESS (HOST[:PORT]);type:127.0.0.1:$P;enter;press:PASSWORD (IF THE ROOM HAS ONE);type:tuesday;enter;press:JOIN;wait:3000"
  kill $PP 2>/dev/null; wait $PP 2>/dev/null
  echo "e2e[refuse] the wrong password"
  want "the app says why" "$WORK/refuse.log" "refused: wrong room password"
fi

if on noreply; then
  app noreply "press:JOIN A ROOM;press:HOST ADDRESS (HOST[:PORT]);type:127.0.0.1:$((PORT + 60));enter;press:JOIN;wait:6500"
  echo "e2e[noreply] nobody at the address"
  want "the app says so after 5 s" "$WORK/noreply.log" "no reply from 127.0.0.1:$((PORT + 60)) after 5 s"
fi

if [ $FAILS -eq 0 ]; then echo "menu_e2e: PASS"; else echo "menu_e2e: FAIL ($FAILS)"; fi
[ $FAILS -eq 0 ]
