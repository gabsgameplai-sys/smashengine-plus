# Ultimate: Sora, Robin and Byleth, which specials really compare (wave 32, task 48g)

Audit of 2026-11-05 in the style of specials_audit.md. Every scenario of the three fighters was run with `tools/ult/ultdiff SCENARIO --open` (the suite's windows removed except
`--ignore hurtboxes.*`, which every `sp_*` scenario carries). *open before / after* are the differing ticks of that run before and after this wave's fixes. 16 scenarios were
recorded in one Eden batch of 2026-11-05 (11 first, `sp_reflet_ground2` / `sp_reflet_air2` re-record the two Robin runs whose old traces list no articles); their "before" is the first run
against the unchanged sim. Pose family = a hurtbox pose blend of a few ticks, a record's `pos_prev`, a probe's unset field, one float step: not a missing behaviour.

Verdicts: **verified** = the move's fighter, article and hit equal the game over the scenario up to the pose family; **partial** = a named blocker; **open** = not modelled.

## Sora (kind trail)

| Move | Scenarios | suite compares | open before / after | what the windows hide | verdict |
|---|---|---|---|---|---|
| Magic, Fire (first cast, ground, tap) | sp_trail_art, sp_trail_ground, sp_trail_magic3 (340) | to 770 / to 770 / to 505 | 1 / 0 / 480 -> 455 | `pos_prev` of the first record (356); the `items` of sp_trail_ground | verified (ult.trail.fire-flight) |
| Magic, the spell list (Fire -> Thunder -> Blizzard) | sp_trail_magic3 | whole 960 (Fox's rebirth counter from 643 and the end realign 670 .. 675 ignored) | 480 -> **455 -> 0** (35a) | Fox's invincibility count (one more in the game, a rebirth detail), `FT_START_ADJUST_MOTION_FRAME_arg1`'s realign to 56.001 | **verified** (ult.trail.magic-cycle, ult.trail.thunder-ice) |
| Magic, Thunder (cloud 0x260 + three bolts 0x261, 30 / 47.5 / 65 ahead, 50 / 60 / 70 up), ground | sp_trail_magic3 (480), sp_trail_blizz_hit (a Thunder, out of a dash), sp_trail_thun_a / _b / _c (bolts hit Fox) | whole 960 / whole 800 / to 475 / 475 / 478 | 480 / 341 / 216 / 213 / 210 -> 0 / 0 / 0 / 0 / 0 | the second bolt's hit on Fox in the flight of the first from 476 (the electric hit in flight, ult.hit.elec-in-flight) | **verified** to the second hit (ult.trail.thunder-cloud, -thunder-bolt, -thunder-through; the stop energy of the dash reads the spell's row, ult.trail.param-row) |
| Magic, Thunder in the air; over Battlefield | sp_trail_airmagic (506 .. 607), sp_trail_thun_bf | to 786 / whole 800 | 116 / 114 -> 0 / 0 | the air cast's fall step (ult.trail.air-fall-step) one record before the landing of 787 | **verified** (second offset set of the cloud, the place of the first cloud, the platforms the bolt falls through) |
| Magic, Blizzard (ice 0x262: eight shards, 635 .. 668) and the freeze | sp_trail_magic3 (620), sp_trail_airmagic (746), sp_trail_thunder_hit | whole 960 / to 786 / **whole 960** (52d; was to 592) | 341 / 116 / 452 -> 0 / 0 / 0; thunder_hit 369 -> 0 (52d) | thunder_hit ignores the push Fox has from the dash's body hit at 593 (0.018 a tick), the item ids (the game numbers shards that hit at birth from its own slots) and Sora's end realign 626 .. 640 (ult.trail.blizzard-end-realign) | **verified** (ult.trail.ice-shards, ult.trail.ice-freeze, -ice-block, -ice-angle): the five shard hits, the block, the hop out (204 at 635) and the fall equal the game for 960 ticks; not recorded: mashing out, a thaw on the floor, ice against a wall |
| Magic in the air (Fire) | sp_trail_air (326) | to 365 | 918 -> 710 | the end of the air Fire from 366 (the game ends N1_END into FALL at 381, the sim stays), the other three air specials | **partial**: the first air Fire hops (hop_add_speed_x / _y: ult.trail.air-hop) |
| Sonic Blade, ground, stick toward / away / held | sp_trail_side_a, _side_b, _side_c | whole 700 (items ignored) / whole 700 (items ignored) / to 383 | 0 / 0 / 316 | the lock-on rush's search of Fox (side_c from 384) and the `items` list (the lock-on cursor) | verified except the target search (side_c) |
| Sonic Blade next to Fox, in the air | none | - | - | - | not covered |
| Aerial Sweep (up special), ground, next to Fox | sp_trail_uphit | to 345 | 363 -> 363 | the take-off from the floor at 346 (the game is airborne a record before the sim and the status goes on; the sim falls into FALL at 347) | **partial** (ult.trail.sweep-takeoff, open) |
| Aerial Sweep in the air | sp_trail_air (986) | to 365 | - | everything after the first air Fire | not compared |
| Counterattack | none (an idle Fox cannot hit Sora) | - | - | - | not covered |
| Fire's hit on a fighter | sp_trail_art | to 770 | 1 -> 1 | nothing but the first `pos_prev` | verified |

## Robin (kind reflet)

| Move | Scenarios | suite compares | open before / after | what the windows hide | verdict |
|---|---|---|---|---|---|
| Thunder (Arcthunder / Elthunder / Thunder by the tome), ground, next to Fox, charged | sp_reflet_thunder, _thunder_lv, _thunder_hit | to 637 / whole 800 / whole 800 | 279 / 2 / 0 -> 279 / 2 / 0 | sp_reflet_thunder: the spark's rehit angle and Fox's flinch from 476 | verified (the spark's hit stun of sp_reflet_thunder is the old window) |
| Thunder eight times (the tome's points, the book out) | sp_reflet_thunder_use8 | to 800 | - -> 0 of 801 | the sword's RESURRECTION_THUNDERSWORD (504) at 801, 53 ticks after the 4th cast (ult.reflet.sword-resurrection, second data point) | verified to 800 |
| Arcfire, ground, hits Fox (flight, pillar RISE 20 records, BURN 30, the burst) | sp_reflet_fire_hit, sp_reflet_hit | whole 800 (hurtbox pick, one event angle, the hit stun's last digit) / to 356 (old trace without items) | 461 / 443 -> 33 / 39 | sp_reflet_fire_hit: the hurtbox the hit names (ult.hit.hurtbox-pick), the event angle of the flight's hit (ult.reflet.gigafire-event-angle), the last digit of the hit stun | **verified** (the Arcfire article is new: ult.reflet.gigafire-*) |
| Arcfire on the floor (no hit: floor contact in flight, RISE, BURN, a 20-record VANISH) | sp_reflet_ground2, sp_reflet_air2 (the re-recordings of sp_reflet_ground / _air with the item names) | whole 960 (the owner's box of Elwind's first records and one step ignored) / to 824 | new -> 0 (ground2: 77 -> 0) / new -> 0 of 825 | everything after the sword's resurrection at 825 (air2) | **verified** (ult.reflet.gigafire-*); against a shield untraced |
| Elwind, ground and its next whirlwind | sp_reflet_wind_hit, sp_reflet_uphit | whole 800 / whole 800 | 448 / 0 -> 7 / 0 | one record's boxes on the owner (352, 372), the step before the floor snap (384), the LANDING sphere's push on Fox (1.4 percent) | **verified** (ult.reflet.elwind-*) |
| Elwind in the air | sp_reflet_air (986), sp_reflet_air2 (the first whirlwind falls from 11.6 to the floor, 994 .. 1006) | to 824 | 136 -> 136 | everything after the sword's resurrection at 825 | verified to 824; the air first whirlwind equals the game's (sp_reflet_air2 compared whole: only the resurrection and the owner's box differ) |
| Nosferatu, ground, standing | sp_reflet_ground (621) | whole 960 | 0 / 0 | nothing | verified |
| Nosferatu out of the dash, next to Fox | sp_reflet_nosf_hit, sp_reflet_nosf_heal | **whole 800** (54d; was to 356) / whole 600 less Robin's percent from 368 | 457 -> 443 (the first 14 ticks fixed); 52d: 443; **54d: 0** / new -> 232 (only the heal) | the catch from 357: the victim's CATCHED_REFLET (254), SPECIAL_LW_CAPTURE (490), eight drain hits of 2.52, CAPTURE_JUMP at 437 | **verified** (54d: ult.reflet.nosferatu-catch, -drain, -jump; the heal of Robin is open, sp_reflet_nosf_heal). 52d (old verdict) tried the interpreted victim (status_CatchedReflet pulls by the stop energy toward the CATCH box) and got the statuses and the 4-tick wait but not the pull (a zero node diff) or Robin's 490; reverted, the hand-port grab stands in |
| Nosferatu in the air | sp_reflet_air (766) | to 824 | 136 | the air catch | verified to 824 (ult.reflet.nosferatu-air-kinetic) |
| Levin Sword's durability, the swap | none | - | - | - | not covered (the sword breaks with its uses: the RESURRECTION rule is untraced) |

## Byleth (kind master)

| Move | Scenarios | suite compares | open before / after | what the windows hide | verdict |
|---|---|---|---|---|---|
| Failnaught, tap / charge / full charge, hits Fox | sp_master_nhit, _ncharge, _nfull, sp_master_art | whole 700 / 700 / 800 / to 683 (arrow items dropped, props model-only) | 44 / 144 / 144 / 186 -> same | the arrow's place and the props' (a model-only item's place rides the hand: dropped), Fox's hit stun digit | verified (ult.master.arrow-*) |
| Areadbhar (side), ground | sp_master_shit | whole 700 (the spear's 7 ticks 359 .. 365 ignored) | 7 -> 7 | the spear's box places | partial |
| Areadbhar in the air next to Fox | sp_master_shit_air | to 366 | new -> 433 | the hit on Fox at 373 (the spear is a bone-riding weapon) and the jostle depth | **open** (ult.master.axe-hit family) |
| Aymr (down), ground, hits Fox | sp_master_dhit, sp_master_ground, sp_master_art, sp_master_turn | **to 412** (53d; was to 400) / **whole 960** (54d; was to 683) / whole 960 / whole 900 | 399 -> **0 (to 412)** / 141 -> **0** / 53 -> 0 / new -> 0 | from 413 the KO finishing-hit stop cut (ult.hit.ko-stop-cut, shared); sp_master_ground 684: the fighter's SPECIAL_LW_HIT with no victim (the axe's ground contact, open) | **verified** to the hit and the stop (ult.master.axe-hit, 53d) |
| Aymr in the air | sp_master_air (766), sp_master_dhit_air | to 766 / **to 433** (53d; was to 365) | 248 -> 248 / 406 -> **0 (to 433, places of the fighters from 366 ignored)** | the fighters' places from 366: the shared jostle depth after a hit in the air; from 434 the KO stop cut; sp_master_air from 767 (its turn check at 777 against 779) | **verified** (the axe's boxes, the landing events, the resume at 382 and the hit at 422: ult.master.axe-hit, ult.master.axe-events) |
| Sword of the Creator (up), ground / air next to Fox; the free whip | sp_master_uhit, sp_master_uhit_air, sp_master_ground (770 ..), sp_master_hi_far_g | to 359 / to 389 / whole / whole 800 | 363 -> 357 / 418 -> 410 / - / new -> 0 | from 360: the whip's catch of Fox (ult.master.sword-catch, open); uhit_air from 390 the shared jostle slide | **partial**: the free whip equals the game (a tip table, ult.master.sword-whip), the catch / pull / throw are open |
| Smashes and tilts with the axe / lance / bow swaps | sp_master_ftilt, _dsmash, _fsmash, _usmash | whole / whole / to 406 / windowed | 0 / 0 / - / 15 | Fox's tumble landing and the first usmash hit's knockback | verified |

## What was fixed (48g)

Robin: Arcfire (WEAPON_KIND_REFLET_GIGAFIRE) and Elwind (WEAPON_KIND_REFLET_ELWIND) are articles now (`ult_ft_reflet_art.inc`): Arcfire's flight, hit-to-pillar in the same update, the floor contact in flight (RISE one record after), RISE, BURN, VANISH burst
(20 records unhit; the burst's hit is logged with the item already gone), the pillar's 8-record rehit; Elwind's two whirlwinds and LANDING. A Nosferatu started out of the dash carries half the speed without braking.
Sora: the spell list (Fire, Thunder, Blizzard) advances; the first Fire cast in the air hops.

## Not done (blockers for a next wave)

1. Sora (35a: Thunder and Blizzard are in, see below): the ice's freeze (ICE 203 / 204); the Aerial Sweep's take-off from the floor; the air Fire's end; the Sonic Blade's target search (side_c); the electric hit in flight (the launch sum and the step); the air Blizzard's fall step.
2. Robin's Nosferatu catch (the victim status 254, SPECIAL_LW_CAPTURE and the drain), the sword's resurrection rule, Arcfire on a shield.
3. Byleth's weapon-bone boxes (Aymr's axe, the Sword of the Creator's whip, the air Areadbhar): the props are model-only items.
4. Shared: the jostle depth (z 0.1 offsets) after a hit in the air, the hurtbox pick (ult.hit.hurtbox-pick).

## What was fixed (35a, 2026-11-06)

Sora's Thunder and Blizzard are articles (`ult_ft_trail_art.inc`): the cloud and its bolt (the bolt waits 3 records, falls at 3.8, lands on the floor or a platform it has fallen 45 units to, or ends after 90; 21 records of LANDING / END, then both go), and the eight shards of Blizzard (3.6 braking 0.18 along the angle the script sets, removed by the script's event, the floor or a hit). `param_special_n`'s row is the spell's now (Fire 0, Blizzard 1, Thunder 2). Five scenarios were recorded in one Eden batch of 2026-11-06 (130 s, no queue):
`sp_trail_thun_a` / `_b` / `_c` (Fire, a run toward Fox stopping at three places, Thunder with a bolt over him), `sp_trail_airmagic` (Fire, then Thunder and Blizzard after a jump each), `sp_trail_thun_bf` (Thunder from Battlefield's right platform).
Open differing ticks before -> after (`ultdiff --open`): sp_trail_magic3 455 -> 54 (all in the windowed ticks: Fox's rebirth counter 643 on and the end realign 670 .. 675), sp_trail_blizz_hit 341 -> 2 (pos_prev of the first record and the probe's unset hitlag field), sp_trail_thunder_hit 452 -> 369 (the freeze from 595), sp_trail_thun_a / _b / _c 216 / 213 / 210 -> 172 / 170 / 167 (from the second bolt's hit), sp_trail_airmagic 116 -> 60, sp_trail_thun_bf 114 -> 12, sp_trail_air 710 and sp_trail_uphit 363 and sp_trail_side_c 316 unchanged.
Shared fixes on the way: an article that Sora's script makes does not defer the script's flags and rate (ult_article_prompt_rate), the weapons' staling kind (art_stale_move), the electric hit on a fighter in hitstun in flight keeps its count and the held damage_air_1 motion (ult.hit.elec-in-flight, partial), the capsule end of the bolt's box.


## What was fixed (52d, 2026-11-06)

Sora's freeze: an ice hit of level 1 or more puts the victim in ICE (203) and, when the clatter time has run out, ICE_JUMP (204) and FALL, all through the lifted lua2cpp_common status code (`ICE`, `ICE_JUMP` are in `kVerifiedCommon`; the uniq counters `sub_IceUniq` / `sub_IceJumpUniq` count the frames). New natives: `FighterUtil::get_ice_frame` (the freeze time, claim ult.trail.ice-freeze), the ice block's hurtbox (one sphere on the rot joint, ult.trail.ice-block), the unlabelled damage-log keys 0xac3a7d97e (the damage dealt) and 0xa620fe859 (the hit leaves the victim in the air), the stubs `set_ice_effect`, `set_ice_exit_effect`, `get_shape_kind`, `EffectModule::remove`, `ground_touch_flag`. Kinetic types 71 (FALL_ICE: gravity from rest at air_accel_y x 0.7, the damage energy braking 0.03) and 72 (JUMP_ICE: gravity up at jump_y's speed x ice_jump_speed_y_mul, control on, damage off). Damage on the block: half of the damage, a quarter of the knockback; the first hit on a standing fighter is 10 degrees steeper (ult.trail.ice-angle, a one-hit fit). `sp_trail_thunder_hit`: 369 -> 0 open differing ticks (the suite now compares all 960 ticks).

## Not done (52d)

1. Robin's Nosferatu catch (ult.reflet.nosferatu-catch): tried and reverted, see the table. 2. Byleth's weapon-bone boxes (Aymr, the Sword of the Creator's whip, the air Areadbhar): not started, they need the weapon models' bone matrices on the prop items. 3. Sora: the Aerial Sweep's take-off (sp_trail_uphit 363: the script's JUMP_START resets the gravity energy in a tick where the game then steps it once and lifts the fighter 0.26 = 1/8 of the step; the sim steps it a tick later, keeps the floor one record longer and the interpreted main goes to the landing status), the air Fire's end (sp_trail_air 710), the Sonic Blade's target search (sp_trail_side_c 316). 4. No recording was made: the scenario that fixed the freeze (sp_trail_thunder_hit) was enough, and the freeze's untraced branches (mash-out, thaw on the floor, walls) would each want one.

## What was fixed (53d, 2026-11-07)

Byleth's Aymr: the axe is no longer a model that only follows the hand. Its motion's own game script (master_axe, found by the motion list's game_script hash) runs, its ATTACK rides the weapon model's HaveR bone over the weapon's motion (`ult_article_scripted.inc`: translation x the fighter's scale + the bone's rows x the offset), it stops its fighter in the hit stop, is not ended by its hit, shows the ground flag in its first record, and follows the landing / resume link events (ult.master.axe-hit, ult.master.axe-events). `tracediff --keep-item-kind 524` compares it (the probe numbers it as a cosmetic prop). Open differing ticks (`ultdiff --open`), before -> after: sp_master_dhit 399 -> 388 (the 388 are all from 413: the KO finishing-hit stop cut; the suite compares 339 .. 412 whole, item and box included), sp_master_dhit_air 406 -> 373 (from 434 the same cut; the fighters' places from 366 are the shared jostle gap), the rest of the three fighters unchanged.

## Not done (53d)

1. The Sword of the Creator's whip (sp_master_uhit 363, sp_master_uhit_air 418): the boxes are the fighter's `throw` joint, which the game rides on the whip's tip (world-aligned axes, a length along the hand's Y axis lagging the extend clip): the chain's physics are needed, claim ult.master.sword-whip has the measured tip lengths. 2. The air Areadbhar (sp_master_shit_air 433): the game jostles the dashing fighter over the standing Fox from 367 (vel.jostle +1.03 / -0.957 with the depth steps) where the sim has none, while in sp_master_dhit_air the sim jostles from 371 and the game does not: the shared jostle gap, the spear's scripts call `enable_fix_jostle_area_xy`, which the sim does not know (tried as the same x box: no change). The ground Areadbhar's 7 ticks (the dash's brake ends a record early: fn_31d80 / fn_32610 of the lifted lua) are unchanged. 3. Robin's Nosferatu catch (sp_reflet_nosf_hit 443): not retried, the 52d notes stand.


## Wave 38d (2026-11-07, 54d): Robin's Nosferatu, Byleth's Aymr and whip

Verdicts changed: **Nosferatu catch** open -> **verified** (sp_reflet_nosf_hit 443 -> 0 over all 800 ticks: the victim's CATCHED_REFLET through the lifted common code, the pull to the CATCH box's node, the drain's boxes on the `throw` joint drawn to the victim, the serial hit frame 9, the release into CAPTURE_JUMP / SPECIAL_LW_END; claims ult.reflet.nosferatu-catch, -drain, -jump). **Aymr's ground contact** open -> **verified** (SPECIAL_LW_HIT at motion frame 63, sp_master_ground 141 -> 0 over 960, sp_master_art 53 -> 0, TURN recorded in sp_master_turn: whole 900; ult.master.axe-ground). **Sword of the Creator** open -> **partial**: the free whip's boxes equal the game (a tip table over the motion frame in both situations, sp_master_ground / _art whole 960, sp_master_hi_far_g whole 800 facing left and right, sp_master_uhit to 359, sp_master_uhit_air to 389), the catch is open (ult.master.sword-catch: sp_master_uhit 357 differing ticks from 360).

Still open: Robin's heal (the drain gives Robin back 2.8694, 2.7186, 2.5718, 2.4293, 2.2907, 2.156, 2.0251, 1.8978 percent at 60 percent, a function of his percent that is not a constant share: `special_lw_heal_damage` is an unimplemented native), the Nosferatu catch of a shield / in the air / of another body (untraced), the whip's catch / pull / throw, the physics of the whip from other stances (the table is a fit), the air Aymr's first record (gravity -1.6 against -0.513, sp_master_air 116 open ticks), the air Areadbhar's jostle (shared gap, sp_master_shit_air 433).

Proposed `specials` level for data/fighters.toml (not edited): **master** (Byleth) `partial` (Failnaught, Aymr and the free whip equal; the whip's catch, the pull and the air start of Aymr are open); **reflet** (Robin) `verified` for Thunder, Arcfire, Elwind and Nosferatu on the ground against Fox (the heal and the sword's resurrection rule are open).

## Wave 39d (2026-11-07, 55d): Byleth's Sword of the Creator catch, the air Aymr, Robin's heal / shield / air / other bodies

Verdicts changed (details: status_interpreter.md 55d; claims ult.master.sword-catch / -pull / -overtake / axe-air-start, ult.reflet.nosferatu-heal / -air-capture / -kinetic / -drain):

| Move | Scenarios | Compared now | Differing ticks (open) | Verdict |
|---|---|---|---|---|
| Sword of the Creator, ground, catches Fox (hold, pull, overtake throw, the jump after) | sp_master_uhit, sp_master_uhit_n1 | 0 .. 497 / whole 560 | 363 -> 330 (all from 498) / new | **verified** for the catch and the hold, the hold's stop and leave_stop, the throw; **fitted** for the pull (a table) and the chain length (one number); the sword article stays hidden |
| Sword of the Creator, no box meets Fox | sp_master_uhit_f1 | whole 560 | new | **verified** (a miss) |
| Sword of the Creator, air | sp_master_uhit_air | to 389 | 410 (the shared jostle) | unchanged: partial |
| Aymr in the air | sp_master_air | **whole 1260** (was to 766) | 116 -> 46 (44 hidden props, 1026 a knife-edge landing) | **verified** |
| Nosferatu: the heal (Robin at 60 percent) | sp_reflet_nosf_heal | whole 600 | 232 -> **0** | **verified** (Fox) |
| Nosferatu into a shield | sp_reflet_nosf_shield | whole 700 | new -> 0 | **verified** |
| Nosferatu on Pikachu / Donkey Kong | sp_reflet_nosf_pika / _donkey | whole 800 / to 437 | new -> 0 / 362 (the jostle after the hop) | **verified** |
| Nosferatu in the air (start, a miss, the air capture and drain) | sp_reflet_nosf_air, _air2, _air3 | whole 800 each | new -> 0 | **verified** |

Still open: the Sword of the Creator against a shield / wall / item and in the air (its catch, the ground THROW kind and TARGET_HI_DAMAGE unrecorded), the chain's physics (the pull table and the length are one geometry's), the sword article's states (a hidden prop), the back-attack heal factor of Nosferatu (read off the code, unrecorded), the air Areadbhar's jostle (shared gap).

Proposed `specials` level for data/fighters.toml (not edited): **master** (Byleth) `partial` -> `verified` for Failnaught, Aymr (ground and air) and the free whip and the ground catch of the Sword of the Creator; the air whip's catch and the shield / wall cases keep it at `partial`. **reflet** (Robin) `verified` for Thunder, Arcfire, Elwind and Nosferatu (heal, shield, air, other bodies); the sword's resurrection rule is open.

## Wave 39m (2026-11-07, 55m): Byleth's Sword of the Creator: a shield, other percents, the air

Detail: status_interpreter.md 55m; claims ult.master.sword-catch (notes), ult.master.sword-hi-damage.

| Move | Scenarios | Compared now | Differing ticks (open) | Verdict |
|---|---|---|---|---|
| Sword of the Creator against a shielding Fox | sp_master_uhit_shield | whole 560 (prev_state and the shield's 2-record hit list windowed) | new -> 0 | **verified** (the shield takes the box like any hit; the catch does not happen) |
| ... a victim at 25 percent | sp_master_uhit_p25 | to 497 | new -> 0 | **verified** (CATCH kind, 114 degrees) |
| ... a victim at 50 .. 150 percent (THROW_MEWTWO kind, 260 degrees; meteor from reaction 56) | sp_master_uhit_p50 / p75 / p90 / p100 / p110 / p125 / p140 / hp | to 497 | 190 -> 0 (p50: Fox's place windowed from 401, an extra zero-damage event at 392) | **fitted** (the 50 percent line is a guess inside 26 .. 51; the 56 meteor line likewise) |
| Both fighters in the air: lash, carry, catch and hold | sp_master_uhit_airfa | to 371 | 207 -> 0 | **verified** to the hold; the pull to the tip in the air is the ground's table (open) |
| Free air whips over a standing Fox | sp_master_uhit_aira / _airb / _airc / _airfb | to the shared jostle (375 / 369 / 395 / 351) | 0 | **verified** (a miss) |

Still open: the whip against a wall / an item (no recording: the imported stages have no wall within the whip's reach), the pull and overtake when Byleth is in the air (the table is the ground's), the chain's physics, the sword article's states. Proposed `specials` level (data/fighters.toml not edited): **master** stays `partial` for the Sword of the Creator's air pull / wall cases; ground catch, shield and percent cases are verified or fitted.

## Wave 40d (2026-11-07, 56d): Byleth's air whip (pull, overtake, chain length), the hi-damage line; Robin's catch from behind

Detail: status_interpreter.md 56d; claims ult.master.sword-air-pull (new), ult.master.sword-hi-damage (fitted -> verified), ult.master.sword-overtake (chain length), ult.reflet.nosferatu-heal (back attack recorded).

| Move | Scenarios | Compared now | Differing ticks (open) | Verdict |
|---|---|---|---|---|
| Sword of the Creator, both fighters in the air: lash, carry, catch, hold, the two-record pull, the overtake throw (damage 10.316 against the ground's 12.890) | sp_master_uhit_airfa | to 386 (was 371) | 188 -> 176 (all from 387, the shared air / air jostle) | **verified** to the throw; the pull is a table (two records) |
| ... at another height of Fox, and from 2.7 units farther | sp_master_uhit_airfc, _airfd (new) | to 386 / 384 | new -> 176 / 178 (jostle) | **fitted** (the chain length within 4e-5 / 8e-6 of the percent) |
| The overtake throw's kind: the victim's percent after the hold's hit below / above 50 | sp_master_uhit_p30, _p35, _p40 .. _p45 (new) | to 497 | new -> 0 (p30 / p35: hitstun in the seventh digit windowed) | **verified** (the line: 49.04 CATCH, 50.04 THROW_MEWTWO) |
| Nosferatu from behind (both fighters facing the same way) | sp_reflet_nosf_back, _back2 (new) | whole 640 | new -> 0 | **verified** (heal x 1.25, the victim keeps his facing) |

What was fixed: (1) the air whip winds in two records (not the ground's five) and goes to the overtake in the third; (2) the overtake's damage follows the chain's length, the distance of the tip from a base point of the owner (ground (5.6534, 12.8466), air (4.3770, 11.1500)): two ground and three air recordings; (3) TARGET_HI_DAMAGE is the victim's percent after the hold's hit being 50 or more (the old rule tested the percent before it, which put p45 on the wrong side); (4) Nosferatu does not turn the held fighter to face Robin and its catch node lies on Robin's side of his Rot joint: a catch from behind now matches in the pull, the drain and the heal factor 1.25 (3.5868 = 1.25 x 2.86944).

Still open: the whip against a wall or an item (no stage with a wall within reach, items off in every probe run), the ground THROW kind of the overtake (a victim on the floor at the catch: the whip's box lifts every victim it hits), the meteor line of 56 (between 52.65 and 59.11), the chain's physics (the pull is a table), sp_master_uhit_air's window (to 389: the shared jostle, 56b's topic), the air / air jostle after the throw (387, 385).

Proposed `specials` level (data/fighters.toml not edited): **master** `partial` -> `verified` for the Sword of the Creator on the ground and in the air against a fighter in the air or on the floor (a shield, other percents, the air whip), the wall and item cases still unrecorded; **reflet** stays `verified` (Nosferatu from behind recorded).

## Wave 41f (2026-11-08, 57f): the pull hit's knockback, the whip on a lying Fox

Detail: status_interpreter.md 57f; claims ult.hit.pull-knockback-byleth (fitted), ult.master.sword-lying (new).

| Move | Scenarios | Compared now | Differing ticks (open) | Verdict |
|---|---|---|---|---|
| Up smash, first hit (the pull's knockback 45, stun 18) | sp_master_usmash | whole 700 (was windowed at 371 .. 400) | 0 | **verified** (hitstun float step 417-448 windowed) |
| Sword of the Creator on a lying Fox (up tilt first), three delays and a 40% variant | sp_master_uhit_w41f_lie, _lie2, _lie3, _lie4 (new) | whole 800 | 0 | **verified** (the catch of a lying fighter is the standing one) |

Still open: the whip against a wall or an item (no probe stage with a wall; items off), the meteor line of 56, the chain's physics (the pull is a table), sp_master_uhit_air's window (to 389, the pose family), Infernal Climax (Final Smash).
