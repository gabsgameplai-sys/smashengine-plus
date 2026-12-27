# Ultimate: Snake and Wolf, which specials really compare (wave 32, task 48d)

Audit of 2026-11-05 in the style of specials_audit.md. Every scenario of both fighters was run with `tools/ult/ultdiff SCENARIO --open` (the suite's windows removed except `--ignore hurtboxes.*`,
which every `sp_*` scenario carries) before and after this wave's fixes. 9 new scenarios were recorded in one Eden batch of 2026-11-05 (236 s, under the lock; 5 Snake C4 / Nikita, 5 Wolf; their "before"
is the first run against the unchanged sim). Pose family = a hurtbox pose blend of a few ticks, a record's `pos_prev`, a probe's unset field, one float step: not a missing behaviour.

Verdicts: **verified** = the move's fighter, article and hit equal the game over the scenario up to the pose family; **partial** = a named blocker; **not covered** = no recording.

## Snake

| Move | Scenarios | suite compares | open before / after | what the windows hide | verdict |
|---|---|---|---|---|---|
| Hand Grenade, ground (pull, throw at Fox, hit, explosion) | sp_snake_art, sp_snake_ground, sp_snake_grenade_hit | whole 960 / whole 960 / whole 800 | 29 / 1 / 28 (no change) | the held grenade's place (342 .. 368, the hand pose of the pull), the explosion's attacker hitlag (an uninitialised read in the game, 2241905008), one `pos_prev` | verified (ult.snake.grenade-*; the flight hit's power is a one-sample fit) |
| Hand Grenade held until it goes off | sp_snake_grenade_cook | whole 700 | 33 (no change) | the held place, the bounce's z, the explosion's hitlag | verified |
| Hand Grenade thrown at Fox from afar | sp_snake_c4_air (420 ..), sp_snake_grenade_hit | to 440 / whole | - | **the flight hit is 1.83 percent in the game and 2.655 in the sim from afar** (ult.snake.grenade-thrown-power, open) | **partial** |
| Hand Grenade, air | sp_snake_air (326) | SKIPPED | 933 -> 603 | everything | **partial**: the pin follows his place every record and the grenade rides the hand in the game; he stays in the air situation after touching the floor (ult.snake.grenade-air-hold, open) |
| Nikita (side special), ground, straight | sp_snake_art | whole 960 | 29 (no change) | the held grenade's place of the first special | verified (ult.snake.nikita-*) |
| Nikita steered by the stick (up 40 records, then down, released), flies into the floor | sp_snake_nikita_steer | whole 960 (the launcher's place 369 .. 448 ignored) | 598 -> 75 -> **0** | the launcher rises with the aimed pose (ult.snake.operation-aim-pose: a second-motion blend) | verified: heading turn, speed, floor burst, AWAY end, launcher drop (ult.snake.nikita-steer, -floor, -away) |
| Nikita at point blank (launcher 12 from Fox) | sp_snake_nikita_hit | SKIPPED | 539 -> 539 | everything | **partial**: the launcher pushes Fox 0.23 away from 361 (ult.snake.launcher-jostle, open), so the missile touches him one record later in the sim |
| Nikita, air | sp_snake_air (546) | SKIPPED | see above | - | **not examined** |
| C4 put down, ground (toss, drop, landing) | sp_snake_art, sp_snake_c4_det, sp_snake_c4_self | whole 960 / to 447 / to 457 | 0 | the C4's first record (the hand pose), a ground flag | verified (ult.snake.c4-*) |
| C4 detonated (second down special), 16 units from Fox | sp_snake_c4_det | to 447 | 357 -> 357 (open) -> **0 of 448** | **the 353 later records: Snake hit by his own blast slides forward and holds one more hitstun in the sim** (ult.snake.c4-self-hit, open) | verified for the detonation, the switch, the box and Fox's hit (446); partial for Snake's own reaction |
| C4 detonated next to Snake | sp_snake_c4_self | to 457 | 246 -> **0 of 458** | the self-hit slide | verified up to the hit |
| C4 put down in the air, detonated after it landed | sp_snake_c4_airdet, sp_snake_c4_air | to 447 / to 440 | 469 -> 358 -> **0** / 669 -> 527 -> **0** | the C4's first record in the air (the old pose, ult.snake.c4-air-pose), the self-hit slide, the grenade of c4_air | verified (the down special in the air falls at 1.73: ult.snake.c4-air-fall) |
| C4 thrown at Fox (it sticks to him), detonated | sp_snake_c4_hit, sp_snake_c4_stickdet | SKIPPED | 558 / 458 | everything | **not modelled** (ult.snake.c4-stick-target, open): the fighter takes 504 (ESTABLISH_TARGET) and the C4 follows a bone of his; the old recording's neutral B threw a grenade instead of detonating |
| C4 on a wall, from a crouch, timed out (life_frame 1600), shaken off | none | - | - | - | **not covered** |
| Cypher (up special), ground: hang, cut, flight | sp_snake_art, sp_snake_cypher_hit | whole 960 / whole 900 | 29 / 1 | the Cypher's first record | verified (ult.snake.cypher-*) |
| Cypher, air; at the ledge | sp_snake_air (986) | SKIPPED | - | - | **not examined** / **not covered** |
| Any special turned round (b-reverse), against a shield, on the ledge | none | - | - | - | **not covered** (b-reverse is shared code: ult.input.special-reverse) |
| Up smash's mortar (not a special) | sp_snake_smash | to 483 | 176 | one float step of the hitstun, the mortar article 402 | partial (ult.snake.usmash-mortar, open) |

## Wolf

| Move | Scenarios | suite compares | open before / after | what the windows hide | verdict |
|---|---|---|---|---|---|
| Blaster, ground (two shots at 72 units; three shots hit Fox from 40, 16.3 percent) | sp_wolf_blaster, sp_wolf_blaster_far | whole 620 / whole 700 | 0 / 0 | nothing | verified |
| Blaster, ground, point blank (the three 7 percent boxes at frame 15) | sp_wolf_blasthit | to 556 of 700 | 143 (open) | from 557: **the game's hit is 7.56 percent and 3.28 launch with no attacker, the sim's 6.552 and 1.7** (ult.wolf.blaster-point-blank) | partial (a recorded divergence) |
| Blaster, air (full jump) | sp_wolf_air (546), sp_wolf_blasthit | whole 1260 | 0 | nothing | verified |
| Wolf Flash, ground (away, toward, from a dash, through Fox) | sp_wolf_flashaway, sp_wolf_hit | whole 700 / whole 700 | 0 / 0 | nothing | verified |
| Wolf Flash, air (away; toward Fox over his head; back to the stage from off it) | sp_wolf_air (326), sp_wolf_flash_air_hit, sp_wolf_flash_ledge | whole | 0 / 0 / 0 | nothing; **no recording has the Flash pass through Fox in the air** (both flew over him; see the 2026-11-05 re-record below) | verified for the move, **not covered** for a hit in the air |
| Fire Wolf, ground (three angles, up next to Fox) | sp_wolf_firewolf, sp_wolf_fwolf, sp_wolf_uphit | whole 620 / 900 / 700 | 0 | nothing | verified |
| Fire Wolf, air (toward Fox, down toward Fox) | sp_wolf_air (986), sp_wolf_fwolf_air_hit | whole | 0 / 0 | nothing; the down-and-toward press became a straight fall to the floor, no hit | verified for the move |
| Fire Wolf from off the stage toward the ledge | sp_wolf_fwolf_ledge | whole 800 (the periodic hit from 544 ignored) | 76 -> 76 -> **0** | **Wolf, KO'd at x 188, y -119, takes a 1.2 percent hit with no reaction every 60 records** (as Sheik in sp_sheik_ledge: unexplained, out of the stage's range) | verified up to 543 |
| Reflector (held 30 ticks against Fox's laser; against his jab, twice) | sp_wolf_reflector, sp_wolf_reflhit | whole 620 / 700 | 0 / 0 | nothing | verified |
| Any special turned round (b-reverse), against a shield, Fire Wolf into a wall or the ledge-grab snap | none | - | - | - | **not covered** |

Reflector in the air pressed while rising (sp_wolf_flash_air_low, 339): 361 -> 0, **fixed** (ult.wolf.reflector-air-rise; the other air reflector scenarios unchanged).

## What was fixed (48d)

Snake: **the Nikita missile is steered** (heading toward the stick by 4.5 degrees a tick, half inside 15, speed 0.8 turning / 2.0 straight; ult.snake.nikita-steer), **ends on the floor** with its life-5 burst and the
fighter's AWAY end, and the launcher drops at his feet for 29 records (ult.snake.nikita-floor, -away). **The C4 blast exists**: the down special with a C4 out is SPECIAL_LW_EXPLODING, whose script raises a flag that
turns the C4 into its EXPLOSION five records later; the blast box (17 damage, 1.05 x 1.2 = 21.42 percent), the detonator article (kind 408 on the HaveR joint), the box's three records on the floor, the C4's removal,
the launch side by the box's place (ATTACK_LR_CHECK_POS), and the hit on Snake himself (ult.snake.c4-explosion, c4-switch); a missing native (`sv_module_access::article`) had stopped the status before. The down
special in the air falls at 1.73 (ult.snake.c4-air-fall) and a second C4 is no longer made on the landing (the `inh` list of ult_game.c).

Wolf: one bug, the air reflector pressed while rising fell at once (ult.wolf.reflector-air-rise). Five recordings (blaster from afar hitting Fox, Flash and Fire Wolf in the air, from off the stage) equal the game without a change.

## Shared blockers (not retuned)

The periodic 1.2 percent hit of a fighter far off the stage (Wolf here, Sheik in 47c), b-reverse of specials, the attacker-is-victim hit (Snake's own blast), the jostle of an article body (the Nikita launcher),
second-motion pose blends (the launcher's aim), the stay-in-air situation of an air special that touches the floor (the grenade pull).
