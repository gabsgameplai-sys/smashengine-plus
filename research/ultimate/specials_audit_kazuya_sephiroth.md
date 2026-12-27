# Ultimate: Kazuya (demon) and Sephiroth (edge), which moves really compare (wave 32, task 48f)

Audit of 2026-11-05 in the style of specials_audit.md. Every scenario of both fighters was run with `tools/ult/ultdiff SCENARIO --open` (the suite's windows
removed except `--ignore hurtboxes.*`, which every `sp_*` scenario carries). *open before / after* are the differing ticks of that run before and after this wave's
fixes; 13 scenarios were recorded in one Eden batch (the lock was free: 13 boots in 353 s) and their "before" is the first run against the unchanged sim.
**Jostle family** = the shared jostle box pushing both fighters from the first overlap (`enable_fix_jostle_area`, a different slide in the game), the ground
pose's hitbox z (0.1 against 5e-7), a flinch motion pick, a record's `pos_prev`: not a missing behaviour. The suite windows for the new scenarios drop that family
(`JF` in tools/suite.sh) and end at the first other difference.

Verdicts: **verified** = the move's fighter, article and hit equal the game over the scenario up to the jostle family; **partial** = a named blocker.

## Kazuya

Kazuya is a command-input fighter: most of his moveset beyond the plain normals and the four specials sits behind CAT4 command flags the game's native code raises
(`ult.demon.command-inputs`). `sp_demon_*` are on the interpreter list; the lifted `lua2cpp_demon` has every status (ATTACK_STEP / STAND / SQUAT / RAGE / COMBO,
CATCH_COMMAND, THROW_COMMAND, FINAL_*), so what is missing is the native side, not the scripts.

| Move | Scenarios | suite compares | open before / after | what the windows hide | verdict |
|---|---|---|---|---|---|
| Jab string (jab, jab 2, ATTACK_COMBO, FLASH_PUNCH) | sp_demon_jab, sp_demon_jabs | to 372 / to 409 | 354 -> 148 (jab), 321 -> 290 (jabs, new; both with the jostle family ignored, the rest follows the flinch pick at 410) | the jostle family; the victim's flinch motion pick (410) | verified (hit stun 12 + 8 / + 11, the combo flags: ult.demon.reaction-all, ult.demon.flash-punch) |
| Forward / up / down tilt from standing | sp_demon_tilts | to 592 | 35 -> 3 (new; family ignored) | jostle family; 593 TURN_AUTO | verified |
| Forward / up / down smash from standing | sp_demon_smashes | to 592 | 223 -> 207 (new; family ignored) | jostle family; 593 TURN_AUTO | verified |
| Forward tilt / smash after a dash (run brake) | sp_demon_ftilt, sp_demon_fsmash | to 340 | 359 / 359 | everything from 341: the game starts ATTACK_STAND_1 (498) | **partial** (ult.demon.run-brake-attack, open) |
| Up smash after a dash | sp_demon_usmash | whole 700 | 0 | nothing | verified |
| Aerials (nair, fair, bair, uair) | sp_demon_aerials | to 364 | 743 -> 728 (new) | the air attack's first-tick rise (365) | **partial** (ult.demon.air-attack-pop, divergence) |
| Down air | sp_demon_dair | to 349 | 344 -> 344 (the gravity at 360 equals now) | the first-tick rise, then the single hit | **partial** (ult.demon.dair) |
| Grab, pummel, forward throw | sp_demon_grab | to 386 | 296 -> 284 (new) | the victim's held motion from 387 (the shared catch gap) | **partial** |
| Command inputs: 623 + A / + B, f N d df + A, 236 + A | sp_demon_cmd_a, sp_demon_cmd_b | to 385 | 425 / 424 -> 413 / 410 (new) | everything from the press: ATTACK_STEP (493) | **not modelled** (ult.demon.command-inputs) |
| Neutral special, Devil Blaster (ground) | sp_demon_nhit, sp_demon_ground | to 366 / to 633 | 333 / 586 | the Devil Blaster (kind 601) and its hit from 367 | **partial** (ult.demon.blaster, open) |
| Neutral special, air | sp_demon_air | to 766 | 314 | the air blaster, the air down special | **partial** |
| Side special, Demon Flip | sp_demon_shit, sp_demon_ground | to 355 | 344 | the hit: Fox takes FIST_DOWN (455), SPECIAL_S_HIT a tick early | **partial** (ult.demon.flip-hit) |
| Down special, Demon Slayer dive (catch) | sp_demon_dhit, sp_demon_ground, sp_demon_air | to 353 / to 633 | 346 | the catch: SPECIAL_LW_CATCH, DEMON_DIVED (458) | **partial** (ult.demon.dive-catch) |
| Up special, rising uppercut | sp_demon_uhit | whole 700 minus the rise (351 .. 433) | 57 | the first five ticks (2.887 against 5.438) | **partial** (ult.demon.rise-start) |
| Up special in the air | sp_demon_air (987) | not compared | - | the interpreted statuses start a jump | **partial** (ult.demon.air-up-special) |
| Rage Drive, Devil form, Heat, Final Smash | none | - | - | - | **not covered** (needs rage 100 % and the devil flag; set_devil, sub_rage_system are native) |

## Sephiroth

| Move | Scenarios | suite compares | open before / after | what the windows hide | verdict |
|---|---|---|---|---|---|
| Jab string | sp_edge_jabs | to 415 | 284 (new) | the third jab starts at 416 in the sim and 418 in the game | **partial** |
| Forward / up / down tilt | sp_edge_tilts | to 680 | 32 -> 19 (new; family ignored) | jostle family; the edge teeter (681) | verified |
| Forward / up / down smash | sp_edge_smashes | whole 800 | 399 -> 0 (new; family ignored) | the jostle family only | verified (the down smash's floor ray: ult.edge.lw4-floor) |
| Aerials (nair, fair, bair, uair, dair) | sp_edge_aerials | whole 1100 (35b; was to 935) | 164 -> 0 (35b: 157 open ticks are the 1e-6 of Fox's percent) | nothing | **verified** (the down air holds its gravity at -0.08 and starts the dive a tick late: ult.edge.air-gravity) |
| Grab, pummel, throw | sp_edge_grab | to 386 | 313 (new) | the held motion from 387 (the shared catch gap) | **partial** |
| Flare (neutral special), tapped and held | sp_edge_art, sp_edge_flare_hit, sp_edge_flare_charge | whole 960 / whole 700 / whole 1100 (35b; was to 414) | 2 / 2 / 678 -> 8 (35b) | the 366 hit's launch from Fox's flinch pose at 430 .. 440 (pose family) | **verified** (35b: the bursts last 6 / 20 / 45 frames, the bigger ones hit every 3 ticks, the L flare bursts at its life 47: ult.edge.fire-burst-end, ult.edge.fire-life) |
| Octaslash's flame hitting Fox (the flare dummy and Flare 2) | sp_edge_flare_air_hit, sp_edge_scin_hit | to 581 / whole 700 (35b; were to 419 / to 342) | 380 / 357 -> 218 (jostle family from 582) / 0 | scin_hit: nothing; air_hit: the jostle family (Fox's z and slide after the orbit) from 582 | **verified** (35b: the dummy 586 that follows Fox's waist, the 7.0 ball 585 that circles him for 240 ticks and explodes at 600: ult.edge.flaredummy, ult.edge.flare2) |
| Octaslash (side special), ground | sp_edge_art, sp_edge_ctr_s, sp_edge_octa_hit | whole / whole 700 / to 375 (35b; was to 365) | 2 / 0 / 330 -> 19 (35b) | octa_hit: the launches of the 366 hits come from Fox's flinch pose (1 % at 371, the side at 376) | **verified** to 375 (the burst article hits again every 5 ticks: ult.edge.flash-rehit; the flame hits for lerp(1, power_mul, 1 / 27): ult.edge.flare1-ratio) |
| Scintilla (down special), counter | sp_edge_ctr_d, sp_edge_art | to 363 / whole 960 | 352 -> 336 (family ignored; what is left is Fox's second jab one tick of stop apart and the flash's hit from 376) | the flash's hit stop 24 against 5 (376) | verified up to 375 (ult.edge.scintilla-counter, ult.edge.flash-hit) |
| Wing (up special), ground and air | sp_edge_wing, sp_edge_wing_hit, sp_edge_air, sp_edge_art | to 381 / whole 800 / windowed / whole | 247 / 0 / 38 / 2 | wing: the fall's control speed passes the sim's 0.665 clamp (-0.715, -0.795) and the landing's first step is -0.875 against -0.665 | **partial** (open: the fall's limit) |
| Safer Sephiroth (Final Smash), Shadow Flare (charged Flare) | none | - | - | - | **not covered** |

## What was fixed (48f)

1. **Sephiroth's Scintilla counter**: the shield (the script's `shield!` ... COLLISION_KIND_SHIELD, a capsule at the sword), the hit status SPECIAL_LW_HIT 494, the hit
   version of the script (IS_HIT_SHIELD set before the status change: invincible to frame 12, the flash article at 7), the stops (20 for Sephiroth, a plain hit's for
   Fox), and the flash's FLAG_HIT / lerp (2.21 damage, size 17.13 at the ratio absorbed / 18). sp_edge_ctr_d went from 352 differing ticks (the sim hit the counter) to
   the jostle family.
2. **Kazuya's jab string** equals the game: a game script's status flags 32 .. 63 (the combo flags 0x21000021 .. 23) were dropped; `set_add_reaction_frame_revised` and
   the all-box rule of `set_add_reaction_frame` gave the hit stun 20 / 23.
3. **Sephiroth's down smash** floor ray (`attack_lw4_ray_check`).
4. Missing natives of the tilt's pre and the second motion layer's end (Kazuya).

## Not done (blockers for a next wave, ranked by what shows in play)

1. Sephiroth's Flare after the hit: the flare dummy and flare2 (ult.edge.flare2).
2. Kazuya's command inputs and the moves behind them (ult.demon.command-inputs) and the run-brake tilt (ult.demon.run-brake-attack); Rage Drive and Devil form.
3. Kazuya's Devil Blaster (kind 601), the Demon Flip hit (FIST_DOWN), the Demon Slayer catch, the air attacks' first-tick rise.
4. The shared gaps this fighter pair hits: the jostle family (fix jostle area), the catch/grab chain (held motion), TURN_AUTO (update_opponent_lr_1on1).

## Wave 34g re-check (2026-11-06)

Not worked on in 34g beyond reading (the 34g budget went to Mythra and Mewtwo): **Kazuya's command inputs** stay unmodelled. The lifted `lua2cpp_demon` reads `G.CMD_CAT4` flags (COMMAND_623A / 623ALONG / 623BLONG / 623STRICT / 623NB, COMMAND_323CATCH, COMMAND_6N6AB, SPECIAL_HI_COMMAND ...) that the game's `FighterControlModuleImpl` raises from a stick history and that the lua keeps alive with `set_command_life_count`; the detection (the sequences, their windows, the stick thresholds) is native code in the main executable and has to be read off `FighterControlModuleImpl` / the pad command tables before the sim can raise them. **Sephiroth's Flare 2** stays unmodelled: the lifted `edge_flare2` (PRE / FLY / TRY / EXP / END / REF) and `edge_flaredummy` (FLY / TRY) show the design (the dummy follows the victim; flare2 orbits it at `param_flaredummy` conve_radius for `orbit_frame`, then TRY converges with a lerp of conve_min/max accel by the dummy's RATIO, EXP at the victim); the orbit placement is in the helper `fn_290f0` (radius, length, offset) that was not read. The down air's gravity (ult.edge.air-gravity) reads: the game's gravity speed stops falling at -0.08 from frame 10 of the move (flag RESERVE_GRAVITY_STABLE_UNABLE on), the sim's keeps accelerating; the limit's source is unknown.

## Wave 35b re-check (2026-11-06, task 51b)

Open ticks (`ultdiff SCENARIO --open`, hurtboxes ignored) before -> after: sp_edge_scin_hit 357 -> 0, sp_edge_flare_air_hit 380 (to 419 compared) -> 218 (all of them the jostle family from 582; the dummy and the ball equal the game to 581), sp_edge_flare_charge 678 -> 8,
sp_edge_octa_hit 330 -> 19, sp_edge_aerials 164 -> 0 (157 listed: Fox's percent after the 15.0 spike, 10.710001 against 10.709999). sp_edge_ctr_d (33 with the jostle family ignored), sp_edge_wing (247), sp_edge_jabs (284), sp_edge_grab (313), sp_edge_air (38),
sp_edge_tilts (19) are unchanged and stay open:

- **Flare 2** is built (ult_ft_edge_art.inc, claims ult.edge.flaredummy / ult.edge.flare2): the dummy follows Fox's waist joint plus edge_flare_offset, turns by 2 pi x speed degrees a tick, makes the ball a tick after the hit; the ball eases onto an orbit of Fox's
  edge_flare_radius (13.5) in five ticks, circles 240 ticks, backs off, speeds up toward the dummy and explodes (6.5, size 3.5, Fox stops 7 ticks); everything within 0.07 of the game for 700 ticks. Not modelled: a second Flare on the same victim (POWER grows by
  orbit_damage_mul per damage and the dummy lives longer: orbit_life_ext_*), the other balls' offsets (edge_flare_variable_*: the first ball's are zero), reflecting a ball (REF), Final Smash, a Flare on a shielding or KO'd fighter (the dummy goes with a DEAD / STANDBY victim, untested).
- **Scintilla's counter** (ctr_d): after the hit Fox's jab stays at status frame 1 with its boxes up for 13 ticks after its own stop ended (363 .. 375) in the game, until the flash article hits him at 376; the sim lets Fox's jab go on at 364. The cause (the attacker held by
  the counter) is not found; shared with the counter-family gap. The flash's hit stop on Fox (24 against 5) is unchanged.
- **Wing** (wing): in the fall after the rush (FALL_SPECIAL, 16) the control speed goes on to -0.795 at 383 and the status after it starts at -0.875; the sim caps the control energy at 0.665 (the Wing's mul_x_speed_max 0.5 on air_speed_x_stable 1.33). Skipping the multiplication
  does not move the cap, so the clamp is in the fall's own control setup (ult_ft_tmpl.c fall_special_enter), not read here.
- **Jabs**: the third jab starts at 418 in the game, 416 in the sim, with the ENABLE_COMBO flag due at motion frame 9 (the jab's motion is at 9.000099 at 416 after the hit stop's creeping frames): the ulp rule of ult.acmd.timer-ulp seen from the combo flag.
- Shared gaps seen: the jostle family (flare_air_hit from 582), the pose family (366 launches from Fox's flinch hurtboxes), the catch chain (sp_edge_grab).

**Proposed `specials` level for data/fighters.toml: `verified` for the neutral and side specials (Flare, Shadow Flare, Octaslash with its Flare 2); the down special (Scintilla: the attacker's hold after the counter) and the up special (Wing's fall) stay partial, so the level for the fighter stays `approximate` until those two close. Safer Sephiroth is not covered.**

## Wave 35c update (2026-11-06)

TURN_AUTO is modelled (the native `update_opponent_lr_1on1` lifted from the main executable, ult.demon.turn-auto **verified**): sp_demon_smashes equals the game over 800 ticks (207 -> 0), sp_demon_tilts keeps 3 ticks
of the game's intangible body in the down tilt's frames 12 .. 14 (no script writes them). **Command inputs**: 623 + A / + B are a fitted detector now (ult.demon.command-inputs, **fitted**): sp_demon_cmd_a / _b go
413 / 410 -> 181 / 404 differing ticks and the compare grows from 385 to 393 / 396; the ATTACK_STEP natives (reset_special_command, delete_command ...) were missing and kept the status from ending. The run-brake tilt and smash
(sp_demon_ftilt / _fsmash 359 -> 17, reflector size only) are ATTACK_STAND_1 (ult.demon.run-brake-attack **fitted**). Verdicts: command inputs **partial** (623 only), run-brake attack **verified** but the reflector
(ult.demon.stand1-reflector). Still open: the other flags, the sword hit's attacker stop (ult.demon.step-hitlag), Devil Blaster, the Demon Flip hit, the Demon Slayer catch, the air attacks' first-tick rise, Rage Drive. Proposed
`specials` level for data/fighters.toml: unchanged (`approximate`); Kazuya's neutral specials and the command moves are not yet at `partial`.

## Wave 36g update (2026-11-06, task 52g)

Open ticks (`ultdiff SCENARIO --open`, hurtboxes ignored) before -> after:

| Move | Scenario | open before -> after | verdict |
|---|---|---|---|
| Sephiroth Wing (up special), ground | sp_edge_wing | 247 -> **0** (whole 1000) | **verified** (the fall after the rush drifts at the full air_speed_x_stable: ult.edge.wing-fall-drift) |
| Sephiroth Wing, air / hit / art | sp_edge_air, sp_edge_wing_hit, sp_edge_art | 38 -> 34 (air; the 328 .. 331 gravity cut is gone), 0, 2 | verified except the air Scintilla's first record (767) |
| Sephiroth air Flare | sp_edge_air 328 | window removed | **verified** (gravity limit 1.012: ult.edge.flare-air-limit) |
| Sephiroth jabs | sp_edge_jabs | 284 -> 284 | **partial**: third jab 418 in the game, 416 here (the script clock after the second jab's hit stop; see status_interpreter.md 52g) |
| Sephiroth Scintilla counter | sp_edge_ctr_d | 33 -> 33 | **partial**: the attacker's slow after the counter (Fox +0.02 a tick for 13 ticks) |
| Kazuya 623 + A / + B | sp_demon_cmdw_a_fast, _b_stand | new: 2 / 2 (XLU nodes) | **verified** (status equal over 520 ticks) |
| Kazuya step (623, no button) and its follow-ups | sp_demon_cmdw_a_slow, _a_late1, _a_late4, _a_hold | new: 2 / 3 / 2 / 4 | **verified** (ATTACK_STEP 491, STEP_2 492, 2F 493, 2L 494) |
| Kazuya wavedash shape (f N d df, no button) | sp_demon_cmdw_wd | new: whole 392 compared | **partial** (the game's stick lag after 392) |
| Kazuya 323 + grab | sp_demon_cmdw_323z | new: 0 | **verified** (CATCH_COMMAND 513) |
| Kazuya f N f + A + B | sp_demon_cmdw_6n6ab | new: 13 (buttons, reflector size) | **verified** in status (ATTACK_STAND_1 498); the reflector size is ult.demon.stand1-reflector |
| Kazuya cmd_a / cmd_b (623 then the second command) | sp_demon_cmd_a, _b | 181 / 404 -> 181 / 404 | unchanged: the sword hit's attacker stop (3 against 6) |

Proposed `specials` level for data/fighters.toml: Kazuya `approximate` -> still `approximate` (the command shapes of 623, 323 and the step chain are `verified` in status; Devil Blaster, Flip hit, Demon Slayer catch, Rage Drive, Devil form are open); Sephiroth: neutral, side and up specials `verified`, down special (Scintilla) `partial`: the level for the fighter stays `approximate`.

## Wave 37g update (2026-11-07, task 53g)

Open ticks (`ultdiff SCENARIO --open`, hurtboxes ignored) before -> after:

| Move | Scenario | open before -> after | verdict |
|---|---|---|---|
| Kazuya Devil Blaster, ground | sp_demon_nhit, sp_demon_ground | 333 -> 0 (422 ticks), 586 -> 0 (to 419; then the shared tumble landing) | **verified** (ult.demon.blaster fitted; the first ticks' posture: ult.demon.blaster-posture) |
| Devil Blaster, air | sp_demon_air | 314 -> 0 to 766 | **verified** to the air Demon Slayer at 767 |
| Demon Flip (side special) | sp_demon_shit | 344 -> 0 to 356 and Fox's whole FIST_DOWN | **partial**: Kazuya's SPECIAL_S_HIT is a tick late (357) |
| Demon Slayer (down special) | sp_demon_dhit | 346 -> 346 (Kazuya to 408 equal) | **partial**: the held place, the throw hit |
| 623 then B inside the step | sp_demon_w37_step_b | new: 0 | **verified** (STEP_2S 495) |
| 623 + A / + B in the air | sp_demon_w37_air623a / _b | new: equal to 354 / 369 | **verified**: there is no air 623; A is the air attack, B the air Demon Slayer |
| Rage state moves | sp_demon_w37_rage_a / _b / _ab | new: 0 | the rage state did not start at 130 percent: **not covered** (Rage Drive, Devil form) |
| 4N4 (back, N, back) | sp_demon_w37_4n4 / _4n4a | recorded specifications | **not modelled** (ult.demon.walk-back) |
| Sephiroth Scintilla counter | sp_edge_ctr_d | 33 -> 0 to 375 (anim_frame in) | **verified** to 375 (ult.edge.counter-slow); the flash's stop and the jostle slide after |
| Sephiroth jabs | sp_edge_jabs | 284 -> 284 | **partial** (unchanged: the script clock on creep ticks) |

Proposed `specials` level for data/fighters.toml: Kazuya `approximate` -> `partial` (the four specials run: the blaster and the Flip's victim equal the game, the dive's catch / fall / landing statuses run and the stop is right; the dive's held place and its throw hit, Rage Drive and Devil form are open); Sephiroth: neutral, side, up and now down special (Scintilla counter to its flash) `verified` in the audited windows, the level for the fighter `partial` (the jabs' third hit two ticks early, the flash's stop on the victim, Safer Sephiroth uncovered).


## Wave 38g update (2026-11-07, task 54g)

Open ticks (`ultdiff SCENARIO --open`, hurtboxes ignored) before -> after:

| Move | Scenario | open before -> after | verdict |
|---|---|---|---|
| Back walk, back dash (4N4: back, neutral, back) | sp_demon_w37_4n4 | 139 -> 139 (WALK_BACK 486 now on the game's tick; DASH_BACK 489 three ticks early) | **partial** (ult.demon.walk-back: the game's DASH_BACK comes at 384, the probe's stick reads three ticks late) |
| Rage state (starts when hit at 100 percent or more) | sp_demon_w38_rage_hit | new: **0** over 800 ticks (jostle family ignored) | **verified** (ult.demon.rage-start; the frame's start value and end are Tier 4) |
| 97.3 percent after the jab: no rage | sp_demon_w38_rage_p95 | new: equal to 353 | **verified** to the dive |
| Rage Drive by down + B | sp_demon_w38_rage_lw | new: 364 -> statuses and the held fighter's body state equal to 504 | **partial** (ult.demon.rage-drive: the ground impact's hit and the launch) |
| Rage Drive by 623 held (A / B) | sp_demon_w38_rage_623a / _623b | new: equal to 459 | **partial** (from 460 the Rage Drive from the step plays at another rate) |
| 623 sword hit at 60 / 120 percent | sp_demon_w38_hit_p60 / _hit_p120 | new: equal to 393 | **open** (ult.demon.step-hitlag-data: attacker stop 3 at every percent, the victim's logged stop 32 / 33 / 34) |
| Devil form, Heat, Final Smash | none | - | **not covered** (Smash Ball) |
| exec_command lifted | - | - | 3400 lines, one function over every command; the 623 / 323 / 6N6AB / COMMAND_1 .. 9 shapes are in the per-flag step objects (vtable 0x6BE620 ..), unread: the fitted shapes stay |
| Sephiroth third jab, flash stop on the victim | sp_edge_jabs, sp_edge_ctr_d | 284 -> 284, 0 to 375 -> 0 to 375 | **partial** (analysed: the game raises ENABLE_COMBO two records after the motion shows 8.0001, the sim at 415; the flash stops Fox 24, the sim 5) |

Proposed `specials` level for data/fighters.toml: Kazuya `partial` stays (the rage state and the Rage Drive's statuses now run; the dive's and the Rage Drive's ground hit, Devil form and the command step objects are open); Sephiroth `partial` stays (the jabs' third hit and the flash's stop on the victim).


## Wave 39g update (2026-11-07, task 55g)

Open ticks (`ultdiff SCENARIO --open`, hurtboxes ignored) before -> after; every number is the whole scenario:

| Move | Scenario | open before -> after | verdict |
|---|---|---|---|
| Demon Slayer (down special) on the floor, whole dive to the KO | sp_demon_dhit | 346 -> 120 (suite: 0 .. 617, was 0 .. 353) | **verified** (ult.demon.dive-hold: link events, demon_special_lw_offset, catch stop, throw, launch; the first two records' 0.17 and one record of body state hidden: divergences ult.demon.dive-first-ticks, ult.demon.dive-body-exec) |
| Rage Drive by down + B | sp_demon_w38_rage_lw | 346 -> 147 (suite: 0 .. 671, was 0 .. 504) | **verified** to Fox's KO (ground impact 15.939, stop 19 both, cut-in release, throw 18.018 at 521, DI at 522; ult.demon.rage-drive, ult.demon.rage-power) |
| Rage Drive by 623 held (A / B) | sp_demon_w38_rage_623a / _623b | 340 / 340 -> 88 / 99 (suite: 0 .. 744, was 0 .. 459) | **verified** (the entry script is not late) |
| Plain dive at 97.3 percent | sp_demon_w38_rage_p95 | open from 354 -> 100 (suite: 0 .. 720, was 0 .. 353) | **verified** |
| 623 sword hit at 0 .. 300 percent | sp_demon_cmd_a / _b, sp_demon_w38_hit_p60 / _p120, sp_demon_w39_hit_p30 / _p90 / _p150 / _p200 / _p300 | open from 394 -> from 472 / 472 / 476 / 476 / new: from 476 | **verified** (stops: ult.demon.step-hitlag-data; the windows end at Fox's landing, the shared tumble landing) |
| Rage state duration | sp_demon_w39_rage_end_700 / _900 / _1000 / _1100 | new: equal | the rage outlasts 748 ticks; the sim never ends it (ult.demon.rage-start) |
| Rage state and the knockback taken | sp_demon_w39_rage_smash / _norage_smash | new: equal in knockback | no weight effect |
| Scintilla's flash on the slowed fighter | sp_edge_ctr_d | 21 -> 6 (suite 0 .. 375 -> 0 .. 380) | **verified** to 380 (ult.edge.flash-stop); the flash's place is the jostle family |
| 4N4 DASH_BACK | sp_demon_w37_4n4 | 139 -> 139 | **partial** (see status_interpreter.md 55g; solved in 39l below) |
| Sephiroth's third jab | sp_edge_jabs | 284 -> 284 | **partial** (the script clock after a stop's resume; solved in 39l below: it was the command buffer) |
| Devil form, Safer Sephiroth, Heat | none | - | **not covered** (Smash Ball) |

Proposed `specials` level for data/fighters.toml: Kazuya `partial` -> `verified` for the four specials in the floor flow (the blaster, the Flip's victim, the dive from catch to KO, the Rage Drive from both routes); the air Demon Slayer (first-record gravity), the command step objects and Devil form are open, so the level for the fighter stays `partial`. Sephiroth: `partial` stays (the third jab's clock, Safer Sephiroth). Not edited: data/.


## Wave 39l update (2026-11-07, task 55l)

Open ticks (`ultdiff SCENARIO --open`, hurtboxes ignored) before -> after; every number is the whole scenario. New probe log: `run_probe.py --wlog "@dbg=T0-T1"` (flags, terms, pad reads; status_interpreter.md 55l).

| Move | Scenario | open before -> after | verdict |
|---|---|---|---|
| Sephiroth's jab string (third jab) | sp_edge_jabs | 284 -> 0 over 700 (windows removed) | **verified** (the command buffer counts through a hit stop: ult.input.buffer-stop; the script clock was never behind) |
| the same with the flag log; a late fresh third press | sp_edge_w39l_jabs / _jabs_b | new: 0 / 0 over 520 | **verified** |
| Kazuya back, neutral, back (4N4) | sp_demon_w37_4n4 / _4n4a | 139 / 136 -> 0 over 520 (window removed) | **verified** (ult.demon.walk-back-dash, ult.demon.dash-back-kinetic: DASH_BACK on the walk's fourth frame, its speed and end) |
| back held, back N back (slow) | sp_demon_w39l_back_hold / _4n4_long, sp_demon_w39l_4n4 | new: 0 / 0 / 0 over 440 | **verified** (the dash tick does not depend on the stick after the push) |
| Demon Slayer in the air | sp_demon_air | 314 -> 0 to 986 (window 766 -> 986) | **verified** to the up special (ult.demon.air-slayer-fall: first record -0.975); the landing tick 782 shows a stop speed (-0.1, 1.2) with the place equal, ignored for `vel.*` at that tick |
| Scintilla in the air | sp_edge_air | 33 -> 23 (window 767 .. 776 removed) | **verified** (ult.edge.scintilla-air-fall); the rest is Wing's air gravity (988 .. 1009, windowed) |

Proposed `specials` level for data/fighters.toml: Kazuya `partial` stays (the command step objects, Devil form and the 1100-tick rage clock are open; the floor flow, the air Demon Slayer and the walk / dash are verified); Sephiroth `partial` stays (Safer Sephiroth, Heat, the air Wing's gravity window). No change to data/.


## Wave 40g update (2026-11-07, task 56g)

Open ticks (`ultdiff SCENARIO --open`, hurtboxes ignored) before -> after; every number is the whole scenario.

| Move | Scenario | open before -> after | verdict |
|---|---|---|---|
| Sephiroth's air Wing (up special), the fall to the rise | sp_edge_air | 24 -> **2** (window 988 .. 1009 removed; the rest is Fox's KO position, 0.8 percent, and one hitbox pos_prev at the Flare's first record) | **verified** (ult.edge.wing-air-limit: the status limit 0.184 clamps the gravity from the second record, as the Flare's and the Scintilla's) |
| Kazuya's air up special after the four jump specials | sp_demon_air | 274 -> **3** (window `--to-tick 986` removed; only the landing record 782's stop speed) | **verified** (ult.demon.air-special-flags: the Demon Flip's DISABLE_AIR_SPECIAL flags come back on the floor) |
| The Rage state past 1100 ticks | sp_demon_w40g_rage_end_2400 / _3600 (new) | equal over 2500 / 3700 (jostle family hidden as the w39 ones) | the Rage Drive (509) at both presses: the rage does not end by time within a minute (ult.demon.rage-start) |
| Kazuya's turn / dash command lives (4 / 15 ticks) | - | - | **not changed**: see status_interpreter.md 56g |
| Devil form, Safer Sephiroth, Heat | none | - | **not covered**: Final Smash states (accepted difference, PORTING 9.1); the probe has no way to give a Smash Ball |

Proposed `specials` level for data/fighters.toml: Kazuya `partial` stays (the command step objects, Devil form open; everything else listed above is verified on the floor and in the air); Sephiroth `partial` stays (Safer Sephiroth is a Final Smash; all four specials, ground and air, now equal their recordings). Not edited: data/.


## Wave 41d update (2026-11-08, task 57d)

Open ticks (`ultdiff SCENARIO --open`, hurtboxes ignored) before -> after; every number is the whole scenario.

| Move | Scenario | open before -> after | verdict |
|---|---|---|---|
| Back flick before a jab's cancel (TURN / TURN_DASH lives) | sp_demon_w41d_turn_386 .. 402 (6), sp_mario_w41d_turn_384 .. 398 (5) | new: 0 each (394 was 77 before the fix) | **verified**: a flick raises TURN 8 frames and TURN_DASH 7, for Kazuya and Mario alike (ult.input.turn-command-life); an interrupted TURN keeps the facing (ult.demon.turn-interrupt) |
| Jab string, whole run | sp_demon_jab | 148 -> **0** over 700 (window `--to-tick 372` replaced by one hitbox event record at 373) | **verified**: Kazuya's Wait refreshes the opponent side every frame, TURN_AUTO when Fox revives behind him (ult.demon.turn-auto-refresh) |
| Command step objects, Devil form, Safer Sephiroth, Heat, CONT_TURN_DASH on WALK_BACK's fourth frame, tick 782 | - | unchanged | open / not covered: see status_interpreter.md 57d (Final Smashes are out of scope, PORTING 9.1; the 55l "TURN_DASH four, TURN fifteen" lives were consumption, not lives) |

Proposed `specials` level for data/fighters.toml: unchanged (Kazuya `partial`, Sephiroth `partial`). Not edited: data/.
