# Testing

How the tests run, what makes them fast, and how to run them when several worktrees (or several people's agents)
share one machine. What each test checks is in PORTING.md §9 and in the comments of `tools/suite.sh` and
`CMakeLists.txt`.

## The two kinds of test

- **ctest**, in a build folder: unit, frontend and tool tests. `-LE emulator` leaves out the ones that need an
  emulator. Tests that need a game image print `SKIP` and pass without it.
- **The trace suites**, `tools/suite.sh [-j N] [-b BUILD] [-o OUT] GAME...`: every committed scenario of a game run
  through its sim and compared with the emulator's trace by `tools/tracediff.py --strict`. GAME is `ssb64`, `melee`,
  `brawl`, `sm4sh`, `ultimate` or `all`. The traces live outside the repo (`build-sim/`, shared by every worktree of
  a checkout).

## The pass cache

`tools/suite.sh` remembers each game that passed on this machine, in `$SM_CACHE_DIR/suitecache/<game>/`. When a game's
runs would be the same as one that already passed, it prints that pass instead of running the game again:

    -- ssb64: not rerun: the same sims, 368 runs, scenarios, traces, tracediff, game data and environment passed
       2026-12-31 15:26 in /tmp/smashengine/TEST-SPEED-wt (TEST-SPEED at 5f2e89538c) (suite cache 5ec447d1da55; SUITE_NOCACHE=1 reruns)
    ...each run's line, as it was...
    == ssb64: 368 pass, 0 fail, 0 missing, 0 sim errors (cached)

"The same" is a fingerprint of everything a run's result depends on (`tools/suitecache.py`):

- **the sims**: each program the runs start, by the code and data the loader maps. Debug maps, symbol tables, the UUID
  and the code signature are left out, and so is the source tree's path. `engine/core/sm_path.c` keeps that path in one
  fixed-size array (`sm_source_dir`), which the fingerprint masks. The build compiles with `-ffile-prefix-map`, so
  `__FILE__` holds no worktree path either. The same sources built in any worktree give the same fingerprint;
  `tools/suitecache.py binhash BINARY` prints it.
- **the runs**: every run the game's section lists, with its scenario, trace, mode, sim arguments and tracediff
  options, the worktree, build and trace folders written as placeholders.
- **the scenario files' contents**, the **traces** (and Smash 4's `.sys` side files) by size and modification time.
- **the game data** the runs name, and Ultimate's import caches (labels, ACMD, arc, the lua2cpp modules' folder), by
  size and modification time.
- **tracediff.py's contents** and the Python version, and **suite.sh's `run_one` and `run_now`**, which decide how a
  run is judged.
- **the environment** the sims and tracediff read (`SM_*`, `ULT*`, `SM4SH_*`, `SSB64_*`, `MELEE_*`, `BRAWL_*`,
  `SUITE_*` and a few more).

So an edit to the renderer, the frontend, the docs or another game reruns nothing. An edit that changes a game's sim
code reruns that game. A one-constant change to Donkey Kong's Spinning Kong reruns `ssb64` and fails its two
`specials_donkey_hi` runs. A miss says what changed since the newest pass (`sims changed`, `traces changed`, ...).
`tools/suitecache.py why --game G` compares the last two passes.

Only passes are stored: a game with any fail or sim error runs again every time. Only whole-game runs use the cache.
`SUITE_ONLY`, `SUITE_PLAIN`, `SUITE_DIFFS`, `SM_PARAM_CENSUS` or harness options after `--` run everything as before.
`SUITE_NOCACHE=1` turns it off.

**A cached game writes no traces to OUT.** To compare OUT folders before and after a change (PORTING.md §8.6), run both
with `SUITE_NOCACHE=1`. Where the sims are unchanged, the cache already says the traces would be identical: the
fingerprints are the same.

Each pass is a few kB. A game keeps its newest 40, and passes unused for 30 days are removed.

## The shared build cache

`CMakeLists.txt` compiles through ccache when it is installed (`-DSM_CCACHE=OFF` to not). Paths are made relative
(`base_dir`), the build folder is left out of the hash (`hash_dir=false`) and the prefix map hides the source path. A
new worktree's first build therefore reuses the objects any other worktree compiled from the same sources. On the
Studio, a fresh worktree builds in about 11 s (91 % of its ~990 compiles from the cache) against about 33 s cold. The
compiles that still miss are the ones with the tree's path in a define (`SM_SOURCE_DIR` for the frontend and tests).
The cache is ccache's own (`ccache -s`, 5 GB by default). Configuring without a build type gives `RelWithDebInfo`,
like the main checkout's.

## Job slots

`tools/jobslot/smslot.c` (built as `build/smslot`) is one machine-wide pool of job slots in `$SM_CACHE_DIR/jobslots`.
Every ctest command and every suite run (each sim and each tracediff) takes a slot first. The suites and ctests of all
worktrees then queue for the cores instead of running 40 deep on 18 of them. It holds its slot until it exits,
crashed or not: the slot is an flock the kernel drops. A command already in a slot runs its children without taking
more, so a ctest that runs a suite can't deadlock.

- The pool's size: `SM_JOBSLOTS`, else the number in `$SM_CACHE_DIR/jobslots/size`, else the core count.
- `build/smslot --status` shows how many slots are held.
- `SM_JOBSLOTS=0` turns the pool off, `SUITE_NOSLOTS=1` for the suites only, and `-DSM_TEST_SLOTS=OFF` for ctest.
- A test that runs several processes itself (`tools_aerial_sweep`, `tools_side_sweep`, `-j 3`) still holds one slot.

## Disk

- `SUITE_DROP_PASS=1` deletes each passing run's sim trace at once. The Ultimate suite's traces fill several GB
  otherwise.
- Use your own `-o OUT` under your scratch folder, not the shared default, and remove it when done.
- A build folder is about 1.4 GB. Remove a worktree's build when its branch is merged; the build cache keeps the
  objects.

## Times

On the Studio (18 cores), at the machine's usual load from other agents (load average 20 to 40), a `RelWithDebInfo`
build:

| (suites at their default -j 8 unless shown) | cold | cached |
|---|---|---|
| fresh worktree build (`cmake --build build -j 8`) | 33 s | 11 s |
| `tools/suite.sh -j 4 ssb64` (368 runs) | 67 s | 1.2 s |
| `tools/suite.sh melee` | 157 s (1094 runs) | ~1 s |
| `tools/suite.sh brawl` | 279 s (2023 runs) | ~1 s |
| `tools/suite.sh sm4sh` | 162 s (1644 runs) | ~1 s |
| `tools/suite.sh ultimate` | 10 to 14 min (3431 runs) | ~1 s |
| `tools/suite.sh all` | ~25 min | 23 s (most of it listing Ultimate's 3431 runs) |
| `ctest -j 8` (build) | 294 s (536 tests) | |

## For agent briefs

Paste this into a brief that runs tests:

> Testing (docs/TESTING.md). Configure your worktree's build with plain `cmake -S . -B build` (RelWithDebInfo and the
> shared compiler cache come by default; a fresh build takes ~11 s). While iterating, run only the scenarios you touch
> (`SUITE_ONLY='regex' tools/suite.sh GAME`, or `smdev sim`). At the end, run each game you could have affected once
> with `SUITE_DROP_PASS=1 tools/suite.sh -o <your scratch>/suite GAME` and ctest once. A game whose sims and inputs
> are unchanged since a pass on this machine prints "not rerun ... (cached)" in about a second: that is a pass. Don't
> rerun it with `SUITE_NOCACHE=1` unless you need its traces in OUT to compare. Suites and ctests take machine-wide
> job slots (`build/smslot --status`), so don't add your own throttling or sleep. Delete your OUT folder when done.
