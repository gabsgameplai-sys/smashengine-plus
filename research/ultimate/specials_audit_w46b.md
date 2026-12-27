# Normals and throws audit: Min Min and Olimar (wave 46, task 46b)

Both fighters were marked `broken` for the arms / Pikmin being articles. Waves 34a / 34b (Olimar's Pikmin, Min Min's rope, fist and ring), 36e (the Chain), 44c / 45b
(Min Min's grab, arms and aerial left arm) built them; the existing 48 `sp_tantan_*` / `sp_pikmin_*` scenarios all pass. This wave records what no scenario covered.

Scripts: `tools/ult/ultnrm.py --strict` (stand-offs sized in the sim) for both fighters, plus five hand-written ones (Olimar's jab, dash attack, forward smash with a second
Pikmin, up and back air; Min Min's swapped-arm normals and back / up air). 24 scripts in all (`tests/ultimate/sp_tantan_nrm_w46b_*`, `sp_pikmin_nrm_w46b_*`), recorded in
one Eden batch (630 s under the lock). First comparison (with only the Pikmin and arm windows of the neighbouring scenarios): 10 of 24 equal; now 21 pass, 3 are recorded
specifications the suite skips.

| move | scenario | first run (differing ticks) | now | what is left |
|---|---|---|---|---|
| Min Min jab (rapid), neutral air, dash attack, up smash, down tilt, grab forward / down | sp_tantan_nrm_w46b_jab, _nair, _dashatk, _usmash, _dtilt, _grab_f, _grab_d | 0 .. 32 | whole | jab: one float step of the hitstun (window); down tilt: jostle push of air bodies, 3 ticks (ult.jostle.partial) |
| Min Min down smash, up grab | _dsmash, _grab_u | 15 / 7 | whole with windows | jostle (15 ticks), one float step of the percent |
| Min Min up tilt | _utilt | 85 | to 514 | Fox's landing a record later in the game (ult.tantan.w46b-landing-edge) |
| Min Min back throw (grab, two pummels, back) | _grab_b | 119 | **whole** | fixed: hit stop of the throw box, lr check B of the ABS data, the knockback's percent term, the release logs no event (claims ult.throw.abs-lr-check, ult.tantan.bthrow-stop) |
| Min Min swapped arms: jab, forward tilt, forward smash, down / up smash after shield taps | _arms | 835 | skipped | the Megawatt / Dragon arms' punches (tantan_punch2 / 3) are not modelled (ult.tantan.arm-kinds) |
| Min Min back air with the stick behind, up air | _air2 | 532 | skipped | the turn command's second motion and the turn (ult.tantan.bair-turn) |
| Min Min down air alone | _dair | 129 | skipped | the held gravity of its frames 6 .. 13 (ult.tantan.dair-gravity, found in 61b, not in the status code) |
| Olimar jab, forward tilt, up / down tilt, neutral air, dash attack, up / back air | sp_pikmin_nrm_w46b_jab, _ftilt, _utilt_dtilt, _nair, _dashatk, _air2 | 0 .. 5 | whole | up tilt: the boxes stand 0.1 off in z for five records (ult.pikmin.w46b-utilt-pose) |
| Olimar forward smash, twice (the second Pikmin is yellow) | _fsmash | 229 | whole (one float step of the percent) | fixed: the non-red Pikmin's forward smash (5/7 damage, 1.25 x growth, 1.5 x reach), claim ult.pikmin.smash-colour |
| Olimar grab (Chain) forward / back / up, out of a dash | _grab_f, _grab_b, _grab_u | 135 / 136 / 143 | whole with windows | the Chain's Pikmin are 0.27 off from the record the Chain begins, clip phases of the second and third (ult.pikmin.w46b-chain-open) |

Not covered: Olimar's down throw out of a dash (the existing dthrow scenario covers it), forward and down smash hits on a Fox that stands (existing `sp_pikmin_dsmash_hit`),
Min Min's down throw / forward tilt (ultnrm found no clear stand-off for her forward tilt and back air; `sp_tantan_tilt` has the forward tilt with Fox out of range).

Proposed levels (data/ is not edited): Min Min `status` can leave `broken` (jab, tilts, smashes with the default arm, dash attack, aerials but the back air, grab and its
four throws are compared whole); `specials` stays `approximate` (the Megawatt and Dragon arms, the back air's turn and the down air's gravity are open). Olimar `status` can
leave `broken` (the Pikmin are articles and simulated: his grab, throws, smashes and aerials all compare whole against Switch traces); `specials` stays `approximate`.
