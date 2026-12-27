# Ultimate: which specials of R.O.B., Mega Man, Duck Hunt, Villager and Isabelle really compare (wave 33, task 49e)

Audit of 2026-11-05, in the form of `specials_audit_links.md`. Every scenario of the five fighters (R.O.B. 12, Mega Man 10, Duck Hunt 10, Villager 11, Isabelle 6 + `hits_smash_shizue`) was run with
`tools/ult/ultdiff` as the suite runs it (windows) and with `--open` (windows removed except `--ignore hurtboxes.*`). Columns: **suite compares** (`whole N`, `to T of N`), **open run**
(differing ticks without windows; `pose` = an article's place on the hand, a spawn record's pos_prev, the probe's unset hitlag_attacker, the held thing's z), **what is left**.
Verdict rule as in `specials_audit.md`: `verified` = every special over a whole script with pose-family windows only. The tables below are the state AFTER this wave's two fixes (the Pocket,
the Trick Shot's shot); the "was" numbers are the audit's first run.

## Verdicts

| fighter | verdict | what blocks it |
|---|---|---|
| R.O.B. | **verified but the Burner's 1.2, the point-blank Beam and the Gyro item's later life** (wave 35d, 51d: was partial) | (1) **the Gyro and its holder are built** (ult.robot.gyro-joint, -roll, -air-fall): `sp_robot_gyro2`, `_gyro_hold`, `_gyro_hit`, `_gyro_c20`, `_gyro_cmax` and `sp_robot_air` equal over their whole scripts (items, Fox's hit of 8.741 at 630, the air Gyro's -1.6 fall); only the item's second hit on Fox at 821 (the rolling item outlives R.O.B.'s status) is windowed (`_hold` / `_gyro2` compare to 820; ult.robot.gyro-open); (2) the Robo Burner that runs its fuel out gives R.O.B. himself a fixed 1.2 168 ticks after the status begins (`_burner_hit` to 502 of 800, `_burner_long` to 508 of 1100, `_burner_dmg` to 502): the lifted lua, `close_burner` and the move scripts hold no damage call and the percent is not in the first 0x600 bytes of the DamageModule object nor of its +0x78 array, so no write watch was set (ult.robot.burner-damage-open); (3) the Beam at point-blank range hits Fox once with the sum of two hitboxes (`_beam_near` to 358 of 700): the shared two-hits-in-one-tick gap (ult.robot.beam-merged-hit); (4) the Arm Rotor's end-hit stop brake is the shared hit-stop first-tick energy step (ult.robot.armspin-end-stop) |
| Mega Man | verified but the Crash Bomber on a moving Fox | Metal Blade, Rush Coil, Leaf Shield and the Crash Bomber on a still, crouching or airborne-first Fox equal over whole scripts; the bomb against a walking / dashing / second-air Fox is windowed at its contact (the stick point and the hurtbox pick: ult.rockman.crashbomb-point, open) |
| Duck Hunt | **verified** for the Wild Gunman (wave 34e, 50e), partial for the can's shot on Fox (was: Trick Shot compared to 350) | (1) the **Wild Gunman and his shot are built** (five kinds drawn by the game, ult.duckhunt.gunman-*): `sp_duckhunt_gunman2`, `_gunman_far`, `_gunkinds_a`, `_gunkinds_b` run WHOLE (800 / 800 / 1300 / 1300 ticks, 0 differing; the held can's pose and a stale logged box place windowed); the older recordings (`_gunhit`, `_art`, `_away`, `_air`, `_ground`) list no Gunman: the sim's is dropped from their comparison and their Fox is windowed from the shot's tick when the game's kind missed; the Gunman's kick on the can (items from 675 of `_art` / `_away`) stays open; (2) the owner's shot also damages a Fox standing next to the can (`_shoot` to 620 of 900: ult.duckhunt.can-shot-damage); the Clay Pigeon, Duck Jump and the can's flight equal |
| Villager | partial (was: Pocket compared to 319) | (1) **Timber's tree, stump and watering can water** (items 260, 261, 262) are not made: the seed and sprout (258, 259) are modelled and the chop's hit and the tree's fall are missing (`sp_murabito_timber` to 460 of 800, `_downhit` to 444 of 900); (2) the Pocket takes only the blaster bullets out again |
| Isabelle | partial (was: Pocket compared to 319) | (1) **the Fishing Rod and its line** (items 486, 487) are not made (`sp_shizue_side_hit` to 326 of 700, `_air` to 546 of 1260, `_ground` to 525 of 960); (2) Timber as Villager's; (3) the Pocket as Villager's |

## R.O.B. (kind `robot`)

| special | scenarios | suite compares | open run | what is left |
|---|---|---|---|---|
| neutral, Robo Beam: tap, held 100 then tap, at point blank, in the air | `_art`, `_beam_hold`, `_beam_near`, `_air` | whole 960 / whole 900 / 358 of 700 / 766 of 1260 | 99 / 6 / 341 / 99 | the head hitbox rides the neck joint's turn (windows 365 .. 367, 625 .. 627: ult.rob.neck-rotate, open); point blank merges two hits (ult.robot.beam-merged-hit); `_air` stops where the air Gyro falls |
| side, Arm Rotor: through Fox, in the air over Fox, aerials | `_spin_hit`, `_air_hit`, `_aerial` | whole 700 (18 ticks of the end hit's stop windowed) / whole 800 / whole 900 | 18 / 0 / 0 | the end-hit stop of the spin (ult.robot.armspin-end-stop) |
| up, Robo Burner: held to the fuel's end, a second one 400 ticks later, into Fox | `_burner_hit`, `_burner_long` | to 502 of 800 / to 508 of 1100 | 297 / 591 | the 1.2 damage on R.O.B. at the fuel's end (ult.robot.burner-damage-open); the fuel refill and the rise of the second burner equal |
| down, Gyro: held, tapped, thrown, charged, in the air | `_gyro_hold`, `_gyro_hit`, `_gyro2`, `_gyro_c20`, `_gyro_cmax`, `_air` | to 820 of 900 / whole 800 / to 820 of 900 / whole / whole / whole 1260 (two records of the air Gyro's place windowed: pose blend) | 79 / 0 / 79 / 0 / 0 / 5 | the rolling item's second hit at 821 (ult.robot.gyro-open); the speed's dependence on the charge, the throw's tilt and the damage/knockback split are fitted to one throw (ult.robot.gyro-roll). `_gyro3` is the research recording (pair log + joint dump on) and shows no hit: a specification only |
| turn, ledge, hit on a shield | none | | | not covered |

## Mega Man (kind `rockman`)

| special | scenarios | suite compares | open run | what is left |
|---|---|---|---|---|
| neutral, Metal Blade: held, thrown, in `_art` | `_blade`, `_art` | whole 620 / whole 960 | 10 / 10 | the held blade rides the hand (pose); nothing else |
| side, Crash Bomber: still Fox, crouching, airborne (first), walking back | `_art`, `_cb_air1`, `_cb_crouch`, `_cb_walkb` | whole 960 / 700 / 700 / 700 | 10 / 0 / 142 (stuck place, windowed) / 1 | the stuck point of a crouching victim is windowed (the hurtbox pick) |
| side, Crash Bomber: walking toward, dashing, second air | `_cb_walk`, `_cb_dash`, `_cb_air2` | to 513 of 700 / to 572 of 700 / to 523 of 700 | 186 / 130 / 176 | the contact is a tick earlier in the sim for a walking Fox (514 against 515: the hurtbox pose of the walk); open (ult.rockman.crashbomb-point) |
| up, Rush Coil: ground and air | `_coil`, `_ground` | whole 1720 (jostle / control windows 611 .. 614 ...) / to 828 of 960 | 13 / 0 | the coil article bounce at 829 of `_ground` is the open event; `_coil` equals over its 1720 ticks |
| down, Leaf Shield: orbit, throw | in `_art` | whole 960 | 10 | nothing (ult.rockman.leafshield-*) |
| turn, ledge, hit on a shield | none | | | not covered |

## Duck Hunt (kind `duckhunt`)

| special | scenarios | suite compares | open run | what is left |
|---|---|---|---|---|
| neutral, Trick Shot: thrown and shot at once and later, from the air, with Fox in the way | `_hit`, `_canair`, `_shoot`, `_air`, `_uphit`, `_ground` | **whole 800 (was 350)** / **whole 800 (was 350)** / **to 620 of 900 (was 345)** / to 856 of 1260 / whole 700 / whole 960 | 15 / 47 / 354 / 435 / 0 / 1 | the can is shot by the owner's second press: hop, stop, fall and the floor shot equal (ult.duckhunt.can-shot); `_shoot` stops at the shot that also hurts Fox (ult.duckhunt.can-shot-damage); `_air` stops at 856 where the can is hit by the Gunman |
| side, Clay Pigeon: thrown (smash and tilt), hit on Fox | `_clayhit`, `_art`, `_away` | whole 700 / whole 960 (items from 675 left out) / to 909 | 16 / 316 / 316 | the Gunman's shot on the can leaves the items out from 675 |
| up, Duck Jump | in `_uphit` | whole 700 | 0 | nothing |
| down, Wild Gunman: ground, air, at Fox, five kinds | `_gunman2`, `_gunman_far`, `_gunkinds_a`, `_gunkinds_b` (new, 50e), the older `_gunhit`, `_art`, `_air` | **whole 800 / 800 / 1300 / 1300** (0 differing; open run 0 / 15 pose / 17 / 0) | **0 / 15 / 17 / 0** (was 411 / 316 / 435 on the older ones) | the Gunman as a target (hp 5), the air fall, the kick on the can (items from 675 of `_art` / `_away`); the kinds' draw is the game's (the harness feeds the traced life) |
| turn, ledge, hit on a shield, article against reflector / absorber | none | | | not covered |

## Villager (kind `murabito`) and Isabelle (kind `shizue`)

| special | scenarios | suite compares | open run | what is left |
|---|---|---|---|---|
| neutral, Pocket: a laser caught, taken out; nothing near | `sp_murabito_pocket`, `sp_shizue_pocket`, `_ground` | **whole 700 (was 319 with 380 ticks differing)**, each / whole 960 | 20 / 20 (z, whole-body status: windowed) / 0 | the weapon's z on the hand joint and a five-tick body status (ult.murabito.pocket-whole); only blaster bullets come out again |
| neutral, Pocket of a bouncing shot (Mario's fireball) | `sp_murabito_pocket_mario`, `sp_shizue_pocket_mario` | **whole 700, each** (Mario's fireball caught and taken out by the same code) | | the stored fireball is consumed, not taken out again (ult.murabito.pocket-other) |
| side, Lloid Rocket: shot, bounced, hits Fox, in the air (Villager) | `_art`, `_sidehit`, `_rocketdown`, `_air` | whole 960 / 800 / 800 / 1260 | 0 / 0 / 0 / 0 | nothing |
| side, Fishing Rod (Isabelle) | `sp_shizue_side_hit`, `_air`, `_ground` | to 326 of 700 / to 546 of 1260 / to 525 of 960 | 373 / 713 / 339 | the rod article and its line (items 486, 487; status 517 REEL asks the article's object id): not built |
| up, Balloon Trip | `_balloon`, `sp_shizue_up_hit`, `_uphit` | whole 900 / whole 700 (433 .. 445 windowed) / whole 700 | 0 / 12 / 0 | the fall cap of 433 .. 445 (one symmetric limit here) |
| down, Timber: planted, watered, chopped (Villager); Lloid (Isabelle's rocket is Villager's) | `_timber`, `_downhit`, `sp_shizue_down_hit` | to 460 of 800 / to 444 of 900 / whole 700 | 335 / 455 / 0 | the tree (260), stump (261) and the watering water (262, with a hitbox) after the sapling: not built |
| smashes (Slingshot, Fireworks, Bowling ball) | `_smash`, `hits_smash_shizue` | to 986 of 1260 / whole 800 | 2 / 0 | the Fireworks' hitbox at 997 (damage 13 against 10) |
| turn, ledge, hit on a shield | none | | | not covered |

## Shared blockers (report, not retuned)

The hit-stop first-tick energy step, two hit groups in one tick, jostle and run-brake pose families keep the same windows as before. New in this audit: **articles with their own model animation**
(R.O.B.'s Gyro, Villager's tree / water, Isabelle's rod line) are the three missing moves; each wants `load_wpaths` for the weapon's model and a status model like Pyra's sword (26b).

## What cost time (for the next audit)

(1) A scenario windowed to its first special is worth reading with `--open` before picking a move: the Pocket was windowed to 319 and its catch, pull, store and take-out were all missing; the
lifted lua (`tools/ultimate_lift.py status`, a capstone install into a scratch dir) read like source and named every C++ event the status asks for (the hash in `notify_event_msc_cmd`), so each
became one case of a small native. (2) The params in `$SM_CACHE_DIR/ultimate/fighters/<name>.json` held the numbers the fits had hunted (damage_mul 1.9, pocket_frame 15,
hop_add_speed 0.12 / 0.15): grep them before fitting. (3) The game's record of a tick is the sim's: a press visible in the article's act at world tick T is the game's record T.

## Wave 35e (2026-11-06): what moved

| fighter | verdict | what blocks it |
|---|---|---|
| Villager | **verified for Timber** (was partial) | Timber over whole scripts: plant, water (the drops), the sprout, the tree, the chop, the fall, the bound, the stump, a second tree (`sp_murabito_timber` 800, `_downhit` 900, `_chop` 1100, `_chopfox2` 1100 equal with no window but the seed's and the other models' being left out; `_chopfox` equal to 890, then a chop staled one use more in the game: ult.murabito.tree-stale). Open: a chop from the left (fallen_l), the lua's wood items, the hp end, the tree hitting its owner. The Pocket still takes only the blaster bullets out (other task). Lloid Rocket and Balloon Trip stay whole |
| Isabelle | partial | the Fishing Rod and its line (486 / 487) are **not built**; the data of this wave's recordings (`sp_shizue_rod_close`, `_far`) is in status_interpreter.md 51e and divergence ult.shizue.rod-open. Timber is Villager's alone (Isabelle's down special is the Lloid Rocket) |
| Duck Hunt | **verified** for the Wild Gunman in all its uses traced so far | the Gunman as a target (hp 5, dead for 240 records: `sp_duckhunt_gunhit3`), made in the air (`_gunair2`), his shot against a fighter behind him (`_gunshot`, `_gunhit2`) and against the can (`_gunkick`, the `_art` script re-recorded with him named) equal over whole scripts. Open: the other four kinds' hurt capsules, a hit that leaves him hit points, the can's hop for the other kinds, the owner's shot that also hurts Fox (ult.duckhunt.can-shot-damage) |

| special | scenarios | suite compares | open run | what is left |
|---|---|---|---|---|
| Villager down, Timber: plant, water, chop, fall | `sp_murabito_timber`, `_downhit`, `_chop`, `_chopfox2`, `_chopfox` | whole 800 / 900 / 1100 / 1100 / to 890 of 1100 | 0 / 0 / 0 / 0 / 204 (the staled chop) | ult.murabito.tree-stale |
| Duck Hunt down, Wild Gunman: kick on the can, in the air, as a target, the shot's facing | `sp_duckhunt_gunkick`, `_gunair2`, `_gunhit3`, `_gunshot`, `_gunhit2` | whole 960 / 800 / 700 / 800 / 700 | 0 | the other kinds' capsules (untraced) |
| Isabelle side, Fishing Rod | `sp_shizue_side_hit`, `_air`, `_ground`; `sp_shizue_rod_close`, `_far` (recorded specifications) | to 326 / 546 / 525 | 373 / 713 / 339 | the rod and its line |


## Wave 36a (2026-11-06): Isabelle's Fishing Rod in her hand, the miss, the swing

| fighter | verdict | what blocks it |
|---|---|---|
| Isabelle | **partial, nearer** (Pocket, Lloid Rocket, Balloon Trip's start, the rod cast and its miss are whole; the catch is not) | the hook's catch, the pull and the throw (claim ult.shizue.rod-catch: two samples, a rope with its own physics); the balloons' places (ult.shizue.balloon-trip) |

| special | scenarios | suite compares | open run | what is left |
|---|---|---|---|---|
| Isabelle side, Fishing Rod cast and miss (rod in hand, SHOOT, REEL for 115 ticks, HOOK, END) | `sp_shizue_rod_far` (now in the suite) | whole 800 | 0 (was 459 with the rod missing) | |
| Isabelle side, ground cast to Fox 33 away | `sp_shizue_side_hit` | to 349 of 700 | 350 (was 373): the catch at 350 | the hook's catch, pull, throw |
| Isabelle side in the air, then the landing | `sp_shizue_air` | to 991 of 1260 | 268 (was 713 for 546 onward): the up special's balloons from 992 | ult.shizue.balloon-trip |
| Isabelle side on the ground, Fox far | `sp_shizue_ground` | whole 960 (items ignored: the old recording lists none) | 0 (was 339 open) | |
| Isabelle side, Fox 12 away | `sp_shizue_rod_close` (specification, skipped) | | 340 | the catch (and the jostle area of the script's frames 22 .. 26) |
| Isabelle up, Balloon Trip: the swing article under her | `sp_shizue_air` 987 .. 1116 | in the compared range | 0 | |

Proposed `specials` level for data/fighters.toml: **partial** (unchanged): Pocket, Lloid Rocket, Balloon Trip start and the rod's cast and miss are whole; the rod's catch is not modelled.

## Wave 37a (2026-11-07): Isabelle's Fishing Rod catch (hook search, pull, throw), twelve new recordings

| fighter | verdict | what blocks it |
|---|---|---|
| Isabelle | **verified but the balloons' places, the close catches and the rope's creep** (was: partial) | (1) the balloons of Balloon Trip stay at the fighter (claim ult.shizue.balloon-places holds the tabulated places and the detach flight, not built); (2) the rod's catch is fitted, not the rope's physics: the places of the caught fighter in the 12 stopped records and the pull are within 1.8 units of the game's and windowed; (3) the two casts where she and Fox meet in the shared jostle (16.6 and 11.6 units, and the landing casts) are recorded specifications; (4) Timber as Villager's |

| special | scenarios | suite compares | open run | what is left |
|---|---|---|---|---|
| side, Fishing Rod, ground cast, catch at 47.9 / 42.0 / 36.0 / 33.1 / 27.2 / 24.2 / 21.2 / 18.3 units | `sp_shizue_rod_r312`, `_r316`, `_r320`, `sp_shizue_side_hit` (33.1), `_r326`, `_r328`, `_r330`, `_r332` | **whole 520** (side_hit whole 700); windows: the caught fighter's pos and vel.stop_no_stop from the tick after the catch to the throw, the THROWN clip's motion_end | 173 / 171 / 170 / 349 / 167 / 165 / 164 / 162 (was: no catch) | the rope: places within 1.8 units, creep of 1.3 .. 1.6 in the first records (ult.shizue.rod-pull) |
| side, hook search misses a fighter hanging on the ledge 18 below | `sp_shizue_rod_ledge484`, `_ledge496` | **whole 700 each, no window** | 0 / 0 | |
| side, Fox 72 away | `sp_shizue_rod_far`, `sp_shizue_ground` | whole 800 / 960 | 0 / 0 | |
| side, catch at 16.6 units; landing casts | `sp_shizue_rod_r334`, `_air314`, `_air322`, `_close` (specifications, skipped) | | 71 / 160 / 154 / - | the shared jostle gap: she or Fox is pushed 0.3 .. 9 units in the catch's records before the pull |
| up, Balloon Trip | `sp_shizue_air` (to 991), `sp_shizue_up_hit` | to 991 / whole 700 | 268 | the balloons' places and detach (ult.shizue.balloon-places) |

Recorded in one Eden batch of twelve scripts (the dash released 4 ticks apart from tick 312, side B four ticks after the release; two jump casts; two casts at Fox hanging on the left ledge). Proposed `specials` level for data/fighters.toml: **verified** with the exceptions above (Pocket, Lloid Rocket, Balloon Trip's start, the rod's cast, miss and catch at the distances from 18 to 48 units are whole; the balloons' places are open).

## Wave 38h (2026-11-07): Balloon Trip's balloons (Isabelle and Villager)

| Isabelle / Villager | scenario | suite compares | open differing ticks | note |
|---|---|---|---|---|
| up, Balloon Trip: the attached places, facing, ground flag, the detach and the 120-record flight | `sp_shizue_air` | to 1058 of 1260 (was 991) | **148** (was 268) | the balloons equal the game's to 1058; the rest is Isabelle's x (0.37 at 1059: the control energy's 0.01 on every other tick) and the sim's own random draws for the flight (the weapon's DETACH main draws four values of the game's stream); with the game's draws forced `items.vel` equals over all 120 records (claim ult.shizue.balloon-detach) |
| up, Balloon Trip (Villager) | `sp_murabito_uphit` / `_art` / `_air` / `_balloon` | balloons still dropped (kind 256) | - | the sim's balloons ride the `throw` joint to 0.01 in y; x follows the fighter's 0.01 drift; recompare once the control energy's x is solved |

Proposed `specials` for Isabelle: `verified` stays proposed (the rod catch is fitted, the balloons are the game's but the flight takes the sim's draws); the close catches (16.6 and 11.6 units: the shared jostle gap) and the landing casts stay recorded specifications; the throw's damage add rule stays a table (no key found: the sample steps do not follow the add).

## Wave 39h (2026-11-07): Balloon Trip's control hook, the balloons compared (Isabelle and Villager)

| Isabelle / Villager | scenario | suite compares | open differing ticks (`ultdiff --open`) | note |
|---|---|---|---|---|
| up, Balloon Trip: attached places, climb, detach, 120-record flight | `sp_shizue_air` | whole 1260 (balloon flight windowed from 1087) | **120** (was 148; all in the flight) | the control energy's hook (claim ult.murabito.balloon-decel): the x speed 0.01, 0, 0.01 with the stick at rest and the y limits 1.22 up / 1.2 down are the game's; the flight takes the sim's random draws (divergence ult.shizue.balloon-trip) |
| up, Balloon Trip (Villager, two balloons) | `sp_murabito_balloon` / `_uphit` / `_art` / `_air` | balloons (kind 256) **compared** whole but the flight (410 / 445 / 850 / 1085 on) | 240 / 120 / 110 / 120 (the flight alone) | kind 256 is no longer dropped; the attached places and the balloons' numbers equal over the climb |
| up, Balloon Trip start in the air | `sp_shizue_up_hit` | unchanged (items ignored) | 0 | the start's brake is the hook's decel (0.01), not air_brake_x |

Left as it was: the throw's power add (a table: the trace's positions of the thrown fighter give 10 at the last step and the sample values 0.00 .. 2.34 follow neither the last step nor the pull; the game's prev_pos_2d is not in the record), the close and landing rod casts (the shared jostle gap, sibling 55a), the detach flight's draws.

Proposed `specials` for Isabelle and Villager: unchanged (`verified` stays proposed for Isabelle).

## Wave 39b (2026-11-07): the Arm Rotor's end-hit stop and the point-blank Beam

`sp_robot_spin_hit` now equals the game over all 700 ticks with no window on vel.stop / vel.sum (the first stopped tick brakes the stop energy once more, claim ult.hit.stop-first-step), and `sp_robot_beam_near` over all 700 ticks (was 358) with windows only for the beam's z of 0.1 and the head box on the turning neck at 359 .. 380: the point-blank hit is one merged hit of 14.49 with the beam's reaction (claim ult.hit.same-tick-merge). The divergences ult.robot.armspin-end-stop and ult.robot.beam-merged-hit are removed.

## Wave 39m (2026-11-07, 55m): Balloon Trip's flight equals the game; the tread jump's landing tick

| Isabelle / Villager | scenario | suite compares | open differing ticks (`ultdiff --open`) | note |
|---|---|---|---|---|
| up, Balloon Trip: attached places, climb, detach, 120-record flight | `sp_shizue_air` | **whole 1260** (no flight window) | 120 -> **0** | the draws are the game's weapon stream (claim ult.rng.streams); the swing article follows the owner after his collide (a landing record) |
| up, Balloon Trip (Isabelle, start in the air) | `sp_shizue_up_hit` | whole 700 (`items.*` no longer ignored) | 0 | |
| up, Balloon Trip (Villager) | `sp_murabito_uphit` / `_balloon` / `_art` / `_air` | whole (the flight windows are gone) | 120 / 240 / 110 / 120 -> **0** | the let-go record shows the throw joint of the pose before the landing status (place and depth) |
| the throw's damage add (Isabelle's rod) | `sp_shizue_rod_r312` .. `_r332`, `sp_shizue_side_hit` | unchanged (a table) | - | measured: PostureModule pos at +0x30, prev_pos at +0x40 (end of the previous tick); the rule behind a is still open (claim ult.shizue.rod-throw notes) |
| tread jump: the victim lands in the tick of the stomp | `sp_tread_mario_air2` | whole 520 (un-skipped) | 131 -> **0** | claim ult.tread-jump.land-tick |

Proposed `specials` for Isabelle and Villager: `verified` for Balloon Trip (Isabelle's rod catch keeps the fitted throw add table; the close and landing casts stay recorded specifications of the shared jostle gap).

### Wave 40h (2026-11-07): Villager and Isabelle at a shield, in the air, with Fox's laser in the Pocket (status_interpreter.md 56h)

| special | scenario | suite compares | open differing ticks | note |
|---|---|---|---|---|
| Villager side, Lloid Rocket at a shield | `sp_murabito_rocket_shield` | **whole 700** | 0 (was 307: the rocket vanished, no contact event, the shield 0.6 too low) | ult.murabito.rocket-shield (the 0.5 of shield damage is a fit) |
| Villager side, Lloid Rocket in the air at Fox | `sp_murabito_rocket_airhit` | **whole 800** | 0 | |
| Villager neutral, Pocket with Fox's laser | `sp_murabito_pocket_laser` | whole 700, the windows of `sp_murabito_pocket` | 20 (the item's z, the intangible flags) | |
| Isabelle neutral, Pocket with Fox's laser | `sp_shizue_pocket_laser` | whole 700, the windows of `sp_shizue_pocket` | 20 | |
| Isabelle down, Lloid Rocket at a shield | `sp_shizue_down_shield` | **whole 700** | 0 | the rocket never meets the shield |
| Isabelle down, Lloid Rocket in the air (the failure) | `sp_shizue_down_air` | **whole 800** | 0 (was 449) | the failure falls at the stable speed at once (ult.kinetic.fall-from-uniq) |
| Isabelle side, Fishing Rod at a shield | `sp_shizue_rod_shield` | to 615 of 700 | 0 to 615 (was 348) | the hook does not catch a raised shield; the game reels 240 records after the cast (Fox away: 115), the sim not (ult.shizue.rod-shield) |

The throw's damage add stays a table: the gdb client sets write watchpoints only, so `set_power_add_status`'s inputs could not be read. Needed: a code breakpoint in `probes/switch/gdbwatch.py` (`Z0`) or an `--rdump` of the caught fighter's `pos` / `prev_pos` on every record of the throw (the add is SET each time the status calls it: the last call before the hit may be the one that counts, not the first).

Proposed `specials` for Isabelle: `verified` stays proposed (the rod catch table, the close and landing casts waiting for the jostle); Villager: `verified` (Pocket, Lloid Rocket on the ground, in the air and at a shield, Timber, Balloon Trip equal).

## Wave 41g (status_interpreter.md 57g): Isabelle's throw damage add, Villager's dair draw

| Isabelle / Villager | Scenario | Open differing ticks (`ultdiff --open`) | What was found |
|---|---|---|---|
| side, Fishing Rod throw: the damage add | `sp_shizue_rod_r312` .. `_r332`, `sp_shizue_side_hit` | unchanged (the table of nine samples stays) | solved by a code breakpoint (claim ult.shizue.rod-throw): the add is exactly the length of the caught fighter's last pull step, one step beyond the trace's last pull record (2.341562 in `_r320`); the sim's pull is the fitted places, so the table stays |
| side, rod close and landing casts | `sp_shizue_rod_r334`, `_close`, `_air314`, `_air322` | unchanged (recorded specifications) | the shared jostle gap; the push natives of 57a are not what they wait for |
| dair (the turnip count) | `sp_murabito_smash` | 2 (997 / 998: the dair's hitboxes 13 / 20 / 3.2 / 7.5 against 10 / 10 / 3 / 6.5) | the script picks by `INT_TURNIP_NUM`, drawn in ATTACK_AIR's first main from `sv_math.randf("fighter", 1)`: the game drew the third weight, the sim the second (the fighter stream is at another place in the sim) |
| Timber, Balloon Trip, Lloid Rocket, Pocket | the other `sp_murabito_*` / `sp_shizue_*` | 0 except the Pocket (20 / 20 / 1) and `_chopfox` (204, ult.murabito.tree-stale) | unchanged |

Proposed `specials`: Isabelle `verified` stays proposed (the rod's catch is fitted; the throw's add is now explained); Villager `verified` (the dair's draw is the shared stream).
