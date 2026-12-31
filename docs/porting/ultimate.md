# Ultimate: porting by hand

*Part of [docs/PORTING.md](../PORTING.md). Target: game version 13.0.2. Spec: **the game's code**: move scripts (ACMD)
extracted from the `lua2cpp_<fighter>` modules by symbolic execution, and status code read from the same modules. All of
it comes from the user's own already-extracted files and may be committed in the repo (DESIGN §2). Maturity: **partial**.
Every fighter's statuses run on the status interpreter (section I) over hand-ported pieces; the specials of fighters
without a hand port are covered by divergence `ult.specials.approx`.*

## Where things are

| | Path |
|---|---|
| Move scripts (ACMD) | extracted by `ultx acmd` into `$SM_CACHE_DIR/ultimate/acmd/<module>.acmd`. Community script dumps are a cross-check only (wrong in about 0.8% of scripts) |
| Status code | the `lua2cpp_<fighter>` modules and the main executable, read with `probes/switch/status_funcs.py`, `lua_status.py`, `nro_dis.py`, `find_hash.py` (they need `capstone`) and the symbolic lifter `tools/ultimate_lift.py` (`status`, `native`, `nro`) |
| Parameters | `fighter/common/param/fighter_param.prc` (`fighter_param_table`), `common.prc`, `fighter/<name>/param/vl.prc` (special params) |
| Labels (tier 4, names only) | `$SM_CACHE_DIR/ultimate/labels/`, copied from `data/` by `ultprep.c`; sources and licences in `data/ultimate_labels/README.md` |
| Stages | LVD v13: `stage/<name>/normal/param/*.lvd`; Final Destination's floor is `stage/common/shared/param/battle_common.lvd` (claim `ult.stage.fd-floor`) |
| Our module | `engine/games/ultimate/`: `ult_acmd` (ACMD to core IR), `ult_status` (movement statuses from lua2cpp_common), `ult_kinetic.c`, `ult_hit`, `ult_damage.c`, `ult_attack.c`, `ult_cliff.c`, `ult_article` (weapons on `sm_article`), `ult_lua` / `ult_a64` (the interpreter), `ult_ft_fox.c`, `ult_ft_pickel.c` (Steve), `ult_ft_tmpl.c` (templates), `ult_players.c`, `ult_stage` (`kUltLegalStages`), `ult_fs` (overlay, cache, ultx), `ult_prc`, `ult_hash`, `ult_math`, `ult_wall.c`, `ult_meters.c`, `ult_eff` / `ult_vfx` (effects) |
| Tools | `ultx` (Rust, `tools/import/ultimate`: `extract`, `extract-many`, `prc2xml`, `ls`, `names`, `find`, `acmd`, `acmd-demangle`); `ultimatetool` (`kinds`, `params`, `vl`, `prc`, `motions`, `stage`, `stages`, `extract`, `acmdx`, `acmdcmp`, `check`), `ultimatesim`, `ultimateimport`, `ultmodeltool`, `ulteffecttool`, `ultshot` |
| Probe | `probes/switch/` (Skyline plugin, Rust; `run_probe.py`; `NOTES.md` is its README) and the emulator's `probes` branch |
| Research | `research/ultimate/claims.toml`, `divergences.toml`, `status_interpreter.md`, `graphics.md`, `stages.md` |

`ULTX` must point at the ultx binary (`tools/import/ultimate/target/release/ultx`), since worktrees don't build their
own; `ULT_ARC` points at the game archive for tools and tests that read it.

## A. Port a special

**1. List it.**
```sh
tools/dev/smdev.py moves ultimate fox
```
It prints each move's number, status name, script name and motion, then the engine file and the status-code module.

**2. Read the move script.**
```sh
tools/dev/smdev.py script ultimate fox special_n_loop --engine   # our IR (ultimatetool acmdx) + our lines
tools/dev/smdev.py script ultimate fox special_n_loop --raw      # the extracted, symbolic form with constant names
```
Script names are hash40s (`(len << 32) | crc32`); smdev computes them from the motion list. `--agent fox_blaster` reads
a weapon's scripts, `--cat effect` another category.

**3. Read the status code.** `probes/switch/status_funcs.py MODULE` lists every `sv_set_status_func` registration
(status, pre / main / end function addresses); `probes/switch/lua_status.py ADDR MODULE` runs one function through the
symbolic interpreter and prints its calls (`MotionModule::change_motion`, `KineticModule::enable_energy`, ...).
`tools/ultimate_lift.py` prints a whole module's status functions in a readable form.

**4. Parameters.**
```sh
tools/dev/smdev.py params ultimate fox --vl     # fighter_param_table entry, then vl.prc
tools/dev/smdev.py extract ultimate --ls fighter/fox/param
```
In code, `ult_vl(w, e, group, name)` reads `vl.prc`.

**5. Write it.** Registration runs through `has_status()` in `ult_ft_<fighter>.c`, then `ult_pickel_has` (Steve), then
`ult_tmpl_has` (templates). `ult_special_group()` mirrors common's `sub_transition_group_check_ground/air_special`.
A weapon is a kind in `ult_article.c` (FLY / STAY statuses, a `game_fly` script, spawned from a joint when the owner's
script calls `generate_article`). Mark the fighter in `data/fighters.toml`
(`ultimate = { kind = "fox", status = "verified", specials = "partial" }`).

**6-7. Scenario, trace, regression.**
```sh
tools/dev/smdev.py trace ultimate proj_laser_hit            # the emulator, background and muted
tools/dev/smdev.py sim ultimate proj_laser_hit
tools/suite.sh -j 8 -b build -o OUTDIR ultimate
```
The probe uses the demo route: on the first title frame the plugin starts the attract demo and turns it into the
script's VS match, one launch per script (`probes/switch/NOTES.md` "Demo route"). Scripts carry `--ticks N` in their
header and exactly two fighters are supported. Script lines must be in tick order; out-of-order lines are silently
ignored. `SUITE_ONLY='regex' tools/suite.sh ...` runs part of the suite.

**8.** The ctests are `frontend_ultimate_specials [--all | --fighter NAME]` (a smoke test, not a trace check),
`frontend_ultimate_items`, `frontend_xgame`, and `ultimate_formats` (hash40, prc and ACMD control flow, no data needed).

Worked example: Fox's blaster and reflector. His statuses run the shared code (`engine/games/shared/shf_fox.c`, written
once with Smash 4's; PORTING §6.1); `ult_ft_fox.c` keeps his Ultimate data and the dispatch. The scenarios are
`tests/ultimate/proj_{laser_hit,laser_clank,laser_reflect,shine_hit,shine_jc,shine_reflect}.txt`; the reflector's stale
rule is claim `ult.fox.bullet-reflect-stale`. Steve (`ult_ft_pickel.c`) adds the core's runtime collision pieces
(`sm_piece`) and claims `ult.pickel.*`.

## B. Port a stage

```sh
tools/dev/smdev.py stage ultimate --list
tools/dev/smdev.py stage ultimate battlefield          # the engine's Stage
tools/dev/smdev.py stage ultimate smashville           # any kUltLegalStages id (ultimatetool stage)
tools/dev/smdev.py stage ultimate ID --lvd stage/<name>/normal/param/<file>.lvd   # a stage outside the table
```
- `ult_stage.c` parses LVD v13. Kinds come from attribute bits 8-11, cross-checked against the normals. It reads cliffs
  (hang_l/r ledges), throughable platforms, start / restart points, camera regions and blast zones. Moving parts are
  bound to a bone but not animated.
- Register the stage in `kUltLegalStages` (`ult_stage.c`), `kUltStages` (`engine/frontend/assetcache.c`), the model sets
  `kStages` (`ult_model.c`), the `UltStageDef.ui` name (music: `ui_stage_db` to `ui_bgm_db`, weighted; divergence
  `ult.audio.bgm-pick`) and `data/picks.toml [ultimate]`. The app's stage list follows `data/picks.toml`: a stage not
  named there is "no such playable stage".
- Lighting: the stage's LightChr, shpc and LUT (claims `ult.stage.light`, `ult.post.lut`).
- **Forms** (`research/ultimate/stage_forms.md`): every stage also has a Battlefield form (`<id>:battle`, the game's
  `battle_<folder>`) and an Omega form (`<id>:end`, `end_<folder>`). A stage's `battle` folder holds the scenery of both;
  the Omega form is the shared body of `battle_common.lvd` under `end_common.lvd`'s spawns and zones. To add forms: a
  `kForms` row in `ult_model.c`, the form ids in `kUltStages` / `kUltStageLabels`, and a recording
  (`tests/ultimate/forms/`).
- Battlefield uses its own `battlefield_00.lvd` through `ult_match_set_stage`'s generic path (claims
  `ult.stage.bf-collision`, `-spawns`, `-models`); its day cycle is not imported. Scenarios: `platforms_pass_mario`,
  `platforms_jostle_mario`.
- Static stages whose materials are emission-only (Dream Land 64) are a clean reference for camera, collision and
  drawing; a headless GPU capture with the draw log gives the camera, the sets and the stage's sounds
  (`research/ultimate/stage_exe.md` section 11).
- The SSB64 / Melee / Brawl / Smash 4 stages are ids 38 and up (`research/ultimate/stages.md`): read each stage's
  `.stdat` first (`ultimatetool prc stage/<folder>/normal/param/<folder>.stdat`; movers' and hazards' parameters by
  label), a clip is `<set>_00.nuanmb` or `motion.nuanmb`, and a dynamic name matching no set means the stage's code
  places it. A generic scenario per stage (`tests/ultimate/stage_<id>_mario.txt`) checks spawns, floors, edges, blast zone
  and rebirth on `pos` alone. To learn what a stage's collision does, place a fighter on it: `place <tick> <port> <x> <y>
  <facing>` in the script (from tick 150 on; the CPU on port 1 is not placed).

## C. Fix a bug

```sh
tools/dev/smdev.py sim ultimate NAME --max 3
tools/dev/smdev.py sim ultimate --list
tools/dev/smdev.py trace ultimate fox --play --p2 mario --stage battlefield
```
P2 is always a CPU on this route, and the ruleset is the save's.

The pattern: write `tests/ultimate/X.txt`, record it, read the lua with `lua_status.py` or the main executable, change
the C, run `suite.sh ultimate` and check the other traces stay byte-identical, then update the claims (with `tests`) and
the divergences. Before calling a mechanic contradicted, suspect the probe setup (for example the items-off write is
re-copied from the ruleset just before match setup, and the 1v1 damage multiplier table holds 1.2).

## Lessons from past work

**Probe and recording**
- The emulator on macOS aborts during boot about one launch in eight; `run_probe.py --retries` (default 2) relaunches.
  Always set `EDEN_NO_GC_ADAPTER=1`.
- `run_probe.py --headless SCRIPT OUT.jsonl` (also `--session`) runs the emulator offscreen with a null GPU renderer,
  dummy audio at volume 0 and private settings: no window, focus change or sound is possible, and a read-only window
  check aborts the run if the process ever owns one. The trace is identical to a headed one. It needs the patched
  bundle once: `probes/switch/build_headless_eden.py` (`probes/switch/NOTES.md` "Headless"). Prefer it for every
  capture. `--bg` runs the agent copy backgrounded and muted and stops only its own process.
- The demo route ends in sudden death, then results, then a black screen: one launch per script. A third fighter leaves
  the match stuck loading. Two `run_probe.py` runs at once collide; run them one after another.
- cargo's fingerprint can miss changes and keep a stale plugin: touch `plugin/src/lib.rs` and check the `.nro` with
  `strings`. Reading the lua global table through the crate's L2CValue hangs the game; use the raw, bounds-checked read.
- The probe lists an item or weapon only if `plugin/src/items.rs` names its kind (`weapon_kind_name`, ITEM_KIND_*
  from `lua_const.rs`); an unnamed one is simply absent from the trace. Check that the trace holds the thing before
  comparing.
- Watch work values the trace does not carry with `--wlog "@watch=f4d,i100000c9,..."` (`probes/switch/NOTES.md`);
  `ULT_WATCH` on `ultimatesim` prints the same values for the sim. A probe `percent` goes through the game's damage
  module but fires no damage handler, so fill a meter with real hits. Fighters placed within about 12 units jostle at
  the place; place them further apart when the hit is not what the scenario is for. A `place` re-enters the fighter's
  status in the game but not in the sim, and a fighter that turns to face its opponent must be placed already facing it.
  Port 1's C-stick column does nothing in a recording: give port 1 a smash as the stick and A in the same row.

**Finding rules**
- Compare first, then guess: `tools/tracediff.py --game ultimate --strict --ignore 'hurtboxes.*' EXPECTED OURS` names the
  first differing tick and field; ignore the one field that carries a known divergence to see the next one. Record a
  variant (a second lone projectile, another distance) before fitting a rule: 25 s headless is cheaper than reasoning
  about a param row.
- A rule fitted on one fighter that goes global breaks the suite: keep a base build and a per-scenario count table to
  `join` against after each change. Tolerances hide a multiplier's order: test both orders in float32. Don't rebuild
  `build/` while a background suite runs from it.
- Corpora answer "is there a rule" questions: the FX sweep's game traces (`$SM_CACHE_DIR/fxsweep/ultimate/game/*.jsonl.gz`,
  every move of every fighter against a standing Mario; docs/porting/fx-sweep.md) are a free set of cases for a
  hit / no-hit, no-reaction or landing rule. Group desynced windows by their first differing status pair, not by
  fighter, and re-run the whole roster's `ours` side after a fix before keeping it.
- Params often carry the whole mechanism (`damage_fly_top_air_accel_y`, `mini_jump_attack_mul`, ...): search
  `ParamLabels.csv` and the fighter JSON for the number a trace shows before fitting. A hidden multiplier may be one
  mechanism, e.g. vl.prc `param_adjust` turned into factors by a table in main (Dr. Mario's 1.176 attack and ground-speed
  factors).
- The ATTACK macro carries more than damage: argument 20 is `set_weight`, 23 the rehit rate, 24 to 28 reflectable /
  absorbable / flinchless / no-hitlag / direct. Read the script before fitting a "mystery" constant. Read a script's
  frames (`frame f:N` lines), not its op indices.
- A fighter-own kinetic type (0x64 and up) with no case in its `own_<fighter>` falls silently to the motion energy's
  fallback (`ult_kinetic.c`): the status runs with the animation's movement only. When air movement in a special looks
  wrong, check the record's `kinetic_type` first. Once-per-air-time locks go in `kAirTimeWork` (`ult_game.c`).
- A mechanic in main's C++: main has no symbols for the fighter classes, so find the code by its parameter hashes (the
  `movz` / `movk` pair that builds a hash40 the params name, `probes/switch/find_hash.py`), take the function starts from
  data words pointing into text, and the class's vtable is the run of such pointers around them. Then
  `tools/ultimate_lift.py native 0xADDR`. A static reading of a formula is a guess until a breakpoint shows the code runs.
- A fighter's own item (K. Rool's crown) has statuses in `lua2cpp_item`: find them by the call sites to its
  `app::<item>::<param>()` accessors, and lift with `ultimate_lift.py nro`. A status change the C++ asks from an event is
  taken after the fighter's next main: request it (`ult_request_status`) from the frame after the hit.
- Playtest reports: replay with `smashengine --replay COPY --replay-trace OUT.jsonl --headless`, read the statuses and
  items, then record the report's own inputs as a scenario before guessing. Held inputs through a landing lag are taken
  at its end in Ultimate (`ult.input.held-landing`) but not in Smash 4: compare both games before blaming shared code.
- A rule read off an old recording may be the probe's blind spot (a weapon the probe did not yet name): check a later
  recording of the same move before writing a rule from an absence.

**Labels and determinism**
- The label table learns names as fighters load (`ult_fighter_guess_labels`), so `ult_label` answers differently with
  what the process loaded before. Anything the match build or the sim decides by a label, and anything `ult_char_save`
  writes, takes `ult_label_base`; `ult_label` is for printing. The `ultimate_match_hash` ctest builds a match twice and
  compares the bytes: run it after touching the match build or `ult_char_save`.

**Weapons**
- An article the sim never makes shows first in the generate requests (no def row). Most such
  weapons are a def row plus the `mw_*` path of `ult_article_scripted.inc` (the motion, its own agent's script, boxes on a
  bone or on `top`); a weapon whose motions have no animation needs the rest sample of `load_wpaths`. An article the probe
  does not list takes a cosmetic id and the damage event alone, or tracediff sees an extra item.
- Weapon boxes sit along the model bone's unit axes (a bone scaled 2.35 put a box 10.8 off). A launch that looks
  mirrored: read the damage log's `lr` and whether `ATTACK_LR_CHECK_POS` uses the place for that kind (`ult_damage.c`).
  A thrown item's box is listed in the throw's record but tested from the next.
- A weapon agent on the interpreter buys little (the weapon's lua is a few calls, the agent constructors are unexported): model the weapon from its trace and check the numbers one by one.

## I. The status interpreter (`ULT_LUA`)

`ult_a64.[ch]` is a small AArch64 interpreter and `ult_lua.[ch]` runs the `lua2cpp_<fighter>` modules' status code on it,
with the engine supplying the C++ the lua expects (natives bound by mangled name in `kNatives`). Full design, the list
of verified statuses and the per-fighter findings are in `research/ultimate/status_interpreter.md`.

**Switches.** With `ULT_LUA` unset the interpreter runs every fighter: the common statuses (`kVerifiedCommon[]`) and the
fighter's own specials (claim `ult.lua.default-on`). `ULT_LUA=off` gives the hand ports alone; `ULT_LUA=<fighters|all>`
selects; `ULT_LUA_SPECIALS=<fighters|all>` selects whose own special statuses run. Steve and the catch statuses of a
mixed-game match stay the hand port's by default (`kHandOnlyByDefault`, `xgame_grab`, `ult_pickel_hand_keeps` in
`ult_lua.c`); an explicit `ULT_LUA=pickel` interprets Steve. A status or fighter the interpreter cannot run gets such an
exclusion with a claim, not a broken match. `frontend_ultimate_specials` and `frontend_xgame` are the smoke tests that
catch it. Statuses that need part of both views (hand and interpreted) are split with `hand_keeps` (decide at entry by
the situation, then by the motion).

**Running a scenario.**
```sh
ULT_LUA=fox build/ultimatesim --inputs tests/ultimate/proj_shine_jc.txt --trace EXPECTED --out out.jsonl \
    --lua2cpp-stats [--lua2cpp-trace t.txt]
```
`ULT_LUA_CALLTRACE=1` with `--lua2cpp-trace` also prints "enter <function>" for calls inside the module. The trace lists
each status line header (`t=N e=I status=S <line> fn=ADDR`), every `==` / `<=` / arithmetic with its operands and every
native with its arguments: find the first tick that differs (tracediff above), read that tick. Summarise a segment by its
header line; the whole trace is hundreds of MB. `tools/ult_interp_smoke.py` runs any fighter's specials through the
interpreter and lists what is missing or stuck; `tools/ult_interp_survey.py --fighter X --list --mangled` prints the
mangled names a module calls. `SUITE_LUA_ALL=1` interprets every suite scenario; `SUITE_HURTBOXES=1` also compares the
`sp_*` hurtboxes.

**Adding a native.** Copy the mangled name from the survey tool, write `static int n_...(UltVm *vm)` in `ult_lua.c`
(x0..x7 / v0..v7 are the arguments; a method returning an L2CValue writes it through x8) and add it to `kNatives`. After
adding natives, check every `_ZN...` string: each identifier must end in `_impl` (lua_bind) or the next `E`, with no
duplicates, because a wrong length prefix binds nothing and a run silently falls back to the hand status for that call.

**Lessons**, roughly in the order they cost time:
1. A global-table key the code reads and the engine doesn't mirror reads void and the status silently takes the wrong
   branch. Keys come from the code comparing them and from their writers in lua2cpp_common.
2. Return conventions matter. A native returning a Hash40 or a C++ bool returns it in x0; a float in s0; a Vector2f in s0
   and s1; an L2CValue goes through x8 (`change_status` returns nothing, and writing through a stray x8 corrupts the
   stack). A native that is a no-op must still set x0 where the lua tests or stores its result (a stray x0 is the boma
   pointer, or truthy by accident).
3. A function the module defines itself and calls internally never reaches a native unless the loader patches it
   (`a64_load_nro`); use that for `change_status` and the groups.
4. Lua statuses expect the game's C++ to do things the lua never says: the shield's health and radius, the dodges'
   intangibility, the motion's frame-count bookkeeping, the jostle off, the landing lag computed from the next status
   (global key STATUS_KIND is the next status while end runs). Each is an engine-side hook (`ult_guard_engine`,
   `ult_dodge_engine`). What the C++ does around a status (the revival request, the respawn position) comes from traces.
5. A counter that doesn't move may live in a uniq-process function the lua only calls with false: the C++ calls the
   true form (`FN_UNIQ`, global key 0x15). Lift `sub_uniq_process_*_init` and the status's uniq process
   (`kUniqTrue`) before writing a C++ stand-in for a set-up. A hack in `n_w_is_enable_term` is usually a lifted uniq check
   the engine never ran.
6. `sub_shift_status_main(fun)` calls the loop function once inside the status function; the engine skips its own loop
   call on status frame 0. Callbacks in the global table (keys 0x12..0x15) outlive the status unless the change clears
   them. Unset instance variables have start values (`ult_wk_defaults`; hash-valued ones such as
   INT_FORCE_DAMAGE_MOTION_KIND start at hash40("invalid")). An absent plain fighter_param float reads 1, an absent int 0.
   The importer's `lua_const.rs` lacks the `StageID::*` constants (they read 0).
7. The traced button word has bit 15 set with nothing held; CONTROL_PAD_BUTTON_SPECIAL_RAW (0xF) reads the special bit.
   A fighter module registers some statuses by the agent's FIGHTER_KIND (global key 2) at set-up: set the key first.
8. A status whose motion is garbage: look at what the function that picked the motion returned. A status that does
   nothing is a gate in the common code (`unable_transition_term`, a `notify_event_msc_cmd` before it). A move the sim
   refuses that the game's lua asks for: read the `--lua2cpp-trace` for `change_status` near the press.
9. Fighter-own kinetic types: read `energy_enabled` and `vel.*` at the status entry from the trace, then the params named
   after the move; the lua only sets what the C++ type does not. The game steps the energies before the scripts, so a
   script's change shows in its tick's record and moves the fighter from the next. Caps in the energies apply after the
   step that reached them.
10. When two cases cannot be told apart by the lua's flags, the C++ decides, and the hand port's proven rule belongs in
    the native. Compare interpreted against hand port one fighter at a time, since the other fighter's reaction to a
    different status sequence differs for unrelated reasons.

**Weapons and articles on the interpreter.** Weapon-side lua runs through `ult_lua_wpn_*` (natives in `ult_lua_wpn.c`, the
article model supplying kinetic types, ground, rider). Weapons modelled from their traces live in
`ult_article*.inc` (tiers, scripted, entry defs). Entrance props (Mario's pipe, Arwings, parasols, Poke Balls, ...,
claim `ult.entry.props`) are model-only articles with the game's kind | 0x10000 and negative ids, made by
`ult_article_entry_props` in live play, so the lua's `generate_article` never makes them and the trace harness is
unchanged.

## J. Effects from the game's own packages

Presentation only: the sim, its hashes and NETPLAY_BUILD_ID are untouched, and the other games' frames are unchanged.
Claims `ult.eff.*`, `ult.vfx.*`; divergence `ult.vfx.partial`.

| | Path |
|---|---|
| Packages | `effect/system/common/ef_common.eff`, `effect/fighter/<name>/ef_<name>.eff`; boss / stage / ui / pokemon packages exist but are not read |
| Reader | `engine/games/ultimate/ult_eff.[ch]` (EFFN container, VFXB sections, GTNT texture names, BNTX through `ult_tex.c`); tool `ulteffecttool [--arc A] PKG list\|set\|textures\|png\|scan\|dump` (`PKG` = `common`, a fighter folder, or an archive path; run with `ULT_ARC=` and `ULTX=` as `ultmodeltool`) |
| Runtime | `engine/games/ultimate/ult_vfx.[ch]`: a `VfxGame` adapter (slot `SM_GAME_ULTIMATE`) over `engine/fx/vfx.h`; the house's derived hit / dust events for Ultimate fighters are redirected to it (`VfxHouseSetup.redirect`, `.native`), and `ult_vfx_derive` turns each fighter's effect script into `UVFX_EV_EFFECT` events |
| Scripts | `UltMotionDef.effect` (`ult_match.c`) keeps the motion's `effect_*` script as an asset; the sim never runs it; the presentation walks it per tick (frames passed since the last tick: `scan_script`) |
| Frames of the game | `tools/ult_fxshot.py SCRIPT OUTDIR A-B`: the emulator with a real renderer through `run_probe.py --bg --shots`, one at a time; frames stay under `$SM_CACHE_DIR/ultfx/` (game data; may be committed in the repo) |

What the format gives: every handle name hashes to the hash an effect script uses (`ult.eff.container`); an emitter's
textures, colour / alpha / scale key curves, particle life, burst count, start frame, sprite-sheet divisions and blend
flag are read (`ult.eff.emitter`, tier 4).

What the runtime draws: billboards with the game's textures (colour: the texture's red picks color1 or color0, alpha =
alpha0 times the texture's alpha), each emitter's sprites over their life, the sets by name: hits by collision attr and
sound level (`ult.vfx.hit-effects`), landing / dash / run / turn smoke, FOOT / LANDING / EFFECT / EFFECT_FOLLOW ...
commands at their bone, OFF_KIND, LAST_EFFECT_SET_COLOR / ALPHA / RATE. The effect unit is 5 world units
(`ult.vfx.unit`).

Not drawn (see the divergence): emission shape and velocity, rotation beyond the emitter's start angle, hit-direction
orientation, the pivot of stretched sprites, particle colour randomisation, the EA* / F* attribute blocks, ribbons,
primitives and meshes (the shield bubble, models of `effect/**/model/`), gradient-textured glows, weapons' own effect
scripts, effects of other fighters' packages named by Kirby's copies, screen effects, the sound of any of it, pausing in
hitlag.

**Comparing with the game.** The game's own effect requests are logged per tick (`run_probe.py --fxlog`, claim
`ult.fx.effect-module`) and compared with ours (`ultimatesim --fx-out`, `tools/ult_fxcmp.py GAME.log OURS.fx.jsonl`):
rows are both / GAME ONLY / OURS ONLY / EARLY / LATE. See docs/porting/effects-lessons.md for the method and
docs/porting/fx-sweep.md for the whole-roster sweep.
