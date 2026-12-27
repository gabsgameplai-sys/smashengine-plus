# Wave 50e windows, second pass (wave 51, task 67f)

Task 67f reopened the windows that wave 50e left (divergences `ult.w50e.*`), with the traces of that wave (no new recordings: the idle-pair stand-offs of Giga Bowser's normals still never clear the
0.3 overlap rule, `ultnrm.py koopag --strict` finds no candidate against Fox or Mario, so wave 42d's scenarios remain its normals coverage).

| Cause | Scenarios | Differing ticks before -> after (suite windows removed) | State |
|---|---|---|---|
| SLIP_DAMAGE by an electric box took the electric stop (off the floor, damage_elec) and the victim's own stop (claim ult.w51f.slip-elec) | sp_pichu_nrm_ftilt | 87 -> 0 | fixed, window and `ult.w50e.slip-damage` gone |
| An electric hit keeps the old reaction count through its stop when the victim is in DAMAGE / DAMAGE_AIR, and the stop's motion is the level's (claim ult.w51f.elec-keep-count) | sp_pichu_nrm_dair_bair | 118 -> 90 (the window now starts at 606) | fixed to 605; `ult.w51f.elec-flight-launch` open |
| The sword articles' shield contacts: logged bare event, one per tick, both boxes' damage, the sword's stop, the clone's owner stop without the shield factor and no owner push, the push by the weapon's facing (claim ult.w51f.sword-shield) | sp_eflame_w50e_shield, sp_elight_w50e_shield | 284 -> 0 and 297 -> 0 | fixed, windows to-tick gone, `ult.w50e.weapon-shield` gone |
| Wii Fit's grab lifts the victim in the pull's second record (claim ult.w51f.wiifit-lift) | sp_wiifit_nrm_grab_f_grab_d, _grab_u_grab_b | ground / jumps_used / situation / pos y at 479 equal; 480 on still open | partly fixed (`ult.w50e.wiifit-capture-lift` narrowed) |

Left open (reported, not retuned): Giga Bowser's dash jostle (the first push is 1.1788 in the game, 1.2724 in the sim: wave 50b / 51a's shared code); Lucent Star's second hit (the air special's
own fall differs from the first hit: vel.gravity +0.8 in the game at 345, -0.96 in the sim, found in the neutral-special status, not the article: the game script condition MotionModule::is_changing
is not evaluated either, an effects script); Mythra's nair box on a launched fighter (`ult.w50e.nair-box-situation`: the game tests the ground mask for three records after the fighter left the floor,
no pattern from one sample); Pichu's forward throw release place (+0.19 x, +1.17 y from the sim's at 545); the Pyra / Mythra grab items; the jostle-first, victim-facing, stop-step and pos-prev windows.
