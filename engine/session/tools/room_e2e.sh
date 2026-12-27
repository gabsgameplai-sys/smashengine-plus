#!/bin/sh
# room_e2e.sh — two sessionpeers in a room one of them hosts (sessionpeer --host-room: the embedded room server,
# hostrelay.h, the same one the app runs) on loopback, with the mock sim (FRONTEND §3.8 M3):
#   1. normal mode: CREATE/JOIN/START, handshake, a rollback session with the room's log retention on; both peers
#      must finish at the same confirmed checksum with the latch clear, and the host's recording must replay clean;
#   2. the negative control: one peer runs a nondeterministic sim and both must report the desync.
# (engine/frontend/tools/room_e2e.sh is the frontend's: smpeers with the real session in rooms of two to four.)
#
# usage: engine/session/tools/room_e2e.sh [BUILD_DIR] [TICKS]
set -u
BUILD=${1:-build}
TICKS=${2:-900}
PEER="$BUILD/sessionpeer"
WORK=$(mktemp -d "${TMPDIR:-/tmp}/sm_session_room_e2e.XXXXXX")
cleanup() { rm -rf "$WORK"; }
trap cleanup EXIT INT TERM

[ -x "$PEER" ] || { echo "no $PEER: cmake --build $BUILD --target sessionpeer"; exit 1; }
PORT=$((40000 + $$ % 20000))

fails=0
# run NAME HOST_ARGS JOIN_ARGS EXPECT(clean|desync)
run() {
  name=$1; hargs=$2; jargs=$3; expect=$4
  rm -f "$WORK/code"
  # shellcheck disable=SC2086
  "$PEER" --host-room "$PORT" --slots 2 --wait 2 --code-file "$WORK/code" --ticks "$TICKS" $hargs >"$WORK/$name.host" 2>&1 &
  hp=$!
  i=0; while [ ! -s "$WORK/code" ] && [ $i -lt 100 ]; do sleep 0.1; i=$((i+1)); done
  code=$(cat "$WORK/code" 2>/dev/null)
  jport=$(sed -n 's/^HOSTING on UDP \([0-9]*\).*/\1/p' "$WORK/$name.host" | head -1)   # (a taken port moves to the next free one)
  # shellcheck disable=SC2086
  "$PEER" --relay "127.0.0.1:${jport:-$PORT}" --room - --ticks "$TICKS" $jargs >"$WORK/$name.join" 2>&1
  jrc=$?
  wait $hp; hrc=$?
  hres=$(grep '^RESULT' "$WORK/$name.host"); jres=$(grep '^RESULT' "$WORK/$name.join")
  hsum=$(echo "$hres" | sed 's/.*checksum=\([0-9a-f]*\).*/\1/'); jsum=$(echo "$jres" | sed 's/.*checksum=\([0-9a-f]*\).*/\1/')
  ok=0
  if [ "$expect" = clean ]; then
    [ $hrc -eq 0 ] && [ $jrc -eq 0 ] && [ -n "$hsum" ] && [ "$hsum" = "$jsum" ] && ok=1
  else
    [ $hrc -eq 2 ] && [ $jrc -eq 2 ] && ok=1
  fi
  echo "e2e[$name] room $code on UDP ${jport:-?}"
  echo "  host: $hres"; echo "  join: $jres"
  if [ $ok -eq 1 ]; then echo "  -> ok"; else echo "  -> FAIL (host rc $hrc, join rc $jrc)"; cat "$WORK/$name.host" "$WORK/$name.join"; fails=$((fails+1)); fi
}

run normal "--record $WORK/host.rep" "" clean
if "$PEER" --replay "$WORK/host.rep" | grep -q 'status=ok'; then echo "e2e[replay] host recording replays clean -> ok"; else echo "e2e[replay] -> FAIL"; fails=$((fails+1)); fi
run mutate "" "--mutate" desync
[ $fails -eq 0 ] && echo "PASS" || echo "FAIL ($fails)"
exit $fails
