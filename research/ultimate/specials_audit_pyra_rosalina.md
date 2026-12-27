# Ultimate: Pyra, Mythra and Rosalina, which specials really compare (wave 32, task 48c)

Audit of 2026-11-05 in the style of specials_audit.md. Every scenario of the three fighters (`eflame`, `elight`, `rosetta`) was run with `tools/ult/ultdiff SCENARIO --open`
(the suite's windows removed except `--ignore hurtboxes.*`), before and after this wave. *Open before / after* name the first open divergence (tick and field) of that run, because the
`--open` tick counts of the Pyra / Mythra scenarios hold 700+ ticks of the held sword's unlisted first records (items state 0, which every Pyra / Mythra window ignores) and say nothing.
Pose family = a hurtbox pose blend of a few ticks, a record's `pos_prev`, a probe's unset field, one float step: not a missing behaviour. Verdicts: **verified** = fighter, article and hit equal the game
over the scenario up to the pose family; **partial** = a named blocker. New recordings of 2026-11-05 (11:31 .. 11:34, one Eden session under the lock): nine scripts, see the last table.

Moves of this roster: Pyra neutral Flame Nova (held), side Prominence Revolt (the flying sword), up Blazing End (the dive and its pillar), down the swap to Mythra; Mythra neutral Lucent Star
(held, Explosive Shot 595), side Photon Edge (clones 594), up Ray of Punishment, down the swap to Pyra. Rosalina: neutral Luma Shot, side Star Bits, up Launch Star, down Gravitational Pull.

## Pyra

| Move | Scenarios | suite compares | open before / after | what the windows hide | verdict |
|---|---|---|---|---|---|
| Flame Nova, ground, held, released, tapped | sp_eflame_art, sp_eflame_hold | whole 960 / whole 800 | none / none | nothing (the held sword's unlisted records are ignored) | verified |
| Flame Nova next to Fox | sp_eflame_hit | windowed, whole 700 | 369 p1 hit reaction / same | Fox's hit stun and launch from 369 (game hitstun 15, a launch of 0; sim 24, 1.10): the sim's box pick or set differs; the run start's first step (325) | **partial** (hit reaction of Fox, 331 ticks hidden) |
| Flame Nova, air (falling) | sp_eflame_airs (326) | windowed to 338 -> **to 559** | 339 hitboxes -> 560 sword | the air boxes now follow the fall (script condition `get_sum_speed_y`, ult.eflame.fall-boxes, was taken false: the ground set) | verified |
| Prominence Revolt (the flying sword), ground | sp_eflame_art (480), sp_eflame_shit | whole 960 / windowed to 355 | none / 356 Fox's flinch after the second hit | the dummy's flinch after the sword's second hit (anim 0.84 vs 0; state frame; 433 ticks hidden) | verified for the sword, **partial** for the double hit on Fox |
| Prominence Revolt, air, away from Fox | sp_eflame_airs (546) | windowed to 559 | 562 | from 560 the sword thrown in the air is 0.787 too high and flies a different path (vel (-5.659, -1.668) against (-5.634, -1.751) at 654; the next held sword is made at her place, not 6.4 ahead, 658) | **partial** (ult.eflame.esword-air, open) |
| Blazing End, ground, next to Fox | sp_eflame_uphit | windowed to 352 | 353 hurtbox name, then Fox's reaction; the pillar 405 .. 417 was missing | the first hit names another hurtbox (ult.hit.hurtbox-pick) and Fox's reaction differs from 353; her stop and the dive's boxes from 366 follow; the landing pillar (589) now equals the game (items compared) | verified for the dive and the pillar, **partial** for the hit |
| Blazing End, air, and its pillar | sp_eflame_airs (766) | windowed to 559 | pillar missing from 811 / pillar equal (place 51.26, -0.99 at 811) | 560 on is the air sword above | verified (pillar), not compared as a whole |
| Blazing End from off the stage | sp_eflame_ledge (new) | whole 700 | 327 run-start step only / same | only the shared run start step (325 .. 328) | verified |
| Swap to Mythra (down special) | sp_elight_air, sp_elight_art (see Mythra) | windowed | - | 366 .. 376 gravity start (ult.elight.air-start) | verified except the air start (shared) |
| Any special turned round (b-reverse), against a shield, a counter | none | - | - | - | **not covered**: b-reverse is shared (ult.input.special-reverse, open) |

## Mythra

| Move | Scenarios | suite compares | open before / after | what the windows hide | verdict |
|---|---|---|---|---|---|
| Lucent Star, ground | sp_elight_art, sp_elight_ground (skipped, superseded) | whole 960 | 360 hitbox pos (windowed 360 .. 420) / same | 61 ticks of the dummy's hit boxes | verified |
| Lucent Star next to Fox | sp_elight_hit | windowed to 326 | 327 hitbox 3 (angle 110) against the game's 0 (angle 90) | everything after the first hit: Fox's hitstun 15 against 17, the launch (0.0, 0.79) against (0.45, 1.22), 373 ticks | **partial** (box pick of the first hit, shared hit loop) |
| Lucent Star held, released, tapped | sp_elight_hold | windowed to 416 | 354 hitboxes a tick early, 417 xlu window | the release's xlu window and boxes (they follow the sword's pose), 384 ticks | **partial** |
| Lucent Star, air | sp_elight_airs (326) | windowed to 336 -> **whole 1000** | 337 -> none | (50g) the landing at frame 6 keeps the air script's boxes (change_motion_inherit_frame; ult.elight.air-landing-boxes) | **verified** |
| Explosive Shot article (595), made by Mythra after the swap | sp_eflame_art (800 .. 809) | whole 960 | none | nothing | verified (ult.elight.explosive-shot) |
| Photon Edge (clones 594 and swords 593), ground | sp_elight_art, sp_elight_shit | whole 960 / windowed to 342 | none / 343 Fox's flinch | Fox's state frame and hitstun after the clones' hits | verified for the clones, **partial** for Fox's reaction |
| Photon Edge, air, away from Fox | sp_elight_airs (546) | windowed to 336 -> **whole 1000** | 547 facing -> none | (50g) she turns to the stick at the status start like Kirby's Hammer Flip (ult.elight.air-side-turn); the sword-riding boxes of the landing pose 346-370 and the clones' first-record ground flag 560+ are the pose family | **verified** |
| Ray of Punishment, ground | sp_elight_uphit | windowed to 362 -> **whole 800** | 363 article -> none | (50g) the article is the Explosive Shot (595): a shot that hits flies one more step and bursts in the next record with new boxes, which hit Fox again (2.52 then 5.67); the old "other values" were the shot a tick early (ult.elight.ray-article) | **verified** |
| Swap (down special), ground and air | sp_elight_art (632), sp_elight_air | windowed (ids in suite.sh) | 366 .. 376 air gravity start | the other form's limbo records (632 .. 637 / 377 .. 382) | verified except the air start |
| Up special from off the stage | sp_elight_ledge (new) | whole 700 | 411 pos_prev only / same | `pos_prev` of the boxes at 411, 412 | verified |

## Rosalina

| Move | Scenarios | suite compares | open before / after | what the windows hide | verdict |
|---|---|---|---|---|---|
| Luma Shot, ground, tap | sp_rosetta_ground (340), sp_rosetta_luma_hit, sp_rosetta_luma_long | windowed (items ignored) -> **items compared** | 339 hitstun (windowed 339 .. 380), Fox's jostle from 409 | the Luma standing by Fox jostles him from 409 (ult.tico.jostle, shared); hitstun one tick early (ult.tico.hit-stun) | verified |
| Luma Shot, air | sp_rosetta_luma_air, sp_rosetta_air (326) | windowed -> items compared | Fox's jostle from 409 | as above | verified |
| Luma Shot, fully charged | sp_rosetta_luma_charged (new) | to 466 | 467 hitstun 35.3 against 37.0, the launch speed-up | the launch of the 20.16 hit: the game does not step the speed-up early for the Luma's hit (ult.tico.charged-speedup, open); the hit, its damage and the stop equal to 466 | **partial** |
| Star Bits, ground and air | sp_rosetta_starbit_hit, sp_rosetta_starbit_air, sp_rosetta_air (546), sp_rosetta_ground | to 337 -> **whole 800**; items compared | 336 the stars missing / none | stars are articles now (ult.rosetta.starbits); the traced place and angle are replayed by the oracle; the draws are random in play. sp_rosetta_ground (recorded before the probe listed the stars) stays to 492; sp_rosetta_ground2 (re-recorded) takes its place | verified (random offset / angle accepted) |
| Launch Star, ground | sp_rosetta_launch_hit (was skipped), _up, _down, _fwd, _back (new) | skipped -> **whole 900 / 480** | 327 control energy (vel.control) -> none | the knock-out's 1.2 percent hit one tick before the blast zone (ult.pikachu.ko-damage, shared) | verified (ult.rosetta.launch-kinetic, ult.rosetta.launch-fall) |
| Launch Star, air | sp_rosetta_air (986), sp_rosetta_launch_air_up, _air_fwd (new) | to 986 -> **whole 1260 / 480** | 987 energy -> none | nothing | verified |
| Gravitational Pull, ground and air | sp_rosetta_grav_hit, sp_rosetta_grav_air, sp_rosetta_air (766) | items ignored -> **items compared**, whole 800 | the pointer article (233) missing / none | nothing | verified (ult.rosetta.pointer) |
| The Luma itself (follow, jostle, KO, rebirth, free statuses), Luma Shot when the Luma is gone, Launch Star's pull, a reflected Luma Shot | none | - | - | - | **not covered** (ult.tico.approx) |
| Any special turned round (b-reverse) | none | - | - | - | **not covered**: shared (ult.input.special-reverse, open) |

## Recordings of this wave (2026-11-05, one Eden session)

| Script | What it adds | result |
|---|---|---|
| sp_rosetta_launch_up / _down / _fwd / _back | Launch Star on the floor, the stick pushed four ways through the jump | the stick's x sets the angle (75 - 35 x) and the speed; the y is not read; equal to the tick |
| sp_rosetta_launch_air_up / _air_fwd | the same in the air | equal to the tick |
| sp_rosetta_luma_charged | the fully charged Luma Shot into Fox | the hit equal; the launch speed-up open |
| sp_eflame_ledge, sp_elight_ledge | Blazing End and Ray of Punishment from off the stage | equal (run-start step / pos_prev aside) |
| sp_rosetta_ground2 | the four ground specials with the stars listed | see the status_interpreter section 48c |

Shared blockers met (not retuned): the box pick of a first hit on Fox (ult.hit.hurtbox-pick / the box set at a landing), the 1.2 percent hit before a blast-zone KO (ult.pikachu.ko-damage), the Luma's jostle on Fox (ult.tico.jostle),
the speed-up of a companion's hit (ult.tico.charged-speedup), special reverse (ult.input.special-reverse).
