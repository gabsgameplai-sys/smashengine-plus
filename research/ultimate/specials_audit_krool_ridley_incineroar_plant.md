# Ultimate: the specials of K. Rool, Ridley, Incineroar and Piranha Plant, audited (wave 33, task 49g)

Audit of 2026-11-05 in the model of `specials_audit_bowser.md`. Every scenario of the four fighters was run with `tools/ult/ultdiff` as the suite runs it
(its windows) and with `--open` (the windows removed except `--ignore hurtboxes.*`, which every `sp_*` scenario carries). "Before" is the state at the
start of 49g, "after" the state after it. Columns: **suite compares** (`whole N` = no window, `to T of N` = `--to-tick`), **open run** (differing ticks of
the whole recording, then the first differing field), **what the windows hide / verdict**. Verdict rule: `verified` = every special over a whole script
with pose-family windows only. K. Rool, Incineroar and Plant had their specials marked `approximate` in data/fighters.toml (not edited: data/ is read only).

Eden: twelve new scripts (below) were queued in one headless batch (see "New scenarios"); the audit tables list only what was compared.

## Verdicts

| fighter | proposed | verdict | what blocks it (ranked, worst first) |
|---|---|---|---|
| K. Rool | partial (wave 34d: Crownerang verified on the ground) | partial | (1) [34d: DONE] Crownerang (side special): the article is made, its hitbox rides the crown model's `rot` joint (78 ticks out to -119.7 and back), hits Fox for 11.34 and 8.82 and K. Rool catches it (487): `sp_krool_s_hit2` 395 -> 9 open ticks, `_art2` / `_away2` whole in the suite (ult.krool.crown); the air throw is not recorded; (2) the Propellerpack article (0x1A0, a 6-size box) is not made, the fighter's own boxes carry the hit (`sp_krool_hi_hit` whole 900 with a 10-tick `prev_state` window); (3) the air Blunderbuss started in the air and landing on its 11th frame: [34d: the ball is made within 4e-4 of the game's] but still hits Fox a tick early (`sp_krool_air` compared to 438 of 1260, the three air specials after it hidden): ult.krool.air-ball-spawn, the hurtbox-pose family; (4) the ground Blunderbuss ball's hit at 411 of `sp_krool_ground` logs a different event set (`damage` x3 in the game, `hit` in the sim; items ignored). Belly Armor (`sp_krool_lw_hit` whole 800, `_lw_ctr` [34d: whole 800, hitstun digits windowed]), the tapped / held Blunderbuss (`_n_hit`, `_n_hold`, `_n_airhit` whole) and the Propellerpack's flight (`_hi_hit`, `_s_up` whole) are verified |
| Ridley | partial | partial | (1) Skewer's second stage (the throw: STABBED_DAMAGE 372 with a hit stop of 24 and its `damage` event, 415 of `sp_ridley_dwnhit`) is open, and the air Skewer's shaft hit gives the attacker a stop (8) the game does not (`sp_ridley_airdwn` to 407); (2) Space Pirate Rush: Fox's place on the claw (the constraint's translate offset, ridley_dragged_offset, the CatchedRidley lerp), his motion creeping through the stop, and the first stop-energy step of the hit stop are windowed; the air Rush of `sp_ridley_air` (620) catches Fox 32 units away where the game's rush whiffs (FAILURE 484 at 624), which hides the three air specials after it; (3) [34d: DONE] a held Plasma Breath hits for 7.142 (max_attack_mul over the charge count 27 of 26, ult.ridley.breath-charge); `sp_ridley_nhold` is compared to 427 (the fireball of 428 hits a tick late: Fox's hitstun pose); (4) Fox's KO falls a tick early after the Rush (the flight is 0.45 / 2.4 off from the release) |
| Incineroar | partial | partial | (1) Alolan Whip that catches (side special, `sp_gaogaen_side_hit`, `_side_follow`, `_shield`, and the air one in `sp_gaogaen_air`): the victim's SWING_GAOGAEN family (374 CATCHED, 375 THROWN, 376 ATTACH_ROPE, 377 RETURN, 380 FAILURE) with the rope article (GENERATE_ARTICLE_ROPE, SWING_THROWN_FIGHTER 0x50000000) and the holder's SPECIAL_S_THROW 481 loop are not modelled: ult.gaogaen.whip-catch-open (all three compare to 362 of 700); (2) Cross Chop's hit on Fox (`sp_gaogaen_uphit` compares to 403 of 700, Fox's gravity in the flight differs from 374); (3) the air specials after the first Lariat of `sp_gaogaen_air` (compared to 595 of 1260) and the Lariat's end (`_ground` 804 of 960). Revenge (`_counter`, `_ctr_ftilt` whole), the ground and air Darkest Lariat (`_hit` whole, `_lariat_air` whole) are verified |
| Piranha Plant | verified (partial for the jostle) | verified | Ptooie (tapped / held / the ball, `sp_packun_art`, `_hold`, `_hit` whole), Poison Breath (`_hit` whole), the stalk's reach (`_uphit` to 409) and the air specials (`_air` whole 1260) equal; open: the second jostle push of the dash into Fox (`_ptooie` whole 700 under a divergence), the stalk's weak-pair hit pick (`_uphit` from 410), the Prowler's first air fall tick and landing (`_air`, 25 ticks) |

## Special by scenario

### K. Rool (`krool`)

| special | scenario | suite compares | open run: differing ticks, first field | what the windows hide / verdict |
|---|---|---|---|---|
| Blunderbuss, ground, tapped | `sp_krool_n_hit` | whole 700 | 0 | verified |
| Blunderbuss, tapped in the air | `sp_krool_n_airhit` | whole 800 (the ball's `pos_prev` of its first record) | 1 | verified |
| Blunderbuss, held and released | `sp_krool_n_hold` | whole 900 (two `pos_prev` records of the ball's spawn) | 2 | verified |
| Blunderbuss, air, landing during the shot | `sp_krool_air` | to 438 of 1260 (items ignored) | 821, 439 (the ball hits Fox a tick early, every later hit one tick off) | hides the air Crownerang, Belly Armor and Propellerpack: partial (ult.krool.air-ball-spawn) |
| Blunderbuss ball, ground, with the other three | `sp_krool_ground`, `_art`, `_away` | to 410 / 529 / 585 of 960 | 431 (411: the ball's hit events), 431 (530: Fox 27.72 % against 16.38, the Crownerang's hit), 156 (586: K. Rool's SPECIAL_S_CATCH 487 of the returning crown) | hides Crownerang, Belly Armor, Propellerpack after the first ball hit: Crownerang open |
| Crownerang (side), thrown next to Fox | `sp_krool_s_hit`, `sp_krool_s_hit2` | to 412 (old, crown dropped) / whole 800 (Fox's slide 405 .. 412 windowed) | 395 -> 10 / 9 (the slide, the garbage hitlag_attacker, one pos_prev record) | 34d: verified (ult.krool.crown, ult.krool.crown-stale) |
| Crownerang up / forward | `sp_krool_s_up` | whole 800 (10-tick `prev_state` window) | 10 | the crown is an item the old recording does not list: whole equal because no hit lands; the new `_s_up2` records it (skipped) |
| Crownerang in the air | `sp_krool_airhit` | to 408 of 1000 (old trace, crown dropped) | 591 -> 2 | modelled with the ground's spawn place; the air throw is not re-recorded |
| Crownerang named recordings | `sp_krool_s_hit2`, `_s_up2`, `_art2`, `_away2` | skipped | - | recorded specifications of the crown (0x1A1) and the pack (0x1A0) |
| Propellerpack (up), steered at Fox | `sp_krool_hi_hit` | whole 900 | 10 (`prev_state` 385 .. 394) | verified; the article (0x1A0) is not made (the fighter's boxes carry it) |
| Belly Armor, nobody hitting it | `sp_krool_lw_hit` | whole 800 | 0 | verified |
| Belly Armor hit by Fox's jab | `sp_krool_lw_ctr` | whole 800 (hitstun 446 .. 477 windowed) | 339 -> 32 (the hitstun's 5th digit) | 34d: the strike ends on the game's tick (ult.krool.belly-end): verified |
| Blunderbuss / Crownerang on a shield, Propellerpack in the air at Fox | new `sp_krool_n_shield`, `_s_shield`, `_hi_airhit` | recorded in the 49g batch | see "New scenarios" | |

### Ridley (`ridley`)

| special | scenario | suite compares (before -> after) | open run: ticks before -> after, first field | what the windows hide / verdict |
|---|---|---|---|---|
| Plasma Breath, tapped | `sp_ridley_nhit` | whole 700 | 0 | verified |
| Plasma Breath, held 90 ticks | `sp_ridley_nhold` | to 419 -> **to 427** of 800 | 380 -> 372 (428: the fireball made in Fox's hitstun hits in its own record in the game) | 34d: the charge scaling is in (ult.ridley.breath-charge); the first hit equal |
| Plasma Breath articles, walking / away | `sp_ridley_art`, `_away` | to 649 / 545 of 960 | 310 / 51 | the up special's end (art) and the revived Fox's hit at 910 (away): pass |
| Space Pirate Rush, ground | `sp_ridley_hit` | to 385 of 700 -> **to 550** (Ridley whole, Fox's place windowed 386 .. 424) | 314 -> 269 (p1.pos, then the hit-stop energy step) | the catch (hit stop 5, the clip's -0.5 folded into the stop energy), the victim's CATCHED -> DRAGGED events, the drag's hit stops (3 / 0), the cliff throw and the KO are equal in states, events and damage; hides Fox's place and the rest after 550: partial (ult.ridley.rush) |
| Space Pirate Rush, air, hit | `sp_ridley_airhit` | to 392 -> **to 566** | 307 -> 256 | as the ground one, 15 ticks later; the approach's air-over-ground jostle windowed: partial |
| Space Pirate Rush, air, whiffing in the game | `sp_ridley_air` | to 619 of 1260 | 640 (620: the sim catches Fox 32 units away, the game's rush ends in FAILURE 484 at 624) | hides Skewer and Wing Dash in the air: open |
| Skewer, ground | `sp_ridley_dwnhit` | to 393 of 700 -> **to 414** | 306 (the 372 transition at 415) | the impale (Fox 371, 56.7 %, Ridley hit stop 4 then SPECIAL_LW_FINISH at 395, a bare no-reaction `hit` event) is equal; the throw's STABBED_DAMAGE and Fox's place on the spear are open (ult.ridley.skewer-catch) |
| Skewer, air | `sp_ridley_airdwn` | to 407 of 700 | 292 (408: the attacker's hit stop 8 against 0, the tip boxes clear) | the shaft hit: open |
| Wing Dash, ground / toward Fox / air | `sp_ridley_uphit`, `_uptoward`, `_airup` | whole 700 (one `ground` record at 373 windowed in the two ground ones) | 1 / 1 / 0 | verified |
| The four ground specials | `sp_ridley_ground` | skipped (the `_art` / `_away` recordings cover it) | - | |
| Rush at a shield, Plasma Breath in the air at Fox | new `sp_ridley_s_shield`, `_air_nhit` | recorded in the 49g batch | see "New scenarios" | |

### Incineroar (`gaogaen`)

| special | scenario | suite compares | open run: ticks, first field | what the windows hide / verdict |
|---|---|---|---|---|
| Darkest Lariat, ground, held 60, hits Fox | `sp_gaogaen_hit` | whole 700 | 1 (`vel.stop` 376: the hit-stop energy step) | verified |
| Darkest Lariat in the air | `sp_gaogaen_lariat_air` | whole 800 | 0 | verified |
| Revenge hit by a jab / a forward tilt | `sp_gaogaen_counter`, `_ctr_ftilt` | whole 800 / 700 | 0 / 0 | verified |
| Cross Chop (up) hit on Fox | `sp_gaogaen_uphit` | to 403 of 700 | 327 (349: one motion record, 374: Fox's y 5.22 against 5.02 and his gravity in the flight -0.179 against -0.385) | the flight after the hit: open |
| Alolan Whip catching Fox | `sp_gaogaen_side_hit`, `_side_follow` | to 362 of 700 | 337 (363: Fox 28 / 30 in the shield-less recordings, 481 / 374 from 366) | the whole catch: open (ult.gaogaen.whip-catch-open) |
| Alolan Whip at a shield | `sp_gaogaen_shield` | to 362 of 700 | 337 | as above |
| The four ground specials | `sp_gaogaen_ground` | to 803 of 960 | 156 (804: Fox's damage_no_stop slide of the Lariat's end) | partial |
| The four specials in the air | `sp_gaogaen_air` | to 595 of 1260 | 474 (596: the air Lariat's stop) | hides Whip, Cross Chop, Revenge in the air: partial |
| Lariat at a shield, Cross Chop and Whip in the air at Fox | new `sp_gaogaen_lariat_shield`, `_hi_airhit`, `_s_airhit` | recorded in the 49g batch | see "New scenarios" | |

### Piranha Plant (`packun`)

| special | scenario | suite compares | open run: ticks, first field | what the windows hide / verdict |
|---|---|---|---|---|
| Ptooie, the ball, the other three on the ground | `sp_packun_art` | whole 960 | 0 | verified |
| Ptooie three ways (tap, second press, held) | `sp_packun_hold` | whole 1000 | 0 | verified |
| Poison Breath next to Fox | `sp_packun_hit` | whole 700 | 0 | verified |
| Ptooie tapped next to Fox, out of a dash | `sp_packun_ptooie` | whole 700 (`vel.jostle`, `pos` windows) | 306 (the second jostle push a tick later and smaller, ult.packun.jostle-blend) | jostle family: verified |
| Long-Stem Strike on Fox | `sp_packun_uphit` | to 409 of 700 | 293 (388: stalk hitbox z, 410: the pull hit's hitbox / hurtbox pair, ult.packun.stalk-weak-pair) | the multi-hit pull: partial |
| Four air specials | `sp_packun_air` | whole 1260 (Prowler fall windowed 767 .. 791) | 25 (767: the first fall tick of the Prowler, then the landing, ult.packun.air-lw-landing) | accepted-difference family: verified |
| The four ground specials | `sp_packun_ground` | skipped | - | `_art` covers it |
| Prowler on Fox, Prowler and Long-Stem Strike in the air at Fox, Poison Breath at a shield | new `sp_packun_lw_hit`, `_lw_airhit`, `_hi_airhit`, `_s_shield` | recorded in the 49g batch | see "New scenarios" | |

## Fixes of wave 33g (claims in claims.toml, section 49g of status_interpreter.md)

* Space Pirate Rush runs the whole move: the ridley lua needed natives `FighterRidleyLinkEventMotion::new_l2c_table`, `CameraModule::set_camera_range_offset`,
  `LinkModule::get_parent_status_kind`, `ControlModule::end_clatter`, and Link.is for the victim; the catch stops Ridley 5 ticks and folds the clip's first
  motion speed into the stop energy (-3.384 = (-3.73 - 0.5) x 0.8); the CATCH loop's link event sends the victim CATCHED -> DRAGGED_RIDLEY; the drag
  statuses' events change the victim's motion to `ridley_dragged` / `ridley_dragged_cliff`; the cliff's THROW flag throws the victim; the drag's boxes
  carry the script's no-hitlag flag yet both fighters stop by the hit's own multiplier (3 ticks on the first hit, 0 on the second).
* Skewer's tip boxes impale (STABBED_RIDLEY, a bare no-reaction `hit` event, SPECIAL_LW_FINISH a tick later).

### Wave 35 (51f): Incineroar's Alolan Whip and Cross Chop
Alolan Whip (`sp_gaogaen_side_hit`, `_side_follow`, `_shield`; open before: 337 differing ticks, first 363): the catch is now the game's. The table of special catches has the pair (SWING_GAOGAEN_CATCHED 374 / SPECIAL_S_THROW 481), the victim runs the lifted statuses, LinkModule::is_link answers true, generate_rope is a no-op, the victim hangs from the `throw` node at the fitted offset (claim ult.gaogaen.whip-catch-model): both fighters' states, motions and frames equal the game's from 366 to 386 and Fox's y equals (-0.989). Open (ult.gaogaen.whip-flow): the rope's swing. The holder's loop waits for the flags 0x2100000F .. 0x21000011 which the game's native code raises with the rope (no item is traced), so Fox stays in CATCHED from 386 (the game: THROWN 389, ATTACH_ROPE 391 at x +9.4, RETURN 404, FAILURE 416, DAMAGE_AIR 428), the holder's lunge is 3.0 further than the game's (the game's jostle shoves him back 1.85 at 366), Fox's z -0.1 and the grab hit's initial damage energy (-1.2968, 0 against the sim's -1.2796, -0.2256) differ. The suites keep their window to 362 (no tick of the swing is compared); a recording of the rope with the flags (a `--wlog` on WorkModule::on_flag of the holder, then the rope article named in items.rs) is what the swing needs. Cross Chop (`sp_gaogaen_uphit`, to 403 compared, 327 open ticks): the game keeps the damage_fly_top gravity (0.067872 x the balloon factor) through the tick the reaction count falls under 30; the sim leaves the cone there (the rule fitted on Bayonetta's kick, sp_bayonetta_abha / abhb, ult.hit.speed-up-end-gravity); the two hits have the same flags in the sim (fixed, no set knockback, speed-up 1.2 against 1.9) so no key separating them was found: a narrower key (speed-up magnitude, hitbox attribute) needs the game's gravity code; not changed. Proposed `specials` level: Incineroar unchanged ("partial").

### Wave 36 (52b): Incineroar's Alolan Whip with its rope, Cross Chop's flight

Nine new recordings with the rope named in the probe (`sp_gaogaen_whip_rope`, `_follow`, `_shield`, `_air`, `_la`, `_lb`, `_lc`, `_ld`, `_le`; items kept in the comparison). Verdict rows (suite windows in tools/suite.sh, claims ult.gaogaen.rope-*, whip-jostle, uphit-gravity):

| special | scenario | suite compares | open run (differing ticks, first field) | what the windows hide / verdict |
|---|---|---|---|---|
| Alolan Whip that catches, no input (the rope, THROWN, ATTACH_ROPE, RETURN, FAILURE, the launch) | `sp_gaogaen_whip_rope`, `_follow`, `_le` | to 431 of 700 (from 362 of 700) | 288 (363: the lash's slide; 432: the landing from the launch a record late) | the lash 363 .. 377, the jostle value at 366, the held fighter's motion_end / ground 416 .. 424, its anim_frame / facing after the launch: **swing verified** |
| Shoulder (the button before the lariat area), either button | `sp_gaogaen_whip_la`, `_lb`, `_lc` | to 416 | - | the holder's SHOULDER at 410 equals; the victim's 379 / launch use fitted counts (ult.gaogaen.rope-swing, open) |
| Lariat (the button in the area) | `sp_gaogaen_whip_ld` | to 413 | - | the holder's LARIAT at 414 equals (not compared: the motion rate 1.8 against 2); the victim open |
| Whip in the air / at a shield | `sp_gaogaen_whip_air`, `_shield` | skipped | - | recorded specifications (air catch reach two records early; the shield's hit chain, window 362 of `sp_gaogaen_shield`) |
| Cross Chop (up) hit on Fox | `sp_gaogaen_uphit` | to 405 (was 403) | 295 (from 406: a second hit of the move) | the flight equal; the cone's end at record 10 for a weak speed-up (ult.gaogaen.uphit-gravity) |

Proposed `specials` for Incineroar: `partial` unchanged (Lariat / Revenge / Cross Chop / Whip without input verified; Whip's Shoulder and Lariat follow-up victims and the air / shield Whip open).

### Wave 37b (2026-11-07): Incineroar's Alolan Whip follow-ups by the box test (status_interpreter.md 53b)

The Shoulder and Lariat victims are taken by the holder's own script box (claims ult.gaogaen.follow-hit, -follow-hang, -follow-release, -lariat-rate); the fitted tick counts (7 / 5 records, ABS hit at 19 / 35) are gone. Six new recordings in one Eden batch.

| special | scenario | suite compares | open run (differing ticks) | what the windows hide / verdict |
|---|---|---|---|---|
| Whip, Shoulder (either button, early or late press) | `sp_gaogaen_whip_la`, `_lb`, `_lc` | 561 of 700 (to 560) | 51 | the lash 363 .. 377, the clip's `motion_end`, its 0.8 first step, a hitstun float: **verified** (the holder's end statuses equal) |
| Whip, Lariat A at 410 / 411 / 413 (rates 1.2 / 1.4 / 1.8) | `sp_gaogaen_whip_l410`, `_l411`, `_ld` | 561 of 700 | 36 | the lash, `motion_end`, the two damage events (knockback 101.72 / throw preview): **verified** except the events (divergence ult.gaogaen.lariat-events) |
| Whip, Lariat A at 412 | `sp_gaogaen_whip_l412` | skipped | 143 | one ulp of the rate (divergence ult.gaogaen.lariat-rate-ulp): recorded specification |
| Whip that whiffs | `sp_gaogaen_whip_wh` | whole 700 | **0** | **verified** |
| Whip, Fox mashing buttons and stick | `sp_gaogaen_whip_mash` | to 431 | 288 (the FAILURE family) | the swing cannot be mashed out of (the game's Fox states are the rope run's); the rope runs' windows |
| Whip, Fox that jumped first | `sp_gaogaen_whip_afox` | to 431 | 288 | Fox landed before the catch: the ground catch again |
| Whip in the air / at a shield | `sp_gaogaen_whip_air`, `_shield` | to 399 / to 362 | 300 / 337 | air catch 2 records late in the game (shared reach gap), shield contact a record late: open |

Not recorded: the Whip at a wall or an edge (Final Destination has no wall; the edge needs a long walk of both fighters). Proposed `specials` for Incineroar: `partial` unchanged until FAILURE's hang place (the rope runs' windows, the landing a record late after 432) and the air / shield rows are solved; the follow-ups, whiff and mash are verified.

### Wave 38h (2026-11-07): Incineroar's Whip FAILURE, the air Whip (status_interpreter.md 54h)

| move | scenario | suite compares | open differing ticks (`ultdiff --open`, 700) | what the window hides |
|---|---|---|---|---|
| Whip, FAILURE (hang, release, landing) | `sp_gaogaen_whip_rope`, `_follow`, `_le`, `_mash`, `_afox` | to 560 of 700 (was 431) | **15** (was 288) | the pre-hit lash 363 .. 377 (vel.damage x 1.2968 against 1.2796 and the sim's y, the hit flag a record early, the jostle 1.8533 against 1.8855), Fox's anim_frame 0.78135 against 1 for the four ticks after the stop, Fox's place at 425 (the node swings: 1.3), Fox's laser in `_mash` 0.11 right from 468 |
| Whip in the air (the catch) | `sp_gaogaen_whip_air` | to 450 of 700 (was 399) | 249 (was 300); first open tick 451 | the catch is the game's 402 now; RETURN's first record (439) moves Fox 0.6 where the game keeps the hang's x, which brings the failure area a record early at 451 |
| Whip at a shield | `sp_gaogaen_whip_shield` | to 362 | 337 | the lash meets the shield bubble a record earlier than the game's (363 against 364): open, not retuned |
| Lariat's two damage events | `sp_gaogaen_whip_ld`, `_l410`, `_l411` | events windowed | - | divergence ult.gaogaen.lariat-events: the game's knockback 101.72 (the formula with the held fighter's percent gives 110.02 in the sim); the second event is the ABS throw data's preview; no flow depends on either |

Proposed `specials` for Incineroar: `partial` -> **`verified`** is not claimed: the Whip's pre-hit lash and the shield contact are a record off, and the Lariat's events are divergences; Revenge, Cross Chop, the Lariat and the Whip's swing, follow-ups, FAILURE and landing are verified.

### Wave 39h (2026-11-07): Incineroar's Whip compared whole (status_interpreter.md 55h)

| move | scenario | suite compares | open differing ticks (`ultdiff --open`, 700) | what the window hides |
|---|---|---|---|---|
| Whip, FAILURE (hang, release, landing) | `sp_gaogaen_whip_rope`, `_follow`, `_le`, `_afox` | **whole 700** | **0** (was 15) | nothing |
| Whip, Fox mashing | `sp_gaogaen_whip_mash` | whole 700 but Fox's pad 418-425 | 4 (the pad of the held fighter reads 0 in the game) | the held fighter's stick and buttons |
| Whip at a shield | `sp_gaogaen_whip_shield` | **whole 700** (was to 362) | **0** (was 337) | nothing |
| Whip in the air | `sp_gaogaen_whip_air` | whole 700 but 461 | 1 (was 249) | Fox's place at the release, 1.2 in x |
| Whip, Shoulder | `sp_gaogaen_whip_la`, `_lb`, `_lc` | whole 700 but `hitstun` 435-470 | 34 (one float step: 35.443703 against 35.443707) | the knock-back float of the hitstun count |
| Whip, Lariat (A at 410 / 411 / 413) | `sp_gaogaen_whip_ld`, `_l410`, `_l411` | whole 700 but `events.*` 418-420, one record of vel at 446, the facing at 455 | 4 / 2 / 2 | the Lariat's two logged events (divergence ult.gaogaen.lariat-events: formula found, log not built), the rate ulp |
| Whip that whiffs | `sp_gaogaen_whip_wh` | whole 700 | 0 | nothing |
| Whip's old catch recordings | `sp_gaogaen_side_hit`, `_side_follow`, `_shield` | **whole 700** (was to 362; the rope, kind 442, is left out of both sides: they were recorded before the probe named it) | 0 | the rope article |

Proposed `specials` for Incineroar: `partial` -> **`verified`** is proposed: Revenge, Cross Chop, the Lariat and the whole Whip (lash, shield, catch, swing, FAILURE and landing, Shoulder, Lariat victim) equal their recordings; the open items are log-only (the Lariat's two events), one float step, the air run's landing at one record and the air Whip's catch reach, which is a rule of the box's kind now.


### Wave 40h (2026-11-07): Incineroar's Lariat log, the air Cross Chop and Whip (status_interpreter.md 56h)

| move | scenario | suite compares | open differing ticks | what the window hides |
|---|---|---|---|---|
| Whip, Lariat (A at 411 / 410) | `sp_gaogaen_whip_l410`, `_l411` | **whole 700, no window** | 0 (was 2) | nothing |
| Whip, Lariat (A at 413) | `sp_gaogaen_whip_ld` | whole 700 but 446 (vel) and 455 (facing, a hitbox) | 2 (was 4) | the holder's first motion step out of the stop (ult.gaogaen.lariat-rate-ulp) |
| Whip, Lariat (A at 412) | `sp_gaogaen_whip_l412` | skipped specification | 282 | the rate's ulp: 1.5999999 against 1.6 |
| Cross Chop in the air next to Fox | `sp_gaogaen_hi_airhit` | un-skipped; whole 700 but 423 .. 440 (vel, ground, jumps, situation, hitboxes) and 376 | 18 (was 279: the fighter at (0, 0, 0)) | the bound in the hit stop reads as landed (ult.gaogaen.crosschop-bound-stop) |
| Whip in the air | `sp_gaogaen_s_airhit` | un-skipped; whole 700, rope dropped, pos 461 | 1 (was 76) | the pose blend of the release (ult.gaogaen.air-failure-blend) |

Proposed `specials` for Incineroar: `verified` is proposed again (Revenge, Cross Chop on the ground and in the air, the Lariat with its log, the whole Whip equal their recordings); the open items are the lash's 1.013441 (fitted), two float-level windows and the bound's stopped records.

## Wave 40b (status_interpreter.md 56b): Ridley's catch stop

| Move | Scenario | Whole-script compare before -> after (the attacker) | What stays windowed |
|---|---|---|---|
| Space Pirate Rush in the air | `sp_ridley_airhit` | the attacker's jostle and place 393 .. 435 windowed -> **equal** (the jostle energy steps through the catch stop, the stop energy steps once on the first creeping tick and not on the tick after the stop; claim ult.jostle.catch-stop) | Fox's place on the claw (`--ignore-player-ticks 1:400-440`), the jostle 442 .. 448 (the claw's hold place is 6.7 off, so the thrown-lag solve sees an overlap the game's does not) |
| Space Pirate Rush on the ground | `sp_ridley_hit`, `sp_ridley_s_shield` | unchanged (the ground catch is not a stop_lunger) | the same claw place; the jostle 426 .. 432 |

## Wave 41g (status_interpreter.md 57g): Incineroar's float-level windows

| Item | Scenario | Open differing ticks (`ultdiff --open`) | What was found |
|---|---|---|---|
| Hitstun of the Shoulder's launch | `sp_gaogaen_whip_la`, `_lb`, `_lc`, `sp_gaogaen_hit` | 34 / 34 / 34 / 1 (the last: the stop speed) | the speed-up multiplier's float order: seven forms match the 11 recorded steps, each breaks fifteen other scenarios (claim ult.hit.speed-up-order); no sim change, the window stays |
| Lash push 1.013441 | `sp_gaogaen_whip_rope`, `_afox` | windowless pass (the factor is fitted into the sim) | located in the reaction formula's fixed-knockback branch: the victim module's weight term is 1.1558 (a weight of 73.02) where plain hits of Fox read 1.1299; the same for Dark Pit's orbitar and F.L.U.D.D. (claim ult.gaogaen.lash-push); the value's source is not read yet (Eden was blocked) |
| Air Whip at 461, `sp_gaogaen_whip_l412`, the grab reach | `sp_gaogaen_whip_air` 1, `_l412` skipped | unchanged | accepted differences (pose blend, an ulp of the rate, the box-kind rule); not chased |

Proposed `specials` for Incineroar: `verified` stays proposed (nothing new open; the lash's factor and the Shoulder's hitstun step are float-level).
