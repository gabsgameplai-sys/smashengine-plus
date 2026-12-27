#!/bin/sh
# room_e2e.sh — the room's synced flow end to end (FRONTEND §3.10, §3.11): smpeers (the real FSession and
# netplay driver, scripted by bot.h) in a room the host's smpeer runs (--host-room: the embedded room server, hostrelay.h)
# on loopback, with 40 ms ± 30 ms and 5% loss.
#
# Runs (SSB64 content only, so they start fast):
#   barrier  three peers, each locking a different stage on the stage select; peer 2 holds its LOADING
#            ready frame 1.5 s longer. Every peer must start the match on the same tick (ROOM starts=),
#            on the same drawn stage, one of the three picks (ROOM stages=); every confirmed checksum
#            agrees; the slow peer's READY comes well after the others'.
#   leave    three peers; peer 2 says LEAVE ROOM in the match (--leave-at: a BYE, then the room's
#            LEAVE). The other two must retire its stream at the same tick (GONE ... at tick T), keep
#            agreeing tick for tick, and play the match out with two fighters.
#   vanish   the same, but peer 2 stops dead (no BYE, no LEAVE): the others notice the silence (the host's
#            room drops after 3 s: --drop-after 3).
# Gaps (FRONTEND §3.10 "Gaps": the pause screen, the countdown, the drop timeout):
#   freeze   two peers; peer 1's main thread stops for 3 s in the match (--freeze-at: its away thread says "still
#            here"). The host's pause screen names it busy (GAPVIEW why 1:2), peer 1 counts down on its return and the
#            host holds for it (resuming); nobody is retired and every confirmed checksum agrees.
#   blackout three peers; peer 2's network goes dead for 2.5 s in the match (--blackout-at). Every peer waits (the
#            others name it lost, why 1), counts down when the input is back, and all three agree; nobody is retired.
#   froze    two peers; peer 1 freezes 6 s in a room that drops after 3 s: the host retires it (GONE), its match ends
#            with P2 out, and peer 1 closes on its return (it was dropped).
#   hostdrop three peers in a room that drops after 30 s; peer 2 freezes 8 s and the host drops it from the pause
#            screen 2 s into the gap (--host-drop-ms): the other two retire it at the same tick and play on.
#   host     two peers; the host leaves in the match: the client's room closes (CLOSED, exit 3).
#   last     two peers; the client leaves in the match: the host's match ends (it started with two)
#            and the host plays on to the character select alone.
# Spectators and late joiners (FRONTEND §3.11):
#   spectate two players; a spectator joins about ten seconds (~600 ticks) in, catches up from a peer's
#            snapshot and watches to tick 1800: its checksum equals the host's at every tick it stepped.
#   specsrc  three players; the spectator's snapshot source (stream 1) dies mid-transfer: it asks stream 2
#            and still agrees with the host at every tick; the two players left retire stream 1.
#   speclog  two players; a spectator with --spectate-log replays the room's retained log from tick 0.
#   seat     two players in a room of three lanes; a late joiner asks for a seat in the first match, is
#            seated at the next character select and plays the second match: three players, all agreeing.
#   cpuseat  the seat with a CPU player: the host's bot sets a CPU on the third lane's port for the first match (every peer
#            computes its input), the late joiner seated there takes the port over at the next select screen.
# UI themes and the party flow (research/ui/party_flow.md):
#   themes   two players with different theme folders: the host has the fixture themes (make_samples.py --fixtures) and starts the
#            room on Sine Party; the joiner's folder (made here) lacks Grid Minimal and one Sine Party clip and
#            has another blip.wav (its voice sound) in Night Drive. Both must agree on Sine Party alone (THEMES room lines equal).
#            Nobody chooses in the stage-track popup: its timer takes the default (keep the menu music, track 0)
#            on both; a spectator joins while it is up and agrees at every tick it steps; the matches end by the
#            pause menu (no theme popup: popups=1 a match).
#
# The host's room itself (hostrelay.h, research/ui/netplay_hosting_plan.md):
#   hostroom a host's room (smpeer --host-room) with a room password; two joiners start the room
#            with it, a third joiner's wrong password is refused; in the first match a spectator joins, another
#            joiner arrives late and asks for a seat, and a player leaves; the late joiner plays the second
#            match. Everyone agrees at every tick: three players, then three again (the leaver's place taken).
#   kick     three peers; the host removes stream 2 in the match: the removed peer closes
#            (CLOSED the host removed you, exit 3), the other two retire its stream at the same tick and agree.
#   delay    three peers; the host's input delay is automatic (--delay auto), a joiner asks for 7
#            frames (a joiner's own choice is not used): all three play the same automatic delay (DELAY N auto), agree at
#            every tick, and the host logs the joiners' link through it and direct (LINKS p2-p3 via host ... direct N ms).
#   delayfix the same with the host's fixed 4 frames: DELAY 4 fixed everywhere.
#
# usage: engine/frontend/tools/room_e2e.sh [BUILD_DIR]
#   ROM=/path/smash_64.z64  NET="--latency 40 --jitter 30 --loss 5"
#   ONLY=barrier,leave  KEEP=1
set -u
BUILD=${1:-build}
ROM=${ROM:-${SSB64_ROM:-${SM_GAMEDATA_DIR:-}/smash_64.z64}}
NET=${NET:---latency 40 --jitter 30 --loss 5}
PEER="$BUILD/smpeer"
mkdir -p /tmp/smashengine
WORK=$(mktemp -d /tmp/smashengine/room_e2e.XXXXXX)
PIDS=
cleanup() {
  for p in $PIDS; do kill "$p" 2>/dev/null; done
  if [ -n "${KEEP:-}" ]; then echo "kept $WORK"; else rm -rf "$WORK"; fi
}
trap cleanup EXIT INT TERM

[ -x "$PEER" ] || { echo "no $PEER: cmake --build $BUILD --target smpeer"; exit 1; }
PORT=$((40000 + $$ % 20000))
want() { [ -z "${ONLY:-}" ] || case ",$ONLY," in *",$1,"*) true ;; *) false ;; esac; }
fails=0
G="--rom $ROM --games ssb64"
# The host's arguments, and the address its joiners dial (JPORT: the room's port, read from the host's HOSTING line, since
# a taken port moves it to the next free one).
host_args() { echo "--host-room $PORT"; }
# host_wait LOG: wait for the room code ($code: the host's only room, joined as "-" would be) and the joiners' port ($JPORT)
host_wait() {
  i=0; while [ ! -s "$WORK/code" ] && [ $i -lt 100 ]; do sleep 0.1; i=$((i+1)); done
  code=$(cat "$WORK/code" 2>/dev/null)
  JPORT=$(sed -n 's/^HOSTING on UDP \([0-9]*\).*/\1/p' "$1" | head -1)
}

# Every tick both peers confirmed must carry the same checksum.
compare_sums() {
  sort -k1,1 "$1" >"$1.s"; sort -k1,1 "$2" >"$2.s"   # (join wants lexical order)
  common=$(join "$1.s" "$2.s" | wc -l | tr -d ' ')
  bad=$(join "$1.s" "$2.s" | awk '$2 != $3' | head -1)
  if [ -n "$bad" ]; then echo "  first differing tick: $bad"; return 1; fi
  [ "$common" -gt 0 ] || return 1
  echo "  $(basename "$1") / $(basename "$2"): $common confirmed ticks compared, all equal"
}

# peers NAME N HOST_ARGS ARGS1 [ARGS2]: a room of N peers; exit codes in rc0..rc2, logs NAME.p0..p2
peers() {
  name=$1; n=$2; a0=$3; a1=$4; a2=${5:-}
  rm -f "$WORK/code"
  # shellcheck disable=SC2086
  "$PEER" $(host_args) --slots "$n" --wait "$n" --code-file "$WORK/code" $G --sums "$WORK/$name.s0" $a0 >"$WORK/$name.p0" 2>&1 &
  p0=$!
  host_wait "$WORK/$name.p0"
  # shellcheck disable=SC2086
  "$PEER" --relay "127.0.0.1:$JPORT" --join "$code" $G --sums "$WORK/$name.s1" $a1 >"$WORK/$name.p1" 2>&1 &
  p1=$!
  p2=
  if [ "$n" -ge 3 ]; then
    # shellcheck disable=SC2086
    "$PEER" --relay "127.0.0.1:$JPORT" --join "$code" $G --sums "$WORK/$name.s2" $a2 >"$WORK/$name.p2" 2>&1 &
    p2=$!
  fi
  PIDS="$p0 $p1 $p2"
  wait $p0; rc0=$?
  wait $p1; rc1=$?
  rc2=0
  [ -n "$p2" ] && { wait $p2; rc2=$?; }
  PIDS=
  echo "e2e[$name]"
  for k in 0 1 2; do
    [ -f "$WORK/$name.p$k" ] || continue
    grep -h '^READY\|^LEAVING\|^GONE\|^BYE\|^CLOSED' "$WORK/$name.p$k" | sed "s/^/  p$k: /"
    grep -h '^RESULT\|^ROOM' "$WORK/$name.p$k" | sed "s/^/  p$k: /"
  done
}

rc0=0 rc1=0 rc2=0   # (verdict prints them)
field() { grep "^ROOM starts=" "$1" | sed "s/^ROOM /ROOM  /; s/.* $2=\([^ ]*\).*/\1/"; }
verdict() { if [ "$1" -eq 1 ]; then echo "  -> ok"; else echo "  -> FAIL (rc $rc0 $rc1 $rc2)"; fails=$((fails+1)); fi; }

ROUND="--rounds 1 --match-ticks 700 $NET"

if want barrier; then
  peers barrier 3 "$ROUND --own-stage --stages 0" "$ROUND --own-stage --stages 1" "$ROUND --own-stage --stages 2 --slow-ready 1500"
  ok=1
  [ $rc0 -eq 0 ] && [ $rc1 -eq 0 ] && [ $rc2 -eq 0 ] || ok=0
  compare_sums "$WORK/barrier.s0" "$WORK/barrier.s1" || ok=0
  compare_sums "$WORK/barrier.s0" "$WORK/barrier.s2" || ok=0
  s0=$(field "$WORK/barrier.p0" starts); s1=$(field "$WORK/barrier.p1" starts); s2=$(field "$WORK/barrier.p2" starts)
  st0=$(field "$WORK/barrier.p0" stages); st1=$(field "$WORK/barrier.p1" stages); st2=$(field "$WORK/barrier.p2" stages)
  echo "  match start ticks: $s0 / $s1 / $s2; drawn stage (content index): $st0 / $st1 / $st2"
  [ -n "$s0" ] && [ "$s0" = "$s1" ] && [ "$s0" = "$s2" ] || ok=0
  [ -n "$st0" ] && [ "$st0" = "$st1" ] && [ "$st0" = "$st2" ] || ok=0
  case "$st0" in 0|1|2) ;; *) ok=0 ;; esac   # SSB64's first three stages are content indices 0..2
  r0=$(grep '^READY.*match' "$WORK/barrier.p0" | head -1 | sed 's/.* at tick \([0-9]*\)/\1/')
  r2=$(grep '^READY.*match' "$WORK/barrier.p2" | head -1 | sed 's/.* at tick \([0-9]*\)/\1/')
  echo "  ready for the match: p0 at tick ${r0:-?}, the slow p2 at ${r2:-?}"
  [ -n "$r0" ] && [ -n "$r2" ] && [ "$r2" -gt $((r0 + 40)) ] && [ "$s0" -ge "$r2" ] || ok=0
  verdict $ok
fi

# a leave in the match: peer 2 at session tick 520 (the bots reach the match around 200-350)
LROUND="--rounds 1 --match-ticks 900 $NET"
for mode in leave vanish; do
  want $mode || continue
  flag=--leave-at; [ $mode = vanish ] && flag=--vanish-at
  peers $mode 3 "$LROUND --drop-after 3" "$LROUND" "$LROUND $flag 520"
  ok=1
  [ $rc0 -eq 0 ] && [ $rc1 -eq 0 ] && [ $rc2 -eq 0 ] || ok=0
  compare_sums "$WORK/$mode.s0" "$WORK/$mode.s1" || ok=0
  g0=$(field "$WORK/$mode.p0" gone); g1=$(field "$WORK/$mode.p1" gone)
  echo "  retired: p0 $g0, p1 $g1"
  [ -n "$g0" ] && [ "$g0" = "$g1" ] || ok=0
  # the leaver's stream: the room seats the two joiners in arrival order
  ls=$(grep '^SEATED' "$WORK/$mode.p2" | sed 's/SEATED stream \([0-9]*\).*/\1/')
  bit=$(printf '%02x' $((1 << ${ls:-9})))
  case "$g0" in "$ls"@*) ;; *) ok=0 ;; esac
  grep -q "room_gone=$bit" "$WORK/$mode.p0" && grep -q "room_gone=$bit" "$WORK/$mode.p1" || ok=0
  verdict $ok
done

if want host; then
  peers host 2 "$LROUND --leave-at 520" "$LROUND"
  ok=1
  [ $rc0 -eq 0 ] && [ $rc1 -eq 3 ] || ok=0
  grep -q '^CLOSED the host left' "$WORK/host.p1" || ok=0
  verdict $ok
fi

if want last; then
  peers last 2 "--rounds 1 --match-ticks 0 $NET" "--rounds 1 --match-ticks 0 $NET --leave-at 520"
  ok=1
  [ $rc0 -eq 0 ] && [ $rc1 -eq 0 ] || ok=0
  case "$(field "$WORK/last.p0" gone)" in 1@*) ;; *) ok=0 ;; esac
  verdict $ok
fi

# --- gaps (FRONTEND §3.10 "Gaps") ------------------------------------------------------------------------
gaps() { for k in 0 1 2; do [ -f "$WORK/$1.p$k" ] && grep -h '^GAP\|^RESUME\|^AWAY back\|^FREEZE\|^BLACKOUT\|^DROP stream' "$WORK/$1.p$k" | head -12 | sed "s/^/  p$k: /"; done; }
if want freeze; then
  peers freeze 2 "$LROUND --drop-after 8" "$LROUND --freeze-at 520:3000"
  gaps freeze
  ok=1
  [ $rc0 -eq 0 ] && [ $rc1 -eq 0 ] || ok=0
  compare_sums "$WORK/freeze.s0" "$WORK/freeze.s1" || ok=0
  grep -q '^GAPVIEW waiting=1 resuming=0 who=02 why=1:2,' "$WORK/freeze.p0" || ok=0   # (busy)
  grep -q '^GAPVIEW .*resuming=1' "$WORK/freeze.p0" || ok=0                            # (the host holds for peer 1's countdown)
  grep -q '^RESUME countdown .*this machine was away' "$WORK/freeze.p1" || ok=0
  grep -q '^GONE\|^LEAVING' "$WORK/freeze.p0" "$WORK/freeze.p1" && ok=0
  verdict $ok
fi
if want blackout; then
  peers blackout 3 "$LROUND --drop-after 8" "$LROUND" "$LROUND --blackout-at 520:2500"
  gaps blackout
  ok=1
  [ $rc0 -eq 0 ] && [ $rc1 -eq 0 ] && [ $rc2 -eq 0 ] || ok=0
  compare_sums "$WORK/blackout.s0" "$WORK/blackout.s1" || ok=0
  compare_sums "$WORK/blackout.s0" "$WORK/blackout.s2" || ok=0
  ls=$(grep '^SEATED' "$WORK/blackout.p2" | sed 's/SEATED stream \([0-9]*\).*/\1/')
  grep -q "^GAPVIEW waiting=1 .*why=.*${ls:-9}:1," "$WORK/blackout.p0" || ok=0   # (lost)
  grep -q '^GAPVIEW waiting=1' "$WORK/blackout.p2" || ok=0                       # (the dark peer waits too)
  for k in 0 1 2; do grep -q '^RESUME countdown\|^GAPVIEW .*resuming=1' "$WORK/blackout.p$k" || ok=0; done
  grep -q '^GONE\|^LEAVING' "$WORK/blackout.p0" "$WORK/blackout.p1" "$WORK/blackout.p2" && ok=0
  verdict $ok
fi
if want froze; then
  peers froze 2 "--rounds 1 --match-ticks 0 $NET --drop-after 3" "--rounds 1 --match-ticks 0 $NET --freeze-at 520:6000"
  gaps froze
  ok=1
  [ $rc0 -eq 0 ] && [ $rc1 -eq 3 ] || ok=0
  case "$(field "$WORK/froze.p0" gone)" in 1@*) ;; *) ok=0 ;; esac
  grep -q '^LEAVING stream 1 (no input)\|^LEAVING stream 1 (silent)' "$WORK/froze.p0" || ok=0
  grep -q '^CLOSED this machine was dropped' "$WORK/froze.p1" || ok=0
  verdict $ok
fi
if want hostdrop; then
  peers hostdrop 3 "$LROUND --drop-after 30 --host-drop-ms 2000" "$LROUND" "$LROUND --freeze-at 520:8000"
  gaps hostdrop
  ok=1
  [ $rc0 -eq 0 ] && [ $rc1 -eq 0 ] || ok=0
  compare_sums "$WORK/hostdrop.s0" "$WORK/hostdrop.s1" || ok=0
  ls=$(grep '^SEATED' "$WORK/hostdrop.p2" | sed 's/SEATED stream \([0-9]*\).*/\1/')
  grep -q "^DROP stream ${ls:-9} by the host" "$WORK/hostdrop.p0" || ok=0
  g0=$(field "$WORK/hostdrop.p0" gone); g1=$(field "$WORK/hostdrop.p1" gone)
  echo "  retired: p0 $g0, p1 $g1"
  [ -n "$g0" ] && [ "$g0" = "$g1" ] || ok=0
  case "$g0" in "$ls"@*) ;; *) ok=0 ;; esac
  grep -q '^CLOSED this machine was dropped\|^CLOSED the host removed you' "$WORK/hostdrop.p2" || ok=0   # (its own room: removed)
  verdict $ok
fi

# --- spectators and late joiners (FRONTEND §3.11) -------------------------------------------------------

# host_up NAME N HOST_ARGS: start a host (clients to start: WAITN, default N), wait for its room code ($code)
host_up() {
  name=$1; n=$2; a0=$3
  rm -f "$WORK/code"
  # shellcheck disable=SC2086
  "$PEER" $(host_args) --slots "$n" --wait "${WAITN:-$n}" --code-file "$WORK/code" $G --sums "$WORK/$name.s0" $a0 >"$WORK/$name.p0" 2>&1 &
  p0=$!
  host_wait "$WORK/$name.p0"
}
# peer_in K NAME ARGS: another peer joins the room (logs NAME.pK, NAME.sK), its pid in pK
peer_in() {
  # shellcheck disable=SC2086
  "$PEER" --relay "127.0.0.1:$JPORT" --join "$code" $G --sums "$WORK/$2.s$1" $3 >"$WORK/$2.p$1" 2>&1 &
  eval "p$1=$!"
}
# wait_playing FILE: until the peer's session runs (its PLAYING line)
wait_playing() { i=0; while ! grep -q '^PLAYING' "$1" 2>/dev/null && [ $i -lt 300 ]; do sleep 0.1; i=$((i+1)); done; }
# wait_match FILE: until the peer is ready for its first match (its READY ... match line: the match starts at once)
wait_match() { i=0; while ! grep -q '^READY.*match' "$1" 2>/dev/null && [ $i -lt 600 ]; do sleep 0.1; i=$((i+1)); done; }
# spec_sums A B: every tick B (a spectator) stepped is in A with the same checksum, and B has no gap
spec_sums() {
  sort -n "$2" >"$2.n"   # (join wants the keys in lexical order: $1.s and $2.s are)
  sort -k1,1 "$1" >"$1.s"; sort -k1,1 "$2" >"$2.s"
  first=$(head -1 "$2.n" | cut -d' ' -f1); last=$(tail -1 "$2.n" | cut -d' ' -f1); cnt=$(wc -l <"$2.n" | tr -d ' ')
  lasta=$(sort -n "$1" | tail -1 | cut -d' ' -f1)
  within=$(awk -v l="${lasta:-0}" '$1 <= l' "$2.n" | wc -l | tr -d ' ')   # (B's ticks A had written before it stopped)
  common=$(join "$1.s" "$2.s" | wc -l | tr -d ' ')
  bad=$(join "$1.s" "$2.s" | awk '$2 != $3' | sort -n | head -1)
  echo "  spectator ticks ${first:-?}..${last:-?} ($cnt), $common of them compared with $(basename "$1"): ${bad:+first differing tick $bad}${bad:-all equal}"
  [ -n "$first" ] && [ -z "$bad" ] && [ "$cnt" -eq $((last - first + 1)) ] && [ "$common" -eq "$within" ] && [ "$common" -gt 0 ]
}
show() { for f in "$@"; do [ -f "$f" ] && grep -h '^SNAPSHOT\|^WATCHING\|^SEAT\|^SPECTATOR\|^RESULT\|^ROOM\|^GONE\|^CLOSED\|^DESYNC' "$f" | sed "s|^|  $(basename "$f"): |"; done; }

SROUND="--rounds 2 --match-ticks 900 $NET"
if want spectate; then
  host_up spectate 2 "$SROUND"; peer_in 1 spectate "$SROUND"
  wait_playing "$WORK/spectate.p0"; sleep 10   # ~600 ticks in
  peer_in 2 spectate "--until-tick 1800 $NET"
  PIDS="$p0 $p1 $p2"
  wait $p2; rc2=$?; wait $p0; rc0=$?; wait $p1; rc1=$?; PIDS=
  echo "e2e[spectate]"; show "$WORK/spectate.p2"
  ok=1
  [ $rc0 -eq 0 ] && [ $rc1 -eq 0 ] && [ $rc2 -eq 0 ] || ok=0
  compare_sums "$WORK/spectate.s0" "$WORK/spectate.s1" || ok=0
  spec_sums "$WORK/spectate.s0" "$WORK/spectate.s2" || ok=0
  wf=$(sed -n 's/^WATCHING from tick \([0-9]*\).*/\1/p' "$WORK/spectate.p2")
  echo "  watching from tick ${wf:-?}"
  [ -n "$wf" ] && [ "$wf" -gt 400 ] || ok=0
  verdict $ok
fi

if want specsrc; then
  R3="--rounds 1 --match-ticks 1500 $NET"
  host_up specsrc 3 "$R3 --drop-after 3"; peer_in 1 specsrc "$R3 --vanish-mid-snapshot"; sleep 0.3; peer_in 2 specsrc "$R3"
  wait_playing "$WORK/specsrc.p0"; sleep 6
  peer_in 3 specsrc "--until-tick 1400 $NET"
  PIDS="$p0 $p1 $p2 $p3"
  wait $p3; rc3=$?; wait $p0; rc0=$?; wait $p1; rc1=$?; wait $p2; rc2=$?; PIDS=
  echo "e2e[specsrc]"; show "$WORK/specsrc.p1" "$WORK/specsrc.p3"
  ok=1
  [ $rc0 -eq 0 ] && [ $rc2 -eq 0 ] && [ $rc3 -eq 0 ] || ok=0
  grep -q 'mid-snapshot=1' "$WORK/specsrc.p1" || ok=0
  grep -q '^SNAPSHOT source stream 1 went quiet' "$WORK/specsrc.p3" || ok=0
  grep -q 'from stream 2' "$WORK/specsrc.p3" || ok=0
  spec_sums "$WORK/specsrc.s0" "$WORK/specsrc.s3" || ok=0
  g0=$(field "$WORK/specsrc.p0" gone); g2=$(field "$WORK/specsrc.p2" gone)
  echo "  stream 1 retired: p0 $g0, p2 $g2"
  [ -n "$g0" ] && [ "$g0" = "$g2" ] || ok=0
  verdict $ok
fi

if want speclog; then
  host_up speclog 2 "$SROUND"; peer_in 1 speclog "$SROUND"
  wait_playing "$WORK/speclog.p0"; sleep 5
  peer_in 2 speclog "--spectate-log --until-tick 1500 $NET"
  PIDS="$p0 $p1 $p2"
  wait $p2; rc2=$?; wait $p0; rc0=$?; wait $p1; rc1=$?; PIDS=
  echo "e2e[speclog]"; show "$WORK/speclog.p2"
  ok=1
  [ $rc0 -eq 0 ] && [ $rc1 -eq 0 ] && [ $rc2 -eq 0 ] || ok=0
  grep -q '^WATCHING from tick 0' "$WORK/speclog.p2" || ok=0
  spec_sums "$WORK/speclog.s0" "$WORK/speclog.s2" || ok=0
  verdict $ok
fi

if want seat; then
  RS="--rounds 2 --match-ticks 700 --wait-room $NET"
  WAITN=2 host_up seat 3 "$RS"; peer_in 1 seat "$RS"
  wait_playing "$WORK/seat.p0"; sleep 7
  peer_in 2 seat "--seat $RS"
  PIDS="$p0 $p1 $p2"
  wait $p0; rc0=$?; wait $p1; rc1=$?; wait $p2; rc2=$?; PIDS=
  echo "e2e[seat]"; show "$WORK/seat.p0" "$WORK/seat.p2"
  ok=1
  [ $rc0 -eq 0 ] && [ $rc1 -eq 0 ] && [ $rc2 -eq 0 ] || ok=0
  compare_sums "$WORK/seat.s0" "$WORK/seat.s1" || ok=0
  spec_sums "$WORK/seat.s0" "$WORK/seat.s2" || ok=0
  st=$(sed -n 's/^SEATED stream 2 at tick \([0-9]*\).*/\1/p' "$WORK/seat.p2")
  a0=$(sed -n 's/^SEAT lane 2 admitted at tick \([0-9]*\).*/\1/p' "$WORK/seat.p0" | head -1)
  a1=$(sed -n 's/^SEAT lane 2 admitted at tick \([0-9]*\).*/\1/p' "$WORK/seat.p1" | head -1)
  echo "  seated at tick ${st:-?}; lane 2 admitted at ${a0:-?} (p0) / ${a1:-?} (p1)"
  [ -n "$st" ] && [ "$a0" = "$((st + 30))" ] && [ "$a1" = "$a0" ] || ok=0
  pl=$(sed -n 's/^ROOM .* players=\([^ ]*\).*/\1/p' "$WORK/seat.p0")
  echo "  players per match (host): $pl"
  [ "$pl" = "2,3" ] || ok=0
  verdict $ok
fi

if want cpuseat; then
  # CPU players (FRONTEND §3.13 "CPU players"): the host's bot makes port 3 a CPU on the first select screen (A on its
  # tag, the token on Fox); the first match is two humans and the CPU, its input computed inside every peer's tick. A
  # late joiner is seated on that lane during it, takes the port over at the next select screen (its A), and the second
  # match is three humans. Every confirmed checksum agrees, the spectating joiner's too.
  RS="--rounds 2 --match-ticks 700 --wait-room $NET"
  WAITN=2 host_up cpuseat 3 "$RS --cpus 3 --cpu-fighter fox"; peer_in 1 cpuseat "$RS"
  wait_match "$WORK/cpuseat.p0"; sleep 2   # (in the first match: a joiner seated on the select screen would take port 3 first)
  peer_in 2 cpuseat "--seat $RS"
  PIDS="$p0 $p1 $p2"
  wait $p0; rc0=$?; wait $p1; rc1=$?; wait $p2; rc2=$?; PIDS=
  echo "e2e[cpuseat]"; show "$WORK/cpuseat.p0" "$WORK/cpuseat.p2"
  ok=1
  [ $rc0 -eq 0 ] && [ $rc1 -eq 0 ] && [ $rc2 -eq 0 ] || ok=0
  compare_sums "$WORK/cpuseat.s0" "$WORK/cpuseat.s1" || ok=0
  spec_sums "$WORK/cpuseat.s0" "$WORK/cpuseat.s2" || ok=0
  pl=$(sed -n 's/^ROOM .* players=\([^ ]*\).*/\1/p' "$WORK/cpuseat.p0")
  cp=$(sed -n 's/^ROOM .* cpus=\([^ ]*\).*/\1/p' "$WORK/cpuseat.p0")
  cp1=$(sed -n 's/^ROOM .* cpus=\([^ ]*\).*/\1/p' "$WORK/cpuseat.p1")
  echo "  players per match (host): $pl; CPU ports per match (a bit each): $cp (host) / $cp1 (peer)"
  [ "$pl" = "3,3" ] && [ "$cp" = "4,0" ] && [ "$cp1" = "$cp" ] || ok=0
  verdict $ok
fi

# --- UI themes and the party flow (research/ui/party_flow.md) --------------------------------------------

# The tests' theme fixtures (tools/themes/make_samples.py --fixtures: Sine Party, Night Drive, Grid Minimal, I'm Blue,
# Pink Natural; data/themes ships only Default): the build tree's (CMake's test_themes), else generated here.
SAMPLES="$BUILD/test_themes"
if [ ! -f "$SAMPLES/sine_party/theme.toml" ] && want themes; then
  SAMPLES="$WORK/test_themes"
  python3 "$(dirname "$0")/../../../tools/themes/make_samples.py" --fixtures "$SAMPLES" >/dev/null || echo "room_e2e: the theme fixtures failed (python3, ffmpeg)"
fi
if want themes; then
  # the joiner's folder: the same song library (every theme's), Sine Party without wobble.ogg, Night Drive with another blip.wav
  # (a file its theme.toml uses), no Grid Minimal
  TB="$WORK/themes_b"
  mkdir -p "$TB"
  cp -R "$SAMPLES/sine_party" "$SAMPLES/night_drive" "$SAMPLES/songs" "$SAMPLES/songs.toml" "$TB/"
  rm -f "$TB/sine_party/wobble.ogg"
  printf 'x' >>"$TB/night_drive/blip.wav"
  RT="--rounds 2 --match-ticks 500 --popup-pick -1 --track-popup $NET"
  host_up themes 2 "$RT --theme sine_party --themes $SAMPLES"; peer_in 1 themes "$RT --themes $TB"
  wait_playing "$WORK/themes.p0"; sleep 5   # the stage select's track popup is up for 12 s from ~1 s in
  peer_in 2 themes "--until-tick 1500 --track-popup --themes $SAMPLES $NET"
  PIDS="$p0 $p1 $p2"
  wait $p0; rc0=$?; wait $p1; rc1=$?; wait $p2; rc2=$?; PIDS=
  echo "e2e[themes]"
  for k in 0 1 2; do grep -h '^THEMES room\|^POPUP\|^CONTENT round' "$WORK/themes.p$k" | head -4 | sed "s/^/  p$k: /"; done
  show "$WORK/themes.p0" "$WORK/themes.p2"
  ok=1
  [ $rc0 -eq 0 ] && [ $rc1 -eq 0 ] && [ $rc2 -eq 0 ] || ok=0
  compare_sums "$WORK/themes.s0" "$WORK/themes.s1" || ok=0
  spec_sums "$WORK/themes.s0" "$WORK/themes.s2" || ok=0
  r0=$(grep -h '^THEMES room' "$WORK/themes.p0"); r1=$(grep -h '^THEMES room' "$WORK/themes.p1")
  [ -n "$r0" ] && [ "$r0" = "$r1" ] || ok=0
  case "$r0" in "THEMES room 1:SINE PARTY/"*) ;; *) ok=0 ;; esac
  grep -q "theme NIGHT DRIVE left out" "$WORK/themes.p0" || ok=0
  t0=$(sed -n 's/^ROOM .* tracks=\([^ ]*\).*/\1/p' "$WORK/themes.p0"); t1=$(sed -n 's/^ROOM .* tracks=\([^ ]*\).*/\1/p' "$WORK/themes.p1")
  pp=$(sed -n 's/^ROOM .* popups=\([^ ]*\).*/\1/p' "$WORK/themes.p0")
  echo "  tracks per match: $t0 / $t1 (0: the menu music, the timer's default); popups seen by the host: $pp"
  [ "$t0" = "0,0" ] && [ "$t1" = "0,0" ] && [ "$pp" = "2" ] || ok=0
  grep -q '^POPUP' "$WORK/themes.p2" || ok=0   # the spectator's view had the popup up
  verdict $ok
fi

if want delayfix; then
  DR="--rounds 1 --match-ticks 500 $NET"
  peers delayfix 3 "$DR --delay 4" "$DR --delay 7" "$DR"
  ok=1
  [ $rc0 -eq 0 ] && [ $rc1 -eq 0 ] && [ $rc2 -eq 0 ] || ok=0
  for k in 0 1 2; do grep -h '^DELAY' "$WORK/delayfix.p$k" | sed "s/^/  p$k: /"; grep -q '^DELAY 4 fixed' "$WORK/delayfix.p$k" || ok=0; done
  compare_sums "$WORK/delayfix.s0" "$WORK/delayfix.s1" || ok=0
  compare_sums "$WORK/delayfix.s0" "$WORK/delayfix.s2" || ok=0
  verdict $ok
fi

# --- the host's room itself (hostrelay.h) --------------------------------------------------------------------

if want hostroom; then
  RH="--rounds 2 --match-ticks 700 --wait-room $NET"
  PW="--password tuesday"
  WAITN=3 host_up hostroom 4 "$RH $PW"
  peer_in 1 hostroom "$RH $PW"; sleep 0.3; peer_in 2 hostroom "$RH $PW --leave-at 400"
  # a wrong password is refused, saying so
  "$PEER" --relay "127.0.0.1:$JPORT" --join "$code" $G --password monday --timeout 20 >"$WORK/hostroom.bad" 2>&1; rcb=$?
  wait_match "$WORK/hostroom.p0"; sleep 1
  peer_in 3 hostroom "--until-tick 1500 $NET $PW"            # a spectator
  sleep 1
  peer_in 4 hostroom "--seat $RH $PW"                         # a late joiner: seated at the next select screen
  PIDS="$p0 $p1 $p2 $p3 $p4"
  wait $p0; rc0=$?; wait $p1; rc1=$?; wait $p2; rc2=$?; wait $p3; rc3=$?; wait $p4; rc4=$?; PIDS=
  echo "e2e[hostroom] room $code on UDP $JPORT"
  grep -h '^HOSTING' "$WORK/hostroom.p0" | sed 's/^/  p0: /'
  show "$WORK/hostroom.p0" "$WORK/hostroom.p2" "$WORK/hostroom.p3" "$WORK/hostroom.p4"
  grep -h 'refused' "$WORK/hostroom.bad" | head -1 | sed 's/^/  wrong password: /'
  ok=1
  [ $rc0 -eq 0 ] && [ $rc1 -eq 0 ] && [ $rc2 -eq 0 ] && [ $rc3 -eq 0 ] && [ $rc4 -eq 0 ] || ok=0
  [ $rcb -ne 0 ] && grep -q 'wrong room password' "$WORK/hostroom.bad" || ok=0
  compare_sums "$WORK/hostroom.s0" "$WORK/hostroom.s1" || ok=0
  spec_sums "$WORK/hostroom.s0" "$WORK/hostroom.s3" || ok=0
  spec_sums "$WORK/hostroom.s0" "$WORK/hostroom.s4" || ok=0
  g0=$(field "$WORK/hostroom.p0" gone); g1=$(field "$WORK/hostroom.p1" gone)
  echo "  retired: p0 $g0, p1 $g1"
  [ -n "$g0" ] && [ "$g0" = "$g1" ] || ok=0
  grep -q '^SEATED stream' "$WORK/hostroom.p4" || ok=0
  pl=$(sed -n 's/^ROOM .* players=\([^ ]*\).*/\1/p' "$WORK/hostroom.p0")
  echo "  players per match (host): $pl"
  [ "$pl" = "3,3" ] || ok=0
  verdict $ok
fi

if want kick; then
  KR="--rounds 1 --match-ticks 900 $NET"
  peers kick 3 "$KR --kick-at 520:2" "$KR" "$KR"
  ok=1
  # (the room seats the two joiners in arrival order: which of them holds stream 2)
  if grep -q '^SEATED stream 2' "$WORK/kick.p1"; then kk=1 ko=2 rck=$rc1 rco=$rc2; else kk=2 ko=1 rck=$rc2 rco=$rc1; fi
  grep -h '^KICK' "$WORK/kick.p0" | sed 's/^/  p0: /'
  grep -h '^CLOSED' "$WORK/kick.p$kk" | sed "s/^/  p$kk: /"
  [ $rc0 -eq 0 ] && [ $rco -eq 0 ] && [ $rck -eq 3 ] || ok=0
  grep -q '^KICK slot 2 at tick [0-9]*: done' "$WORK/kick.p0" || ok=0
  grep -q '^CLOSED the host removed you' "$WORK/kick.p$kk" || ok=0
  compare_sums "$WORK/kick.s0" "$WORK/kick.s$ko" || ok=0
  g0=$(field "$WORK/kick.p0" gone); g1=$(field "$WORK/kick.p$ko" gone)
  echo "  retired: p0 $g0, p$ko $g1"
  [ -n "$g0" ] && [ "$g0" = "$g1" ] || ok=0
  case "$g0" in 2@*) ;; *) ok=0 ;; esac
  verdict $ok
fi
if want delay; then
  DR="--rounds 1 --match-ticks 500 $NET"
  peers delay 3 "$DR --delay auto" "$DR --delay 7" "$DR"
  ok=1
  [ $rc0 -eq 0 ] && [ $rc1 -eq 0 ] && [ $rc2 -eq 0 ] || ok=0
  d0=$(sed -n 's/^DELAY \([0-9]*\) auto.*/\1/p' "$WORK/delay.p0" | head -1)
  for k in 0 1 2; do grep -h '^DELAY' "$WORK/delay.p$k" | sed "s/^/  p$k: /"; grep -q "^DELAY ${d0:-x} auto" "$WORK/delay.p$k" || ok=0; done
  grep -h '^LINKS p2-p3' "$WORK/delay.p0" | tail -1 | sed 's/^/  p0: /'
  grep -q '^LINKS p2-p3 via host [0-9]* ms direct [0-9]* ms' "$WORK/delay.p0" || ok=0
  compare_sums "$WORK/delay.s0" "$WORK/delay.s1" || ok=0
  compare_sums "$WORK/delay.s0" "$WORK/delay.s2" || ok=0
  verdict $ok
fi

echo "room e2e: $fails failed"
[ $fails -eq 0 ]

