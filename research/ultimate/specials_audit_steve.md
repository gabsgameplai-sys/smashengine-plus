# Ultimate: Steve (pickel), which moves really compare (wave 32, task 48a)

Audit of 2026-11-05 in the style of specials_audit.md. Every scenario of the fighter was run with `tools/ult/ultdiff SCENARIO --open` (the suite's windows removed except
`--ignore hurtboxes.*`) and again with the overlay's status-number fields set aside (see below). 11 new scenarios were recorded in two Eden batches of 2026-11-05 under the lock
(about 28 s each); the first batch's probe did not name the TNT, the block, the anvil, the fire and the lava, so every scenario was recorded once more with `items.rs` naming them
(`pickelbomb` 0x1AF and `pickelobject` 0x1AE as items; `pickel_forge` 0x238, `pickel_melt` 0x241, `pickel_fire` 0x243, `pickel_wing` 0x22f, `pickel_stone` 0x233 as weapons).

**Two routes.** Steve is hand-port only when `ULT_LUA` is unset (`kHandOnlyByDefault`; the common statuses interpreted would not call the overlay). The suite's old `sp_pickel_*`
scenarios ran `ULT_LUA=all ULT_LUA_SPECIALS=all` (everything interpreted except what `ult_pickel_hand_keeps` says), so they tested a route nobody plays: the mining and the cart were
exact there (0 of 815 and 0 of 535 ticks) and wrong in play (406 and 608 differing ticks in the unchanged play route). This wave makes the play route run the statuses the hand port
does not keep on the interpreter too (plain mining 0x1EE .. 0x1F0 and SPECIAL_N's pre, the side special, the cart's rider and the cart weapon; the common statuses stay native:
claim ult.pickel.default-scope). The new `sp_pickel_steve_*` scenarios run the play route; the old three keep the suite's explicit route.

**Overlay status numbers.** The game gives mining (N1_*), the continual blocks (N3_*), the sword / axe swings (ATTACK_WAIT .. ATTACK_LANDING_LIGHT 0x1E1 .. 0x1EA) and the redstone
walk (LW_WAIT / WALK / WALK_BACK 0x214 .. 0x216) their own copies of the movement statuses; the hand port runs the movement status with an overlay (divergence
ult.pickel.overlay-ids). The trace's `state`, `state_frame`, `prev_state`, and for some `kinetic_type` / `energy_enabled` therefore differ for those spans: the windows below set
`state state_frame prev_state` aside and stop before the first difference in anything else. The redstone walk reports the game's ids now (`ult_pickel_trace_lw`).

Verdicts: **verified** = the move equals the game over its scenario up to the pose family and the overlay ids; **partial** = a named blocker; **windowed** = the suite compares to a tick.

## Table

| Move | Scenarios | suite compares | open (play route, ids included) | what the windows hide | verdict |
|---|---|---|---|---|---|
| Neutral special, mining: held (several swings), follow-through, tap, held with a walk, held and released walking | sp_pickel_mine | whole to 814 (suite route) | 66 (suite route) / 0 differing fields besides the ids (play route, after this wave; 406 before) | 815 .. 817: the Turn after the walk a tick late (suite route only; the play route's native Turn equals) | **verified** (what a dig yields is not in the trace: materials are unrecorded) |
| Neutral special, crafting table | sp_pickel_steve_table | to 423 | 312 | Steve was not in reach of the table (the recording mines instead: N1 at 341, the pickaxe and shovel props 573 / 560 appear): crafting itself is **untraced**; 424 on is a swing's hitbox bone (the partial pose family) | **partial**: recorded specification wanted (stand under the table at tick 240+, `ult.pickel.table-entry-pos` not measured) |
| Neutral special in the air (Create Block) | sp_pickel_steve_block | to 365 | 569 | the game enters SPECIAL_N3_FALL (514) with the FALL motion and builds nothing in this recording (no 0x1AE item appears: the block is refused, `ult.pickel.block.forbid`); ours plays status 476 with a 23-frame `special_air_n` motion (29 frames in the game), the fall and the landing at 377 equal | **partial**: the block itself not seen in the game; the status and motion differ (pose) |
| Side special (Minecart), ground | sp_pickel_ground | to 534 (suite route) | 447 | the cart's hit on Fox at 535 (13.29 against 10.63 damage, hitlag 12 against 10, knockback 81.56 against 78.80), the rider's set-motion restarts (`anim_frame` 513 on), then the dummy | **partial** (open: ult.pickel.cart-hit-power) |
| Down special, TNT (tap), plate (tap with TNT out), redstone walk (held) | sp_pickel_down, sp_pickel_steve_down | to 652 | 659 / 654 | the TNT is an item (0x1AF) in the game and a piece here (`--drop-item-kind 431`); the wings' velocity record 646 .. 652; the glide | **verified** to 652 for the TNT, the plate and the walk: LW_WAIT is 19 ticks after the release (this wave), energies 760, kinetic 6 |
| Down special, TNT next to Fox, plate, a step over it, a smash into it | sp_pickel_steve_tnt_hit, _tnt_step, _tnt_swing | to 399 | 360 each | Steve's jostle of Fox from 400 (0.15, Steve's body width), then the TNT: the game never blasts (no plate press by Fox standing on it for 100 ticks, none by Steve, a smash launches the TNT unlit); ours blasts at the press (491, 35.28) and at the hit (493, 25.2 twice) | **partial**: the blast rules are wrong in these cases (ult.pickel.plate-open) |
| Up special, ground (HI_JUMP, HI_WAIT, glide) | sp_pickel_down 641, sp_pickel_steve_elytra_ground | to 652 / 345 | 659 / 554 | the glide from 653: the game's stop y falls 0.1 a tick, the model 0.03 / the hand port's simplified glide; velocity record of HI_WAIT | **partial**: HI_JUMP and HI_WAIT equal the game (position exact to 652; before: the jump launched at 3.48 over 20 ticks); the glide is open (ult.kinetic.type-9) |
| Up special from a full hop, steered | sp_pickel_steve_elytra | to 390 | 609 | HI_JUMP's stick drift (vel.control -0.425), the glide, the firework, the fall special at 448 | **partial** |
| Jab, forward tilt, up tilt, down tilt (fire), down smash (lava) | sp_pickel_steve_tilts | to 393 | 366 | the jab hits at 394 (hitbox 0, hurtbox 0 against 4 / 8 in ours: the shared hurtbox pick; the hitbox bone follows the upper-body swing in the game, the main pose here); the later moves hit nothing (Fox is knocked away) so the fire (`pickel_fire`) and the lava (`pickel_melt`, 628 .. 674) are compared only by their spawn in the open run | **windowed** |
| Forward, up, down smash | sp_pickel_steve_smash | to 402 | 357 | the forward smash hits at 403 with 15 damage and bkb 34 in the game, 12 and 20 in ours (ult.pickel.smash-damage); the lava is made at 628 | **partial** (open) |
| Aerials (neutral, forward, back, up) and the down air (anvil, twice) | sp_pickel_steve_air | to 372 | 492 | the neutral air starts as status 487 (ATTACK_AIR variants) with the FALL motion in the game against our JUMP motion; the anvil (0x238) at 937 .. 1056 | **windowed** |
| Grab, pummel, down throw (anvil), forward throw | sp_pickel_steve_grab_d, _grab_f | to 402 | 192 | the fishing rod pull (Fox's place in the line, 404 on), the pummel hitlag (14 in the game, 0 in ours at 431) | **windowed** (the grab's catch is not Steve's: it falls back to the hand port with any foreign fighter) |
| Cart ride, jump out, TNT blast on the stage, fire / lava hits, fishing rod article | none beyond the above | | | | untraced |

## Where the open differences are, in the order they show in play

1. **The glide** (up special, from 653): the recovery's path. With the interpreter it equals the game to the first glide tick and then loses 0.07 of y speed a tick (the game: -0.1,
   constant, with the x speed growing -0.395 -> -0.433 -> -0.461; the exec computes -0.03 from gravity_h 0.02 and gravity_v 0.04 at the 45-degree pitch). The real code is
   being executed, so one of its inputs differs (not found: parameters, flags and pitch read as in the lift). The hand port's simplified glide stays the default; this wave makes
   its start exact (position equal to 652) and its error smaller (30 against 20 units at tick 430 of sp_pickel_steve_elytra).
2. **The cart's hit power** (13.29 against 10.63): the same factor 1.25 (9.5 x 1.2 x 1.1661 against 0.9327) shows in the forward smash (18.9 against 15.12): the tool-dependent
   hitbox data (15.0 / bkb 34 in the game, 12 / 20 in ours) suggests the game's smash runs a tool variant of its script at the start (tools wood at the match's start).
3. **Crafting** and **the block** were not seen in the game by these recordings.
4. Hurtbox / jostle families (shared).

Shared blockers this audit did not touch: the hurtbox pick of a hit (`ult.hit.hurtbox-pick`), the jostle depth of Steve's body (tnt_hit 400: Fox is pushed 0.15), the partial
bone set (`ult.motion.partial-set`).

## Wave 34f (2026-11-06, task 50f)

- **Forward / up / down smash**: the tool a smash's start asks for (wood sword: 15.0, bkb 34, element cutter) now stays through the hold and the swing (the hand port dropped it at the status change): `sp_pickel_steve_smash` compares to 627 (was 402; 357 differing ticks open before, 0 to 627 and 138 left after it: the lava item at 628 and the up smash's kinetic type 6 against 16 for 6 ticks, set aside). Row verdict: **verified** (ult.pickel.smash-damage).
- **Crafting**: needs materials. With none the neutral special at the table mines (three recordings: on the table's spot, 4 units to either side, 29 units away). After a 300-tick dig (`sp_pickel_steve_craft_mined`, recorded) the next tap is N2 -> CRAFT -> SUCCESS (681 .. 737) and the sim equals the game through the whole craft and the next 40 ticks (windowed at the overlay ids and a swing's hitbox bone from 781). Row verdict: **verified** (ult.pickel.craft-mined). Not seen: the failure path, the repair, a craft with the menu.
- **Cart**: the cart is a trace item now (`sp_pickel_steve_cart`, recorded): its box is the sim's (9.5, bkb 60, kbg 74, angle 43, size 3.5), its hit on Fox is 1.2504 times the engine's and the factor is not the smash's (ult.pickel.cart-trace, open). Found with that scenario: when the cart is Steve's first special his ride does not move him in x (ult.pickel.ride-first-stuck, open, sim bug, 358 differing ticks). Row verdict: **partial**.
- Not done: the glide (ult.pickel.glide-gravity), the block (the game refused it; needs the materials the dig gives, not recorded), the TNT blast rules, the shared hurtbox / jostle families.


## Wave 35g (2026-11-06, task 51g)

Recorded in one headless Eden batch under the lock (5 scripts, 134 s): `sp_pickel_steve_cart_near` / `_mid` / `_far` (the cart at other contact speeds), `sp_pickel_steve_block_mined` (a 300-tick dig, then four air specials), `sp_pickel_steve_tnt_fire` (the down tilt's fire at the TNT). Differing ticks open (windows removed except the play-route ids) before -> after, and what the suite compares now:

| Move | scenario | open before -> after | suite compares |
|---|---|---|---|
| Side special (Minecart), first special of the match | sp_pickel_steve_cart | 418 -> 0 to 445 (the cart meets Fox a second time at 453; 387 open from 373: the rider's set-motion restarts, 446 on the two paths) | to 445 (was 341) |
| Cart at higher / lower contact speed | sp_pickel_steve_cart_near / _far | new: 117 / 151 -> 0 to 455 / 505 | to 455 / 505 |
| Cart after a 12-tick dash | sp_pickel_steve_cart_mid | new | to 364 (the dash's run-brake slide is 0.075 short from 365: shared) |
| Cart after a mining tap | sp_pickel_ground | passes to 534 as before | to 535 (was 534) |
| Create Block with materials | sp_pickel_steve_block_mined | new: 553 -> 0 to 793 | to 793 (the block vanishes at 792 in the game, ours stays: ult.pickel.block-cell2) |
| TNT lit by fire | sp_pickel_steve_tnt_fire | new, recorded | to 399 (Fox's jostle of 400, shared) |

**Cart: verified** (first special, hit tick, damage, hitlag, events, anim, box; four contact speeds 0.91 .. 1.50): the stop energy of a never-set-up energy was clamped to 0 (ult.kinetic.stop-limit-open), the cart shows DRIVE in Steve's DRIVE record (ult.pickel.cart-start), hits a record after the geometry (ult.pickel.cart-reach), its power is a line from 0.8 (ult.pickel.cart-power: the old 'same factor 1.25' was the lerp's 0.5 low end), takes the hit stop (ult.pickel.cart-hitlag). Left: the rider's set-motion restarts, the second meeting (ult.pickel.cart-open).

**Create Block: partial -> verified for one cast** with materials: N3_FALL plays the fall motion with the special_n3 swing, the block is made in the record whose status_frame is 3, lifts Steve onto it and he lands (N3_LANDING 14 records). The three other casts of the recording were the down special (TNT in the air, 528), the side special (cart, 519) and the up special (elytra, 521): the stick was not neutral. Not seen: the failure path again (sp_pickel_steve_block passes as before), the held special's continual blocks (ult.pickel.block.*), a block's life (65 records here, 3600 in the parameter), a second block's cell.

**TNT: still partial.** Fire lights it (ult.pickel.tnt-fire: launch, plate to state 1, blast 11 records later), the sword does not, the plate never lit it in four recordings. Our TNT blasts ignition (10) records after any hit and at a plate press. Not changed: the rule that makes the fifth flame hit ignite (and not the first four) is not found, and the pre-TNT jostle difference (Fox pushed 0.15 at 400 by Steve's run-brake pose) hides everything after 399 in all five TNT scenarios.

**Glide: still open** (ult.pickel.glide-gravity). Traced the exec of the glide (status 524) native by native under ULT_LUA_PICKEL_HI=1: gravity_h 0.02 and gravity_v 0.04 weighted 0.5 / 0.5 (the pitch -45 over 90) give 0.03, it sets the stop speed (-0.4278, 1.3752) = 1.4052 - 0.03 and zero accel / brake / stable speed. The game's 0.1 a tick is not in this exec: the missing 0.07 is another term (the fighter's air_accel_y is the candidate, applied by an energy that is not the stop energy, or a second exec per tick). No recording was needed; the next step is a --wlog @natives of the glide in the game.

**Proposed `specials` level for data/fighters.toml:** keep `approximate` (not edited here): the cart and the neutral special (mining, crafting, block) are exact on their scenarios; the glide, the TNT's lighting and the block's life are not.


## Wave 36c (2026-11-06, task 52c)

Recorded in one headless Eden batch under the lock (4 scripts, 174 s) after a `--rsearch` + `--gdb` + `--wlog '*'` research pair on the glide (3 more short runs):

| Move | scenario | open before -> after (windows removed) | suite compares |
|---|---|---|---|
| Up special on the ground (HI_JUMP, HI_WAIT, glide, firework, fall) | sp_pickel_steve_elytra_ground | 554 -> 4 (the firework hitbox is one record early in the interpreted glide) | the whole script (900 ticks), hitboxes 367 .. 383 set aside |
| Up special after a hop, steered | sp_pickel_steve_elytra | 609 -> 556 (the glide equals to 447; 448 on is the crash on the floor, ult.pickel.glide-crash) | to 447 (was 390) |
| Up special then a second one in the air | sp_pickel_steve_down / sp_pickel_down | 654 / 659 -> 0 to 1085 (steve_down) | to 1085 (was 652) |
| Block's life | sp_pickel_steve_block_mined, _block_life (new) | the block stayed 3600 records -> gone at the game's record (Steve falls at 794) | block_mined to 863 (was 793), block_life to 793 |
| Side special off a ledge | sp_pickel_steve_cart_edge (new) | 397 -> 0 to 560 (the DRIVE motion's phase hidden) | to 560 |
| TNT: jabs | sp_pickel_steve_tnt_jab (new) | recorded, compared to 399 (the Fox jostle) | to 399 |
| TNT: plate with Fox hopping over it | sp_pickel_steve_tnt_plate (new) | recorded, compared to 399 | to 399 |

**Glide: verified** (ult.pickel.glide-gravity, ult.pickel.glide-limit). The two-wave hunt for "0.07 of y speed" ended in the lua itself: the exec reads FIGHTER_PICKEL_STATUS_SPECIAL_HI_FLAG_GROUND_START and with it on replaces the gravity by a flat 0.1 (parameter 0x181bbfd856, read by the game at pickel+0x26aec and never by the sim: found by diffing `--wlog '*'` against the sim's own param reads). A write watch on the energy had already shown the game's lua writes y - 0.1 itself. Air-started glides fall by the 0.03 lerp (sp_pickel_steve_block 798). With the flag set by the up special's first frame on the ground, KINETIC_TYPE 9 without a speed cut (the firework drives the glide to 3.39), the up special's statuses run on the interpreter by default (`ult_pickel_hand_keeps`; `ULT_LUA_PICKEL_HI_HAND` keeps the old hand port for research) and the glide's positions equal the game's to 1e-4 over 900 ticks. Row verdict for the up special: **verified** to the glide's end; **open**: the end on the floor.

**Create Block: the block's life** is fitted (ult.pickel.block-camera): not `life` 3600 but the HP running out through the camera-range multiplier (one place); the failure path and the held special's continual blocks are still unrecorded.

**Cart: verified** also off a ledge (ult.pickel.cart-edge).

**TNT: still partial.** Fire lights it (five flames), a sword does not (now in the engine); the plate triggered by a fighter knocked across it, the 10 + 9 record chain and the launch's flight are not modelled (ult.pickel.tnt-fire, plate-open).

**Proposed `specials` level for data/fighters.toml:** keep `approximate`, but the neutral special (mining, crafting, block with its decay), the side special (cart, also off a ledge) and the up special to the glide's end are now exact on their scenarios; the TNT's lighting/plate and the glide's floor crash are the open blockers.



## Wave 37c (2026-11-07, task 53c)

Recorded in one headless Eden batch under the lock (6 scripts, 183 s) and one more launch (the corrected `sp_pickel_steve_blockedge`, 36 s): `sp_pickel_steve_tntfar_jab` / `_plate` / `_fire` / `_smash` (the TNT with Steve alone beside it: no dash at Fox, so no Fox jostle), `sp_pickel_steve_blockhold` (the held special after a 300-tick dig), `sp_pickel_steve_blockedge`. Differing ticks open (windows removed except the play-route ids and the hurtboxes) before -> after, and what the suite compares now:

| Move | scenario | open before -> after | suite compares |
|---|---|---|---|
| Up special after a hop: the glide's crash on the floor, the fall after it and its landing, the firework boxes | sp_pickel_steve_elytra | 609 (546 at the start of the wave) -> **0 of 1000** | whole script (was to 447) |
| Up special on the ground | sp_pickel_steve_elytra_ground | 4 -> **0 of 900** | whole script, nothing set aside |
| Create Block, the refused cast, the air TNT's hop, Steve landing on the TNT | sp_pickel_steve_block | 569 -> 0 to 662 (the hop's first speed is 0.0103 high: 506 .. 560 set aside; 663 on is the side special's motion phase, ult.pickel.cart-open) | to 662 (was 365) |
| Create Block held on the block | sp_pickel_steve_blockhold | new: 476 -> 0 to 793 (the block lasts 131 records in the game, 65 in the engine) | to 793 |
| Down special TNT, plate, Steve walking / landing on the plate, life blast | sp_pickel_steve_tntfar_plate | new: 0 of 777 (item count at 778 .. 780, the blast) | to 777 |
| TNT hit by a jab, a smash, fire | sp_pickel_steve_tntfar_jab / _smash / _fire | new: compared to the first hit on the TNT (423 / 430 / 457) | to those |
| Create Block off the stage's edge | sp_pickel_steve_blockedge | new: Steve's dash stops at the edge in the game (ult.pickel.dash-edge-stop, open) | to 694 |

**Glide crash: verified** (ult.pickel.glide-crash, glide-script-late): the glide's ground shape is the pose's box (rhombus modify 1: the traced ecb equals the nodes' extremes to 1e-3, the bottom 4.53 under the origin), so the game touches ~3 units before a point does; the status's main sends the speed to the damage energy and the engine asks DAMAGE_FLY_REFLECT_D, whose pickel main (prev status the glide) puts y on the rhombus's down corner, scales the damage x and the gravity y by 0.6 and the status goes on to FALL_SPECIAL in the same record; the stick (past 0.7) drifts him 0.65 in x at the crash, the glide's script keeps the jostle off through it, the fall drifts at the full speed and lands natural (20 frames). In play 78 now runs interpreted for Steve when it comes from the glide. The firework's boxes come one record after the clock (the status starts the motion in its main). Nothing of the up special is windowed now.

**Create Block: the failure path verified** (ult.pickel.block-fail): the refused cast lands in LANDING_ATTACK_AIR (23) with landing_light for 15 records. **The air TNT**: the common special start (ult.pickel.air-special-start) hops him ~1 up (fitted, 0.0103 high in the first speed), and the TNT piece is 8 tall for the fighter standing on it (ult.pickel.tnt-height). **Continual blocks**: only the held special on the block Steve stands on was recorded (ult.pickel.block-hold: N3_WAIT while held, no second block; the block lasts 131 records, the factor is open). The air hold (several blocks in the air) and the cap of the control speed were not recorded (stick-dependent; the first cast at that place is refused too).

**TNT: the plate answer and the launch data** (ult.pickel.tnt-life, tnt-launch). With Steve alone near the TNT nothing he does on the plate (walking over it, landing beside it, jumping onto it, 460 .. 700) lights or moves it; the TNT blows when its life ends (419 records after it is made) and the engine equals the game for the whole 777 records (the plate and the TNT included). So the old recordings' Fox-standing-on-plate cases do not need a rule: the blast the sim produced there came from its own press rule. A hit on the TNT launches it as an item (vectors for a jab, the forward smash and the fire's burst in the claim; the attacker takes hitlag 7 / 16); the flight (gravity 0.12 a record, a slowly braked x) is simple but the launch speed formula is not found from three points and the engine keeps the TNT where it stands. **Whether the Fox jostle is the only blocker of `tnt_jab` / `_plate`**: no. After the jostle (400) the next difference is the TNT's launch and the attacker's hitlag at the first jab (454), which are not modelled; the new far recordings show it without Fox. Steve's jostle of Fox at 400 itself (Fox pushed 0.15 toward Steve while Steve stands 9.5 units away in his down-special pose, the poses equal) is still the shared jostle gap.

**New open items:** ult.pickel.tnt-launch (the item knockback formula), ult.pickel.block-hold (the block's life while held), ult.pickel.dash-edge-stop, the shared Fox jostle (400), the first air-special speed 0.0103.

**Proposed `specials` level for data/fighters.toml:** keep `approximate`. Exact on their scenarios now: the up special (ground and air start, the glide, the crash, the fall and its landing), the side special (cart, ledge), the neutral special's mining, crafting and the block with its landing and its failure; open: the TNT's launch and its hit by the sword, the held block's life, the dash edge stop.


## Wave 38c (2026-11-07, task 54c)

Recorded in one headless Eden batch under the lock (12 scripts, 300 s). Differing ticks open (windows removed except the play-route ids, the hurtboxes and the TNT items) before -> after, and what the suite compares now:

| Item | scenario | open before -> after | suite compares |
|---|---|---|---|
| Dash that stops at the stage's edge | sp_pickel_steve_blockedge | 455 -> 0 to 765 | to 765 (was 694) |
| Same rule, other fighters | sp_mario_runbrake_edge (new), _short (new), sp_purin_roll_turn | 87 (Mario, without the rule) -> 0 | whole script |
| Create Block in the air off the edge | sp_pickel_steve_blockedge 724 .. 743 | speeds and the status' end open -> 0 | in the above |
| Held block's life (131 vs 65) | sp_pickel_steve_blockhold, _800 (new), _760 (new) | 300 / 176 / 89 -> 0 to 941 / whole / whole | to 941 (was 793) / whole / whole |
| Side special's motion phase at 663 | sp_pickel_steve_block | 663 on -> 0 to 688 | to 688 (was 662) |
| TNT launch by a strike | sp_pickel_steve_tntfar_jab / _smash, sp_pickel_steve_tntone_* (8 new) | the first strike (424 / 430 / 428) -> the strike, its flight and the hit stop equal | jab to 445 (the wait motion restart at 446 is open), smash to 430, usmash to 440, the others to the tick before their first open difference |

**TNT: launch verified for sword and smash strikes** (formula in ult.pickel.tnt-launch); open: the up tilt (the partial pose reaches the TNT where the game's blade does not), the forward tilt (the sim's Steve does not start it on a stick of -0.49), the thrown TNT's jostle on Steve, the plate hop, the fire burst, the TNT piece having no second launch. **Dash edge stop: solved, a shared rule** (ult.run-brake.edge-stop). **Held block: recast, not a long life** (ult.pickel.block-recast); the block's camera fraction is open. **Cart**: 663 fixed; the set-motion restarts still open.

**Proposed `specials` level for data/fighters.toml:** keep `approximate`: the neutral special (mining, crafting, the block with its recast and decay), the side special and the up special are exact on their scenarios; the TNT's launch by sword and smash strikes is exact up to the pose family, its plate hop, the fire burst, the up tilt / forward tilt strikes and the camera-range decay of far blocks are open.



## Wave 39c (2026-11-07, task 55c)

| Item | scenario | open before -> after | suite compares |
|---|---|---|---|
| Forward tilt on a leaning stick with A in the same tick | sp_pickel_steve_tntone_ftilt | 138 -> 125 (the status, the walk motion and the slide to 424 equal) | to 423 (was 420) |
| Plate hop (0, 2.5) at 460 | sp_pickel_steve_tntone_nair / _fair / _uair | unchanged (the hitbox pose from 436 stays open) | unchanged |
| Fire burst launch and the flames' push of a standing TNT | sp_pickel_steve_tntfar_fire, sp_pickel_steve_tnt_fire | unchanged (342 / 400) | unchanged |
| Up tilt strike on the TNT | sp_pickel_steve_tntone_utilt | unchanged (132; the axe box is 1.5 high in y at 429 in the partial pose, the game's hit comes a record later with hitlag 4, the sim's at 428 with 9) | unchanged |
| Thrown TNT's jostle, far block decay | not reached | | |

What the data says (not built): **flames on a standing TNT** (tntfar_fire): the TNT is launched (item state 3, velocity set in the hit record) by each of the four flame hits (432, 441, 450, 459) with (-0.9806, -0.1161), (-0.9605, -0.1983), (-0.8884, -0.379), (-0.4754, -0.7998): a flame capsule stands at x 22 (spheres at 20 and 24, y 2.81) and the TNT moves left 26 -> 24.14 -> 22.32 -> 20.65 -> 19.80; the fifth hit (468) is the burst, (cos 54, sin 54 + 0.64) as the claim has it. The vector looks like the 366 autolink pull from the TNT's reference to the capsule (claim in the 26e section) with a magnitude that falls per hit (0.9875, 0.9808, 0.9659, 0.9304), but the pull's origin for an item is not known. tnt_fire (the same flames next to Fox) gives (-0.0129, -0.9199) for all four hits and no movement. Without the push the sim's TNT blasts at 34 units and hurts Steve (25.2 at 466; none in the game). **Plate**: the plate item (563) is state 0 while the fighter who made it stands on it, 1 when he leaves (nair: 425, five records after the jump button), 2 when he lands again (458); the TNT hops (0, 2.5) two records later (gravity 0.5), Steve gets hitlag 12 at 460 and the blast follows at 472 (16.8 to Steve at 10 units). tnt_jab shows 1 at 463, 2 at 470, the hop (+2.0) at 473 and the blast at 482: the delays are not the same (3 and 9 against 2 and 12). tntfar_plate (Steve walks off at 460, state 1 at 466, never lands) has only state 1.

**Proposed `specials` level for data/fighters.toml:** keep `approximate` (unchanged from Wave 38c).

## Wave 39i (2026-11-07, task 55i)

| Item | scenario | suite compares before -> after |
|---|---|---|
| The plate's leave / press / hop / stop / blast, three facings and sides | sp_pickel_steve_platewalk_b, _r, _a (new, one batch of three) | - -> to 465 / 505 / 562 |
| Plate hop and blast after an aerial | sp_pickel_steve_tntone_nair / _fair / _uair | to 435 / 439 / 446 -> to 485 |
| Plate with the TNT's life blast | sp_pickel_steve_tntfar_plate | to 777 -> whole |
| Fire pushes the standing TNT, the burst launches and lights it | sp_pickel_steve_tntfar_fire | to 457 -> to 477 |

**TNT: plate and fire verified on their scenarios** (ult.pickel.plate-state, ult.pickel.fire-push, ult.pickel.tnt-blast): the plate is 0 / 1 / 2 by the fighters' places, the TNT hops (0, 2.5) two records after the press, the presser stops 12, the blast is the game's boxes; the flames push the TNT with four vectors to 1e-4 and the burst lights it. **Open:** the up tilt's strike, the thrown TNT's jostle, far blocks' decay (not reached), the blast's reach on a fighter 22 away, its event credit, and the tumble after it (divergence ult.pickel.blast-tail); tnt_jab / tnt_plate / tnt_fire wait on the shared Fox jostle.

**Proposed `specials` level for data/fighters.toml:** keep `approximate`. Exact on their scenarios now: the neutral special (mining, crafting, block, recast, decay), the side special (cart, ledge), the up special to the glide's end, and the down special's TNT with its plate, its hop and blast, and the fire's push; open: the TNT's up-tilt strike, the blast's reach, the tumble after the blast, far-block decay.

## Wave 40c (2026-11-07, task 56c)

| Item | scenario | open before -> after | suite compares |
|---|---|---|---|
| TNT dropped on Fox, Steve's "jostle at 400" | sp_pickel_steve_tnt_jab / _fire / _hit / _step / _swing | all four from 400 -> 453 / 482 / 474 / 474 (swing 441) | to 452 / 481 / 473 / 473 / 440 (was 399) |
| Fox runs into the TNT, jumps over it, the plate, the life blast | sp_pickel_steve_tnt_plate | 444 -> 777 (event shape) | to 794 (the tumble after the blast from 795, ult.pickel.blast-tail) |
| Fox walks through the TNT onto the plate from the front | sp_pickel_steve_tnt_fplate (new) | - -> 734 | to 733 |
| the same at a slow walk | sp_pickel_steve_tnt_fplate_slow (new) | - -> 768 | to 767 |
| The blast on Steve 14 units away after the fire burst | sp_pickel_steve_tntfar_fire | 478 (a record early) -> 496 | to 496 (was 477) |

**The TNT is a jostle body** (ult.pickel.tnt-jostle, verified): the "Steve's jostle of Fox pushes Fox 9.5 units away" of the older audits was the TNT landing on him. It is an item with a floor only (fighters walk through it: Fox ran 19.6 -> 25 inside its box in tnt_plate), pushing like a fighter that does not move, 3.96 either side of its centre; the sim's piece had walls, which is why Fox stopped at 19.0 and then "pressed" the plate. The old brief's "the blast's outer sphere reaches Steve 22 units away in the sim but not in the game" is gone: both hit Steve (24.0); the sim's blast was a record early after a fire burst (the fuse is 11 records, not 10) and for the life (419 records after the make, not 420).

**The plate after a second tap.** The second tap of the down special (SPECIAL_LW_PLATE 532) places no second plate 10 ahead; the plate made by the first tap stays 2 ahead of Steve (tnt_plate 402 .. 420). The sim replaced the plate, which put the press at the TNT.

**Recorded for this wave** (one headless batch, 62 s): sp_pickel_steve_tnt_fplate, _fplate_slow (Fox walks onto the plate from its front side). A plate with nobody on it is tntfar_plate (verified before); the press from behind needs Fox past Steve first and was not recorded.

**Open:** the up tilt's strike on the TNT (tntone_utilt 428: the axe box is 1.5 high in the partial pose, the game's hit a record later with hitlag 4, the sim's with 9); the thrown TNT's jostle (a flying TNT is taken as a dropping one, never recorded against a fighter); far blocks' decay (needs the camera: the block's decay range is the camera's); the flame's pull on Fox in tnt_fire 482 (angle 366: the sim's launch (-1.07, ...) against the game's (-1.388, -0.660), the flame stands 0.04 off); the jab's box pose (tnt_jab 453: the hitbox at x -25.46 against -26.82); the smash's motion (tnt_swing 441); Steve's first pushed speed against a walking Fox is 5% high (tnt_fplate 529); Steve pushed to the stage edge by Fox falls in the sim and stays in the game (tnt_fplate 734, the shared edge gap).

**Proposed `specials` level for data/fighters.toml:** keep `approximate`. Exact on their scenarios now: the TNT's fall onto a fighter, its push of walkers, its plate (leave / press / hop / stop / blast, front side), the life blast and the fire's burst with the blast on a fighter 14 units away; open as listed above.

## Wave 40a (2026-11-07): the tumble after the blast

| scenario | before | now |
|---|---|---|
| sp_pickel_steve_tntone_nair / _fair / _uair | to 485 (anim windows from 457 / 472) | **whole 560**; only the blast's event (472), the two nair boxes and the motion hash windows stay |
| sp_pickel_steve_platewalk_b / _r | to 465 / 505 | **whole 560 / 600**; the hit event (452 / 492) and the DI event (467 / 507, the stick -0.3167 compared as a float string) stay |

The tumble after the blast is the early-victim case (claim ult.pickel.blast-self-early): the game processes the blast's victim Steve before the blast's own attacker slot, so his count takes its first step in the last stopped tick, the motion rates count 37 frames and the energies show as stored. His launch starts 0.025 lower than the event's (tumble head start with its sign, ult.hit.tumble-head-start-negative), and his damage / tumble / tech / down statuses now run the interpreter in play (DI and the landing into the down were missing in the hand port). Left open: the blast's reach (tntfar_fire), the blast's event with Steve as attacker.


## Wave 41e (2026-11-08, task 57e)

No change to the sim. The brief's items were re-read with `ultdiff --open` on the eight TNT scenarios (utilt, fire, jab, swing, fplate, tntfar_fire, hit, step): the first open ticks are the shared jostle family (tnt_hit / tnt_step 474, tnt_fplate 529, tnt_jab 453, tnt_swing 438 where Steve's walk starts 0.03 from the game's and the walk's anim rate is 1.9 % off), the flame's pull on Fox (tnt_fire 482), the up tilt's strike (tntone_utilt 428: the box pose equals the game's, the sim's hit comes a record earlier with hitlag 9 against 4: the hit is taken by a different item), and the block's camera-range decay.

**Far-block decay** (ult.pickel.block-camera, still one data point at x 35): three recordings were scripted (`sp_pickel_w41e_blk_a / _b / _c`: the block made after a 14-tick dash left, a 26-tick dash left and a 22-tick dash right) so that the fraction of camera_range_damag_mul_min .. _max could be fitted against the block's place (0.5 .. 6.5 rates, the camera is not in the sim); **not recorded** (a stale Eden of another run blocked every headless launch for 1.5 h). The callers of `pickelobject::camera_range_damag_mul_*` are reached through the item function table, not by a direct call, so no lifted formula was found.

**Proposed `specials` level for data/fighters.toml:** keep `approximate`.

## Wave 44c (2026-11-13): the far blocks recorded

`sp_pickel_w41e_blk_a / _b / _c` (Create Block after a 14-tick dash left, a 26-tick dash left and a 22-tick dash right; Steve and the block at x 6.8 / 5.0, -10.6 / -15.0, 73.9 / 75.0) are recorded and **equal over all 900 ticks** with the windows of `sp_pickel_steve_block_mined` (state ids, the block's item kinds). In all three the block lives the same 65 records as at x 35 (item state 65 at 727, 7 at 792, 66 at 793; Steve, standing on it, falls at 794, which the comparison sees as a position). The camera-range multiplier therefore does not vary with the block's place over these samples; the single fraction 0.137 of the range stays (claim ult.pickel.block-camera). Not recorded: a block next to a ledge, or with the other fighter at another distance. **Proposed `specials` level:** keep `approximate`.


## Wave 45b (2026-11-13): the flame's hit on Fox, blocks at a ledge and near Fox

| move (scenario) | open before -> after | what the window hides |
|---|---|---|
| Down tilt's flame hits Fox (sp_pickel_steve_tnt_fire) | windowed to 481 -> whole to 486 | from 487: the TNT's jostle push on the sliding Fox (not modelled for a fighter in DAMAGE) and the second hit's launch direction (ult.pickel.fire-second-hit) |
| Up tilt on the TNT (sp_pickel_steve_tntone_utilt 428) | 132 -> 132 | a knife-edge contact (0.004 in 3D) and the partial pose: divergence ult.pickel.tnt-utilt-knife, windowed to 427 |
| Create Block at the ledge, near Fox (sp_pickel_w45b_blockledge, _blockfox_r352 / _r366 / _r374; new, recorded) | new -> whole to 408 / 425 / 427 / 414 | the ledge: the sim's air special stays in SPECIAL_N (476) where the game goes to 514; near Fox: the block's fall is a record apart (r352 / r366), Fox's z drifts from 415 (r374) |

**Left:** the jab (453) and swing (441) poses start with the shared jostle family and the partial pose: not touched.

**Proposed `specials` level for data/fighters.toml:** keep `approximate`.
