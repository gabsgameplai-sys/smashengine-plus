# Ultimate: Palutena, Pit, Dark Pit and Dark Samus, which specials really compare (wave 33, task 49d)

Audit of 2026-11-05/06 in the style of specials_audit.md. Every scenario of the four fighters was run with `tools/ult/ultdiff SCENARIO --open --raw`
(`--raw` is new: it drops the suite's windows AND the scenario's global `--ignore` lists, keeping only `hurtboxes.*`; the plain `--open` kept
`--ignore items.*` / `events.*` and called sp_palutena_ground and sp_pitb_ground clean). 19 + 3 new scenarios were recorded in two Eden batches under
the lock (the first against the unchanged sim). Pose family = hurtbox pose blend, a record's `pos_prev`, the probe's unset attacker lag, one float step.
Shared gaps named below are known and not retuned: the KO's 1.2 percent hit (ult.pikachu.ko-damage), the hit-stop first-tick energy step, the hitbox /
hurtbox names of a hit, the jostle push, the held arrow's pose (ult.pit.arrow-hold).

## Palutena

| Move | Scenarios | open before / after (raw) | what is left | verdict |
|---|---|---|---|---|
| Autoreticle, ground tap / held 60 / pressed twice / in the air | sp_palutena_art, _ground, _hit, _retfull, _air | 7 / 116 / 58 / 346 / 87 -> same | reticle node 0.12 off (ult.palutena.target-node), art: the probe's attacker lag; _ground is an old recording with no items or events; _retfull: a bullet touches Fox one record early from 554 (knife-edge on Fox's idle pose) | verified up to 553 / pose |
| Explosive Flame, ground, next to Fox, in the air | _ground, _hit, _air, _flameair | 0 (flameair) | water positions windowed in _air / _hit | verified |
| Warp, ground tilted up-right, up-left, straight up | sp_palutena_warpdir | 0 | nothing | verified |
| Warp, air; off the stage tilted back | sp_palutena_air, _ledge | 87 / 98 -> 68 | _ledge: only the KO's 1.2 percent hit; the stop x -0.07705 and the fall held at -0.75 are fixed (ult.palutena.warp-air-stick) | verified |
| Counter vs jab, vs laser, vs Fox's forward tilt | _counter, _ctr_ftilt | 0 / 0 | nothing | verified |
| Counter in the air | sp_palutena_counterair | 238 -> 238 (windowed from 372) | the shared hit-stop energy step, hit event hitbox / hurtbox names, slide first decel 0.1265 vs 0.115 | contact and attack verified; the rest shared |
| Reflective Barrier (a custom), Palutena Bow of Pit in the air | not in the vanilla roster / see Pit | - | - | n/a |

## Pit and Dark Pit

| Move | Scenarios | open before / after (raw) | what is left | verdict |
|---|---|---|---|---|
| Palutena Bow tap, ground and air | sp_pit_arrow, _ground, _air, sp_pitb_art, _ground, _air | 20 / 343 / 203 / 24 / 38 / 279 -> 20 / 343 / 203 / 24 / 38 / 201 | the held arrow's pose, spawn pos_prev, the KO's 1.2 hit (_air), the orbitars' slide of the dummy 1.6 percent (_ground, ult.pit.orbitar-slide, open) | verified up to those |
| Bow charged, aimed up with the stick, released | sp_pit_aim, sp_pitb_aim (new) | 452 / 459 -> 90 / 90 | only the held pose (88) and a pos_prev (2) | **fixed** (ult.pit.arrow-charge, -blast) |
| Bow steered by the stick after the release | sp_pit_steer, sp_pitb_steer (new) | 447 / 49 -> 20 / 20 | held pose and pos_prev only | **fixed** (ult.pit.arrow-steer in the claim text of -charge) |
| Upperdash Arm, ground into Fox, in the air | sp_pit_hit, sp_pitb_hit, sp_pit_armair, sp_pitb_armair | 0 | nothing | verified |
| Power of Flight (aimed, steered, from a jump) | sp_pit_fly, sp_pitb_fly, _air | 0 | nothing | verified |
| Guardian Orbitars, hold; Electroshock Arm reflector | sp_pit_orbit, _reflect, sp_pitb_reflect | 0 | nothing | verified |
| Orbitars vs Fox's dash and jab | sp_pit_orbitfox (new) | 225 (windowed from 576) | the second dash: the jostle push of the two fighters (shared), one wkb tick | verified to 575 |
| Arrow on Fox's shield | sp_pit_shield, sp_pitb_shield (new) | 208 / 210 | shield health taken differs (ult.weapon.shield-health, open); Fox's shield compared up to the hit | **partial** |

## Dark Samus

| Move | Scenarios | open before / after (raw) | what is left | verdict |
|---|---|---|---|---|
| Charge Shot tapped, held, stored, fired | sp_samusd_art, _chargehit, _charge, _store | 1 / 0 / 87 / 0 | art: a pos_prev; _charge: the KO's 1.2 hit | verified |
| Missile (standing, homing, air) | _hit, _homing, _air, _air2 | 1 / 42 / 1 / 1 | _homing: the missile leaves the cannon joint 0.07 off while walking | verified up to that |
| Screw Attack | _uphit, sp_samusd_ledge (new) | 0 / 0 | nothing | verified |
| Morph Ball Bomb | _bomb, _bombhit | 0 / 0 | nothing | verified |
| Charge Shot / Missile on Fox's shield | sp_samusd_shield (new) | compared to 459 | the shield health a weapon takes (a full shot takes 26.56 in the game and breaks the sim's shield) | **partial** (ult.weapon.shield-health) |
| Echo of Samus: shared kinetic and article tables | all of the above | - | the Samus audit (specials_audit.md) rows apply | see there |

## Fixed in 49d

Pit / Dark Pit arrow: the charge (status 481 frames, speed_add / power_add), the upward shot, steering by control_angle, the blast-zone end, the hitbox down the flight.
Palutena's air Warp: the stop x and the fall clamp (the gravity energy's stable speed was a negative number).

## Not done

1. Shield health taken from weapons (ult.weapon.shield-health). 2. The orbitars' slide of the dummy (1.6 percent). 3. Shared: KO 1.2 hit, hit-stop first-tick energy step, jostle push, a stopped run at the stage edge (seen once in a bad first sp_pit_orbitfox run: Fox in the game stops at the edge with the stick released, the sim falls; trace discarded). 4. Autoreticle's node offset 0.12.
