# Wave 43h audit: normals and throws of Cloud, Bowser, Pit, Inkling and Ridley

Recorded 2026-11-08 in two headless Eden batches (80 scripts, then the 7 aerial scripts whose first scan took the attack on the ground); 79 scenarios remain. Each script dashes toward an idle Fox on Final
Destination and runs one move family: `sp_<fighter>_m_<move>` for `cloud`, `koopa` (Bowser), `pit`, `inkling`, `ridley`. The stand-off of every script was found in the sim
against the SAME fighter (the dash is released at the earliest tick the move hits plus a margin of a fifth of the hitting range, 2 to 6 ticks; an aerial's attack delay is
the one with the widest hitting range and must be pressed in the air). Moves: jab chain (`jab`), up / down / forward tilt (`tilt_u`, `tilt_d`, `ftilt`), dash attack
(`dashatk`), forward smash (`fsmash`), up smash then down smash (`smash_ud`), neutral / forward / back / down / up air (`air_n`, `air_f`, `air_b`, `air_d`, `air_u`),
grab with two pummels and the forward throw (`grab_f`) and the back / down / up throws (`grab_b`, `grab_d`, `grab_u`). "Whole" = compared to the end of the run; windows are named in
divergences.toml and tools/suite.sh. Hurtboxes are left out as in the other `sp_*` arms (pose blend family); the Inkling scenarios also leave the items key out
(ult.inkling.dash-squid).

| Fighter | Scenarios | Differing ticks before -> after | Window left (what it hides) |
|---|---|---|---|
| Cloud | jab, tilt_u, tilt_d, ftilt, dashatk, air_f | 1, 0, 0, 0, 0, 0 -> 0 (jab: one jostle record) | jab: `vel.jostle` 420 (ult.jostle.pose-box) |
| Cloud | air_b, air_n, air_u | 1, 9, 0 -> 0 | air_b / air_n: the jostle records 420 / 471 .. 479 and Fox's z that follows; air_u: none (re-recorded as a real up air) |
| Cloud | fsmash | 7 -> 0 | to 600: Fox is KO'd a record earlier in the game (ult.simon.ko-late) |
| Cloud | smash_ud | 254 -> 0 | to 428: the up smash's START ends a record later in the game and the boxes of frames 14 and 15 come a record apart (ult.acmd.fast-counter) |
| Cloud | grab_b, grab_d, grab_f | 29 / 37 / 74 -> 0 | the catch stop's records (ult.sword.catch-stop-event) |
| Cloud | grab_u | 56 -> 0 | to 461: the thrown place 0.61 in x off (ult.cloud.uthrow-place) |
| Bowser | jab, tilt_d, ftilt, dashatk, fsmash, grab_b | 0 -> 0 | none |
| Bowser | tilt_u, smash_ud | 8, 5 -> 0 | jostle 492 .. 497 / 468 .. 469 and the down smash's hitbox pose 561 .. 563 (ult.jostle.pose-box) |
| Bowser | air_n, air_f, air_u, air_d | 129, 139, 47, (re-recorded) 139 -> 0 | to 430 / 426 / 428 / 427: the air jostle (ult.jostle.pose-box), Fox's z from there |
| Bowser | air_b | (re-recorded) 135 -> 0 | to 477: the jostle pushes Fox 0.51 for 0.20 and the game's back air then misses him (the hit is not compared) |
| Bowser | grab_f | 1 -> 0 | the catch stop's event at 536 (ult.sword.catch-stop-event) |
| Bowser | grab_d, grab_u | 11, 137 -> 0 | to 459 / 479: the down throw's thrown place (ult.koopa.dthrow-place) and the up throw's multi-hit events (ult.koopa.uthrow-hits) |
| Pit | jab (rapid), tilt_u, tilt_d, ftilt, dashatk, fsmash, air_f, air_b, air_u | 84 for jab, 0 for the rest -> 0 | jab to 535: Fox leaves the stage edge a record earlier (ult.pit.jab-edge) |
| Pit | air_d | 197 (first scan: a smash) -> 1 -> 0 | the first record of a falling hitbox, 454 |
| Pit | air_n, smash_ud | 6, 2 -> 0 | Fox's flinch clip after another hurtbox (ult.hit.hurtbox-pick); jostle 420 and a falling hitbox's first record |
| Pit | grab_b, grab_f, grab_u | 22, 25, 10 -> 0 | to 471 / 508 / 468: the first throw hit's knockback (ult.pitb.throw-hit, as Dark Pit's) |
| Pit | grab_d | 3 -> 0 | the catch stop (ult.sword.catch-stop-event) |
| Inkling | jab, smash_ud, grab_f | 197 / 200 / 136 -> 0 | to 470 / 539 / 537: the ink the melee hits leave raises later damage (ult.inkling.melee-ink) |
| Inkling | tilt_u, tilt_d, ftilt, dashatk, fsmash, air_n, air_f, air_u, air_d, grab_b, grab_u | 43 .. 128 -> 0 | air_n: one hitbox record's pose (0.27 in y, 478 .. 480); the squid weapon of the dash is left out of every scenario (ult.inkling.dash-squid) |
| Inkling | air_b | 59 -> 0 | the first stopped tick's control / gravity step, 466 .. 474 (ult.hit.air-stop-first-step) |
| Inkling | grab_d | 56 -> 0 | the catch stop (ult.sword.catch-stop-event) |
| Ridley | jab, tilt_u, tilt_d, ftilt, dashatk, fsmash, air_n, grab_b | 0 -> 0 | none |
| Ridley | air_f | 1 -> 0 | the hit's hitbox / hurtbox names, 448 (ult.hit.hurtbox-pick) |
| Ridley | air_d | 197 (first scan: a smash) -> 119 (re-recorded) -> 0 | 465 .. 466: the last air record before the landing (ult.ridley.dair-land); fixed: the -3.8 dive (ult.ridley.dair-gravity) |
| Ridley | air_u | 193 (first scan: a smash) -> 3 (re-recorded) -> 0 | 434 .. 436: the run brake's last root step and the jostle push it moves (shared) |
| Ridley | air_b | 14 -> 0 | the first stopped tick's control / gravity step, 457 .. 470 (ult.hit.air-stop-first-step) |
| Ridley | grab_f | 143 -> 0 | the catch stop's event at 514; the second pummel now restarts (claim ult.input.attack-flag-window) |
| Ridley | grab_d, grab_u | 7, 1 -> 0 | the catch stop (ult.sword.catch-stop-event); the up throw's two same-record events (ult.ridley.uthrow-event) |
| Ridley | smash_ud | 2 -> 0 | the down smash's first hitbox record 434 .. 435 (0.02 units) |

Not recorded because the first scan found no grounded Fox the move can hit: Cloud's down air (a short hop's dair does not reach a standing Fox; the scan's only hitting stand-off
was a one-tick window). The 7 aerials whose first scan took the attack on the ground (the up / down smash by another name: the attack came after the landing) were re-scanned with an
airborne test and re-recorded.

**Proposed specials level** (data/ not edited): none changes. The five fighters stay `approximate`; their normals now compare except the named windows, none of which is a special.
The windows that hide most are the Inkling melee ink (a damage law every Inkling hit chain needs), Cloud's up smash clock, and the throws of Pit, Cloud and Bowser (the first throw hit on a held
fighter and the thrown places).
