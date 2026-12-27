# Normals audit: Terry (Dolly), Banjo and Kazooie (Buddy), Joker (Jack) (wave 46, task 62e)

Three fighters with specials scenarios (Terry 9, Banjo and Kazooie 18, Joker 18) and no normals or throws. Daisy already has the whole `sp_daisy_nrm_*` set (waves 42-43), so
no new scenario was made for her. 38 scripts (`tests/ultimate/sp_<fighter>_nrm_<moves>.txt`, one to three moves each, inputs only) were made by `tools/ult/ultnrm.py --strict`
(dash or walk to a stand-off the sim chose, attack an idle Fox, wait for both to stand still) and recorded in ONE Eden session (38 scripts, about 25 s each, the lock held
for the session). Terry's four throws were made by hand from the same generator because the sim's own throw never finished (see below); the sim could not size them.
First comparison: 8 of 38 equal. Now 38 of 38 pass: 9 whole, 29 with the windows named below (`tools/suite.sh`, arms "wave 46e"). Every scenario ignores `hurtboxes.*`.

Specials level proposed (data/ is not edited): Terry, Banjo and Kazooie and Joker stay `approximate`. Terry's `status` ("unverified") could move toward a verified
level for the ground set: jab, forward tilt, up / down tilt, dash attack, forward smash and up / down smash, nair / fair, dair and all four throws now compare with only
the windows below; his up air and back air have no scenario (the generator found no stand-off with a clear hit on the floor against idle Fox).

Not covered: up air for all three, Terry's back air, Banjo and Kazooie's and Joker's pummels beyond the one in the grab scripts, Joker with Arsene (the existing
`sp_jack_arsene_*` scenarios cover his normals, smash, air and specials), Terry's Power Geyser / Buster Wolf (they need the Go gauge or the low-health state; not recorded).

## What the comparison found

| Cause | Scenarios | State |
|---|---|---|
| Terry's strength answer (native code, flag 0x2100000D writes int 0x11000005) also ran in the common THROW status, which reads that int as its motion hash: his throws played no clip and the held fighter hung at the root (claim ult.dolly.throw-flag) | 4 Terry throws | fixed: the throws never ended in the sim before; now 12 / 21 / 12 / 11 differing records, all windowed (below) |
| The common grab holds the victim in the high pulled / wait motions for Terry and Joker too (cap_holder_hi, claim ult.sword.capture-hi) | 8 grabs | fixed: 73 / 82 / 73 / 72 and 64 / 64 / 66 / 64 differing records -> windows only |
| Terry's idle Wait turns to the revived Fox behind him (claim ult.dolly.turn-auto-refresh, Kazuya's rule) | sp_dolly_nrm_fsmash | fixed: 60 -> 0 differing records |
| Banjo and Kazooie's down air holds the gravity at -0.08 and dives at -3.8 a record late (claim ult.buddy.dair-gravity-hold, Ridley's rule) | sp_buddy_nrm_dair_bair | fixed: 265 -> 119 differing records (compared to 619 now) |
| Banjo and Kazooie's down throw lets the victim go into BURY (claim ult.buddy.throw-bury) | sp_buddy_nrm_grab_d | fixed: state and hit equal; the place stays open |

## Open (windows, each names a divergence)

| Divergence | Scenarios | What the window hides |
|---|---|---|
| ult.w46e.walk-attenuation | 8 Terry scripts | anim rate / frame and the walk's speed for the first 10 walking records (<= 1.9%) |
| ult.w46e.jostle-depth | 4 Terry scripts | hitbox z 0.1 off while the fighters jostle, Fox's z |
| ult.grab.finish-camera-event (extended) | 3 Terry, 4 Joker, 1 Buddy throws | one dry-run damage event one record before the throw's hit |
| ult.w46e.ko-place | dashatk of Terry and Buddy, Terry's down smash | the dead body's first step (compared up to it) |
| ult.w46e.bair-stop-creep | sp_buddy_nrm_dair_bair | from 619: the air creep through the back air's stop |
| ult.w46e.dsmash-end | sp_buddy_nrm_dsmash | from 514: the down smash ends a record early in the game |
| ult.w46e.jab-100 | sp_buddy_nrm_jab | from 484: the rapid jab out of a buffered tap |
| ult.w46e.multihit-stall | sp_buddy_nrm_usmash | from 456: the 0.25 stall after each repeated hit |
| ult.w46e.dthrow-place | sp_buddy_nrm_grab_d (to 541), grab_u | Fox's place under the down / up throw; the bury motion |
| ult.w46e.throw-double | sp_buddy_nrm_grab_f, grab_u | the forward / up throw's first hit event |
| ult.w46e.fsmash-box, ult.w46e.ftilt-box | Buddy's forward smash and tilt | two records of one hitbox pose |
| ult.w46e.utilt-launch | sp_jack_nrm_utilt | one-float-step launch records |
| ult.hit.damage-motion-redraw / ult.hit.hurtbox-pick / ult.jostle.box (existing) | Joker's back air, neutral / forward air, dash attack | Fox's flinch motion, the hurtbox named by a second hit, jostle pushes |

## Scripts and results
Terry: dashatk, ftilt, jab, fsmash (whole), dair (whole), nair_fair, utilt_dtilt, usmash_dsmash, grab_f / b / d / u.
Banjo and Kazooie: dashatk, ftilt, dtilt (whole), jab, fsmash, dsmash, usmash, nair (whole), fair (whole), dair_bair, grab_f / b / d / u.
Joker: dashatk_fsmash, ftilt (whole), dtilt (whole), jab (whole), utilt, usmash_dsmash (whole), nair_fair, dair_bair, grab_f / b / d / u.
