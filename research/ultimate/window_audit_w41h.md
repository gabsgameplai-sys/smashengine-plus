# Window audit of tools/suite.sh, Ultimate arm (wave 41h)

Scope: every comparison window of the Ultimate suite (`--to-tick`, `--ignore`, `--ignore-ticks`, `--ignore-player-ticks`,
`--ignore-if`), measured, ranked, and tried for removal after waves 38-40 (jostle, hit stop, tumble, thrown lag, set-weight
gravity, RNG streams). Base: 1731 pass, 0 fail. After: 1731 pass, 0 fail.

## Method

1. One full suite run with `SUITE_DIFFS=1` saved each scenario's sim trace and window options (`.diffx`).
2. For each of the 1731 scenarios `tracediff` was rerun on the saved sim trace: with all windows, with none (the "open" count),
   then a greedy leave-one-out over the window units (every flag with its value is one unit), then every kept `--to-tick` was
   raised to the tick before its first open difference when the run stayed at 0 (the sim does not depend on the windows, so no
   re-simulation is needed). The `--ignore 'hurtboxes.*'` of the pose-blend family and the item-kind alignment options
   (`--drop-item-kind`, `--keep-item-kind`) were left alone in this step.
3. The results were applied to the suite lines mechanically (a unit goes only when every scenario its line matches dropped it),
   then the whole suite was rerun.
4. The hurtbox ignore (1573 scenarios carry it) was tried separately: see "Hurtboxes".

Scenarios with more than 40 window units (the Pikmin scenarios carry about 147 conditional `--ignore-if` units each) were
tested whole (open) and for their `--to-tick` only; their unit lists were not pruned one by one.

## Result

| | before | after |
|---|---|---|
| window units dropped | | 612 (27 suite lines deleted, 295 shortened) |
| `--to-tick` windows raised | | 45 |
| declared hidden ticks (union of ignore ranges + the to-tick tails), all scenarios | 286,567 | 202,045 |
| same, without the input_buffer_* scenarios | 190,749 | 175,081 |
| scenarios with a whole-field `--ignore` (not hurtboxes) | 414 | 346 |
| hurtbox ignore kept | 1573 scenarios | 1371 (202 compare hurtboxes whole now, `tools/ult/hurtbox_clean.txt`) |

"Declared" ticks overstate what is hidden: many ranges cover ticks that agree. The ticks that still differ with every window
removed (the "open" count) is what matters; it is unchanged by the removals by construction (a unit was dropped only when it hid
nothing), except for the 45 raised `--to-tick` windows, which hid ticks that agreed. Open ticks over all kept windows (without
hurtboxes): 177,062 in 1098 scenarios, of which 6,056 in the input_buffer_* scenarios (by design, below).

The biggest windows stayed: they hide real divergences. The removals came from the long tail (a window written for one wave's
gap that a later wave fixed). The 20 largest windows by declared width, before and after:

| scenario | declared before -> after | open ticks | first open tick: field | cause |
|---|---|---|---|---|
| sp_brave_various | 1780 -> 1780 | 48 | 461: items.0.hitboxes.0.pos_prev | spawn record's pos_prev (ult.article.spawn-pos-prev); the ranges are broader than the 48 ticks that differ; tighten when Hero is next touched |
| sp_tantan_smash | 1308 -> 448 | 860 | 0: items.* pos / vel | Min Min's arm articles' fitted places and speeds (ult.tantan.arm-reach); to 811, the air arm article from 812 |
| mv2_ledge_mario / _donkey / _fox | 1260 / 929 / 760 | 360 / 470 / 70 | 886 / 1217 / 1386: events + percent, then state | the hit event of 1.2 percent on port 0 while falling below the ledge (no attacker in the sim) and then the landing / KO sequence (kinetic type 16 against 1); not traced, a stage or blast-zone event is likely |
| sp_littlemac_ko | 1064 -> 1064 | 1056 | 336: p1.buttons | the older recording of the KO Punch script; superseded by sp_littlemac_ko3 (kept as the to-335 specification, specials_audit_ryu_ken_terry_mac.md) |
| mv2_pass_fox | 1026 -> 1026 | 910 | 376: anim_frame / state | the squat out of a fall-special landing (ult.pass.drop-timing) |
| sp_ridley_ground | 1018 | | | skipped by the suite (superseded by the _art / _away recordings); the window is dead text |
| sp_tantan_art / _swap | 1006 / 803 -> 459 / 316 | | 0: items.* pos / vel | as sp_tantan_smash |
| sp_gekkouga_smash | 921 | 921 | 339: p1.vel.damage_no_stop | Fox's jostle push by the dash and the dair's gravity (shared jostle / damage_no_stop family) |
| sp_pickel_steve_block_life | 906 | 953 | 724: state, kinetic type | the block is a piece here, the item 430 is dropped (wave 35g); the block-life status after 724 |
| sp_trail_air | 895 | 710 | 342: items.0.hitboxes.0.pos_prev; 366: anim_frame | the air Fire's end from 366 (open); the spawn record's pos_prev |
| sp_buddy_air | 891 | 362 | 339: pos_prev | the air egg's bounce on the floor from 370, the air Beak Bomb's start one tick short from 564 |
| sp_kamui_air | 875 | 875 | 343: pos_prev | the air Dragon Fang Shot's dragon hits Fox in record 386 in the game and 387 here |
| sp_krool_air | 821 | 822 | 394: pos_prev | the cannonball made on the landing tick sits 0.07 off (ult.krool.air-ball-spawn) |
| sp_littlemac_air | 809 | 818 | 442: p0.hitboxes.0.pos_prev | the lunge meets Fox a tick early at 451 (contact test) |
| sp_master_dhit_air | 800 | 447 | 353: items.0.id | KO finishing-hit stop cut from 434 (ult.hit.ko-stop-cut), jostle depth after an air hit |
| sp_chrom_shield / sp_roy_shield | 798 | 334 | 354: p0.hitboxes.0.pos | the jostle box in the pose blend (ult.roy.jostle-box-blend); from 489 the first Dancing Blade hit on the shield |
| sp_jack_arsene_air | 787 | 686 | 321: items.0.vel | his rise in the air is a spring on the fighter's (ult.jack.doyle-air-follow) |
| shield_furafura_slow / _stick | 787 | 787 / 754 | 713: p1.anim_frame, motion | the dizzy stand -> FURAFURA loop clip switch: the game starts the loop clip (hash 0x844853330) at 713, the sim a tick later (it plays frame 50 of the stand clip first) |

## Remaining windows, ranked by open ticks (families)

| family | scenarios | open ticks | what is hidden |
|---|---|---|---|
| sp_pikmin_* | 23 | 15,935 | the follow AI's item states (`items.*.state` while a Pikmin follows or waits), the smash / air attack states (ult.pikmin.smash-open), Pikmin deaths (ult.pikmin.* in claims.toml); about 147 `--ignore-if` units per scenario, not pruned one by one |
| sp_pickel_* (Steve) | 46 | 9,961 | the plate / cart / TNT item states and Steve's block-life status; Steve runs on the hand port in part |
| sp_elight_* / sp_eflame_* | 15 | 11,292 | the sword articles' places and flights (`items.*.pos`, `vel`: ult.eflame.esword-air, ult.elight.air-landing-boxes, ult.elight.ray-article, ult.elight.swap) |
| input_buffer_* | 26 | 6,056 | by design: the scripts exercise fighter 0's input buffer, port 1, items and events are not compared (whole-run `--ignore-player-ticks 1:0-99999`, `--ignore items.*`, `--ignore events.*`); the per-run units that hid nothing went |
| sp_demon_* | 50 | 4,651 | the air attacks' first-tick rise (ult.demon.dair), the Rage state tail, the Devil Blaster hit's DOWN timing (ult.demon.t*) |
| sp_master_* (Byleth) | 38 | 4,266 | the Aymr / spear stop energies after a hit (ult.master.*), the shared jostle slide after a landing |
| sp_lucario_*, sp_koopajr_*, sp_wario_*, sp_littlemac_*, sp_jack_*, sp_toonlink_*, sp_kirby_* | 11-30 each | 3,500-4,200 each | per-fighter, each with its claim named on the suite line |
| shield_* / mv2_* / mv_* | 17 | 4,600 | furafura loop clip (above), ledge fall event, pass squat, land air control (ult.escape-air.slide-control) |

The full per-scenario list is reproducible: `tools/suite.sh` with `SUITE_DIFFS=1`, then `tracediff` on each `.diffx` with the
window options dropped (`tools/ult/ultdiff SCENARIO --open` does it for one scenario).

## Hurtboxes

The pose-blend family's `--ignore 'hurtboxes.*'` (suite.sh lines `sp_murabito_*|...`, `mv_*|mv2_*`, `shield_*` and others) hides
the hurtbox records over the whole run. Tried with every other kept window in place: 202 of the 1573 scenarios equal the
game's hurtboxes over the whole run (22 shield_*, 17 sp_tread_*, 15 sp_duckhunt_*, 11 sp_pikachu_*, 10 mv_*, 10 sp_samus_*,
8 sp_donkey_*, 7 sp_diddy_*, 7 sp_mario_*, ...). Their names are in `tools/ult/hurtbox_clean.txt` and the suite drops the ignore for
them (just before `run`), so they now guard the hurtbox pose too: 202 pass, 0 fail. A scenario that regresses there should leave the
list only after the cause is known. The other 1371 differ in 320,000 ticks in total (the pose blend and the jostle depth of the hurtbox
pick; `SUITE_HURTBOXES=1` compares all). A line written with a `$(...)` expression (the `sp_chrom_neutral` ranges) and the item
alignment options were not touched.

## Left over

- Comments on shortened suite lines may still describe a window that is gone; the surviving options are the ones to read.
- The Pikmin scenarios keep their 147-unit lists; a per-state sweep would drop more.
- The whole-run input_buffer_* ignores of port 1, items and events are by design and stay.
- The hit event of 1.2 percent on port 0 (mv2_ledge_mario 886, sp_peach_bomber_air 509) has no attacker in the sim; same size in
  two unrelated scenarios, so it is worth one `--wlog` run of the game side to name it.
