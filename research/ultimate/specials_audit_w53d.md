# Normals, throws and specials audit: K. Rool, Luigi, Mario, Sonic, Zelda, Robin (wave 53, task 69d)

The six fighters with the lowest counts of `sp_<fighter>_*` scenarios that waves 42 .. 52 had not covered: K. Rool and Luigi (20 each), Mario, Sonic and Zelda (21 each) and Robin (22, the first of
seven fighters at 22 that no earlier wave had taken). Their specials were covered by 20 .. 22 scenarios; this wave adds the normals and throws
(`tests/ultimate/sp_<fighter>_nrm_<moves>.txt`, 53 scripts from `tools/ult/ultnrm.py --strict --ptrace` against one 1500-tick idle recording per pair), the grabs of Luigi and Robin that the tool
found no stand-off for (8 hand-sized scripts `sp_luigi_w53d_grab_<f|b|u|d>`, `sp_reflet_w53d_grab_<f|b|u|d>`) and 17 specials scripts (`sp_<fighter>_w53d_<special>.txt`, shield and air variants of the
existing hit scripts), 78 scenarios in all, recorded in one Eden hold of about 45 minutes (the six idle pairs: 4 minutes).

| Fighter | Normals / throws scripts | Specials scripts | Not covered |
|---|---|---|---|
| K. Rool | 10 (utilt dtilt jab, usmash dsmash, ftilt, dashatk, fsmash, nair fair, dair bair, grab f/d, grab u, grab b) | n_close, n_hold_shield | up air |
| Luigi | 6 (utilt dtilt jab, usmash dsmash ftilt, dashatk, fsmash, nair fair, dair) + 4 hand grabs | up_shield, side_shield, missile_air | up air, back air |
| Mario | 11 (utilt dtilt jab, usmash dsmash, ftilt, dashatk, fsmash, nair fair, uair dair, bair, grab f/d, grab u, grab b) | cape_hit, up_shield, fire_air | none |
| Sonic | 12 (utilt dtilt, usmash dsmash, jab, dashatk, fsmash, nair fair, uair dair, bair, grab f, d, u, b) | spindash_shield, homing_shield, spring_air | forward tilt |
| Zelda | 9 (utilt dtilt jab, usmash dsmash ftilt, dashatk, fsmash, nair fair, dair bair, grab f, d, u/b) | dein_shield, dein_air, nayru_air | up air |
| Robin | 5 (dtilt jab, usmash dsmash ftilt, fsmash, nair fair, dair) + 4 hand grabs | fire_shield, wind_air, thunder_air | dash attack, up air, back air |

First comparison (hurtboxes ignored like every interpreted fighter): 20 of 78 equal, 9976 differing records. After the fixes below and with no window: 28 of 78 equal, 8694 differing records of
60641 compared; the arms of tools/suite.sh (`wave 53d`) hide at most those (50 scenarios carry a window: 20 end the comparison before their first open difference, 30 carry field windows; Zelda's
hurtboxes are ignored like the other interpreted fighters'), 78 of 78 pass.

Specials level proposed (data/ is not edited): no change for any of the six. The new scripts add the shield and air situations: Mario's Cape next to Fox (equal), Super Jump Punch on a shield (equal)
and the air Fireball (equal), Luigi's Super Jump Punch and Green Missile on a shield and in the air (the air special's momentum carry is open: ult.w53d.air-special-carry), K. Rool's Blunderbuss
next to Fox and held into a shield (equal but the ball article is not made), Sonic's Homing Attack and Spin Dash on a shield and the air Spring Jump (open items below), Zelda's Din's Fire on a
shield (equal) and Din's Fire / Nayru's Love in the air (the momentum carry), Robin's Arcfire on a shield, Elwind and Thunder in the air (Thunder equal; the other two open).

## Rows (first comparison -> after the fixes, no window)

| Scenario group | Differing records | Cause |
|---|---|---|
| sp_luigi_w53d_grab_f / _b / _u / _d | 203 / 143 / 143 / 143 -> 6 / 6 / 1 / 7 | Luigi's grab names (catch_l ...), the one-record pull, the pull's first step: claims ult.w53d.luigi-grab-motions, ult.w53d.luigi-pull; rest: ult.w53d.luigi-pull-step, ult.w53d.finish-cam-stop |
| sp_krool_nrm_grab_b / _u / _f_grab_d | 67 / 214 / 316 -> 0 / 148 / 145 | K. Rool holds the victim high (ult.w53d.capture-hi-krool), the dry-run table (ult.w53d.finish-cam-table); rest: ult.w53d.finish-cam-stop (up throw), ult.w53d.edge-fall |
| sp_reflet_w53d_grab_f, sp_zelda_nrm_grab_u_grab_b | 1 / 95 -> 0 / 0 | the dry-run table |
| sp_mario_nrm_grab_f_grab_d / _u | 107 / 13 | Mario's forward / up throw logs the dry run here but not in hits_pummel_throw_f / _u: ult.w53d.finish-cam-mario |
| sp_*_nrm_* normals | see the divergences | jostle push first (7 scenarios), Fox at the floor's end (4), the stopped attacker's gravity step (2), hitstun float step (6), first-box / pose-blend hits (Sonic 3, Robin 1) |
| sp_luigi_w53d_missile_air / _up_shield, sp_zelda_w53d_dein_air / _nayru_air | 363 / 301 / 275 / 301 | the air special's momentum carry (stop energy 0.8 / 0.25 of the run's speed): ult.w53d.air-special-carry |
| sp_luigi_w53d_side_shield | 347 | the Missile's shield recoil: ult.w53d.shield-attacker-push |
| sp_krool_w53d_n_close / _n_hold_shield | 95 each | the ball article is not made: ult.w53d.krool-ball-article |
| sp_reflet_* | dair 98, dtilt_jab 82, fsmash 588, usmash 1229, fire_shield 285, wind_air 45, nair_fair 9 | ult.w53d.robin-* (the landing of the down air, the rapid jab count, the forward smash's box, the up smash's start, Arcfire's shield events, Elwind's article, the first box) |
| sp_sonic_w53d_homing_shield / _spring_air | 241 / 310 | the spring article: ult.w53d.sonic-article |

## Open items

1. The air special's momentum carry (Luigi's Green Missile 0.8, Zelda's Nayru's Love 0.25 of the pre-status run speed on the stop energy, bits 760): needs the kinetic table row of each special
   and a second run speed to fit the factors.
2. Luigi's plunger (the article of his grab and its box): one stand-off recorded; the first pull step's y and the dry-run stop are windowed.
3. Mario's forward / up throws' dry-run event: the two recordings disagree on the same throw (the condition of the macro is not read).
4. Robin: the down air's landing, the rapid jab count (as Min Min's), the forward smash's box pick, Arcfire's shield events and Elwind's first place.
5. Sonic's shield and spring items; the boxes of the back air and the smashes (pose blend).
6. The shared gaps (jostle push first, the floor's end, the stop's gravity step, the hitstun float step) are reported, not retuned.
