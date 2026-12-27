# How a weapon's first pos_prev is built (wave 52, task 52b)

Claim ult.w52b.spawn-pos-prev; status_interpreter.md 68b. The 333 scenarios whose suite arms carried a pos_prev window (`--ignore-ticks 'items.*.hitboxes.*.pos_prev:N'` or `--ignore 'items.*.hitboxes.*.pos_prev'`) were run with every such window removed, before and after the change (the same traces, the old and the new sim).

| Item | Scenarios | Before -> now (windows removed) | What stays |
|---|---|---|---|
| scenarios clean without their pos_prev window | 333 | 66 -> 190 pass (126 gained) | 142 still need theirs (below) |
| differing ticks over those scenarios | the same | 3429 -> 3223 | Wario's bike (2648 + 186 records: its own sweep, not a first record), Lucario's Aura Sphere (697 records, 0.001), the divergence's list |
| first records of 42 weapon kinds (Falco, Mario, Luigi, Pit / Dark Pit, Link / Toon Link / Young Link arrows and boomerangs, Rockman, Samus / Dark Samus, K. Rool, Duck Hunt, Sephiroth, Bayonetta, Hero, Diddy, Sheik, Snake, Trail, Byleth ...) | the 126 above | 1 .. 30 differing records each -> 0 | none |
| Min Min's fists (the fitted chest point of ult.tantan.fist-box replaced) | 43 sp_tantan_* | 19 -> 21 pass; 0.8 .. 3.1 -> 0.003 .. 0.06 off | the fist box's z (the sim stands it at z -2, the game's is 0.04; the trace's pos z is inside tolerance, the swept point's z is not) and the arm ring's capsule |
| suite lines naming ult.article.spawn-pos-prev | 30 | 14 windows removed | Remote Bomb, Buddy's egg, Falco's Phantasm shot in the air; the Inkling ink_spawns windows (0.14 in y on 3 of 8 shots) |

Windows left and what they hide (divergence ult.article.spawn-pos-prev, narrowed): the suite keeps 145 of 317 Ultimate pos_prev windows (161 of 242 tick windows and 11 of 75 full ignores are gone).
- weapons whose P is another link of the founder (a joint): Koopa / Giga Bowser / Charizard breath, Gekkouga's shuriken, Kamui's Ryusensya, Pac-Man's key, the holy water of Richter and Simon, Yoshi's egg, Popo's Ice Shot, the Remote Bomb: the first record stays pos_prev = pos;
- rhombus tops the vl.prc map_coll_data nodes give wrongly for some poses: Buddy's egg (the game's centre 4.22, the nodes' 3.19), Robin's thunder (7.18 against 6.07), Pit's and Dark Pit's air arrow (0.46), Inkling's aim, Dark Samus's homing missile (0.13);
- Ness's and Lucas's PK Fire are kept out of kSafePosKinds: their one-record lookback (ult_ft_ness_art_pkfire.inc) shows the first record a tick late, and sp_ness_w42g_pkfire_air changed its hits when they were in;
- records hidden by the same windows that are not first records (Wario's bike, Lucario's Aura Sphere, the Peach / Daisy vegetable, Toad's spores, Sheik's bomb, Mario's FLUDD in the air): not this task.

Proposed specials level (data/ is not edited): no change for any fighter; for the weapons listed in the third row the first record's pos_prev is no longer an open item of their audits.

NETPLAY_BUILD_ID: needed (hitbox positions of weapon first records, the swept Min Min fists, CollState.game written). UltExt unchanged; UltArticle gained 8 bytes inside its overlay of Entity.game_ext.

Recordings: five short headless sessions on existing scripts (sp_falco_blaster, sp_link_arrow): memory dumps of a weapon's posture / ground / attack modules and of the founder's shape record, write watches on the weapon's posture, safe position and AttackModule flags, one breakpoint stop at the creation function's safe-position call (two stops, no hang). No new scenario.
