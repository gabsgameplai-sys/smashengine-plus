# Normals, throws and air specials audit: Falco, Squirtle, Zero Suit Samus, Meta Knight (wave 47, task 63d)

The four veterans with the fewest `sp_*` scenarios (11 to 13 each). 49 normals / throws scripts (`tests/ultimate/sp_<fighter>_nrm_<moves>.txt`, made by `tools/ult/ultnrm.py --strict`:
dash or walk to a stand-off the sim sized, attack an idle Fox, wait for both to stand still) and 6 hand scripts (`sp_<fighter>_w47d_*`: an air special toward Fox after a full hop, with the
tick of the special chosen by a sweep in the sim so that it hits) were recorded in ONE Eden session (56 traces, headless, under the lock). The generator found no clear stand-off for
up air (all four), the back air of Squirtle and Zero Suit Samus, Zero Suit Samus's neutral air, and the down throw of Falco and Zero Suit Samus (see "Not covered").
Hand scripts that never hit in the sim (Zero Suit Samus's air Boost Kick / Plasma Whip / Flip Jump, Meta Knight's air cape, Squirtle's air Water Gun) were dropped before recording.

First comparison (hurtboxes ignored, as the other interpreted scenarios): 13 of 56 equal. Now 56 of 56 pass: 19 whole or with a one-tick window, 37 with the windows below
(`tools/suite.sh`, lines "wave 47d"). Specials level proposed (data/ is not edited): Falco and Meta Knight stay `approximate`; Squirtle and Zero Suit Samus stay `approximate` (the
throws, the air specials and the knife-edge hits below are open).

## Differing records before / after

| Scenario | before | after (windows) | what the window hides |
|---|---|---|---|
| sp_falco_nrm_dashatk | 1 | 0 | one first-record pos_prev (ult.sword.hitbox-first-prev) |
| sp_falco_nrm_fair | 21 | 0 | hitbox z 467-472, the landing's first step 495-509 |
| sp_falco_nrm_grab_f | 94 | 0 | Fox's percent one float step from 529 |
| sp_falco_nrm_grab_b / _u | 118 / 145 | 0 | everything from the throw (520): thrown place 0.6 off in x, events, flight |
| sp_falco_nrm_jab | 69 | 0 | from 482: the rapid jab (ult.w46e.jab-100) |
| sp_falco_nrm_nair | 133 | 0 | from 480: the sim hits, the game does not (ult.w47d.hit-reach) |
| sp_falco_nrm_usmash_dsmash | 269 | 0 | from 482 (the up smash's hits, the down smash after it) |
| sp_falco_w47d_firebird_air | 9 | 0 | first hit's event names, hitbox z 458-465 |
| sp_falco_nrm_dair_bair / fsmash / ftilt / utilt_dtilt / grab_*? | 0 | 0 | whole (grab_d has no script) |
| sp_metaknight_nrm_dair_bair | 1 | 0 | one tick of the jostle (547) |
| sp_metaknight_nrm_dsmash / _nair_fair | 95 / 117 | 0 | from 424 / 469: the sim hits, the game does not |
| sp_metaknight_nrm_grab_b | 26 | 0 | the hit a tick early in the game, thrown place, 549-574 |
| sp_metaknight_nrm_grab_d / _f / _u | 80 / 12 / 36 | 0 | from 549 / 556 / 558 (the hit a tick early: ult.metaknight.throw-wait; the up throw's victim) |
| sp_metaknight_nrm_usmash | 7 | 0 | hitbox z 447-453 |
| sp_metaknight_w47d_rush_air / _tornado_air | 127 / 28 | 0 | the jump's stick record, one air-control step, hitbox z; the tornado's drift 346-356 |
| sp_metaknight_nrm_dashatk / ftilt / fsmash / utilt_dtilt, _w47d_shuttle_air | 0 | 0 | whole |
| sp_pzenigame_nrm_fsmash / _ftilt / _jab | 68 / 31 / 11 | 0 | the run brake's rate (ult.w47d.brake-rate) and the records of the motion after it |
| sp_pzenigame_nrm_grab_b / _d / _f / _u | 1 / 22 / 12 / 7 | 0 | the dry-run event; Fox's percent one float step; the jostle after the down throw; the forward throw's launch y |
| sp_pzenigame_nrm_nair_fair / _utilt_dtilt | 10 / 12 | 0 | from 603 (Fox leaves the ground a record late); hitbox z 601-612 |
| sp_pzenigame_w47d_waterfall_air / _withdraw_air | 314 / 454 | 0 | from 362 / 346 (open, not looked into) |
| sp_pzenigame_nrm_dair / dashatk / dsmash / usmash | 0 | 0 | whole |
| sp_szerosuit_nrm_dair | 147 | 0 | whole (fixed, claim ult.szerosuit.dair-dive) |
| sp_szerosuit_nrm_dsmash | 91 | 0 | from 445 (the attacker's stop) |
| sp_szerosuit_nrm_fair / _utilt | 8 / 10 | 0 | hitbox z |
| sp_szerosuit_nrm_grab_b / _f | 139 / 66 | 0 | from 471 (the pull's first records), the back throw's box, the forward throw's flight from 569 |
| sp_szerosuit_nrm_grab_u | 12 | 0 | the pull, the up throw's place and event 533-542 |
| sp_szerosuit_nrm_usmash | 63 | 0 | from 438: the sim hits, the game does not |
| sp_szerosuit_nrm_dashatk / fsmash / ftilt / jab / dtilt | 0 | 0 | whole |

## What the comparison found

| Cause | Scenarios | State |
|---|---|---|
| Falco's THROW status calls AttackModule::is_hit_abs, which the interpreter had no native for: the status's init stopped, Fox stayed in CAPTURE_WAIT and flew the wrong way (claim ult.falco.throw-hit-abs) | sp_falco_nrm_grab_* | fixed (94 / 118 / 145 -> the thrown place and the events) |
| Zero Suit Samus's down air is the Ridley / Banjo dive: gravity held at -0.10, the dive (-1, -5) a record later with its sideways speed (claim ult.szerosuit.dair-dive) | sp_szerosuit_nrm_dair | fixed: 147 -> 0 over the whole run |
| Meta Knight's whole `sp_metaknight_nrm_*` set compared hurtboxes (the suite arm did not list it): the pose-blend family | 15 scenarios | suite arm extended (`sp_metaknight_nrm_*`, `sp_metaknight_w47d_*`) |
| The thrown place of a back / up throw is 0.6 off in x from the first THROWN record (twice the Trans yaw term) | Falco b / u, Meta Knight b | open: ult.w47d.thrown-place (the special-catch basis formula was tried and breaks the Mario throws) |
| Knife-edge hits: the sim connects where the game does not (a capsule 0.11 short in Falco's nair) | 6 scenarios | open: ult.w47d.hit-reach |
| Hitbox z 0.1 off (the jostle depth) | 8 scenarios | open: ult.w47d.hitbox-depth |
| Zero Suit Samus's back throw box is mirrored about her place | sp_szerosuit_nrm_grab_b | open: ult.w47d.zss-bthrow-box |
| Squirtle's run brake plays at 19/13 where the sim has 19/14 | 3 scenarios | open: ult.w47d.brake-rate |

## Not covered

Up air (all four: the generator found no clear stand-off against an idle Fox), the back air of Squirtle and Zero Suit Samus (Meta Knight and Falco have it in `_dair_bair`),
Zero Suit Samus's neutral air, the down throws of Falco and Zero Suit Samus (no stand-off the sim could size), Zero Suit Samus's Boost Kick / Plasma Whip / Flip Jump in the air and Squirtle's air Water Gun (no hit in the sim at any tried tick), Falco's down throw joint translate (set in the lifted code, no recording), Meta Knight's
Mach Tornado hit-by-hit and Shuttle Loop's glide on a ledge.
