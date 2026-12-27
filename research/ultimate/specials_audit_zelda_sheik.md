# Ultimate: Zelda and Sheik, which specials really compare (wave 31, task 47c)

Audit of 2026-11-05 in the style of specials_audit.md. Every scenario of both fighters was run with `tools/ult/ultdiff SCENARIO --open`
(the suite's windows removed except `--ignore hurtboxes.*`, which every `sp_*` scenario carries). *open before / after* are the differing ticks
of that run before and after this wave's fixes (17 new scenarios were recorded in one Eden batch of 2026-11-05, 09:07 .. 10:14, under the lock:
their "before" is the first run against the unchanged sim). Pose family = a hurtbox pose blend of a few ticks, a record's `pos_prev`, a probe's
unset field, one float step: not a missing behaviour.

Verdicts: **verified** = the move's fighter, article and hit equal the game over the scenario up to the pose family; **partial** = a named blocker.

## Zelda

| Move | Scenarios | suite compares | open before / after | what the windows hide | verdict |
|---|---|---|---|---|---|
| Nayru's Love, ground | sp_zelda_ground, sp_zelda_art, sp_zelda_nayru_hit | whole 960 / whole 960 / windowed, whole 700 | 0 / 0 / 7 -> 7 | hurtboxes 316 .. 318 (dash end pose), one hurtbox name of Fox's hit (349, ult.hit.hurtbox-pick), Fox's flinch pose 365 .. 369 | verified |
| Nayru's Love, air | sp_zelda_air (326) | windowed, whole 1260 | 747 -> 1 (with the whole file) | the Phantom's first record ground flag (767) | verified (the gravity hold: ult.zelda.nayru-air-kinetic) |
| Nayru's Love reflecting a laser | sp_zelda_reflect | SKIPPED | 441 -> 441 | everything | **partial**: the two lasers of the recording both arrive before the reflector is up (my presses came 2 .. 4 records late), so the reflect itself is untraced; the first laser hits her at the move's frame 2 in the game and passes through her in the sim (ult.zelda.laser-nayru-start, open); the exit-line reflector bug is fixed (ult.zelda.nayru-exit-reflector) |
| Din's Fire, ground (tap) | sp_zelda_ground, sp_zelda_art | whole 960 | 0 | nothing | verified |
| Din's Fire next to Fox | sp_zelda_dein_hit | windowed, whole 700 | 2 -> 2 | hurtboxes 316 .. 318 | verified |
| Din's Fire held, steered up and down, released / out of life | sp_zelda_dein_hold | whole 800 | 162 -> 0 | nothing | verified (the fire gone from her ArticleModule in TAME: ult.zelda.dein-tame-exist) |
| Din's Fire, air | sp_zelda_air (546) | windowed, whole 1260 | 747 -> 1 | nothing but the Phantom ground flag | verified except the gravity-off flag's setter (divergence ult.zelda.dein-air-gravity-flag); made at the Head joint (ult.zelda.dein-head) |
| Phantom Slash, ground, steps 3 .. 11 (tap, hold, release at 18 .. 55, second press) | sp_zelda_art, sp_zelda_ph_a18 .. a55, _b30, _hold, _tap, a10 / b70 | whole 960 / whole 600 (a18, a26, a28) / windowed, whole 600 (a40, a46, a55, b30) / windowed, whole 760 (hold, tap) / a10, b70 SKIPPED | 0 / 0 / 34, 38, 3, 3, 111, 111 | the push of the Phantom's body (ult.zelda.phantom-jostle, -pull), a flinch motion pick, one hit-list record, the item's ground flag 474 .. 581 | verified up to the divergences of the first wave 17 / 18 audits; a10 (trip) and b70 (LinkEvent) are recorded specifications |
| Phantom Slash, air | sp_zelda_air (766) | windowed, whole 1260 | 747 -> 1 | the ground flag of the first record | verified (kinetic ult.zelda.phantom-air-kinetic; the build falls with her: ult.zelda.phantom-air-build; its attack hits Fox at 897) |
| Farore's Wind, ground, aimed up-right | sp_zelda_ground, sp_zelda_farore_dir | whole 960 / windowed, whole 1000 | 0 / 454 -> 1 | one hurtbox pose tick (347) | verified |
| Farore's Wind, air, aimed up-left and straight up from a hop | sp_zelda_air (986), sp_zelda_farore_dir | windowed, whole | 747 -> 1 / 454 -> 1 | nothing | verified (ult.zelda.farore-air-kinetic) |
| Farore's Wind next to Fox | sp_zelda_uphit | windowed, whole 700 | 3 -> 3 | hurtboxes 316 .. 318 and 354 | verified |
| Farore's Wind off the stage, aimed back | sp_zelda_ledge | windowed, whole 900 | 502 -> 3 | hurtboxes 318 .. 320 and 400 | verified (the start 100 units past the edge; no ledge grab in the recording) |
| Any special turned round (b-reverse), on the ledge, against a shield, Din's Fire on an air victim | none | - | - | - | **not covered**: b-reverse is shared code (ult.input.special-reverse, open) |

## Sheik

| Move | Scenarios | suite compares | open before / after | what the windows hide | verdict |
|---|---|---|---|---|---|
| Needle Storm, ground (one, two, four, charged to the end, late) | sp_sheik_needle, _one, _two, _full, _late | whole 620 .. 800 (one / two: one unset probe field) | 0 | the probe's unset attacker lag (342, 483) | verified |
| Needle Storm, air (flies 35 degrees down, sticks in the floor) | sp_sheik_needle_air | whole 900 | 359 -> 0 | nothing (the sheik_needlehave article, kind 116, is ignored by the comparison: ult.sheik.needle-air) | verified |
| Burst Grenade, ground, standing, tap | sp_sheik_art, sp_sheik_ground | windowed, whole 960 / whole 960 | 1 / 0 | one record's pos_prev (492) | verified |
| Burst Grenade next to Fox (throw sweep, hit, hit stop, bounce, fuse) | sp_sheik_bomb_hit | to 398 of 800 | 467 -> 464 | Fox's depth jostle on the dash's end (the shared jostle rule), one pos_prev, the probe's unset attacker lag; from 399 the burst's pulling spheres flinch Fox in the sim and not in the game | **partial**: the throw, the hit and the bounce equal the game now (ult.sheik.grenade-throw-sweep, -hit-hop); the burst after a hit on a fighter does not |
| Burst Grenade held (30 and 70 records) | sp_sheik_bomb_hold | to 638 of 900 | 263 -> 263 | the second grenade (ult.sheik.grenade-second, open: it bursts at 668 in the game, not at the 27th record or on the floor) | **partial** |
| Burst Grenade, air | sp_sheik_air (546) | windowed, whole 1260 | 487 -> 71 | the held grenade's place and its flight (547 .. 645), the Vanish burst 1022 .. 1026 | **partial**: the fighter equals the game (ult.sheik.grenade-air-kinetic); the held grenade is placed before her step (divergence ult.sheik.grenade-air-hand) |
| Vanish, ground, aimed up-right | sp_sheik_ground, sp_sheik_art, sp_sheik_vanish_dir | whole 960 / windowed, whole 960 / windowed, whole 1000 | 0 / 0 / 445 -> 2 | the burst article's ground flag (582, 804) | verified |
| Vanish, air, aimed up-left and straight up from a hop | sp_sheik_vanish_dir, sp_sheik_air (986), sp_sheik_ledge | windowed, whole | 445 -> 2 / 71 / 499 -> 159 | see below | verified (ult.sheik.vanish-air-kinetic) |
| Vanish next to Fox | sp_sheik_vanish_hit | windowed, whole 700 | 2 -> 2 | the probe's unset attacker lag, Fox's landing step | verified |
| Vanish off the stage, aimed back | sp_sheik_ledge | windowed, whole 900 | 499 -> 159 | **Sheik takes a 1.2 percent hit with no reaction every 60 records from 482, at x 200 (115 units past the edge)**: percent and events from 482 are not compared | verified up to 481; the periodic hit is unexplained (out of the stage's range?) |
| Bouncing Fish, ground, next to Fox | sp_sheik_ground, sp_sheik_art, sp_sheik_fish_hit | whole | 0 | nothing | verified |
| Bouncing Fish, air | sp_sheik_air (766) | windowed, whole 1260 | 487 -> 71 | the landing's control speed is 0.06 off (796 .. 803) | verified |
| Needle Storm / Bouncing Fish / Vanish with the stick flicked back (b-reverse) | sp_sheik_turn | SKIPPED | 556 | everything | **not modelled** (ult.input.special-reverse, open, shared code): the game turns Sheik at status frame 3, the sim does not; the Vanish row (541) does not turn |

## What was fixed (47c)

Zelda: the four air kinetics (types 0x64 Nayru, 0x65 Din, 0x66 Farore, 0x67 Phantom) were the generic motion-energy form, so every air special fell
wrong from the first record; Din's Fire now starts at the Head joint; a fire in TAME leaves her ArticleModule; an air Phantom falls with her; a status exit no
longer switches a reflector on. Sheik: the air Burst Grenade (0x65) and Vanish (0x68) kinetics, the ground grenade's carried dash, the air needle's angle,
first record and floor stick, the grenade's throw sweep / hit stop / bounce / fuse.

## Not done (blockers for a next wave)

1. b-reverse for the neutral and down special (shared, ult.input.special-reverse).
2. Fox's laser against Zelda in Nayru's first frames (ult.zelda.laser-nayru-start) and an actual reflect recording (press Nayru 6 records earlier).
3. The second Burst Grenade of a long hold (ult.sheik.grenade-second) and the burst after a hit on a fighter (pulling spheres flinch Fox in the sim only).
4. The sheik_needlehave article (kind 116), the held air grenade's place, Sheik's periodic hit far off the stage.
5. Fox's depth jostle after a dash next to him (shared jostle rule 31a).
