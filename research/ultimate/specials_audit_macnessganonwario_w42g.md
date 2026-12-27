# Ultimate: Little Mac, Ness, Ganondorf and Wario specials audit (wave 42, task 58g)

Audit of 2026-11-08 with `tools/ult/ultfit` / `ultdiff`. Columns as in specials_audit.md: **suite compares** (whole N, or `to T of N`), **open run**
(differing ticks without the new windows; "before" is the first run against the new recording), **what the windows hide**. `hurtboxes.*` is ignored by every
`sp_*` scenario (pose family). Seventeen new scripts, recorded in ONE Eden batch (17 launches, about 25 minutes after a 70-minute queue behind three other agents);
traces `cp -n` into build-sim/ultimate, logs in the w42g cache.

## Little Mac

| move | scenario | suite compares | open before -> after | what the windows hide |
|---|---|---|---|---|
| Slip Counter vs a jab / a forward tilt (attacker's one-tick stop, half-rate slow) | sp_littlemac_counter, sp_littlemac_ctr_ftilt | whole 800 / to 334 of 800 (was Fox ignored from 328 / to 330) | 17 -> 1 / ~470 -> 468 | the jab's boxes end a tick late (329); the slowed tilt's motion energy from 335 (ult.littlemac.slip-slow-script) |
| Slip Counter vs a blaster shot (new) | sp_littlemac_w42g_ctr_laser | whole 600 | 0 | nothing (the laser is not countered, both equal; the gauge items and kind 92 are dropped as in sp_littlemac_ko3) |
| Jolting Haymaker in the air into Fox (new) | sp_littlemac_w42g_sideair_hit | whole 700 | 47 -> 0 | nothing (the hop's end shows control 0: ult.littlemac.haymaker-end-control) |
| Rising Uppercut in the air into Fox (new) | sp_littlemac_w42g_upair_hit | whole 700 | 120 (items only) -> 0 | nothing |
| Rising Uppercut off the stage, stick back, then the fall and the knock-out (new) | sp_littlemac_w42g_uppercut_ledge | to 684 of 800 | 516 -> 115 (open) | from 685 the fall after the respawn (ult.littlemac.uppercut-fall-death); the climb's turn (ult.littlemac.uppercut-turn) and the fall's cap (ult.littlemac.uppercut-fall) are in |

## Ness

| move | scenario | suite compares | open before -> after | what the windows hide |
|---|---|---|---|---|
| PK Fire in the air into Fox (new) | sp_ness_w42g_pkfire_air | whole 700 but the spark's place 360 .. 365 | 6 -> 0 | the spark's made place, 0.01 / 0.077 off (ult.ness.fire-air-place) |
| PK Thunder in the air steered into Fox (new) | sp_ness_w42g_pkthunder_air | whole 760 but the head's ground flag at 362 | 417 -> 1 -> 0 | one tick of an article flag |
| PK Thunder off the right edge, steered back (new) | sp_ness_w42g_thunder_ledge | to 509 of 900 | 501 -> 167 (open) | the fall that ends the air Thunder (ult.ness.thunder-end-fall), and a late hit at 870; the right-facing head's z sign is in (ult.ness.thunder-z) |
| PK Flash at point blank (new) | sp_ness_w42g_flash_close | whole | 0 | nothing |

## Ganondorf

| move | scenario | suite compares | open before -> after | what the windows hide |
|---|---|---|---|---|
| Wizard's Foot into a shield (new) | sp_ganon_w42g_foot_shield | whole 700 | 10 -> 0 | nothing (ult.ganon.kick-shield) |
| Dark Dive at a shield (new) | sp_ganon_w42g_dive_shield | whole | 0 | nothing |
| Flame Choke with the stick away from Fox (new) | sp_ganon_w42g_choke_back | whole 800 | 0 | nothing |

## Wario

| move | scenario | suite compares | open before -> after | what the windows hide |
|---|---|---|---|---|
| Corkscrew on the floor (new) | sp_wario_w42g_corkscrew_hit | whole 700 | 373 -> 0 | nothing (ult.wario.corkscrew-start) |
| Corkscrew in the air into Fox (new) | sp_wario_w42g_corkscrew_air | to 364 of 700, boxes' positions ignored | 357 -> 337 (open) | the boxes' depth over Fox from 349, Fox's flinch clip and the last hit's box from 365 (ult.wario.corkscrew-air-open) |
| Chomp on the floor, bitten three more times (new) | sp_wario_w42g_chomp_hit | whole 760 | 0 | nothing |
| Chomp in the air (new) | sp_wario_w42g_chomp_air | whole 700 | 0 | nothing |
| Waft held 230 ticks on the floor (new) | sp_wario_w42g_waft_hit | whole 800 | 4 (hurtboxes) -> 0 | nothing |
| Waft held in the air over Fox (new) | sp_wario_w42g_waft_air | to 357 of 700 | 357 -> 342 (open) | Fox's SLIP from 358 (ult.wario.waft-slip) |

**Proposed specials level** (data/ is not edited): Little Mac `approximate` -> `verified` for the counter, the Straight Lunge, the Haymaker, the Uppercut and the
KO Punch (ground and air, with the windows above); Ness `approximate` -> `verified` for PK Flash, PK Fire (ground and air), PK Thunder (ground, air hold) and the
PSI Magnet, with the air Thunder's end fall open; Ganondorf `approximate` -> `verified` (every special, ground, air, edge and shield, has a whole-script
scenario but the KO hit's flinch clip); Wario stays `approximate` for the Waft hit in the air (SLIP) and the air Corkscrew's hit loop, `verified` for the rest.
