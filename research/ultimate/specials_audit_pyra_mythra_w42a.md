# Ultimate: Pyra and Mythra, wave 42 (task 58a)

Audit of 2026-11-08 in the style of specials_audit_pyra_rosalina.md (wave 32). Counts are differing ticks of `tools/ult/ultdiff SCENARIO --open` (every suite window
removed, the global `--ignore 'hurtboxes.*'` kept) against the compared length. Before = the wave 41 base with the held sword (items in state 0) compared; after = this wave.
The base hid every held sword behind `--ignore-if 'items.*.pos:state=0'` / `'items.*.anim_frame:state=0'` (11,292 ticks over the 15 scenarios, window_audit_w41h.md);
those two windows are gone from all 15 scenario lines, and the suite compares the sword's place and clip.

## What was added

| piece | claim | scenarios |
|---|---|---|
| held swords (Pyra's 588, Mythra's 593) at the owner's HaveR after the fighter's motion, playing the 20-frame idle clip, standing in the owner's hit stop | ult.eflame.esword-held-place, ult.eflame.esword-held-clip | every Pyra / Mythra scenario |
| a Photon Edge clone's sword on the clone's HaveR over the slash clip (the weapon folder's clips on the fighter's skeleton) | ult.elight.esword-clone-hand | sp_elight_art, _airs, _shit, sp_elight_w42a_chain |
| `AttackModule::attack_data` / `AttackData::store_l2c_table` offset_: Lucent Star's boxes 1 .. 3 spread along the blade (the hitbox windows 360-420 are gone) | ult.elight.attack-offset | sp_elight_art, _hold, _airs, sp_elight_w42a_chargehit |
| Lucent Star / Flame Nova charge: set_power_mul_status(1 + c (power_up - 1)) | ult.elight.charge-power | sp_elight_w42a_chargehit |
| the standing speed multiplier in a hit stop's creep (air Ray of Punishment 2.312, not 1.542) | ult.elight.air-ray-mul | sp_elight_w42a_airup |
| a swap out of a slide / dash keeps the slide | ult.elight.swap-slide | sp_eflame_w42a_swapdash, sp_elight_w42a_swapdash |

## Scenarios recorded (one Eden batch, 9 scripts, 251 s after a 10-minute queue)

| scenario | what it covers | open ticks | suite compares | what the window hides |
|---|---|---|---|---|
| sp_eflame_w42a_slow | Prominence Revolt, stick eased out (not flicked) toward Fox, from a walk: the un-flicked flight, spin, hits | 390 of 800 | to 413 | the spin's first hit lands 8 ticks late in the sim (a 0.009 knife-edge on Fox's hurtbox 7, ult.eflame.rotate-edge) and Fox's reaction and the later hits follow |
| sp_eflame_w42a_slowair | the same in the air | 367 of 800 | to 438 (hitlag_attacker 422-432 garbage) | the third hit (442) is missed by the same 0.01 contact; the sword's flight and two hits equal |
| sp_eflame_w42a_swapdash | the swap to Mythra out of a dash | 11 of 800 | whole | the limbo ticks 329-334 (uninitialised object), the first record's sum and mask (335) |
| sp_elight_w42a_swapdash | the swap to Pyra out of a dash | 477 of 800 | whole but items from 335 | the game lists an element_changer item in the limbo and Pyra's sword from 335 (ult.elight.swap-dash-items) |
| sp_elight_w42a_chain | Photon Edge and four more taps of B: five clones and their swords | 4 of 800 | whole | nothing (ticks 0-3) |
| sp_elight_w42a_airhit | a jump and Photon Edge next to Fox | 447 of 800 | to 360 | the clone's sword hit at 361 names another box (ult.hit.hurtbox-pick) |
| sp_eflame_w42a_airuphit | a jump and Blazing End next to Fox | 418 of 800 | to 385 | the first hit names another box (ult.hit.hurtbox-pick); Fox stays on the floor in the game |
| sp_elight_w42a_airup | a jump and Ray of Punishment | 9 of 800 | whole but 362-363 pos_prev, 400 box names | the box the start's stop held, the shot's hit names another hurtbox |
| sp_elight_w42a_chargehit | Lucent Star held 60 ticks next to Fox | 11 of 800 | whole but 332-333, 421-424 boxes | the hold's boxes start a tick early (as sp_elight_hold); the release's boxes follow the sword's pose |

## Existing scenarios, before -> after (open ticks, held swords compared)

| scenario | before | after | what is left |
|---|---|---|---|
| sp_eflame_hold | 761 of 800 | 4 | ticks 0-3 (the entrance) |
| sp_eflame_airs | 534 of 560 (959 of 1000 open) | 4 of 1000 | ticks 0-3 only: the sword thrown in the air equals the game from 560 on (the 0.787 height was the held sword's place a tick behind the hand; divergence ult.eflame.esword-air closed, the window to 559 gone) |
| sp_eflame_art | 812 | 19 | 0-3, 642 (the swap's first record), garbage hitlag_attacker, the swap's limbo, pos_prev 771-772 |
| sp_eflame_hit | 685 | 337 | Fox's reaction from 369 (the hit pick, ult.hit.hurtbox-pick) |
| sp_eflame_ledge | 674 | 11 | the run start (327-328), KO 456-460 |
| sp_eflame_shit / _uphit | 339 / 339 | 450 / 409 (windowed to 355 / 353) | Fox's reaction after the first hit |
| sp_elight_art | 632 | 11 | the swap's limbo ticks |
| sp_elight_hold | 417 | 10 | 354-355 (boxes a tick early), 417-420 (xlu) |
| sp_elight_airs | 1000 | 14 | 713-716 (KO), the clones' ground flag (6 ticks) |
| sp_elight_air | 377 | 21 | the swap in the air (ult.elight.air-start) |
| sp_elight_ledge | 700 | 10 | pos_prev 411-412, KO 549-552 |
| sp_elight_hit / _shit / _uphit | 328 / 343 / 800 | 219 / 464 / 315 (windowed to 327 / 342 / whole) | Fox's reaction (hit pick); uphit: the run start's gap moves Mythra 0.005 .. 0.05, so her sword over the percent tolerance (windowed 435-626, 689-799) |

## Moves no scenario covers yet

| move | state |
|---|---|
| Pyra's charged Flame Nova hit, released near Fox | the charge path is shared with Mythra's (ult.elight.charge-power) but not recorded |
| Prominence Revolt caught by Pyra in the air, the sword hitting Fox on its return, Fox standing on the catch point | not recorded |
| Photon Edge / Ray of Punishment used as a counter, in a hit, with a shield | not recorded |
| a swap while hit, held in a catch, or on a platform | not recorded |
| Explosive Shot reflected or absorbed | not recorded |

## Proposed specials level

Pyra and Mythra's neutral, side, up and down specials run on the interpreter and compare to the tick on the floor and in the air up to the first hit on Fox; the
swords' places, clips and the clones are verified. The Fox reaction after the first hit of the close-up moves is the shared hit pick (ult.hit.hurtbox-pick) and the
knife-edge contact of the spinning sword. Proposed: `verified` for movement, sword articles and the swap; `partial` for the hit reactions. data/ is not edited.

## Shared blockers met (not retuned)

The box pick of a first hit on Fox (ult.hit.hurtbox-pick, three more scenarios), the run start's first step (ult.run-start; 0.005 .. 0.05 on Mythra's sword over a long
run), the air swap's gravity start (ult.elight.air-start), the KO stop cut. NETPLAY_BUILD_ID: **needed** (the held swords' clip and place, the clone sword's place, Lucent Star's boxes, the creep multiplier and the swap slide all change sim state of the Pyra and Mythra scenarios; no field was added to UltExt).
