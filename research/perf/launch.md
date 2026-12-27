# The app's launch: process start to the main menu and the select screen (OPT1223 LAUNCH-FAST, 2026-12-23)

The player asked to "improve app launch loading times". This is what a launch spends, by phase, what was fixed, and what is left.
FRONTEND.md "The launch to the main menu" has the design side.

## How it was measured

`tools/dev/launchtime.py BIN --probe css --runs N --settings COPY --library COPY --cache-dir ROOT` runs the app headless
(`--headless --no-pads --no-log`, SDL's dummy audio) with `$SM_LAUNCH_PROBE` and prints the median of each phase of the load trace
(loadtrace.h). The probe (main.c `launch_probe`) adds these marks to the existing ones (`main`, `data files`, each game's open and
content, the window, the renderers, ..., `first frame`):

- `menu music`: the shell's song started (audio.c).
- `menu ready`: the first frame with the shell drawn and its music started (input is read from the first frame on). With
  `--probe menu` the app quits here.
- With `--probe css`, PLAY LOCAL is asked for on that frame, as a player pressing A as soon as they can. `select screen`: the session's
  select screen opens. `select screen flowed in`: its flow-in animation ends (`cssview_progress` 1; this is the design's length, about
  1 s, not a load). `select screen drawn`: the first frame after that with every portrait and the live panel in and no shader program
  left to build (what `--wait-portraits` waits for).
- `room background made ahead`: the next room's background (the flame tunnel's three flames) is ready. PLAY LOCAL waits for it,
  at most 500 ms (`PLAY_HOLD_MS`).

The setup was this Mac (the Studio, 18 cores) with the player's real data, read-only: a copy of their settings.ini and library.txt,
and a scratch cache root whose entries are links to the player's cache (`$SM_CACHE_DIR`). The folders this branch writes to
(`sources/`, `ui/`) were APFS clones, so nothing of the player's was written. A run of the release binary on the real cache was
checked to write nothing there. The machine was shared with other agents (load average 10-15), so the runs were interleaved,
before / after / before / ..., 8 of each, and the medians are given. "Before" is release at 2dc43321f with only the probe added;
"after" is this branch.

## Warm launch (the everyday one: OS file cache and import cache warm), ms

| phase | before | after |
|---|---|---|
| process start to `main` (dyld, static init) | 29 | 28 |
| data files (themes, picks, fighters.toml, portraits) | **533** | 13 |
| open the five games | 70 | 58 (Smash 4 32 -> 15) |
| content tables | 38 | 39 |
| window and GPU device | 109 | 106 |
| renderers | 31 | 44 (the room background's job started here, +13) |
| models and importer, UI and audio device | 41 | 41 |
| first frame | 30 | 30 |
| menu music started, menu ready | 33 | 27 |
| **process start to the main menu ready** | **906** | **395** |
| menu ready to the select screen open (PLAY LOCAL held for the room background) | **518** | 11 |
| **process start to the select screen open** | **1423** | **407** |
| the select screen's flow-in (the animation) | 1034 | 982 |
| flowed in to everything drawn | 8 | 9 |
| the whole probe | 2469 | 1404 |

During the select screen's flow-in, before: the first portraits asked for took **383-406 ms (9 frames)** until every one showed its
picture, with 8 hitches over 25 ms (up to 66 ms). After: 41-55 ms (3-4 frames), 2 hitches.

## Cold launch (an empty cache folder: `$SM_CACHE_DIR` fresh, the themes the player's), one run each, ms

| phase | before | after |
|---|---|---|
| data files | 543 | 46 |
| content Ultimate | 39728 | 34009 |
| process start to the menu ready | ~42900 | ~36500 |
| select screen open to everything drawn | 12770 | 11080 |

A cold cache is dominated by Ultimate's content table (below) and by the portraits composited from scratch. Neither is in this
branch's reach. The cold OS file cache was not measured: dropping it needs root.

## What it was

1. **Every theme file read and hashed at every launch, once per theme: 450-530 ms.** `theme_load_offering` (theme.c) read each
   of a theme's files in full and hashed it (`Theme.fhash`, the netplay theme exchange's check). Every theme carries the night
   playlist's songs (`offer_library`), so with 34 themes and the player's playlist a launch read **1650 files, 4.15 GB** (66 distinct
   files, 180 MB), and that was 70% of the main thread's time before the window. Now `sm_cache_file_hash` (sm_cache.h) remembers
   each file's hash by its path and stat identity (size, modification time, device, inode, the seed): for the life of the process
   (the shared songs are read once) and across runs in the cache (`sources/filehash`, one 16-byte entry a file). A warm launch reads
   none of them. Checked: on the player's data all 1650 hashes are the ones a full read gives. The themes line says how many were read
   (`themes: 15 from ... (0 files read for their hashes)`). The trade-off is the fingerprint's: a file rewritten with the same size and
   modification time keeps its old hash.
2. **The room background made ahead only from the shell's first frame, on one thread: PLAY LOCAL held 500 ms.** The shell makes
   the next room's flame tunnel ahead (`shell_prewarm` -> `bg_flames_prewarm`: three fractal flames, a chaos game each, 1024² at 8
   points a pixel, about 800 ms on one core), and PLAY LOCAL waits for it up to `PLAY_HOLD_MS` (500). A player pressing A on the
   menu's first frame waited the whole 500 ms and still saw the flames come in late. Now:
   - the three flames of a new seed render on three threads (`bg.c` `flame_worker`, `W.split`). Each flame is its own random sequence,
     so the pictures are the same. The morph steps stay on the one worker. This took 800 ms down to ~300 ms.
   - the job starts at the end of the renderers' init, not at the shell's first frame (main.c, after `cssview_init`).
   - the first flames of each seed are kept in the cache (`ui/bgflames/first.<key>.smc`), keyed by everything the render reads
     (the three flames' used transforms and framing, the time, the drift, the size, the points a pixel). The next launch reads them
     (25 MB for the default 1024² preset, a few ms) instead of rendering. The floats are the render's own.
3. **The select screen's first frames inflated each cell picture again every frame until its upload fit: ~350 ms on the main
   thread.** The cell cache's preload inflates the last run's pictures on worker threads. But `cache_take` (bakedart.c) gave the
   picture up when the frame's upload budget (`bga_upload`) was spent, so the next frame inflated it again from the pack, on the
   main thread. That was 822 inflates for 405 pictures, 63% of the main thread over the first 9 frames. Now a picture that didn't
   fit is kept for the next frame's try (`pre_keep`). The uploads are the same bytes. This is the smallest change in CSS-LOAD's area.
4. **Smash 4's file table built with a printf a path part an entry: ~20 ms.** `parse_rf` (sm4sh_fs.c) rebuilt each of 83,069
   paths with one `snprintf` per depth. It now copies the parts by their lengths. The table is the same (all 83,069 paths, sources and
   packs hashed before and after: equal).

## Behaviour

- Presentation and start-up only. No sim code changed (sm4sh_fs.c is the file table that assets and the importer read, and its
  output is identical), there is no snapshot or wire change, and `NETPLAY_BUILD_ID` is untouched. Theme ids and file hashes are the
  same values (checked on all 1650), so a room's theme exchange is unchanged.
- Pictures: the home screen's capture is byte-identical before and after. The select screen's capture differs from run to run in
  both binaries (its background animates by the clock: 2.6 M of 3.7 M pixels differ between two runs of the same binary), so it
  was checked by eye: the same grid, portraits and panels. Screenshot runs render their flames synchronously, a path this branch
  doesn't change.

## Tests

- `core_cache`: `sm_cache_file_hash` returns the whole file's `sm_hash64`. A second call is served from the memo. With the memo
  dropped it is served from the cache entry without reading the file (`SmCacheStats.files_hashed` unchanged). A file of another size
  is read again. With the cache off it is computed. A missing file or a directory returns false.
- `tools_app_launch` (tools/test_app_launch.py): two headless launches to the menu on a fresh cache. The first reads the theme files
  and keeps the room background's flames. The second reads no theme file ("(0 files read for their hashes)"), lists the same
  themes and reaches "menu ready".

## What is left (not fixed)

- **Ultimate's content table on a cold cache: 34-40 s.** `ult_stage_dyn_build` -> `ult_fs_read` -> `read_path` spawns the `ultx` tool
  (`popen`, ult_fs.c) for each file it reads, and the main thread waits on each child. A first launch, or the first after `data.arc`
  or `ultx` changes, pays this once (PLAYTEST.md §12 measured ~10 s on a quieter machine). A fix needs one long-running `ultx`
  serving many reads over a pipe, or a native data.arc reader. It belongs with the Ultimate importer, not the launch.
- **Window and GPU device, ~105 ms**: SDL's Cocoa start (`Cocoa_RegisterApp`, ~30 ms), the window (~25 ms), the Metal device and
  the perf probe. This is mostly the OS. Overlapping it with the games' opens and content (~95 ms) on a worker would save up to
  ~95 ms. But main.c's init between `data files` and `window` reads and writes `App` state the content block sets (the session,
  the shell, the settings), so it needs an audit first.
- **SPIR-V to MSL at start, ~30 ms** (`gfx_shader_compile`: the mesh, 2D, vfx and cell programs through SPIRV-Cross). A cache of the
  MSL by the SPIR-V's hash would remove it. That is engine/render, GPU-PORT's area.
- **Ultimate's label lists, ~30 ms** (`ult_labels_load_dir`: parsing and hashing the hash40 label files at `ult_open`). A binary
  table in the cache keyed by the files' stat identities would make it a read.
- **dyld, ~27 ms warm (~190 ms the first launch of a new binary)**: 19 dylibs, ffmpeg's and glslang's among them. Loading the
  video and shader-compiler libraries lazily would trim it.
- **The first flames' bg_flame_find on the main thread, ~13 ms**: moved from the shell's first frame into the renderers' init, not
  removed. It could run on the flame worker with the render.
- **The flames' cache entries are 25 MB a seed** (1024², two f32 channels, three flames). A player whose themes rotate through many
  presets keeps one per seed, and they are dropped only with the cache. Storing them as halves (the textures are RG16F) or
  compressed would cut that 2-4x. It would need a check that the uploaded texels stay the same.
- **Not measured on the laptop and the PC**: GPU-PORT had them for this wave. The same command runs there:
  `tools/dev/launchtime.py BIN --probe css` with copies of that machine's settings and library.
