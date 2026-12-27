# Portrait bake speed (portraitbake)

2026-12-23, optimization wave OPT1223 (BAKE-SPEED). The select screen's baked portraits
(research/ui/baked_portraits.md, `engine/frontend/tools/portraitbake.c`): where a bake's time went,
what was changed, and what is left. Every change keeps the bakes byte for byte: each one checked by
decoding every cache entry of a full bake before and after (bake_ms, the wall time stored in the
payload, masked) - 1,541 bakes, all five games, 0 differing.

## Setup

This Mac (Mac Studio, Apple M5 Max, 18 cores, 64 GB), RelWithDebInfo, every fighter and costume of the
five vanilla games in the library (1,541 bakes; no mod packs present here), into a scratch import cache
(the models' import cache shared, the `bakeport` entries fresh). The machine was shared with four other
agents' builds and suites throughout, so single numbers are within about 10-20%.

## Before

| game | bakes | cold (s) | s / bake |
| --- | --- | --- | --- |
| SSB64 | 48 | 21 | 0.44 |
| Melee | 127 | 65 | 0.51 |
| Brawl | 164 | 101 | 0.61 |
| Smash 4 | 464 | 310 | 0.67 |
| Ultimate | 738 | 540 | 0.73 |
| all | 1,541 | 1,036 (17 min) | 0.67 |

Warm (everything up to date): 17 s for the 1,541 (each entry read and its three layers inflated
only to look for baked-in effects).

Where a bake's time went (`sample`, Melee's batch, the main thread):
- ambient occlusion: about 45% - 96 directions, each a 512 x 512 RGBA32F capture read back whole
  (4 MB, the GPU drained before each read) and a single-threaded test of every pixel against it;
- the cache entry's encoding (zlib deflate of four layers): about 27%, not counted in the printed
  "baked in N ms" (bake_ms stops before it);
- a bake whose cell crop needs more pixels (bake_res_for: a tall fighter's small face) was made
  in full at 1152, then again at 1536 .. 2304: the first one thrown away (about 20% in Melee, more
  in Ultimate);
- the five layer captures at 2304 x 2304 (85 MB each read back) and their reductions, single-threaded;
- Smash 4 and Ultimate: the costume's model import (all its motions, its labels) on the main thread,
  about a third of the time there.

## What changed

1. **The per-pixel loops over the cores** (`par_for`, `--threads N`, default the logical cores): the
   layers' block reductions, SSB64's normal smoothing and the occlusion's tests. Each worker takes a
   contiguous range of pixels; every pixel's sums run in the serial order (the occlusion's directions
   in order), so the bytes don't depend on the worker count.
2. **The occlusion's maps drawn in batches of 8** into 8 targets, then read; only the depth channel is
   read (`mesh_target_read_channel`, new in mesh.h: a quarter of the bytes; coverage is depth < 0, the
   background cleared to 0 - checked equal to the full read's alpha over every map of the SSB64 and
   Melee batches with `BAKE_AO_CHECK=1`). The workers test one batch while the next is drawn.
3. **A re-bake at more pixels stops early**: the crop is known once the head and body are (before
   the occlusion), so a bake that will be redone at a larger side skips its occlusion and encoding.
   Not for a spec with `fx = true` (its effects may move the head and body: the old order).
4. **The encoding and cache write beside the next bake**: a new bake's `bakeport_write` + `sm_cache_put`
   run on a thread (up to four queued) while the next job draws; its progress line and summary row
   are printed when it is done, in job order. Only when nothing reads the bake afterwards (no `--dump`,
   `--sheets`, `--measure`, `--popout-*`).
5. **Models import on the importer** (`--import-threads N`, default 2; 0 the old on-the-spot imports):
   Brawl's, Smash 4's and Ultimate's, the next costume's asked for (`models_bake_prefetch`, new in
   models.h) as soon as this one's model is in. Two waits were needed for the bakes to stay the same
   with imports in the background: the objects a motion shows (Olimar's whistle) before the spec's
   props are placed (their places are in the body's measured height, which those objects are in), and
   a group's other bodies' objects (`models_bake_props_ready` now includes them: Pyra's Mythra).
6. **`--jobs N`**: the batch split over N processes of the tool (every Nth fighter each; a fighter's
   costumes together, its model loaded once; `--summary` joined). Default 4 for a whole roster
   (`--all` or `--fighters all`), 1 otherwise, and always 1 for `--theme-props`, `--relative`,
   `--motions` and the sheets' outputs. Each process holds up to about 4 GB at its peak (Ultimate).
7. **The up-to-date check reads the header alone** (`bakeport_read_head`): the regions are before the
   layers, so finding a bake with its effects baked in no longer inflates the layers.

## After

| game | bakes | one process (s) | s / bake |
| --- | --- | --- | --- |
| SSB64 | 48 | 4.9 | 0.10 |
| Melee | 127 | 18 | 0.14 |
| Brawl | 164 | 26 | 0.16 |
| Smash 4 | 464 | 81 (importer off) | 0.17 |
| Ultimate | 738 | 172 (importer off) | 0.23 |

Every game in one run (`--all`, everything changed above):

| run | time | s / bake | vs before |
| --- | --- | --- | --- |
| before (sum of the per-game runs) | 1,036 s | 0.67 | 1x |
| one process (`--jobs 1`) | 255 .. 281 s | 0.17 | 3.9x |
| `--jobs 3` | 98 .. 110 s | 0.064 | 10.6x |
| the default (`--all`: four processes) | 85 s | 0.055 | 12x |
| Smash 4 alone, `--jobs 3` / `--jobs 5` | 47 s / 31 s | 0.10 / 0.067 | 6.6x / 10x |

Warm (all up to date): 17 s -> 0.4 s.

With every pixel loop threaded, a process's main thread is the GL context's: draws, reads back and
model uploads, which is why more processes still scale (each its own context). The default of four
is for memory (four Ultimate processes peak near 16 GB), not for the GPU.

## Left

- **The big captures' read back.** The five 2304 x 2304 RGBA32F layer captures read back 85 MB each.
  NORMAL and SPECULAR need three channels and the coverage, REGION one and the coverage. A coverage
  shared between passes (the same geometry: POSITION's depth < 0) would let REGION read one channel
  and the others three, about half the bytes; needs a check that the passes' coverages agree on every
  pixel (translucent draws write the data layers where alpha >= 0.5, so they should).
- **Asynchronous reads** (a pixel buffer per capture, read a frame later) would let the GPU draw the
  next layer while the last is copied; mesh_target_read_start exists for the SDL_GPU backend, GL reads
  at the poll. About 10-15% of a process's main thread now.
- **Model uploads** on the main thread (`models_pump`, Ultimate about 8%): inherent to one GL context;
  `--jobs` covers it.
- The bake at 1152 that a tall fighter's crop throws away still costs its five captures and fit
  (about a third of a bake): the crop could be estimated from the fit's bounds and a coarse head pass
  before the full captures, but the head comes from the full-resolution regions, so an estimate could
  pick a different side than today's: a look change, not a speed one.

## The cache key (a bump forces a full rebake)

`bakeport_key` folds in: the game image's fingerprint; a per-game posing version (`sm_cache_mix(src, N)`
lines in bakeport.c, one per change); for Ultimate's and Smash 4's Miis Smash 4's source; the resolved
spec's pose and camera (`bake_spec_hash`: per fighter and costume already - an edit to one fighter's
spec rebakes only it); the label taxonomy's hash; the label structs' sizes; the side and supersampling;
and `BAKEPORT_VERSION` (every game).

- **Finer: a per-fighter version.** Most posing bumps were about one or a few fighters (Melee 4: Donkey
  Kong's fur highlight; Brawl 3: Jigglypuff's highlight; Smash 4 3: Zero Suit Samus's ponytail, Mr.
  Game & Watch's face, Sonic's emerald), yet each rebaked the whole game. A table in bakeport.c of
  (game, fighter name, version), mixed into that fighter's key only, would make those bumps cost one
  fighter's costumes. The per-game version stays for changes that touch every fighter (the renderer,
  the floor clip). Adding the table changes no key until a row is added.
- `kHlScale` (portraitbake.c's per-fighter highlight scale) is a per-fighter input that isn't in the
  key at all: its rows could hash into their fighter's key (they're the same rows the table above
  would carry), so an edit there rebakes that fighter by itself instead of needing a hand bump.
- The label taxonomy's hash rebakes everything when any label is added or renamed; the bake stores
  the regions' label ids, so only fighters whose regions use a changed label need it. Finer would
  mean hashing the labels a fighter's skin labels use (skinlabel.h), known only after its labels load.
- Ultimate's Miis fold Smash 4's source in when Smash 4 is open, so a `--games ultimate` run and an
  all-games run bake them under different keys (34 bakes made twice in these measurements). Expected,
  but a rebake for the app should use the app's set of games (the default: all open).
- With a full bake at about 1.5 minutes (`--jobs` default), a whole-game bump costs much less than
  it did (17 minutes).
