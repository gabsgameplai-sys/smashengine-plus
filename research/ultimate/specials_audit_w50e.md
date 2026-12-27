# Normals, throws and specials audit: Pyra, Mythra, Giga Bowser, Dr. Mario, Wii Fit, Pichu (wave 50, task 66e)

The six fighters with the fewest `sp_*` scenarios that waves 42 .. 49 had not covered (Pyra and Mythra 11 and 14, Giga Bowser 11, Dr. Mario and Wii Fit 17, Pichu 18 (a four-way tie at 18 with
Lucario, Villager and Rosalina: Pichu was taken); the three Mii fighters have no recording at all, the match never starts for them: 33b / 63a). 59 scripts (`tests/ultimate/sp_<fighter>_nrm_<moves>.txt`
from `tools/ult/ultnrm.py --strict --ptrace`, and 16 `sp_<fighter>_w50e_<special>.txt` written by hand from the existing hit scripts) were recorded in ONE Eden session (59 scripts, headless, 29 minutes
of lock) after one 4-minute hold for the six idle pair recordings (1500 ticks each). Pyra 11, Mythra 12, Dr. Mario 10, Wii Fit 10, Pichu 12, Giga Bowser 4 (its normals were covered by wave 42d: ultnrm
found no stand-off for any of them against an idle Fox, the huge hurtbox overlaps everything at once).

First comparison (the scripts of Pyra and Mythra need `#! bodies`, without it the sword article is missing from the sim: 17775 differing of 50158): 17 of 59 equal, 8592 differing ticks; after the fixes 17 equal,
8146 differing; with the arms of tools/suite.sh ("wave 50e") all 59 pass, the windows hide 8146 ticks (see below).

Specials level proposed (data/ is not edited): no change. The 16 new specials scripts add the air and shield situations of the six: the air Flame Nova, Dr. Mario's air and shielded Super Sheet,
Wii Fit's shielded Header, air Hoop and a Deep Breathing at Fox equal the game outright (0 differing); Pichu's air Quick Attack and shielded Quick Attack equal; Mythra's shielded Photon Edge and
Pyra's shielded Prominence Revolt differ in the sword articles' later shield hits (ult.w50e.weapon-shield), Mythra's air Lucent Star in the star's rehit (ult.w50e.lucent-star-rehit), Giga Bowser's
four hit scripts from the dash on (ult.w50e.giga-jostle).

## What the comparison found

| Cause | Scenarios | State |
|---|---|---|
| Pyra and Mythra hold the grabbed fighter in the high capture motions (claim ult.w47e.capture-hi, kHiHolders) | 8 grabs | fixed: the pummels and the held motions equal (grab_f 65 -> 1 ticks) |
| Wii Fit's grab: the victim plays capture_*_wiifit_hi from her own folder (claim ult.w50e.wiifit-capture-clip) | 2 grabs | fixed (motion and length); the lift is open (ult.w50e.wiifit-capture-lift) |
| A normal's motion-list intangible window (claim ult.w50e.attack-xlu): Wii Fit's up smash | sp_wiifit_nrm_usmash_dsmash_ftilt | fixed: the 19 body-state records equal |
| Giga Bowser's dash against Fox: the jostle push | 4 specials | windowed to the dash (ult.w50e.giga-jostle; sibling 50b's family) |
| Pyra / Mythra grabs: the sword's item place, the back throw's box, the finish camera event | 7 grabs | field windows (ult.w50e.pyra-grab) |
| Wii Fit's grab lifts the victim at once | 2 grabs | field windows (ult.w50e.wiifit-capture-lift) |
| The finish-camera dry-run event of Dr. Mario's and Pichu's throws | 4 grabs | field windows (ult.w50e.grab-finish-event) |
| Pichu's throws: the held fighter's pull and landing | 1 | field windows (ult.w50e.pichu-grab-pull) |
| Mythra's air on a launched Fox names the ground-mask box (as Bayonetta's Afterburner) | sp_elight_nrm_nair_fair | windowed to 463 (ult.w50e.nair-box-situation) |
| The sword articles' re-hits on a shield | 2 | windowed (ult.w50e.weapon-shield) |
| Lucent Star's rehit in the air | 1 | windowed (ult.w50e.lucent-star-rehit) |
| SLIP_DAMAGE's ground slide (Pichu's forward tilt trips Fox) | 1 | windowed (ult.w50e.slip-damage; the known shared gap) |
| Jostle push of the two bodies first | 8 | windowed (ult.w50e.jostle-first; 50b) |
| The victim's facing as the stop ends | 3 | field windows (ult.w50e.victim-facing) |
| One-record jump control, pos_prev of new boxes, hitstun float steps | 9 | field windows (ult.w50e.stop-step, .pos-prev, .hitstun-float) |

Not covered: Giga Bowser's normals (no stand-off), Pyra's / Mythra's / Dr. Mario's / Wii Fit's / Pichu's back air where the script of the pair had none (see the scenario names: a move not in a name had
no clear stand-off in the sim). The specials covered by older scenarios (Pyra 11, Mythra 14, Giga Bowser 11, Dr. Mario 17, Wii Fit 17, Pichu 18) were not re-recorded.
