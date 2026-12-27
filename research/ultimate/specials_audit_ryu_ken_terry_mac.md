# Specials audit: Ryu, Ken, Terry, Little Mac (wave 33a)

Open = `ultdiff SCENARIO --open` (suite windows removed), differing ticks of the whole script; "window" = what tools/suite.sh compares now. "before" = at the start of 49a.

## Little Mac
| move / scenario | open before -> after | suite window | verdict |
|---|---|---|---|
| Straight Lunge, ground, hit, shield (sp_littlemac_ground / _hit / _shield) | 494 / 235 / 136 -> 78 / 37 / 17 | whole script | whole-script; left: hitbox pos_prev of a new hitbox, Fox hitstun one float step |
| Jolting Haymaker tap / hold (sp_littlemac_side_hit / _long) | 381 -> 365 (Fox's damage clip from 343) | to 342 | Mac equal through the hit, stop, landing; Fox plays damage_hi_3 for the game's damage_n_3 (hurtbox pick, shared) |
| Rising Uppercut (sp_littlemac_uphit) | 58 -> 1 | whole script | whole-script (first record's shown carry ignored) |
| Slip Counter (sp_littlemac_counter, _ctr_ftilt) | 472 / 469 -> 18 / ~20 | counter whole; ctr_ftilt to 330 | Mac equal; open: the attacker's half-rate slow (ult.counter.slip-open) |
| air specials (sp_littlemac_air) | 818 -> ~780 | to 450 | the lunge contacts Fox a tick early at 451 (contact test), open |
| KO Punch / KO meter (sp_littlemac_ko3, 50h re-record; sp_littlemac_ko to 335) | 1056 -> **0** (windows below) | whole script | **verified**: the KO Punch (481 at 1101, 482 at 1220, the hit at 1272, Fox at 37.8 percent) equals the game's. The first recording lost Fox's inputs because the game's CPU port does not see a press that falls inside a hit stop (the sim does); ko3 holds A 14 ticks every 30. Hidden: Fox's jab string 464 .. 1099 (the game keeps jabbing on the held A), the jab boxes' places, motion names, one float step of Fox's hitstun |
| Straight Lunge charge levels, air Uppercut, air Slip Counter | none | none | no scenario |

## Terry
| move / scenario | open before -> after | suite window | verdict |
|---|---|---|---|
| Power Wave (sp_dolly_wave_near, sp_dolly_art) | 0 / 1 | whole | whole-script (the 510 landing tick ignored) |
| Burn Knuckle ground / dash hit (sp_dolly_ground, _hit) | 1 / 262 | ground whole; hit to 342 | jostle contact at 343 (ult.dolly.lunge-jostle) |
| Burn Knuckle air + hit (sp_dolly_airhit) | 279 -> 251 | to 548 | hit stop, rest step and landing now equal; from 549 the air Crack Shoot start (ult.dolly.air-lw-start, open) |
| air back special (sp_dolly_air) | 713 -> ~390 | to 766 | equal to 766 (was 546) |
| command inputs 236B / 214B / 623B (sp_dolly_cmd) | 493 -> 267 | to 586 | the first two commands equal; the Power Dunk's ending from 587 differs |
| Crack Shoot from a dash (sp_dolly_crack) | 341 -> 151 | to 579 | whole until the dummy's turn at 580 |
| Rising Tackle (sp_dolly_uphit) | 70 | to 352 | launch x 1.7% (ult.dolly.uphit-launch-x) |
| Buster Wolf, Power Geyser, Power Dunk hit | none | none | no scenario |

## Ryu and Ken (50h)
| move / scenario | open before -> after | suite window | verdict |
|---|---|---|---|
| Hadoken, Tatsumaki, Shoryuken, Focus Attack release (sp_ryu_art / _ground, sp_ken_art / _ground) | 120 / 180 / 120 / 174 (windows to 640) -> **0** | whole script | **verified**: the Focus Attack's release came a tick early because the decision sits in the uniq process (FN_UNIQ) of SPECIAL_LW, which reads STATUS_FRAME one lower like the exec line (ult.ryu.focus-release) |
| away runs (sp_ryu_away, sp_ken_away) | 319 -> **0 to 726** | to 726 | equal to Fox's respawn at 727, where Ryu turns to face him by himself (TURN_AUTO 484, ult.ryu.turn-auto, open; shared with Terry and Kazuya, ult.demon.turn-auto) |
| Focus Attack level 1 tap / level 2 / level 3 (sp_ryu_focus1 / sp_ryu_focus / sp_ryu_focus3) | 230 / 299 / 66 -> **0 / 0 / 0** | whole script | **verified** (hurtboxes ignored): SAVING_DAMAGE crumple (status 0x148, kinetic 28) from set_attack_level, the attr's knockback (x0.8838 on the percent part, ult.ryu.focus-kb) and the stun frames (floor(damage x 3.06), ult.ryu.focus-stun; both fits of three recordings) |
| Hadoken hit / strength / Shoryuken hit / command (sp_ryu_hit, _hadohit, _strength, _uphit, _cmd, _air, sp_ken_*) | as 38a | as 38a | unchanged |
| jab, tilts, smash, Ken's quick step / run, Denjin Charge, Ken's down special | not simulated | none | their statuses are not run by the interpreter ("broken"); not worked |

## Shared blockers (reported, not retuned)
the hurtbox pick for the damage clip (damage_n vs damage_hi); the new hitbox's first-record pos_prev; the attacker slow of counters; the hit-stop knife-edge landing tick.

## Wave 35c update (2026-11-06)

Ryu and Ken's TURN_AUTO is in (ult.ryu.turn-auto, **fitted**: by hand, their modules carry no WAIT script): sp_ryu_away / sp_ken_away equal the game over the whole 960 ticks but Fox's 1.2 percent KO hit at 910
(ult.pikachu.ko-damage), 233 / 232 -> 50 / 50 open ticks, both turns (727 on Fox's revival, 829 out of the Shoryuken's landing with PREV_STATUS_KIND 498) on the game's tick. Terry's copy (the lifted lua with the same native)
has no recording. The walk / crouch / dash-back variants are not modelled for Ryu / Ken.
