# Normals audit: Lucas, Bowser Jr and Ness (wave 44, task 60e)

Three fighters with specials scenarios and no normals or throws. 44 scripts (`tests/ultimate/sp_<fighter>_nrm_<moves>.txt`, one move each, inputs only) were made by
`tools/ult/ultnrm.py` (dash or walk to a stand-off the sim chose, attack an idle Fox, wait for both to stand still), with `--nojostle`, and the five that missed the game's
first-contact tick re-made with the new `--strict` (the hit's first contact a clear overlap, the record before a clear miss). Recorded in two Eden batches (43 scripts in 1068 s,
then 5 in about 2 minutes of lock time). First comparison: 7 of 43 equal; now 44 of 44 pass (24 whole, 20 with the windows below, each naming a divergence). Every scenario
ignores `hurtboxes.*` as the rest of the pose-blend family does.

Specials level proposed (data/ is not edited): Lucas, Bowser Jr and Ness stay `approximate`. What is now verified by a whole-run comparison: the moves marked `whole`.

Not covered: up air for all three, Bowser Jr's back air, Ness's up and down smash (no stand-off at which the sim's hit has a clear overlap against an idle Fox on the floor,
`ultnrm` 3 hop grids). Lucas's and Bowser Jr's grab pummels: one pummel is in the grab scripts, not compared separately.

## What the comparison found

| Cause | Scenarios | State |
|---|---|---|
| The common grab holds the victim in the high pulled / wait / damage motions (cap_holder_hi, claim ult.sword.capture-hi) for Ness | 4 grabs | fixed: 91 / 118 / 91 / 91 differing records -> 0 / 3 / 0 / 0 (the catch-stop event windowed) |
| The victim of a fighter's ATTACK_LR_CHECK_B box faces as for the plain check (claim ult.hit.lr-check-b-facing) | Lucas back air (19 records); Yoshi back air (its window and divergence ult.hit.facing-second removed) | fixed |
| A tumble catches the ledge once its reaction is over (claim ult.damage-fly.ledge-catch) and a floor hit's stop counts as air time for the ledge's intangibility (ult.cliff.air-frame-ground-hit) | Lucas dash attack (83 -> 0) | fixed |
| A top-node hitbox's lateral offset is not mirrored for flip fighters (claim ult.hit.top-offset-side) | Lucas down smash (13 records), Ness down throw (28 records) | fixed |
| The grab's model article (lucas_himohebi 357, koopajr_picopicohammer 301; ult.w44e.grab-articles) | 7 grabs | windowed (items.*) |
| Catch-stop event (ult.sword.catch-stop-event), thrown place (ult.koopajr.thrown-place), bare no-reaction hit events (ult.ness.dthrow-hits, ult.koopajr.multihit-events, ult.koopa.uthrow-hits) | 8 throws and smashes | windowed |
| Hit during another hit's stop to a tumbling fighter (ult.lucas.usmash-rehit), neutral air re-hit (ult.lucas.nair-rehit), two hits where the sim makes one (ult.koopajr.dair-two-hits), jostle at the start (ult.koopajr.usmash-jostle), hurtbox pick (ult.hit.hurtbox-pick) | 5 | compared to the first difference |
| Ness's down tilt: the game's capsule box does not hit where the sim's overlaps by 1.8 (ult.ness.dtilt-whiff) | 1 | compared to 443 |

## Scripts and results

### lucas
| Script | Ticks | Result |
|---|---|---|
| `sp_lucas_nrm_bair` | 567 | whole (ult.hit.lr-check-b-facing) |
| `sp_lucas_nrm_dair` | 545 | whole |
| `sp_lucas_nrm_dashatk` | 573 | whole (ult.damage-fly.ledge-catch, ult.cliff.air-frame-ground-hit) |
| `sp_lucas_nrm_dsmash` | 604 | one record windowed (ult.lucas.dsmash-step); the second hit's box is exact (ult.hit.top-offset-side) |
| `sp_lucas_nrm_dtilt` / `fair` / `fsmash` / `ftilt` / `jab` | 534 / 555 / 586 / 530 / 618 | whole |
| `sp_lucas_nrm_s_nair` | 584 | to 469 (ult.lucas.nair-rehit) |
| `sp_lucas_nrm_usmash` | 705 | to 475 (ult.lucas.usmash-rehit) |
| `sp_lucas_nrm_utilt` | 573 | to 449 (ult.hit.hurtbox-pick) |
| `sp_lucas_nrm_grab_b` / `_f` / `_u` / `_d` | 697 | windows: items, the first pulled place (ult.lucas.pull-step), the down throw's catch-stop event |

### koopajr
| Script | Ticks | Result |
|---|---|---|
| `sp_koopajr_nrm_dashatk` / `dsmash` / `dtilt` / `fair` / `ftilt` / `jab` / `nair_fair` / `utilt` | 628 / 595 / 554 / 550 / 621 / 676 / 692 / 557 | whole |
| `sp_koopajr_nrm_dair` | 590 | to 473 (ult.koopajr.dair-two-hits) |
| `sp_koopajr_nrm_fsmash` | 634 | event counts windowed (ult.koopajr.multihit-events) |
| `sp_koopajr_nrm_usmash` | 636 | to 448 (ult.koopajr.usmash-jostle) |
| `sp_koopajr_nrm_grab_f` / `_d` / `_u` | 658 / 658 / 649 | windows: items, thrown place, throw events |

### ness
| Script | Ticks | Result |
|---|---|---|
| `sp_ness_nrm_bair` / `dair` / `fair` / `ftilt` / `jab` / `nair` / `s_dashatk` / `s_fsmash` | 571 / 575 / 567 / 548 / 587 / 574 / 593 / 718 | whole |
| `sp_ness_nrm_utilt` | 570 | two hitbox lists windowed (ult.ness.utilt-box) |
| `sp_ness_nrm_dtilt` | 521 | to 443 (ult.ness.dtilt-whiff) |
| `sp_ness_nrm_grab_b` / `_f` / `_u` | 697 | the catch-stop event windowed |
| `sp_ness_nrm_grab_d` | 697 | the three bare hit events windowed (ult.ness.dthrow-hits) |

## Method note

`ultnrm.py --strict` keeps a stand-off only when the hit's own record overlaps by 0.3 or more and the record before is a clear miss (<= -0.3): the old margin (the best overlap over five records) let
Lucas's neutral air and Ness's dash attack and forward smash start within 0.1 of the hurtbox, where the game hit a record earlier. Two of the three re-made scripts pass whole. Ness's down tilt kept
its stand-off and still differs: that one is a hit the game does not make at all (ult.ness.dtilt-whiff).
