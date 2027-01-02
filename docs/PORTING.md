# Porting guide: specials, stages and bug fixes, by hand

Per-game pages: [ssb64](porting/ssb64.md), [melee](porting/melee.md), [brawl](porting/brawl.md),
[sm4sh](porting/sm4sh.md), [ultimate](porting/ultimate.md).

How the work in this repo is done: port a fighter's special moves, port a stage, or chase a bug down
against the real game. Where something needs data or hardware only you have, the page says so.

Read DESIGN.md §2–§3 first. Two rules matter most here. Decomps and game files are *specifications*: you
reproduce behaviour, not code (DESIGN §2). And accuracy is a *threshold* (§2.1): exact frame counts and
states, continuous values within tolerance, and documented divergences instead of reproduced float quirks.

## 0. Contents

1. Maturity per game
2. Setup: builds, game data, decomps, emulators, traces
3. The engine in one page
4. Conventions
5. The helper: `tools/dev/smdev.py`
6. Workflow A: port a fighter's special (6.1: a fighter in Smash 4 and Ultimate, written once)
7. Workflow B: port a stage
8. Workflow C: fix a bug
9. Tests: what to run, what not to (9.1: accepted differences)
10. Lessons from past work (all games)
11. What isn't possible yet

## 1. Maturity per game

| | Spec source (DESIGN §3) | Specials ported (traced) | Probe / trace recording | Overall |
|---|---|---|---|---|
| **SSB64** | Decomp, 100% | Fox N + Lw by hand (`ssb64_ft_fox.c`); the rest approximate template rows | mupen64plus debugger frontend (`m64probe`), headless, ~2 s | **Mature** |
| **Melee** | Decomp, 100% | Verified: Fox, Falco, Marth, Falcon, Ganondorf, Jigglypuff. Partial: Peach, Zelda, Sheik, Roy. Rest approximate | Dolphin `probes` branch, nogui, ~2 s | **Mature** |
| **Brawl** | No usable decomp: game files + RAM-dump disassembly | Fox, Falco, Marth, Meta Knight, Pikachu by hand (`brawl_ft_*.c`); the rest approximate | Dolphin, nogui, ~3 s | **Solid for traced parts** |
| **Smash 4** | Game files: ACMD + MSC bytecode (interpreted) | Fox N + Lw through the shared code (`engine/games/shared`), his bytecode the oracle; the rest approximate | Cemu `probes` branch, background copy, ~20 s | **Partial** |
| **Ultimate** | Game code disassembly + extracted ACMD | Fox N + Lw through the shared code, Steve's mining/blocks by hand; the rest approximate | Eden + Skyline plugin, background copy, ~35 s | **Partial** |

Pass counts come from `tools/suite.sh all` against emulator traces recorded locally (in `build-sim/`,
never committed). They are a baseline to compare against, not zero (§9).

## 2. Setup

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo            # sims, tools, tests (no SDL)
cmake --build build -j8
cmake -S . -B build-fe -DCMAKE_BUILD_TYPE=RelWithDebInfo -DSM_FRONTEND=ON -DSM_VIDEO=ON \
      -DSM_IMGUI_DIR=PATH/imgui -DSM_SDL3_DIR=PATH/sdl3
cmake --build build-fe -j8                                                 # + the app, xgamesim, shot tools
tools/dev/smdev.py env                                                     # what's built and reachable
```

**Game data** may also be committed in the repo (DESIGN §2). Every tool finds an image the way
`engine/frontend/gamedata.h` does: the flag, then the environment variable, then (the app only) the game
library. The app has no default location: with none of these a game is absent. Tests and developer tools
(`engine/core/sm_imagepath.h`) also try the name below under `$SM_GAMEDATA_DIR` (Brawl: under
`$SM_CACHE_DIR`), and skip when it isn't there.

| Game | Flag (app, sims) | Environment | Tests' and tools' fallback |
|---|---|---|---|
| SSB64 | `--rom` | `SSB64_ROM` | `$SM_GAMEDATA_DIR/smash_64.z64` |
| Melee | `--iso` | `MELEE_ISO` | `…/melee_usa.iso` |
| Brawl | `--brawl-iso` (`brawlsim --iso`) | `BRAWL_ISO` (holds a folder) | `$SM_CACHE_DIR/brawl_extract` (the extracted game: sys/ + files/) |
| Smash 4 | `--sm4sh-wua` (`sm4shsim --img`) | `SM4SH_WUA` (app), `SM4SH_IMG` (sm4sh tools) | `…/smash_wiiu_dlc.wua` |
| Ultimate | `--ult-arc` (`ultimatesim --arc`) | `ULT_ARC`; `ULTX` for the ultx binary | `…/ultimate_work/romfs_patched/data.arc` |

The game library (`library.txt` in the app's data folder, one `source<TAB>path` per line) is the app's
list; the CLI tools don't read it. Smash 4 reads a `.wua` or a folder of extracted titles.

**Other inputs.** The decomps (`ssb64`, `melee`) and the emulator trees (mupen64plus, Dolphin, Cemu, Eden)
are external to the repo; the emulators carry our patches on their `probes` branch (`git diff
master..probes`). `$SM_CACHE_DIR` is the import cache root and `$SM_TRACES` the emulator-trace folder
(default `build-sim/` of the main checkout; gitignored, about 100 MB per batch).

## 3. The engine in one page

ARCHITECTURE.md has the detail; this is the map you need while porting.

- **Layers.** `engine/core/` holds the shared model: entities, the frame, the script VM, stage geometry,
  collision, hits, articles. `engine/games/<game>/` holds only what differs per game: rules, formulas,
  states, importers, the sim CLI. `engine/games/shared/` holds fighter code written once for a lineage
  (Smash 4 and Ultimate), run through each game's module ops (§6.1). `engine/frontend/` is the app (SDL,
  render, UI, netplay) and never runs game logic. `probes/<platform>/` holds the emulator probes, `tools/`
  the generators and comparers.
- **Sim vs presentation.** The sim is a pointer-free `World` stepped by `sim_step`, plus an immutable
  `MatchAssets` built before tick 0. Effects, sounds and camera are *events* (`sim_emit`) consumed by the
  frontend; anything that renders or plays never feeds back.
- **The frame** (ARCHITECTURE §2.2): Tick, Act, Move, Collide, Place, Grab, Detect (log only), Resolve,
  Late. A game decides the order inside a phase; the core decides nothing about list order unless asked
  (`sm_tiebreak`).
- **States** are declarative records plus hooks (`StateDef` rows). A special is a set of states, the
  script that runs on their animation clock (`sm_script`: normalized ops plus per-game `SOP_GAME` ops), and
  usually an **article** (`engine/core/sm_article.h`: `article_spawn`, projectile flags, reflect hand-over
  via `article_take_reflect`, `GameModule.article`).
- **Stages** are polylines classified floor/ceil/lwall/rwall with surface flags (`SM_SURF_PASS`,
  `SM_SURF_LEDGE_L/R`) on collision objects that may move; spawns, respawns, blast zone and camera
  rectangle come with them (`engine/core/sm_stage.h`). Runtime collision such as Steve's blocks is a set
  of piece slots appended to every stage (`sm_piece.h`).
- **Determinism** (DESIGN §2, never traded): sim math is `f32` under `-ffp-contract=off`, with no libm in
  sim paths (use `sm_sqrtf` and each game's `*_math.c`). No mutable statics, no I/O and no allocation
  inside a step; RNG lives in the World. `--rollback-fuzz` and `--snapshot-test` (`sm_harness.c`) check
  all of that on every scenario.
- **Netplay identity.** `NETPLAY_BUILD_ID` in `engine/frontend/netplay.h` must be bumped whenever sim
  behaviour, the snapshot layout, the wire format or the content table changes. A merge conflict on it
  resolves to the next number.

## 4. Conventions

- **Cite the source** next to the code: `// ref: ssb64 src/ft/ftchar/ftfox/ftfoxspecialn.c:ftFoxSpecialNProcUpdate`,
  `// ref: ftFx_SpecialNLoop_IASA`, `// ref: ftFoxStatusUniqProcessReflector::execStatus (0x80A1BF08)` (Brawl:
  function map name + address), `// ref: msc script_2329` (Smash 4), `FIGHTER_STATUS_KIND_SPECIAL_N main +0x15000`
  (Ultimate: module offset). `smdev ref GAME SYMBOL` finds both sides.
- **Claims before code** (DESIGN §3). Any tier-3/4 fact (game files read through community labels, wiki
  numbers, community dumps) goes into `research/<game>/claims.toml` *before* code relies on it, as
  `unverified`. It becomes `confirmed` only when a named trace test passes on it
  (`tests = ["melee.specials_fox_laser"]`). Decomp facts are `from-decomp`. Wrong sources stay as
  `contradicted` with a note. `smdev claims GAME --template ID` prints a stub.
- **Divergences** (DESIGN §2.1): anything you deliberately don't reproduce goes into
  `research/<game>/divergences.toml` with the reason: UB or glitch policy, a float quirk not worth its
  cost, or a part not ported yet.
- **Credit the authors of what you add or port** (fighter, stage, skin, music, a theme's art): declare
  attribution cards (FRONTEND §3.21; data/themes/README.md "Credits"): `[[credit]]` blocks in the theme or
  pack manifest, or `credit_push` from code. Give author or artist, source URL, licence and a line on what
  was changed; leave out what you don't know.
- **Generated headers are never edited.** `engine/games/*/gen/*.h` and the probes' layout headers come
  from `tools/*_gen.py`, `tools/ssb64_tables.py`, `tools/ssb64_layout.py` and `probes/dolphin/*_layout.py`.
  Regenerate into a scratch folder and `cmp` first (e.g. `python3 tools/ssb64_gen.py > $G/ssb64_data.h &&
  cmp $G/ssb64_data.h engine/games/ssb64/gen/ssb64_data.h`); then write over the real file and review
  `git diff`. A generator that silently skips a row looks like a state bug: make it fail loudly.
- **The manifest.** `data/fighters.toml` says per game how far each fighter runs:
  `status = verified|unverified|broken` and `specials = verified|partial|approximate`. Update it when you
  promote a special.
- **Output may live outside the repo or in it**: scratch folders, the cache root, or committed
  extracted assets. Never write into `$SM_GAMEDATA_DIR`. RAM dumps, extracted modules and
  disassemblies may be kept in the repo when a task needs them.

## 5. The helper: `tools/dev/smdev.py`

One command per step, wrapping the engine's own tools. `--help` on each subcommand. Output goes to
`/tmp/smashengine/dev/` (`$SMDEV_OUT`); `SMDEV_ECHO=1` prints the engine command each step runs. To read a
trace without writing a script: `tools/tracetl.py TRACE schema|status|at|first-diff` (any game; Brawl cheat
sheet: [porting/brawl-facts.md](porting/brawl-facts.md)).

| Command | What it does |
|---|---|
| `smdev env` | builds, images, decomps, emulators, traces folder |
| `smdev moves GAME FIGHTER [--all] [--procs]` | the fighter's special states, scripts, procs and articles, and whether our port is hand-written or template |
| `smdev script GAME FIGHTER MOVE [--engine]` | the move's script as text; `--engine` lists our lines naming the move or its procs |
| `smdev ref GAME SYMBOL` | the decomp function's body, every `// ref:` citing it, research mentions (Brawl: the function map) |
| `smdev extract GAME PATH [--hex N] [--ls F] [--arc] [--member I/J]` | raw bytes of a file or archive member (+ hexdump), listings |
| `smdev params GAME FIGHTER\|common [--vl] [--struct]` | parameters as named fields |
| `smdev stage GAME STAGE [--list] [-q]` | collision, spawns, blast zone, camera, ledges as text + PNG/SVG plot (`xgamesim --dump-stage`) |
| `smdev sim GAME SCENARIO [--feed hits] [--rollback-fuzz N] [--snapshot-test] [--list]` | one scenario through our sim and `tracediff --strict` |
| `smdev shot GAME FIGHTER [--special n\|s\|hi\|lw]` | a headless app screenshot of a quick match, P1 doing the special |
| `smdev trace GAME SCENARIO` | record the real game's trace headless, compare with the stored one, then sim + tracediff against it |
| `smdev trace GAME FIGHTER --play [--p2 F] [--stage S]` | boot a match in the emulator, background, and save a screenshot |
| `smdev claims GAME [QUERY] [--status S] [--template ID]` | search the claims and divergences |
| `smdev verify GAME FIGHTER [...]` | a playtest: the original game in its emulator and our app side by side through the pad router (docs/PLAYTEST.md) |
| `smdev selftest` | its parsers on built-in samples (ctest `tools_smdev`) |

`--bg` on `probes/cemu/run_probe.py` and `probes/switch/run_probe.py` launches the emulator through
`tools/emu_bg.py`'s background copy (never activated) with its own muted settings; without it they run the
emulator in the foreground with your own settings.

## 6. Workflow A: port a fighter's special

The shape is the same in every game. The per-game pages give the files and a worked example.

0. **A newcomer with hidden systems?** (Smash 4 and Ultimate: meters, stances, partners, command inputs.)
   Read its brief in `research/fighters/` first (what the moves are meant to do and a verify checklist; the
   numbers are leads, the game files are the values).
1. **Look at what exists.** `smdev moves GAME FIGHTER` lists the special's states with their scripts and
   says whether we run them by hand or through the template. The manifest line comes first.
2. **Read the specification.**
   - SSB64/Melee: the decomp's status code (`smdev ref GAME <proc>`).
   - Brawl: the PSA (`smdev script brawl F SUB`, `--action 0x112..`); the uniq-process C++ comes from
     disassembly of a RAM dump (`tools/brawl_disasm.py`).
   - Smash 4: ACMD (`smdev script sm4sh F MOTION`) plus the MSC status scripts (`--msc-status`, `--msc N`).
   - Ultimate: ACMD (`smdev script ultimate F motion`) plus the status functions in `lua2cpp_<f>.nro`
     (`probes/switch/status_funcs.py`, `lua_status.py`).
3. **Read the numbers.** `smdev params GAME FIGHTER` (Smash 4/Ultimate add `--vl` for the special's own
   parameters); raw bytes via `smdev extract`. If a number comes from a community label or a wiki, write
   the claim now.
4. **Write the states** in the game's per-fighter file (`<game>_ft_<fighter>.c`), with `// ref:` on every
   function, registered through the game's special dispatch. The projectile is an article (`sm_article`);
   its per-kind rules go in the game's article file.
5. **Write a scenario.** `tests/<game>/<name>.txt` uses the input-script format of `probes/TRACE.md` §1:
   `fighters`, `stage`, `skip_entry`, `dummy`, then `<tick> <port> <buttons> <sx> <sy>`. A header comment
   says what should happen. Smash 4/Ultimate scripts also carry `--ticks N`. Avoid knife-edge setups
   (DESIGN §2.1).
6. **Record the real game and diff.** `smdev trace GAME NAME` records into
   `/tmp/smashengine/dev/traces/`, runs our sim against it and prints the first differing ticks. Iterate
   with `smdev sim GAME NAME --trace <that trace>`, then copy the trace where `tools/suite.sh` looks (the
   path `smdev sim GAME --list` prints).
7. **Prove it holds.** `smdev sim GAME NAME --feed hits` (where supported), `--rollback-fuzz 50`,
   `--snapshot-test`, and `SUITE_NOCACHE=1 tools/suite.sh -b build GAME` before and after (a cached game writes no
   traces: docs/TESTING.md); `cmp` the two OUT folders: every other scenario must be byte-identical.
8. **Record what you learned**: claims (with `tests`), divergences, the `fighters.toml` line,
   `NETPLAY_BUILD_ID`, and the frontend test that drives the special (`frontend_<game>_specials`,
   `frontend_<game>_items`).
9. **Look at it.** `smdev shot GAME FIGHTER --special n` (our app) and `smdev trace GAME FIGHTER --play
   --p2 F --stage S` (the real game) give two pictures to compare.

### 6.1 A fighter in Smash 4 and Ultimate: write it once

Smash 4's MSC and Ultimate's lua are the same status programs over the same module API
(research/crossgame.md §16), so a fighter both games have gets its specials written once in
`engine/games/shared/` and run by each game through its own module ops, with its own data. Smash 4's
readable MSC is the spec; Ultimate's lua is read only for where it differs; Smash 4's bytecode stays
runnable as the oracle. Do this instead of steps 2–4 above for such a fighter.

1. **List the Smash 4 scripts.** `smdev script sm4sh F --msc-status` gives each status's lines (0 pre, 1
   main, 2 end, 3 init, 4 exec). Decompile them and what they call (`--msc N`, or `tools/sm4sh_msc_dec.py
   FILE A-B`). Note the common scripts they call and the globals they read (claim `sm4sh.msc.globals`).
2. **Put Ultimate beside it.** `probes/switch/status_funcs.py lua2cpp_F.nro` lists the registrations;
   `lua_status.py OFF` reads each; `nro_dis.py NRO OFF N` shows arguments the reader drops. Make the table
   of research/crossgame.md §16.1: *same*, *numbers*, *logic*. A logic difference becomes data (a work id
   that is 0 in the game without it) or an op (each game's own routine), never `if (game)`.
3. **Map the numbers.** `smdev params sm4sh F --vl` and `smdev params ultimate F --vl`: Ultimate's vl.prc
   names label Smash 4's columns. Each parameter gets a `ShfParam` per game (Smash 4's work-id form,
   Ultimate's `{group, name}`).
4. **Write the shared code**, `engine/games/shared/shf_F.[ch]`: a definition struct (status and motion
   kinds by role, work ids, terms, kinetic types, the parameters) and the status functions, transcribed from
   the MSC with `// ref: msc script_N; Ultimate +0xOFF`, through `ShfOps` only. A module call with no op
   yet: add it to `shf.h` and implement it in both games' ops (`sm4sh_shf.c`, `ult_shf.c`; or a documented
   no-op plus a divergence when Ultimate's module lacks it).
5. **Smash 4.** In `sm4sh_shf.c` add a `Sm4shShfFighter` row: the scripts it takes over, the status lines
   it checks, the hash of their bytecode (a mismatch prints it with `SM4SH_SHF_VERBOSE=1`),
   `init_settings` / `status_data` per role, the loop and substatus scripts. The natives its ops call must
   be bound (`tools/sm4sh_msc_survey.py --bound`).
6. **Ultimate.** In `ult_ft_F.c`: the definition (hash40s are `(len << 32) | crc32(name)`) and the
   dispatch through `ult_shf_enter` / `_exec` / `_main` / `_exit`, keeping what is Ultimate's module rather
   than the fighter's.
7. **Check against the oracle.** Write `tests/sm4sh/shf/F_*.txt` that reach the branches no trace does,
   each with `# base: TRACE` naming the trace whose start state it borrows. `bash
   tests/sm4sh/shf/oracle.sh build/sm4shsim` (ctest `sm4sh_shf_oracle`) runs each through the shared code
   and through the bytecode and wants the same bytes. For native-level differences, `sm4shsim --msc-trace`
   both ways (shared-code calls show pc 0) and diff without the pc column.
8. **Then as in steps 5–9**: traced scenarios in both games, suites before and after, `--rollback-fuzz 50`,
   `--snapshot-test`, claims (Ultimate behaviour no trace covers is `unverified` with the lua offset),
   divergences, `fighters.toml`, `NETPLAY_BUILD_ID`.

Worked example: Fox's blaster and reflector: `engine/games/shared/shf.h` and `shf_fox.[ch]`,
`engine/games/sm4sh/sm4sh_shf.c`, `engine/games/ultimate/ult_shf.[ch]`, `ult_ft_fox.c`, `tests/sm4sh/shf/`.
Pitfalls it showed: call common scripts through `sm4sh_msc_call` (which keeps natively run ones native);
read a global where the bytecode reads one; guard air-status checks that the status itself doesn't test;
an oracle script's base trace calibrates its stick.

## 7. Workflow B: port a stage

1. **See what we import.** `smdev stage GAME STAGE` prints the lines and their surfaces, spawns and
   respawns, blast zone and camera rectangle, and draws a PNG (floors green, ceilings orange, walls blue
   and purple, pass-through dashed, ledges magenta crosses, spawns blue, respawns teal). `--list` shows the
   stages the engine offers; others go through the game's own tool (`smdev stage brawl PICTCHAT_en`).
2. **Read the source.** `smdev extract GAME --ls STG` (Brawl), `--ls stage/melee/` (Smash 4), `smdev
   extract melee --ls Gr`. The stage logic is `src/melee/gr/gr*.c` for Melee and `src/gr/` plus `src/mp/`
   for SSB64. Brawl, Smash 4 and Ultimate have data only, so moving parts come from probe reads and bone
   animations.
3. **Register it.** The importer table entry, the frontend stage list (`engine/frontend/assetcache.c`
   `k<Game>Stages`; SSB64: `fsession.c` `kSSB64VSStages`), the model and lighting entry, and the music in
   `data/picks.toml` `[<game>.stage_tracks]`.
4. **Moving parts and hazards** are sim state in `World.stage` (StageState), animated by the game module
   each frame (Melee: `melee_ground.c`; Brawl: baked `BrawlStageMotion`). Hazards that are not ported get
   a divergence.
5. **Test.** Write `tests/<game>/stage_<name>.txt` and `rebirth_<name>.txt` (spawns, ledges, drop-through,
   the platform's phase) and record them with `smdev trace`. `frontend_picks` and `frontend_<game>` check
   the frontend side.

## 8. Workflow C: fix a bug

1. **Reproduce it as a scenario.** Write the input script (as in step 5 of §6) that shows it, or use an
   existing one; `smdev sim GAME NAME` gives the first differing tick and field. For a feel bug seen in the
   app, start from `smdev shot` and translate what you did into a script. The real game decides:
   `smdev trace GAME NAME`.
2. **Isolate it** with oracle feeding (ARCHITECTURE §5.1). `--feed hits` takes the contacts from the
   emulator's trace: if the fed run passes and the free one doesn't, the bug is in hit detection, not the
   reaction. `tracediff --exact-all` shows bit-level drift the tolerances hide; `--from-tick` and `--max`
   narrow the output.

   **When a field is off by a lag, use `tools/phasefind.py`** instead of trying orderings by hand: an
   article's position (previous tick's owner pose or this one? before or after the status change? which
   bone?), a hitbox end, a velocity a tick early or late. It finds the point of the tick at which the
   emulator's value is a value the sim has:

   ```
   tools/phasefind.py brawl --scenario sp_snake_cypher [--field items.0.pos] [--window 220 320] [--feed]
   tools/phasefind.py brawl --exp EXP.jsonl --sim SIM.jsonl --phases PH.jsonl --field p1.pos   # files already made
   ```

   `--scenario` finds `tests/GAME/NAME.txt` and the emulator trace, runs the sim (`build/GAMEsim`, or
   `--build DIR`), finds the ticks where the field differs, and runs it again with `--phases` over those
   ticks. Without `--field` it lists the differing numeric fields and explains the first three.

   The sim side is `GAMEsim --phases FILE [--phases-range A B]` (every sim, through the shared harness): a
   `sim_phase()` mark in `world_step` (and a few inside Brawl's fighter update) records the whole trace
   record after each stage of each entity, plus bones where the game has `GameModule.bones` / `bone_mats`.
   With the flag off a mark costs one null-pointer test. Stage names, in tick order: `begin`, `act:eN`
   (`act0..act3:eN` in Melee; `act.status:eN` is Brawl's status update), `stage`, `move:eN`, `collide.env:eN`,
   `collide.fix:eN`, `collide:eN`, `place:eN`, `grab:eN`, `detect:eN`, `resolve:eN`, `late:eN`, `end` (`eN` is
   the entity slot that just ran it).

   It tests, over the ticks where the sim is off (plus 6 either side): the sim's own field at t-3..t+3 at
   every stage; any other field of the same shape (plain or plus a fitted constant world offset); a point
   fixed in a bone's own axes; and the trace's own other fields at earlier ticks. It ranks by the fraction
   of ticks explained, then error, then simplicity, and prints e.g. `emu items.0.pos == sim p0.bone.57 at
   t:collide.fix:e0 .. t+1:act.status:e0: max error 8e-06, 100% of ticks 220-320`. Notes: hypotheses are
   held to half the game's absolute tolerance; rigid neighbours of a bone fit as well as the bone, so
   prefer a bone-space result, a zero offset, or the decomp; "No hypothesis explains it" means a different
   formula (read the decomp); if the game updates something inside a stage, add a `sim_phase(w, "name",
   entity_index)` mark there; a window needs the field to move (three distinct values).
   `tools/test_phasefind.py` (ctest `tools_phasefind`) runs it on a synthetic trace.
3. **Check rollback.** `--rollback-fuzz 50` and `--snapshot-test` catch state that isn't in the World
   (statics, pointers, feeds that don't rewind). For netplay, a desync shows when a replay is played back:
   `smpeer --replay PATH` checks the recording's per-tick checksums, and `--mutate TICK` is the negative
   control. Netplay e2e scripts are the last resort (§9).
4. **Find the specification.** `smdev ref GAME FUNC` (decomp games) or the game script and code (other
   games). Read the game's own probe fields (`probes/*/…_layout.h`, `probes/cemu/ADDRESSES.md`,
   `probes/switch/NOTES.md`) to see what a trace field really is. Before calling a documented mechanic
   contradicted, suspect the probe setup (items, ruleset, 1v1 multipliers).
5. **Decide against the threshold** (DESIGN §2.1). If our value is within tolerance and the cause is a
   float quirk (fused multiply-add, `frsqrte`) or undefined behaviour, write a divergence; don't add code.
   If a frame count, state or hit outcome differs, fix it.
6. **Fix, then run the regression bar.** Run the scenario, then the whole game's suite before and after
   (`SUITE_NOCACHE=1 tools/suite.sh -b build -o OUT_before GAME`, then `_after`, then `cmp` the files) and ctest. Update
   claims (`tests`), divergences and `NETPLAY_BUILD_ID` if synced state or behaviour changed.

## 9. Tests: what to run, what not to

- **ctest** (~11 s per tree): `cd build && ULTX=<repo>/tools/import/ultimate/target/release/ultx
  SDL_AUDIO_DRIVER=dummy ctest -j8`, the same in `build-fe`. Tests that need a game image print `SKIP` and
  pass without it.
- **Trace suites**: `tools/suite.sh -j 8 -b build -o OUT GAME...` (`all` runs everything; a few minutes).
  Not ctests, because the traces live outside the repo. Judge a change by `cmp` of OUT folders before and
  after (with `SUITE_NOCACHE=1`), not by the absolute count. A game whose sims and inputs already passed on this
  machine is reported from that pass in a second ("not rerun ... (cached)"): the pass cache, docs/TESTING.md.
- **The shared code's oracle**: ctest `sm4sh_shf_oracle` runs Fox's traced scenarios and the oracle
  scripts through the shared code and through Smash 4's bytecode (`SM4SH_MSC_BYTECODE=1`) and wants the
  same bytes (§6.1).
- **Frontend tests that run a game** (`frontend_<game>_specials`, `_items`, `frontend_pieces`,
  `frontend_xgame*`) are in ctest; `ctest -R frontend_brawl_specials --output-on-failure` runs one.
- **Not routinely.** The e2e scripts (`engine/frontend/tools/netplay_e2e.sh`, `room_e2e.sh`,
  `engine/session/tools/room_e2e.sh`) take ~25 minutes. Run them only when synced or netplay state
  changed, and say so when you skip them.

### 9.1 Accepted differences: stop and record, don't chase

When a scenario's only remaining difference is one of these, record a divergence
(`research/<game>/divergences.toml`), let the suite ignore that field for the scenario if needed
(`tools/suite.sh`), and move on. Don't spend effort proving or fitting them.

- **Leg IK and pose blends:** hurtbox ends off by up to ~1 unit for a few ticks (leg IK fades, the
  stand-to-crouch blend, dash-start legs, tails and hair chains) when the fighter's status, frame and
  position match.
- **Knife-edge contacts:** a hit that connects or misses by a hair (margin under ~0.05) landing one tick
  apart, or naming a different hurtbox of the same victim, when damage and knockback match.
- **One float step:** last-bit differences (FMA, rounding) that move a truncation or a knockback angle by
  one unit or one tick (DESIGN 2.1).
- **Known shared-engine gaps:** behaviour from systems we don't simulate yet: Brawl edge teeter and damage
  slide-off, Havok ropes and chains (whip swings, tether hooks), model constraints, Melee's pummel reaction
  (CaptureDamage), Lucas's slip dash. Cut the trace before it or ignore the field, and note the gap.
- **Final Smashes:** out of scope. Entrance animations are surveyed in research/entrances.md; Brawl's
  entrance articles are drawn as presentation props (brawl_entry.c).
- **Presentation-only details:** effect timing or scale within a few frames, tints, cosmetic articles:
  check visually against the emulator once, don't trace-match them.

Not accepted: a different status or status timing, position or speed off beyond tolerance, a missing or
extra hit, wrong damage, knockback or hitstun. Those are bugs; fix them or report them.

### 9.2 The standing check

`xgamesim --stand-list data/stage_select.toml` (ctest `xgame_stand`, about 30 s; needs every game's data,
else it skips) places a fighter on every floor of every rotation stage, sampled (each floor line's middle;
a long one's 0.2 and 0.8 too), first the stage game's own fighter, then one of each other game at the same
point and tick. A fighter stands when it lands, is idle 60 and 100 ticks later, is still on the same
floor, hasn't slid more than 0.5 on a static floor, and on a moving floor stays within 2 of where the
native fighter rode to. Each sample starts from a shadow match's saved state (`sim_save` / `sim_load`), and
the foreign runs copy the native run's stage state and gameplay RNG, so a stage's random parts move the
same for every fighter.

`--p GAME:FIGHTER` swaps a game's fighter (Mario by default), `--stand --stage KEY` checks one stage (the
stage select's key as the reports print it, or GAME:ID), `XG_VERBOSE=1` prints every sample,
`XG_STAND_TRACE=N` traces sample N. ctest `xgame_stand_mix1` / `_mix2` run it with Kirby, Pikachu, Donkey
Kong and Ganondorf in Mario's place. A failure is printed as `stand: FAIL <stage> line <n> (<x>, <y>)
<fighter>: <reason>`; the accepted ones are in `tests/xgame/stand_known.txt` (printed KNOWN). A point where
the native fighter itself doesn't stand is counted, not failed (far-out lines, drop-through scenery,
transforming stages' hidden forms). Run it after a change to the shared collision, the stage views or a
stage's moving parts.

### 9.3 The hit check

`xgamesim --hits --hits-all` (ctest `xgame_hits`, about 25 s; needs every game's data, else it skips) has
each game's attackers (Mario's normals, specials and throws; the command grabs; Marth as the sword) use a
move on their own game's Final Destination against a victim at a fixed distance: first the attacker's own
game's Mario (the baseline), then each other game's Mario in the same place. It records the hits, damage,
hitlag on both sides, how long the victim is held, the launch speed and angle, the distance travelled,
when it can act again, its state classes (sm_split.h) and a KO, a NaN, a bind pose or a hold drawn in the
victim's pose from before the grab. A foreign run fails on a miss, an extra hit, damage outside 0.6 + 12 %,
a hold that never happens or never ends, no launch where the baseline launched, a launch outside 0.55 ..
1.8 x the speed and 0.5 .. 2 x the travel, an angle more than 30 degrees off, an actionable time far
outside the baseline's, or a KO the baseline didn't have. A miss is retried at the move's other distances.

Options: `--atk GAME:FIGHTER`, `--vic NAME` (heavy: `koopa`, light: `pikachu`), `--moves a,b`,
`XG_VERBOSE=1`, `XG_PASS=1`. Failures print `hits: FAIL <attacker> <move> <victim>: <reasons>`; the
accepted and open ones are in `tests/xgame/hits_known.txt` (printed KNOWN). Run it after a change to the
boundary (sm_xhit.c) or a game's grab, throw or special-catch code. research/crossgame.md §24 has the
tables. The item moves (`turnip`, `bomb`, `grenade`, `banana`) run only when named (`--moves`);
`--hits-all` gives them to their own fighters.

`xgamesim --defend` (`--defend-all`, `--def GAME:FIGHTER`, `--src a,b`) is the defence check: a defender
(every counter, reflector and absorber the games simulate, and Mario catching a thrown item) uses its
special at several leads before an attack lands, first against its own game's attacker (the baseline),
then against each other game's. The sources are projectiles, two physical moves for the counters, and a
thrown turnip and bomb for the catch. A row fails when the outcome (hit, counter, reflect, absorb, caught,
defended) differs, a reflected shot doesn't change owner or doesn't hit its thrower, its damage or speed
ratio is far from the baseline's, a counter's strike is far from the baseline's, or the defender is KO'd.
Known rows live in `tests/xgame/hits_known.txt`; `XG_ARTS=1` traces the articles tick by tick.

## 10. Lessons from past work (all games)

- **Nothing takes the focus, nothing is audible.** App captures use `--screenshot`/`--shot-at`, which
  imply `--headless`. Emulators run through `--headless`/`--bg`/`emu_bg.py`. Pass `--no-pads` so a
  GameCube adapter is never claimed, and use `SDL_AUDIO_DRIVER=dummy`.
- **Never print an emulator's log.** Emulators can log sensitive material. Read only the probe's lines
  (smdev filters stderr; emu_match writes logs to files only).
- **Traces are numbers, emulator state is not.** Traces go in `build-sim` (gitignored, large). RAM dumps,
  extracted modules and disassembly stay in scratch or the cache root.
- **Byte-identical is the regression bar.** Take the baseline from a clean build of the base commit, and
  don't rebuild halfway through it.
- **Name things by id in feeds.** A fed contact must name an item or weapon by the trace's id; a feed
  keyed by list order passes free and fails under `--snapshot-test`.
- **The data beats the wiki.** Every community number is a claim; SSB64's blaster does 6%, not the wiki's 3%.
- **New scenarios find old bugs.** Write the scenario for the mechanic you touch and for its neighbours.
- **Worktrees have no `build-dolphin` and no ultx build.** `smdev trace` builds the Dolphin module fresh
  into `/tmp/smashengine/dev/build-dolphin`; `ULTX` points at the main checkout's ultx binary.
- **Design a new scenario in the sim before recording it.** meleesim / brawlsim want an expected trace,
  but only its first record and match clock matter for a free run: pass any trace of the same stage
  (`--trace .../hits_aerial.exp.jsonl --ticks N`), print states and positions, tune the inputs, then record
  once. A game randf the oracle table (brawlsim's `kRngSites`) doesn't name is the sim's own draw: a branch
  on it fails against the trace until the site is added.
- **Fast feedback first.** Targeted ctest and one scenario beat a 25-minute e2e. Show the change (a
  screenshot, a diff of traces) rather than only reporting it.

## 11. What isn't possible yet

- **Brawl, Smash 4 and Ultimate have no decomp.** Status logic is read from disassembly (Brawl: a RAM dump
  + `BrawlFuncMap.map`; Ultimate: the game's module code) or interpreted (Smash 4's MSC bytecode). Each
  needs its own scenario before the code can be trusted.
- **Smash 4's MSC interpreter** binds only part of the natives the cast uses (`tools/sm4sh_msc_survey.py`
  lists the missing ones).
- **Stage hazards**: Melee's Kongo barrel and Klaptrap, Smash 4's normal-form hazards, Ultimate's moving
  parts (bound but not animated), Brawl's Yoshi's Island tilt and Lylat sway are not ported.
- **Mixed matches play on every stage** (research/crossgame.md §17): another game's moving floors carry,
  remap, link and run their scripts by the stage's game's rules (`EnvRules.line_speed`, `line_contact`;
  `env_floor_carry`). `xgamesim --inputs ride --stocks 99` is the survey tool for a new stage.
- **Cross-game stage geometry** is a derived view (`MatchAssets.view`); `smdev stage` shows the stage in
  its own game's units.
- **Smash 4 and Ultimate `--play`** can't set costumes, stocks or the CPU level, and Ultimate's demo route
  takes exactly two fighters.
