# Normals and throws audit: Snake, Sora (trail), Sheik, Fox, Link, Wolf (wave 48, task 64f)

Six fighters with 15 to 17 specials scenarios each and no normals or throws. 59 scripts (`tests/ultimate/sp_<fighter>_nrm_<moves>.txt`, inputs only) were made by
`tools/ult/ultnrm.py --strict --ptrace pre_<fighter>_fox.jsonl` (dash or walk to a stand-off the sim chose against a recording of the same pair, attack an idle Fox, wait for both to stand still)
and recorded in ONE Eden session (59 scripts, headless, the lock held about 25 minutes) after one short hold for the six idle pair recordings (1500 ticks each). Fox 11, Link 10, Sheik 10,
Wolf 10, Snake 9, Sora 9 scripts. Every scenario ignores `hurtboxes.*` (the pose family).

First comparison: 18 of 59 equal (8060 differing ticks of 46233). Now 59 of 59 pass: 22 with no window beyond the hurtboxes, 37 with the windows named in `tools/suite.sh` ("wave 48f"); the
unwindowed differing ticks are 5901.

Specials level proposed (data/ is not edited): none of the six moves toward verified from this wave alone. Fox, Sheik and Wolf keep their specials levels (their ground / aerial normals and throws now
compare equal or with a named window, except Fox's down throw); Snake stays `approximate` (the up smash's mortar, the grab's own clips), Link stays `approximate` (the sword beam, the down air hit's
speed), Sora stays `approximate` (the aerials' hit hop, the rapid hits' damage motion).

Not covered (ultnrm --strict found no clear stand-off against an idle Fox on the floor, three grids each, with the pair's own recording): the up air of Snake, Sora, Link and Wolf; the back air of all six;
the jab of Fox, Sheik and Wolf; the forward tilt of Sora, Sheik, Link and Wolf; Fox's forward air; Snake's forward smash; Link's back grab. The specials of all six are covered by the older scenarios
(Snake 15, Sora 15, Sheik 16, Fox 17, Link 17, Wolf 17); this wave did not re-record them.

## What the comparison found

| Cause | Scenarios | State |
|---|---|---|
| A grounded victim at the floor's end leaves it by the hit stop's slide in DAMAGE_AIR / DAMAGE_FLY (claim ult.hit.damage-edge-off; closes ult.hit.damage-no-stop) | Fox, Sheik, Wolf dash attack + forward smash; two Little Mac windows | fixed: 258 / 256 / 78 differing records -> 0 (and the 47e windows removed) |
| The blown fighter's landing slide runs off the floor when its step is longer than 0.93 (claim ult.hit.landing-slide-limit, edited in place) | sp_fox_nrm_grab_f (136 -> 0); sp_shulk_artw42, sp_littlemac_nrm_ftilt equal | fixed |
| Sheik holds the grabbed fighter in the high clips (claim ult.w47e.capture-hi, kHiHolders) | 4 grabs | fixed: 81 / 112 / 81 / 89 differing records -> 1 / 32 / 1 / 9 (a motion frame, a hitstun float step) |
| A jostle push of 1.34 past the floor's end is held at the stop's place in later frames (claim ult.ground.ottotto-snap-pushed, in place) | the same three scenarios | fixed |
| A grounded victim keeps its facing into DAMAGE_FLY at an ATTACK_LR_CHECK_POS hit (claim ult.w48f.lr-pos-ground) | sp_wolf_nrm_usmash_dsmash (560 -> 306); sp_luigi_ground stays equal | fixed (the motion variant stays, ult.w48f.wall-damage) |
| The motion frame sits 0.0001 over the whole frame after an attacker's hit stop: a motion that ends at the whole frame ends a record sooner (claim ult.w48f.stop-resume-bias) | Sora's dash attack (the 60-frame motion), Wolf's, Snake's utilt / dtilt / jab (338 -> 44) | fixed; the script events keep the exact frame (sp_snake_nrm_nair_fair equal) |
| A hit stop of one frame holds the attacker one record, the motion creeping a quarter (claim ult.w48f.hitlag-one-stall) | Sora's tilts and aerials, Banjo's up smash | fixed: the creep and the resume match; sp_buddy_nrm_usmash compares to 458 (456 before) |
| `DamageModule::damage(self, 0)` in a script condition read false (claim ult.w48f.acmd-damage-cond) | Link's forward smash | fixed (the condition); the article stays open |
| Fox's down throw: gun article and three bullets (ult.w48f.fox-dthrow-gun) | sp_fox_nrm_grab_d | windowed to 596 |
| Link's forward smash: sword beam (ult.w48f.link-swordbeam) | sp_link_nrm_fsmash | windowed to 481 |
| Snake's up smash: trench mortar and shell (ult.snake.usmash-mortar) | sp_snake_nrm_usmash_dsmash_ftilt | windowed to 436 |
| Snake's grab: own clips, victim hung 3.75 up (ult.w48f.snake-capture) | 4 grabs | windowed to 478 |
| Link's down air hit zeroes the fall speed (ult.w48f.link-dair-hit-speed) | sp_link_nrm_dair | windowed to 483 |
| Sora's aerial hits raise the attacker's fall speed (ult.w48f.trail-air-hit-hop) | sp_trail_nrm_dair, _nair_fair | windowed to 456 / 470 |
| A second hit on a fighter in DAMAGE_AIR: damage_air_3 against _1 (ult.w48f.rehit-motion) | sp_link_nrm_usmash_dsmash, sp_trail_nrm_utilt_dtilt_jab | windowed to 498 / 467 |
| The KO a record earlier (ult.w48f.ko-hip) | sp_trail_nrm_dashatk | field windows from 538 |
| One-record stand-off disagreements of Sheik's air hits (ult.w48f.early-hit), her smash chain (ult.w48f.smash-chain) | 3 scenarios | windowed |
| The grabs' finish-camera event, thrown places, float steps and held-motion frames (ult.grab.finish-camera-event, ult.w47d.*, ult.w47e.*) | 18 grabs | field windows, as in 47d / 47e |
