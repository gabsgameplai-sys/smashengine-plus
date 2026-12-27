# Side by side: the game's frame and ours of the same tick (tools/sidebyside.py)

One command gives `game | ours | difference` of the same trace tick, with the game's own camera:

```sh
tools/sidebyside.py --game ultimate --scenario sp_pikachu_ground --tick 778 -o qa.png
tools/sidebyside.py --game sm4sh --scenario sp_mario_n_hit --ticks 404-424 --every 4 --crop 300,200,1400,700 -o strip.png
tools/sidebyside.py --game melee --scenario hits_jab --ticks 200-212 --every 2 --offset 440,290,120,60 -o jab.png
```

Options: `--no-fx` (ours without effects, `SM_NO_FX`), `--fx-only` (ours' effect pixels alone), `--crop X,Y,W,H` (of the game's
frame), `--every N`, `--width PX` (a row's width at most, default 2880), `--offset X,Y,W,H` (where that box of the game's frame
lies in ours: the framing's error in pixels), `--own-camera` (our match camera instead of the game's), `--recapture` (run the
emulator again), `--keep` (keep ours' frames), `--keep-raw` (keep the emulator's raw capture). A batch (`--ticks`) is one row
per tick, stacked: a contact sheet.

Use it before judging any effect, prop or stage look. Do not line frames up by hand with the app's `--shot-at`,
`SM_SHOT_WORLD`, `--quit-at`, `SM_DEMO_SCRIPT` or a fitted `SM_MATCH_CAMERA`: the app's own match drifts from a recording.

## How it lines up

**Ours is the suite's own run, not an app replay.** `tools/suite.sh` runs the scenario exactly as the suite does
(`SUITE_ONLY=^name$`, `SUITE_PLAIN=1`) with the harness option `--world-feed FILE` (engine/core/sm_harness.c): after every tick
the simulator appends its World (the live prefix of `sim_save`'s bytes) and the tick's cosmetic events
(engine/core/sm_worldfeed.h). The app (`--quick` match of the scenario's fighters and stage, `--screenshot`) with
`$SM_WORLD_FEED=FILE` begins the match as usual, then replaces its World with each record in turn, hands the record's events to
its presenters (effects, sounds) and steps the effects' clock once per record; `$SM_WORLD_FEED_SHOTS` (`776-782,358`) and
`$SM_WORLD_FEED_PREFIX` name the frames. So our frame of tick N is the state the suite compares with the game's line N, and the
tool prints the suite's PASS / FAIL line for the run it drew. Both ends must be the same build (the record's head checks the
World's layout): build `build/<game>sim` and `build-fe/smashengine` from the same checkout.

**The camera is the game's.** `$SM_MATCH_CAMERA_FILE` (lines `TICK ex,ey,ez,ax,ay,az,fovy`, the `SM_MATCH_CAMERA` format) gives
the camera of each feed tick; it replaces our match camera for the capture only. Ours is drawn at the game's projection aspect
and resized to the game's frame.

| game | frames | tick of a frame | camera |
|---|---|---|---|
| ultimate | Eden `run_probe.py --headless --gpu --shots DIR --shot-ticks A-B` (each tick held while the screen is saved) | trace tick T is `shot_<T+1>.png` | draw log `EDEN_DRAWLOG_CAM=1`: the camera block of the frame whose scene clock reads T |
| sm4sh | Cemu's draw log (the probe's `shottrigger=PATH@T`): `frame_<k>.ppm` + `draws_<k>.txt` | the frame's uniforms searched for the trace's fighter and item (x, y) pairs; the longest rising run is kept | the view-projection in the vertex uniform blocks |
| melee | Dolphin `run_probe.py --frames` (each XFB copy paired with the tick whose logic drew it) | exact | the trace's `camera` (eye, interest, fov); aspect 1.2173333 into 640x480 |
| brawl | Dolphin `run_probe.py --frames` | the probe's `tick_<T+3>` is state T (`BRAWL_FRAME_LAG`) | `BRAWL_PROBE_CAM=1`'s gfCamera words (eye, target, fovy, aspect: 16:9 squeezed into 640x480) |
| ssb64 | not supported (the emulator's frames need a window) | | `tools/ssb64fx_compare.sh` draws ours alone with the trace's camera (`ssb64fxshot`) |

Smash 4: `SM_SIDEBYSIDE_HIDDEN=1` launches Cemu hidden (the draw log still records). Only the ticks the draw log holds are
matched. A scene where nothing moves (both fighters standing, an effect on the spot) places one frame only: record it in the
air or with a moving item. Cemu drops frames when the machine is loaded: a tick with no frame of its own takes the nearest one
and is labelled `game t=~N`.

**Cache.** Game frames and cameras go to `$SM_CACHE_DIR/sidebyside/<game>/<scenario>/` (`game_<T>.png`, `cam.txt`,
`meta.json`); a second call for cached ticks runs no emulator. They are pictures of the user's game: never in the repo.

## Pitfalls

- A scenario of more than two fighters: the tool passes the first two to the app (`--fighter`, `--fighter2`); the feed then
  carries entities the app has no assets for.
- The app may load characters in another order than the simulator (Pokemon Trainer brings all three Pokemon where a solo
  scenario has one): each record lists the writer's characters and the reader maps every fighter's CharId to its own.
- The app's stage / fighter names are the scenario's; a game whose names differ needs a mapping in `ours()`.
- The suite's per-scenario windows (`--to-tick`, ignored fields) do not change what is drawn: ours is the simulator's state even
  where the suite does not compare it.
- `SM_NO_HUD=1` is set for ours; the game's frames keep their HUD (crop it). `SIDEBYSIDE_HUD=1` keeps ours' HUD too.
- When an effect looks too dense or bright in a strip, count its instances first (`SM_PTCL_EMLOG=1` prints one `ptclem:` line
  per emitter started).
