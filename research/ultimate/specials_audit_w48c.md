# Min Min audit, wave 48 (task c): the right arms and the swap

The wave 47b divergence (ult.tantan.arm-kinds: "the Megawatt and Dragon arms after a shield tap are not modelled") rested on a recording that contains no swap. The swap is the down special; the new scenarios
(`sp_tantan_w48c_*`, 15 scripts in two Eden sessions) record it and the three arms it cycles through: 2 the Dragon (tantan_punch3 with the ring, the start), 1 Megawatt (tantan_punch2), 0 Ram Ram (tantan_punch1).

| move (scenario) | open before -> after | what the window hides |
|---|---|---|
| down special on the ground, three presses, then the side special at Fox (sp_tantan_w48c_side1 / _side2 / _side3) | 268 / 268 / 0 -> **0 / 0 / 0** | the arm articles' places and speeds (ult.tantan.arm-reach; the rope root after a stand start is 0.16 off, ult.tantan.stand-root) |
| neutral special held 120 ticks after one / two presses (_charge1 / _charge2) | 346 / 286 -> **0 / 0** | the same |
| side special in place, Fox out of reach (_free1 / _free2: the free ground reach; the Ram Ram arm reaches him at 727) | 244 / 244 -> **0 / 0** | the same |
| side special away from Fox, the behind arm (_behind1 / _behind2) | 244 / 244 -> **0 / 0** | the same |
| forward, neutral, up, back, down air and the air side special after one / two presses (_air1 / _air2) | 306 / 315 -> **0 / 0** | two stretches of about 40 records each: the back air's turn at the landing and the arm end after it (ult.tantan.bair-reverse-late; 314 / 267 records open) and the arm articles' places |
| jab, forward tilt, forward / down / up smash after one / two presses (_nrm1 / _nrm2) | 0 / 0 -> **0 / 0** | the arm articles' places; the right arm is not used by these moves (they are the left arm's), so this is coverage |
| dash grab, two pummels, forward throw after one / two presses (_grab1 / _grab2) | 6 / 6 -> **0 / 0** | the arm articles' places; the catch arms' right fist is the arm's weapon (tantan_punch2 after one press) |
| sp_tantan_swap (shield taps, no swap) | compared to 583 -> compared to 583 | everything from 584: the rope root of a stand start is 0.16 off (ult.tantan.stand-root); the wave 47b cause (arm kinds) was wrong |

What each arm does (all Tier 3, fitted in the claims ult.tantan.arm-swap / -arm-ram / -arm-megawatt):

| arm | weapon | made | flight | box | end |
|---|---|---|---|---|---|
| Dragon (2) | tantan_punch3 + tantan_ring | 15.3 beyond the root | tables of wave 34b (regimes 0 .. 2) | 10 -> 12 damage, angle 30 | unchanged |
| Megawatt (1) | tantan_punch2 | 9.199 beyond the root | constant world step 2.1885 (short, 13 records) / 2.176 (air long, 14) / 2.161 (ground long, 16), then 4 / 4 / 5 slowing steps | long 19, angle 45, kbg 77 ground / 70 air, bkb 48; short 11, 45, 97, 50; 3.49 along the facing | BACK 26 / 27 / 30 records after the make at 3.581 / 4.105 / 3.546 a record, gone 9 / 9 / 11 records later; a hit at the made record holds it at 11.36 and BACK comes at motion frame 2 |
| Ram Ram (0) | tantan_punch1 (the left arm's weapon) | 11.28 beyond the root | the left fist's regime 3 (4.235 a frame, 35.0 / 45.0 free) | 8 / 12 damage, angle 361 | the left fist's (BACK 18 / 21 records after the make, gone 8 / 10 later) |

Shared faults the scripts found (kind-independent, fixed): the neutral air after a forward air played with the left arm's last pose (`set_remove_change_motion_partial` was a nop: ult.tantan.arm-remove-change);
the second arm attack in the air of a script had no 1.2 hop (`FLAG_ATTACK_AIR_HOP` is cleared by the C++ on the ground: ult.tantan.air-hop-ground).

Still open (divergences.toml): the rope root after a stand start (ult.tantan.stand-root), the back air after an earlier aerial (ult.tantan.bair-reverse-late), the swap from other statuses and the up special's spring arm per
kind (ult.tantan.arm-swap-open). Not recorded: a Megawatt hit with the short punch or in mid-flight, the Dragon's beam.

**Proposed `specials` level for data/fighters.toml:** Min Min `approximate` (unchanged; the right arms now match in every recorded scenario apart from the windows above; do not edit data/ here).
