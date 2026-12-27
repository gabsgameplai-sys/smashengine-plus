# The game at real time on a slow machine: ticks decoupled from drawn frames (2026-12-23)

Task RENDER-DECOUPLE (wave OPT1223). Before this change the app ran one tick per drawn frame
whenever the display paced it. So a machine that couldn't draw 60 frames a second played the game
in slow motion: the low-end laptop's 70 s Smash 4 four-player match took 557 s. The sim always
runs 60 ticks a second of game time. Now the wall clock decides how many ticks run, and a slow
machine draws fewer of them. Nothing in the sim changed: the checksums match the release build,
and there is no NETPLAY_BUILD_ID bump.

## What depended on one tick per frame

- **Display pacing** (main.c, `app_iterate`). When vsync really blocks (the frame interval's EMA
  is over 0.7 of a refresh), the loop ran exactly one tick per frame. That was correct only while
  every frame fit in a refresh. It is now **refresh counting**: the frame's interval, in
  refreshes, is added to a phase (`vphase`, started at 0.5 so the jitter around a whole refresh
  doesn't round the wrong way), and one tick runs for each whole refresh (each `vdiv`-th refresh
  on a 120/144 Hz display). The cap is `MAX_TICKS_PER_FRAME` (8). On a frame of 2.0 refreshes
  two ticks run, and on 3.0 three. A frame that fits in a refresh still runs exactly one tick at
  the same phase as before, so the input-to-picture path of §3.9 is unchanged on a fast machine.
- **Timer pacing** already ran an accumulator. Its catch-up cap stays 8 locally. In **netplay**
  it is now 30 ticks a frame, with a 500 ms frame cap (it was 8 and 250 ms). A rollback peer that
  stops ticking for a slow frame falls behind the room's clock, and the time sync then holds
  everyone else back (below).
- **Captures stay one tick per frame**: `--ticks`, `--screenshot`, `--shot-at`, the drawlog
  (`drawlog_live_on`) and `$SM_SHOT_WORLD_TICK` count one refresh per frame, whatever the wall
  clock does. Their output is byte-identical to before. A run that saves pictures also keeps the
  frame rate at 60 (`G.capture`) and level 0 of the quality ladder, as before.
- **The stutter log** (stutter.c) expected one tick per frame. A frame of two ticks was a
  "double tick" and a frame over 1.5 refreshes was a hitch. It is now told the frame-rate divider
  (`stutter_frame_div`): the hitch threshold is 1.5 frames of the divider's length, and the judder
  check expects `div` ticks a frame.
- **Input** (below): a press shorter than a frame could fall between two polls.
- **Interpolation**: not added. With refresh counting every drawn frame is a whole tick, so there
  is no fraction to interpolate. `--interpolate 1` with timer pacing works as before. The
  divider's frames are at a fixed 2 or 3 refreshes, so motion stays even without it.
- **Audio** follows game time (its mixer is fed per tick), so it plays at the right speed now. It
  played slowed down before (the 557 s match's sounds came out at a quarter of the speed with
  underruns). The divider's sleep (below) is an `audioown` away section, so the device thread
  mixes during it: 0 underruns at 20 fps against 56 without it.

## The frame rate: governor step and setting

`PerfKnobs.frame_div` (perfgov.c) is 1, 2 or 3, which means draw every tick (60 fps), every 2nd
(30) or every 3rd (20).

- **The governor's last steps.** Below level 6 of the quality ladder (the scene at 50%, shadows
  and bloom off), the next step down is the divider. When the GPU is the limit at p75 and no level
  is left, it goes 60 to 30, then 30 to 20. A CPU-bound frame, where the GPU knobs gain nothing
  and the ladder doesn't step, also gets the divider once the main thread's median has been over
  budget for half the down window (`cpu_run`). That covers the PC's Ultimate and the laptop's
  Smash 4 1v1. With a divider of 2 or 3 the budget is 33.3 or 50 ms. The divider steps up again
  before any ladder step up, when p95 would fit with margin at the faster rate. It is learned per
  game (`perf.div.<game>`) and the next match starts on it. It is reset when the renderer changes,
  like the levels.
- **Only in a match.** The menus, the select screen and the results always draw every tick. They
  are cheap, and a menu at 20 fps feels broken.
- **How it's paced.** With vsync on, the GL swap interval becomes `div * vdiv`
  (`gfx_set_swap_interval`, a new op; the SDL_GPU backend has none and uses the sleep). The swap
  then returns every 2nd or 3rd refresh and refresh counting runs 2 or 3 ticks. Where the swap
  doesn't wait (vsync off, headless, a compositor that ignores the interval) a sleep limiter in an
  audio away section paces the frame. It waits `div/60 s` from the last frame, or
  `(div - 1 + 1/8)` refreshes when the swap is seen to wait.
- **Settings > VIDEO > FRAME RATE**: AUTO / 60 / 30 / 20 (`q.fps`). AUTO shows the current rate,
  "AUTO (30)". A pinned rate turns the divider step off. With 30 or 20 pinned, the ladder is
  judged against that rate's budget. The help line says the game always runs at full speed.
- `$SM_PERF_DIV=N` fixes the divider for a run (headless runs otherwise keep 1). Every change is
  logged: `perf: game G frame rate 60 -> 30 fps, a tick drawn every 2 (...)` and
  `pacing: frame rate 30 fps`.

Tested by `app_perfgov` (new, a synthetic frame stream through the real governor):

| case | result |
|---|---|
| GPU-bound 30 ms | level 6, then div 2 |
| GPU-bound 40 ms | div 3 |
| back to 10 ms | div 1 |
| CPU-bound 24 ms | level 0, div 2 |
| the PC's short bursts | no step |
| pin 30 | div 2 and level 0 |
| pin 60 | walks to level 6 and never divides |
| menus | div 1 |

## Inputs: polled per tick, presses latched between frames

Input is **polled per tick**: `input_poll` runs once for each tick of the frame. That is the
existing structure, and it means each tick reads the device as it is, with nothing re-used across
ticks. But a frame's ticks run back to back in a few milliseconds. On a frame of three refreshes,
a button pressed and released in the 50 ms between two frames was never seen by any of them. That
is a lost jab, shield or jump on a slow machine.

The fix (input.c) is a **press latch**. An SDL event watch, called as each event is queued,
records every non-repeat key press and gamepad button press with its time. The next `input_poll`
ORs the latched presses into its first tick's state and clears them, so the press is held for at
least that tick, and the next tick reads the device as it is. The GameCube adapter's reports are
already drained in order on its thread. `gcadapter_status_take` now ORs in every button that went
down in a report since the last take, so an 8 ms adapter press between two frames is kept too.
Buttons only: a stick flick that short isn't kept. The pad router's datagrams carry its newest
state. A latch older than 250 ms is dropped, so presses made while nothing ticks (typing in the
shell, a pause, a load) don't arrive later as a press.

Checked with the scripted virtual pad (`$SM_VPAD`, the real SDL event path, `gc_direct=0` so no
real adapter is opened). There were 20 A presses of 6 ms each, 400 ms apart, in a Melee 1v1
recorded with `--record`, counting presses in the replay's input lane:

| build | `--fps-cap` | presses seen | ticks in the run |
|---|---|---|---|
| release | 0 | 1 of 20 | 924 |
| release | 10 | 1 of 20 | 208 (slow motion) |
| this branch | 0 | 21 (20 + the menu's) | 1107 |
| this branch | 10 | 21 | 1105 (real time) |

On the release build, a 6 ms press is lost even at full frame rate in a headless run, where a
frame is shorter than a tick and most frames run no tick.

**Latency.** On the Mac, headless, Melee 1v1, `SM_LATPROBE=1` over 40 s: a synthetic input's
arrival to the return of the swap that shows it.

| case | release | this branch |
|---|---|---|
| uncapped | 9.1 ms avg | 9.0 ms avg |
| `--fps-cap 20` | 27.0 ms (max 52) | 28.0 ms (max 54) |
| divider 2 (30 fps) | | 19.1 ms (max 35) |

So per drawn frame the latency is the same: a press waits for the next frame, which is up to a
frame of the drawn rate away. On the release build that frame is also a slowed-down tick, so in
game time it is three times later. A fast machine (frames under a refresh) is unchanged: one tick
per refresh at the same phase.

## Netplay

Rollback already ran timer pacing, but with the 8-tick catch-up cap. A peer whose frames took
over 8 ticks (133 ms: the PC's first select screen, a load) ticked slower than the room's clock.
Its `ahead` grew, and the time sync held the fast peers back to wait for it: the slow peer dragged
the room. With 30 ticks a frame and a 500 ms cap, a slow peer catches up within its own frame,
the room keeps 60 ticks a second, and the slow peer just draws fewer frames.

Mac-local room, Melee, the joiner throttled with `--fps-cap`:

| joiner cap | build | host ticks / 5 s | host stalls (5 s) | `ahead` | joiner wall | sums |
|---|---|---|---|---|---|---|
| 7 fps | release | 280 | +16 | 6.38 | 47 s | identical |
| 7 fps | this branch | 300 | 0 | -0.06 | 44 s | identical |
| 4 fps | release | 160 | +138 | 6.75 | 79 s | identical |
| 4 fps | this branch | 300 | 0 | -1.50 | 47 s | identical |

**Mac (headless host on UDP 43434) and Windows PC (joiner, scheduled task, bot).** Smash 4,
through the select screen (the bot hovers 1800 ticks), a 900-tick match, quit at 4200.

The PC's display is asleep under a scheduled task, so its swap waits about 45 ms a frame: a real
slow-present case.

| run | build | host stalls (all) | `ahead` on the select screen | PC select screen | RESULT |
|---|---|---|---|---|---|
| pcb | release | 157 | about 5.7 (host about 275 ticks / 5 s) | 12.8 fps, render 26.7 ms | confirmed 4201, desync 0 |
| pca | this branch | 71 (at the loads) | about 0 (300 / 5 s) | 14.5 fps, render 17.5 ms | confirmed 4200, desync 0, 4200 sums identical |
| pcv1 | this branch + the victory-sound resume | 2 | about 0 | 14.9 fps, game speed 1.01 | confirmed 4198 (PC) / 4200 (host), desync 0 |
| pcv2 | same, second run | 44 | -0.1 to -0.5 | 14.8 fps, speed 1.01 | confirmed 4200, desync 0 |

**Mac (host) and the laptop (joiner, over Wi-Fi, 3.5 ms ping).** Same room script. "Before" is
the release build on both machines.

| run | host stalls (all) | laptop select screen | laptop match | biggest catch-up frame | sums |
|---|---|---|---|---|---|
| release | 143 | 29.3 fps, speed 0.99 | 43.3 fps, 0.98 | 8 ticks (the cap) | identical |
| this branch | 48 | 34.7 fps, speed 1.01 | 43.6 fps, 1.01 | 30 ticks | identical (4199 of the host's 4200; the laptop quit a tick early) |

The remaining stalls on this branch are at the loads, where the room waits for every peer's
assets (the `asset holds`). That is unrelated to drawing.

## Local matches, per machine

"Speed" is game time over wall time: ticks / 60 over the summed frame times, over the match's
frames with the first 120 left out (`tools/linux/benchsum.py` now prints it, with the ticks-a-frame
distribution).

**Low-end laptop** (Celeron, Intel HD Haswell GT1, Mesa 21, X11, 60 Hz; tier LOW). CPU matches,
`--quit-at 1800` (before) and 5400 (after2, long enough for the governor to reach the divider).

| match | release speed / fps | this branch speed / fps | this branch ticks a frame |
|---|---|---|---|
| Melee 1v1 | 0.97 / 58.2 | 1.00 / 58.8 | 1: 98%, 2: 2% |
| Smash 4 1v1 | 0.74 / 44.6 | 0.98 / 30.9 | 2: 89% (the divider at 30) |
| Smash 4 4P | **0.25** / 15.2 | **1.00** / 14.1 | 4+: 95% (the divider at 20, frames still about 70 ms) |
| Ultimate 1v1 | 0.44 / 26.2 | 0.78 / 17.4 | 3: 58%, 2: 37% |

The Ultimate figure includes a 21 s frame at tick 3993: a first-run Mesa shader compile of 13.5 s
(5 programs) plus 4.1 s of sim on the same frame. Locally a frame over 250 ms gives up the time it
can't catch up, as before. Without the two load hitches the match ran at 1.00. The first runs
(`--quit-at 1800`) gave the same picture with shorter matches: Smash 4 4P 1.00 at 11.8 fps,
Ultimate 1.00 at 17.4 fps.

With the divider, the laptop's sim cost per tick falls: 1.24 against 1.89 ms in the 4P match,
0.93 against 1.46 ms in the 1v1. The swap no longer stalls the sim's ticks, so they run with warm
caches back to back.

**Mac** (M-series, headless, so no real vsync: `--fps-cap 20` stands in for a slow machine).

| match | release | this branch |
|---|---|---|
| SSB64 1v1, cap 20 | 0.33 speed, 19.9 fps, 1 tick a frame | 0.99 speed, 19.6 fps, 3 ticks a frame (95%) |
| Smash 4 4P, cap 20 | 0.33 speed, 20.0 fps | 1.00 speed, 20.0 fps, 3 ticks a frame (100%) |
| Smash 4 4P, uncapped | 1.00 | 1.00 |

`SM_PERF_DIV=2` gave 29.7 fps with every frame 2 ticks, and `=3` gave 20.0 fps with every frame
3 ticks. Both had 0 audio underruns.

**Windows PC** (Radeon Pro Vega 48; tier HIGH). Under a scheduled task the PC's display is
asleep and its swap waits 35-50 ms a frame, so every game draws at 12-16 fps whatever it costs: a
slow-present case. CPU matches, windowed 1280x720, `--quit-at 2400`:

| match | release speed / fps | this branch speed / fps | this branch ticks a frame |
|---|---|---|---|
| Melee 1v1 | **0.26** / 15.9 | **1.00** / 14.5 | 3: 21%, 4+: 79% |
| Smash 4 4P | 0.24 / 14.2 | 1.00 / 13.5 | 4+: 95% |
| Ultimate 1v1 | 0.20 / 12.3 | 1.00 / 11.8 | 4+: 100% |

The governor stepped the quality ladder down twice there, from the swap's wait. That is a
measurement artifact of the asleep display, not a real GPU limit. Runs with the display awake (the
player's sessions) weren't measured here.

## The sim didn't change

- A replay recorded on the release build, replayed with this branch: every checksum matched.
  Recorded with this branch (at 20 fps, 1278 ticks over 426 frames), replayed on the release
  build: every checksum matched.
- Every room above: 0 desyncs, the peers' per-tick checksums identical.
- No sim file is touched; the change is in the frontend's loop, the governor, input and the GL
  swap interval.
- ctest in build-fe (`-LE emulator -E "padrouter|ticklock|app_rotate|app_mute"`): 570 of 570
  passed.

## The PC's select screen: CPU render time

The coordinator asked about the PC's select screen render, which WIN-NET saw at 350-850 ms
(`models_frame`) while Ultimate's victory sounds were first extracted. `SM_GPU_PROF=1`, the PC
joining the Mac's room:

- **First visit after a launch (pcb).** For ticks 0-900, render averaged 57-82 ms a frame (gpuprof
  "cpu ms: ui/css" 50-127), then about 16 ms. There were 0 new shader programs. It was the cold
  model and picture cache: the fighters' select models are imported and uploaded while the bot
  hovers, and Ultimate's victory sound extraction (ultx, a worker) was competing for the CPU. In
  pca the same screen was cheap from the start (22 then 16 ms), because the caches were warm.
- **Ultimate's victory sounds were extracted from scratch at every launch.** The extraction runs
  for minutes, a session rarely lasts that long, and a stopped extraction left nothing usable
  (`index.tsv.tmp`, deleted on the next start). So every session paid for it on the select screen
  again. Fixed in `uisound/victoryx.c`: the rows go to `index.tsv.part` with a `#done <fighter>`
  marker after each fighter. A stopped or killed run leaves the part, and the next run copies its
  rows (when the header matches), skips the fighters it finished, and logs "N fighters already
  extracted by an earlier run". Checked on the PC: pcv2 picked up 21 fighters from pcv1. The
  index reader already skipped `#` lines, so the markers are harmless.
- **The player's netjoin2.log.** The release build's 8-tick cap made the PC fall behind on its
  66-166 ms select-screen frames. The room's time sync then held the Mac, which is the "drag"
  that the 30-tick netplay cap removes. That log also ends abruptly after "victory: ultimate
  luigi" at tick about 382 (the host then stalls at tick 393 with 0 packets in): a crash or hang
  in the PC's app during the extraction. It didn't reproduce in the four PC runs here and wasn't
  investigated further.

## What's left

- **A simplified stages/effects tier.** The laptop's Smash 4 4P frames are about 70 ms with every
  knob at its cheapest, so 20 fps is the floor of what the divider can give. Real time holds, but
  the picture is 14 fps. The next step is a cheaper tier: simplified stage geometry, fewer
  particles, no ambient effects.
- First-run shader compiles (13.5 s on Mesa for Ultimate) and first-launch imports still hitch,
  and locally they lose the time over 250 ms. A shader warm-up on the loading screen would move
  them there.
- The PC crash in the player's netjoin2.log (above).
- Interpolation for the divider's frames wasn't needed (they are even), so it wasn't built.
