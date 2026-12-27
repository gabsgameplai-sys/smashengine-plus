# Ultimate: Joker and Hero, which specials really compare (wave 32, task 48b)

Audit of 2026-11-05 in the style of specials_audit.md. Every scenario of both fighters was run with `tools/ult/ultdiff SCENARIO --open` (the suite's windows removed, only
`--ignore hurtboxes.*`, which every `sp_*` scenario carries). *open before / after* are the differing ticks of that run before and after this wave's fixes (10 Joker scenarios and 2 Hero
scenarios were recorded in one Eden batch of 2026-11-05, 12:09 .. 12:17, under the lock; their "before" is the first run against the unchanged sim). Pose family = a hurtbox pose blend of a few
ticks, a record's `pos_prev`, a probe's unset field, one float step: not a missing behaviour.

Verdicts: **verified** = the move's fighter, article and hit equal the game over the scenario up to the pose family; **partial** = a named blocker; **open** = not modelled.

## Joker

| Move | Scenarios | suite compares | open before / after | what the windows hide | verdict |
|---|---|---|---|---|---|
| Gun (neutral), ground, three taps, staling | sp_jack_ground, sp_jack_gun_hit | whole 960 / whole 700 | 0 / 0 | nothing | verified (ult.jack.gun-stale-kind) |
| Gun, air | sp_jack_air (326) | windowed, whole 1260 | 16 / 16 | the Rebel's Guard air start (767 .. 778) and the hook's boxes (1006 .. 1009), items | verified |
| Eiha (side), ground: fire, burst, curse | sp_jack_ground, sp_jack_hook_hit | whole 960 / whole 700, items included | 0 / 0 | nothing | verified (ult.jack.fire-shot, ult.jack.curse) |
| Eiha, air | sp_jack_air (546) | windowed | 0 / 0 | items | verified |
| Grappling Hook (up), ground: grab, pull, throw | sp_jack_ground, sp_jack_up_hit | whole 960 / whole 700, items ignored | 0 / 0 | the rope article (jack_wirerope 0x1F1) is not modelled | verified for the fighter; the rope is open (ult.jack.wirerope) |
| Grappling Hook, air | sp_jack_air (986) | windowed | 4 / 4 | the boxes that ride the rope (1006 .. 1009) | partial |
| Rebel's Guard (down), ground, held, hit twice | sp_jack_ground, sp_jack_guard | whole 960 / whole 800 | 0 / 0 | nothing | verified |
| Rebel's Guard, air start | sp_jack_air (766) | windowed | 12 / 12 | the first gravity speed (-0.652 against -0.434, 767 .. 778) | partial (ult.jack.guard-air-start) |
| Arsene: the summon (the gauge full), the entry, following a walk, a turn, a dash, jumps, flinches, the idle loops | sp_jack_arsene_appear | whole 1300 (windows below) | 1082 -> 0 | his place 725 .. (the ledge stop), the item's derived vel, Joker's run-wrap records 321 .. 322 | verified (ult.jack.rebel-gauge, -summon-status, -doyle-follow, -doyle-damage) |
| Arsene: his time running out (1744 ticks), DISPATCH, LEAVE, the gauge starting over | sp_jack_arsene_end | whole 2600 (same windows) | 2382 -> 0 | the run-wrap records | verified (ult.jack.doyle-damage) |
| Arsene: neutral special (Gun Special) | sp_jack_arsene_gun | to 571 of 1050 | 832 -> 0 (to 571) | the Gun's launch from 572 (0.6 percent over, one of Arsene's boxes), the air shots | partial (ult.jack.doyle-customize) |
| Arsene: jab chain, f / u / d tilt, dash attack | sp_jack_arsene_normals | to 563 of 1300 | 1082 -> 0 (to 563) | the jab's two simultaneous boxes (ult.hit.two-groups: the game sums them in one hit) | **partial**: the fighter's boxes with Arsene's added equal the game, the hit does not |
| Arsene: f / u / d smash | sp_jack_arsene_smash | to 574 of 1050 | 832 -> 0 (to 574) | the same hit rule (575) | partial |
| Arsene: aerials | sp_jack_arsene_air | to 737 of 1350 | 1132 -> 0 (to 737, his y in the air windowed) | the air dash at 738, his spring-like rise (ult.jack.doyle-air-follow) | partial |
| Arsene: side special (Eigaon) | sp_jack_arsene_fire | to 560 of 1150 | 932 -> 0 (to 560) | everything from 561: Joker plays special_s1 where the game plays special_s2, the doyle's stance (state 4), fire2 (0x1EE) | **open** (ult.jack.doyle-attacks) |
| Arsene: up special (Wings of Rebellion) | sp_jack_arsene_up | to 560 of 1200 | 982 -> 0 (to 560) | the SPECIAL_HI2 statuses, the doyle's state 8 and his boxes | **open** |
| Arsene: down special (Tetrakarn / Makarakarn) vs a jab, vs the blaster | sp_jack_arsene_guard | to 560 of 1100 | 882 -> 0 (to 560) | the whole guard: Joker's motion special_lw (not special_lw_start), the doyle's state 5 / 6 / 7, the counter and the reflector | **open** |
| Arsene: hit by a smash | sp_jack_arsene_hit | to 585 of 1000 | 782 -> 0 (to 585) | the flinch frame after the smash (586: the doyle keeps a different frame), the vanish | partial |
| Any special turned round (b-reverse), on the ledge, the All-Out Attack, the gauge filled by damage | none | - | - | - | **not covered**: b-reverse is shared (ult.input.special-reverse); the damage that fills the gauge in play is not read (ult.jack.rebel-gauge) |

The gauge rises 0.00925 a tick in the sim as in the game; what fills it in play (the damage dealt and taken) is not modelled, so Arsene is summoned only by the recordings' replay of the
probe's forced fill (ULT_REBEL_FILL, tests only) and in a live match after 10800 quiet ticks.

## Hero

Every one of the 41 existing scenarios passes in the suite (`sp_brave_*`: 41 + 2 new). The open column is the run without the suite's windows.

| Move | Scenarios | suite compares | open before / after | what the windows hide | verdict |
|---|---|---|---|---|---|
| Neutral / side / up / down specials (the menu opening), the magic points, refused casts | sp_brave_ground, _art, _sp | whole 960 / 960 / 900 | 0 / 0 | nothing | verified |
| The menu: cursor, flick, wrap, the decision, the window closing | sp_brave_m0 .. m3 | whole 1800 | 0, 2 (m2) / same | m2 1661 .. 1668: the weak Flash's first-record pos_prev and the hit's hurtbox pick (ult.hit.hurtbox-pick) | verified |
| The 21 commands over 14 recordings (Flash, Explosion, Deathball, the swords, Attack Up, Speed Up, Steel, Zoom, Snooze, Bounce, Crash, Fullburst, Hocus Pocus ..) | sp_brave_m4 .. m18, _buffhit, _buffwpn, _speed, _steel, _various | whole 1500 .. 3500 | m4 15, m5 2, m10 298, m11 13, m12 3, m13 13, m16 9, buffwpn 6, various 48 / same | the weapon box's first-record pos_prev, a hit's hurtbox / angle pick, a stale hitlag_attacker word, the Explosion's pull on Fox (vel.damage 1.83 against 2.57 for 12 ticks: the pose problem of ult.brave.explosion-pull), Fox's facing after the Deathball (m10 2305 .. 2600) | verified up to the pose family |
| Zoom, Snooze in the air | sp_brave_airzoom, _airsnz, _snz | whole 2000 / 1900 / 2600 | 48 / same | the Flash's pos_prev (1005), the landing frame (1424 .. 1454) | verified |
| Crash (Kamikazee), Fullburst | sp_brave_crash, _fullburst | whole 2600 | 4, 472 / same | the blast's stale hitlag word; Fox's percent 5.9505644 against 5.9505596 for 472 ticks (one float step) | verified |
| Hocus Pocus, nine kinds | sp_brave_vk_* | whole 1500 (Flower: items ignored) | 0 / 0 | the flower item (ult.brave.various-flower-item) | verified |
| Smash attacks with the critical hit (1 in 8) | sp_brave_crit_f, sp_brave_crit_ud (recorded with @critforce) | to 330 of 800 / 1000 | 417 / 405 -> compared to 330 | **everything after the dash**: Hero's run-brake first step is 0.018 over the game's from 331 (the shared gap, ult.run-brake.first-step), which moves Fox and the smash; the critical slow motion and zoom (param_critical critical_frame 40, slow rate 4) are not modelled | **open** (ult.brave.critical-lot: the replay ULT_CRIT_FORCE forces the draw) |
| Hero's jabs, tilts, smashes without the critical hit, aerials, throws | none | - | - | - | **not covered** by a special scenario (the common attack tables) |

## Wave 34f (2026-11-06, task 50f): Arsene's side, up and down specials

Open differing ticks of the three scenarios (suite windows removed except the hurtboxes and Arsene's derived velocity) before -> after, and what the suite compares now:

| Move | Scenario | open before | after | suite compares | what is left |
|---|---|---|---|---|---|
| Arsene: side special (Eigaon) | sp_jack_arsene_fire | 932 | 576 | to 575 (was 560) | the fire2 article (made by the doyle's own script at frame 15, 0x1EE) and Fox's hit (1.26 at 578) |
| Arsene: up special (Wings of Rebellion), ground and air | sp_jack_arsene_up | 982 | 181 | to 620 (was 560), the wing item (496) dropped | the doyle's height after the rush (a spring, 616 .. 648 and the second dive), the wing article (a model on a bone), a fall clip frame (688 ..) |
| Arsene: down special (Tetrakarn / Makarakarn) | sp_jack_arsene_guard | 882 | 539 | to 562 (was 560) | the doyle's stance z (-6.86 to -7.84 over 562 .. 566), the reflector box (p0.reflect.size 12.005 from 564), the counter (the jab at 591 becomes SPECIAL_LW2_COUNTER; the sim takes the hit) |

Verdicts: side **partial** (the fighter's whole flow equals the game to the fire2 article), up **partial -> verified for the fighter** (the fighter equals the game for all 1200 ticks of the scenario with only the doyle's pose family and the wing article left), down **partial** (the counter and the reflector go through the shared counter code: `ult_counter_hit_status` has no entry for Joker; not taken). The causes, in claims: ult.jack.doyle-motion (the customize row renames the motions), ult.jack.doyle-stance (his article status and clip), ult.jack.doyle-hi2 (the rush follows the 15-frame start; the air start's gravity), ult.jack.doyle-fire2 (open).


## Wave 36h (2026-11-06, task 52h): the down special with Arsene

| Move | Scenario | open before | after | suite compares | what is left |
|---|---|---|---|---|---|
| Arsene: down special (Tetrakarn / Makarakarn): the counter shield, the reflector, the counter hit, the doyle's counter stance | sp_jack_arsene_guard | 539 | **0** (to 856, `items.*.pos` ignored in 563 .. 592 and 802 .. 856) | to 856 (was 562) | the guard's end at 857 (ult.jack.guard-end), the doyle's stance z (ult.jack.guard-stance-z), the projectile branch (SPECIAL_LW2_REFLECTOR) not compared |

Verdict: down special **partial -> verified for the counter and the plain guard** (Tetrakarn absorbs Fox's jab, Joker enters SPECIAL_LW2_COUNTER, the counter attack's hit and both stops equal the game); Makarakarn's reflect of a projectile is **not compared** (the recording ends the guard first). Claim ult.jack.guard-counter. Proposed `specials` level for Joker: stays `approximate` (Eigaon's fire2, Wings' wing article and the doyle's own boxes remain).

## Wave 37h (2026-11-07, task 53h): the guard end and Makarakarn

| Move | Scenario | open before | after | suite compares | what is left |
|---|---|---|---|---|---|
| Arsene: down special, the plain guard through its end (SQUAT / WAIT at the cancel frame) | sp_jack_arsene_guard | 82 (857 .. 1100 uncompared) | **0** | whole 1100 | the doyle's stance z (ult.jack.guard-stance-z, windowed 563 .. 592, 802 .. 856) |
| Arsene: down special, Makarakarn turning Fox's blaster shot back (SPECIAL_LW2_REFLECTOR) | sp_jack_arsene_makarakarn (new, recorded) | 300 | **0** | whole 1100 | nothing |

Verdict: down special **partial -> verified** (counter, plain guard, its end, the reflect). Claims ult.jack.guard-end, ult.jack.guard-reflect. Still open for Joker: Eigaon's fire2 (the doyle's own script), Wings' wing article, the b-reverse (shared). Hero: the critical hit and the commands 5, 6, 7, 9, 14 (no recording; Magic Burst is among them) stay open. Proposed `specials` level for Joker: stays `approximate` (Eigaon's fire2, the wing article); Hero stays `approximate`.


## Wave 38b (2026-11-07, task 54b): Hero's commands 5, 6, 7 and 9

Four new recordings in one Eden batch (headless, under the lock, 36 s each; command 5 once more at another menu tick): the command is shown as entry 0 of the first menu (`--wlog "@menu @cmd=N"`), cast at 380 + 4 k and followed by a dash at the idle Fox.

| Command (motion) | Scenario | open differing ticks before -> after | suite compares | verdict |
|---|---|---|---|---|
| 5 (special_lw6) | sp_brave_cmd5 | 764 -> **0** | whole 1300 | **verified** |
| 6 (special_lw7) | sp_brave_cmd6 | 760 -> **0** | whole 1300 | **verified** |
| 7 Magic Burst (special_lw8, Fullburst) | sp_brave_cmd7 | 756 -> 435 (all after 864) | to 864 | **verified** to 864: the blast, the KO of Fox and the damage equal; Hero's run to the edge ends in a fall in the sim (shared edge stop) |
| 9 (special_lw10, Steel) | sp_brave_cmd9 | 0 -> 0 | whole 1300 | verified |

Before: the menu draw is the game's, so the sim opened other lists (random) until the lists were added to kHistMenus (the "before" counts are with the wrong command). The only rule that was missing: the blast's damage scales with the points Hero held at the start of the cast (100 of 100: 13.86 for the big box, 61 of 100: 0.68 of it; ult.brave.fullburst-sp), where the old fit kept 0.68 fixed. Everything else is the interpreted lua. Command 14 (Hocus Pocus) is the Various menu, covered by the sp_brave_vk_* recordings. Kaboom (the strong Explosion, 4) was recorded before (sp_brave_m4 and others).

Still open for Hero: the critical hit's slow motion and zoom (param_critical: not modelled; needs a recording with `@critforce` that shows the camera, and the run-brake gap bounds the two existing ones), the spell rows' MP costs beyond the recorded casts. Proposed `specials` level for Hero: `approximate` -> `verified` for the down special's commands; the smashes' critical hit keep him at `approximate` overall.

## Wave 39d (2026-11-07, 55d): Hero's Magic Burst at 37 points

Magic Burst (command 7, Fullburst) now has three points of its power line, 100 / 60 / 37 points = 1.0 / 0.68 / 0.496 = 0.2 + 0.008 x points, equal to the digit in the damages of the small and the big box (sp_brave_cmd7, sp_brave_fullburst, sp_brave_cmd7_sp33; claim ult.brave.fullburst-sp, **verified**). The SP clock's late first point of a match (6 ticks) is in (claim ult.brave.sp-clock), which made sp_brave_fullburst hold 60 points like the game. Open: the blast's reach of a fighter 36 units away (the game's first hit 57 records after the generate, ours 22: sp_brave_cmd7_sp33 compares to 1265), the critical camera (untouched, 55b), the smashes' critical hit (sp_brave_crit_*, bounded by the shared run-brake gap). Hero stays `approximate` overall; the down special's commands are `verified`.
