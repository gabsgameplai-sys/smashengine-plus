# Normals, throws and specials audit: Richter, Simon, Toon Link, Wario, Captain Falcon, Jigglypuff (wave 55, task 55c)

The six fighters with the lowest counts of `sp_<fighter>_*` scenarios that waves 42 .. 54 had not covered (the lost wave 54c picked the same six: Richter and Simon 22 each, Toon Link 23, Wario 22,
Captain Falcon 24, Jigglypuff 25; none had a `_nrm_` script). This wave adds the normals and throws (`tests/ultimate/sp_<fighter>_nrm_<moves>.txt`, 55 scripts from `tools/ult/ultnrm.py --strict --ptrace`
against one 1500-tick idle recording per pair) and 17 specials scripts (`sp_<fighter>_w55c_<special>.txt`, shield and air variants of the existing hit scripts): 72 scenarios in all, recorded in two Eden
holds (the six idle pairs and the 17 specials: 11 minutes; the 55 normals scripts: 26 minutes).

| Fighter | Normals / throws scripts | Specials scripts | Not covered (no clear stand-off, or the tool dropped it) |
|---|---|---|---|
| Richter | 11 (dtilt jab, ftilt, dashatk, dsmash, fsmash, dair, nair, grab f / b / d / u) | axe_shield, cross_air, up_shield | up tilt, up smash, forward air, up air, back air |
| Simon | 11 (as Richter, ftilt included) | axe_shield, cross_air, up_shield | the same |
| Toon Link | 8 (dashatk fsmash, usmash dsmash ftilt, utilt dtilt jab, nair, uair dair, grab f, grab d, grab u b) | spin_shield, spin_air, boom_shield | forward air, back air |
| Wario | 9 (dair bair, dashatk fsmash, usmash dsmash ftilt, utilt dtilt jab, nair fair, grab f / b / d / u) | chomp_shield, chomp_air, corkscrew_shield | up air |
| Captain Falcon | 11 (dair, dashatk, fair, fsmash, nair, usmash dsmash, utilt dtilt jab, grab f, b, d, u) | raptor_shield, dive_shield, punch_air | up air, forward tilt, back air |
| Jigglypuff | 5 (dsmash ftilt, dtilt jab, fsmash, nair fair, uair dair bair) | pound_shield, sing_shield | dash attack, up tilt, up smash, the four grabs |

Jigglypuff's grabs, the up smash and the up tilt found no stand-off with an overlap of 0.3 or more against the idle Fox; they are not covered.

First comparison (hurtboxes ignored like every interpreted fighter's, Wario's included for the pose-blend family): 17 of the 55 normals scripts and 4 of the 17 specials scripts equal. After the
fixes below and the windows of tools/suite.sh (`wave 55c`): 72 of 72 pass; 29 normals scripts carry a window (7 end the comparison before their first open difference, 22 carry field windows), 8
specials scripts carry one. The open comparison (`ultdiff --open`) leaves 37 of the 72 differing in at least one record.

Specials level proposed (data/ is not edited): no change for any of the six. Captain's Raptor Boost on a shield (equal), Falcon Dive next to a shield (one float step of the percent), the air Falcon
Punch (equal); Simon's and Richter's Axe on a shield, Cross in the air and Uppercut into a shield (equal behind the held-article window of every Simon scenario); Toon Link's Spin Attack in the air
(equal), on a shield (equal to 363 of 700), Boomerang on a shield (equal behind the held article's window); Wario's Chomp and Corkscrew on a shield (equal), Chomp that bites in the air (open from
344: the victim); Jigglypuff's Pound and Sing on a shield (equal behind the entrance clip's window).

## Rows (first comparison -> after the fixes, no window except where noted)

| Scenario group | Differing records | Cause |
|---|---|---|
| sp_captain_w55c_raptor_shield | 371 -> 0 | a zero-power box on a shield (ult.w55c.zero-power-shield) and the move's flag raised by the shield contact |
| sp_toonlink_w55c_spin_shield | 364 -> 32 (open), 0 with the window | the shield stop of the multi-hit box (ult.w55c.spin-shield-stop); rest ult.w55c.spin-shield-pick |
| sp_toonlink_w55c_boom_shield | 39 -> 23 (open) -> 0 with the held article's window | the boomerang's shield contact: event, stop, turn back (ult.w55c.boom-shield) |
| sp_wario_w55c_chomp_air | 356 -> 356, 0 to 343 | the bite's holder statuses (ult.w55c.wario-bite); the victim is open (ult.w55c.wario-bite-victim) |
| sp_simon_w55c_*, sp_richter_w55c_* | 700 -> 0 (Simon: the entrance prop dropped as in sp_simon_m_*) | the held article's place (ult.simon.holywater), the Uppercut's first record (as sp_simon_uphit), ult.w55c.upper-shield-damage |
| sp_purin_w55c_*, sp_captain_w55c_dive_shield, sp_wario_w55c_chomp_shield / corkscrew_shield | 6 / 6 / 1 / 1 / 1 -> 0 | the entrance clip's first records (as every sp_purin_* script), one float step of the percent, the hurtbox pose-blend family |
| sp_captain_nrm_fair / _dair / _nair | 111 / 101 / 182 -> 0 / 0 / 25 | the aerial's first step up by the jump's Trans y (ult.w55c.captain-air-rebase); rest jostle (ult.w55c.jostle-first) |
| sp_captain_nrm_grab_f / _d / _u, sp_wario_nrm_grab_* | 85 / 91 / 85 and 62 / 72 / 146 / 61 -> 1 / 0 / 1 and 0 / 11 / 85 / 0 | the high capture clip for Captain and Wario (ult.w55c.capture-hi); the finish-camera table (ult.w55c.finish-cam-table); rest ult.w47e.throw-anim-frame, ult.w55c.wario-fthrow-angle |
| sp_simon_nrm_grab_b / _f, sp_richter_nrm_grab_b / _f, sp_captain_nrm_grab_d, sp_wario_nrm_grab_b | 1 each -> 0 | the finish-camera table (ult.w55c.finish-cam-table) |
| sp_simon_nrm_grab_d, sp_richter_nrm_grab_d | 10 each | the down throw's stop (ult.w55c.simon-dthrow-hitlag) |
| sp_toonlink_nrm_grab_* | 8 / 8 / 37 | the hookshot's pull (ult.w52f.hook-short-pull), the throw's event (ult.w55c.toon-throw-event) |
| the other sp_*_nrm_* | see the arms of tools/suite.sh (`wave 55c`) | jostle first (ult.w55c.jostle-first), hitstun float step (ult.w50e.hitstun-float), the stopped attacker's gravity step (ult.w52f.stop-gravity-step), the pose blend of the box (ult.w55c.purin-box-pose), the first flinch status (ult.w55c.toon-utilt-first, ult.w55c.wario-tilt-flinch), a knife-edge (ult.w55c.toon-uair-miss), the back throw's side (ult.w55c.captain-bthrow-lr) |

## What the windows hide

- `ult.w55c.captain-bthrow-lr` hides 184 records (Captain's back throw: Fox's launch the other way); the same fighter's other throws equal.
- `ult.w55c.captain-tilt-lift`, `ult.w55c.toon-utilt-first`, `ult.w55c.wario-tilt-flinch`, `ult.w55c.toon-uair-miss`: the rest of the script after the first open record (244, 648, 612, 526 records); these four are the likeliest to hold a shared rule (the flinch status chosen for the first tilt's hit, the weak launch's floor lift) and are worth the next agent's time.
- `ult.w55c.wario-bite-victim` hides the whole bite (356 records): the bitten fighter's statuses and the mouth constraint are not interpreted.
- Simon's down throw's stop (`ult.w55c.simon-dthrow-hitlag`) hides 10 records per script.
