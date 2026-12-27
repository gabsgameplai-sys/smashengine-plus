# Ultimate: Peach (and Daisy, which runs the same code) specials audit (wave 31, task 47a)

Audit of 2026-11-05, same method and columns as `specials_audit.md`: each scenario run as the suite runs it and with `tools/ult/ultdiff --open`
(the windows removed except `--ignore hurtboxes.*`; the drops of an item kind stay, they are a comparison choice and are named below).
"before" is the open run on `release` (1230fdd4) at the start of this task, "now" the same run after it. Daisy's scenarios equal Peach's
tick for tick in the game; the sim differs from both by the same ticks and passes with the same windows, so one row stands for both.

Fighter status in `data/fighters.toml` stays `approximate` (the file is not edited by a task); the verdict below is what this audit finds.

## Scenarios

| scenario | what it exercises | suite compares | open run before -> now | what the windows hide | id |
|---|---|---|---|---|---|
| sp_peach_ground | neutral (Toad), side (Bomber toward Fox, away end), down (a pull; its item is a unique one), up (Parasol, fall, landing); ground, idle Fox | windowed, whole 960 | 0 -> 0 | the idle animation the game picks at 682 (pose), the Parasol's hitbox bone from 807, the dummy's z from 890; **the Vegetable kinds are dropped from the comparison** (the pull at 621 drew a 1-in-100 unique item the probe does not name) | ult.idle.variant, ult.peach.veg-uniq |
| sp_peach_air | the four specials in the air (Bomber away, Toad, Vegetable, Parasol) | whole 1260 | 0 -> 0 | nothing (the air Toad's model is a 1000-series article, which tracediff drops) | ult.peach.toad-air, -parasol-air-start, ult.peach.toad-article |
| sp_peach_bomber_air | air Bomber away from Fox (AWAY_END, the fall, the death) | to 500 of 1260 | 583 raw (0 of 500) -> 583 / 0 | everything after 500: the game's trace goes on to the death at 509 (a 1.2 % `hit` event at the bottom blast zone that the sim does not make, first differing field `p0.percent`) and three more specials | ult.peach.bomber-away-end |
| sp_peach_float | jump, float, neutral air, cancel | whole 800 | 0 -> 0 | nothing | ult.peach.float-energy |
| sp_peach_float_special | Parasol, Bomber, Toad out of the float (three floats) | windowed, whole 1100 | new: 179 -> 179 | player 0 from 921 (the third float, begun before the jump's apex, starts a record late: the Toad out of that float is hidden) | ult.peach.float-apex (open) |
| sp_peach_hit | Bomber (tilt input) through Fox | windowed, whole 700 | 1 -> 1 | Fox from 385 (his landing: the tumble family), one `pos_prev` | ult.peach.dummy-tumble-landing |
| sp_peach_hit_smash | Bomber (smash input) through Fox | windowed, whole 700 | 1 -> 1 | the same | the same |
| sp_peach_bomber_shield | Bomber into Fox's shield | windowed, whole 700 | new: 352 -> 1 | one `pos_prev` | ult.peach.bomber-shield |
| sp_peach_bomber_back | Bomber with the stick away (the turn) | whole 560 | new: 0 -> 0 | nothing | -- |
| sp_peach_uphit | Parasol on Fox, five hits | windowed, whole 700 | 33 -> 33 | the fourth hit's hurtbox, the pull's second launch (385 .. 452) | ult.peach.parasol-pull-relaunch |
| sp_peach_smash | forward smash (a random weapon: this recording's 18.9 %) | windowed, whole 700 | 305 -> 305 | Fox from 395 (his landing / ledge) | ult.peach.dummy-tumble-landing |
| sp_peach_toad | Toad hit by a jab (the old recording: the spores were not named) | **was skipped** -> whole 800 | 453 -> 0 | the spore kinds 105 / 108 (not in that recording's list) and `attacker_item` | ult.peach.toad-counter, -spore |
| sp_peach_toad_spore | the same, recorded after the probe named the spores | new: whole 600 | 0 -> 0 | nothing | ult.peach.toad-spore |
| sp_peach_toad_early | a jab at Toad frame 4 (before the guard) | new: whole 520 | 0 -> 0 | nothing | ult.peach.toad-counter |
| sp_peach_toad_late | a jab at frame 35 (after the guard) | new: whole 520 | 0 -> 0 | nothing | ult.peach.toad-counter |
| sp_peach_toad_smash | Fox's forward smash on Toad | windowed, whole 600 | new: 1 -> 1 | Fox's z (0.1) in the record of the hit | ult.peach.toad-counter |
| sp_peach_toad_laser | Fox's blaster on Toad (absorbed), the spores of a Toad that hit nobody | windowed, whole 560 | new: 180 -> 180 | the spores' places and speeds (random draws), and the second laser's hit on Peach in her hit status from 397 (1.764 against 1.551, attacker credited differently) | ult.peach.toad-spore-draw |
| sp_peach_veg | pull, tilt throw, pull, forward-smash throw at Fox | **was skipped** -> windowed, whole 900 | 559 -> 194 | the held item's place (state 2) | ult.peach.veg-hand, ult.peach.veg-item |
| sp_peach_veg2 | four pulls: tilt, smash, up and down throws | new: windowed, whole 1300 | new: 839 -> 390 | the same, and the hitboxes' places (the node's z, 0.015) | the same |
| sp_daisy_* (the same list) | | the same windows | the same counts | | |

The open run of the Vegetable scenarios still differs only in `items.*.pos` of state 2 (the held item) and one hitbox field.

## Verdicts per special

| special | ground | air | other cases | verdict |
|---|---|---|---|---|
| neutral, Toad | ground (ground, early, late, smash, laser, spore, toad): whole | air (sp_peach_air): whole, no hit on it | hit by a fighter: whole; by a weapon: whole to 397; from behind (the turn motion): **not recorded**; Toad against another game's fighter: not recorded; the unique spore draws: sim's own | **partial**: the spores of a Toad nobody stands beside, the hit from behind |
| side, Bomber | whole (ground, hit, hit_smash, shield, back) | AWAY_END and the fall whole to 500 | on a shield: whole; on a fighter: whole to the landing; the death after 500: open | **partial**: the KO event after the air Bomber's death (unrelated to the move) |
| up, Parasol | whole | start in the air whole; the five hits whole except the divergence | from the float: whole for the first two floats; **ledge grab after the Parasol: not recorded** | **partial**: ledge; the pull's second launch (divergence) |
| down, Vegetable | pull, tilt / smash / up / down throws, the hit on Fox, the bound: whole | the air pull makes nothing (equal) | the faces are the sim's own draws; a unique item (1 in 100), a lying / picked-up / hit Vegetable, Daisy's face table (the same numbers), a Vegetable thrown at a shield or a wall: **not recorded** | **partial**: the throw multiplier is two samples |
| float | whole | -- | the third float's start at the apex: a record late | **partial**: ult.peach.float-apex |

Overall verdict for Peach: **partial** (the four specials all run and compare over whole scripts with pose-family windows; the blockers above are
the open list). Daisy: the same.

## What was wrong before this task, in order of how much it showed in play

1. **Toad did nothing**: no article, no guard, a jab on it hurt Peach (sp_peach_toad 453 ticks). Now the counter, the hit stops, the spores.
2. **The Vegetable did not exist**: nothing in the hand, the throw was a jab (sp_peach_veg 559 ticks). Now the item, its four throws, the hit and the bound.
3. The Bomber into a shield pushed Peach back by the shield's rebound (the game keeps only the Bomber's own rebound).
4. (found, not fixed) the float's start at the jump's apex.
