# Ultimate: which specials of Young Link and Toon Link really compare (wave 31, task 47h)

Audit of 2026-11-05, in the form of `specials_audit.md`. Every scenario of the two fighters was run with `tools/ult/ultdiff` as the
suite runs it (windows) and with `--open` (windows removed except `--ignore hurtboxes.*`): 18 + 20 scenarios, 12 of them new in this
wave (Toon Link had 7, Young Link 17; the new ones copy Young Link's scripts with the fighter swapped, plus `_airspin` and `_arrowcancel`
for both). Columns: **suite compares** (`whole N`, `to T of N`), **open run** (differing ticks without windows; `pose` = the held article's
place on the hand, the spawn record's pos_prev, the probe's unset hitlag_attacker word, a hitstun counted one tick early: not behaviour),
**what is left**. Verdict rule as in `specials_audit.md`: `verified` = every special over a whole script with pose-family windows only.

## Verdicts

| fighter | proposed | verdict | what blocks it |
|---|---|---|---|
| Young Link | partial | partial | (1) the bomb held until it goes off launches its owner by its place on the hand, which is the item's own animation (not imported): angle 367 can point the other way (`sp_younglink_air` compared to 1001 of 1260, `sp_younglink_bomb` to 1035 of 1300; ult.younglink.bomb-hold-launch); (2) the Spin Attack out of a run: the run brake's first step (0.119 where the sim gives 0.105: `sp_younglink_spinhit` is a recorded specification, skipped); (3) the throw after the hookshot grab (`sp_younglink_grab` to 510 of 640: ult.link.hook-throw); (4) the spin's hit names another hitbox / hurtbox on some hits (396-421 windowed) |
| Toon Link | partial | partial | (1) the Spin Attack: the first hit of a spin from a walk trips the standing dummy in the game (SLIP_DAMAGE, `sp_toonlink_spinwalk` compared to 371 of 700: ult.toonlink.spin-slip, open) and the jostle box in its hit stop is 3 units short (`sp_toonlink_spinhit` to 340 of 700: ult.toonlink.spin-box, open); (2) the throw after the grab (`sp_toonlink_grab` to 501 of 640: ult.link.hook-throw, ult.toonlink.grab-throw-event); (3) the second tap arrow reaches Fox a tick late in the game (`sp_toonlink_arrowhit` to 605 of 800: ult.toonlink.arrowhit-edge, a knife edge) |

Neither fighter is verified; the Fire Arrow / Hero's Bow, the Boomerang, the Bomb (pulled, thrown, held to its explosion) and the Spin Attack
on the ground and in the air (charged, tapped, armed with a walk) are otherwise equal over whole scripts.

## Young Link (kind `younglink`)

| special | scenarios | suite compares | open run | what is left |
|---|---|---|---|---|
| neutral, Fire Arrow: tap, hold 40, full charge, shield cancel | `_arrowhit`, `_arrowfull`, `_arrowcancel` (new), `_art`, `_ground`, `_away` | whole 800 / 910 of 1000 / whole 700 | 55 / 302 / 55 (pose + the fallen Fox's 1.2 event from 910, ult.pit.air-self-damage) | nothing (the held arrow's place: pose) |
| neutral in the air | `_air`, `_air2` | 1002 of 1260 / whole 1100 | 538 / 75 | `_air` stops where the held bomb explodes on its owner |
| side, Boomerang: toward Fox, angled, caught, past a busy owner, on a revived dummy | `_boomhit`, `_boomangle`, `_away`, `_art`, `_ground` | whole 800 / 909 of 1100 / 909 of 960 | 23 / 175 / 335 | **closed in 47h**: the boomerang stops on an invincible body (ult.hit.invincible-boomerang): `_boomangle` was compared to 815, `_away` to 569; the returning pass over the stage after 910 is the open event of ult.pit.air-self-damage |
| side in the air (toward and away from Fox) | `_air`, `_air2` | as above | | pose |
| down, Bomb: pulled, thrown at / past / up, walking first, held to the explosion | `_bomb`, `_bomb2`, `_art`, `_ground` | to 1035 of 1300 / whole 1100 / whole 960 | 377 / 127 / 306 | the held explosion on the owner at 1036 (`_bomb`) and 1002 (`_air`) launches by the hand place: ult.younglink.bomb-hold-launch; `_art` / `_ground` pass because their hit is angle 367 at the same place (windowed hitbox position) |
| down in the air | `_air` | to 1001 | | ult.younglink.air-lw-fall (verified before) |
| up, Spin Attack: ground tap, charged, from a walk, in the air from a run | `_spinfull`, `_spinwalk`, `_airspin` (new) | whole 900 / whole 700 (6 ticks windowed) / whole 700 | 0 / 6 / 0 | `_airspin` does not reach Fox (the jump passes over him): the air spin's hit is not covered; the out-of-a-run spin `_spinhit` is skipped (run brake step) |
| up in the air | `_air` (987), `_air2` (591), `_airspin` | whole | | ult.younglink.spin-air (verified) |
| Z (hookshot): grab, pull, throw; air Z | `_grab`, `_zair`, `_zair_fox` | to 510 of 640 / whole 640 / whole 640 | 6 / 0 / 0 | the throw (ult.link.hook-throw) |
| turn, ledge, hit on a shield, article against reflector / absorber | none | | | not covered (no recording) |

## Toon Link (kind `toonlink`)

Before this wave Toon Link had seven scenarios (arrow, arrow_charge, bomb, boomerang, grab, zair, zair_fox); the thirteen new ones are the
Young Link scripts with the fighter swapped (the box of the move set is the same), plus `_airspin` and `_arrowcancel`.

| special | scenarios | suite compares | open run | what is left |
|---|---|---|---|---|
| neutral, Hero's Bow: tap, hold 40, full charge, shield cancel | `_arrow`, `_arrow_charge`, `_arrowhit`, `_arrowfull`, `_arrowcancel`, `_art`, `_ground`, `_away` | whole 660 / 640 / 605 of 800 / 909 of 1000 / whole 700 / whole 960 | 96 / 48 / 283 / 336 / 119 / 410 | **closed in 47h**: the arrow stuck in the stage stays 118 records (ult.toonlink.arrow-stay: the sim removed it after 3); the second tap arrow's contact tick (ult.toonlink.arrowhit-edge) |
| neutral in the air | `_air`, `_air2` | whole 1260 / whole 1100 | 415 / 81 | **closed in 47h**: the landing no longer replays the air boomerang (a second boomerang was made at 564) |
| side, Boomerang | `_boomerang`, `_boomhit`, `_boomangle`, `_away` | whole 760 / whole 800 / 909 of 1100 / 909 of 960 | 81 / 24 / 177 / 365 | the boomerang stops on the revived dummy (ult.hit.invincible-boomerang); the open 910 event |
| down, Bomb: pulled, thrown, thrown at feet, held to the explosion | `_bomb`, `_bomb2`, `_art`, `_ground`, `_air` | whole 760 / 1100 / 960 / 960 / 1260 | 50 / 120 / 410 / 410 / 415 | **closed in 47h**: the held bomb goes off on its owner (ult.toonlink.bomb-hold, 5.04 at record 299; the sim never made it), the air down special falls at the stable speed (ult.toonlink.air-lw-fall), the fall after the explosion's launch brakes (ult.kinetic.damage-fall-brake) |
| up, Spin Attack: charged, from a run, from a walk, in the air | `_spinfull`, `_spinhit`, `_spinwalk`, `_airspin` | whole 900 / 340 of 700 / 371 of 700 / whole 700 | 0 / 359 / 323 / 0 | ult.toonlink.spin-box, ult.toonlink.spin-slip (open); `_airspin` misses Fox |
| Z (hookshot): grab, pull, throw; air Z | `_grab`, `_zair`, `_zair_fox` | to 501 of 640 / whole 640 / whole 640 | 10 / 0 / 0 | the throw (ult.link.hook-throw) and its events (ult.toonlink.grab-throw-event) |
| turn, ledge, hit on a shield, article against reflector / absorber | none | | | not covered |

## What cost time (for the next audit of a fighter whose twin was ported)

The twin's scenario scripts (`sed s/younglink/toonlink/`) are the cheapest coverage and found six real defects in one batch of 13 recordings (a
second article on landing, a missing held-bomb explosion, a short-lived stage arrow, the air down special, the boomerang on an invincible body, the
fall after a damage launch): every fighter in `ult_game.c`'s inherit list, `ult_kinetic.c`'s SPECIAL_LW case and `ult_article.c`'s per-kind
branches (`ylb_kind`, `larrow_kind`) names its twin by hand, so check each of those lists when a twin has traces.
