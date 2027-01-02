# A stage's first load, and preparing stages ahead (STAGE-PREWARM, 2027-01-01)

The player: "loading a stage for the first time takes a lot of time as it always has". The PC's netplay logs of 2026-12-31 (build
0x3C7) had an Ultimate stage ready 12.1 s after its request (9.5 s of it queued), a Melee stage's MatchAssets "built in 16184 ms",
a 1.4 s "sim tick" and 705 ms of main-thread asset work in LOADING.

## What the time was

- **One ultx run a file.** Ultimate's extraction cache (`ult_fs.c`) asked for each file it lacked with its own `ultx extract-many`
  run. A run costs about 57 ms on the Mac, nearly all of it opening `data.arc`'s tables; the file itself is a few ms. Battlefield's
  stage is 129 files: 7.4 s that way, 0.27 s in one run. Fighters' articles, motions and the HUD read the same way.
- **The queue behind it.** Every such read holds its game's lock (one import job a game at a time, `importq.c`). The Ultimate stage
  of the 0x3C7 log waited 9.5 s behind the select screen's Ultimate costume imports (Bowser Jr.'s queued 9.6 s), each seconds long
  because of the runs above.
- **A cross-game build starved.** MatchAssets of a mixed match take every fighter's game lock (`asset_key_lock`). The Melee-stage
  build (Melee's lock held) waited for Ultimate's while Ultimate's article imports and motion fetches (1.4-2 s each cold) kept
  taking it: a releasing importer thread takes the same game's next job before the blocked thread wakes. 16.2 s.
- **LOADING's main thread.** The "sim tick" of 1.4 s is `match_ready`: Ultimate's status modules (`ult_lua_prewarm`) and the HUD
  (`hudgame_prepare` -> `ult_create` -> `ult_fs_read` -> ultx; the Mac's cold stacks: 595 ms). The 705 ms "the rest (programs,
  effects)" is the effects adapter (`ult_vfx_create`). Both read through the same per-file runs.

## What changed

- **A kept ultx** (`ult_fs.c` `srv_*`): `ultx extract-many` kept running per UltFs, started at the first miss, fed one path a
  line and answering `ok PATH SIZE` / `missing PATH` a line; stopped after 20 s without a miss (`ult_idle`, models.c) and at close.
  A thread that finds it busy starts a second or third rather than wait (the main thread's LOADING reads never queue behind a
  worker's batch). Scheme paths (`prebuilt:/nro/release/...`, the status modules) go through it too: ultx takes the cache name after
  a tab (an older ultx answers `missing`, and the one-file run takes over). Requests go in chunks of at most 2 KB, so they always
  fit in the request pipe. One that dies part way is started again and the unanswered rest gets a run of its own; after three
  deaths, or with `SM_ULTX_ONESHOT=1`, the old run a fetch. A freshly started one that ends without an answer is a failed run
  (nothing recorded as missing). Windows: `CreateProcess` with no window, inheriting only its three handles (with every inheritable
  handle it held the app's log pipe, and the app's exit waited for it), in a kill-on-close job so it never outlives the app; its
  stderr goes to NUL. POSIX: `posix_spawn`, stderr to /dev/null, SIGPIPE kept from the app.
- **Fair cross-game locks** (`ImportQueue.waited`, importer.c `wait_mark`): a job blocked on another game's lock marks that game;
  its queue starts nothing new until the waiter has it, so the build gets the lock after the job running there.
- **The stages prepared ahead** (`GP_STAGES`, app/gameprep.c; `smcache prewarm-stages`; `stageprep.h`): after a game's grid
  portraits, each offered stage is loaded once in the background: its MatchAssets with the game's first fighter, its model (the
  decoded model not kept), Ultimate's stage sounds. A marker a stage (kind `stageprep`, version 1) skips it next time. Low
  priority, one child at a time, stopped while a match loads or runs, resumable, gates nothing; `STAGES n/N` on the GAMES card,
  log `<cache>/prep/stages_<game>.log`.
  - Brawl and Ultimate only. SSB64's and Melee's stages read from the ROM/ISO in milliseconds; Smash 4's stage prewarm was
    measured and stored nothing (its reads are from the game's files, nothing extracted), so it is left out.
  - The stages' programs were already built ahead: the program scan (`portraitbake --progset`) covers every stage.

## Numbers

Mac (M-series Studio), headless, scratch caches.

Ultimate, Ness against Fox on Battlefield:

| | before | after |
|---|---|---|
| cold stage only (its files deleted): stage import | 7434 ms | 235 ms |
| cold stage only: match start | 10.8 s | 2.3 s |
| fully cold: match start | 30.1 s | 6.4 s (now the cold shader compiles) |
| fully cold: MatchAssets | 5431 ms | 620 ms |
| fully cold: stage ready (queued / import) | 19451 ms (6872 / 12513) | 1663 ms (511 import) |
| fully cold: worst LOADING frames | 1543, 805, 596 ms | 167, 128 ms |
| warm: match start | 635 ms | same |

Melee's Captain Falcon against Ultimate's Bowser Jr. on Melee's Battlefield, Ultimate's extracted files deleted ("before" is the
branch with `SM_ULTX_ONESHOT=1`, the old run a fetch):

| | before | after | warm |
|---|---|---|---|
| match start | 1406 ms | 797 ms | 778 ms |
| worst LOADING frame | 628 ms | 80 ms | 116 ms |

The stage prewarm's one-time cost (Mac):

| game | stages | time | disk |
|---|---|---|---|
| Brawl | 12 offered (13 in all) | 0.6 s | about 1 MB |
| Ultimate | 12 offered | 5.8 s | about 260 MB |
| Ultimate | all 75 | 20 s | about 1 GB (stage files 907 MB, sounds 37 MB, streams 34 MB) |
| SSB64, Melee, Smash 4 | | nothing to do | 0 |

On the PC (hard disk): Brawl's 13 stages 2.5 s and 0.7 MB; Ultimate's 75 stages 260 s and 1.0 GB (Final Destination, the first,
23 s with the game's opening; median 2.8 s, 90% under 6.4 s); a second run skips them all in 0.2 s. The app prepares the offered stages only
(12 of Ultimate's on the select screen now): about a minute there, estimated from the per-stage times.

PC (i5-9600K, Vega 48, Windows, the games on a USB hard disk; this branch's Release build, "before" with `SM_ULTX_ONESHOT=1`).
One ultx run for one file costs 657 ms there (the archive's tables read from the disk each time); Battlefield's 129 files take
4.1 s in one run (2.0 s when the disk cache has them): the disk's seeks, about 30 ms a file.

| | before | after |
|---|---|---|
| Ultimate Battlefield, its stage files deleted: stage import | 20514 ms | 3052 ms |
| same: match start after the stage was drawn | 24.7 s | 6.7 s |
| same: LOADING frames over 50 / 100 / 250 ms | 34 / 23 / 2 | 4 / 4 / 0 |
| Captain Falcon + Bowser Jr. on Melee's Battlefield, Bowser Jr.'s files deleted: MatchAssets | 14107 ms | 4720 ms |
| same: match start | 32.9 s (with 32.6 s of cold shader compiles) | 7.6 s |
| same: frames over 50 / 100 / 250 ms | 28 / 6 / 4 | 7 / 3 / 2 |
| warm (Ultimate / cross-game): match start | | 5.1 s / 4.2 s |

With the whole extraction cache deleted, a cold Ultimate match on the PC is still about 30 s: MatchAssets holds Ultimate's lock
while about 700 motion files (Ness and Fox) and the effects come off the hard disk at about 20 ms each, and the fighters' models and
the stage queue behind it. The app's first start with no cache also spends 43 s reading every fighter's and stage's parameters
(content). That is the disk, not ultx.

## Left

- A cold Ultimate match on a hard disk: the fighters' motion files (about 350 a fighter) are read in MatchAssets with Ultimate's
  lock held. Sorting each batch by its offset in data.arc (in ultx), or preparing the fighters' motions ahead as the stages are,
  would cut it; the latter costs about 30 MB and 7 s a fighter on that disk.
- The cross-game cold run's 827 ms frame is the Melee HUD's model uploaded on the main thread (`hudgame_prepare` ->
  `melee_hud_create` -> `model_load` -> `mesh_upload`, amdvlk), the same kind as the 968 ms Smash 4 HUD frame of the 5c6e76c95
  log. Only the first time (warm: 100 ms).

- `hudgame_prepare` and the effects adapter still run on the main thread in LOADING; with the kept ultx their cold cost is a few
  tens of ms, not seconds, but they could read their files on the importer ahead.
- On a fresh cache the UI sounds' export (uisound: selpicks/victory) fetches about 1.6 GB of Ultimate fighter and voice banks and
  decodes some on the main thread (hitches of 150-226 ms on the GAMES screen). Not part of this change.
