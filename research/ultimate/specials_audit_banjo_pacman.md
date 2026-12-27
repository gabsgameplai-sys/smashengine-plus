# Ultimate: Banjo and Kazooie, Pac-Man, which specials really compare (wave 32, task 48e)

Audit of 2026-11-05 in the style of specials_audit.md. Every scenario of both fighters was run with `tools/ult/ultdiff SCENARIO --open` (the suite's windows removed except the `--ignore hurtboxes.*`
every `sp_*` scenario carries). *open before / after* are the differing ticks of that run before and after this wave's fixes (8 scenarios were recorded in one Eden batch of 2026-11-05, 11:42 .. 11:48,
under the lock: their "before" is the first run against the unchanged sim). Pose family = a hurtbox pose blend of a few ticks, a record's `pos_prev` of an article's first record, a probe's unset field,
one float step: not a missing behaviour. Both fighters stay `approximate` in data/fighters.toml (not edited).

Verdicts: **verified** = the move's fighter, article and hit equal the game over the scenario up to the pose family; **partial** = a named blocker; **open** = wrong in play.

## Pac-Man

| Move | Scenarios | suite compares | open before / after | what the windows hide | verdict |
|---|---|---|---|---|---|
| Bonus Fruit, tap (neutral B) | sp_pacman_art, sp_pacman_ground (skipped, superseded) | whole 960 | 61 -> 61 | the key's spawn `pos_prev` (492), the hitboxes of the up special's loop from 764 (the bone 1.5 off, ult.pacman.hi-loop-bone), prev_state 841 | verified for the throw, flight and hit; the held fruits' places (hand animation) are not listed |
| Bonus Fruit held (80 / 30 ticks, full charge = key) | sp_pacman_hold | whole 800 | 1 -> 1 | the key's spawn `pos_prev` (552) | verified |
| Bonus Fruit next to Fox | sp_pacman_hit | to 675 of 700 | 11 -> 11 | the jostle after the hit (676, ult.pacman.fruit-jostle) | verified |
| Power Pellet, ground, next to Fox (tap) | sp_pacman_pellet | whole 700 | **345 -> 15** | the first tick of each hit stop runs one energy step in the game (360 .. 367, 377 .. 381: speed, the dash's power, hitbox places; ult.pacman.pellet-stop-step), the RETURN brake at the cliff (fixed in the second pass, see below) | **verified** except the follower item (141, ult.pacman.pellet-follower) |
| Power Pellet held 45 ticks (the full charge) | sp_pacman_pellet_hold (new) | whole 700 | 484 -> 16 | as above (379 .. 386) and a jostle with Fox (395 .. 401) | verified (the pellet's reach is two points of a line, ult.pacman.pellet-article) |
| Power Pellet with Fox gone (nothing is hit; chase, dash, return, ottotto) | sp_pacman_pellet_away (new) | to 625 of 700 | 468 -> 74 | from 626 the revived Fox walks back onto Pac-Man: jostle and pose family | verified (RETURN's run brake fixed: ult.pacman.pellet-air) |
| Power Pellet off the right edge | sp_pacman_pellet_edge (new) | whole 800 | 152 -> **0** | nothing | verified |
| Power Pellet, air (turn to the stick, falls with him) | sp_pacman_air (551) | to 719 of 1260 | 623 -> 563 | the steering height (571 .. 719: 0.9 under, ult.pacman.pellet-air-height); the rest of the file (720 on: the air hydrant and the Pac-Jump) | **partial** |
| Fire Hydrant, ground next to Fox | sp_pacman_hydrant | whole 800 | 0 | the standing box's hit flag (ult.pacman.hydrant-search) | verified |
| Fire Hydrant, air next to Fox | sp_pacman_airhit | whole 800 | 0 | nothing | verified |
| Fire Hydrant, air (water lifts him) and Pac-Jump out of it | sp_pacman_air (766, 986) | not compared (to 719) | in the 563 | everything from 720: single ticks of body / kinetic state at 720, 782, 1045 .. 1259, Pac-Man's own hit by the water at 1139 | **not compared**: ran before, never windowed; the first 60 records of the hydrant equal |
| Pac-Jump (trampoline), ground and from a dash next to Fox | sp_pacman_art, sp_pacman_uphit | whole 960 / to 336 of 800 | 61 -> 61 / 463 -> 463 | uphit: the first update dips 0.47 under the floor in the game, 0.26 in the sim (ult.pacman.jump-dip); art: the hi-loop bone | **partial**: the trampoline and its bounce equal; the hop out of a dash does not |
| Any special turned round (b-reverse), on the ledge, against a shield, at a wall | none | - | - | - | **not covered**: b-reverse is shared code (ult.input.special-reverse, open) |
| Throw of the fruit turned round, the pellet into a shield, the hydrant's water on a victim | none | - | - | - | not recorded |

## Banjo and Kazooie

| Move | Scenarios | suite compares | open before / after | what the windows hide | verdict |
|---|---|---|---|---|---|
| Egg Firing, tap, ground | sp_buddy_art, sp_buddy_egg_away | to 909 of 960 / to 909 | 31 -> 31 / 51 -> 51 | the egg's spawn `pos_prev` (353), Fox's revive and hit from 910 (egg_away) | verified (three bounces fitted: ult.buddy.egg-shape / -bound) |
| Egg Firing held (the Breegull Blaster), taps and walking | sp_buddy_egghit, sp_buddy_blaster | whole 800 / to 417 of 900 | 5 -> 5 / 474 -> 474 | blaster from 418: the second egg's first floor contact rests 0.106 higher than the same flight does in egg_away (ult.buddy.egg-bound-kind, open), the percent from 473, Fox's second hurtbox, the walk's fire motion rate at 661 | **partial** |
| Egg Throw in the air | sp_buddy_air (339) | to 369 of 1260 | 394 -> 363 | from 370: the egg's first floor contact (rest 1.8367 in the game, 1.1745 in the sim; bound kind length, not side) and everything after it (the air Beak Bomb, Shock Spring Jump, Wonderwing at 546 / 766 / 986 are not compared) | **partial** (open: the egg's spin phase at the floor) |
| Grenade Egg (down special, ground) | sp_buddy_art (down) | to 909 | in the 31 | nothing | verified (ult.buddy.bomb-bound, divergence ult.buddy.bomb) |
| Beak Bomb, ground (at Fox, then B again) | sp_buddy_art, sp_buddy_beakhit | to 909 / windowed, whole 800 | 31 / 57 -> 31 / 57 | beakhit: one more brake step in the first tick of the attacker's stop (343 .. 367: speed, place, hitstun digits; ult.pacman.pellet-stop-step) | verified except that tick |
| Beak Bomb, ground, off the right edge | sp_buddy_beak_edge (new) | whole 800 | 161 -> **0** | nothing | verified (the air fall of the end: ult.buddy.beak-air-gravity) |
| Beak Bomb in the air (away from Fox, held after it) | sp_buddy_airhold_art (new; sp_buddy_airhold skipped), sp_buddy_air2_art (new) | to 685 of 1000 / to 353 of 1100 | 266 -> 46 / 757 -> 746 | airhold: the second egg falls past its stable speed from 686 (2.4577 against 2.4); air2: the bomb lands during the dash near the ledge and the game stops at the cliff (354 on, ult.buddy.beak-land-cliff) | **partial**: the air fall (gravity brake -1.265 .. -0.352) equals the game; the landing at the ledge does not |
| Rear Egg (B with the stick back), tap and held | sp_buddy_rear_art (new; sp_buddy_rear skipped) | to 559 of 1000 | 301 -> 301 | from 560 the egg falls past its stable speed (as above), the walk's first record at 744 | partial |
| Shock Spring Jump, ground (tap, next to Fox, held 60 ticks, leaning away with a second press) | sp_buddy_uphit, sp_buddy_upfull_art (new; sp_buddy_upfull skipped), sp_buddy_art (up) | whole 800 / to 909 of 1100 | 1 -> 1 / 322 -> 193 | the first main of the status a tick late (ult.buddy.hi-first-main, 332 / 342 / 502 / 722), Fox's revive from 910 | verified up to that tick |
| Shock Spring Jump, air (toward Fox, held) | sp_buddy_air2_art (new) | to 353 | in the 746 | not compared after 353 | **not compared** |
| Wonderwing (down B) through Fox, B again | sp_buddy_wonder | whole 800 | 1 -> 1 | the article's spawn `pos_prev` (332) | verified |
| Wonderwing in the air | sp_buddy_air (986) | not compared (to 369) | in the 363 | everything | **not compared** (needs the egg first) |
| Any special turned round, on the ledge, against a shield, Wonderwing's hit on a shield | none | - | - | - | **not covered** |

## Fixed in this wave

1. **Power Pellet** (Pac-Man's side special: the move was missing; he steered at the point (0, 0) and flew up): the trail article 318 (`ult_ft_pacman_art.inc`), its place written into his work
   floats, the eat event, the dash and the return; the lifted fn_286a0 (`ultimate_lift.py status lua2cpp_pacman.nro`) shows the steering and the work ids; `get_gravity_radian` also returns its
   value in s0 (360 degrees were added to the aim); the first `SPECIAL_S_MOVE` tick leaves the floor, the dash that begins in a hit stop lands when the stop ends (and so asks for the cliff stop);
   the RUN_BRAKE reset of a lua stop energy brakes. sp_pacman_pellet 345 -> 15 differing ticks over the whole 700, the new `_hold`, `_away`, `_edge` 484 / 468 / 152 -> 16 / 74 / 0.
2. **Banjo's air Beak Bomb** (and the end of every Beak Bomb in the air): the lua resets the *gravity* energy with the stop energy's air reset type and scales its accel / brake / stable speed;
   the sim treated it as a rest-type reset, so the air bomb fell at a constant -1.265 where the game brakes it to -0.352. sp_buddy_beak_edge 161 -> 0, sp_buddy_airhold_art 266 -> 46.
3. `MotionModule::rate_partial` was a missing native (sp_buddy_blaster: `buddy status 483 exit: missing native`, the lifted fn_6d00 reads the upper body's rate); bound.

## What is left, in the order it shows in play

1. The egg's floor contact (Egg Firing / Throw bounce): the first bounce of an air egg and of the second egg of a series rest at another height than the sim's rhombus gives, and the bound
   kind threshold is 30 degrees, not 22.5 (claim ult.buddy.egg-bound-kind, open). Every egg after the first contact differs.
2. The first tick of the attacker's hit stop runs one energy step in the game (ult.pacman.pellet-stop-step): shared hit stop code, one step of speed (0.16 .. 0.18).
3. An air Beak Bomb that lands at a ledge, the Pac-Jump out of a dash (jump-dip), the air Power Pellet's steering height, the hydrant in the air and everything after it in sp_pacman_air.
4. Not recorded: Pac-Man's pellet on a shield or a platform, a hit on Pac-Man while he chases (the pellet's flag), Banjo's Wonderwing on a shield, the Shock Spring Jump into the ledge.

## Wave 37h (2026-11-07, task 53h): the Pac-Jump

| Move | Scenario | open before | after | suite compares | what is left |
|---|---|---|---|---|---|
| Pac-Jump out of a dash, ground, left | sp_pacman_uphit | 463 | 463 open (hitboxes and the loop's wait equal) | to 391 (was 336) | the first update's dip and the air fall's carry (ult.pacman.jump-dip: 0.214) |
| Pac-Jump (trampoline) from the air | sp_pacman_art | 28 | 25 (4 fields: hitbox 847 .. 864, prev_state 841) | whole (windows as before) | the hi-loop hitboxes equal from 764; 847 on is a different hitbox |
| Pac-Jump out of a dash, ground, right (new, recorded) | sp_pacman_uphit_r | - | x equal, y 0.214 off | recorded specification | as above |

Verdict: Pac-Jump **partial** (the hitboxes of the loop and their schedule equal the game, facing left to the tick and right in x; the start's dip is open). Claims ult.pacman.hi-loop-bone, ult.pacman.hi-loop-wait. Open and unchanged: the air Power Pellet's steering height (the target is the trail article's place less 0.964; the C++ that writes it is unread), the air hydrant, Banjo's egg bound kind (needs the egg's model rotation, an `--rdump` research recording). Proposed `specials` level for Pac-Man and Banjo: `approximate`.


## Wave 38b (2026-11-07, task 54b): the Pac-Jump's dip

| Move | Scenario | open before | after | suite compares | what is left |
|---|---|---|---|---|---|
| Pac-Jump out of a dash, ground, left | sp_pacman_uphit | 463 open (pos 0.214, ground / jumps_used / situation 338 .. 339) | 411 open, all after 391 | to 391 (the dip windows are gone: only prev_state 338 .. 391 stays out) | the second hop at 391 (the trampoline caught the fall; the game's hits Fox at 394) |
| Pac-Jump out of a dash, ground, right | sp_pacman_uphit_r | 263 open (y 0.214) | 0 to 391 (was a skipped specification) | to 391, prev_state out | as above |
| Pac-Jump from the air (trampoline) | sp_pacman_art | 25 open | 31 open, of which 6 are prev_state 841 .. 846 that was windowed from 552 on; the hitbox 844 .. 867 (0.6 in y) as before | as before | the second bounce's hitbox |

Cause (ult.pacman.trampoline-origin, ult.pacman.jump-dip): the trampoline article is made exactly 3.0 over the fighter's place before the dip, from the floor and from the air; the old rule (3.3695 less a 0.1555 fit for the water-lifted air case) made it 0.214 too high out of a dash, and that is what put the fighter 0.214 off (he is placed 3.48 / 3.5065 under the article). The game also has the fighter airborne from the status's second record and holds him under the floor for the start's records; the sim now does (pacman_hi_start in ult_env.c). Verdict: Pac-Jump **verified** to 391 (hitboxes, loop, trampoline, dip, situation); the bounce on the second hop stays open.

Power Pellet in the air (ult.pacman.pellet-air-height): the cause is **not** a height offset. The lifted fn_286a0 steers through a chain of dots first (ESA_POS_X0.. + the handles of the dot effects; the sim sets EAT_ESA_TOP at once because it makes no handles), and the game's heading in sp_pacman_air changes in three steps (ticks 571 .. 577: 0.884 degrees, 578 .. 580: 0.355, 581 .. 582: 10.1, then the dash), one per target. The article's place is the final target verbatim (C++ read: msg 0x1b6688506b, main+0xE2BEAC writes it into the work floats). On the floor all dots are level with the fighter and the floor hides it. A shift of the final target by 0.964 (tried) lowers the open ticks 563 -> 485 but is the wrong model. Needs the dots' places (record ESA_POS_X0..Y9 at MOVE's first tick, or model PUT_ESA_NUM points on the line to the article). The air hydrant (sp_pacman_air 720 on) cannot be compared before that: the dash ends the pellet at another tick and Pac-Man is off the stage by then. Proposed `specials` level for Pac-Man: `approximate` (unchanged).


## Wave 39c (2026-11-07, task 55c): the air Power Pellet's dots, the Pac-Jump's second hop, the egg's rotation

| Move | Scenario | first open difference before -> after | suite compares | what is left |
|---|---|---|---|---|
| Power Pellet in the air (the dots) | sp_pacman_air | 571 -> 578 (545 -> 598 differing over 1260: the later stages are one record late) | to 719 with the earlier windows | the advance to the next dot one record late, the dash, the air hydrant |
| Power Pellet on the floor | sp_pacman_pellet, _hold, _away, _edge | 0 -> 0 (the dots are level with the steering origin) | whole | nothing |
| Pac-Jump out of a dash, second hop | sp_pacman_uphit | 391 open (unchanged) | to 391 | the hitbox of the second hop's first record is (-25.75, 8.12) in the game and (-25.65, 7.72) in the sim: 0.4 lower, so Fox (10.25 away, hurtbox edge) is not reached at 394 and the game's hit with hitlag 9 is missed |
| Egg bound kind | sp_buddy_air, sp_buddy_egg_away | 370 / 376 (unchanged) | unchanged | the air egg's collision phase |

**Power Pellet dots** (ult.pacman.pellet-dots, fitted): see section 55c of status_interpreter.md. The lifted code needs, per dot, a valid effect handle and a work float pair relative to the fighter; the sim writes them while the pellet flies, 7 units apart (the parameter put_esa_distance reads 0.5 -> 5 units, which does not fit; 7 does), at the pellet's x less the fighter's plus 0.585, at 6.2286 over him in the air. The floor chain is level and cannot tell. The chain is fitted at one air recording.

**Egg, measured** (ult.buddy.egg-bound-kind): the model's z rotation (joint 0 of the egg's model, dumped headless) is exactly -18 / -8 a tick after a length / side bound but jitters before the first bound (mean 5.9 a tick, not 12); the three bounces of sp_buddy_egg_away match the rhombus (2.0954, 1.2005) at model angle + 38.1 degrees (mod 180) to 4 digits (rests 2.0839 / 1.1939 / 1.7776), the air egg (rest 1.8364 at model -72.98) does not. The blaster's second egg could not be dumped (the dump follows the first egg's model).

**Proposed `specials` level for data/fighters.toml:** `approximate` for Pac-Man (unchanged) and Banjo (unchanged).


## Wave 39j (2026-11-07, task 55j): the Power Pellet's dots solved, the air hydrant, the Pac-Jump's bounce hop, the egg's spin is a draw

| Move | Scenario | open before | after | suite compares | what is left |
|---|---|---|---|---|---|
| Power Pellet in the air (the dots, the dash, the return) | sp_pacman_air | 598 differing (first 578) | **0 to 1138** (first open 1139) | to 1138 (was 719) | the second hop's 1.2 damage hit at 1139 (a no_reaction hit on Pac-Man in the game, cause unread) and the third bounce at 1231 (the game's trampoline stands at 86.28 where the sim's is 3.4 lower, state 207 in the game) |
| Fire Hydrant in the air | sp_pacman_air (766 .. 960) | not comparable | equal (the dash ends on the game's tick now) | within the 1138 above | nothing |
| Pac-Jump out of a dash, second hop | sp_pacman_uphit | open from 394 (hitbox 0.4 low, no hit) | **0 to 520** | to 520 (was 391) | Fox's fall from 521 (the game's Fox is KO'd / in a different status; unread) |
| Pac-Jump out of a dash, right-facing | sp_pacman_uphit_r | 0 to 391 | **0 to 580** | to 580 | the second landing at 581 (the game bounces at 0.42 in status 207, the sim falls through to -2.95) |
| Pac-Jump (trampoline) from the air | sp_pacman_art | 31 (the hitbox 844 .. 867) | **0** | whole 960, the hitbox window is gone | prev_state 841 .. 846 stays windowed (207 against 16) |
| Egg bound kind, air Egg Throw | sp_buddy_air | 363 from 370 | unchanged | to 369 | the spin before the first bound is a random draw (below) |
| Breegull Blaster's second egg | sp_buddy_blaster | 474 | unchanged | to 417 | the same draw |

**Power Pellet dots** (ult.pacman.pellet-dots, now verified): the lifted fn_286a0 aims the speed straight at the current dot every record and advances the index when the aim origin is within 6 units. Solving the three recorded headings and the two advance records gives a gap of 5 units (the parameter put_esa_distance 0.5 x 10, so the old "7" was a fit of a shifted rule), a dot that stands at the pellet's place one record after the check (J = 1 = the pellet's step), at the pellet's own height over him (6.215 in the air), and a third dot put in MOVE's first record as an absolute place; the earlier 0.585 and 6.2286 were absorbing these. The chase, the dash, the return and the hydrant equal the game to 4 digits.

**Pac-Jump's bounce hop** (ult.pacman.hi-attack-scale, ult.pacman.bounce-jumps): SPECIAL_HI_LOOP's main runs Attack.set_power_mul(attack_mul ^ n) and set_attack_scale(attack_size_mul ^ n), n = the bounces (IW_INT_SPECIAL_HI_JUMP_NUM, which the trampoline's message sets). The scale lengthens the box's offsets (-0.5, 2.0) -> (-0.6, 2.4), which is the "0.4 low in y" of the audits before; the reach grows with it (Fox is hit at 394 with hitlag 9 and 7.56 damage = 6.3 x 1.2). The bounce also leaves jumps_used at 1.

**Banjo's egg** (ult.buddy.egg-bound-kind, divergence ult.buddy.egg-spin-draw): the lifted buddy_bullet FLY loop turns the egg by missile_init_angular_velocity x sv_math::randf(weapon, 1) x lr each tick until its first bound. The "irregular" series of 55c is that random draw, and the collision angle is the same rot_z, so the phase at the first floor contact is random: no rhombus, rectangle or ellipse with a free phase fits the four recorded rests (rms 0.08), and none should. Nothing in the sim changes (the fixed 12 degrees a tick reproduces the three ground bounces of sp_buddy_egg_away); the air egg and the Blaster's second egg stay compared up to their first floor contact.

**Proposed `specials` level for data/fighters.toml:** Pac-Man `approximate` -> `verified` candidate for the pellet, hydrant and Pac-Jump (the third bounce and the end of the up-special scenarios stay open: the orchestrator decides); Banjo `approximate` (unchanged: the egg's bounce is a random draw).

## Wave 40c (2026-11-07, task 56c)

| Move | Scenario | open before | after | suite compares | what is left |
|---|---|---|---|---|---|
| Pac-Jump third contact (second landing) | sp_pacman_uphit_r | 581 | **0 to 600** | whole (was 580) | the break's one-record hitbox (windowed at 584) |
| Pac-Jump, Fox in a tumble falling onto the trampoline | sp_pacman_uphit | 521 | **0 to 529** | to 529 (was 520) | Fox's LANDING_FALL_SPECIAL plays at 0.9667 against 1.0 from 530 |
| Pac-Jump out of the air, the third bounce | sp_pacman_air | 1231 | **0 to 1260** | whole (was 1138) | the 1.2 self-hit at 1139 (windowed: events at 1139, percent from 1139) |
| prev_state 207 of every bounce | sp_pacman_art / _uphit / _uphit_r / _air | windowed | **0** | no prev_state window left | |

**The third contact is not a bounce** (ult.pacman.trampoline-third, verified): after two bounces (three casts) a fighter falling onto the trampoline, Pac-Man or another, is put on its place and plays GIMMICK_SPRING (207, situation 4) for four records, then FALL_SPECIAL from rest; the trampoline breaks (state 3, nine records). The "trampoline stands 3.4 higher in the game" of 55j was this: the game's fighter is put at the trampoline's y, the sim's bounce put him 3.37 under it. Fox, 8.65 away in the tumble, is inside the contact (the width is now < 9).

**Open:** the 1.2 hit on Pac-Man at sp_pacman_air 1139 (a `hit` event with no attacker and no hitbox, no_reaction; divergence ult.pacman.self-hit; the source needs a watch on his damage in a recording).

**Proposed `specials` level for data/fighters.toml:** Pac-Man `approximate` -> `verified` candidate (the up special's three casts, the break and the fall after it equal the game on all four scenarios; the only open item is the unexplained 1.2 self-hit at a height of 144).

## Wave 41e (2026-11-08, task 57e): the trampoline break's box, Fox's landing after the board

| Item | scenario | open before -> after (`ultdiff --open`) | suite compares |
|---|---|---|---|
| The break's one-record box (damage 0, angle 90, size 2.0) | sp_pacman_uphit_r | 1 (item box at 584) -> **0 of 600** | whole, `items.*:584-584` window gone |
| the same on the third contact in the air | sp_pacman_air | 1234 -> **0** except the 1.2 self-hit | `items.*:1234-1234` window gone |
| the same, Fox held on the board | sp_pacman_uphit | 524 (box), 530 (Fox's landing rate 0.9667 against 1.0) -> **0 to 595** | to 595 (was 529) |

**The box** is the clip script `game_break` of the board article (agent pacman_trampoline), frame 3: a capsule (0, 0.3, +-0.5) on the board node, size 2.0, angle 90, kbg 1, bkb 0, flags air, cleared at frame 4. The node is the board model at 1.1 times the script's units (z along the facing: +0.55 forward, 0.33 up); the held fighter (GIMMICK_SPRING 207) is not offered to it, which is why the game logs an empty hit list. The sim now runs the script in the break (it ran none) and the hitbox hook places it. **Fox's landing** after the board: the helpless fall of a fighter whose own move gave no lag plays LANDING_FALL_SPECIAL at rate 1.0 over 29 records (the sim took 29/30); the foreign fighter held on the board gets `landing_frame` 29 (rate (cancel - 1) / 29).

**Open:** the 1.2 hit at sp_pacman_air 1139 (divergence ult.pacman.self-hit). New facts from the traces: R.O.B.'s Robo Burner log has the same event (a 1.2 `hit`, no_reaction, no attacker, 168 ticks after the status starts: sp_robot_burner_dmg 503) and neither depends on the height: R.O.B. takes it falling at 141.9 after rising to 162.8 unhurt, Pac-Man rising at 144.2 from 140.6; it is not periodic in the status frame (R.O.B. 144, Pac-Man 13). The damage module's float was to be found by an `--rdump` of `B/+a8/*` at 1138 and 1141 and watched with `--gdb` at 1137 (one Eden session, driver recipe in status_interpreter.md 57e); **the recording could not be made**: a stale Eden (PID 53064, parent 1, idle for 1.5 h) held every headless launch back. After the third contact the rest of sp_pacman_uphit differs from 596: the jostle push between the two lands the other way (the shared jostle family) and Pac-Man's own landing differs from 599.

**Proposed `specials` level for data/fighters.toml:** Pac-Man `approximate` -> `verified` candidate (unchanged from 40c: the only unread item is the 1.2 self-hit, which a Pac-Man player meets only above y 141, well past the stage's camera).
