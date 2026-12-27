# Ultimate: which specials of the original twelve really compare (wave 28, task 44d; redone in wave 30, task 46e)

Audit of 2026-11-03/04. Every special of the original twelve (Mario, Donkey Kong, Link, Samus, Yoshi, Kirby, Fox, Pikachu,
Luigi, Ness, Captain Falcon, Jigglypuff) and of Pichu and Falco (shared code) was listed with the scenarios that exercise it.
Each scenario was run twice with `tools/ult/ultdiff`: as the suite runs it (its windows) and with `--open` (the windows removed
except `--ignore hurtboxes.*`, which every `sp_*` scenario carries). The columns:

* **suite compares**: `whole N` (the whole script, no window), `windowed, whole N` (the whole script with the windows of the last column),
  `to T of N` (`--to-tick`: nothing after T is compared), `SKIPPED` (a recorded specification: the suite does not run it).
* **open run**: differing ticks of the run without windows, and the first differing field with its tick (`items.hb` = an item's hitboxes).
* **what the windows hide**: read from tools/suite.sh and its comments. *Pose family* = a hurtbox, an animation frame / rate / motion
  hash, a spawn record's `pos_prev`, one tick of a hitbox list, one float step, a held article's pose (the item in the hand): not a
  behaviour. Everything else (an item, an event, a percent, the end of the script, a hitbox for many ticks) is a blocker.
* **id**: the claim or divergence (`tag only` = named in tools/suite.sh but in neither claims.toml nor divergences.toml).

**Verdict rule.** `verified`: every special (ground, air, charge or cancel, turn, ledge, hit on a fighter, on a shield, article
against reflector / shield / absorber) passes over a whole script with pose-family windows only. `partial`: the list of what blocks it.
`blocked-by-sibling`: the cause is another wave-28 task (44a Yoshi eggs and bomb, 44b Samus grapple / Luigi Cyclone / DK mash-out /
Link bomb, 44c shield mechanics and Jigglypuff Rest).

## Verdicts (wave 30, task 46e: redone against the state after 44a-d and 45a-e)

Re-audit of 2026-11-05: every scenario below was run again with `tools/ult/ultdiff`, with the suite's windows and with `--open`
(205 scenarios; the six that tools/suite.sh skips were run by hand with the skip lines neutralised and the file restored). Nothing
in the sim or the suite was changed. What moved since the 44d table: Samus's grapple and air lasso (45a), Egg Lay, Egg Throw,
the Yoshi Bomb and the Egg Roll (44a, 45c), the shield's damage of a weapon for Mario's fireball and Pikachu's Jolt (44c), Rest on
a shield (44c), the Remote Bomb in the hand (44b), Luigi's Cyclone mashed in the air (44b), Kirby's Yoshi copy (45c). The mouth
window of the Kirby scenarios starts at 408 now (was 393: the dummy's place in the mouth is exact up to 407, 45c).

`data/fighters.toml` carries `approximate` for all twelve (`partial` for Fox); the orchestrator edits data/. Proposed `specials`
level by the rule above (a `verified` needs every special over a whole script with pose-family windows only):

| fighter | proposed | verdict | what blocks it (ranked, worst first) |
|---|---|---|---|
| Mario | verified | verified | nothing but pose windows: the pump's pose after a run (16 + 40 ticks, ult.mario.fludd-pose), spawn pos_prev (2 ticks), Fox's motion hash (7 ticks), the reflected hit's percent (one float step). `sp_mario_fire_shield` still stops at 397 but is equal over all 700 (stale window: drop it) |
| Donkey Kong | partial | partial | (1) the mash-out's tail from 585 in `sp_donkey_cargo_mash` (Fox faces and lands on the other side, 171 ticks; the ground group's order, ult.dk.cargo-mash); (2) Hand Slap's 4th floor box (the dash stop's 0.033) hidden 77 ticks; (3) the cargo walk's carried place hidden 65 ticks; (4) `sp_donkey_charge` hides 4 ticks of the dummy's place |
| Link | partial | partial, 46c (articles) | (1) the remote blast in the air hits Link with a different launch (2.16 / 2.91 against 1.54 / 2.07) from 539 in `sp_link_bomb_up` (ult.link.bomb-blast); (2) the boomerang: returning pos in state 1 (`sp_link_boomerang*` hide 22-80 ticks), the return reach in the air (compared to 769 of 880), the reflected boomerang (compared to 383 of 700, 339 open); (3) arrows into a shield (dropped item kinds 156 / 36) and the bomb's and arrow's held pose are windowed; (4) `sp_link_ground` ignores all items and events. Closed since 44d: the bomb in the hand (`sp_link_bomb_hold` whole 1000) |
| Samus | partial | partial, 46c | (1) the Charge Shot into a shield / a reflector (to 406 / 421 of 700: ult.hit.weapon-shield-damage, ult.samus.cshot-reflect); (2) the air-fired Charge Shot (`sp_samus_cshot_hit` to 556, the shot leaves 1.3 low: ult.samus.cshot-air-spawn); (3) the Screw Attack on Fox (compared to 445, first rise step and boxes 371-400 hidden: ult.samus.screw-box); (4) the charge ball's held pose (28-140 ticks) and the full charge's release place (556-571). Closed in 45a: the grapple, the dash grab, the air lasso (9 scenarios equal; the apex / run hook place is windowed 9 / 6 ticks) |
| Yoshi | partial | partial (no longer blocked by a sibling) | (1) `sp_yoshi_egg_mash` is compared to 474 of 800 (the mash-out and the fall differ from 475: facing, Fox's clip, the egg's hitboxes); (2) `sp_yoshi_ground` / `sp_yoshi_art` / `sp_yoshi_roll_a` still carry stale `--to-tick` windows (the open run of `_art` and `_roll_a` is equal; `_ground` differs only in the unnamed eggs); (3) `sp_yoshi_egg_lay` hides Yoshi (player 0) for 310 ticks although the open run is equal there (stale); (4) one-tick pose steps in Egg Throw / Bomb. Closed since 44d: Egg Lay (whole 800), Egg Throw, the egg on a shield, the Yoshi Bomb, the Egg Roll turn (all whole, 1-2 ticks windowed) |
| Kirby | partial | partial | (1) the Link and Samus copies hide every item for 400 / 337 ticks (the arrow in the hand, the charge ball in the gun hand: ult.kirby.copy-bow, ult.samus.cshot-hold); (2) the Captain copy is compared to 644 only (Falcon Punch); (3) the mouthful's escape (`sp_kirby_inhale_hit` to 587: ult.kirby.eat-timeout) and the star's life cap (`sp_kirby_spit_pct` to 517: ult.kirby.star-cap); (4) Mario's fireball bounce and the Pound's boxes (49 ticks) windowed. Closed in 45c: the Yoshi copy is compared over all 940. Equal over whole scripts: Hammer, Final Cutter, Stone, Inhale, the copies of Mario, DK, Fox, Luigi, Ness, Pikachu, Jigglypuff (mouth window and float-step hitstun only) |
| Fox | partial | partial | (1) the air Fire Fox that lands in its start (`sp_fox_air` compared to 1007 of 1260, 253 ticks unseen: ult.fox.firefox-start-land); (2) the air Illusion over the ledge (to 494 of 700: the sim is 5.4 long: 42d); (3) the buffered reflector flick is skipped (439 ticks differ open); (4) the blaster on a shield is not recorded. The Reflector, Blaster, Illusion, Fire Fox (6 directions) are otherwise equal |
| Falco | verified | verified up to W | all four specials equal over whole scripts (pos_prev windows of 1-2 ticks); the laser on a shield is not recorded |
| Pikachu | partial | partial, 46b (hit stop, KO rolls) | (1) the KO roll: Pikachu's own percent from 722 (63 ticks, `sp_pikachu_air`: ult.pikachu.ko-damage); (2) Thunder with the caster struck (`_thunder_near`: bolts 375-392 and kinetic type windowed: ult.pikachu.thunder-open); (3) the reflected Jolt (`_jolt_reflect` to 397 of 700, 303 open); (4) `_jolt_shield` is equal until 510 (the window to 398 is stale; from 511 Fox's shield release). Skull Bash (edge, long, air, shield, hit), Quick Attack and Thunder (ground, air) are equal over whole scripts bar one hitbox-list tick |
| Pichu | partial | partial (shares Pikachu's Thunder) | Thunder with the caster struck (kinetic type windowed 23 ticks), `sp_pichu_ground` compared to 645 of 960 with items ignored; one tick of the hitbox list in the Thunder and the air scenarios. Skull Bash, Quick Attack and the Jolt are equal |
| Luigi | partial | partial | (1) six scenarios the suite SKIPS: Green Missile tapped from a run (440 differing, landing 1 tick late), charged 80 (388, gravity at the charge's end), Cyclone on the ground (45), the air specials (415 of 1260: was 912, the air Fireball made twice on landing) and the air Cyclone on Fox (449); (2) the Green Missile's power: `_missile_series` / `_missile_full` compared to 526 / 689 (491 / 110 ticks open: ult.luigi.missile-power); (3) the Cyclone mashed on the ground to 391 of 800 (the victim's clip); (4) `sp_luigi_ground` hides the Super Jump Punch's boxes (93 ticks) and Fox's clip (300 ticks); (5) the Fireball into a shield is compared to 400 (299 differ open). Closed in 44b: the Cyclone mashed in the air (whole 800) |
| Ness | partial | partial (close) | (1) PK Fire into a shield compared to 385 (215 ticks open: the pillar's hits on the shield, ult.ness.fire-shield); (2) PK Fire on Fox compared to 439 (the pillar's last hits after Fox lands: ult.ness.fire-last-hits); (3) the air PSI Magnet's gravity from 767 (`sp_ness_air`, 494 ticks unseen); (4) the absorbed item's circle in the air (17 ticks windowed: ult.absorber.air-lag). PK Flash, PK Thunder (hit, shield, reflect, self), PSI Magnet (ground, heal) are equal over whole scripts |
| Captain Falcon | partial | partial, 46b (hit stop, KO rolls) | (1) the Falcon Punch's KO stop (`sp_captain_punch_hit` compared to 399 of 700: ult.captain.punch-ko-stop); (2) the air Dive's control energy and grab boxes (802-830) and the air Kick's carried y and boxes (1017-1036), windowed 37 ticks (ult.captain.dive-air-control); (3) one throw event at 364 (events / percent windowed); (4) `sp_captain_ground` / `_art` compared to 783 / 634 (the dummy Fox recovers into Falcon afterwards: a harness effect). Raptor Boost and the Kick at an edge, on the ground and in the air, are equal |
| Jigglypuff | partial | partial, 46a | (1) the Rollout's end, shield and flinch (`_roll_edge` to 390, `_roll_shield` to 429, `_roll_turn` to 471 of 720-760: ult.purin.roll-end, roll-shield, roll-hit-flinch); (2) `sp_purin_sing_mash` is a script fault (compared to 403 of 900). Closed in 44c: Rest on a shield (whole 800). Every other purin scenario is equal over the whole script bar `anim_frame` 5-10 (pose) |

Ranked by how much of the user's play they cost (the original twelve are played first): (1) Link's and Samus's articles on a shield /
reflector and the boomerang (46c); (2) Luigi's six skipped scenarios and the Green Missile's power; (3) Falcon's and Pikachu's KO
rolls (46b); (4) Kirby's Link / Samus copies (items hidden); (5) Fox's air Fire Fox that lands in its start; (6) Donkey Kong's
cargo mash-out tail; (7) Yoshi's mash-out tail. Stale windows the scenarios' owners can drop for free (open run equal there):
`sp_mario_fire_shield` (to 396), `sp_yoshi_art` (to 607), `sp_yoshi_roll_a` (to 465 and the items), `sp_yoshi_egg_lay` (the
player-0 window 491-800), `sp_pikachu_jolt_shield` (to 398 can run to 510).

**W: a weapon on a shield** (new in this wave, nine recordings). Mario's and Luigi's fireballs, Pikachu's Thunder Jolt and Samus's
Charge Shot into a shield, and the same into Fox's reflector, were not recorded before. What this wave fixed: the contact tick,
the stop, the missing event, the reflected fireball's whole turn and its early count (claims `ult.hit.weapon-shield-*`,
`ult.article.bounce-reflect`, `ult.hit.reaction-early-weapon-owner`). Wave 30 (46e): the shield's damage, stun and push of a weapon (`ult.hit.weapon-shield-damage`) are right for Mario's fireball
(equal over all 700) and Pikachu's Jolt (equal until 510) since 44c; Luigi's fireball (299 ticks open from 401) and Samus's Charge Shot (to 406)
still stop at the hit. The remaining `sp_*_shield` scenarios compare up to the record before the hit. Every weapon
special of the twelve (arrows, boomerang, Remote Bomb, missiles, blaster, PK Flash / Fire / Thunder) has the same unrecorded
shield interaction; only PK Fire and PK Thunder (Ness) have shield scenarios, the second equal over the whole script.

## Special by scenario


### Mario

| scenario | special | suite compares | open run (windows removed) | what the windows hide | id |
|---|---|---|---|---|---|
| sp_mario_fire_reflect | Fireball into Fox's reflector x2 (new, w28d) | windowed, whole 700 | 2 of 700 (items.hb.pos_prev@357) | spawn pos_prev (357, 517) [suite: items.*.hitboxes.*.pos_prev:357-357; items.*.hitboxes.*.pos_prev:517-517] | ult.article.bounce-reflect |
| sp_mario_fire_shield | Fireball into a shield x2 (new, w28d) | to 397 of 700 (window stale) | equal (700) | nothing differs: the window is stale since 44c (the shield's damage, stun and push of the fireball are right); the owner can drop `--to-tick 396` | ult.hit.weapon-shield-damage (closed for Mario) |
| sp_mario_neutral | Fireball ground (2 shots, hits Fox) | windowed, whole 620 | 2 of 620 (items.hb.pos_prev@337) | spawn record's hitbox pos_prev (2 ticks) [suite: items.*.hitboxes.*.pos_prev:337-337; items.*.hitboxes.*.pos_prev:397-397] | ult.article.spawn-pos-prev |
| sp_mario_side | Cape ground and air (next to Fox) | whole 620 | equal | - | - |
| sp_mario_cape_reflect | Cape reflecting Fox's blaster x4, turn | windowed, whole 720 | equal | victim percent (one float step of the reflect multiplication order) [suite: ignore percent] | ult.hit.reflect-order |
| sp_mario_up | Super Jump Punch ground (hits Fox) | windowed, whole 620 | 7 of 620 (p1.x.ultimate.motion@423) | Fox's motion hash for 7 ticks (pose family) [suite: x.ultimate.motion:423-429] | - |
| sp_mario_up_edge_a | Super Jump Punch air, ledge catch (tilted back) | whole 820 | equal | - | ult.mario.up-air-start |
| sp_mario_up_edge_b | Super Jump Punch air from below the ledge | whole 820 | equal | - | ult.mario.up-air-start |
| sp_mario_down | F.L.U.D.D. charge 50 + release, water on Fox | whole 620 | equal | - | - |
| sp_mario_fludd_hitw | F.L.U.D.D. tap and held at point blank (water push) | whole 720 | equal | - | ult.mario.fludd-water |
| sp_mario_fludd_cancelw | F.L.U.D.D. charge cancelled by shield, full charge, air | windowed, whole 840 | 6 of 840 (items.hb.pos@705) | the pump article's pose after a run: item pos and its hitboxes 705-720 (16 ticks) [suite: items.*.pos:705-720; items.*.hitboxes.*.pos:705-720; items.*.hitboxes.*.pos_prev:705-720] | ult.mario.fludd-pose (tag only) |
| sp_mario_fludd_ko | F.L.U.D.D. pushing Fox off the stage, run between casts | windowed, whole 1100 | 17 of 1100 (items.*.pos@741) | the pump article's pose 741-780 (40 ticks) [suite: items.*.pos:741-780; items.*.hitboxes.*.pos:741-780; items.*.hitboxes.*.pos_prev:741-780] | ult.mario.fludd-pose (tag only) |
| sp_mario_fludd_shield | F.L.U.D.D. water on a shield | whole 760 | equal | - | - |
| sp_mario_fludd_air | F.L.U.D.D. in the air, full charge | whole 800 | equal | - | ult.mario.fludd-air-fall |

### Donkey Kong

| scenario | special | suite compares | open run (windows removed) | what the windows hide | id |
|---|---|---|---|---|---|
| sp_donkey_ground | Giant Punch, Headbutt, Spinning Kong, Hand Slap on the ground | whole 960 | equal | - | - |
| sp_donkey_air | the four specials in the air | windowed, whole 1260 | 2 of 1260 (p0.hb.pos_prev@990) | Spinning Kong's first air box a record late (hitboxes 990-991) [suite: hitboxes.*:990-991] | ult.chrom.air-up-box-clock |
| sp_donkey_charge | Giant Punch charged until it fires itself | windowed, whole 800 | 4 of 800 (p1.pos@511) | the dummy's place for 4 ticks (511-514) [suite: p1:511-514] | - |
| sp_donkey_hit | Giant Punch tapped, hits Fox | whole 700 | equal | - | - |
| sp_donkey_punch_store | Giant Punch charge, shield cancel (stored), dash, stored punch | whole 720 | equal | - | ult.dk.punch-cancel |
| sp_donkey_side | Headbutt on Fox | whole 700 | equal | - | - |
| sp_donkey_slap | Hand Slap down B with 3 more presses | windowed, whole 800 | 24 of 800 (p0.hb.pos@338) | the 4th hitbox's pos and pos_prev for 77 ticks (338-414): the dash stop's 0.033 carried to the floor box [suite: hitboxes.3.pos:338-414; hitboxes.3.pos_prev:338-414] | - |
| sp_donkey_uphit | Spinning Kong on the ground, hits Fox | windowed, whole 700 | 10 of 700 (p1.anim_rate@359) | Fox's anim rate/frame/motion hash 359-367 and one event's hurtbox name (pose family) [suite: anim_rate:359-367; anim_frame:359-367; x.ultimate.motion:359-367; x.ultimate.motion_end:359-367; events.*.hurtbox:405-405] | - |
| sp_donkey_cargo_walk | cargo: carry, walk, turn, jump, forward throw | windowed, whole 680 | 62 of 680 (p1.pos@471) | the carried Fox's place 471-535 (both pos) and DK's motion vel 476-479 [suite: pos:471-535; vel.motion:476-479; vel.sum:476-479] | - |
| sp_donkey_cargo_uthrow | cargo up throw | whole 680 | equal | - | - |
| sp_donkey_cargo_bthrow | cargo back throw | whole 680 | equal | - | - |
| sp_donkey_cargo_dthrow | cargo down throw | windowed, whole 680 | 15 of 680 (p0.vel.stop@487) | one-tick stop speed (487), the victim's jostle 488-501, prev_state 524-548 [suite: vel.stop:487-487; vel.sum:487-487; vel.jostle:488-501; x.ultimate.prev_state:524-548] | - |
| sp_donkey_cargo_mash | cargo mash-out by Fox | windowed, to 585 of 760 | 176 of 760 (events.*.hitlag_attacker@520) | one event's hitlag_attacker 520-521 (windowed); nothing from 585: the escaped Fox faces the other way and lands 57 away (facing 585, pos 605: 171 ticks) [suite: events.*.hitlag_attacker:520-521; --to-tick 584] | ult.dk.cargo-mash (open, ground group order) |

### Link

| scenario | special | suite compares | open run (windows removed) | what the windows hide | id |
|---|---|---|---|---|---|
| sp_link_boomerang_reflect | Boomerang into Fox's reflector x2 (new, w28d) | to 383 of 700 | 339 of 700 (items.*.pos@345) | from 383: the reflected boomerang [suite: if items.*.pos:state=1; ignore items.*.hitboxes.*.pos_prev; ignore events.*.hurtbox] | ult.link.boomerang-reflect |
| sp_link_ground | the four ground specials (arrow, boomerang, bomb, spin) | windowed, whole 960 | equal | ALL items and events ignored (whole script) [suite: ignore items.*; ignore events.*] | - |
| sp_link_arrow | Bow tap x2 | windowed, whole 660 | 32 of 660 (items.*.pos@321) | held arrow pose (item pos while state 0 or 3), spawn pos_prev [suite: if items.*.pos:state=0; if items.*.hitboxes.*.pos:state=0; if items.*.hitboxes.*.pos_prev:state=0; items.*.hitboxes.*.pos_prev:336-336; items.*.hitboxes.*.pos_prev:416-416] | ult.pit.arrow-hold |
| sp_link_arrow_charge | Bow charged 40 | windowed, whole 640 | 73 of 640 (items.*.pos@321) | held arrow pose, 1 pos_prev [suite: if items.*.pos:state=0; if items.*.hitboxes.*.pos:state=0; if items.*.hitboxes.*.pos_prev:state=0; if items.*.pos:state=3; items.*.hitboxes.*.pos_prev:363-363] | ult.pit.arrow-hold |
| sp_link_arrow_full | Bow full charge, quick arrow into a shield | windowed, whole 720 | 137 of 720 (items.*.pos@341) | held arrow pose; dropped item kinds 156 and 36 (the arrow that hit a shield, the Fox shield) [suite: if items.*.pos:state=0; if items.*.hitboxes.*.pos:state=0; if items.*.hitboxes.*.pos_prev:state=0; if items.*.pos:state=3; drop kind 156; drop kind 36; items.*.hitboxes.*.pos_prev:431-431; items.*.hitboxes.*.pos_prev:368-368; i...] | ult.pit.arrow-hold |
| sp_link_arrow_reflect | Bow into Fox's reflector at two offsets | windowed, whole 640 | 32 of 640 (items.*.pos@353) | held arrow pose; dropped item kinds 156 and 36 [suite: if items.*.pos:state=0; if items.*.hitboxes.*.pos:state=0; if items.*.hitboxes.*.pos_prev:state=0; if items.*.pos:state=3; drop kind 156; drop kind 36; items.*.hitboxes.*.pos_prev:431-431; items.*.hitboxes.*.pos_prev:368-368; i...] | ult.pit.arrow-hold |
| sp_link_boomerang | Boomerang x2, out and back | windowed, whole 760 | 80 of 760 (items.*.pos@325) | item pos while state 1 (the returning boomerang's pos, ~80 ticks), events' hurtbox [suite: if items.*.pos:state=1; items.*.hitboxes.*.pos_prev:347-347; items.*.hitboxes.*.pos_prev:447-447; ignore events.*.hurtbox] | - |
| sp_link_boomerang_hit | Boomerang point blank, out and back | windowed, whole 640 | 22 of 640 (items.*.pos@371) | item pos while state 1 (22 ticks), hurtbox names [suite: if items.*.pos:state=1; ignore events.*.hurtbox; ignore items.*.hitboxes.*.pos_prev] | - |
| sp_link_boomerang_air | Boomerang in the air, angled up and down | to 769 of 880 | 172 of 880 (items.*.pos@377) | from 768 the end: the returning boomerang's hit two ticks late; item pos state 1 [suite: if items.*.pos:state=1; ignore events.*.hurtbox; ignore items.*.hitboxes.*.pos_prev] | ult.link.boomerang-return |
| sp_link_bomb | Remote Bomb pull, throw, explode | windowed, whole 760 | 37 of 760 (items.*.pos@337) | item pos in state 2 (the held bomb pose), hitlag_attacker [suite: if items.*.pos:state=2; items.*.hitboxes.*.pos_prev:387-387; ignore events.*.hitlag_attacker] | - |
| sp_link_bomb_hit | Bomb thrown at Fox, explosion on a fighter | windowed, whole 760 | 15 of 760 (items.*.pos@383) | item pos state 2, all item hitbox pos_prev, hitlag_attacker [suite: if items.*.pos:state=2; ignore events.*.hitlag_attacker; ignore items.*.hitboxes.*.pos_prev] | - |
| sp_link_bomb_hold | Bomb held until it explodes in hand, thrown back and down | windowed, whole 1000 | 237 of 1000 (items.*.pos@357) | the held bomb's pose (item pos in state 2, 235 ticks), hitlag_attacker, one tick of Fox's place / vel at 829-830 [suite: if items.*.pos:state=2; ignore events.*.hitlag_attacker; ignore items.*.hitboxes.*.pos_prev; pos:829-829; vel.motion:830-830; vel.sum:830-830] | ult.link.bomb-blast (closed for the blast in the hand) |
| sp_link_bomb_up | Bomb thrown up, in the air; B detonates the bomb | windowed, to 539 of 820 | 55 of 820 (items.*.pos@357) | the held bomb's pose; the bomb's pos 532-533; nothing after 538: the remote blast in the air hits Link (2.16 / 2.91 launch against 1.54 / 2.07, hitstun 34 against 32.6: 46 ticks) [suite: if items.*.pos:state=2; items.*.pos:532-533; items.*.hitboxes.*.pos:532-533; --to-tick 538] | ult.link.bomb-blast |
| sp_link_spin | Spin Attack ground, air, hit on Fox | whole 1000 | equal | - | ult.link.spin-air |

### Samus

| scenario | special | suite compares | open run (windows removed) | what the windows hide | id |
|---|---|---|---|---|---|
| sp_samus_cshot_reflect | Charge Shot into a reflector x2 (new, w28d) | to 422 of 700 | 204 of 700 (items.*.pos@335) | from 422: the reflected shot hits Samus; held pose [suite: if items.*.pos:state=0; if items.*.hitboxes.*.pos:state=0; if items.*.hitboxes.*.pos_prev:state=0; ignore items.*.hitboxes.*.pos_prev] | ult.samus.cshot-reflect |
| sp_samus_cshot_shield | Charge Shot into a shield x2 (new, w28d) | to 407 of 700 | 321 of 700 (items.*.pos@335) | from 407: the shield's damage of the weapon; held pose [suite: if items.*.pos:state=0; if items.*.hitboxes.*.pos:state=0; if items.*.hitboxes.*.pos_prev:state=0; ignore items.*.hitboxes.*.pos_prev] | ult.hit.weapon-shield-damage |
| sp_samus_cshot | Charge Shot x2 | windowed, whole 700 | 28 of 700 (items.*.pos@335) | the charge ball's pose (item pos while state 0), 28 ticks [suite: if items.*.pos:state=0; if items.*.hitboxes.*.pos:state=0] | ult.samus.cshot-hold |
| sp_samus_cshot_hit | Charge Shot point blank + air-fired second | to 556 of 800 | 320 of 800 (items.*.pos@381) | from 556: the air-fired shot leaves 1.3 lower and misses [suite: if items.*.pos:state=0; if items.*.hitboxes.*.pos:state=0; if items.*.hitboxes.*.pos_prev:state=0] | ult.samus.cshot-air-spawn (tag only) |
| sp_samus_cshot_store | Charge Shot charge, shield cancel (stored), fire, past full | windowed, whole 900 | 140 of 900 (items.*.pos@355) | charge ball pose; release place of the full charge 556-571 (0.35 / 0.6 off) [suite: if items.*.pos:state=0; if items.*.hitboxes.*.pos:state=0; if items.*.hitboxes.*.pos_prev:state=0; items.*.pos:556-571; items.*.hitboxes.*.pos:556-571; items.*.hitboxes.*.pos_prev:556-571] | ult.samus.cshot-air-spawn (tag only) |
| sp_samus_missile | Homing/super Missile (side B) x2 | to 549 of 700 | 2 of 700 (items.hb.pos_prev@341) | from 549 the end; spawn pos_prev [suite: items.*.hitboxes.*.pos_prev:341-341; items.*.hitboxes.*.pos_prev:441-441] | - |
| sp_samus_missile_n | Homing Missile x2 | windowed, whole 700 | 4 of 700 (items.hb.pos_prev@338) | spawn pos_prev, 1 item vel (355), 1 event's hurtbox [suite: items.*.hitboxes.*.pos_prev:338-338; items.*.hitboxes.*.pos_prev:438-438; items.*.vel:355-355; events.*.hurtbox:452-452] | - |
| sp_samus_missile_air | Homing Missile in the air | to 557 of 700 | 2 of 700 (items.hb.pos_prev@342) | from 557 (jostle only differs after); spawn pos_prev [suite: items.*.hitboxes.*.pos_prev:342-342] | - |
| sp_samus_missile_hit | Super Missile smashed at Fox, homing from standing | windowed, whole 760 | 75 of 760 (items.hb.pos_prev@387) | held missile pose; probe's unset hitlag_attacker [suite: if items.*.pos:state=0; if items.*.hitboxes.*.pos:state=0; if items.*.hitboxes.*.pos_prev:state=0; ignore events.*.hitlag_attacker; items.*.hitboxes.*.pos_prev:387-387] | - |
| sp_samus_screw_hit | Screw Attack ground and air on Fox | to 445 of 760 | 98 of 760 (p0.hb.pos@371) | from 445; the first rise step and the boxes 371-400 (0.9 low) [suite: pos:371-378; vel.motion:371-378; vel.sum:371-378; hitboxes.*:371-400] | ult.samus.screw-box (tag only) |
| sp_samus_screw_edge | Screw Attack air, ledge | whole 820 | equal | - | - |
| sp_samus_bomb_jump | Morph ball bomb, bomb jump | whole 900 | equal | - | ult.samus.bomb-ground |
| sp_samus_grapple | Grapple (dash grab), pummels, throw | whole 800 (wave 29a) | equal | - | ult.samus.grapple-pull |
| sp_samus_grapple_s30 / _s40 / _dfar / _dnear | standing grab 30 / 40 away, dash grab from 53 / 12 (wave 29a) | whole 620 | equal | - | ult.samus.grapple-pull |
| sp_samus_zair | Grab from standing, air Z grapple | whole 800 (wave 29a) | equal | - | ult.samus.air-lasso |
| sp_samus_zair_hit / _low / _apex / _run | air Z at four heights and speeds (wave 29a) | whole 620 | equal (apex: hook creep 440 .. 448, run: 411 .. 416 windowed) | hook place from status frame 14 | ult.samus.air-lasso, ult.samus.air-lasso-rope |

### Yoshi

| scenario | special | suite compares | open run (windows removed) | what the windows hide | id |
|---|---|---|---|---|---|
| sp_yoshi_ground | the four ground specials (egg lay, roll, bomb, egg throw) | to 608 of 960 | 78 of 960 (items.count@764) | nothing after 607 is compared; the open difference is only that this run does not name the eggs (the same script named, sp_yoshi_art, is equal over all 960) [suite: ignore events.*.hitbox; ignore events.*.hurtbox] | ult.yoshi.roll-energy |
| sp_yoshi_art | the same, with the articles named | to 608 of 960 (window stale) | equal (960) | nothing differs: the window is stale since 44a / 45c, the owner can drop `--to-tick 607` [suite: ignore events.*.hitbox; ignore events.*.hurtbox] | ult.yoshi.egg-throw |
| sp_yoshi_roll_a | Egg Roll, stick held full | to 466 of 700 (window stale) | equal (700) | nothing differs; items ignored and `--to-tick 465` are stale (the Egg Roll's eggs and hit_life are right since 44a) | ult.yoshi.roll-energy |
| sp_yoshi_roll_b | Egg Roll, stick half | whole 700 | equal | - | ult.yoshi.roll-energy |
| sp_yoshi_roll_edge | Egg Roll off the edge, Egg Throw recovery | whole 820 | equal | - | ult.yoshi.air-turn |
| sp_yoshi_roll_turn | Egg Roll turning in the roll | whole 700 | equal | - | ult.yoshi.roll-hit-life (closed 44a) |
| sp_yoshi_egg_lay | Egg Lay on Fox | windowed, whole 800 | 83 of 800 (p1.x.ultimate.motion_end@409) | Fox's motion_end 409-491 (the egg clock, pose family) and one egg ground flag (410); Yoshi (player 0) is ignored 491-800 (310 ticks) but the open run differs in nothing else, so that player window is stale [suite: x.ultimate.motion_end:409-491; items.*.ground:410-410; ignore-player 0:491-800] | ult.yoshi.egg-lay (closed 45c) |
| sp_yoshi_egg_mash | Egg Lay, Fox mashes | windowed, to 475 of 800 | 356 of 800 (p1.x.ultimate.motion_end@409) | to 474; after it Yoshi's facing (475), Fox's clip hash (498), the fall's gravity (499) and the egg's hitboxes (501): the mash-out and the fall (up to 263 ticks) [suite: motion_end:409-474; items.*.ground:410-474; --to-tick 474] | ult.yoshi.egg-clatter |
| sp_yoshi_egg_throw | Egg Throw forward / up | windowed, whole 900 | 1 of 900 (items.*.pos@575) | one tick of the egg's pos (0.23 in x) [suite: items.*.pos:575-575; ignore events.*.hitlag_attacker] | ult.yoshi.egg-throw (closed 44a) |
| sp_yoshi_egg_shield | Egg Throw into a shield | windowed, whole 800 | 1 of 800 (items.*.pos@555) | one tick of the egg's pos [suite: items.*.pos:555-555] | ult.yoshi.egg-throw (closed 44a) |
| sp_yoshi_bomb | Yoshi Bomb air and ground | windowed, whole 800 | 2 of 800 (p0.vel.motion@373) | one tick of the air start's carried vel (373) and one tick of the landing flags (567) [suite: vel.motion:373-373; vel.sum:373-373; ground / jumps_used / situation:567-567] | ult.yoshi.bomb-air (closed 44a) |

### Kirby

| scenario | special | suite compares | open run (windows removed) | what the windows hide | id |
|---|---|---|---|---|---|
| sp_kirby_ground | four ground specials (Inhale, Hammer, Stone, Cutter) | windowed, whole 960 | equal | energy_enabled bit [suite: ignore x.ultimate.energy_enabled] | - |
| sp_kirby_air | the four in the air | windowed, whole 1260 | 1 of 1260 (p0.hb.pos_prev@1020) | energy_enabled, motion_end, 1 pos_prev [suite: ignore x.ultimate.energy_enabled; ignore x.ultimate.motion_end; hitboxes.*.pos_prev:1020-1020] | - |
| sp_kirby_art | the four specials with the articles named | windowed, whole 960 | equal | energy_enabled bit [suite: ignore x.ultimate.energy_enabled] | - |
| sp_kirby_inhale_hold | Inhale held 80, nothing caught | whole 700 | equal | - | - |
| sp_kirby_inhale_hit | Inhale catch, the mouthful | to 587 of 700 | 292 of 700 (p1.pos@408) | from 587: the mouthful's escape (Kirby status 62); the victim's place in the mouth 393-586 [suite: pos:408-457; x.ultimate.motion_end:394-530; body.state:483-483; body.x.ultimate.timed:483-483; pos:458-586; x.ultimate.motion_end:531-586] | ult.kirby.eat-timeout (tag only); ult.kirby.mouth-place |
| sp_kirby_inhale_spit | Inhale catch, A spit (star) | windowed, whole 800 | 76 of 800 (p1.x.ultimate.motion_end@408) | the victim's place in the mouth 393-457 and the motion_end 394-530 [suite: pos:408-457; x.ultimate.motion_end:394-530; body.state:483-483; body.x.ultimate.timed:483-483] | ult.kirby.mouth-place |
| sp_kirby_spit_pct | star spit by percents (40 / 100) | to 517 of 600 | 192 of 600 (p1.pos@408) | mouth place; star ends a record before the game: from 517 (to 516) [suite: pos:408-457; x.ultimate.motion_end:394-530; body.state:483-483; body.x.ultimate.timed:483-483; body.state:517-517] | ult.kirby.star-cap (tag only) |
| sp_kirby_spit_pct2 | star spit (30 / 0) | windowed, whole 520 | 76 of 520 (p1.x.ultimate.motion_end@408) | mouth place [suite: pos:408-457; x.ultimate.motion_end:394-530; body.state:483-483; body.x.ultimate.timed:483-483] | ult.kirby.mouth-place |
| sp_kirby_spit_pct3 | star spit (0 / 20) | windowed, whole 520 | 86 of 520 (p1.x.ultimate.motion_end@408) | mouth place [suite: pos:408-457; x.ultimate.motion_end:394-530; body.state:483-483; body.x.ultimate.timed:483-483; body.state:493-493; body.x.ultimate.timed:493-493] | ult.kirby.mouth-place |
| sp_kirby_hammer_hit | Hammer Flip tap on Fox | whole 700 | equal | - | - |
| sp_kirby_hammer_charge | Hammer Flip held 60 | whole 800 | equal | - | - |
| sp_kirby_hammer_air | Hammer Flip in the air | whole 800 | equal | - | - |
| sp_kirby_cutter_hit | Final Cutter ground on Fox, the blade | windowed, whole 800 | 41 of 800 (p0.vel.gravity@402) | the rise's gravity for 8 ticks (402-409); victim hitstun 32 ticks (float step); 1 hitbox pos [suite: vel.gravity:402-409; hitboxes.*.pos:444-444; hitstun:455-486] | - |
| sp_kirby_cutter_air | Final Cutter air on Fox | windowed, whole 800 | 40 of 800 (p0.vel.gravity@404) | the rise's gravity 404-411; victim hitstun 32 ticks (float step) [suite: vel.gravity:404-411; hitstun:457-488] | - |
| sp_kirby_stone_hit | Stone air on Fox (armor) | windowed, whole 800 | 33 of 800 (p0.hb.pos_prev@434) | energy_enabled, motion_end, 1 pos_prev; victim hitstun 32 ticks (float step) [suite: ignore x.ultimate.energy_enabled; ignore x.ultimate.motion_end; hitboxes.*.pos_prev:434-434; hitstun:435-466] | - |
| sp_kirby_copy_mario | copy Mario: Fireball ground and air | windowed, whole 940 | 122 of 940 (p1.x.ultimate.motion_end@409) | mouth place 408-443; the fireball's first bounce 590-846 differs in the open run [suite: pos:408-432; ground:434-436; jumps_used:434-436; x.ultimate.situation:434-436; x.ultimate.motion_end:394-442; body.state:443-443; body.x.ultimate.timed:443-443; vel.damage:383-383; ignore items.*.id; ignore x.ultimate.energy_en...] | ult.kirby.fireball-bounce (tag only) |
| sp_kirby_copy_mario_ab | copy Mario, A+B | to 520 of 700 | 20 of 700 (p1.x.ultimate.motion_end@409) | mouth window; open: from 520 buttons/hitboxes [suite: pos:408-432; ground:434-436; jumps_used:434-436; x.ultimate.situation:434-436; x.ultimate.motion_end:394-442; body.state:443-443; body.x.ultimate.timed:443-443; vel.damage:383-383; ignore items.*.id; ignore x.ultimate.energy_en...] | - |
| sp_kirby_copy_mario_lose | copy Mario lost to a taunt | windowed, whole 760 | 9 of 760 (p1.x.ultimate.motion_end@409) | - [suite: pos:408-432; ground:434-436; jumps_used:434-436; x.ultimate.situation:434-436; x.ultimate.motion_end:394-442; body.state:443-443; body.x.ultimate.timed:443-443; vel.damage:383-383; ignore items.*.id; ignore x.ultimate.energy_en...] | - |
| sp_kirby_copy_donkey | copy DK: Giant Punch (held) | windowed, whole 940 | 29 of 940 (p1.pos@410) | mouth window; the held punch box (tolerance) [suite: pos:408-432; ground:434-436; jumps_used:434-436; x.ultimate.situation:434-436; x.ultimate.motion_end:394-442; body.state:443-443; body.x.ultimate.timed:443-443; vel.damage:383-383; ignore items.*.id; ignore x.ultimate.energy_en...] | - |
| sp_kirby_copy_link | copy Link: Bow | windowed, whole 940 | 238 of 940 (p1.pos@426) | ALL items from 541 to the end (400 ticks): the arrow in the hand and the bow [suite: pos:408-432; ground:434-436; jumps_used:434-436; x.ultimate.situation:434-436; x.ultimate.motion_end:394-442; body.state:443-443; body.x.ultimate.timed:443-443; vel.damage:383-383; ignore items.*.id; ignore x.ultimate.energy_en...] | ult.kirby.copy-bow (tag only) |
| sp_kirby_copy_samus | copy Samus: Charge Shot | windowed, whole 940 | 248 of 940 (p1.pos@409) | ALL items 554-890 (337 ticks): the charge ball rides Kirby's gun hand [suite: pos:408-432; ground:434-436; jumps_used:434-436; x.ultimate.situation:434-436; x.ultimate.motion_end:394-442; body.state:443-443; body.x.ultimate.timed:443-443; vel.damage:383-383; ignore items.*.id; ignore x.ultimate.energy_en...] | ult.samus.cshot-hold |
| sp_kirby_copy_yoshi | copy Yoshi: Egg Lay (wave 29c: whole 940, ult.yoshi.shell-hurtbox) | whole 940 | 24 of 940 (p1.pos@409) | the mouth window only (the shell hurtbox closed in 45c: Inhale catches Yoshi at 384) [suite: mouth window] | ult.yoshi.shell-hurtbox |
| sp_kirby_copy_fox | copy Fox: Blaster | windowed, whole 940 | 58 of 940 (p1.x.ultimate.motion_end@408) | mouth window [suite: pos:408-432; ground:434-436; jumps_used:434-436; x.ultimate.situation:434-436; x.ultimate.motion_end:394-442; body.state:443-443; body.x.ultimate.timed:443-443; vel.damage:383-383; ignore items.*.id; ignore x.ultimate.energy_en...] | - |
| sp_kirby_copy_pikachu | copy Pikachu: Thunder Jolt | windowed, whole 940 | 353 of 940 (p1.vel.damage@383) | mouth window; the jolt's run along the floor: 352 open ticks [suite: pos:408-432; ground:434-436; jumps_used:434-436; x.ultimate.situation:434-436; x.ultimate.motion_end:394-442; body.state:443-443; body.x.ultimate.timed:443-443; vel.damage:383-383; ignore items.*.id; ignore x.ultimate.energy_en...] | - |
| sp_kirby_copy_luigi | copy Luigi: Fireball | windowed, whole 940 | 16 of 940 (p1.x.ultimate.motion_end@409) | mouth window [suite: pos:408-432; ground:434-436; jumps_used:434-436; x.ultimate.situation:434-436; x.ultimate.motion_end:394-442; body.state:443-443; body.x.ultimate.timed:443-443; vel.damage:383-383; ignore items.*.id; ignore x.ultimate.energy_en...] | - |
| sp_kirby_copy_ness | copy Ness: PK Flash | windowed, whole 940 | 26 of 940 (p1.pos@409) | mouth window only [suite: pos:408-432; ground:434-436; jumps_used:434-436; x.ultimate.situation:434-436; x.ultimate.motion_end:394-442; body.state:443-443; body.x.ultimate.timed:443-443; vel.damage:383-383; ignore items.*.id; ignore x.ultimate.energy_en...] | ult.kirby.copy-open |
| sp_kirby_copy_captain | copy Captain Falcon: Falcon Punch | to 644 of 940 | 206 of 940 (p1.pos@408) | items 593-643 and the punch's boxes (0.01, a pose step); nothing after 643 [suite: pos:408-432; ground:434-436; jumps_used:434-436; x.ultimate.situation:434-436; x.ultimate.motion_end:394-442; body.state:443-443; body.x.ultimate.timed:443-443; vel.damage:383-383; ignore items.*.id; ignore x.ultimate.energy_en...] | ult.kirby.copy-open |
| sp_kirby_copy_purin | copy Jigglypuff: Pound | windowed, whole 940 | 56 of 940 (p1.anim_frame@36) | the Pound's boxes 672-720 (49 ticks) [suite: pos:408-432; ground:434-436; jumps_used:434-436; x.ultimate.situation:434-436; x.ultimate.motion_end:394-442; body.state:443-443; body.x.ultimate.timed:443-443; vel.damage:383-383; ignore items.*.id; ignore x.ultimate.energy_en...] | ult.kirby.copy-open |

### Fox

| scenario | special | suite compares | open run (windows removed) | what the windows hide | id |
|---|---|---|---|---|---|
| sp_fox_ground | the four ground specials | windowed, whole 960 | equal | - [suite: ignore events.*.hurtbox] | - |
| sp_fox_air | the four in the air | to 1007 of 1260 | 244 of 1260 (p0.hitboxes.count@1007) | from 1007: the air Fire Fox that lands in its start has its hitbox a tick off | ult.fox.firefox-start-land |
| sp_fox_blaster | Blaster taps, burst, close range | whole 800 | equal | - | - |
| sp_fox_hit | Illusion through Fox | whole 700 | equal | - | - |
| sp_fox_airhit | Illusion in the air through Fox | windowed, whole 700 | 5 of 700 (items.hb.pos@363) | the Illusion article's place 363-367 (the jostle push order) [suite: items.*:363-367; events.*.hitlag_attacker:364-364] | ult.fox.illusion-jostle |
| sp_fox_downhit | Reflector box hits Fox | windowed, whole 700 | 11 of 700 (p1.vel.jostle@332) | the hit stop creep and the dummy's jostle 332-342 [suite: vel.stop:332-342; vel.sum:332-342; vel.jostle:332-342] | ult.hit.ground-creep |
| sp_fox_uphit | Fire Fox next to Fox | windowed, whole 700 | 32 of 700 (p1.hitstun@418) | Fox's hitstun, one float step (418-449) [suite: hitstun:418-449] | - |
| sp_fox_firefox_air | air Fire Fox into the floor (landing) | windowed, whole 800 | 1 of 800 (p0.vel.gravity@363) | gravity at 363 (1 tick) [suite: vel.gravity:363-363; vel.sum:363-363] | - |
| sp_fox_firefox_back | Fire Fox aim against the facing | whole 800 | equal | - | - |
| sp_fox_firefox_chg | Fire Fox stick moved during the start | whole 800 | equal | - | - |
| sp_fox_firefox_dir | Fire Fox diagonal, landing | whole 800 | equal | - | - |
| sp_fox_firefox_dirr | Fire Fox facing right | whole 800 | equal | - | - |
| sp_fox_firefox_turnair | air Fire Fox with a turn | whole 800 | equal | - | - |
| sp_fox_illusion_edge | ground Illusion off the end | whole 600 | equal | - | - |
| sp_fox_illusion_airedge | air Illusion over the ledge | to 495 of 700 | 67 of 700 (items.hb.pos_prev@409) | to 494 of 700: the air Illusion is 5.4 shorter in the game from 409; article pos 409-411 [suite: items.*.pos:409-411; items.*.hitboxes.*.pos:409-410; items.*.hitboxes.*.pos_prev:409-410] | 42d (open: recorded specification) |
| sp_fox_reflector | Reflector reflecting Falco's laser x2 | windowed, whole 760 | 431 of 760 (items.hb.pos_prev@307) | the reflected laser's victim percent (one float step 5.292 vs 5.2919993) [suite: percent:330-759; items.*.hitboxes.*.pos_prev:307-307; items.*.hitboxes.*.pos_prev:507-507] | ult.article.spawn-pos-prev |
| sp_fox_reflector_flick | Reflector with a buffered down flick (spot dodge) | SKIPPED | 439 of 760 (items.*.hitboxes.*.pos_prev@307) | SKIPPED in the suite (the game takes ESCAPE the tick the start ends; one record late in the sim) | 42d (open: recorded specification) |

### Falco

| scenario | special | suite compares | open run (windows removed) | what the windows hide | id |
|---|---|---|---|---|---|
| sp_falco_ground | ground four | windowed, whole 960 | 2 of 960 (items.hb.pos_prev@348) | - [suite: items.*.hitboxes.*.pos_prev:348-348; hitboxes.*.pos_prev:625-625] | - |
| sp_falco_air | air four | windowed, whole 1260 | 1 of 1260 (p0.hb.pos_prev@771) | 1 hitbox pos_prev (771) [suite: hitboxes.*.pos_prev:771-771] | - |
| sp_falco_blaster | Blaster x2 | windowed, whole 620 | 2 of 620 (items.hb.pos_prev@328) | spawn pos_prev [suite: items.*.hitboxes.*.pos_prev:328-328; items.*.hitboxes.*.pos_prev:388-388] | ult.article.spawn-pos-prev |
| sp_falco_hit | Phantasm through Fox | whole 700 | equal | - | - |
| sp_falco_uphit | Fire Bird next to Fox | whole 700 | equal | - | - |
| sp_falco_reflector | Reflector reflecting Fox's laser | windowed, whole 760 | 2 of 760 (p0.hb.pos_prev@323) | pos_prev of a hitbox [suite: hitboxes.*.pos_prev:323-323; hitboxes.*.pos_prev:523-523] | - |

### Pikachu

| scenario | special | suite compares | open run (windows removed) | what the windows hide | id |
|---|---|---|---|---|---|
| sp_pikachu_jolt_reflect | Thunder Jolt into a reflector x2 (new, w28d) | to 397 of 700 | 303 of 700 (items.*.pos@397) | from 397: the reflected jolt's place [suite: ignore items.*.hitboxes.*.pos_prev] | ult.pikachu.jolt-reflect |
| sp_pikachu_jolt_shield | Thunder Jolt into a shield x2 (new, w28d) | to 399 of 700 (window stale) | 189 of 700 (p1.shield.size@511) | nothing is wrong before 511 (the window to 398 is stale: shield damage of the Jolt is right); from 511 Fox's shield release (state 27 against 71, 129 ticks) | ult.hit.weapon-shield-damage (closed for the Jolt up to 510) |
| sp_pikachu_ground | Jolt, Skull Bash, Thunder (cloud, bolts, strike), Quick Attack | windowed, whole 960 | 1 of 960 (p0.hitboxes.count@656) | the strike's body box lasts a tick longer than the game's (hitbox count at 656) [suite: hitboxes.*:656-656] | ult.pikachu.thunder-articles |
| sp_pikachu_air | the four in the air | windowed, whole 1260 | 63 of 1260 (p0.percent@722) | Pikachu's percent from 722 (the game adds 1.2 to Pikachu one tick before his KO, 63 ticks): a Pikachu-side event is hidden [suite: events.*:722-722; events.count:722-722; percent:722-784] | ult.pikachu.ko-damage |
| sp_pikachu_jolt | Thunder Jolt x2 | whole 660 | equal | - | - |
| sp_pikachu_jolt_hit | Jolt next to Fox | whole 600 | equal | - | - |
| sp_pikachu_jolt_edge | Jolt over the stage edge | whole 600 | equal | - | - |
| sp_pikachu_skull_hit | Skull Bash hits Fox | whole 600 | equal | - | - |
| sp_pikachu_skull_long | Skull Bash charged long | whole 800 | equal | - | - |
| sp_pikachu_skull_air | Skull Bash in the air | whole 700 | equal | - | - |
| sp_pikachu_skull_shield | Skull Bash into a shield | whole 600 | equal | - | - |
| sp_pikachu_thunder_hit | Thunder from a dash, strike hits Fox | windowed, whole 800 | 1 of 800 (p0.hitboxes.count@362) | 1 tick of the strike's hitbox list (362) [suite: hitboxes.*:362-362] | ult.pikachu.thunder-articles |
| sp_pikachu_thunder_air | Thunder in the air | windowed, whole 800 | 1 of 800 (p0.hitboxes.count@366) | 1 tick (366) [suite: hitboxes.*:366-366] | ult.pikachu.thunder-articles |
| sp_pikachu_thunder_near | Thunder beside Fox, Pikachu struck | windowed, whole 800 | 24 of 800 (p0.x.ultimate.kinetic_type@373) | bolts' items 375-392 and kinetic type 373-395 (the struck caster's hit stop) [suite: items.*:375-392; items.count:384-392; x.ultimate.kinetic_type:373-395; hitboxes.*:397-397] | ult.pikachu.thunder-open |
| sp_pikachu_up_hit | Quick Attack hits Fox | whole 600 | equal | - | - |
| sp_pikachu_qa_side | Quick Attack toward Fox | windowed, whole 600 | 1 of 600 (events.count@358) | event count one tick off (358) [suite: events.count:358-358] | - |
| sp_pikachu_qa_edge | Skull Bash from a run ending at the edge | whole 600 (wave 29b) | equal | - (the run brake with the stick toward the end leaves the floor 0.0175 past it); new `sp_pikachu_skull_edge_slow` / `_early` equal too | ult.pikachu.skullbash-edge |

### Pichu

| scenario | special | suite compares | open run (windows removed) | what the windows hide | id |
|---|---|---|---|---|---|
| sp_pichu_ground | four ground specials | to 646 of 960 | 1 of 960 (p0.hitboxes.count@648) | to 645 of 960; items ignored; one event window [suite: ignore items.*; events.*:394-394; events.count:394-394] | - |
| sp_pichu_art | the four with articles named | windowed, whole 960 | 1 of 960 (p0.hitboxes.count@648) | 1 hitbox count tick [suite: hitboxes.*:648-648] | - |
| sp_pichu_air | the four in the air | windowed, whole 1260 | 1 of 1260 (p0.vel.motion@1097) | 1 tick motion [suite: vel.motion:1097-1097; vel.sum:1097-1097] | - |
| sp_pichu_jolt_hit | Thunder Jolt next to Fox | whole 600 | equal | - | - |
| sp_pichu_skull_hit | Skull Bash hits Fox (self damage) | whole 600 | equal | - | - |
| sp_pichu_skull_long | Skull Bash long | whole 800 | equal | - | - |
| sp_pichu_skull_air | Skull Bash air | whole 700 | equal | - | - |
| sp_pichu_skull_shield | Skull Bash into a shield | whole 600 | equal | - | - |
| sp_pichu_thunder_hit | Thunder from a dash | windowed, whole 800 | 1 of 800 (p0.hitboxes.count@354) | 1 hitbox-list tick (354) [suite: hitboxes.*:354-354] | - |
| sp_pichu_thunder_air | Thunder air | windowed, whole 800 | 1 of 800 (p0.hitboxes.count@356) | 1 tick (356) [suite: hitboxes.*:356-356] | - |
| sp_pichu_thunder_near | Thunder beside Fox, Pichu struck | windowed, whole 800 | 23 of 800 (p0.x.ultimate.kinetic_type@365) | kinetic type 365-387, 1 hitbox tick [suite: x.ultimate.kinetic_type:365-387; hitboxes.*:388-388] | ult.pikachu.thunder-open |
| sp_pichu_up_hit | Quick Attack hits Fox | whole 600 | equal | - | - |
| sp_pichu_qa_side | Quick Attack toward Fox | whole 600 | equal | - | - |

### Luigi

| scenario | special | suite compares | open run (windows removed) | what the windows hide | id |
|---|---|---|---|---|---|
| sp_luigi_fire_reflect | Fireball into a reflector x2 (new, w28d) | windowed, whole 700 | 2 of 700 (items.hb.pos_prev@357) | Luigi's percent after the reflected hit (one float step) [suite: items.*.hitboxes.*.pos_prev:357-357; items.*.hitboxes.*.pos_prev:517-517; ignore percent] | ult.hit.reflect-order |
| sp_luigi_fire_shield | Fireball into a shield x2 (new, w28d) | to 401 of 700 | 299 of 700 (p1.anim_rate@401) | from 401: the shield's damage of the weapon [suite: ignore items.*.hitboxes.*.pos_prev] | ult.hit.weapon-shield-damage |
| sp_luigi_neutral | Fireball x2 | windowed, whole 620 | 2 of 620 (items.hb.pos_prev@337) | spawn pos_prev [suite: items.*.hitboxes.*.pos_prev:337-337; items.*.hitboxes.*.pos_prev:397-397] | ult.article.spawn-pos-prev |
| sp_luigi_fire_hit | Fireball point blank and standing | whole 700 | equal | - | - |
| sp_luigi_ground | the four ground specials (hits Fox) | windowed, whole 960 | 34 of 960 (items.hb.pos_prev@357) | boxes' pos 676-768 (93 ticks), Fox's motion hash/pose 662-959 and place 676-692 [suite: items.*.hitboxes.*.pos_prev:357-357; ignore events.*.hurtbox; hitboxes.*.pos:676-768; hitboxes.*.pos_prev:676-769; p1:676-692; x.ultimate.motion:662-959; x.ultimate.motion_end:662-959; anim_rate:662-675; anim_frame:667-959] | - |
| sp_luigi_up_hit | Super Jump Punch next to Fox | windowed, whole 700 | 3 of 700 (p0.vel.motion@333) | carried run 333; the first box's z sign 340-341 [suite: vel.motion:333-333; vel.sum:333-333; hitboxes.*.pos:340-341; hitboxes.*.pos_prev:340-341] | - |
| sp_luigi_up_edge | Super Jump Punch air ledge | whole 820 | equal | - | - |
| sp_luigi_smash | dash attack / forward smash / down tilt (not a special) | windowed, whole 700 | 207 of 700 (p1.vel.damage_no_stop@348) | player 1 ignored from 348 [suite: p1:348-699; hitboxes.*.pos:366-554; hitboxes.*.pos_prev:366-554; vel.jostle:365-554] | ult.hit.ground-slide |
| sp_luigi_aerial | aerials (not a special) | windowed, whole 700 | equal | jostle 384-401 [suite: vel.jostle:384-401; pos:385-401] | - |
| sp_luigi_missile_series | Green Missile x8 taps | to 527 of 1060 | 491 of 1060 (p0.vel.sum@527) | from 527: the end's creep and the fall after the hit stop | ult.luigi.missile-power |
| sp_luigi_missile_full | Green Missile held past full | to 690 of 800 | 110 of 800 (p1.anim_frame@690) | from 690 | ult.luigi.missile-power |
| sp_luigi_side_hit | Green Missile tapped from a run | whole 800 | 440 of 800 (p0.vel.jostle@353) | SKIPPED (landing 366: the sim's missile lands 1 tick late, the end clip frame 1.22 vs 5.25) | ult.luigi.missile-end |
| sp_luigi_side_hold | Green Missile charged 80, released | whole 800 | 388 of 800 (p0.vel.gravity@412) | SKIPPED (the charge's end gravity 412, state 484 vs 14 from 434) | ult.luigi.missile-power |
| sp_luigi_down_hit | Cyclone ground | whole 800 | 45 of 800 (p1.anim_rate@352) | SKIPPED | ult.luigi.cyclone-rise |
| sp_luigi_cyclone_mash | Cyclone mashed on the ground | to 392 of 800 | 396 of 800 (p1.x.ultimate.motion@392) | to 391; after it Fox's clip / anim rate in the Cyclone (motion 392, rate 392), one event's hitbox / hurtbox (402), gravity 415 | ult.luigi.cyclone-rise |
| sp_luigi_cyclone_air | Cyclone mashed in the air | windowed, whole 800 | 1 of 800 (items.*.hitboxes.*.pos_prev@474) | one pos_prev tick (474) [suite: items.*.hitboxes.*.pos_prev:474-474] | ult.luigi.cyclone-rise (closed for the air Cyclone mashed) |
| sp_luigi_air | the four in the air | whole 1260 | 415 of 1260 (items.*.hitboxes.*.pos_prev@343) | SKIPPED (the air Fireball is made twice on landing; Cyclone rise) | ult.luigi.air-fireball |
| sp_luigi_air_hit | Cyclone in the air on Fox | whole 800 | 449 of 800 (p0.vel.control@351) | SKIPPED | ult.luigi.cyclone-rise |

### Ness

| scenario | special | suite compares | open run (windows removed) | what the windows hide | id |
|---|---|---|---|---|---|
| sp_ness_pkflash | PK Flash tapped x2 | whole 700 | equal | - | - |
| sp_ness_pkflash_ctl | PK Flash steered | whole 600 | equal | - | - |
| sp_ness_flash_hit | PK Flash steered into Fox | whole 800 | equal | - | - |
| sp_ness_pkfire_hit | PK Fire hits Fox, pillar | to 440 of 700 | 269 of 700 (items.hb.pos_prev@344) | to 439 of 700: after it Fox's landing (the pillar's last hits at 440 / 447) [suite: items.*.hitboxes.*.pos_prev:344-344; anim_rate:349-356; x.ultimate.motion:356-356; x.ultimate.motion_end:356-356; ignore events.*.hurtbox] | ult.ness.fire-last-hits |
| sp_ness_pkfire_reflect | PK Fire into a reflector x2 | windowed, whole 700 | 2 of 700 (items.hb.pos_prev@358) | spawn pos_prev [suite: items.*.hitboxes.*.pos_prev:358-358; items.*.hitboxes.*.pos_prev:458-458] | - |
| sp_ness_pkfire_shield | PK Fire pillar on a shield | to 386 of 760 | 215 of 760 (items.*.hitboxes.*.pos_prev@384) | to 385 of 760: the shield's health and the pillar hits on it [suite: items.*.hitboxes.*.pos_prev:384-384] | ult.ness.fire-shield |
| sp_ness_pkthunder_hit | PK Thunder head and trail hit Fox | whole 700 | equal | - | - |
| sp_ness_pkthunder_shield | PK Thunder on a shield | whole 700 | equal | - | - |
| sp_ness_thunder | PK Thunder steered on the ground | whole 800 | equal | - | - |
| sp_ness_thunder_reflect | PK Thunder at a reflector | whole 760 | equal | - | - |
| sp_ness_thunder_self | PK Thunder hits Ness (PK Thunder 2) | whole 760 | equal | - | - |
| sp_ness_magnet | PSI Magnet absorbs blasters | whole 700 | equal | - | - |
| sp_ness_magnet_heal | PSI Magnet heals | whole 700 | equal | - | - |
| sp_ness_magnet_air | PSI Magnet in the air | windowed, whole 700 | 17 of 700 (items.*.pos@336) | the absorbed item's circle 336-352 and percent 351-352 [suite: items.*:336-352; items.count:336-352; percent:351-352] | ult.absorber.air-lag |
| sp_ness_air | the four in the air | to 767 of 1260 | 174 of 1260 (items.hb.pos_prev@564) | to 766 of 1260: the air PSI Magnet's gravity from 767 (0.655 vs 0.104); 1 pos_prev [suite: items.*.hitboxes.*.pos_prev:564-564] | suite.sh comment (open) |

### Captain Falcon

| scenario | special | suite compares | open run (windows removed) | what the windows hide | id |
|---|---|---|---|---|---|
| sp_captain_ground | the four ground specials (Punch, Raptor, Dive, Kick) | to 783 of 960 | 177 of 960 (p0.percent@783) | to 782 of 960: afterwards the dummy Fox recovers with Fire Fox into Falcon (the dummy plays its own state) [suite: ignore items.*] | - |
| sp_captain_art | the same with articles named | to 634 of 960 | 177 of 960 (p0.percent@783) | to 633 of 960 | - |
| sp_captain_air | the four in the air | windowed, whole 1260 | 37 of 1260 (p0.vel.sum@802) | the air Dive's control energy 802-814 and its grab boxes 814-830; the Kick's carried y 1017/1030 and boxes 1030-1036 [suite: vel.control:802-814; vel.sum:802-814; grabboxes.*.pos:814-830; vel.motion:1017-1017; vel.sum:1017-1017; vel.motion:1030-1030; vel.sum:1030-1030; hitboxes.*:1030-1036] | ult.captain.dive-air-control |
| sp_captain_punch_hit | Falcon Punch KOs Fox | to 399 of 700 | 301 of 700 (p0.state_frame@399) | to 398 of 700 (the KO finish camera stops both fighters 9 ticks short) | ult.captain.punch-ko-stop |
| sp_captain_raptor_hit | Raptor Boost into Fox | whole 700 | equal | - | ult.captain.raptor-fall-land |
| sp_captain_dive_hit | Falcon Dive grab and throw | windowed, whole 700 | 1 of 700 (events@364), wave 29b | the throw's first 0-damage hit at 364 is no event in the sim [suite: events.*:364-364; events.count:364-364; percent:364-364]; the cling's pose is closed (ult.captain.dive-cling-pose) | ult.captain.dive-tail |
| sp_captain_kick_edge | ground Kick off the floor's end | whole 600 | equal | - | - |
| sp_captain_kick_airedge | air Kick over the ledge | whole 700 | equal | - | - |

### Jigglypuff

| scenario | special | suite compares | open run (windows removed) | what the windows hide | id |
|---|---|---|---|---|---|
| sp_purin_ground | four ground specials | windowed, whole 960 | 6 of 960 (p0.anim_frame@5) | anim_frame 5-10 (pose) [suite: anim_frame:5-10] | - |
| sp_purin_air | four in the air | windowed, whole 1260 | 6 of 1260 (p0.anim_frame@5) | anim_frame 5-10 [suite: anim_frame:5-10] | - |
| sp_purin_pound_hit | Pound hits Fox | windowed, whole 700 | 6 of 700 (p0.anim_frame@5) | anim_frame 5-10 [suite: anim_frame:5-10] | - |
| sp_purin_pound_air | Pound in the air | windowed, whole 700 | 6 of 700 (p0.anim_frame@5) | anim_frame 5-10 [suite: anim_frame:5-10] | - |
| sp_purin_roll_hit | Rollout hits Fox | windowed, whole 800 | 6 of 800 (p0.anim_frame@5) | anim_frame 5-10 [suite: anim_frame:5-10] | - |
| sp_purin_roll_long | Rollout charged 110 | windowed, whole 800 | 6 of 800 (p0.anim_frame@5) | anim_frame 5-10 [suite: anim_frame:5-10] | - |
| sp_purin_roll_edge | Rollout off the edge | to 391 of 720 | 335 of 720 (p0.anim_frame@5) | to 390 of 720: the first end record brakes 0.065 more in the game [suite: anim_frame:5-10] | ult.purin.roll-end (tag only) |
| sp_purin_roll_shield | Rollout into a shield | to 429 of 760 | 365 of 760 (p0.anim_frame@5) | to 400 of 760 [suite: anim_frame:5-10] | ult.purin.roll-shield (tag only) |
| sp_purin_roll_turn | Rollout turning | to 471 of 720 | 288 of 720 (p0.anim_frame@5) | to 437 of 720: Fox's flinch at the hit [suite: anim_frame:5-10] | ult.purin.roll-hit-flinch (tag only) |
| sp_purin_sing_hit | Sing next to Fox | windowed, whole 800 | 6 of 800 (p0.anim_frame@5) | anim_frame 5-10 [suite: anim_frame:5-10] | - |
| sp_purin_sing_air | Sing in the air | windowed, whole 800 | 6 of 800 (p0.anim_frame@5) | anim_frame 5-10 [suite: anim_frame:5-10] | - |
| sp_purin_sing_mash | Sing, Fox mashing at 60 percent | to 403 of 900 | 461 of 900 (p0.anim_frame@5) | to 402 of 900 (script fault: Fox's mash starts before the Sing arrives) [suite: anim_frame:5-10] | script fault |
| sp_purin_rest_hit | Rest hits Fox | windowed, whole 800 | 6 of 800 (p0.anim_frame@5) | anim_frame 5-10 [suite: anim_frame:5-10] | - |
| sp_purin_rest_air | Rest in the air | windowed, whole 800 | 6 of 800 (p0.anim_frame@5) | anim_frame 5-10 [suite: anim_frame:5-10] | - |
| sp_purin_rest_shield | Rest on a shield | windowed, whole 800 | 6 of 800 (p0.anim_frame@5) | anim_frame 5-10 (pose) [suite: anim_frame:5-10] | ult.purin.rest-shield (closed by 44c) |

## Wave 39a (2026-11-07, status_interpreter.md 55a): the jostle family

The "jostle family" windows of the audits (`JF` in tools/suite.sh, the `vel.jostle` / `pos` / `hitboxes.*.pos` ignores of Kazuya, Sephiroth, Terry, Byleth, Incineroar, Pac-Man, Piranha Plant, Inkling, Ridley) hid four mechanisms of the shared box that are modelled now: fixed boxes (`enable_fix_jostle_area[_xy]`, about the rhombus centre, a tick late), the Trans offset in non-move motions, the missing nodes (Pac-Man's ten, Piranha Plant's root points) and the air / air push (table 0.4). Equal to the game over the whole scenario since: sp_pacman_hit (700 ticks), sp_wiifit_aerial, sp_koopa_hit, the tech3_meteor family; jostle equal to the first other difference: sp_master_shit_air (373), sp_inkling_roller (453), sp_inkling_ground (613), sp_dolly_hit (377). Not yet: the `JF` windows of sp_demon_* / sp_edge_* were not re-measured (Kazuya's steps and sword hits set `set_push_speed_x_overlap_rate_status`, divergence ult.jostle.push-speed-x) and the pose boxes (ult.jostle.pose-box-open).
