# Character select load latency (OPT1223 CSS-LOAD, 2026-12-23)

What a hover and a costume cycle cost on the character select, what was fixed, and what is left. The design is in FRONTEND §3.13,
"Load latency: the held picture and what is made ahead".

## How it was measured

`tools/dev/csssweep.py BIN --out DIR --cache-dir CACHE --restore SNAPSHOT PACK [--flick 4 --flicks 8 --dwell 60]` runs the app
headless (`--headless --css-demo --no-pads`, dummy audio, scratch settings) once per game. `$SM_CSS_SWEEP` steers P1 onto
mario, link, samus, kirby, fox, pikachu, ness and donkey_kong in that game's band, rests on each, then cycles its costumes. The
script reads the `$SM_CSS_LOADLOG` lines and the `$SM_STUTTER_CSV` frames. Before each game's run the cell cache pack is restored
from one snapshot, so the base and new binaries start from the same cache. That cache is warm (the player's bakes, 1548 cell
pictures, but no full portraits), and the model caches are cold for the process.

Columns: placeholder = frames the placeholder silhouette showed; image / model = median time from the pick to its picture / live
model; worst / >25 = the longest frame while the cursor moved or cycled, and how many frames took over 25 ms. "Before" is release at
5677703af (the branch point); "after" is branch CSS-LOAD.

### Hovers (90 ticks on each fighter)

| game | placeholder | image med (max) ms | model med ms | worst ms | >25 ms |
|---|---|---|---|---|---|
| SSB64 | 11 -> 0 | 0 (69) -> 0 (45) | 0 -> 0 | 21.3 -> 9.7 | 0 -> 0 |
| Melee | 51 -> 0 | 31.7 (84) -> 0 (46) | 31.7 -> 0 | 66.6 -> 17.5 | 10 -> 0 |
| Brawl | 81 -> 0 | 31.6 (121) -> 11.9 (40) | 31.3 -> 12.7 | 96.3 -> 13.3 | 11 -> 0 |
| Smash 4 | 68 -> 0 | 26.8 (74) -> 10.4 (25) | 42.9 -> 44.4 | 55.4 -> 54.5 | 8 -> 1 |
| Ultimate | 100 -> 0 | 26.1 (120) -> 10.6 (43) | 214 -> 217 | 90.5 -> 19.5 | 6 -> 0 |

### Costume flicks (60 ticks on each fighter, then X every 4 ticks, 8 times)

| game | placeholder | image med ms | model med ms | worst ms | >25 ms |
|---|---|---|---|---|---|
| SSB64 | 11 -> 0 | 0 -> 0 | 0 -> 0 | 24.9 -> 13.6 | 0 -> 0 |
| Melee | 148 -> 0 | 27.9 -> 0 | 27.9 -> 0 | 58.6 -> 18.6 | 10 -> 0 |
| Brawl | 105 -> 0 | 22.8 -> 0 | 15.4 -> 0 | 90.5 -> 18.1 | 11 -> 0 |
| Smash 4 | 213 -> 0 | 26.3 -> 10.4 | 47.3 -> 45.5 | 53.8 -> 54.8 (19.7 in a rerun) | 11 -> 1 |
| Ultimate | 355 -> 0 | 26.1 -> 9.7 | 73.2 -> 0 | 85.5 -> 14.8 | 9 -> 0 |

The first frames of every run take 70-95 ms in both binaries: the select screen's own start (the cell pack read, shaders), not a hover.

A frame-by-frame capture of a fast flick (Melee Link, X every 4 ticks, ticks 90-122): before, the placeholder shows on the
first frame of four of the five new costumes and each picture comes a frame late. After, every costume's picture shows on the
frame the button was pressed.

## What it was

- **The first composite of a hover, on the render thread: 15-45 ms.** bakedart's `entry_work` built a full portrait together with its
  cell picture (the `bakeport_popout` pass on the CPU and three layer uploads) and the relit still, even when the cell cache already
  had the cell. That was the main hitch in every game, both on a hover and on a costume cycle. It now composites the cell only when a
  cell is shown and stale, and the relit still reuses the uploaded layers: a full portrait takes 1.6-6.2 ms.
- **The placeholder flash.** A pick whose still was not yet made drew the placeholder until it was (`body_art` failed on WAIT).
  The box now holds what it showed (FRONTEND §3.13).
- **Nothing was made ahead.** Only the hovered costume's portrait and model were asked for. Now the neighbouring costumes, the
  cursor's nearest cells and the model's next costume are made ahead (see FRONTEND).
- **The cell cache pack was wiped at quit (bug).** `cache_flush` at shutdown did not wait for a saver thread still writing the pack.
  The saver then wrote from the freed pack, so the next run read a broken or nearly empty pack (seen here as 1527 -> 21 pictures)
  and composited every portrait again. That made the next session's select screen slow everywhere. Fixed: the shutdown joins the
  saver.

### Why the Ultimate side felt faster

It was not faster in the sweeps: before, its worst hover frame was 90 ms, like Brawl's. What differs is where the model loads.
SSB64 and Melee load a hovered fighter's model synchronously on the render thread (`fighter()`, `melee_fighter()`): 3.4 ms on
average and 7.4 ms at most when the files are warm, 35-70 ms the first time in a session. Brawl, Smash 4 and Ultimate import on
worker threads. Ultimate's import takes 150-350 ms, so its still shows for that long and moving across Ultimate's band never
triggers a model on the render thread. On SSB64 and Melee every cell the cursor touched could cost a sync load in the cursor's
path. After the fixes, a hover moves at 10-20 ms worst in every game except the Smash 4 case below.

## What is left (not fixed)

1. **Smash 4: the first live frame of a new costume takes 30-50 ms on the render thread** (`seq_scene` in model_hook_draw; one or
   two per sweep). It is not the motion resolve (timed separately, under 4 ms). Most likely it is the first-use motion decode
   (`sm4sh_own_motion` -> `sm4sh_motion_clip` reads and decodes the motion packs on the render thread for a motion the import did not
   decode) or the first draw's texture and pipeline work. A fix would decode the select screen's motions (wait and the three taunts)
   in the import job, as Ultimate's job warms `kUltMenuMotions`, or move `sm4sh_motion_clip` to a worker task. About a day with
   the A/B.
2. **SSB64 and Melee model loads are synchronous on the render thread** (`fighter()`, `melee_fighter()`; 3-7 ms warm, 35-70 ms
   cold, under `importer_try_lock`). The still covers the wait, so it is no longer seen as a flash, but a cold first session still
   hitches. A fix would move them into an import job like Brawl's (`SK_*` job type, upload in `done`). Those games' loaders share
   ROM and disc state under their domain locks already, so it is mostly plumbing. About a day, plus the models suite.
3. **Ultimate's model import: 150-350 ms from hover to live model** (worker time 50-110 ms; the rest is queueing behind other
   imports). The still shows meanwhile, and the next costume is now made ahead. Making it shorter would mean a smaller menu import
   (the mesh and the wait motion first, the taunts later) or more importer threads for one domain, which the importer does not
   allow (one task per game at a time).
4. **`bga_upload` "no room in the frame's uploads"**: on a busy frame (several boxes compositing at once) a composite is deferred to
   the next frame. Harmless now that the box holds its picture; logged under `$SM_CSS_LOADLOG`.
5. **The cell part of a composite is still CPU work** (`bakeport_popout`, 10-30 ms for a cell that is not in the cell cache). It only
   runs for a cell shown stale (a new bake, a framing change). Moving it onto the bake workers would take it off the render thread.

## CSS-LOAD2 (2026-12-23): SSB64/Melee imports on a worker, Smash 4's effects lock, a press before the model

Measured with `tools/dev/csssweep.py` on the same restored cell cache snapshot. Base (release d3777ca21) and new ran back to back
per game on a loaded machine (load 7-13, other agents' suites running), so the timings are noisy within a few ms. "Sweep" counts
every frame from the first hover. "Render-thread loads" are the synchronous SSB64/Melee loads; "slow live" is the slowest
live-panel frame over 4 ms.

Hover (90-tick dwell per fighter):

| game | model med / p90 ms (base -> new) | sweep worst ms | frames > 16.7 ms | > 25 ms | render-thread loads | slow live max ms |
|---|---|---|---|---|---|---|
| SSB64 | 0 / 25.6 -> 7.3 / 18.3 | 16.6 -> 12.3 | 0 -> 0 | 0 -> 0 | 15 (45.5 ms) -> 0 | 42.5 -> 30.8 |
| Melee | 0 / 27.6 -> 11.4 / 20.1 | 19.0 -> 16.2 | 3 -> 0 | 0 -> 0 | 18 (90.0 ms) -> 0 | 38.0 -> 28.9 |
| Brawl | 13.8 / 22.4 -> 11.9 / 25.2 | 19.3 -> 16.1 | 3 -> 0 | 0 -> 0 | - | 4.7 -> 7.0 |
| Smash 4 | 27.7 / 96.6 -> 45.2 / 99.0 | 45.3 -> 17.3 | 4 -> 2 | 2 -> 0 | - | 54.1 -> 8.7 |
| Ultimate | 247 / 385 -> 287 / 405 | 28.3 -> 29.4 | 9 -> 12 | 1 -> 1 | - | 20.9 -> 21.1 |

Flick (60-tick dwell, then 8 costume changes 4 ticks apart):

| game | sweep worst ms | frames > 16.7 ms | > 25 ms | render-thread loads | slow live max ms |
|---|---|---|---|---|---|
| SSB64 | 14.9 -> 13.1 | 0 -> 0 | 0 -> 0 | 39 (78.7 ms) -> 0 | 39.3 -> 32.1 |
| Melee | 20.4 -> 16.6 | 3 -> 0 | 0 -> 0 | 48 (221.8 ms) -> 0 | 38.9 -> 30.6 |
| Brawl | 36.3 -> 14.5 | 9 -> 0 | 2 -> 0 | - | 4.5 -> 4.8 |
| Smash 4 | 56.4 -> 20.8 | 9 -> 2 | 6 -> 0 | - | 50.9 -> 8.4 |
| Ultimate | 33.5 -> 35.3 | 11 -> 17 | 1 -> 1 | - | 21.2 -> 22.6 |

SSB64/Melee "model med" was 0 before because the load ran in the same frame as the hover, as a hitch. Now it is one or two frames
of the still while the worker imports (1.4-2.7 ms) and the textures upload in chunks (2.7-5.2 ms in all). Brawl's code is
unchanged, and its lower numbers are within this machine's noise or come from less render-thread work in the other games' bands. Ultimate is unchanged. Its slow frames are composites ("no room in the frame's
uploads", item 4 above) and a 24-29 ms render on a busy frame, not loads.

Smash 4's 30-50 ms first live frame (item 1 above) was the effects, not the motions: `vicfx_sm4sh` took `sm_lock(SM_GAME_SM4SH)` on
the render thread and waited 30-40 ms for a running importer job. The bank read itself is 0.2-2.5 ms, layer creation 6.5 ms. Taking
the lock only on a fighter's first frame was tried and is worse: the backend's later reads (an effect started mid-motion) then
block. So the lock is tried on every frame (`vicfx.c` hook_draw), and a frame without it skips the effects and catches up.
Specialised shader programs were ruled out (`SM_MESH_UBER=1` makes no difference).

Still left:

1. **The session's first live frame of a game: 28-32 ms on SSB64/Melee** (effects 30 ms, the game's effects pass created at its first
   fighter). Once per game per session. A fix would create the effects pass on a worker or at the select screen's entry.
2. **Smash 4 effects layer creation: 6.5-8.7 ms** on the render thread per new costume.
3. **Ultimate's import: 250-400 ms hover to live model** (item 3 above). Unchanged.
