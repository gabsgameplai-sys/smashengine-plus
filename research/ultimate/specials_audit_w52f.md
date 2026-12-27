# Normals, throws and specials audit: Ike, Peach, Pikachu, R.O.B., Young Link, Donkey Kong (wave 52, task 68f)

The six fighters ranked 7th to 12th by the count of `sp_<fighter>_*` scenarios once Lucario, Murabito and Rosalina (18 each) and Duck Hunt, Sephiroth and Ganondorf (19 each, wave 51e) were
taken: Ike, Peach, Pikachu, R.O.B. and Young Link (19 each) and Donkey Kong (20). Their specials were covered by 18 .. 20 scenarios each before; this wave adds the normals and throws
(`tests/ultimate/sp_<fighter>_nrm_<moves>.txt`, 49 scripts from `tools/ult/ultnrm.py --strict --ptrace` against one 1500-tick idle recording per pair) and 20 specials scripts
(`sp_<fighter>_w52f_<special>.txt`, written by hand from the existing hit scripts: shield and air variants), 69 scenarios in all, recorded in two Eden holds (the idle pairs, 4 minutes for six;
the 67 scripts, 33 minutes; two more scripts, 2 minutes).

| Fighter | Normals / throws scripts | Specials scripts | Not covered (no stand-off found in the sim) |
|---|---|---|---|
| Ike | 9 (utilt dtilt jab, usmash dsmash, dashatk, fsmash, nair fair, dair, grab f/d, grab u, grab b) | erupt_shield, quick_air, aether_air | forward tilt, up air, back air |
| Peach | 8 (utilt dtilt jab, usmash dsmash ftilt, dashatk fsmash, fair, dair bair, grab f/d, grab u, grab b) | parasol_hit, parasol_air, parasol_shield | neutral air, up air |
| Pikachu | 7 (utilt dtilt jab, usmash dsmash, dashatk fsmash, nair fair, dair bair, grab f/d, grab u/b) | qa_shield, qa_shield2, qa_air, thunder_shield | forward tilt, up air |
| R.O.B. | 8 (utilt dtilt jab, usmash dsmash ftilt, dashatk fsmash, nair fair, dair bair, grab f/d, grab u, grab b) | spin_shield, gyro_air, beam_air | up air |
| Young Link | 11 (utilt dtilt, usmash dsmash ftilt, dashatk, fsmash, jab, nair fair, uair dair, bair, grab f, grab d, grab u/b) | spin_shield, spin_air, boom_shield, boom_stand_shield | none |
| Donkey Kong | 6 (utilt dtilt jab, dsmash ftilt, dashatk, fsmash, nair fair, dair) | side_shield, spin_air, slap_shield | up smash, up air, back air, all four grabs (the cargo scenarios cover the throws) |

First comparison (hurtboxes ignored like every interpreted fighter): 18 of 67 equal, 9860 differing records. After the fixes below and with no window: 19 of 67 equal, 8765 differing records in the 67 first ones (the two later scripts add 515); the arms of tools/suite.sh ("wave 52f") make all 69 pass and hide 9280 of the 48782 compared records (26 scenarios compare to the record
before their first open difference, 24 carry field windows, 19 are whole).

Specials level proposed (data/ is not edited): no change for any of the six. The new scripts add the shield and air situations: Ike's Eruption on a shield (equal), Ike's air Quick Draw and Aether
(the hit, the slash's end stay in ult.ike.quickdraw-contact; Aether equal but one sweep start), Peach's Parasol on Fox and in the air (equal to the hitstun's float step), Young Link's Spin Attack on a
shield (equal after this wave) and in the air (equal), R.O.B.'s Robo Beam in the air and Arm Rotor on a shield (open items below), Pikachu's Thunder on a shield and Quick Attack into a shield
(open items), Donkey Kong's Spinning Kong in the air (one record) and Hand Slap on a shield (open). The Young Link and Pikachu hookshot / Quick Attack scenarios are where the table fits do not reach.

## What the comparison found

| Cause | Scenarios | State |
|---|---|---|
| Ike and Peach hold the grabbed fighter high (claim ult.w52f.capture-hi) | 6 grabs | fixed: the pulled / wait / damage motions equal (68 / 65 records -> 1 / 3 for the up throws) |
| Multi-hit boxes with a 0.2 hit stop multiplier on a shield (R.O.B.'s Arm Rotor, Young Link's Spin Attack; claim ult.w52f.shield-multihit-stop) | 2 | fixed for Young Link (301 -> 0); R.O.B.'s equals to 362 (ult.w52f.rotor-shield) |
| Kinetic type 101 attackers (Arm Rotor, Parasol) and Quick Attack's second dash are not pushed by a shield (claims ult.w52f.shield-push-101, ult.w52f.qa-shield-push) | 4 | fixed |
| A standing victim tumbled into the floor bounces up at 0.8 (claim ult.w52f.ground-spike-reflect) | sp_peach_nrm_utilt_dtilt_jab | fixed: 355 -> 9 records |
| Jostle push first, a few percent off | 13 | windowed (ult.w52f.jostle-first; family of ult.w50e.jostle-first) |
| Fox at the floor's end / off the stage | 6 | windowed (ult.w52f.edge-fall) |
| The attacker's gravity step around a hit stop | 3 | windowed (ult.w52f.stop-gravity-step) |
| Young Link's hookshot pull at a short distance | 3 grabs | windowed (ult.w52f.hook-short-pull); the pull table needs more distances |
| Pikachu's forward throw hits take the plain-hit path | 1 | windowed (ult.w52f.pikachu-throw-hits) |
| Quick Attack into the floor / with an article at the ledge | 3 | windowed (ult.w52f.qa-floor, ult.w52f.qa-shield) |
| R.O.B.'s up throw one-record stop, victim motion, beam height, air Gyro, rotor's back-arm push | 5 | windowed (one divergence each) |
| Young Link's jab chain and boomerang on a shield | 3 | windowed (ult.w52f.younglink-jab, ult.w52f.boom-shield) |
| Donkey Kong's Hand Slap on a shield, first boxes (Spinning Kong, Aether) | 3 | windowed (ult.w52f.slap-shield, ult.w52f.first-box) |
| Peach's Parasol end hit: the tumble's landing | 1 | windowed (ult.w52f.tumble-landing: the open DamageFly landing) |
| One float step on Fox's percent after a throw, one motion frame of the held fighter, the hitstun float, the victim's facing | 8 | windowed (ult.w47d.float-step, ult.w47e.throw-anim-frame, ult.w50e.hitstun-float, ult.w50e.victim-facing) |

Not read (each divergence says so): the shield stop of Donkey Kong's slap boxes, the one-record stop of R.O.B.'s up throw, Pikachu's throw script, the air Gyro's generation, the boomerang-on-shield
contact. Not recorded: a Young Link grab at another distance (the pull rule), Pikachu's Quick Attack at the ledge without a shield.
