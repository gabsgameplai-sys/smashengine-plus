# Fuzzing our sims

*Tools: `tools/fuzz/smfuzz.c` (the fuzzer, one match per run), `tools/fuzz/fuzz.py` (the roster in
parallel, triage, the report), `tools/fuzz/known.toml` (accepted findings), `smdev fuzz`.*

Trace scenarios check what a script can reach and playtests find the rest by hand. The fuzzer sits between them: it
plays every move of every fighter many times over, fast and headless, and watches for the states players keep
reporting: a fighter that can't act after a move, a fighter drawn in its bind pose (the T-pose), an article or an
effect left hanging in space, NaNs and crashes, and a match that doesn't replay to the same state. It only reads the
sims. It never changes what they compute, and it needs no emulator, only the game data the engine already loads.

## 1. Run it

```sh
tools/dev/smdev.py fuzz melee                          # the whole roster, 3 seeds each, 8 processes
tools/dev/smdev.py fuzz ultimate --fighters fox,mario --seeds 6
tools/dev/smdev.py fuzz brawl --budget 5m              # stop starting runs after five minutes
tools/dev/smdev.py fuzz all                            # every game in turn
tools/dev/smdev.py fuzz melee --replay FILE            # play a finding's script again (with its oracles)
tools/dev/smdev.py fuzz melee --replay FILE --shrink softlock:0xDB   # shorten it toward that finding
```

`smdev fuzz` runs `tools/fuzz/fuzz.py`, which runs `smfuzz` once per (fighter, seed). The report goes to
`$SM_CACHE_DIR/pb_fuzz/reports/<game>/` (`$SM_CACHE_DIR`, or `--out`):

- `report.md`: the run's numbers, then one row per cause, most severe first, each with the fighters it was seen on,
  how often, a sample detail (and the other oracles the same incident tripped), and its repro script; then the lower
  confidence rows (long-lived objects, long statuses, status loops, SSB64's and Smash 4's missing clips: often by design), the repro
  commands of the top rows, and the coverage gaps (recipes that never changed the fighter's status);
- `findings.jsonl`: the same rows as JSON;
- `scripts/`: the full input script of every run that found something; `repro/`: the top rows' scripts, shrunk.

A whole game's roster takes seconds to minutes on 8 processes (§6). Nothing opens a window or makes a sound.

A sanitizer build finds memory errors and undefined behaviour the plain one survives (a separate tree, on the cache
drive; fuzz.py stops each run at the first report and files it as `sanitizer`):

```sh
cmake -S . -B $SM_CACHE_DIR/pb_fuzz/build-asan -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  "-DCMAKE_C_FLAGS=-fsanitize=address,undefined -fno-sanitize=alignment -fno-omit-frame-pointer" "-DCMAKE_EXE_LINKER_FLAGS=-fsanitize=address,undefined"
cmake --build $SM_CACHE_DIR/pb_fuzz/build-asan --target smfuzz
tools/fuzz/fuzz.py melee --bin $SM_CACHE_DIR/pb_fuzz/build-asan/smfuzz --no-determinism
```

(`-fno-sanitize=alignment`: an article's block is read in place from `Entity.game_ext`, a byte array whose offset in
the Entity isn't 8-aligned; harmless on the targets we build for, and aligning it would change the sim state layout.)

One run by hand, with every tick of the fighters and objects on stderr from tick 4600 to 4700:

```sh
build-fe/smfuzz --game melee --p kirby --seed 1 --trace 4600:4700
build-fe/smfuzz --replay FILE --trace 4600:4700
```

## 2. What a run does

The roster is `data/fighters.toml`'s for the game: every playable fighter not marked broken, forms included as their own
picks (Sheik, the Pokemon), partners not (Nana comes with Popo). Brawl's Pokemon Trainer plays Squirtle, as the character
select does.

A match of the fighter against itself on a flat stage of its game (SSB64 Dream Land, Melee and Brawl Final
Destination, Smash 4 Ω, Ultimate Final Destination), 99 stocks, no countdown. Port 0 plays **recipes**: short input
sequences that cover the moveset (jab, the jab combo and rapid jab, the three tilts, the dash attack, the smashes
tapped, with the C-stick and charged, every special on the ground and in the air in each direction, held, twice and
cancelled, grabs, pummels and the four throws, shield, rolls, the spot dodge, jump and grab out of shield, the taunts (each direction), dash, walk and run turns, crouching and crawling, shield presses through hits (techs),
the fighter's own items (made with a special, thrown each way, dropped and picked up again: Peach's turnips, Link's
bombs, Diddy's banana), a full hop with each aerial, air dodges, a short hop with a fast fall, the ledge (caught, held,
then each getup at once or late, a ledge jump into an aerial, dropped and regrabbed or recovered), recoveries from off
the stage with the up special, the side special and an air dodge, the footstool (falling onto the opponent's head),
the platforms (dropped through, with an aerial, out of shield) and stretches of random mashing. Each recipe starts with the fighter placed where it needs to be (on the stage
facing the opponent, at a ledge, off the stage), through the playtests' *place* (`sim_place_fighter`).

Besides the seeds on the flat stage, each fighter plays one seed (50) on a stage of its game with drop-through
platforms (SSB64 Dream Land, Melee and Brawl Battlefield, Smash 4 Battlefield, Ultimate Battlefield: the platform
recipes skip themselves elsewhere), and Kirby meets three other fighters of the roster (seeds 100 on: his copy hats).
`--platform-seeds` and `--mixed` set how many.

The seed draws the recipes' order and small timing shifts, and picks port 1: a **dummy** standing in range, the CPU
players' brain at level 9 (`engine/frontend/cpu.c`), or a **masher**. Hits, hitstun, grabs, throws, KOs and
respawns happen on both sides, and the oracles watch both.

After each recipe the fighter gets no input until it looks free, and is then **probed**: the state is saved, a few
branches are played from it for 40 ticks (jump, shield, a stick each way, up, an attack, and nothing), and the state
is restored. If some branch differs from doing nothing, input still works and the next recipe starts.

Everything is deterministic: a finding is reproduced by (game, fighters, stage, seed), and every run that finds
something writes its inputs as a script: the tests' scenario lines (`<tick> <port> <buttons> <sx> <sy> <cx> <cy>`,
ticks from the match's first, every port), the same lines `$SM_DEMO_SCRIPT` reads, plus `place` and `probe` lines.
`--replay` plays one with the same oracles (a recorded probe that finds its fighter reviving or out of stocks is skipped, as a
live run never probes one there: an engine change can move a replayed match onto an earlier KO); `--shrink ORACLE:STATUS` neutralises stretches of its input (halves,
quarters, ... down to 32nds) as long as the finding still shows, and writes what is left.

## 3. The oracles

Each is a cheap check of the World between two steps (`oracles()`, `fx_oracles()` in smfuzz.c). The state classes
come from each game's split rules (`GameModule.split->klass`, sm_split.h), so the checks are the same for every game.

| oracle | what it means |
|---|---|
| `softlock` | after a recipe, every probe has matched doing nothing for 600 ticks while the fighter was in none of hitstun, hitlag, held, thrown, dead, reviving, the entrance or shield stun |
| `frozen` | status, motion, animation frame and position all unchanged for 180 ticks with nothing pressed and out of hitlag (not standing, crouching, shielding, on a ledge, down, held, dead) |
| `stuck_status` | one status for 1200 ticks (standing and crouching aside) |
| `long_status` | (fuzz.py) one fighter's longest stretch in a status shared by 3+ fighters is 6x the roster's median and at least 600 ticks |
| `frozen_air` | airborne and not moving for 240 ticks (not held, not on a ledge) |
| `held_orphan` | held or thrown for 400 ticks with no fighter grabbing or attacking |
| `stuck_hitlag` | hitlag over 90 ticks |
| `status_loop` | 40 status changes within 300 ticks of no input |
| `bind_pose` | the pose the renderer draws is the skeleton's rest pose (at most 2% of the joints off it) while the fighter isn't hidden, dead or entering; or the motion's clip is missing where a missing clip shows the rest pose |
| `motion_missing` | SSB64, Smash 4: the motion's clip isn't loaded (the last pose is held instead) |
| `obj_orphan` | an article or item whose owner is gone, 30 ticks on |
| `obj_long_lived` | an article or item alive for 1800 ticks |
| `obj_stuck` | an article or item that hasn't moved for 600 ticks, 60 units or more from every fighter |
| `obj_off_blast` | an article or item past the blast zone (and 20 more units) for 60 ticks |
| `fx_nan`, `fx_off_blast`, `fx_stuck` | the same for what the effect adapters draw (below), each triangle on its own; past the blast zone not while a fighter is dead or reviving (a KO's blast is drawn from the blast line out) |
| `fx_long_lived` | an effect instance alive 1800 frames, by its name where the adapter names them (Brawl's group ids, Ultimate's effect names) |
| `lag_overrun` | landing lag for 100 ticks, or a flinch (hitstun short of tumble, from its last hit) for 150 (SSB64, Melee: the hitstun the hit set, plus 90): longer than any game's table |
| `facing_flip` | the facing changed in the middle of a status that doesn't turn (10 ticks in and on; not a turn, a hit or its hitlag, a grab, a throw, a roll, a jump, the ledge): the mirrored-taunt and snap-back class |
| `teleport` | moved over 40 canonical units (x + y) in one tick (80 in a flinch), out of a place, a form taking over, the ledge, a grab, a throw or a launch (tumble at these percents goes faster by design, and its speed carries into the status that leaves it: a step no larger than the tick before's within 60 ticks of a tumble): the Yoshi up-B class |
| `stuck_invuln` | intangible or invincible (the body or every hurtbox it uses) for 60 ticks while standing, walking, running or falling, 240 ticks past a revival |
| `unseen_free` | the model not drawn (the adapter's pose `hidden`: Ultimate's `VisibilityModule::set_whole(false)`, an egg, a limbo) for 120 ticks while standing, walking, running or falling, 240 ticks past a revival: a hide whose show never ran |
| `release_stuck` | let go by its grabber (or out of an egg) and 480 ticks on hasn't acted, been hit, lain down or died |
| `anim_snap` | the whole body (the top joint and half the joints) turned over 100 degrees in one tick of one motion, 12 ticks into it and its status, as drawn (Brawl's, Smash 4's, Ultimate's renderers' own world matrices; Melee's pose holds the facing); not in a flinch or just after a hit (a hit from behind or Mario's Cape turns the body), not at a special's own turn window: the DK turn snap class |
| `prop_missing` | a prop the draw code decides from the fighter's state has nothing to draw (Ultimate: Kirby's copy without a hat in the hat table, Steve's tool of a material with no model) |
| `unrealised_fx` | (lower confidence, Ultimate) an effect, sound, article or visual request of the game's scripts or status code that nothing handles, whose asset isn't found, or that never draws (§9) |
| `cam_nan`, `cam_offscreen`, `cam_stuck` | the game's own match camera (Melee's, Brawl's: `matchcam.h`, run headless as the app runs it) went non-finite, left a fighter on or about the stage outside a 16:9 frame for 90 ticks, or held still 600 ticks while the fighters moved 120 units |
| `nan` | a non-finite or huge position, velocity or percent, fighters and objects |
| `nondeterminism` | the run replayed from its recorded inputs without the probes, and its second half again from the halfway snapshot loaded into a fresh Sim, ends on another state hash (checked every 16 ticks) |
| `crash`, `hang`, `error` | (fuzz.py) the run died on a signal, a tick took over 30 s (or the run its time limit), or it exited with an error |

**The pose.** Every game's renderer poses its fighters from the sim's own bones (`engine/frontend/app/models.c`), so
the check needs no renderer: `fuzz_adapt.c` takes the local pose the game draws (Melee's `Entity.pose`, Brawl's motion
clip on the rest pose, Smash 4's `sm4sh_pose_local`, Ultimate's `ult_pose_local`) and counts the joints off the
skeleton's rest pose. SSB64 keeps its joints' last values when no clip plays, so only a missing clip is reported.

**The effects.** `fuzz_vfx.c` builds the same effect adapters the app builds (`effects.c`: each game's own, the house
effects for the rest), feeds them the match's cosmetic events through the session's hooks, and draws them every 4
ticks with a fixed camera into a draw list. Its GPU is a stand-in that hands out handles and uploads nothing, so every
adapter draws what it would on screen. Stage effects are left out: they stand still far from the fighters by design.
The probes' branches emit no effects.

**The proofs.** `smfuzz --inject fx_stuck` (or `fx_off_blast`) is a test hook: it plants a drawn point where the oracle
must see it, through the oracle's own judgement. The ctests `fuzz_inject_fx_stuck` and `fuzz_inject_fx_off_blast` fail
when the oracle no longer reports it.

**Ultimate's own statuses.** A fighter's statuses from 0x1E0 share their numbers across fighters and have no names the
engine keeps, so the report names them by the motion they play (`fuzz_adapt.c`: the motion's label, lower case, from the
bundled `data/ParamLabels.csv`) and folds one special's motions into its family (`special_hi*`): one cause that shows in
several fighters' up specials is one row listing them.

**Incidents.** One cause often trips several oracles (a throw that freezes: the thrower's softlock, the victim frozen,
then stuck). fuzz.py files every finding less than 1500 ticks after a more severe one in the same run under it (the
report's "with:"), and groups the rest by (oracle, status, object kind) across the roster (a `facing_flip`, `anim_snap` or `teleport` seen on one fighter alone in three statuses or more is one row: one cause of that fighter's, Brawl's Nana turning in every status). The fuzzer puts a fighter
stuck in one status (or frozen) back on the stage so one incident doesn't spoil the rest of the run; findings in the
300 ticks after it does are not reported.
## 4. Known findings

`tools/fuzz/known.toml` lists findings that are accepted: by design in the game, a recorded divergence, or the fuzzer's
own blind spot. Each entry matches by fnmatch patterns and needs a reason:

```toml
[[known]]
game = "melee"
oracle = "frozen"
fighter = "yoshi"
status = "GuardHold"          # the status name, or its number
reason = "Yoshi's shield holds the egg's frame while the button is held"
```

Fields: `game`, `oracle`, `fighter`, `status`, `what` (an object's kind: `article kind 3`), `motion`; absent fields
match anything. A known finding is left out of the report (its count is in the header). Add an entry only with a
reason someone else can check; a bug stays in the report until it is fixed. A bug that is still open but would trip a
regression script gets an entry with `open = true`: the regression scripts and `--expect-clean` skip it, the report still
lists it.

A fixed finding keeps a shrunk repro as a regression test, in either form:

- `tests/fuzz/<game>/<name>.txt`, with a first comment line saying what it guards, is the ctest
  `fuzz_regress_<game>_<name>` (label `fuzz`): `tools/fuzz/fuzz.py GAME --regress-script FILE` fails on any finding the
  replay shows, the lower-confidence oracles' included, except known.toml's.
- `tools/fuzz/regress/<game>/*.txt` (a hand-written script or a repro cut at the finding) with a line
  `# regress: until T, expect no ORACLE[:STATUS]`. `fuzz.py GAME --regress` replays each to tick T and fails if it trips
  that oracle again; ctest runs it as `fuzz_regress_<game>` (label `fuzz`). `fuzz.py GAME --replay FILE --expect-clean`
  replays one script with every oracle.

Shrink a repro against the build that still has the bug (`smfuzz --replay SCRIPT --shrink ORACLE:0xSTATUS --write OUT`)
and check that the script fails there and replays clean on the fixed build.

## 5. Adding an oracle, adding a game

An oracle is a check in `oracles()` (per tick, per entity, after the step) or `fx_oracles()` that calls
`find(w, tick, "name", entity, what, fmt, ...)`: the first occurrence of each (oracle, fighter, status, motion, what)
is printed with its tick, the rest counted. Add its name to `SEVERITY` in fuzz.py (the report's order) and a line to
the table above. Keep it cheap (it runs every tick of every run) and keep false positives out: run a game's roster,
read a sample of what it reports with `--trace`, and tighten it until most of what it says is real. Fix a false
positive in the oracle rather than allowlisting it.

A game plugs in through one `FuzzAdapter` in `fuzz_adapt.c` (its status names, motion, frame, pose), its effect
adapter in `fuzz_vfx.c`, its kind and stage names in smfuzz.c (`kind_of`, `stage_of`) and its split rules'
`klass` (sm_split.h), which the state checks read.

## 6. Numbers and limits

Speed, one process, effects and the determinism check on: SSB64 about 40,000 ticks/s, Melee 20-30,000, Smash 4
20-25,000, Brawl about 10,000, Ultimate about 4,000. The default pass (3 seeds per fighter, plus a platform seed and
Kirby's mixed matches) takes seconds for SSB64, Melee and Smash 4 on 8 processes, a minute or two for Brawl and
about ten minutes for Ultimate. Shrinking the top rows adds up to a minute (each shrink stops after 60 s). A sanitizer
build runs about 3x slower.

`obj_long_lived` and `obj_stuck` are mostly items at rest by design (hence the lower-confidence section and
known.toml); the others are mostly real bugs.

What the fuzzer doesn't see:

- The common items outside the three games that have a spawner (§10), assist trophies and Poke Balls, Final Smashes.
- The camera of SSB64 and Smash 4 (their frontend framing is the debug follow-all one; Ultimate's and Brawl's cameras
  are covered).
- A prop's model itself (models.c needs a GPU; the oracle checks the state the draw code decides from).
- The effect identity of SSB64's, Melee's and Smash 4's adapters (no instance table to read; they are seen only where
  they draw), wall techs, and the app's interpolation.
- Interactions and mixed-game matches are §8's.

False-positive classes the oracles already excuse (so a new row is rarely one of these): a grab's hold waiting for the
throw, a buried, egged, sung-to or disabled fighter held by nobody, form changes and a body coming back into the World,
launches and throws at these percents, a special's own turn window, a move begun again out of its cancel window, a
partner taking its leader's facing, a status left and begun again within a tick, and a game's turn module turning the
facing at its middle step.

## 7. Fixed findings as tests

A fixed finding keeps its input as a test (§4). The cut script keeps the `place` and `probe` lines up to that tick, so
it plays exactly as the run that found it did.

A third form, for findings from the cross-game runs: `tests/<game>/fuzz/*.txt`, a finding's input script cut a little
past the tick it fired at, with one or more `# expect-none ORACLE:STATUS` lines (STATUS a number or a name, `*` any).
`fuzz.py GAME --regress-expect-none` replays each and fails if it shows any of them again; ctest runs it as
`fuzz_expectnone_<game>` (label `fuzz`).

For an Ultimate finding, `SMFUZZ_LUA_TRACE=FILE smfuzz --replay SCRIPT --trace A:B` also writes the interpreter's
trace (every native call, comparison and agent change of the status code) over the ticks of `--trace`. A status stuck
on the interpreter is most often a `missing native` (the line on stderr: the call faults the whole status function
every tick, so the status never reaches its own `change_status`), a nested agent table, or a status the engine runs
neither interpreted nor by hand (`status N (?) not implemented`). A missing native rarely comes alone: the status that
faulted on one often asks its siblings on the next frame, so list the module's imports before binding one and bind
every unbound sibling in the same change.

## 8. Interactions: stage, character, article; and between games

The base runs play one fighter's moves against a mirror match on a flat stage. The interaction families play what
happens where two systems meet, and the same families across games.

```sh
tools/dev/smdev.py fuzz melee --interact stage          # every fighter on every stage of the game
tools/dev/smdev.py fuzz brawl --interact char --seeds 4 # each fighter against opponents drawn from the roster
tools/dev/smdev.py fuzz ultimate --interact item
tools/dev/smdev.py fuzz all --cross --interact all --pairs 3      # every ordered pair of the five games, 3 matches each
tools/dev/smdev.py fuzz melee --cross --games melee,ultimate      # only those games paired
build-fe/smfuzz --game melee --p fox --opp brawl:mario --stage ultimate:battlefield --interact item --seed 1
```

`smfuzz --interact FAMILY` swaps the recipe list; `GAME:NAME` in `--p`, `--opp` or `--stage` names another game's
fighter or stage (a mixed match: the match key carries each port's game, as `xgamesim` builds them). The report goes to
`reports/<game>-<family>/` or `reports/cross-<family>/`; a mixed match's findings name the fighter with its game
(`melee:fox`) and carry `"cross": true, "games": "melee>brawl@ultimate"` (port 0's game, port 1's, the stage's). The
recorded script keeps the family and the `GAME:NAME` names, so `--replay` and `--shrink` work on it as on any other.

**The families.** Each recipe begins with a place; the starts here are the ledge from the stage side (`RS_EDGE`), off the
stage beside its wall (`RS_WALL`), under the stage (`RS_UNDER`), a random floor of the stage (`RS_FLOOR`: moving floors,
slopes and platforms), beside the side, top and bottom blast zones, the opponent hanging on the ledge first (`RS_TRUMP`:
a ledge trump, `RS_GUARD`: an edge guard) and 45 units apart (`RS_FAR`: projectiles).

- **stage** (`kStageRecipes`, plus the base ledge, recovery and platform recipes): the edge (dash attack, smashes, a
  roll, every special, walking off), the wall (up and side specials and air dodges into it, wall jumps, a projectile
  into it), the stage's underside, every floor (idle on moving floors, mashing, dashing, dropping through), and the blast
  zones (recovering from them, falling past them). fuzz.py plays each fighter on the game's stages in turn
  (`smfuzz --list-stages GAME`: hazards and moving stages included).
- **char** (`kCharRecipes`, plus the base ground, aerial, grab, footstool and mash recipes): each recipe draws a
  **target state** for port 1 (`TG_*`): standing, shielding, crouching, jumping, attacking, in its neutral, side, up or
  down special, holding a reflector, grabbing, teching, spot-dodging, mashing, the CPU, or hanging on the ledge. Chained
  recipes leave the target in the state the first move put it in (buried, asleep, frozen, down, grabbed again) for the
  second. fuzz.py draws the opponent from the roster by the seed (sampled pairs, repeatable).
- **item** (`kItemRecipes`): shots held, tapped, charged and spammed, the fighter's own items thrown each way, dropped,
  picked up and fired, and held while hit, shielding or grabbing, against a target shielding, reflecting, countering,
  firing its own (article against article), jumping or attacking (a hitbox against an article); and the other way round
  (`RF_RECV`: the target fires and this fighter reflects, counters, shields, jabs, trades or walks in).

After each recipe the target is probed too (char and item): the next recipe waits for both fighters to answer input, so
a target left in a state its game can't end is a `softlock` of port 1.

**The oracles** (on with a family or in a mixed match only; `ix_oracles()` in smfuzz.c):

| oracle | what it means |
|---|---|
| `floor_through` | the feet went from above a solid floor to 4 units below it in one tick (the floor as the fighter's game sees the stage; a moving part's line where it was last tick) |
| `wall_through`, `ceil_through` | the body's middle went 4 units into a wall's solid side, or up through a ceiling, in one tick (the ledge and 60 ticks after it, holds, throws and jumps over 40 units aside; a push back out isn't one) |
| `ground_no_floor` | grounded for 10 ticks on a floor line that isn't there, or 3 units and more off it |
| `ko_missed` | past a side or the bottom blast zone and 20 units for 30 ticks, neither dead nor reviving (past the top a fighter is KO'd only rising fast or launched, by each game's own rule) |
| `hit_insane` | a damage outcome with a non-finite or impossible value (damage over 500, knockback over 5000, a launch over 600 units a tick, hitstun over 1500, hitlag over 60); `what` is `cross` across games |
| `xg_kb_zero` | (low confidence) a hit across games of 3% and more that gave no knockback |
| `xhold_bad` | a hold across games (`World.xholds`) whose held fighter isn't held, is 60 units from its holder, or that lasts 1500 ticks |
| `catch_orphan` | in a hold's class for 300 ticks with nobody held |
| `obj_owner_bad` | an article whose owner is itself or no fighter, article or item |
| `reflect_bad` | an article reflected 4 ticks ago still flying at its reflector under its old owner |

In a mixed match every check reads each entity in its own game's units (the stage view of its game) and by its own
game's adapter; the camera checks scale each fighter into the stage's game's units (as `matchcam.c` does); the effect
adapters of every game in the match run together. The main floor and platforms are read again every 30 ticks (a moving
stage: Poke Floats, Rainbow Cruise).

**Proofs and tests.** `fuzz_inject_floor_through`, `fuzz_inject_ground_no_floor` and `fuzz_inject_hit_insane` plant
their case through the oracle's own judgement. `fuzz_ix_<game>_<family>` (stage, char, item) and `fuzz_ix_<game>_cross`
run 4000 ticks with the determinism check, require hits where the fighters meet, and record and replay a script
(`fuzz.py GAME --smoke --interact F [--cross]`).

**Not covered.** A third fighter (a target in another fighter's grab, doubles partners: the matches are two ports; Ice
Climbers' Nana is the only partner seen), and a held item's status without its item (each game keeps the link in its
own block; no adapter reads it).

## 9. The missing-request audit (Ultimate)

The oracles above see what exists and misbehaves. Playtests keep finding what never appears: a special without its
effect, a full charge without its sound, a weapon without its trail. The audit counts every request the game's own
scripts and status code make for an effect, a sound, an article or a visual change, and what became of it:

| class | meaning |
|---|---|
| realised | drawn (an effect set put triangles in the draw list), played (a sound label a bank has), spawned (an article the engine simulates) |
| unbound | nothing handles the call: an effect-script command ult_vfx.c has no reader for, a native bound to a no-op or missing, an article id with no weapon definition, a game-script call no source names |
| unresolved | handled, but the asset isn't in the data as loaded (an effect set no package has, a label no bank has) |
| unrealised | resolved, but nothing reached the draw list: an effect set that drew nothing while placed for two draws or more, one emitter of a drawn set (`SET/emitter`: mesh, ribbon and child emitters ult_vfx.c doesn't draw yet), or a weapon's own effect and sound scripts (the engine loads a weapon's game scripts only) |
| by design | a query the engine answers with a default (`is_*`, `get_*`), or a known.toml entry (below) |

```sh
tools/dev/smdev.py fuzz ultimate --audit                       # the roster, 2 seeds each (the CPU and a masher)
tools/fuzz/fuzz.py ultimate --audit --audit-reuse              # classify the last run's lines again (known.toml or the sources changed)
SM_ULT_AUDIT=/tmp/audit.jsonl build/ultimatesim ...            # any program that loads Ultimate: the tally at exit
```

**How.** `engine/games/ultimate/ult_audit.{h,c}` keeps a table of (category, class, fighter, motion or status, name,
asset hash, site) with counts. It is off unless a tool turns it on (one branch per hook when off) and it writes
nothing the sim reads: the sim's bytes are the same with it on. The hooks: the effect scripts' commands as
`ult_vfx.c` walks them (`scan_script`), each effect start and each instance's draws, the sound thread's calls
(`ult_sound.c`), every game and expression script call of the cosmetic, article and unclassified families
(`ult_game.c audit_script_op`), article generation (`ult_article_generate`), every native of the Effect, Sound,
Visibility, Model, ColorBlend, Glow, Article and Slow modules the status code calls (`ult_lua_audit_native`: by whether
its binding is one of the no-op functions) and every missing native. smfuzz resolves the played sound labels through the
game's own audio adapter (nothing plays). A game-script call counted as `requested` is decided offline: handled when the
sources name it as a quoted string or by its CRC-32 constant.

`smfuzz --audit` prints the seed's tally as `{"type":"audit"}` lines; `fuzz.py --audit` runs the roster, names the hashes
(data/ParamLabels.csv, the lua constants' article ids) and writes `audit.md` (the ranked table: the causes by the
fighters they touch, then their moves; the partly drawn sets apart), `audit.jsonl` and `raw.jsonl` to
`$SM_CACHE_DIR/pb_miss_audit/ultimate/`.

**The oracle.** `unrealised_fx` (lower confidence, presentation only) reports the first time a seed sees an unbound,
unresolved or unrealised request (the partly drawn sets are left to the audit's table), named by `what` =
`CATEGORY CLASS NAME` (`effect unbound macros::EFFECT_FOLLOW_WORK`) and grouped across the roster by it. It is on for
every Ultimate match (`--no-audit` turns the hooks off); the regression replays (`--regress-script`, `--expect-clean`)
don't fail on it. By-design requests are known.toml entries with `oracle = "unrealised_fx"` and a `what` pattern: pad
rumble, the match camera's quakes and cut-in zooms (the frontend doesn't run Ultimate's camera), a handle stored in a
work int. The ctests: `fuzz_inject_unrealised_fx` (`smfuzz --inject unrealised_fx` plants an unresolved effect at tick
100; the finding must come out) and `fuzz_audit_smoke_ultimate` (a short audit must classify both realised and unbound
requests).

What it can't see: a request made and drawn wrong (a rotation, a colour, a model drawn as a sprite), a request the
recipes never reach (a charge held longer than a recipe holds it), and anything asked by code the engine ports by hand
instead of interpreting (those statuses make no native calls).

### 9.1 Smash 4: the MSC's unbound natives

Smash 4's statuses run as MSC bytecode (sm4sh_msc.c) and ask the game for everything through natives (`sys ID` with a
selector). A native no bindings file answers warns once per match (`sm4sh msc FILE: sys 0xID selector 0xSEL (N args) not
bound (status 0xS)`) and returns 0; unlike Ultimate's interpreter it does not abort the script, but the 0 takes whatever
branch the bytecode puts after it. The audit tallies those lines and the articles a fighter's data doesn't define
(`sm4sh: F's article N isn't loaded`):

```sh
tools/dev/smdev.py fuzz sm4sh --audit                  # the roster, 2 seeds each -> $SM_CACHE_DIR/pb_miss_audit/sm4sh/audit.md
tools/fuzz/fuzz.py sm4sh --audit --audit-seeds 3 --fighters dedede,cloud
```

The table is per cause (sys id and selector; category effect = sys 0x1C, sound = 0x1E, article = 0x20, else gameplay),
by the fighters that reached it, with their statuses. The ctest `fuzz_audit_smoke_sm4sh` audits six fighters and fails
when a native of the roster-wide table comes out unbound again.

## 10. The match's items, the cross-game paths, the stage cycle, moving stages

Four families for what the earlier ones never reach: the match's own item spawner, the cross-game paths of command
grabs, counters, reflectors, absorbers and thrown items, the stage cycle of crossgame §23, and the stages with moving
parts under other games' fighters. Every run keeps the determinism check and every oracle of §3 and §8.

```sh
python3 tools/fuzz/fuzz.py melee --interact pickup                  # every fighter, the spawner on (SSB64, Melee, Smash 4)
python3 tools/fuzz/fuzz.py all --interact xpath --pairs 3           # every ordered game pair, each game's grabbers and counterers
python3 tools/fuzz/fuzz.py all --interact cycle --pairs 3           # mixed matches whose stage changes mid-match
python3 tools/fuzz/fuzz.py all --interact moving --pairs 3          # each game's moving stages, other games' fighters on them
build-fe/smfuzz --game melee --p fox --opp falco --interact pickup --items 5 --seed 1
build-fe/smfuzz --game melee --p fox --opp ssb64:mario --stage melee:battle --cycle ssb64:pupupu,brawl:BATTLEFIELD --cycle-every 300 --cycle-defer 40
```

**smfuzz options.**
- `--items N` turns the match's item spawner on at rate N (1..5, `MatchRules.items`). SSB64 (ssb64_item.c), Melee
  (melee_itco.c) and Smash 4 (sm4sh_item.c) have one; Brawl and Ultimate have none (Ultimate's items setting only
  changes a damage factor), so the family runs on those three. The script records `items_on N`.
- `--cycle GAME:STAGE,...` adds stages after `--stage` to the stage cycle (`sim_cycle_enable`, crossgame §23); `--cycle-every T`
  is the swap's period (default 600), `--cycle-defer D` the most ticks a swap waits for a safe moment before it is forced. The
  script records `cycle SPEC EVERY DEFER`. A cycle makes the match a mixed one; the camera oracles and the effect checks
  read the stage in place (`stage_game_now`), and each swap re-reads the stage's lines for placement.
- `--no-probes` runs without probes (their save, branch and restore), to tell a probe-made state change from a match's own.
- `SMFUZZ_LOCKSTEP=1` on `--replay`: a second sim with no probes steps beside the first and the two Worlds are compared byte
  for byte every tick; the first difference prints `smfuzz: lockstep: tick T differs at World+N (entity ...)`. A regress
  script with `expect no nondeterminism` runs in lockstep.
- A crash writes the run's script (`..._crash.txt` next to the scripts) before the process dies, so a crash has a repro.

**Recipes.** `--interact pickup` (kPickRecipes): pick an item up and throw it four ways and with the C-stick, drop it,
swing it (jab, tilt, dash attack, up smash), shoot it on the ground and in the air, air throws and air drops, carry a heavy
item walking and turning, and hold one through a shield, a hit, a special, a grab, a taunt, a roll, a dash, a jump and a
mash. They start from `RS_ITEM`: the fighter is placed 8 units short of a spawned item that has rested 8 ticks, facing it
(waiting up to 600 ticks for one), the opponent beyond it. `--interact xpath` (kXpathRecipes): command grabs from
the side, up and neutral specials (and swallows), held and thrown; counters on down, neutral and side specials, twice and
in the air; reflectors, capes and absorbers against a shot from afar; catching a thrown item; item throws, smash throws,
up throws and drops at the other fighter; Link's and Snake's grenades; a close mash. The `TG_ITEMTHROW` target pulls an
item (B down) and throws it at the fighter every 40..43 ticks, a smash throw every other time. `RF_WIDE` (0x20) jitters
every step's start by 0..39 ticks, so the pairs meet at random moments.

**Jobs (fuzz.py).** `pickup`: every fighter of the game, `--items 3..5`, two passes. `xpath`: every ordered game pair,
fighters drawn from each game's grabbers, counterers and reflectors (XPATH_POOL), `--pairs` matches a pair. `moving`:
each game's moving stages (MOVING_STAGES, by the games' own stage names), with fighters of other games, `--interact
stage`. `cycle`: mixed pairs on 3..5 stages (CYCLE_STAGES), a swap every 240..839 ticks, a defer of 0, 0, 40 or 180 (0
forces every swap at once), the recipes of `all`, `char` or none. The summary line adds the items seen and held, and the
swaps and forced swaps.

**Smoke tests.** `fuzz_new_pickup`, `fuzz_new_xpath`, `fuzz_new_cycle`, `fuzz_new_moving` (label fuzz, about a second
each): `fuzz.py melee --smoke --interact FAMILY` plays 4000 ticks with the determinism check and fails on a crash, a
replay that differs, or a run that never shows its point (no item held, no hit across games, no swap); then a 900-tick
recording must replay to the same end.

## 11. Half n Half

A family for the split match of research/crossgame.md §18 (18.10 Half n Half, 18.11 the carried states, 18.12 free
pairings): every player has two bodies, one per half, the line between the halves moves with the camps' percents, and a
body that crosses it hands the player to its twin. The family drives the mode's own moments, weighted to grabs, throws,
command grabs and specials, and adds oracles for what only a split can get wrong.

```sh
python3 tools/fuzz/fuzz.py all --interact hnh --pairs 4 -j 6 --budget 25m   # 25 matches per pair count, 2-4 players
python3 tools/fuzz/fuzz.py melee --smoke --interact hnh                      # the ctest fuzz_new_hnh (~5 s)
build-fe/smfuzz --hnh melee:koopa+ultimate:ganon,brawl:kirby+brawl:kirby --stage melee:last --stage2 ultimate:fd --seed 1
build-fe/smfuzz --hnh-refused melee,ultimate                                  # the fighters the select screen refuses
```

**The matches.** `--hnh GAME:F+GAME:F,...` names each player's pair (two to four players): the first fighter is the player's
home half's, the second the other half's, home by the match's rule (`split_start_players`, home = port & 1). `--stage` is
half A's stage, `--stage2` half B's (the same one by default). `fuzz.py` draws the pairs from each game's roster less the
fighters the select screen refuses, by the screen's own rule (`css_hnh_refuse`, engine/frontend/ui/css.c: a game without split
rules, a fighter that brings a partner): a quarter of the players get the same fighter twice, a quarter two of one game, half
two games. One match in seven has the same stage on both halves. Each match runs 20000 ticks; effects, the camera's oracles
and the missing-request audit are off (they are the other families' and cost a split twice).

**A round.** The driver plays rounds of an attacker, a victim and a recipe (`kHnhRecipes`: grab, dash and shield grabs, the
pummel, the four throws, a held grab, every special on the ground and in the air with its hold, follow-up and back
variants, a jump into the up special, the throws out of a special, a few attacks and a mash). The mode sets the place
first: plain (where they are), at the seam facing across it, at the seam facing away (a back throw sends the victim over),
running across the line while the move plays, side by side in one half, or off the stage's side for a KO and its
respawn on whichever half. The victim stands, shields, mashes, plays its own special (a reflector, a counter), jumps,
grabs or attacks. The others mash, idle or shield. After the recipe the round settles for up to 1200 ticks, and a
fighter held 300 ticks mashes whatever its round says. Every 64 ticks the state is saved, and eight ticks on it is loaded
into a second Sim and played again with the same pads: the checksum must equal the straight run's (rollback).

**The oracles** (on top of every oracle of §3 and §8, with the twin's swaps and places excused):

| oracle | finding |
|---|---|
| `rollback_desync` | the saved state played again differs from the straight run |
| `hnh_dormant_hit` | a contact (not a damage outcome) from or on a body that was dormant all the tick |
| `hnh_dormant_article_hit` | (info) an article of a body dormant for 600 ticks hit someone; the old body's articles fly on by design (§18.3) |
| `hnh_dormant_holds` | a hold across games with a dormant end, or a body that went dormant holding someone |
| `hnh_holds_dormant` | a live fighter holding a dormant body |
| `hnh_slept_holding` | a body went dormant with an item still in its hand (the swap drops it: research/crossgame.md §18.16) |
| `hnh_own_hit` | a hit on a body by an article or item of its player's other body |
| `hnh_slept_locked` | a body went dormant in a locked class (a catch, a hold, an attack, a special, a dodge, the ledge, the entry, KO) |
| `hnh_article_side` | an article born on the other half from its owner |
| `hnh_side_changed` | a body's half changed (bodies never move between halves; players do) |
| `hnh_wake_hitbox` | a woken body has a live hitbox 2-30 ticks after its wake in a free class |
| `hnh_swap_missed` | a player over the line, not pending, not swapped for 3 ticks |
| `swap_starved` | a swap pending for 1500 ticks |
| `special_stuck` | 1200 ticks in a special's class with B not held for 120 (a special always exits) |

`release_stuck` (§8) counts from the player's release, not the body's: a body that sleeps forgets the release it slept
after. The `softlock` count is the active body's: it starts again when the player's body changes and on any tick the
body is free. An article of a dormant body is filed under that body, and an out player's dormant body leaves with its
articles.

`SMFUZZ_HNH_TRACE=N` prints every N ticks each body (side, status, holding, pending swap) and each article with its owner, for a
hand-written script.

Driver rules worth knowing: `hnh_place` puts a body on the highest solid floor under its own x (`solid_floor_at`; the ctest
`fuzz_hnh_place_castle` plays that line live, since a replay keeps the recorded places). Another game's fighter held
across the seam has no node to follow, so it keeps the catch's facing (`xg_capture` in sm_xhit.c). Holds across the seam
between one game's two bodies, and Donkey Kong's cargo with another game's fighter, are handled by `entity_peer` (same
game and same half) and the boundary's release cutting the cargo.

Accepted (known.toml): Melee Mewtwo's full Shadow Ball loops until a press, and Brawl Lucario's full Aura Sphere is held
until a press (neither has a timer). Open rows are the report's: reproduce one with the `smfuzz --hnh` line of its
script (`--record-dir` records it).

### The spawn sweep

`smfuzz --hnh-spawn` checks where Half n Half bodies start and come back (research/crossgame.md §18.14): every stage of the named
games as each half against a reference stage (Melee's Final Destination by default) and, with `--self`, on both halves; each
twice, the homes A, B, A, B and then B, A, B, A. Four idle players a match (ports 0 and 1 a Mario of each half's game, 2 and 3
another game's; `HS_PAIR=GAME:F+GAME:F` for a pair of one's own), the entrance and the countdown as the session plays them, 600
idle ticks, then each player's body put under its blast zone (120 ticks apart) and 1800 ticks of the revival. A player fails:


| check | when |
|---|---|
| `spawn_out` | its body starts outside its half (past the line by the margin and 10) |
| `spawn_nofloor` | no floor of its stage within 60 under the start |
| `entry_ko` | KO'd before its forced KO (`swap_ko` after a swap, `blast_ko` with none) |
| `launched` | rises 50 over its start before any KO, idle |
| `respawn_out`, `respawn_nofloor` (300), `respawn_ko` | the same for the revival |
| `load_fail` | the match didn't start |

```sh
python3 tools/fuzz/fuzz.py all --hnh-spawn -j 6          # the whole sweep (1014 matches, ~4 min): the matrix by check
python3 tools/fuzz/fuzz.py all --hnh-spawn --smoke -j 4  # the ctest fuzz_hnh_spawn: nine stages (~4 s)
build-fe/smfuzz --hnh-spawn brawl --only brawl:PLANKTON --ref ultimate:warioware   # one stage; --shard I/N, --ticks, --resp
HS_TRACE=1 HS_POINTS=1 build-fe/smfuzz --hnh-spawn ssb64 --only ssb64:inishie      # port 1's ticks; the stages' points and floors
```

`fuzz.py --hnh-spawn` leaves out known.toml's oracle `hnh_spawn` entries (`what` the stage, `status` the check). The fuzz family
has three oracles for the same, with any input: `hnh_start_side` (a body starts or comes back past the line), `hnh_idle_ko` (a KO
with no input for 240 ticks, no hit for 600 and nothing placed: a self-destruct; `what` is the two stages; only in a script with
`hnh_entry`, idle players, since a fuzzed player left idle is KO'd by its game's own rules too, a Melee ledge hang timing out) and
`hnh_wake_launched` (a body that woke with no input and no hit rises 60 within 90 ticks, free). A hand-written script can set
`hnh_homes_flipped` (side A's players at the odd ports) and `hnh_entry` (the entrances played) in its header.

## 12. The match-start sweep

`tools/spawn_sweep.py` (with `smfuzz --spawn-sweep PLAN`, `tools/fuzz/xg_spawn.inc`) starts matches as the session does
(`sim_start_match`, the stock rules, `sim_countdown_enable`: the stage game's start points and facings, every entrance, the
countdown) and leaves every player idle until 300 ticks after GO. The playtest of 2026-12-30 asked for it after SSB64's Mario fell
through Ultimate's Final Destination at the end of his pipe entrance. On each stage of every game (each is also a mixed match's):

- every playable fighter of every game, four a match at ports 1-4: the stage's own game's fighters together (same-game matches), the
  others mixed a game each (cross-game), the ports rotated from one stage to the next (`--every-port`: each fighter at every port on
  every stage);
- the eleven player configurations (2, 3 and 4 players at every choice of ports: the stage's game picks the start points by count and
  order, Ultimate swapping a 1v1's two, Brawl drawing them) with every SSB64 fighter and each other game's Mario.

A player fails a check when

| check | when |
|---|---|
| `nofloor` | no floor of the stage within 60 canonical units under its start point |
| `ko` | it lost a stock, or its game's KO check has it, at any time (the entrance too) |
| `damage` | its percent rose above 0 |
| `fell` | after its entrance, 20 canonical units under its start |
| `launched` | after its entrance, 50 over its start |
| `airborne` | not on the ground at the end |
| `load_fail` | the assets didn't build or a fighter didn't spawn |

`tests/xgame/spawn_known.txt` lists the accepted findings (`CHECK GAME:STAGE GAME:FIGHTER  why`, `*` for any): they print apart and
don't fail.

```sh
python3 tools/spawn_sweep.py -j 5                         # the whole sweep (~22,000 matches, ~25 min at -j 5)
python3 tools/spawn_sweep.py --smoke -j 4                 # the ctest fuzz_spawn_sweep (240 matches, ~15 s)
python3 tools/spawn_sweep.py ssb64 --fighters ssb64:mario,ssb64:captain --configs 4    # one game's stages, two fighters
python3 tools/spawn_sweep.py --stages ultimate:fd --plan-only    # the plan's lines: ID GAME:STAGE SEED GAME:FIGHTER@PORT ...
SPW_TRACE=2 build-fe/smfuzz --spawn-sweep PLAN            # port 3's body each tick (stderr)
```

The fuzz scripts have the same check for any input: a script with `entry` in its header plays the entrances and the countdown, and
the oracle `idle_ko` reports a player KO'd with no input for 240 ticks, no hit for 600 and nothing placed
(`tools/fuzz/regress/ssb64/xg_spawn_ult_fd_fall.txt`; a Half n Half script's is `hnh_idle_ko`).

## 13. The KO sweep

`tools/ko_sweep.py` (with `smfuzz --ko-sweep PLAN`, `tools/fuzz/xg_ko.inc`; the match setup is the match-start sweep's) KOs one
fighter at a time, in a match started as the session starts one with three stocks each, and checks that the KO takes one stock and
that the fighter comes back. Smash 4's star and screen KOs took a stock every tick of their flights until 2026-12-24, and Ultimate's
did the same on every stage until 2026-12-31. Both games' `GameModule.ko` now answers only on Dead's first frame.

For each stage and fighter it asks four kinds of KO, a second after GO:

- `side` and `bottom`: the fighter is put (`sim_place_fighter`) 40 canonical units past the right blast line or under the bottom
  one, in the air;
- `star` and `screen`: the attacker (`--attacker`, Ultimate's Mario by default) is put next to the victim, and its up smash
  launches the victim at a percent that climbs a ladder (90 to 999%, each try from a copy of the Sim) until the KO is the kind
  asked. The top-KO lottery of every game (its `dead_up` draws) is answered through the Sim's oracle: star or screen. `top` asks
  for any top KO and leaves the draw to the game.

Then nobody touches a pad until the fighter is back in play (its revival over), plus 120 ticks.

| check | when |
|---|---|
| `stocks` | the player lost other than one stock (or the rules counted other than one KO) |
| `out` | the player was put out of the match |
| `norevive` | not back in play within 2400 ticks of the hit |
| `star_place` | a star KO's flight didn't end in the background: its last drawn place not 100 canonical units behind the stage, or under the camera range's bottom |
| `noko`, `kind` | coverage, not failures: the hit missed or no percent KO'd, or the KO was another kind (Smash 4 and Ultimate blast a fast launch at the top line) |

Each KO's line also gives the flight's end (x, y, z canonical), so a game's KO on another game's stage can be compared with that
stage's own fighters. `tests/xgame/ko_known.txt` lists the accepted findings (`CHECK GAME:STAGE GAME:FIGHTER KIND  why`).

```sh
python3 tools/ko_sweep.py --smoke -j 4                    # the ctest fuzz_ko_sweep (192 KOs, ~30 s)
python3 tools/ko_sweep.py -j 4 --fighters-per-stage 12    # every stage, 12 fighters each (rotating), every kind (~6,000 KOs)
python3 tools/ko_sweep.py --stages ultimate:fd,brawl:FINAL -v    # every fighter on two stages, every line printed
python3 tools/ko_sweep.py --kinds star --plan-only        # the plan: ID GAME:STAGE SEED KIND VICTIM@1 ATTACKER@0
KOS_TRACE=1 build-fe/smfuzz --ko-sweep PLAN               # the victim each tick from the hit (stderr)
```

The app shows the same KOs: `--demo-upsmash` (P1 walks up to P2 and up-smashes it), `$SM_DEMO_SCRIPT`'s `percent 1 150` line for
P2's percent, and `$SM_DEMO_DEADUP=star` or `screen` for the lottery.

## 14. The ledge sweep

`tools/ledge_sweep.py` (with `xgamesim --inputs ledgefight`) puts every game's fighters at every game's ledges in a mixed match.
It was written after an SSB64 fighter on Brawl's Battlefield was seen unable to catch one of the stage's ledges (2026-12-31). Each
fighter goes for one of the stage's two outer ledges, each in turn for 700 ticks. It catches the ledge and leaves it every way after
a varying wait: climb, attack, roll, jump, drop, away. A guard of another game (the next game's Mario, round the five) stands by the
same ledge and hits whoever is on it or at it. Every third period the guard goes for the ledge too: a catch against a holder, so
occupancy and trumps across games are tested. With three or four `--p`, the third and fourth go for the ledges as the first does,
out of step with it. Run `xgamesim` by hand for the four-player cases and for `--tiebreak random SEED`, normal play's rule.

| check | when |
|---|---|
| `afar` | a fighter's game reports it holding a ledge while it is more than 80 canonical units from that ledge for 40 ticks: an occupancy never let go, which would keep every other game's fighter off that ledge for good |
| `side` | a ledge the fighter never caught though it spent 30 ticks or more falling by it, facing it, free in the air (the ledge's corner from 2 behind to 6 in front of it and up to 14 above it) |
| `again` | a ledge the fighter caught before and never caught again though it spent 75 ticks falling by it as for `side`, counted from 45 ticks after it left (every game's regrab lockout is shorter); a catch that works once only. The finding names how it left that ledge |
| `two` | two games' fighters hold one ledge |
| `stuck` | one state for 20 s (xgamesim's own check) |
| `left`, `right` | coverage, not failures: the fighter was never by that ledge (the sweep's simple pads don't bring every fighter back to every ledge) |

What the sweep found the first time (XG-LEDGE): SSB64's catch needs its probe to cross a ledge-flagged floor. Another game's stage
ends its floor in a short ledge line of its own (8 units on Brawl's Battlefield, 5 on Ultimate's), so SSB64's fighters caught only
far past the corner, and never on Ultimate's stages. `sm_env.c`'s `foreign_ledge_line` now counts the whole floor joined to that line.
The sweep also found a ledge held by two games at once through each path that skipped the cross-game check: Smash 4's and
Ultimate's tethers, the Ice Climbers' Belay, a catch asked for but not yet entered, and Brawl's catch from a stale `st_cliff`.
A player's later report (SSB64's fighters catch Brawl's Battlefield once and never again) was checked with `again` on every SSB64
fighter after that fix: the longest stretch by a ledge without a catch is the same as on SSB64's own stages (about 40 ticks:
the sweep's pads miss the catch box), none on any stage reaches 75.

```sh
python3 tools/ledge_sweep.py --smoke -j 4                 # the ctest xgame_ledge_sweep (14 matches, a few seconds)
python3 tools/ledge_sweep.py -j 4                         # every fighter on eight stages (~1,800 matches, ~5 min at -j 4)
python3 tools/ledge_sweep.py --stages brawl:BATTLEFIELD --fighters ssb64:mario,ssb64:donkey -v
build-fe/xgamesim --stage brawl:BATTLEFIELD --p ssb64:fox --p ultimate:tantan --p brawl:szerosuit --p melee:falco \
    --inputs ledgefight --stocks 99 --ticks 6000 --fuzz 6 --tiebreak random 7    # four players, normal play's tiebreak
XG_VERBOSE=1 build-fe/xgamesim ...                        # a finding's fighters, states and places
```
