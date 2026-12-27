# Specials audit: Inkling, Wii Fit Trainer, Olimar and Mr. Game & Watch (wave 33f, 49f)

Method as `specials_audit_mewtwo_pichu.md`: every scenario of the four fighters was run with `ultdiff SCENARIO --open` (the suite's windows dropped); "open diff" is the number of ticks that differ
with no window, "suite" is what `tools/suite.sh` compares. Fighters in `data/fighters.toml` are `approximate` (Olimar `broken`); nothing in `data/` was edited. Eight new scripts were recorded in one Eden batch
(tables above). Claims: `ult.gamewatch.food-*`, `ult.gamewatch.entry-article`, `ult.article.kind-collision` (claims.toml); divergences: `ult.gamewatch.food-contact`, `ult.gamewatch.parachute-rescue`.

## Inkling (approximate)

| scenario | what | suite | open diff | what is left (and what a window hides) |
|---|---|---|---|---|
| sp_inkling_ink / _ink_hit / _ink_mid / _ink_long / _ink_wait | Splattershot (neutral B) held, taps, the ink on Fox wearing off | whole, `ink_spawns` lists the bullets' muzzle draws; hurtbox / hitlag_attacker ignored in the hit ones | 8 / 12 / 12 / 32 / 50 | only `items.*.hitboxes.*.pos_prev` of the first record of each bullet (the muzzle height is a random draw of the game's, ult.inkling.ink-spread) and, in _wait, one hit event at 1431 (ink wear: a bullet a tick late). Damage with ink (x1.0 .. 1.5), staleness and the bullet's flight equal |
| sp_inkling_ink_empty | the tank runs dry, Inkling charges, shoots again | whole except Fox's percent / place / events from 539 and 656 | 141 | two bullets hit a tick apart from the game's after the tank refills (the ink-contact rule, ult.inkling.ink-contact); the empty tank and the charge equal |
| sp_inkling_roller | Splat Roller (side B) into Fox | `--to-tick 403`, rollerink / splash positions and the roller's hitboxes 376-403 ignored | 424 | the roller's ink trail (kinds 392 / 393) is placed 1.6 units off in x from the first record (the wheel node, ult.inkling.roller-pose); from 404 the jostle against Fox (ult.inkling.roller-jostle: the push starts a tick late and 50% hard). The roller's own pos, speed, hit and damage equal to 403 |
| sp_inkling_splashbomb | Splat Bomb (down B), throw | held-bomb position ignored | 33 | the held bomb rides the hand's animation (ult.inkling.splatbomb-hold) and the splash ink item 0.7 off; the throw, fuse and explosion equal |
| sp_inkling_ground | the four ground specials in a row (Splattershot, Roller toward Fox, Bomb, Super Jump) | `--to-tick 852`, items / events ignored, Fox ignored from 772, jostle ignored | 234 | the same roller jostle (the push 564 starts a tick late: Inkling and Fox end 0.16 apart, and the Super Jump's launch at 772 then misses Fox where the game hits him: Fox's percent 19.9 against 9.0). Everything of Inkling's own is equal to 852 |
| sp_inkling_air (new) | the four specials in the air | skipped (specification) | 681 | the ink trail / roller item places (cosmetic, as sp_inkling_roller), the roller's hit stop on Inkling (hitlag_attacker 9 against 0 at 633) and the shared jostle; Splattershot, Bomb and Squid Roll in the air equal until the roller |
| sp_inkling_bomb_hit (new) | Splat Bomb thrown at Fox, twice | skipped | 230 | only the dash's squid article (kind 391, id 1, 341-366, a model-motion item) is missing and shifts the ids; the bomb's flight, fuse, explosion and the hit equal |
| sp_inkling_roller_air (new) | Roller in the air / on the ground away from Fox | skipped | 452 | the ink trail place 2 units off in y from 367 (air release), the stop on Inkling at 412, jostle; the roller's flight equal |

**Verdict Inkling: verified for Splattershot (flight, damage with ink, ink wear, staleness), the Splat Bomb and the Squid Roll's Inkling side; partial for the Roller** (the ink trail's place and the jostle). The ink amount and the refill (ult.inkling.ink-natives) equal in all ink scenarios.
Blockers in order: (1) the Roller's jostle against the target (shared jostle family: reported, not retuned); (2) the roller's ink trail place (cosmetic: no hitbox); (3) the held bomb's place (cosmetic).

## Wii Fit Trainer (approximate)

| scenario | what | suite | open diff | what is left |
|---|---|---|---|---|
| input_buffer_wiifit_1 | the input buffer | whole | 0 | equal |
| sp_wiifit_ground / _art | the four specials; the Header ball is struck | items ignored in ground; art windowed (hitlag_attacker 535, ball hit list 589-596) | 1 / 9 | one event field at 535 (the ball's hit is a damage event alone), the ball's hit list empties in the game at 589 (cause not found); Deep Breathing's rate equal (ult.wiifit.waza-rate) |
| sp_wiifit_aerial / _air | air attacks, the four specials in the air | jostle 364-366 / ball 608 | 3 / 2 | a jostle step; the ball past the stage edge is 0.02 low for one record |
| sp_wiifit_breath_hit | Deep Breathing with 60% damage | whole | 0 | equal (heals, the restore of the rate, ult.wiifit.waza-restore) |
| sp_wiifit_header_hit / _hoop_hit | Header into Fox; Super Hoop into Fox | whole | 0 / 0 | equal |
| sp_wiifit_header_up | Header after a hit, the ball above | hitlag_attacker, hit list 708-714 | 7 | the ball's hit list (same cause as _art 589) |
| sp_wiifit_header_air_a / _b / _c | Header in the air at three heights | to 378 / 442 / 391 | 421 / 3 / 408 | _a: the landing a record early (a float step at y 0.01); _b: the ball past the blast zone 0.03 off in y; _c: the ball meets the idle Fox a record before the game's (knife-edge) |
| sp_wiifit_sun_hold / _half / _air | Sun Salutation held, half charge, in the air | whole | 0 | equal (ult.wiifit.sun-ball, sun-shot) |
| sp_wiifit_sun_near / _sun_shot_air | the held ball beside Fox; the shot at Fox in the air | to 391 / 541 | 385 / 558 | the push of the held ball once Fox's idle pose differs; the shot meets Fox a record early |
| sp_wiifit_breath_air (new) | Deep Breathing and Super Hoop in the air | whole (new) | 0 | equal |

**Verdict Wii Fit: verified up to knife-edges.** Sun Salutation, Deep Breathing, Super Hoop and the ground and air Header equal; the open items are the ball's contact with an idle Fox one record early (header_air_c, sun_shot_air: a shared weapon-vs-hurtbox timing), the landing float step and the ball hit list. Nothing is a missing move.

## Olimar (data/fighters.toml: broken) -- updated by wave 34a (50a)

| scenario | what | suite | open diff before -> now | what is left |
|---|---|---|---|---|
| sp_pikmin_uphit | Hocotate Rocket into Fox | whole | 0 -> 0 | equal (ult.pikmin.rocket-*); the Pikmin items now compared |
| sp_pikmin_ground / _art | the four ground specials (Pluck at a full party, Throw, Order, Rocket) | whole (follow AI left out; Rocket start energy mask 761 .. 789) | 430 -> 0 | the throw, search, cling bites, Order flight and landing are the game's to the record |
| sp_pikmin_hit | a dash, Throw twice, Pluck between | whole (percent noise 828 ..) | 544 -> 0 | the yellow Pikmin's elec bite (stop 9 / 2), the shake-off at 380 records, the host's hit stop |
| sp_pikmin_air | the four specials in the air | whole | 662 -> 0 | equal |
| sp_pikmin_smash | forward smash (Pikmin hit 17.64), up / down smash, fair | whole (HI4 / LW4 / air records left out) | 918 -> 0 | the up / down smashes and the air attack send Pikmin the model does not (ult.pikmin.smash-open) |
| sp_pikmin_throw_away | Throw away from Fox twice, Pluck, third Throw, Order | whole (`--drop-item-kind 92`) | 140 -> 0 | now in the suite |

**Verdict Olimar: windowed, up from broken.** Pluck (and the entrance's three), the Throw with its flick, the search and cling, the bite's stop and timing, the Order and the forward smash equal the game to the record; the Pikmin's follow AI is a fit and its records are left out (ult.pikmin.follow-ai); not modelled: the up and down smashes' Pikmin, the air attack, the Chain, the winged / white / purple / blue Pikmin attacks.
Proposed `specials` level for data/fighters.toml (not edited here): `approximate` with a note that the grab and the up / down smashes are the Pikmin's and unmodelled.

## Mr. Game & Watch (approximate)

| scenario | what | suite | open diff before -> now | what is left |
|---|---|---|---|---|
| sp_gamewatch_ground | the four ground specials | `--to-tick 480`, items ignored | 54 | the Judge's panel is a draw of the game's (divergence ult.gamewatch.judge-panel) |
| sp_gamewatch_hit / _air / _judge | Judge (side B) and the rest after it | skipped | 51 / 289 / | the panel (a draw), so the hammer's motion and box differ from the Judge's start on |
| sp_gamewatch_fsmash | forward smash out of a dash | was skipped (377 differing) -> whole | 0 | **fixed by an earlier wave's input fix; now in the suite** |
| sp_gamewatch_chef | Chef (neutral B) twice at Fox | was skipped (423) -> to 582, items whole | 423 -> **0 of 583** | **fixed**: the food (ult.gamewatch.food-fly), the hit (food-hit), the entrance's article (entry-article) and the id family; the second food hits Fox a record late (divergence ult.gamewatch.food-contact) |
| sp_gamewatch_oil | Oil Panic absorbs two shots, spits | whole | 0 | equal (ult.absorber.oil-panic); the "spit" here is a plain B: the Chef (this is why the food showed) |
| sp_gamewatch_oil_walk | Oil Panic after a walk into Fox | to 475 | 402 | the walk's jostle / run brake (shared family); the thrown oil then misses |
| sp_gamewatch_uphit | Fire (up B) into Fox | items ignored, flat-box z 334-340 | 3 | the Rescue (kind 120) and the Parachute (121, whose place jumps with its model node) are not modelled (divergence ult.gamewatch.parachute-rescue: no hitbox, visual) |
| sp_gamewatch_chefrow (new) | five Chefs at Fox | whole (new) | 0 | **equal**: the five foods (kinds 3, 4, 3, 4, 3) and the hits |
| sp_gamewatch_oilspit (new) | Oil Panic absorbs Fox's jabs, spits (down B) | skipped | 402 | **missing**: the spit's articles (octopus and oil) and Fox's reaction from 398 |
| sp_gamewatch_fire_air (new) | Fire from the ground and in the air | skipped | 389 | the Rescue / Parachute items (visual); the fighter equal |

**Verdict G&W: partial.** Verified (whole script): Fire, Oil Panic's absorb, the forward smash, the Chef's food and its first hit; blockers in order: (1) the Judge's panel is a draw (the hammer's number cannot be replayed: accepted, ult.rng.judge-draws);
(2) Oil Panic's spit (the octopus and the oil) is not modelled; (3) the Rescue and the Parachute (visual); (4) the walk's jostle.


## Olimar: wave 35h (51h) -- the Pikmin compared for the first time

The "0 of N" of the table above (50a) were hollow: tracediff dropped the Pikmin articles (id >= 1000) and `ult_pikmin_diffx` of tools/suite.sh never ran (status_interpreter.md 51h). With them compared:

| scenario | open before -> now | verdict |
|---|---|---|
| sp_pikmin_ground | 0 -> 0 | whole (the old recording lists no articles) |
| sp_pikmin_uphit | 676 -> 606 | the winged Pikmin (52 / 53 / 54) are modelled; WING_IN's approach and the third Pikmin's let-go record differ |
| sp_pikmin_art | 836 -> 805 | Pluck, Throw, Order, Rocket equal; the cling's pos / box z (ult.pikmin.cling-pose), the wing approach, the hold's first two moves (follow AI) windowed |
| sp_pikmin_hit / _air / _throw_away | 776 / 1136 / 876 -> 767 / 1066 / 867 | the colours' damage (5/7, x 1.25 knockback growth) fixed; the cling against a flinching victim, the shake-off's landing, the Order's end and, in throw_away from 641, the full party differ |
| sp_pikmin_smash | 1136 -> 1127 | forward smash, up / down smash and air attack states now modelled |
| sp_pikmin_usmash_hit / _dsmash_hit / _dsmash_hit2 / _fair_hit / _dair_hit (new) | 756 -> 667 / 667 / 667 | the Pikmin's states, places, boxes, damage and Fox's hit equal but the follow AI's start place of the lerp and (air attacks) Olimar's own hit stop |
| sp_pikmin_grab_hit / _uthrow / _dthrow / _bthrow (new) | recorded | **not modelled**: the Chain (CATCH_START 33/57, CATCH_DASH 34/58, wait 38/60, pummel 61, cut 39, returns 37, throws 41 .. 44 / 62 .. 65) |

**Verdict Olimar: windowed (`approximate` stays; the proposed `specials` level is `approximate` with notes: the Chain, the neutral / back / up air, white and purple Pikmin and the queue's walk are the Pikmin's and unmodelled).** Blockers in order: (1) the Chain (the grab, pummels and four throws: the recordings are in); (2) the follow AI (every hold, smash and air attack begins at the queue's place); (3) the owner's hit stop on the air attack's hit; (4) the cling against a flinching victim; (5) white / purple Pikmin and the unrecorded aerials.


## Olimar: wave 36e (52e) -- the Chain

The blocker (1) of the table above is done: the Chain (CATCH_START .. THROW) runs from the Pikmin's states 33 .. 44 / 57 .. 65 (status_interpreter.md 52e; claims ult.pikmin.chain-*, ult.pikmin.attrs).

| scenario | suite | open diff before -> now | what is left |
|---|---|---|---|
| sp_pikmin_grab_hit | whole (items' places 337-338, 393-473, 474-520 left out; prev_state 502-522) | 756 -> 0 | the follow AI's start places, the followers' wobble and pummel flinch (ult.pikmin.chain-follow-wobble) |
| sp_pikmin_grab_uthrow (hold and cut) | whole | recorded -> 0 | |
| sp_pikmin_grab_dthrow / _bthrow / _fthrow / _uthrow2 | to 497, the thrown fighter's place, the Pikmin's places and speeds, the jostle, the DI event at the throw's hit and the up throw box's logged knockback (2%) left out | recorded -> 0 | the thrown fighter hangs on the Pikmin's node in the game (ult.pikmin.chain-thrown-place) |
| sp_pikmin_grab_miss (new) | whole (462-463 lerp velocity) | -> 0 | the CATCH_FAIL 35 states, 28 + 4 records |
| sp_pikmin_grab_dash (new) | whole (369-370 start, 483-500 wobble) | -> 0 | out of a run: CATCH_DASH 0x39, offsets 5 / 8 / 11, dash speeds 4.5 .. 3.4 |
| sp_pikmin_colors (new) | skipped (specification) | 472 | the Pluck after three Pikmin thrown away comes a record late; the blue flight box's attribute (normal, not water) is fixed |

**Verdict Olimar after 36e: windowed, up on 51h** -- the Chain (grab, pummels, the hold's time, cut and four throws) equals the game to the record for the fighters, the victim's percent, hit stops, events and the Pikmin's states; the Pikmin's places in the hold, flinch and throws and the thrown fighter's path are fitted tables or windowed. Proposed `specials` level for data/fighters.toml (not edited): `approximate` with notes: the follow AI, the up / down smash and air-attack owner stop, the Chain's thrown path, white / purple / unrecorded colours.


## Olimar: wave 37e (53e) -- the white and purple Pikmin, the thrown fighter on the Pikmin's node

| scenario | suite | open diff before -> now | what is left |
|---|---|---|---|
| sp_pikmin_colors | whole to 971, Fox out from 972 (was a skipped specification) | 472 (641 first) -> 0 to 971 | the purple flight hit sends Fox 0.9% harder in the game (83.975 against 83.214, ult.pikmin.purple-knockback); the white bite (4.7 x 1.26, stop 2 / 8), the white and purple flights, the Pluck, the purple box on the Hip node equal |
| sp_pikmin_grab_dthrow / _bthrow / _fthrow / _uthrow2 | whole (was to 497 with the thrown fighter's place, the Pikmin's places and speeds out) | 359 / 339 / 341 / 24 of the place windows -> 0 of 800 | the DI event at 476, the jostle 441 .. 497, uthrow2's logged knockback at 461 (2%), the two Pikmin behind the front one by state (ult.pikmin.chain-throw-followers) |
| sp_pikmin_throw_away | whole (was to 640) | 360 -> 0 of 1000 | |

Cause of the old windows: the thrown fighter hangs on the front Pikmin's `Throw` node of its model, which the sim did not read (the weapon's skeleton is model/r's, the clips motion/pikmin/c00); with the node and the clip's Trans travel the path is the game's (claims ult.pikmin.model-skeleton, chain-thrown-node, chain-root-motion). The weapon's scripts are per colour (ult.pikmin.colour-scripts).

**Verdict Olimar after 37e: windowed, up on 36e.** Equal to the game over the whole recording: Pluck, Throw (red, yellow, blue, white, purple flights, the white cling and bite), Order, Rocket, the Chain's grab, pummels, cut and all four throws including the thrown fighter's path and release. Still fitted or windowed: the queue's follow AI and the hold's followers (every record of the Pikmin in the queue states is left out by state), the two behind the front Pikmin in the throws, the smashes' and air attacks' box tables, the purple flight's knockback, the Chain in the air / on a shield / with another front colour. Proposed `specials` level for data/fighters.toml (not edited): `approximate` with notes: the follow AI, the unrecorded Chain cases and the purple knockback.


## Olimar: wave 38e (54e)

| scenario | suite | open diff before -> now | what is left |
|---|---|---|---|
| sp_pikmin_grab_dthrow / _bthrow / _fthrow / _uthrow2 | whole, the rear Pikmin's places compared (state windows 62 .. 65 dropped) | by-state windows -> 0 of 800 | the DI event 476 and the jostle 441 .. 497 |
| sp_pikmin_smash | whole, the forward smash's box compared | window -> 0 of 1260 | the up / down smash and air records |
| sp_pikmin_colors | whole to 1041, Fox included | Fox out from 972 -> 0 | percent float noise windowed |
| sp_pikmin_purple_hit (new) | whole | -> 0 of 1200 | |
| sp_pikmin_grab_shield (new) | whole with the other Chain scenarios' item windows | -> 0 of 800 | |
| sp_pikmin_grab_yfront / _bfront / _wfront / _vfront / _hopfox, sp_pikmin_follow_walk / _jump (new) | skipped (specifications) | recorded | ult.pikmin.chain-colour-front; the follow AI (ult.pikmin.follow-model) |

**Verdict Olimar after 38e: windowed.** The follow AI is measured (claim ult.pikmin.follow-model) but not built: it needs the troop manager's C++, so the queue-state windows stay; the purple knockback, the rear Pikmin of the throws and the forward smash box are exact. Proposed `specials` level for data/fighters.toml (not edited): `approximate` with notes: the follow AI, the Chain with a front Pikmin other than red or with fewer than three out, the air attack boxes.


## Olimar: wave 39e (55e)

| scenario | windows / what is compared | differing ticks | note |
|---|---|---|---|
| sp_pikmin_follow_walk, sp_pikmin_follow_jump (were skipped) | whole, the queue-state records (states 0 .. 2, 6 .. 13) left out | now in the suite (667 open before) | the front Pikmin's walk to 0.017 and the followers to 1e-3 over the straight cases; turn-around with the z swerve, the wait clips and hops are not modelled (ult.pikmin.follow-model) |
| sp_pikmin_grab_wfront (was skipped) | whole, the lerp's first two records and the prev_state of the cut's jump squat left out | 319 -> 0 of 1100 | the single white Pikmin: dash 3.0, box 3.5 |
| sp_pikmin_grab_bfront / _vfront / _yfront / _hopfox | specifications | 415 -> 53 / 310 / 863 -> 454 / 544 -> 263 | the dash speeds by colour and count (ult.pikmin.chain-dash-mul), the throw's colour (ult.pikmin.throw-variation) |
| sp_pikmin_usmash_hit / _dsmash_hit / _dsmash_hit2 / _fair_hit / _dair_hit | specifications | 268 / 270 / 269 / 251 / 429 | the follow AI no longer hides the places, what remains is not the queue: the lying victim's damage motion, the blue smash Pikmin's 0.8667, the air attack's owner stop and knockback sign |

**Verdict Olimar after 39e: windowed (`approximate` stays).** The queue now follows him (before it stood still), the Chain's dash, its pull and its throw damage are right for every colour recorded; the follow AI is still a fit (troop manager's C++ not lifted) and the queue-state windows stay. Proposed `specials` level for data/fighters.toml (not edited): `approximate` with notes: the follow AI's turns, hops and wait clips, the Chain with a yellow / blue / purple front (the cut length, the lerp's first record), the up / down smash and air attack Pikmin's records.


## Olimar: wave 40e (56e)

| scenario | before -> now (open differing ticks) | note |
|---|---|---|
| sp_pikmin_dsmash_hit | 268 -> 0 (percent's last digit windowed) | the blue Pikmin's smash hit is 0.8667 of the box (12.012); un-skipped |
| sp_pikmin_dair_hit | 429 -> 0 (percent digit, junk hitlag word windowed) | Olimar stops with the Pikmin's hit (ult.pikmin.air-owner-stop), the aerial's box is LR_POS (launch away from the Pikmin); un-skipped |
| sp_pikmin_grab_bfront | 53 -> 50 | the queue no longer sets out while he stands (ult.pikmin.follow-idle); left: the blue Pikmin's stop through the pummel and the throw (CATCH_CUT 60 records) |
| sp_pikmin_grab_yfront | 454 -> 454 (first tick 477 stays, error 0.2 -> hold breaks 2 records late) | the dash out of a turn starts the followers from rest |
| sp_pikmin_grab_vfront, _hopfox | 310 / 263 unchanged | TURN_WAIT / TURN root motion, the return after a miss |
| sp_pikmin_dsmash_hit2, fair_hit, usmash_hit | specifications | see divergence ult.pikmin.w40e-open |

The queue-state windows of `ult_pikmin_diffx` stay (dropping the ground window alone fails seven scenarios). The walk clip is 24 records (was 11), the first record of a queue state shows frame 0. **Verdict Olimar after 40e: windowed (`approximate` stays).** Proposed `specials` level: `approximate` with notes: the follow AI's turn root motion, the return after a miss, the wait clips; the blue front Pikmin's stop; the up smash on a lying victim.



## Olimar: wave 41c (57c)

| scenario | before -> now (open differing ticks, queue-state windows of ult_pikmin_diffx kept) | note |
|---|---|---|
| sp_pikmin_grab_bfront | 43 -> 0 of 1000 | a lone blue front Pikmin creeps through the owner's hit stop (ult.pikmin.chain-blue-stop); un-skipped |
| sp_pikmin_grab_yfront | 454 -> 452 (first tick 477 stays, 0.047 off) | followers aim 2.4286 records behind the one in front (ult.pikmin.follow-lead-lag); left: the new front's 0.068 settle after the throw, the hold of two Pikmin breaks 2 records late (595 in the game, 597), recordings sp_pikmin_grab_y2hold / _y2pum1 written |
| sp_pikmin_grab_vfront | 103 | the dash out of a turn (TURN_WAIT, TURN, 1.7 a record) measured, not built |
| sp_pikmin_grab_hopfox | 263 | the return after a miss measured (ramp 0.1, approach 0.175 of the distance, z swerve), not built; the yellow-led throw's first record (hitstun 0, anim rate 0, mask 736) differs for one record |

**Verdict Olimar after 41c: windowed (`approximate` stays).** Proposed `specials` level: `approximate` with notes: the follow AI's turn, return and entrance walk (the z swerve), the wait clips, the new front Pikmin's settle after a throw, the two-Pikmin hold's length.

## Olimar: wave 42h (58h)

One Eden batch (4 scripts, 128 s, headless, queued behind other agents for about 40 minutes; the first attempt was refused for a running instance). Differing ticks, windows as the suite has them:

| scenario | before | after | what is left |
|---|---|---|---|
| sp_pikmin_grab_y2hold (new, 0 pummels) | no trace | **0** (in the suite) | windows: the new front's 0.047 at 477 and the held second Pikmin's swing 534 .. 595 (ult.pikmin.w42h-open); the hold breaks at the game's tick |
| sp_pikmin_grab_y2pum1 (new, 1 pummel) | no trace | **0** (in the suite) | the same two windows; the hold's length with one pummel equals the game, so the 2-record error of sp_pikmin_grab_yfront comes with two or more pummels |
| sp_pikmin_grab_b2front (new) | no trace | 101 skipped | the blue front with another Pikmin out creeps through the owner's hit stop as the lone one does (no difference in the Chain); what differs is the plucked rear Pikmin's place (game 50.6, sim 31.0) |
| sp_pikmin_follow_dashturn (new) | no trace | 479 skipped | the script sends Olimar off the stage (x 110): AIR_FOLLOW (8) behind him in the game; a clean dash-turn-dash on the stage needs a shorter script |
| sp_pikmin_grab_vfront | 103 | 103 | the catch sphere fit was re-measured, see claim ult.pikmin.chain-box and the divergence; the dash out of a turn is windowed by the game's state |
| sp_pikmin_grab_hopfox | 263 | 266 | unchanged (the entrance walk, the first record of the throw, the return) |
| sp_murabito_smash | 2 | 2 | the dair's turnip draw (divergence ult.murabito.dair-turnip-draw: the fighter stream's call sites listed) |

The front Pikmin that follows a thrown one moves +0.032 and +0.0358 at the records the owner's throw clip ends (y2hold 357 / 358) with nobody near it; the same kind of slow drift of waiting Pikmin appears while Olimar holds one (sp_pikmin_art 349 .. 360: +0.14 a record falling to 0.055), so these are the troop manager's slot shifts, not built.

**Verdict Olimar after 42h: windowed (`approximate` stays).** No sim change in this wave.
