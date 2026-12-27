# Specials audit: Cloud, Ike, Simon, Richter, Corrin (wave 33, task 49b)

Method: `tools/ult/ultdiff <scenario> --open` on every `sp_<fighter>_*` scenario, run 2026-11-05 on the interpreted default (ULT_LUA
unset), before and after the wave's fixes. `--open` removes the suite's tick windows (`--to-tick`, `--ignore-ticks`) but keeps its
`--ignore FIELD` lines: where a row says "events/items ignored" the suite compares neither (the game logs the articles' hits as
damage-only events, the probe lists entrance props the sim does not). "whole" = zero differing ticks with only those ignores;
"windowed" = the suite keeps a window, the column says what it hides; "spec" = a recorded specification the suite skips. Hurtboxes are
left out everywhere (the pose-blend family). Differing ticks are `before -> after` (open run).

Recordings added in this wave (one Eden batch of 14 under the lock, 359 s, and a second of 4, 103 s): `sp_kamui_hit`, `_uphit`,
`_lunge`, `_air`, `_counter`; `sp_cloud_airhit_s` (Cross Slash in the air at Fox), `_airhit_u` (Climhazzard); `sp_ike_airhit_s`
(air Quick Draw), `_airhit_u` (air Aether), `_airhit_n` (air Eruption), `sp_ike_quick_jump`, `_shield` (Quick Draw at a jumping /
shielding Fox); `sp_simon_airhit_u`, `sp_richter_airhit_u` (air Uppercut into Fox). Three skipped Cloud scenarios (`_uphit`, `_gauge`,
`_limit_hit`) are audited and run in the suite now.

## Cloud

| Scenario | Covers | Open result (ticks) | Window hides |
|---|---|---|---|
| sp_cloud_ground, _art | Blade Beam, Cross Slash, Limit Break, Climhazzard on the ground; the beam's hit on Fox | whole (events/items ignored), 960 | - (the suite's old player-1 window from 385 is gone) |
| sp_cloud_away | the same with Fox running off | 50 -> 50 | compared to 909: at 910 the game logs a no-reaction hit of 1.2 on the falling Fox (a beam that left the stage); no article of the sim meets him |
| sp_cloud_beamhit | Blade Beam point blank | whole | - |
| sp_cloud_hit | Cross Slash and its two follow-ups on Fox | 5 | Fox's hurtbox index at 334 (pose blend), the hit's creep speed 0.028 at 335 .. 338 (the stop energy of the hit stop) |
| sp_cloud_air | the four specials in the air | 484 -> 0 | nothing now: the first Trans step of the air Climhazzard (claim ult.kinetic.sjp-air-trans-origin: -5.308 for -0.342) and the air Limit Break's fall at the stable speed (ult.cloud.limit-air-fall) were the two gaps |
| sp_cloud_airhit_s, _airhit_u | air Cross Slash / Climhazzard into Fox | 145 -> 0 and 13 -> 1 | _u: the jostle slide of the landing record (0.4 against 0.4146) |
| sp_cloud_limit | Limit Break held, then the Limit Blade Beam, Cross Slash, Climhazzard | whole | - |
| sp_cloud_limit_hit | Limit, then Cross Slash with Finishing Touch | 217 -> 0 | nothing: the Limit Blade Beam that runs off the stage edge (634) is the air beam, ult.cloud.wave-edge |
| sp_cloud_gauge | the Limit gauge filled by Fox's jabs, Limit Break, Blade Beam | spec -> 24 ticks | Fox's port-1 button record at 370 (probe) and the pose of his jab boxes 410 .. 432 (0.02) |
| sp_cloud_uphit | run, then Climhazzard next to Fox | spec -> 82 | the first record of the up special from a run brake (the sim shows the run's motion step -1.598 for a tick, the game 0), then the jostle push and Fox's z 0.2 off from 337, Fox's hurtbox index at 341 |

Verdict: Blade Beam (ground, air, off the edge, hit), Cross Slash, Climhazzard, Limit Break and the Limit versions (Finishing Touch
follow-ups included) are verified; the gauge fill is verified through the Limit versions it enables. Open: the run-brake first step
into the up special and its jostle (shared families).

## Ike

| Scenario | Covers | Open result (ticks) | Window hides |
|---|---|---|---|
| sp_ike_ground | the four on the ground | 127 | compared to 833: at 834 the game takes the Aether dive's hit one record later than the sim (Fox in DAMAGE state 72 from the earlier hit: a 'di' record first); the Eruption's charge damage is set_power (ult.attack.set-power) |
| sp_ike_hit, _erupt | Eruption tapped / held into Fox | 45 / 52 | the run brake's first steps (319 .. 345), the box positions of the swing 352 .. 369 / 423 .. 447 (0.3), Fox's hurtbox index |
| sp_ike_quick | run, Quick Draw through Fox, then held | 571 -> 242 (windowed to 0) | claim ult.ike.quickdraw-sense: the dash's search sphere hands over to the slash (it was absent: the dash went through Fox, the suite stopped at 340). Left: Ike's slide through the slash's hit stop (the game brakes once at 343 and creeps by 1/48 of the speed; shared first-tick energy step), the run brake's first steps; p0.pos is left out from 354 (0.74) |
| sp_ike_quick_shield | Quick Draw into a shield | 282 | as sp_ike_quick (the slash on a shield is the same hand-over) |
| sp_ike_quick_jump | Quick Draw at a jumping Fox | spec | the game meets the airborne Fox's head at 345 (Ike at -30.1); the sim is 0.2 behind (run brake) and misses by 0.215: a knife-edge on the known run-speed gap |
| sp_ike_uphit | Aether next to Fox | 7 | the run brake (319 .. 322) and the swing's box positions 337 .. 385 (pos_prev one tick) |
| sp_ike_hi_a .. _d | Aether alone at four start ticks | 1 each | pos_prev of the dive's overwritten boxes (ult.hit.overwrite-pos-prev) |
| sp_ike_air | the four in the air | 1 | the same pos_prev at 1049 |
| sp_ike_airhit_n | air Eruption at Fox | 22 | run brake 320 .. 332; the carried speed at the air Eruption's end 361 .. 371 brakes 0.215 in the game, 0.327 here (open) |
| sp_ike_airhit_s | air Quick Draw (no contact either side) | 40 | run brake 320 .. 321 |
| sp_ike_airhit_u | air Aether into Fox | 218 | compared to 402: the dive's hit on the airborne Fox at 403 is DAMAGE_FLY 73 and hitbox 0 in the game, DAMAGE_FLY_METEOR 75 and hitbox 1 here (Chrom's Soaring Slash family); knockback and launch equal |
| sp_ike_counter, _ctr_fsmash | Counter absorbing a jab / forward smash | whole / whole (windowed to 420) | ctr_fsmash: Fox's far flight lands a hitstun tick early (ult.counter.hit-landing) |
| sp_ike_counter_hit | Counter with the jab 10 / 16 ticks in | 404 | Fox's slide through the strike's hit stop (jostle box pose, ult.counter.jostle-box-pose) and Ike's run (ult.ike.run-speed) |

Verdict: Eruption, Aether, Counter and the Quick Draw (dash, contact, slash, end, on a shield) are modelled; what the windows hide is
the run brake (0.015 per tick), the pose of the jostle box and one hit-order record. Quick Draw's contact is a sphere, not a distance:
the jump recording shows the head hurtbox deciding it.

## Simon and Richter (identical code, identical results)

| Scenario | Covers | Open result (ticks) | Window hides |
|---|---|---|---|
| sp_simon_ground / sp_richter_ground | Axe, Cross, Holy Water, Uppercut | 2 | the thrown axe's hit is logged as a 'damage' record in the game and a 'hit' + 'damage' pair here (411 / 521: the fields equal) |
| sp_simon_art, _away / sp_richter_art, _away | the same with the articles named | 135 / 287 -> 64 / 287 (open); Holy Water 0 | the held axe / cross's place while it rides the hand (state 0, not modelled: the renderer places it), the probe's unset hitlag_attacker, Fox's hurtbox index; the Holy Water (wave 34c) is compared whole but for the held place (state 2) and the throw record's hitbox pos_prev (the sweep from the hand); the sink step at 661 (ult.simon.holywater-sink-step); away: the stray-beam hit of the held axe's tail |
| sp_simon_hit, sp_richter_hit | Axe point blank | 29 | the held axe's place only |
| sp_simon_cross, sp_richter_cross | Cross point blank and its return | 96 / 38 | the held cross's place; Fox's flinch motion draw at 391 |
| sp_simon_uphit, sp_richter_uphit | Uppercut next to Fox | 33 | the dash's motion step in the first record (375) and hitstun's last digit (420 .. 451) |
| sp_simon_air, sp_richter_air | the four in the air | 165 / 174 -> 84 / 85 (open) | the held items' place (axe state 0); Holy Water 768 .. 851 now modelled and compared (0 but the throw record's pos_prev); the air Uppercut's first Trans step 994 (ult.simon.uppercut-trans-start) |
| sp_simon_airhit_u, sp_richter_airhit_u | air Uppercut into Fox | 281 -> 0 | the drift carried into the Uppercut (claim ult.simon.up-air-start); hitstun last digit 384 .. 420 |
| sp_simon_water, sp_richter_water | Holy Water at Fox's feet | 308 -> 0 (the suite compares all 700 ticks) | the held place (state 2: the haver joint's xy plus an animated offset, ult.simon.holywater); the throw record's hitbox pos_prev; the probe's unset hitlag_attacker (16 events ticks open) |

Verdict: Axe, Cross (throw, boomerang return, catch), Uppercut (ground, air, carried drift) and Holy Water (wave 34c: held, thrown, the hop off Fox, the fire pillar with its boxes, sink and END; sp_*_water / _art / _air whole) verified. Holy Water was the one missing article of the pair: thrown (-1.58, -0.56), hits Fox for 2.0 x 1.2 x 1.418 at 391 with a 1.6 sphere on the bottle, bounces (-0.73, +0.68), burns on the floor from 413
as state 65 with boxes of 6 / 10 / 7 + 8 from the item's node (ult_ft_simon_art.inc; claims ult.simon.holywater-*); the item's game script is compiled Lua in the item's own animcmd file, decoded at run time.
The whip is a normal, not a special: no scenario.

## Corrin (kamui)

| Scenario | Covers | Open result (ticks) | Window hides |
|---|---|---|---|
| sp_kamui_ground | Dragon Fang Shot, Dragon Lunge, Counter Surge, Draconic Ascent on the ground | 0 | nothing now (the old window to 763 and Fox's from 400 are gone); events/items ignored |
| sp_kamui_art, _away, _charge, _chargehit | the articles named; charged shots | 1, 51, 2, 2 | the dragon's first hitbox pos_prev at 357 / 358; away: the stray-beam hit on the falling Fox at 910 |
| sp_kamui_hit, sp_kamui_lunge | run, Dragon Lunge (no contact: the lunge arcs over Fox) | whole | - |
| sp_kamui_uphit | run, Draconic Ascent next to Fox | 302 -> windowed | compared to 417: from 418 the multi-hit names hitbox 0 (angle 80) in the game, hitbox 1 (105) here (claim ult.hit.sweep-weak-pair, shared hit loop) |
| sp_kamui_air | the four in the air | 934 -> windowed | compared to 385: the air shot's dragon hits Fox in the record 386 in the game and 387 here |
| sp_kamui_counter | Counter Surge with Fox's jab 10 / 16 ticks in | spec -> 394 open | the absorb is modelled (wave 34c: the SHIELD flag shield, no damage, SPECIAL_LW_HIT 494 with the motion special_lw_hit, only the attacker stops 12 as a plain hit; equal to 405). Open: the attacker's SlowModule (slow_mul 9, slow_frame 22 from the hit: Fox's motion at 1/9, the status frame every 9th tick, his speeds /9, to 415) and the water dragon article's strike at 419 (12.6, angle 80, knockback 106.1, stop 14 on both) |

Verdict: Dragon Fang Shot (charge, size, hit), Dragon Lunge, Draconic Ascent (ground, the hop) verified; Counter Surge half modelled (absorb and hit status; the attacker's slow and the dragon's strike are open); the
air Dragon Fang Shot's hit one record late and the Draconic Ascent's multi-hit pick are open.

## Shared blockers (reported, not retuned)

- Run brake first steps (ult.ike.run-speed; Cloud's 0.1449): vel.stop / vel.motion 319 .. 322 of every Ike scenario, the first record of Cloud's up special.
- Hit stop first-tick energy step (the game brakes once and creeps at 1/48): Ike after the Quick Draw's slash.
- Jostle box pose blend (ult.counter.jostle-box-pose): Fox's slide after Ike's counter strike, Cloud's landing record.
- Weak-pair test of a sweeping hitbox (ult.hit.sweep-weak-pair, new) and the meteor-box status (Chrom family).
- Hit order of a victim in DAMAGE state (sp_ike_ground 834).

## Wave 34c (task 50c) summary

Holy Water: 308 / 326 open differing ticks (items ignored) -> 0 on sp_simon_water / sp_richter_water (700 ticks compared) and the suite windows of _art / _away / _air no longer hide the item (claims ult.simon.holywater-flow / -box / -node / -power / -sink / -lr).
Counter Surge: 407 -> 394 differing ticks with the first difference moved from the jab's hit on Corrin (393) to Fox's slowed motion after the stop (406); the dragon's strike (419) and the slow are the open blockers (claim ult.kamui.counter).
Ike and Cloud: no blocker of the audit is outside the shared families (run brake first step, hit-stop first-tick energy step, jostle pose blend, hit order of a victim in DAMAGE state, meteor-box status): reported, not retuned.
Proposed `specials` level (data/fighters.toml is not edited here): Simon and Richter "verified" for all four specials; Ike and Cloud unchanged ("windowed"); Corrin "windowed" (Counter Surge open).

### Wave 35 (51f): Corrin's Counter Surge
`sp_kamui_counter` is no longer a skipped specification: it runs in the suite whole (800 ticks) with 0 differing ticks after the windows. Open before: 394 differing ticks (first 406). After: the attacker's SlowModule (claim ult.kamui.counter-slow: slow_mul 9 for 22 ticks, Hero's Slow scheme with factor 9) and the water dragon's strike (claim ult.kamui.counter-dragon: its game script game_speciallwhit, the power from the owner's float, the owner and article stop with the victim) are modelled; percent, hitlag, launch, hitstun and the state flow of the strike equal the game. Windowed (suite.sh): the jostle of the pair from 418 (one tick early and 28% heavy in the sim, the slowed Fox's jostle box: the known shared jostle gap) and the position offsets it leaves from 418, the float rounding of hitstun 438-470, the probe's unset hitlag_attacker. Proposed `specials` level: Corrin "verified" for Counter Surge, "windowed" overall unchanged until the jostle gap closes.


## Wave 45b (2026-11-13): Corrin's lance and a wall

Five scripts were recorded (a run left to the stage's edge, a hop off it, the Dragon Lunge in the air with the stick back toward the stage, then nothing / A back / A forward / a jump) and withdrawn: the lunge does not turn in the air, it went on away from the stage and Corrin fell (SPECIAL_S 485, FALL 14), so the lance never met the wall. WALL_ATTACK_B / _F and WALL_JUMP stay unrecorded; ult.kamui.w42f-wall is unchanged. The next try needs the facing toward the stage at the press (a ground lunge with the stick back from a stop next to the lip).

**Proposed `specials` level for data/fighters.toml:** unchanged.
