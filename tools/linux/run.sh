#!/usr/bin/env bash
# run.sh — runs the app on the Linux machine (copied to $SM_LINUX_DIR/run.sh there):
# on the logged-in user's X display, silent, with every file it writes kept under $SM_LINUX_DIR.
#
#   run.sh NAME [app options...]
#
# Writes $SM_LINUX_DIR/out/NAME.log (the app's output, each line prefixed with the seconds since launch),
# NAME.rss (every 0.5 s: seconds, VmRSS and VmHWM in kB, CPU jiffies so far: the app's, the X server's, and
# the machine's busy and total; then the GPU's clock (MHz, i915's gt_act_freq_mhz) and CPU 0's (kHz)) and NAME.done (the exit status). Kills the app (and
# only it) after $SM_RUN_TIMEOUT seconds (default 900).
#   - SDL_AUDIO_DRIVER=dummy: never a sound (the build has no other audio driver anyway)
#   - XDG_{DATA,CONFIG,CACHE,STATE}_HOME under $SM_LINUX_DIR/xdg: the app's settings (SDL_GetPrefPath) and
#     Mesa's shader cache stay out of the user's home; delete xdg/ to measure a cold shader cache
#   - the import cache in $SM_LINUX_DIR/cache (--cache-dir), or $SM_RUN_CACHE (a bigger disk: a full import outgrows a small one)
#   - SM_SAMPLE=1: the main thread's CPU sampled (prof/sampler.so, tools/linux/sampler.c) into NAME.samp;
#     SM_APP: another binary (the unstripped build/smashengine, for the sampler's symbols)
set -uo pipefail
D="$(cd "$(dirname "$0")" && pwd)"
cd "$D"   # (--shot-prefix out/...: relative to here)
NAME="${1:?usage: run.sh NAME [app options...]}"
shift
CACHE="${SM_RUN_CACHE:-$D/cache}"
mkdir -p "$D/out" "$D/xdg/data" "$D/xdg/config" "$D/xdg/cache" "$D/xdg/state" "$CACHE"
export DISPLAY="${DISPLAY:-:0}" XAUTHORITY="${XAUTHORITY:-$HOME/.Xauthority}"
export SDL_AUDIO_DRIVER=dummy
export XDG_DATA_HOME="$D/xdg/data" XDG_CONFIG_HOME="$D/xdg/config" XDG_CACHE_HOME="$D/xdg/cache" XDG_STATE_HOME="$D/xdg/state"
OUT="$D/out/$NAME"
rm -f "$OUT.log" "$OUT.rss" "$OUT.done" "$OUT.samp"

# Line-buffered stdout (the app's own printf lines), each line stamped with the time since launch.
stamp() { python3 -u -c '
import sys, time
t0 = time.monotonic()
for l in sys.stdin:
    sys.stdout.write("%8.3f %s" % (time.monotonic() - t0, l))'; }
APP="${SM_APP:-$D/app/smashengine}"
PRELOAD=()
[ -n "${SM_SAMPLE:-}" ] && PRELOAD=(env LD_PRELOAD="$D/prof/sampler.so" SAMPLER_OUT="$OUT.samp")
"${PRELOAD[@]}" stdbuf -oL -eL "$APP" --cache-dir "$CACHE" "$@" > >(stamp >"$OUT.log") 2>&1 &
pid=$!
XPID=$(pgrep -o -x Xorg || echo 1)
T0=$(cut -d" " -f1 /proc/uptime)
t=0
while kill -0 "$pid" 2>/dev/null; do
    { awk '/^VmRSS|^VmHWM/ {v[$1]=$2} END {printf "%s %s", v["VmRSS:"], v["VmHWM:"]}' "/proc/$pid/status"
      awk '{sub(/^.*\) /, ""); printf " %d", $12 + $13}' "/proc/$pid/stat"
      awk '{sub(/^.*\) /, ""); printf " %d", $12 + $13}' "/proc/$XPID/stat"
      awk '/^cpu / {b = $2 + $3 + $4 + $7 + $8; printf " %d %d", b, b + $5 + $6}' /proc/stat
      printf " %s %s\n" "$(cat /sys/class/drm/card0/gt_act_freq_mhz 2>/dev/null || echo 0)" \
          "$(cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq 2>/dev/null || echo 0)"
    } 2>/dev/null | sed "s/^/$(awk -v s="$T0" '{printf "%.2f", $1 - s}' /proc/uptime) /" >>"$OUT.rss"
    sleep 0.5
    t=$((t + 1))
    if [ $t -gt $((2 * ${SM_RUN_TIMEOUT:-900})) ]; then echo "run.sh: timed out, killing $pid" >>"$OUT.log"; kill "$pid"; fi
done
wait "$pid"
echo $? >"$OUT.done"
sleep 0.3   # (the stamp filter drains)
