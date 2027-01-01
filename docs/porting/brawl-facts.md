# Brawl engine facts for porters

*Read this before grepping the engine or writing a trace script. Part of [brawl.md](brawl.md). Function names are stable, line numbers are not (grep the name).*

## 1. Traces: what a row is, and the viewer you don't need to write

- A row is one JSON line per game tick; `tick` counts from the first gameplay tick the probe sees (probes/TRACE.md section 1). It is written at the
  **start** of tick N and describes the state tick N-1 left. `x.brawl.game_frame` = tick + 3 (the game's own frame counter). Entry is status 270 until
  about tick 117 in a 1v1 on Final Destination, so scenario inputs start after it.
- A scenario line `<tick> <port> <buttons> <sx> <sy>` is what the fighter reads **during** tick N, i.e. it shows in row N+1.
- Row keys: `tick game rng x.brawl{game_frame,seed} fighters[] items[] events[] hitboxes` (items, events omitted when empty). Per fighter: `port char state
  state_name state_frame anim_frame anim_rate pos facing vel{motion gravity control stop damage env_wind ground_movement jostle} jumps_used percent hitlag
  stick buttons hitboxes shield body hurtboxes x.brawl{energy_enabled situation motion_kind hit_stop_real_frame damage_reaction_frame cliff_no_catch_frame
  shield stick_reverse_x ecb_rhombus damage_log ...}`. `vel.*` are the eight kinetic energies in `BrawlExt.en[]` order (`BRAWL_KE_*`); `energy_enabled`
  is their enable bits. `state_name` is absent for a status we have no name for (`brawl_status_name`).
- **`tools/tracetl.py`** reads traces without a script:
  ```sh
  tools/tracetl.py TRACE schema [TICK]                    # every field path with a sample value
  tools/tracetl.py TRACE status 0 1                       # status runs per port: ticks, id, name, pos, percent
  tools/tracetl.py TRACE at 230-260 p0.state_name p0.pos p0.vel.motion items.0.pos --sim SIM.jsonl   # emulator|sim per tick, * where they differ
  tools/tracetl.py TRACE first-diff SIM.jsonl --tol 1e-3  # first differing numeric field (tracediff has its own rules; use `smdev sim` for those)
  ```
  `p0`/`p1` index `fighters` by port. Emulator traces are looked up in `$SM_TRACES` or the checkout's `build-sim/brawl/<group>/NAME.exp.jsonl` (group by
  name prefix: `sp_` specials, `hits_` hits, `proj_` projectiles, `land_`, `roll_`, `tether_`, `stage_`, ledge for the rest; `tools/suite.sh` is the
  mapping). Our sim's record of a scenario: `smdev sim brawl NAME`.
- `tools/suite.sh` maps scenario prefix to trace folder and holds the per-scenario `--ignore` lists (`DIFFX`, each with the divergence id in a comment
  above it, e.g. `hurtboxes.*` for Fox/Marth rolls). The Brawl profile in `tools/tracediff.py` lists the exact fields (`situation`, `motion_kind`,
  `energy_enabled`, `cliff_no_catch_frame`, item ids). An `--ignore` needs a divergence entry. Known failures: PORTING section 9.
- Recording several scenarios: `for n in a b c; do tools/dev/smdev.py trace brawl $n --no-sim; done`; give each checkout its own `SMDEV_OUT` (a shared cmake cache fails with "source does not match"); a stale `libdprobe.so` fails with `dprobe: ABI mismatch`.
- Lag of one tick or a stage in the tick (an article reads its owner's pose a tick late, hitbox end, velocity early or late): use `tools/phasefind.py`
  (PORTING section 8 step 2) instead of trying orders by hand.
- **Sound probe**: `BRAWL_PROBE_FX=ec,life` (fxrec.sh) also writes `sndModPlay` / `sndModPlayNo3d` / `sndModPlayStatus` rows (the owner's logical sound id,
  owner / article, `from` = the caller) and `sndPlay3d` / `sndPlay` rows (the id the sound engine got). Compare with
  `tools/brawl_sndcmp.py GAME.fx.jsonl OURS.sfx.jsonl` (ours: `brawlsim --sfx-out`). Claim brawl.sound.probe.

## 2. Which build

`smdev` runs tools from `$SMDEV_BUILD`, else `build-fe` or `build` next to the checkout (`smdev env` prints which). Configure `build` (RelWithDebInfo,
Ninja) and `build-fe` (`-DSM_FRONTEND=ON`); `brawlsim`, `brawltool` and `brawlshot` are in `build/`. Dolphin runs headless with
`QT_QPA_PLATFORM=offscreen` (run_probe sets what it needs).

## 3. The tick, in our sim (engine/core/sm_world.c `world_step`, then brawl_game.c)

Frame phases: `begin`, act, `stage`, move, collide, place, grab, detect (log only), resolve, late; entities in slot order (fighters, then articles).
For a Brawl **fighter** (`brawl_game.c` `act`, `move`, `collide`):

1. act: jostle pass (before the first fighter) -> `sm.frame++`, `pos_prev` -> rebirth -> hitlag countdown (`x->frozen`; while frozen only
   `controller_update`, `brawl_status_exec_stop` and, in collide, `brawl_check_transition` run) -> `controller_update` -> timers (hitstun
   `la_int[BRAWL_LA_DAMAGE_REACTION_FRAME]`, regrab lockout, intangible/invincible) -> `brawl_combo_update` -> `brawl_turn_update` ->
   **`brawl_status_exec`** (common statuses' execStatus; uniq `exec` for 0x112+) -> `motion_update` (animation advance).
2. move: `brawl_kinetics_update` = every enabled energy updates, position moves by their sum (Fighter::Kinetic).
3. collide: `brawl_env_update` (map correction) -> **`brawl_fix_position`** (brawl_psa.c: uniq `fixpos` of damage/cliff/special/grab; a pending status
   change; then the **subaction script** (thread 0), sfx, "other" thread, the **action script** (thread 1) and loops; then the uniq `execFixPos`; then
   pending status again) -> `brawl_status_post` (the transition check).
4. hit phases (detect/resolve) then `late` (uniq `late`: Ike's Quick Draw search). Articles: `brawl_art_act/move/collide` (brawl_article.c); an
   article's hitbox from its own script hits the tick after it is made, an item's and a fighter-script-made one the same tick (brawl.md, Snake notes).
5. A status change is `brawl_change_status` (brawl_psa.c): exit of the old status's script/uniq -> hit/slope/combo/cliff/article-owner notifications ->
   new subaction + `brawl_status_enter` -> uniq `init` (then `init_common` for <0x112) -> the action script's first step -> frame-0 events of the motion
   it chose -> `brawl_check_transition` -> uniq `fixpos` on the first frame for ported fighters. `brawl_psa_run_fresh` re-runs thread 0 for a status
   changed in Resolve.
6. **The one-tick "physics delay".** Most status changes happen in collide (the transition check, `brawl_fix_position`), after move has already summed
   the energies. A speed the new status sets (Jump's gravity-energy y, a dash's start speed, a special's burst) therefore first moves the fighter on the
   next tick: on Jump's first tick Fox is still at floor height (claim `brawl.kinetic.ground-movement`). Melee runs its interrupts before physics, so
   the same jump leaves the ground on the transition frame. Running energies (gravity, drift) are not delayed. Don't "fix" an off-by-one-tick takeoff
   this way; it is the game's order. A pack can remove it for the jumps, the fast fall and the directional air dodge: `rule.physics.delay` 0
   (research/brawl/physics_delay.md).

## 4. PSA, variables, requirements

- Scripts: `brawl_script.c` turns PSA (moveset) into core IR; **events execute in `brawl_script_flow`** (brawl_psa.c; one `case` per event group/id,
  comments carry the PSA name) and `brawl_requirement` / `req_eval` (requirement ids). A PSA event the engine lacks prints
  `brawl: event XXXXXXXX (Name) not implemented` on stderr (only `status 0x112.. has no uniq process` and requirement 0x2711 are noise).
  `brawltool ISO scripts NAME` counts decode problems.
- Variable ids (`brawl_var_get_i/f`): `mem = id>>28` (0 IC-Basic, 1 LA, 2 RA), `type = (id>>24)&15` (0 int, 1 float, 2 bit), `idx = id&0xFFFFFF`. For
  IC-Basic the **index** decides float or int, not the type bits. Storage: `BrawlExt.la_int[72] la_float la_bit[4]` and `ra_int[24] ra_float ra_bit[4]`
  (RA-Bit n = word n/32, bit n%32). Named LA slots: `BRAWL_LA_*` (brawl_game.h). IC-Basic: 3000+ = common fighter parameters (`brawl_ic_basic_f/i`),
  4000+ / 24000+ = the fighter's own data-header words; names in `gen/brawl_data.h` (`tools/brawl_gen.py`), and `smdev params brawl FIGHTER` prints the
  named attributes. Constants of a fighter's own code: read its accessor table (brawl.md step 5) with `brawl_lift.py DUMP funcs mNN` + `asm`, not from traces.

## 5. Kinetic energies and types (brawl_status.c)

- Eight energies in `BrawlExt.en[]` (`BRAWL_KE_MOTION GRAVITY CONTROL STOP DAMAGE WIND GROUND_MOVEMENT JOSTLE`), each `{speed accel stable brake limit mode}`.
  Updates: `brawl_kinetics_update`; per-energy `*_reset` / update functions carry `// ref:` addresses and the per-`mode` meaning.
- A kinetic **type** = PSA `0E 00 N` or a status data byte; `brawl_change_kinetic` is `ftKineticTransactor::changeKineticSub` and has a `case` per type
  with its address: 0 air control, 1 jump, 3 multi-jump, 4/5 cliff jumps, 6 / 10 ground / air specials (stop energy modes 0 / 6), 9 landing slide, 13
  flight along stop energy (mode 9), 14, 17 / 18 root motion air / turned, 20-22 ledge, 26/27 item dash, 30/31/32 damage, 33 shield break fly, 63 Super
  Jump Punch ground, 74 rebound; 100-107 are Meta Knight's own (`BrawlUniq.kinetic` + `.energy`). A type not listed prints
  `brawl: kinetic type N not implemented`: lift `ftKineticTransactor::changeKineticSub` (`brawl_lift.py DUMP func ftKineticTransactor::changeKineticImpl
  --follow 1`, the sub is at the address in the nearest `case`) rather than guessing from the trace, and add its `case`. Asking for the same type again
  keeps the energies (claim `brawl.ke.same-type`).

## 6. Ported-fighter hooks, articles, models

- A fighter's code is one `BrawlUniq` in `brawl_ft_<name>.c` (hooks and when each runs: `brawl_uniq.h`, comment per member), registered in
  `brawl_uniq.c kUniq[]`; articles: a `kArtFighters[]` row in `brawl_article.c` (ftKind, weapon kind per index, IC -> data-header map). Worked set:
  Fox/Falco, Marth, Pikachu, Meta Knight, Mario/Luigi, Snake, ZSS, Ike, Ness/Lucas, Falcon/Ganon (brawl.md sections of the same names).

## 7. Era notes: which tool answers what (so briefs can point at the right one)

| Question | Tool |
|---|---|
| What does status N do / which fields / which constant | `brawl_lift.py DUMP fighter NAME`, `func`, `data`, then `xref field/func/data`, `structs` |
| What does the move script do | `smdev script brawl F SUB --engine` |
| Moves of other fighters / frame data / intent | `tools/moveset.py` (SSBWiki tables) |
| Why is X one tick off | `tools/phasefind.py` |
| What is in the trace around tick T | `tools/tracetl.py` |
| Which `--ignore` / tolerance a scenario gets | `tools/suite.sh` `DIFFX` case list, `tools/tracediff.py` profiles |

## 8. Small traps found porting Wolf

- A hand-written gravity reset in a fighter's code (memset of the gravity energy, `accel` set) does nothing for a fighter that has never been airborne in
  the match: `x->grav_mul` is 0 until `reset_gravity` runs. Use `brawl_gravity_params(w, e)` (ftKineticEnergyGravity::resetEnergy mode 0) and then set
  `accel`. Symptom: `energy_enabled` agrees, `vel.gravity` stays 0.
- A fighter whose blaster is a gun article needs its weapon kind in `tracediff.py`'s `ignore_items` (Fox 30, Falco 35, Wolf 38) and in `art_code`,
  `art_param_layout` (brawl_article.c). The probe's `kind_name` names the kind: `grep -o '"kind":[0-9]*,"kind_name":"[a-z_]*"'` on the trace.

## 9. Small traps found finishing Luigi

- **The sim's RNG is exact, so the sim predicts which timing rolls a rare outcome** (Luigi's 1-in-8 misfire): scan the start tick in `brawlsim` (any trace
  as `--trace`), pick one that rolls it, then record that scenario. Emulator runs take seconds (`smdev trace brawl NAME --no-sim --ticks N`), so a search
  over 10-20 variants is cheap.

## 10. Small traps found porting Ganondorf's Flame Choke

- **A hitbox that never hits fighters.** Before concluding that a catch misses by a unit, look at the hitbox next to it: a 06 15 whose special flags (last
  argument) lack bit 12 (BrawlRE Hitbox_Flags "Bit 13", the first of the hit bits) hits no fighter; Ganondorf's Flame Choke strike (0x004F0083) is one.
  Normal attacks have 0x...F7FC3 / 0x4FFFC3 (bits 12-19). `brawl_hit.c` clears such a hitbox's ground/air flags, for Ganondorf only: Sheik's Vanish
  hitboxes (0xE04F0040) lack the bit too and need to hit, so bit 12 is not the whole rule. Symptom: our sim hits one tick before the game grabs, with the
  same geometry.
- **"The victim's pose comes from the grabber's file."** A common victim status whose motion has no CHR0 in the victim's own file (`brawltool subactions
  fox` says "(no CHR0)") plays the grabber's animation of that subaction, bound by bone name (`thrown_pose`, `brawl_game.c` motion length): Clung_*,
  Capture_Thrown and the Catched_*_Ganon family (0xE7..0xEA, motions 433..436). Check this first for a victim that stays at its position with
  `anim_frame` stuck at 0.
- **Damage that does not launch.** A victim status whose `checkDamage` returns 1 (Catched_*_Ganon) takes the percent from the throw's 06 0F and nothing
  else (no `damage` event, no knockback); its release is a status change of its own, and the first Damage_Fall after it has its own init (gravity speed
  -IC 3498): check `Status.getPrevStatusKind` in the lifted init.
- **A status change at the end of a motion comes before that status's fix position.** Catched_Air_End_Ganon's last frame does not run updatePosThrown; a
  status without a transition (Catched_Air_Ganon) does run it on its last frame. Don't generalise "skip fixpos when `motion_ended`".
- **A downward launch into the floor bounces** (claim brawl.damage.ground-bounce): a grounded victim at level 3 gets launch y times -IC 2014 when it
  points more than IC 2013 into the floor. Every meteor hit on a grounded fighter has it; the damage event logs the bounced launch.

## 11. Effect-spawn probe: how to use it

What the game spawns per tick (effects, shakes, quakes) against what we spawn. The probe is `probes/dolphin/brawl_probe.c` (section "effect-spawn probe";
a module of the repo, no emulator patch). It is **opt-in**: with `BRAWL_PROBE_FX` unset no hook is added and the trace is byte-identical; with it set the
trace rows are unchanged and a sidecar `NAME.exp.fx.jsonl` is written beside the trace, one JSON line per request.

```sh
# record + our side + diff, one command (-k reuses an existing trace; --ctx, --ec as below)
tools/fxrec.sh sp_wolf_laser_hit sp_captain_punch_hit hits_jab
# by hand
BRAWL_PROBE_FX=1 tools/dev/smdev.py trace brawl NAME --no-sim      # 1 = module requests; "ec" also logs ecMgr::setEffect
build/brawlsim --iso $BRAWL_ISO --inputs tests/brawl/NAME.txt --trace TRACE.exp.jsonl --out SIM.jsonl --fx-out NAME.fx.jsonl   # ours
tools/fxdiff.py TRACE.exp.fx.jsonl NAME.fx.jsonl --hits 3 [--ticks A-B] [--ctx] [--ec] [--tol 2]        # matched / only-in-game / only-in-ours by section
tools/tracetl.py TRACE.exp.jsonl fx hits [--ours NAME.fx.jsonl]                                          # the same through tracetl
build/brawlefls $BRAWL_ISO > efls.txt                                                                    # id -> name table fxdiff reads
```

- **Sections** in the diff: `spawn` (id-carrying requests against our script events, matched on owner port and id, same tick first then within `--tol`),
  `body` (`reqCommon`: the owner's own common-effect script, by script index), `screen`, `shake` (kind, frames), `quake`, `trace`, `house` (ours only),
  `ctx`, `ec`. Identical lines of one tick collapse to `xN`.
- **Reading it:** an ours-only `houseSpark` against a game-only `req ... by reqCommonEffectParam` is the hit spark replaced; game-only `body`/`shake`/
  `quake` have no counterpart in our engine at all. A hit by an article that ended in the same tick (ZSS Paralyzer, Wolf/Fox blaster) gets **no** house
  spark: `vfx_house_derive` sees the world after the step, where the article's slot is gone; `brawlsim --fx-out` mirrors that.

## 12. Victim-side hit effects

Hits show the game's effects, not the house spark: `BRAWL_EV_HIT_FX` (sim, cosmetic, `brawl_hit.c hit_fx`) -> `brawl_hitfx_plan` (`brawl_hitfx.c`) ->
`brawl_vfx.c hit_fx_spawn`. Check a change with `tools/fxrec.sh hits_jab sp_captain_punch_hit ...` (spawn/body/shake/quake sections; `brawlsim --fx-out`
writes the plan as gfx1102 / reqCommon / gfx1101 bone -2 / shakeReq / cmReqQuake rows). `SM_HITFX_LOG=1` on the app prints each hit's tick, element and
plan. Screenshot ticks are not event ticks: the displayed TICK runs about 30 ahead of the sim tick the event log shows, so take a series. A cosmetic
script thread must handle `SOP_WAIT_LOOP` (01 00) or it floods events (`brawl_sound.c run`). Facts: claims brawl.fx.hit-spark / hit-body-script /
hit-shake / hit-quake, brawl.psa.loop-rest-wait.

### 12.1 Lifetimes, body points, shake

- **Probe**: `BRAWL_PROBE_FX=ec,life` (fxrec.sh sets it) adds a per-tick scan of the effect manager's slots: `ecNew` / `ecEnd` / `ecAlive` rows, `reqCommon` rows with the body-point table and its script region, and the shake module's term table. Ours: `brawlsim --fx-life-out F` runs the Brawl adapter headless; `tools/fxdiff.py --life F` pairs them (section `life`); the app prints the same with `SM_FXLIFE_LOG=1`.
- **Lifetimes** (claim brawl.fx.life): a slot lasts until its model life (the EFLS model's first animation's frames; none = no end) and all emitters are done. A model with an animation is not kept alive by the "end with the action" flag; the Paralyzer hit's emitter is capped to the paralysis; every instance has a 20 s safety net.
- **Body script** (claims brawl.fx.common-effect-table, brawl.fx.body-points): reqCommon's table is shared (index 3-6 flame loops, 7-9 electric loops, each spawn at node -2 then `wait 5` + a model colour flash). Node -2 is a round robin over the fighter's body points (`BrawlChar.body`: node, x y z, w), placed once in the world, randomly turned, life 15.

- **Shake** (claim brawl.fx.shake-table): kind 1 = table x 0, -3, -1.5, 3, 1.5 per tick times lr, no decay. The quake is not measured.

### 12.2 Effect-model visibility (VIS0)

Effect models (EFLS brres) carry AnmChr / AnmClr / AnmTexSrt / AnmVis; `brawl_vfx.c` evaluates CHR0, CLR0, SRT0, PAT0 and the **AnmVis** track
(`brawl_mdl_vis0_apply`, per frame in `draw_model`), so parts show only on their frames (HitCut's parts on frames 1-10 of 21, the shock wave on 4-11).
Claim brawl.fx.vis0. Tools: `SM_FXMODEL_LOG=1` (stderr: each model's animation folders with frame counts and the visible draws per frame),
`SM_NO_VIS0=1` (ignore the track, for before/after shots). Shots: app `--demo-fight --shot-at 365,...`, crop around the hit. See
docs/porting/effects-lessons.md.

## 13. Playtest "place" in the Brawl probe

Mechanism and offsets: research/brawl/claims.toml `brawl.playtest.place-*`; code: `place_fighter` / `place_tick` in probes/dolphin/brawl_probe.c; test:
`tools/test_emu_place.py --game brawl` (ctest `tools_emu_place_brawl`).
- **You cannot call a game function from a probe** (hooks can read/write registers and memory, not set the PC). To make the game run something for a
  fighter, change data it reads: here the status module's request queue (`soStatusModuleImpl+0x4c`, drained by `processFixPosition` in the fix-position
  step). Ring word layout is **top 31..27, write cursor 26..22 (the NEXT slot to write, one past the newest element), size 21..17, full bit 16**; a wrong
  slot makes the game change to status 0xCCCCCCCC (the fighter's status then reads garbage and both fighters vanish). A cursor left one behind breaks
  only the game's NEXT own request after the place (egg escape, Samus's Bomb end, Pit's Wings end), so a place test must run a special that ends through
  the queue (`tools_emu_place_brawl_specials`). Tick-exact place in a scripted trace: `BRAWL_PLACE_AT` + `BRAWL_PLACE_MARKS`.
- **Writing the posture position is not enough.** The collision step sweeps from the ground shape's `grCollStatus` (shape+4: prev foot +0x14/+0x18, foot
  +0x1C/+0x20, previous rhombus at status+0x5C): leave them and a fighter placed from above a platform is pulled onto it, one placed from far below
  falls through the stage. `BRAWL_PLACE_DEBUG=1` dumps the status and rhombus at each place.

## 14. Throw and C-stick direction bugs

Both were an lr/direction read at a different moment than the game reads it, with different causes.
- **Back throw (claim `brawl.grab.throw-lr`).** `tools/brawltool ISO script <fighter> 0x72` (ThrowB) shows `06 0F` Throw Applier followed by `05 00`
  Reverse Direction in the same frame for Mario, Fox, Ike, Snake and Donkey Kong; `soCollisionAttackModuleImpl::hitAbsolute` only queues the hit, so the
  hit is made right after the script step (`BrawlExt.throw_pend`, flushed in `brawl_fix_position`; later, in the grab phase, it shifts the victim a
  tick). A throw scenario must really reach `Throw`: check the state list. Scenarios: `tests/brawl/hits_bthrow_*`.
- **C-stick smash (claim `brawl.input.buffer-view`).** A C-stick press made while the fighter cannot act yet (Run_Brake, the end of a turn, ...) is
  taken from the 10-frame input log a few frames later. The turn at the start of Attack_S4_Start reads the log entry the transition read, not the live
  stick (`ftControllerModuleImpl::setPrev` keeps the entry's address even after `clearLog`); `brawl_pad` keeps that view (`pad_view < 0`). Scenarios:
  `tests/brawl/hits_csmash_*.txt`.
- Method: sweep the *timing* of the input against the state's ability to act first (a press just before a state ends is buffered) before suspecting the
  status entry itself. A scenario that merely ends in the right pose proves nothing (grep the trace for the states you meant to test). Walk-start ramps
  below the controller's dead zone shift Walk by two ticks; ramp from 24 raw or more.

## 15. Snake traps

- **Probe inputs before about tick 210 do nothing** (the match accepts the pad then): put the first input at 215 or later (a "no state change at all"
  trace is this, not a probe bug). The D-pad works from there (`u` / `d`); D-left/right (`l`, `r`) are ignored by the probe but brawlsim accepts them.
- **Smash charge** (claim `brawl.smash.charge`): RA-Float 0 / RA-Bit 3 from the Hold's exit; Snake's usmash shell reads it. A charged rocket does fly
  further (apex 53 -> 115): check a documented mechanic against a trace before "fixing" it.
- **Controller dead zone** (claim `brawl.input.deadzone`): raw < 23 reads 0, values are raw x 0.0125. A missing dead zone shows as an article reading the
  stick steering to noise (Remote Missile). `misc_stick_deadzone*` scenarios.

## 16. The match camera

Code: `engine/render/brawl_camera.{h,c}` (the algorithm, pure), `engine/games/brawl/brawl_cam.{h,c}` (the World -> subjects feed and the stage block),
`engine/frontend/matchcam.c` (per displayed tick, interpolates the last two poses; F7 turns the game camera off, `--debug-camera` keeps the follow-all
framing). Claims and divergences `brawl.camera.*`. Check: `tools/camrec.sh SCEN` (records the game with `BRAWL_PROBE_CAM=1` into `<trace>.cam.jsonl`, runs
`brawlsim --cam-out`, `tools/camdiff.py` prints max/mean error), `tools/camtl.py` reads the sidecar, ctest `render_brawl_camera` (fixture
`engine/render/tests/data/brawl_cam_fd.txt`, from `camtl.py --fixture`). Scenarios in `tests/brawl_cam/` (not the suite: no trace folder).

**What the game does** (CameraController mode 2, `cmAIController::update` once a tick, from tick 208 = 3 before GO; before that the entrance cameras,
which we don't reproduce):
1. Subjects (`cmSubject`, one per active fighter): position = posture position + (0, attr 0x1F8 centre height); extents left/right/top/bottom from attrs
   0x1FC front, 0x200 back, 0x204 top, 0x208 bottom, mirrored with the facing; the *eased* extents (`cmSubject::shiftRange`: a tenth of the gap a tick,
   whole below 0.2) are what the box uses.
2. `getViewRangeNormal`: each subject's box is its position clamped into the stage's camera limits (CamLimit bones) plus the extents x the bubble scale
   (table by subject count 1.5, 1.32, 1.16, 1.0 x STPM +0x44), clamped again; the union is the box. Priority-3 subjects (all fighters) then add room under
   (0.38 x dist x tan(fov/2), up to 40) and over (0.1 x ..., up to 10, 0.8 of the lower).
3. `getDistNormal` + `getEyeAtTargetNormal`: dist = max(width / (aspect x 2tan(fov/2)), height / (2tan(fov/2))), clamped to STPM min / max (FD 83 / 1000);
   the widescreen picture is framed for **7/8 of the aspect** (aspect 1.7323 = 16:9 x 0.97443; factors x 0.875, y 1.0), tilt = stage tilt (STPM +0x34, FD
   -5 deg) + a term from the box's height (factor 0.05..), yaw = +-3.5 deg max from the box's middle.
4. `correctRangeEyeAt` (asm only): the four view rays meet z = 0 in a quad; eye and interest shift together so the quad lies in the camera limits (targets) / in the blast zone (the current camera, after smoothing).
5. Smoothing: interest x/y += (target - cur) x rate(box size: 0.05 below 120, 0.1 above 900); eye += 0.15 (x, y, z); while the target is nearer (zooming
   in) the eye's z moves by 0.03 x gap / (30 - n) for 30 ticks, then 0.2 of the rate. fov += 0.1 x gap (30 deg).
6. Output eye / interest + quake offset, fov 30 deg vertical. Frame dumps are 4:3 anamorphic: stretch to 16:9 before comparing.

Accuracy over our own sim is about 0.014 units mean on Final Destination; Jungle Japes (fixed camera) is exact. **KO / revival**: a fighter has two subjects; the normal one is off in Dead, Standby and Rebirth until RA-Bit 16 (the platform arrived); the KO subject holds the last place through Standby and eases to the revival point by 0.094 a tick in Rebirth.

**Stage block** (`BRAWL_WORD_CAMERA`): range = CamLimit bones, dead = Dead bones, STPM first entry floats at entry+0x28.. (fov deg, min, max, tilt deg,
tilt (mode 2), +0x3C x-factor, +0x40 y-factor, +0x44 bubble, +0x48, +0x4C time scale), centre = CamCntrN. `brawltool ISO stage NAME` prints them (the
entry is the base: not entry + 0x24 as the sound parameters' comment says). Fixed-camera stages (Jungle Japes, Mario Bros, Famicom: min == max
distance) set `[cmAIController+8] >> 24 == 1`: at = centre, eye = centre + (0, -d tan(tilt), d), no smoothing. We tell it by min == max (a guess; the
setter is in the stage module).

**Method**: (1) the lifted `.ps` lines hide paired-single code: read `asm` for anything geometric. (2) Fit the algorithm to the recording one stage at a
time using the recorded intermediates (box, targets, current), not the final pose. (3) The stage cache key is (size of BrawlStageInfo,
STAGE_CACHE_VERSION): use `SM_CACHE=off` while changing what is cached. (4) Keep camera scenarios to movement and jumps. (5) Not reproduced: entrance /
results cameras, zoom-ins (final smash, KO star), stage cameras (Norfair lava, Halberd, Port Town scroll), 4:3 mode, the quake (a CHR0 animation,
`cmQuake::loadResource`, scaled by `setQuakeAtOffset`; recorded as a decaying oscillation of about 6 units over 22 ticks).

## Ledge catch out of recovery specials

PSA 0C 09 (Allow/Disallow Ledgegrab) is not a boolean: its argument is the new cliff check kind (`Fighter::notifyEventAnimCmd` code 9:
enable/unableTransitionTermGroup(G_Chk_Air_Cliff), then `Ground.setCliffCheck(N, 0)`): 0 off, 1/2 the front / both-sides checks without kinds 3/4's
"position went down" condition. Fox's Fire Fox runs 0C 09 2 while moving and 0 on the ground branch, so it never catches on a rise. Group 10 and the
status data's kind do the rest (`brawl_cliff.c`). Find the events with `tools/dev/smdev.py script brawl FIGHTER --action 0x117`. Check with a scenario
per recovery (`ledge_recov_*`) and the state list for Cliff_Catch_Move. A generic back-stick turn for ported specials breaks Falcon's Dive/Kick: the
game turns them by the status data's start turn (brawl.status.start-turn).

## Fighter notes

Per-fighter findings that apply to other ports. Dump names, module numbers and ftKinds are read from the live data (`brawl_lift.py DUMP modules` /
`funcs mNNN` list a REL's classes by their vtable names; `fighter NAME` needs the fighter in the dumped match, e.g. `BRAWL_PROBE_DUMP="250:DIR/name"`
with a scenario's `fighters NAME fox`).

### Constants of a fighter's own code
- A fighter's IC 4000+ / 24000+ come from its `ExtendParamAccesser`: the pointer table (`asm` of vtable slot +0x1c; `stw r0, 16+4k(r7)` = float k, ints
  from 264+4j) points at data-header words 31.. plus an offset (byte offsets: divide by 4). A constants block whose accessor you have not read gives
  IC 4000+ = 0 and NaNs; `--dump-ic` prints the table. Fighters with two pointer lists (Bowser's 46 floats / 7 ints) are read the same way: the RAM base
  of the block = its pointer minus its file offset.
- A weapon's constants are inline in its article struct (word 13 is the pointer; an article's own constants block is its struct's 14th word); the
  article list's header words differ per fighter (Pit's bow id 1 / index 0; Link's 42, 44, 46..50; Zelda's 36..40; Popo's 43..47). `10 00` / `10 03`
  take the article's index; the trace's `item.id` is the match's serial.
- The status data table (`*(*(0x80B87FD0 + 12 * ftKind) + 0x1C) + 8 * status`: word 0 = log kind bits 6-9, id bits 10-17, force bit 18, kinetic byte
  `d[3]>>13 & 0xFF`) is not the moveset's action_flags words; read it from a dump. The kinetic byte names a fighter's own type for common statuses too
  (Sonic's Dash and Run are type 117): a Dash that "moves nothing" is this, not the control energy.
- Random draws: the trace's `rng` rows log every draw with its call site; `brawlsim.c kRngSites` maps a site to a purpose and the sim serves the game's
  value (`rng_gameplay(w, entity, "purpose", n)`, `brawl_randf`). Every draw a port makes, in the same order, must be a named purpose with its site, or
  the oracle can't feed it; a draw with others around it is matched by caller, not by order. A random reaction without a site passes or fails by luck.

### Recurring traps
- **A motion rate set in a status's uniq init does not last** (the action script's first step sets the subaction and its rate 1): set a rate a rule or a
  port changes in the status's exec, before `motion_update`.

- **A fighter's power multiplier** hides in `soCollisionAttackModuleImpl::getBasePower`: (add + status mul x (2nd mul x damage x mul)) x abnormal mul x
  **ParamCustomize.vf24(attack data)** x reflect mul; a fighter that scales some hits (Lucario's Aura) overrides that hook in its own rel.
- **Walls**: `brawl_wall.c` (touch queries, ftStatusUniqProcessPassive for statuses 0x60..0x6C), `brawl_env.c brawl_env_adjust`, `brawl_damage.c
  reflect_init` (the bounces); claims `brawl.wall.*`. isTouch bit 2 is the wall on the body's LEFT, 4 the right, 1 the ceiling, 8 the floor; the
  no-wall-jump material flag (0x80) is what isAttachable reads. Contacts near a junction of two wall lines are knife-edge: start an off-stage part of a
  scenario with a jump, not a run-off.
- **Areas**: a fighter's areas are the misc section's list at +0x1C (32-byte records; shapes 2..4 are built from the ground rhombus each frame); an
  area's rectangle is a **center and a size** (`gfAreaRectangle::setShape`), not corners. A model constraint moves the model, not the posture.
  `getDamageStatusKind` is the current status's index in the table at 0x80B0C798 (1 Down, 2 Down_Wait, 3 Down_Damage, ...).
- **Pack timing**: a Brawl move's timing is its subaction's animation clock; to retime a move scale that clock (`brawl.time.*`, `brawl_motion_step`),
  not a timer, and write multipliers a little above an exact ratio. `frontend_pmlcheck --measure` measures first actionable ticks the same way in two
  engines (jump pressed every other tick).
- **Kinetic type missing**: the sim prints "kinetic type N not implemented" once in its log; `changeKineticImpl`'s jump table maps N to its sub. A
  status with no uniq process can still move through its kinetic type (Item_Lift_Walk: type 53, control energy mode 13). Kinetic changes clear the
  speed of every energy left off.
- **Grabs**: a victim whose motion has no CHR0 plays the grabber's clip; `brawl_lift.Names(...).status_table(f)` names which class runs a status; a
  victim a thrower lets go in its fix position makes no fix position of its own that tick (`held_tick`).
- **Reflector and shield tests**: requirement 0x0B (Hitbox Connects) holds after a reflect or a shield contact too; the reflector is tested in
  the frame's pose, the hurt parts in the pose before (`brawl.reflector.frame-pose`).

### Per-fighter notes
- **Ice Climbers**: the sub-fighter is marked by LA-Bit 62; data header words 31..34 are Nana's four subaction tables; her pad is Popo's 5 frames
  late and her close-in pull is 5% a frame toward Popo's place. Nana is a CPU (`aiInput::child_update`; modes at aiInput+0x48: 121 copy, 122 chase,
  123 down or hanging, 124 AI act, 125..127 ladder / catch / swim; claims brawl.nana.*). Her act mode interprets the game's AI scripts from the user's
  own files (`brawl_ai_act.c`, claim brawl.nana.ai-data): decode the script pack first, read `asm` for `get_script_value` (the lifter loses floats and
  if-chains), and note the 0x60xx command ids have no script of their own (`get_script` falls back to the id's group). A CPU's pad has no group bits.
  The AI's picture of a fighter is readable from a dump (`aiStat` array at `[g_aiMgr + 0xf8]`, 452 bytes each; peeks `@80b8a2d8*+68*:120` for aiInput,
  `@80b8a2d8*+68*+44*:120` for aiAct; a peek at tick T shows what tick T-1 left). To get Nana off alone, have Popo shield five frames before the hit.
  An Ice Shot's hit area (`hitDataIceShot`) is hit by the other team's attacks: a probe "hit" event with no victim named is a hit on an article's area.

## Forcing a rare draw

A scenario's `seed N` line sets the game's generator before the match, but the number of draws before the one you want depends on everything that ran
before it (a dummy Fox's CPU draws four a tick; the item spawner's draws; the effects'), and the written seed is not the state at tick 0. So find the
seed by running: a probe run of about 240 ticks takes seconds, and one in 80 seeds draws a 1-in-80 lot (the sword 1 in 480, the Bob-omb 1 in 240, Mr.
Saturn 1 in 160). The sim takes the lot from the recorded trace, so only Dolphin runs can search. Keep the scenarios of one item identical to the
search scenario up to the draw (same fighters, same `dummy` line, same inputs before the pull): without a `dummy` line the second fighter draws no
random numbers, so seeds do not carry over. Peach's side of the stage also follows the seed.

The Dolphin probe reads the game image set in `BRAWL_ISO`, while brawlsim reads the extracted folder; run the suite in a shell without that override.
The first throws of an item are the turnip's table scaled per item (`brawl_art_items.c`): one traced throw per item gives the scale. A thrown item's
velocity is not in the trace: take the position difference of the first two state-5 rows and add the tick's gravity and friction back. A floor contact
is clamped on the same tick as the move that went through it, but an item only a hair under the line (0.003) is clamped a tick later: test with a margin.

## Items: the attribute file

The items' own numbers are `item/ItmParam.pac` `allParam` (record per itKind, 0xF0 bytes: floats ids 3401..3442, ints 23400..23413, a common block of 16
floats and 8 ints): `BaseItem::getParam(id)` -> `itValueAccesser::getConstantFloatCore / IntCore`. Meanings: f[1] throw scale, f[7] gravity, f[8] fall
limit, f[19] rest height, f[32] / f[33] bounce, f[34] friction, f[38] / f[39] hit speed damage, f[41] life, i[1] size class, i[3] trait. To find what
an id means, lift the item classes (`brawl_lift.py DUMP func ...` of BaseItem / it* / soItem* from the map, one call) and grep for the id.
`ItmCommonParam.pac`'s children (one ARC per item) are the item's own motion and event scripts in the moveset format.
- The item module's events (`1F xx`: 00 pickup, 01 / 0E throw, 04 scale animation, 0C item action, 08 generate) are in
  `soItemManageModuleImpl::notifyEventAnimCmd`; the common groups hold the item rules (`brawltool BRAWL section statusAnimCmdGroup_CHK_GROUND_ITEM` /
  `_ATTACK`, `action FIGHTER 155` Item_Throw, `158..164` swings; IC-Basic 21022..21025 and float 1033 are the swing's subactions and rate).
- Item damage = hitbox + f[38] + f[39] |v|, times the thrower's staleness 1.05. A state-5 item's hitboxes ride its model's nodes and a thrown item lands
  when its lowest node meets the floor, so both need the item's model pose. Heavy walk is kinetic type 53 scaled by RA-Float 4 (claim
  brawl.item.heavy-walk).

## Subspace enemies

Enemies are PSA-driven: `sora_enemy.rel`'s C++ holds no behaviour constants (walk speed, notice distance and gravity are script events reading the
24-word parameter block). Take what the motion data gives (`brawltool GAME enemy 23`: TransN travel per frame, hitboxes posed by the skeleton and CHR0
on every frame they are up, the script's `06 03` / `06 04` windows) and put the rest in claims as inferred; the lifter is useful for the death check
(dead area or an external kill message, no HP) and the `06 19` hitbox head. A script's hitbox events can sit inside an If / Else (reading a
subaction's events in a line double-counts both branches). A foreign entity of the Brawl module needs only a `code` and early returns in the `_inner`
dispatchers of brawl_article.c (the Trainer's pattern); its hits on fighters ride `art_vs_fighter` / `brawl_art_xg_out`. Recipe:
research/brawl/subspace.md. The ctest across games is `frontend_enemy`.

## Mechanic rules and pack timing

- Rule tests through the frontend session take seconds (`frontend_brawlrules` plays 30-odd short matches in about 2 s); teleporting the fighter in the
  World between steps, or holding both fighters in place in the air each tick (`pin`), sets up a ledge catch or a meteor cheaply. A rule that a common
  IC already holds (tech window 23052, ledge 23050 / 23051) is answered in `brawl_tune_i`, so it reaches every reader (C and PSA); a direct `brawl.ic.*`
  entry still wins. In the frontend session a victim's `fighter.hitlag` reads 0 through its hitlag; the reaction's init (LA-Basic 56 set) marks the
  first free frame.
- Settle a playtest claim by recording a chained scenario and running `tracediff` before reading code. A playtest's `engine.smr` replays headless
  (docs/PLAYTEST.md section 6); its pads become a scenario's lines directly (sx -128..127 as written).

## Stage modules

A stage module's live object: find one of its vtable functions in the dump, the vtable holding it, then the words equal to that vtable (each an
instance's +0x3C); `BRAWL_PROBE_PEEK="T,0,@ADDR:LEN;..."` then reads it at the start of any tick. The stage's module ran before the trace's tick 0
(Delfino's timer is 2217 as tick 0 starts), so a draw it made then is in no trace: pick the probe seed whose first draw matches the sim's. For render
checks `SM_BRAWL_HIDE=<material substring>` leaves materials out. Rising floors take a standing fighter (`EnvRules.ground_cross_rising`), sinking ones
passing down through him don't.

## Projectiles against reflectors, absorbers, counters and shields

`tools/xreflect.py` (suite groups `brawl-xr`, `melee-xr`) records every projectile against every reflector, absorber, counter and the shield as one cell
each and judges the outcome, not the whole trace (about 4 s a Brawl cell; 431 cells at `-j 5` take minutes).
- Brawl's probe logs no `reflect` event for some kinds and no `absorb` event: judge a reflect by the owner change and an absorb by the heal; count damage
  by the percent (it logs a hit once per hurt part touched and sometimes a contact that deals nothing). Recorded matrix traces are slimmed (hurtboxes
  emptied; keep the empty list, the sims take it as the sign the trace has hit fields); to measure a contact, record the cell unslimmed with
  `xreflect.probe_cmd` and compute each hitbox sweep's clearance to every hurt part in the logged pose and the one before.
- A reflect is often the weapon's own code, not `Weapon::reflect`: lift the weapon class's `notifyEventCollisionAttack` first (`brawl_lift.py DUMP func
  'wnClass::'` lists its overrides). Thunder Jolt jumps to the contact point and turns 90 degrees; the egg and G&W's food negate y as well; the needle
  and the food keep their own x speed; arrows turn their fall (y negated); the Aura Sphere moves by LA floats fed from its motion energy, so the reflect
  must turn that; the boomerang's `reflect` only sets LA-Bit 4, and `Weapon::reflect`'s mulAccel turns the acceleration's x too. A weapon whose life the
  sim set without `la_int[3]` dies the tick a reflect restarts it: set both. Weapons that move by their own energy or set their speed every frame need
  the reflect applied to that, not `x->speed`.

## Hit contact: depth and capsule-sphere tests

- **Shallow contacts are one rule**: `soCollision::check` flags a contact whose depth (ra + rb - distance, left by clCapsule's tests in the part at
  +0x20) is under 0.1, only for the attack / hurt pair; the attacker's checkLog drops it, the victim takes no damage and no reaction, and the search goes
  on to the next hurt part (`brawl_hurt_contact`, `brawl.hit.shallow-contact`; the logged no-damage contact itself is not made, `brawl.hit.shallow-log`).
  When a contact rule seems to need per-weapon margins, look for the depth the collision code leaves behind.
- **Attacks meet hurt parts as a moving sphere against a capsule**: an attack part is a clSphere (this frame's centre at +0x0, last frame's at +0x34),
  so `clSphere::check` -> `clUtil::chkCapsuleSphere` -> `chkCapsuleSphereSameScale`. Its depth: the sphere at last frame's centre first, then the capsule
  axis's point nearest the line of motion, reached within the move, measured to the move's nearest point (`brawl_capsule_sphere_depth`, claim
  `brawl.hit.capsule-sphere`). Hurt part scale vectors are uniform (`x.brawl.svec`: the bone matrix's column lengths) except where a bone swells
  (Ivysaur's head in his Wait: `chkCapsuleSphereScale`, `brawl_hurt_depth`); print that bone's `mat43_row_scale` before suspecting the pose. Hurt
  radius is model-scaled (`clCapsule::chkCapsuleScale`: data size x the part's scale vector; Fox 1.08).

## Slopes, walls, floors and areas

- **Ground movement**: on the ground the stop, motion and control energies all move along the floor with their length kept (x by the slope's cosine);
  `vel.*` prints the unturned speed. The ground move is a **length walked along the floor** (grCollisionTest::testGround: checkMoveLenXDown /
  getNextGroundLine loop): across a vertex the rest goes along the next line; off a floor's end the body leaves by the frame's flat move.
  `brawl_env.c ground_walk` runs before the shared `env_ground`. Lines of two collisions meet at **joints** (getNextVirtual; the links are made at run
  time, the collision file's +8 words are -1); the teeter edge (`ottotto_edge`) and the leg IK's floor height (`brawl_floor_y_follow`) follow them.
  **Floor friction** is per material from the stage's SCLA (+4 f32: grass 1.5, the icy 0.1 / 0.2 / 0.1) and scales the brake (and, under 1, the
  acceleration). A landing (kinetic 15) takes the summed (x, y) speed along the floor. Open: the model tilt on slopes (`brawl.slope.model-tilt`).
  Almost every Brawl trace is on Final Destination, so a slope rule needs its own recording (`sp_slope_run_diddy`).
- **Ground correct kind**: the map correction picks its operator by the ground correct kind, not by the situation (`soGroundModuleImpl::update`: 1
  Ground, 2 GroundCliffStop, 3 GroundOttotto, 5 Air, 6 AirPassable, 8 GroundCliffStopFront), and `Ground.isTouch(8)` reads the collision status that
  correction left, so a script's `09 00 2` lasts until the next correction (`brawl.env.correct-ground-op`). Ours still keys the correction on the
  situation except for Snake's DownBoundU.
- **Which fighters use a common uniq process**: a fighter's builder (its `ft_<name>.rel`) swaps common statuses' processes with
  `Status.setUniqProc(id, &instance)`, and the instances live in sora_melee's .bss, so a dump of one match only shows the loaded fighters'.
  Add every `ft_*.rel` to the dump with `tools/brawl_relimg.py`, then scan their code for the `lis`/`addi` pair of the instance's address
  (find it in the process's `__sinit`): that is how Ness, Lucas and Yoshi were found to share the inherit-the-air-jump processes for
  Attack_Air and Escape_Air (`brawl.jump.aerial-inherit`). Ten minutes, against reading each fighter's module.
