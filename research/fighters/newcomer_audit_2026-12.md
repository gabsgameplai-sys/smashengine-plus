# Newcomer mechanics audit, 2026-12

A second sweep of the Smash 4 and Ultimate newcomers (45 fighters, DLC and the Miis included) for niche mechanics:
hidden meters and timers, command inputs, stances, partners, transformations, resources, buffs on hit, armour and
intangibility windows, RNG, and fighter-specific exceptions to universal rules. The first pass is the brief at the top
of each fighter's page; this pass adds a **Mechanics audit 2026-12** section to every page (linked below), and this
file collects their rows.

**Evidence.** What a mechanic *is* comes from SSBWiki (fetched 2026-12-02, summarised in our own words; CC BY-SA
source, Tier 4 per DESIGN §3): numbers are leads, not facts. Whether we *have* it was checked against our code by
grep and the existing scenarios, claims, divergences and specials audits (research/ultimate/specials_audit_*.md,
research/sm4sh/status_log.md); no new recordings were made. Statuses:

- **IMPLEMENTED**: our code does it, cited by file / function and, where one exists, the scenario or claim that checks it.
- **PARTIAL**: some of it runs (often the game's own status code on the interpreter) but a piece is missing, fitted,
  or unrecorded.
- **MISSING**: nothing in our code does it.
- **N/A**: not in that game, or out of scope (Final Smashes, PORTING §9.1).

Priority is how visible the mechanic is in play: **H** in nearly every match with the fighter, **M** regularly,
**L** an edge case. The leads that code would rely on are in the claims files (status `unverified`): Ultimate
`ult.jack.rebel-damage-fill`, `ult.jack.rebel-rebirth`, `ult.brave.sp-hit-gain`, `ult.brave.menu-weights`,
`ult.demon.rage-end`, `ult.elight.foresight`, `ult.bayonetta.witch-time-duration`, `ult.shulk.art-cooldown`,
`ult.shulk.tap-cycle`, `ult.reflet.tome-recharge`, `ult.krool.belly-armor-hp`, `ult.gaogaen.revenge-buff`,
`ult.wiifit.breath-buff`, `ult.tico.rebirth-by-players`, `ult.buddy.feather-count`; Smash 4
`sm4sh.bayonetta.witch-time-duration`, `sm4sh.lucario.aura`, `sm4sh.tico.hp-revive`.

## Shared causes

Several gaps share one cause, so one fix would close several rows.

- **No armour model in Ultimate** (divergence `ult.interp.armor`): ACMD and lua armour are no-ops, and
  `set_no_reaction_mode_status` is read only for Incineroar's Revenge. This affects K. Rool's belly, Kazuya's Tough Body
  and smash armour, Little Mac's smash armour, Sephiroth's One-Winged Angel armour, Piranha Plant's Long-Stem Strike,
  Byleth's Aymr, Ridley's Space Pirate Rush, Incineroar's Alolan Whip and Cross Chop, and Chrom's Soaring Slash. Smash 4
  has no armour model either. The fix belongs in `ult_damage.c` (the hit reaction) and `ult_acmd.c` (the armour
  commands), and in `sm4sh_damage.c` for Smash 4.
  *Ultimate, PB-ARMOR-U (2026-12):* the no-reaction mode (scripts' `damage!` and the status code's
  `set_no_reaction_mode_status`), `set_damage_mul_2nd` and `set_defense_mul_status` are modelled (claims `ult.armor.*`,
  five recordings); K. Rool's belly is a waist shield of its own, done by PB-U-KROOL-BELLY (`ult_krool_waist.c`, claims ult.krool.waist-*).
  *Smash 4, PB-ARMOR-S4 (2026-12):* `Set_Armor` super armour (the only armour Smash 4's scripts use: no thresholds) and
  Ryu's Focus Attack are modelled (claims `sm4sh.armor.*`, `sm4sh.ryu.focus-armor`; seven recordings).
- **No item pickup in Ultimate** (`ult_lua_nat.c` n_item_pickup): dropped crowns, tomes, Metal Blades, Holy Water,
  Grenade Eggs and Pac-Man's fruit can't be picked up, and the Pocket takes no items.
  *PB-U-ITEMS (2026-12):* the ground pickup is in (`ult_article_pickup.inc`: ITEM_LIGHT_PICKUP from the interpreted
  attack group, the fighter's item area, the game script's pickup_item; claims `ult.item.pickup-*`): Link's resting bomb
  and a Metal Blade stuck in the floor, by their owner or anyone else (four recordings `sp_item_*`). Still open
  (divergence `ult.item.pickup-open`): the air catch, the dash pickup, heavy items, the Pocket, and the items that need a
  drop or catch first (K. Rool's crown, Robin's tome / sword, Holy Water, the Vegetable, the Banana, the grenades).
- **Wall cling and wall jump (done, PB-U-WALLCLING)**: `GroundModule::is_attachable` and the lifted cling and wall-jump
  statuses run (`ult_wall.c`; Greninja's five recordings and Mario's wall jump on Yoshi's Story equal the game). No tether
  latches onto a wall in Ultimate's code: Joker's and Byleth's up specials find ledges (claim ult.wall.no-wall-tether);
  Sephiroth's forward air stab is its own (ult.edge.fair-wall). Left: Byleth's SPECIAL_HI_WALL_JUMP after a catch, the
  wall techs (PassiveWall).
- **Smash 4 specials not enabled**: since PB-S4-SPECIALS2 every special of every fighter runs (kApproxSpecials removed; claim sm4sh.msc.approx-all). Before that, since PB-S4-SPECIALS every Robin special and the up specials of Palutena and
  Bowser Jr. run, as do Rosalina's and Wii Fit Trainer's down specials and Villager's Balloon Trip (their bodies equal
  the Cemu recordings; `sm4sh_msc_sys_s4x.c`). Their articles (Robin's Thunder, Arcfire and Elwind blades, the dropped
  tome or sword, Jr.'s abandoned car) and Nosferatu's hold are not made yet, and the Miis' up specials stay off (no
  recording can be made of a Mii, claim sm4sh.mii.specials-status). Most Smash 4 meters (Little Mac's, Cloud's Limit,
  Witch Time, Monado Arts) are missing. *PB-W-S4-METERS (2026-12):* Lucario's aura (its percent term), Little Mac's meter and KO
  Uppercut and Cloud's Limit (fill, charge, Limit forms) are in (`sm4sh_meters.c`, claims `sm4sh.meter.*`); Witch Time and Monado Arts stay missing.
- **Meters whose game-side trigger isn't fed**: the code runs from the game's own scripts, but the input that drives the
  meter is never supplied: Joker's gauge from damage taken, Hero's MP from hits, the end of Kazuya's Rage, Robin's tome
  recharge, Banjo's feather count.

## Top 15 by visibility (missing or partial)

| # | Fighter | Game | Mechanic | Status | Where it would go |
|---|---|---|---|---|---|
| 1 | many (K. Rool, Kazuya, Little Mac, Sephiroth, Plant, Byleth, Ridley, Incineroar, Chrom) | both | super / heavy armour (incl. K. Rool's belly HP) | PARTIAL (Ultimate in: PB-ARMOR-U, K. Rool's belly PB-U-KROOL-BELLY) | `ult_damage.c` hit reaction + `ult_acmd.c` armour commands; belly HP as fighter work; `sm4sh_damage.c` |
| 2 | Robin | Smash 4 | all four specials, tomes, Levin Sword | PARTIAL (PB-S4-SPECIALS: specials, tome uses, the Levin Sword and the throw-away run; PB-S4-SPECIALS2: Thunder's levels with Thoron's beam, Elwind's blades and Arcfire are ported articles equal to the recordings; Nosferatu's hold, the discarded tome item, Arcthunder (unrecorded) and the recharge not made) | `sm4sh_msc_sys_s4x.c`; the articles as kMscArticles rows (divergence sm4sh.reflet.articles-open) |
| 3 | Palutena, Bowser Jr., Miis, Villager; Rosalina, Wii Fit Trainer | Smash 4 | up specials (Warp, Abandon Ship, Mii ups, Balloon Trip rise); down specials (Gravitational Pull, Deep Breathing) | PARTIAL (PB-S4-SPECIALS: all but the Mii ups run and equal the recordings; Jr.'s car, the balloons and the Pull's capture not made) | the Mii ups and slot choice; articles (sm4sh.koopajr.car-open, sm4sh.murabito.hi-balloons, sm4sh.rosetta.pull-open) |
| 4 | Joker | Ultimate | Rebellion Gauge filled by damage taken, behind-in-stocks boost, value after a KO | MISSING | `ult_ft_jack.c` (the gauge), fed from the damage path in `ult_damage.c` |
| 5 | Bayonetta | Smash 4 | Witch Time, its decay, Bat Within | IMPLEMENTED (Bat Within missing) | PB-W-S4-BODYCOL: `sm4sh_slow.c` on core `sm_slow.h`; the three recordings pass (claims sm4sh.bayonetta.witch-*); Bat Within, projectile and air cases open (div sm4sh.bayonetta.witch-time-gaps) |
| 6 | Bayonetta | Ultimate | Witch Time duration by percent and per-use staleness | IMPLEMENTED (PB-SLOWMO) | `ult_slow_dodge.c` wt_success / ult_bayo_witch_frame, `ult_brave.c` ult_slow_set (claim ult.bayonetta.witch-time-duration; sp_bayonetta_wtx_pct, _stale, _dodgepct) |
| 7 | Hero | Ultimate | MP from hits; weighted menu draw with exclusive pairs | MISSING / PARTIAL | `ult_brave.c` ult_brave_add_sp from the hit path; ult_brave_open_menu reading param_special_lw_command_data |
| 8 | Kazuya | Ultimate | Rage never ends (points from damage / whiffs, once per stock) | MISSING | `ult_ft_demon.c` |
| 9 | Shulk | Ultimate / Smash 4 | Ultimate: tap cycle and triple-press cancel, per-art cooldown; Smash 4: art multipliers, durations, Vision | MISSING | `ult_shulk.c` ult_shulk_entered / ult_shulk_tick (unavailable_time_*); Smash 4 natives in `sm4sh_msc_sys*.c` + kCounter |
| 10 | Inkling | Ultimate | ink from melee hits and its damage multiplier on her other hits | MISSING | `ult_damage.c` ink_on_me (bullets only today) |
| 11 | Mythra | Ultimate | Foresight | IMPLEMENTED (PB-SLOWMO) | `ult_slow_dodge.c` ult_elight_foresight_hit (claim ult.elight.foresight; sp_elight_fs_spot4, _spot5, _spot6, _spot4p) |
| 12 | Robin | Ultimate | tome / Levin Sword recharge after running out | MISSING | `ult_game.c` (tome points) + a recharge timer per weapon |
| 13 | Little Mac | Smash 4 / Ultimate | Smash 4: Power Meter and KO Uppercut; Ultimate: fill rates and loss when tumbled unrecorded | IMPLEMENTED (Smash 4, PB-W-S4-METERS: `sm4sh_meters.c`, meter_littlemac_*) / PARTIAL | `sm4sh_msc_sys_s4m.c`; Ultimate gauge (instance float 0x4C) in `ult_damage.c` |
| 14 | Isabelle | Ultimate | Lloid Trap set off by an opponent touching it (and its HP) | MISSING | `ult_article_tier1.inc` (READY state contact) |
| 15 | Incineroar | Ultimate | Revenge power buff, its timer and consumption | MISSING | `ult_damage.c` revenge_hit + an attack multiplier (special_lw_revenge_rate_*) |

Next in line: Bowser Jr.'s Clown Car / Jr. damage split (both games, per-hurtbox damage multiplier in the hit data
loader), Rosalina's independent Luma (both), Smash 4 Ryu's command inputs (`sm4sh.ryu.command-open`), Smash 4 Cloud's
Limit fill, Smash 4 Lucario's Aura, Corrin's Dragon Lunge pin, Sephiroth's Blade Dash angle (`ult.edge.wing-dir`),
Banjo's feather count, Min Min's dragon laser and arm clanks, and Mega Man's Smash 4 Metal Blade and Leaf Shield.

## Notes found on the way

- Possibly stale docs (not edited here): `data/fighters.toml` says Ultimate Shulk has "no Monado arts" (`ult_shulk.c`
  runs them) and lists Piranha Plant's specials as approximate (the interpreter runs all four). Divergences
  `ult.elight.swap` and `ult.elight.photon-edge` say "not modelled" though both are verified. The notes of claim
  `ult.hit.add-reaction` still say `set_add_reaction_frame` is ignored. Some `ult.edge.*` claims and
  specials_audit_kazuya_sephiroth.md call Shadow Flare "Octaslash", and specials_audit_pyra_rosalina.md swaps the names
  Blazing End and Prominence Revolt.
- Conflicts to probe before changing code (memory: suspect the probe setup first): the wiki says ink on a victim fades
  over time, while claim `ult.inkling.ink-no-wear` saw no wear in 900 ticks. The wiki says Luma can't be grabbed,
  while divergence `sm4sh.tico.capture` lets Smash 4's Luma be grabbed. The wiki says Robin's Levin Sword is
  unavailable at the start, while `ult.reflet.tome-points-all` sees it full.
  *Checked in play, 2026-12-02:* ink does fade off fighters gradually (so the probe behind `ult.inkling.ink-no-wear`
  missed it; re-probe, then model), and Luma can't be grabbed in Ultimate.
- How Little Mac's Ultimate KO gauge fills in our sim is unexplained: `sp_littlemac_ko3` reaches the KO Punch, but no C
  code writing the gauge was found.
- `tools/ult/ultinfo --full` crashed (a None limit compared with an int); fixed in this pass.

## Counts

| Game | implemented | partial | missing | n/a | rows |
|---|---|---|---|---|---|
| Smash 4 | 14 | 50 | 59 | 17 | 140 |
| Ultimate | 222 | 132 | 77 | 40 | 471 |

A row marked for both games counts once in each. Per fighter:

| Fighter | Game | impl | partial | missing | n/a |
|---|---|---|---|---|---|
| [banjo_and_kazooie](banjo_and_kazooie.md) | Ultimate | 5 | 3 | 3 | 1 |
| [bayonetta](bayonetta.md) | Smash 4 | 0 | 2 | 3 | 2 |
| [bayonetta](bayonetta.md) | Ultimate | 4 | 5 | 2 | 2 |
| [bowser_jr](bowser_jr.md) | Smash 4 | 1 | 3 | 3 | 1 |
| [bowser_jr](bowser_jr.md) | Ultimate | 2 | 1 | 3 | 1 |
| [byleth](byleth.md) | Ultimate | 4 | 3 | 2 | 1 |
| [chrom](chrom.md) | Ultimate | 4 | 1 | 1 | 1 |
| [cloud](cloud.md) | Smash 4 | 0 | 3 | 2 | 1 |
| [cloud](cloud.md) | Ultimate | 4 | 6 | 0 | 1 |
| [corrin](corrin.md) | Smash 4 | 2 | 2 | 1 | 1 |
| [corrin](corrin.md) | Ultimate | 5 | 3 | 1 | 1 |
| [daisy](daisy.md) | Ultimate | 6 | 1 | 1 | 1 |
| [dark_pit](dark_pit.md) | Smash 4 | 0 | 3 | 3 | 1 |
| [dark_pit](dark_pit.md) | Ultimate | 6 | 1 | 0 | 1 |
| [dark_samus](dark_samus.md) | Ultimate | 6 | 1 | 0 | 2 |
| [duck_hunt](duck_hunt.md) | Smash 4 | 1 | 3 | 3 | 1 |
| [duck_hunt](duck_hunt.md) | Ultimate | 5 | 3 | 2 | 1 |
| [greninja](greninja.md) | Smash 4 | 2 | 1 | 2 | 0 |
| [greninja](greninja.md) | Ultimate | 4 | 0 | 1 | 0 |
| [hero](hero.md) | Ultimate | 10 | 3 | 2 | 1 |
| [incineroar](incineroar.md) | Ultimate | 3 | 2 | 3 | 2 |
| [inkling](inkling.md) | Ultimate | 9 | 4 | 2 | 1 |
| [isabelle](isabelle.md) | Ultimate | 3 | 3 | 3 | 1 |
| [joker](joker.md) | Ultimate | 5 | 7 | 5 | 1 |
| [kazuya](kazuya.md) | Ultimate | 6 | 3 | 3 | 2 |
| [ken](ken.md) | Ultimate | 10 | 2 | 0 | 1 |
| [king_k_rool](king_k_rool.md) | Ultimate | 6 | 3 | 2 | 1 |
| [little_mac](little_mac.md) | Smash 4 | 0 | 3 | 2 | 1 |
| [little_mac](little_mac.md) | Ultimate | 5 | 1 | 1 | 1 |
| [lucina](lucina.md) | Smash 4 | 3 | 1 | 0 | 1 |
| [lucina](lucina.md) | Ultimate | 4 | 1 | 0 | 1 |
| [mega_man](mega_man.md) | Smash 4 | 0 | 4 | 4 | 0 |
| [mega_man](mega_man.md) | Ultimate | 3 | 4 | 3 | 0 |
| [mii_brawler](mii_brawler.md) | Smash 4 | 0 | 1 | 3 | 1 |
| [mii_brawler](mii_brawler.md) | Ultimate | 1 | 2 | 1 | 1 |
| [mii_gunner](mii_gunner.md) | Smash 4 | 0 | 1 | 4 | 1 |
| [mii_gunner](mii_gunner.md) | Ultimate | 1 | 2 | 1 | 1 |
| [mii_swordfighter](mii_swordfighter.md) | Smash 4 | 0 | 1 | 3 | 1 |
| [mii_swordfighter](mii_swordfighter.md) | Ultimate | 1 | 2 | 1 | 1 |
| [min_min](min_min.md) | Ultimate | 2 | 7 | 3 | 1 |
| [mythra](mythra.md) | Ultimate | 4 | 3 | 1 | 0 |
| [pac_man](pac_man.md) | Smash 4 | 0 | 3 | 2 | 0 |
| [pac_man](pac_man.md) | Ultimate | 4 | 1 | 3 | 0 |
| [palutena](palutena.md) | Smash 4 | 0 | 1 | 3 | 1 |
| [palutena](palutena.md) | Ultimate | 4 | 1 | 0 | 0 |
| [piranha_plant](piranha_plant.md) | Ultimate | 4 | 3 | 2 | 1 |
| [pyra](pyra.md) | Ultimate | 5 | 2 | 0 | 0 |
| [richter](richter.md) | Ultimate | 2 | 0 | 1 | 2 |
| [ridley](ridley.md) | Ultimate | 6 | 6 | 2 | 1 |
| [robin](robin.md) | Smash 4 | 0 | 0 | 4 | 1 |
| [robin](robin.md) | Ultimate | 6 | 1 | 4 | 1 |
| [rosalina](rosalina.md) | Smash 4 | 1 | 6 | 2 | 0 |
| [rosalina](rosalina.md) | Ultimate | 5 | 1 | 4 | 0 |
| [ryu](ryu.md) | Smash 4 | 6 | 1 | 5 | 2 |
| [ryu](ryu.md) | Ultimate | 12 | 3 | 0 | 1 |
| [sephiroth](sephiroth.md) | Ultimate | 6 | 7 | 1 | 0 |
| [shulk](shulk.md) | Smash 4 | 0 | 2 | 5 | 1 |
| [shulk](shulk.md) | Ultimate | 5 | 5 | 4 | 1 |
| [simon](simon.md) | Ultimate | 8 | 1 | 3 | 1 |
| [sora](sora.md) | Ultimate | 4 | 5 | 0 | 1 |
| [steve](steve.md) | Ultimate | 6 | 9 | 1 | 0 |
| [terry](terry.md) | Ultimate | 8 | 6 | 0 | 1 |
| [villager](villager.md) | Smash 4 | 0 | 4 | 4 | 0 |
| [villager](villager.md) | Ultimate | 6 | 2 | 2 | 1 |
| [wii_fit_trainer](wii_fit_trainer.md) | Smash 4 | 0 | 3 | 1 | 0 |
| [wii_fit_trainer](wii_fit_trainer.md) | Ultimate | 5 | 2 | 1 | 0 |

## All rows

Sorted by priority (H, M, L), then status (missing, partial, implemented, n/a), then fighter.

| Fighter | Game(s) | Mechanic | Status | Where / what's missing | Priority |
|---|---|---|---|---|---|
| bayonetta | Ultimate | Witch Time duration: base 90 plus 0.3 x the attacker's percent, max 240 | IMPLEMENTED | PB-SLOWMO: the slow time read from main (`ult_slow_dodge.c` wt_success, `ult_brave.c` ult_slow_set; claim ult.bayonetta.witch-time-duration); sp_bayonetta_wtx_pct (Fox at 100%: 120 frames) | H |
| bayonetta | Ultimate | Witch Time staleness (60 a use, 40 more a success, floor 22, recovering 0.04 a frame) | IMPLEMENTED | PB-SLOWMO: instance float SPECIAL_LW_SLOW_TIME, its costs and recovery (`ult_slow_dodge.c` ult_bayo_witch_frame); sp_bayonetta_wtx_stale (the second use: 23 frames) | H |
| bayonetta | Smash 4 | Witch Time | IMPLEMENTED | PB-W-S4-BODYCOL (`sm4sh_slow.c`; claims sm4sh.bayonetta.witch-search, .witch-time-slow, .witch-time-duration); sp_bayonetta_wt_* pass | H |
| bayonetta | Smash 4 | Witch Time duration (180 frames; the penalty 75 a use + 20 a success, decaying 0.06 a frame) | MISSING | measured, not simulated (claim sm4sh.bayonetta.witch-time-duration) | H |
| bowser_jr | Smash 4 | Clown Car hurtboxes take less damage, Jr.'s more; which wins on overlap | MISSING | the hurtbox loader keeps no per-hurtbox damage multiplier | H |
| bowser_jr | Ultimate | Clown Car / Jr. damage split | MISSING | ult_match.c's hit_data loader reads offsets, size, part, height and status only; no multiplier, no priority rule | H |
| bowser_jr | Smash 4 | Abandon Ship (car falls and explodes, Jr. on his own with a hammer) | PARTIAL | Jr.'s rise and fall equal the game (claim sm4sh.koopajr.abandon-kinetics, sp_koopajr_hi_*); the car and the hammer articles are not made (divergence sm4sh.koopajr.car-open) | H |
| cloud | Smash 4 | Limit Gauge filled by damage taken / dealt | MISSING | no native or damage hook fills it (the fighter-own natives answer 0 in sm4sh_msc_sys_wide.c; research/sm4sh/natives_runtime.md) | H |
| corrin | Ultimate | Dragon Lunge pinning a fighter (victim held, mash out) | MISSING | the lance's hit on a fighter is not made by the sim (specials_audit_w46d.md) | H |
| corrin | Smash 4 | Dragon Lunge pin, kicks, jump-off | MISSING | unrecorded; nothing beyond the approximate MSC | H |
| hero | Ultimate | MP gain from hits (0.8x the damage of normals on fighters or shields) | MISSING | nothing calls ult_brave_add_sp on a hit; only the clock and the spell costs move the gauge | H |
| incineroar | Ultimate | Revenge buff: next-hit multiplier stacking with the damage countered (up to 3x), its timer, its loss on throw, consumed only on a connecting hit | MISSING | the revenge rate (param `special_lw_revenge_rate_*`) is not read and no attack power multiplier is applied (claim ult.gaogaen.revenge notes) | H |
| inkling | Ultimate | Ink on the victim raises the damage of her other hits; melee hits add ink | MISSING | divergence ult.inkling.melee-ink: only ink bullets add ink and get the multiplier | H |
| isabelle | Ultimate | Lloid Trap set off by an opponent stepping on it | MISSING | no touch trigger in the article: READY ends on the shot or the erase only | H |
| joker | Ultimate | Rebellion Gauge: fill from damage taken (1.3x the percent) and from Rebel's Guard (0.4 x 6.7368 x damage) | MISSING | `ult_ft_jack.c` header: rebel_gauge_damage_rate / _add are not read; the recordings force the fill with ULT_REBEL_FILL (tests only, claim ult.jack.rebel-fill). In live play Arsene comes only after ~10800 quiet ticks | H |
| kazuya | Ultimate | Rage end (points from damage taken and whiffed grabs / down specials), once per stock | MISSING | the rage frame is held above 0 and never counts down or ends (`ult_ft_demon.c`); whether a landed Rage Drive clears it is unchecked | H |
| kazuya | Ultimate | Tough Body (armour against low-knockback hits) | IMPLEMENTED | PB-ARMOR-U: his scripts' DAMAGE_POWER armour (up / down smash 6, forward smash and down special 10, two moves ALWAYS) through the generic armour (claims ult.armor.*); sp_demon_armor_usmash / _fsmash | H |
| king_k_rool | Ultimate | Passive belly super armour on f-tilt, dash attack, up/down smash, n-air, up-air, d-air | IMPLEMENTED | PB-U-KROOL-BELLY: the waist shield (REQUEST_WAIST_SHIELD_ON, eleven scripts incl. the side taunts), a capsule on the belly; a hit on it deals half with no reaction and stops both 16 at least (`ult_krool_waist.c`, `ult_damage.c` waist_hit; claims ult.krool.waist-shield, -shape, -hit; sp_krool_belly_absorb, _usmash, _gut) | H |
| king_k_rool | Ultimate | Belly HP (18, half of each hit), regeneration, crack stages, break into a stun | IMPLEMENTED | PB-U-KROOL-BELLY: life 18.01 less each hit's halved damage, 0.08 back every 30 frames, the break's stop and SHIELD_BREAK_FLY (`ult_krool_waist.c`; claims ult.krool.waist-life, -break; sp_krool_belly_break); the crack meshes stay hidden, the flash has no colour (divergence ult.krool.waist-left) | H |
| little_mac | Smash 4 | Power Meter and KO Uppercut | MISSING | no meter or KO Uppercut status found in `sm4sh_msc_sys_s4m.c` or the natives | H |
| little_mac | Ultimate | Super armour on the smash attacks | IMPLEMENTED | PB-ARMOR-U: the scripts' ALWAYS armour (claims ult.armor.*); sp_littlemac_armor_fsmash (his own hit right after an armoured one stops short in the game: divergence ult.armor.trade-stop) | H |
| little_mac | Smash 4 | Super armour on the smash attacks | IMPLEMENTED | Set_Armor on the smash scripts (PB-ARMOR-S4, claims sm4sh.armor.census / .super; hits_armor_littlemac_s4_7 / _8) | H |
| mega_man | Smash 4 | Metal Blade | PARTIAL | built (PB-S4-MEGAMAN); no pick-up, Smash 4 has no item module (divergence sm4sh.rockman.blade-pickup) | M |
| mega_man | Smash 4 | Leaf Shield | PARTIAL | built (PB-S4-MEGAMAN); the shot block is not modelled (claims sm4sh.rockman.leaf-*) | M |
| mii_brawler | Smash 4 | Special slot choice (three options per slot) | MISSING | one fixed set runs (the first; sm4sh_match.c kApproxSpecials, claim sm4sh.mii.specials-status); no way to pick another | H |
| mii_brawler | Ultimate | Special slot choice | MISSING | the customize work ints stay 0 (ult_work.c cust_no; only Joker sets them), so one set runs; the Miis are a reserved, unplayable select slot (engine/frontend/ui/csslattice.c kUltReserve) | H |
| mii_brawler | Smash 4 | Up special | MISSING | not enabled for any Mii (kApproxSpecials 0xb: B with the stick up is a jump); with it on the rise never happened (sm4sh.mii.specials-status) | H |
| mii_gunner | Smash 4 | Special slot choice (three options per slot) | MISSING | one fixed set runs (the first; sm4sh_match.c kApproxSpecials, claim sm4sh.mii.specials-status); no way to pick another | H |
| mii_gunner | Ultimate | Special slot choice | MISSING | the customize work ints stay 0 (ult_work.c cust_no; only Joker sets them), so one set runs; the Miis are a reserved, unplayable select slot (engine/frontend/ui/csslattice.c kUltReserve) | H |
| mii_gunner | Smash 4 | Up special | MISSING | not enabled for any Mii (kApproxSpecials 0xb: B with the stick up is a jump); with it on the rise never happened (sm4sh.mii.specials-status) | H |
| mii_swordfighter | Smash 4 | Special slot choice (three options per slot) | MISSING | one fixed set runs (the first; sm4sh_match.c kApproxSpecials, claim sm4sh.mii.specials-status); no way to pick another | H |
| mii_swordfighter | Ultimate | Special slot choice | MISSING | the customize work ints stay 0 (ult_work.c cust_no; only Joker sets them), so one set runs; the Miis are a reserved, unplayable select slot (engine/frontend/ui/csslattice.c kUltReserve) | H |
| mii_swordfighter | Smash 4 | Up special | MISSING | not enabled for any Mii (kApproxSpecials 0xb: B with the stick up is a jump); with it on the rise never happened (sm4sh.mii.specials-status) | H |
| mythra | Ultimate | Foresight: a hit in an early dodge deals half damage, no knockback, and slows the attacker (1/10, 36 frames) | IMPLEMENTED | PB-SLOWMO: `ult_slow_dodge.c` ult_elight_foresight_hit (claim ult.elight.foresight); sp_elight_fs_spot4, _spot5, _spot6, _spot4p. Rolls and air dodges run on their rows' params, unrecorded | H |
| pac_man | Smash 4 | Fire Hydrant | MISSING | neither article made: Pac-Man falls through (divergence sm4sh.pacman.hydrant) | H |
| palutena | Smash 4 | Warp | IMPLEMENTED | `sm4sh_msc_sys_s4x.c` (claim sm4sh.palutena.warp; sp_palutena_hi_ground / _side / _air equal the game) | H |
| robin | Smash 4 | All four specials | PARTIAL | they run from his MSC and his body equals the 17 recordings (`sm4sh_msc_sys_s4x.c`); the articles are not made (divergence sm4sh.reflet.articles-open) | H |
| robin | Smash 4 | Tome durability and recharge | PARTIAL | uses, the drop queue and the throw-away status run (claims sm4sh.reflet.tome-uses, .tome-queue); the recharge is not modelled (sm4sh.reflet.recharge-open) and the thrown item is not made | H |
| robin | Smash 4 | Levin Sword on smash attacks and smash-input aerials, Bronze Sword otherwise | IMPLEMENTED | his lines of the common statuses (claim sm4sh.reflet.levin-sword, sp_reflet_sword_empty: 8 Levin smashes then bronze) | H |
| robin | Smash 4 | Thunder charge levels, Thoron; Arcfire; Elwind; Nosferatu heal | PARTIAL | the charge levels and store (sm4sh.reflet.thunder-charge), Elwind's gusts (sm4sh.reflet.elwind-gust) and the statuses run; the shots, the pillar, the blades and Nosferatu's hold and heal are not made (sm4sh.reflet.articles-open, .nosferatu-open) | H |
| robin | Ultimate | Empty tome / broken sword come back on a timer (KOs shorten it) | MISSING | the C++ revival rule is not modelled: RESURRECTION_THUNDERSWORD never starts (divergences ult.tome.resurrection, ult.reflet.sword-resurrection) | H |
| rosalina | both | Independent Luma: stays where it stopped, own AI / mirrored inputs, auto-faces foes, floats back | MISSING | no free state, warp or AI (divergences ult.tico.approx, sm4sh.tico.approx) | H |
| ryu | Smash 4 | Auto-turn in 1-on-1 | MISSING | no code; the fetched Smash 4 pages do not describe it (they mention only the 1.1.0 turnaround change), so whether Smash 4 has it is unconfirmed | H |
| ryu | Smash 4 | Command inputs | MISSING | the sim recognises none; 17 recorded stick motions never gave a command in the game either (claim sm4sh.ryu.command-open) | H |
| ryu | Smash 4 | Lucario's Aura: damage x0.66 at 0%, x1 at 70%, x1.7 at 190% on all his attacks; Aura Sphere, Force Palm and Extreme Speed scaling | MISSING | sm4sh has no aura term (sm4sh_damage.c; Lucario's specials run on his MSC with natives that do not supply it) | H |
| shulk | Smash 4 | Art multipliers (movement, damage, knockback) | MISSING | nothing in engine/games/sm4sh scales params or damage by an art | H |
| shulk | Smash 4 | Art duration (~15 s) and shared cooldown (~10 s) | MISSING | no art state | H |
| shulk | Smash 4 | Vision counter | MISSING | the Smash 4 counter rules cover Marth, Lucina, Roy and Little Mac only (sm4sh_msc_sys_s4l.c); nothing turns a hit on Vision into the counter | H |
| shulk | Ultimate | Repeated taps cycle through the arts; triple press cancels | MISSING | a tap always activates Jump (ult_shulk_entered: no pick -> ART_JUMP); no cycle position or cancel is kept | H |
| villager | Smash 4 | Pocket: catch and store | MISSING | the MSC's catch window and pose run (`sm4sh_msc_sys_s4v.c`), but the catch box and pull are not built: the laser flies through (divergence sm4sh.murabito.pocket-open) | H |
| villager | Smash 4 | Balloon Trip | PARTIAL | the flight equals the game (claim sm4sh.murabito.balloon-trip, sp_murabito_hi_*); the balloons and the flaps are not (divergence sm4sh.murabito.hi-balloons) | H |
| wii_fit_trainer | Ultimate | Deep Breathing buff (attack up, damage taken down, speed / fall changes, ~12 s; weaker on early reuse) | MISSING | `AttackModule::set_power_mul` is read for Pac-Man only and the armour / defence natives are no-ops (`ult_lua_nat.c`, divergence ult.interp.armor); no buff timer found | H |
| wii_fit_trainer | Smash 4 | Deep Breathing | PARTIAL | the hold, the timed press and the miss equal the game (claim sm4sh.wiifit.deep-breathing, sp_wiifit_lw_*); the buff's effect on her attacks is not recorded | H |
| banjo_and_kazooie | Ultimate | Golden Feathers: 5 per stock, a use costs one only once the hitbox starts, refilled on KO | PARTIAL | the counter is instance int 0xBE (FIGHTER_BUDDY_INSTANCE_WORK_ID_INT_SPECIAL_S_REMAIN), set to a guessed 3 in `ult_game.c` fighter_init (claim ult.buddy.beakbomb-remain, unverified); the wiki says 5; fighter_init runs at the match start only, so the count is not refilled on rebirth | H |
| bayonetta | Ultimate | Witch Twist twice per airtime (one per double jump); ABK again only after a connect | PARTIAL | the lua's limits run on the interpreter; no recording uses a second one | H |
| bayonetta | Ultimate | Bullet Arts on normals (holding the button extends jab, smashes, aerials) | PARTIAL | sp_bayonetta_jab and _smash are recorded but skipped by the suite (the shared run-brake entry, specials_audit_minmin_shulk_bayo.md) | H |
| bayonetta | Smash 4 | Witch Twist / ABK air limits and the landing lag they add | PARTIAL | her MSC on approximate natives (kApproxSpecials 0xf); unrecorded | H |
| bayonetta | Smash 4 | Bullet Climax shots / Bullet Arts on normals | PARTIAL | the neutral special's bullets are kSimpleWeapons approximate straight shots (sm4sh_match.c); the normals' extensions (hitboxes, not projectiles) are unrecorded | H |
| bowser_jr | Smash 4 | Clown Cannon | PARTIAL | the motion runs (kApproxSpecials 0xb); the cannonball is not in kSimpleWeapons, so nothing is fired | H |
| bowser_jr | Smash 4 | Clown Kart Dash (dash, spin-out, hop, speed-scaled damage) | PARTIAL | approximate MSC; the kart is a model-only prop (sm4sh_match.c prop articles) | H |
| bowser_jr | Ultimate | Clown Kart Dash | PARTIAL | the kart article and the ground dash equal the game (ult.koopajr.kart, -dash-speed, -cliff-jump); the air version is unverified (ult.koopajr.kart-air) and the speed-scaled hit lands a record off (ult.koopajr.kart-damage, open) | H |
| byleth | Ultimate | Areadbhar: tip / shaft damage (x1.5 tip), smash-input lunge | PARTIAL | ground: sp_master_shit (the spear's 7 ticks windowed); air: sp_master_shit_air open to 366 (the jostle depth); the tip boxes ride the weapon bone | H |
| cloud | Ultimate | Limit Gauge filled by damage dealt (full at 150%, Smash 4 250%) | PARTIAL | same code path, but no recording fills it by Cloud's own hits | H |
| cloud | Smash 4 | Limit Charge (400 frames, +42 in 1.1.5) | PARTIAL | his MSC runs on approximate natives (sm4sh_match.c kApproxSpecials 0xf); not recorded | H |
| cloud | Smash 4 | Limit versions of the four specials | PARTIAL | approximate; reachable only through Limit Charge, unrecorded | H |
| corrin | Smash 4 | Dragon Fang Shot shot / bite | PARTIAL | his MSC on approximate natives; the ball's paralysis, part charges and blended bite compared whole since S4-CORRIN3; the dragonhand's own place and its bite box's place left out (sm4sh.kamui.dragonhand-place, bite-flag) | H |
| corrin | Smash 4 | Dragon Lunge leap and stab | OK | leap modelled (claim sm4sh.kamui.lunge-leap); the stab a tick early (divergence sm4sh.kamui.stab-tick), windowed to 392 | H |
| dark_pit | Smash 4 | Silver Bow (stronger, faster, steers less) | PARTIAL | a straight "simple weapon" arrow (sm4sh_match.c kSimpleWeapons pitb bowarrow): no charge, no steering | H |
| duck_hunt | Ultimate | The duck places the smash attacks' boxes | PARTIAL | the smashes compare with windows (ult.w51e.duckhunt-smash-box) | H |
| duck_hunt | Smash 4 | Trick Shot can (kick, gravity, shot by further presses) | PARTIAL | the can is a straight "simple weapon" (sm4sh_match.c kSimpleWeapons): no fall, no shot, no hop; traces exist (tests/sm4sh/sp_duckhunt_n_*) but the article is not built | H |
| greninja | Smash 4 | Water Shuriken | IMPLEMENTED | MSC article S4ART_GSHURIKEN (`sm4sh_art_samus.c` gs_*): charge-lerped scale, speed, life and boxes, the full charge's multi-hit and burst (R8-S4-GRENINJA; claim sm4sh.gekkouga.shuriken; sp_gekkouga_n_*) | H |
| greninja | Smash 4 | Shadow Sneak | IMPLEMENTED | on the ground: the hold before the strike (he walks or stands, a dash brakes), started at the release, travel by the hold, the teleport (`sm4sh_status.c` gekkouga_sneak; claim sm4sh.gekkouga.shadow-sneak; sp_gekkouga_s_*). The air one, the stick-back kick and the stage edge are unrecorded | H |
| greninja | Smash 4 | Hydro Pump | PARTIAL | water article fitted (`sm4sh_match.c` S4ART_WATER; claims sm4sh.gekkouga.water-*); the model lean moves its source (divergence sm4sh.gekkouga.water-lean) | H |
| hero | Ultimate | Command Selection: four commands drawn per menu, cursor, flick, re-roll by closing | PARTIAL | the menu statuses run on the interpreter (claims ult.brave.menu-*; sp_brave_m0 .. m18 replay the recorded draws). Outside the recorded ticks `ult_brave_open_menu` draws four distinct commands uniformly: the game's weights (lot_prob), the exclusive pairs (Bang / Kaboom, Sizz / Sizzle, Whack / Thwack) and the late-match Kaclang rule are not applied | H |
| incineroar | Ultimate | Alolan Whip lariat / back body drop / failure by input timing | PARTIAL | the holder's choice equals the game's (claims ult.gaogaen.lariat-rate, -lariat-log verified), but the held fighter's swing is fitted (ult.gaogaen.rope-swing, -follow-*) | H |
| isabelle | Ultimate | Fishing Rod catch, reel-in and four-way throw | PARTIAL | claims ult.shizue.rod-hook, -rod-pull, -rod-throw are fitted; the rope's physics are open (ult.shizue.rod-open) | H |
| joker | Ultimate | Arsene joining normals (extra boxes, meteor down air) | PARTIAL | the fighter's boxes with Arsene's added; two boxes in one hit (ult.hit.two-groups) and the air follow differ (specials_audit_joker_hero.md: sp_jack_arsene_normals, _smash, _air partial) | H |
| joker | Ultimate | Grappling Hook: ground grab and pull, air hit, ledge tether | PARTIAL | the fighter verified (sp_jack_up_hit, sp_jack_tether via `ult_cliff.c` lasso hang); the rope article jack_wirerope is not modelled (divergence ult.jack.wirerope), so the air hook's boxes on the rope differ (sp_jack_air 1006 .. 1009) | H |
| kazuya | Ultimate | Electric Wind God Fist just-frame input | PARTIAL | the STRICT window is fitted (press on the down-forward tick or one tick after); the game's detector is native code, unread; a press one tick before the down-forward is untested (wiki: a 3-frame window) | H |
| king_k_rool | Ultimate | Blunderbuss suction: pulls the ball or a fighter back in and fires it forward, up or back | PARTIAL | the hold status runs on the interpreter (sp_krool_n_hold), but the cannonball article has only SHOOT / HOP / END, so it can't be sucked in and refired, and no trace sucks in a fighter | H |
| little_mac | Ultimate | Power Meter fill (damage dealt and taken at different rates), loss after ~4 s when tumbled | PARTIAL | the gauge's own steps are not compared (§50h) and no fill or loss rule was located in our C; the HUD gauge items (kinds 244, 245) are not modelled | H |
| little_mac | Smash 4 | Jolt Haymaker: helpless after it in Smash 4 | PARTIAL | the hop runs (claim sm4sh.s4m.haymaker-hop); its hit and the armour against a jab differ (divergence sm4sh.littlemac.haymaker-hit) | H |
| lucina | Smash 4 | Marth's specials with her values | PARTIAL | traced (tests/sm4sh/sp_lucina_*), specials = "partial"; her sword article is not simulated | H |
| mega_man | Ultimate | Leaf Shield: orbit, block, throw | PARTIAL | orbit and throw equal (claims ult.rockman.leafshield-model, -fly); the leaves' hits on a dashing Fox differ (divergence ult.rockman.w42f-leaf-hit); projectile blocking not traced | H |
| mega_man | Ultimate | Rush Coil: spring, second bounce higher, others can use it | PARTIAL | the coil, squat and spring equal (claims ult.rockman.rush-coil, rush-coil-article); a second bounce and another fighter's bounce are not traced | H |
| mega_man | Smash 4 | Rush Coil | PARTIAL | ground lift and spring fitted in `sm4sh_weapon.c` (S4ART_RUSH; claims sm4sh.rockman.rush-launch, -fall); the air case not built (divergence sm4sh.rockman.rush-open) | H |
| mega_man | Ultimate | Crash Bomber: stick to a fighter, timer, explode; Ultimate early burst on contact | PARTIAL | flight, stick joint, explosion equal on a still Fox (claims ult.rockman.crashbomb-*); the contact on a moving Fox is a record off (divergence ult.rockman.crashbomb-contact, claim crashbomb-point open) | H |
| mega_man | Smash 4 | Crash Bomber | PARTIAL | sticks with a fixed offset (`sm4sh_damage.c` S4_EFFECT_STICK, `sm4sh_weapon.c`); the explosion hits once where the game hits twice (divergence sm4sh.rockman.crash-explode) | H |
| mega_man | Smash 4 | Mega Buster pellets | PARTIAL | kSimpleWeapons "rockbuster" (claim sm4sh.rockman.buster); walk-fire forward tilt leaves its status (divergence sm4sh.rockman.ftilt-open) | H |
| mii_brawler | Ultimate | Specials run from the game code | PARTIAL | the interpreter enters them (status_interpreter.md §21b), but no recording exists (a Mii match never starts in the probe, §28e / §29b) and the frontend does not offer the Miis | H |
| mii_brawler | Smash 4 | Shot Put, Onslaught, Head-On Assault (the first set) | PARTIAL | they run on his own MSC with approximate natives; the shot put is an article that is not made, so the neutral special throws nothing | H |
| mii_gunner | Ultimate | Specials run from the game code | PARTIAL | the interpreter enters them (status_interpreter.md §21b), but no recording exists (a Mii match never starts in the probe, §28e / §29b) and the frontend does not offer the Miis | H |
| mii_gunner | Smash 4 | Charge Blast, Flame Pillar, Absorbing Vortex (first set) | PARTIAL | motions only: none of them hits, the shots and flames are articles not made (data/fighters.toml, sm4sh.mii.specials-status) | H |
| mii_swordfighter | Ultimate | Specials run from the game code | PARTIAL | the interpreter enters them (status_interpreter.md §21b), but no recording exists (a Mii match never starts in the probe, §28e / §29b) and the frontend does not offer the Miis | H |
| min_min | Ultimate | ARMS Change: the down special cycles the right ARM (2 -> 1 -> 0 -> 2), no status of its own | PARTIAL | `ult_ft_tantan.c` ult_tantan_special_lw (claim ult.tantan.arm-swap, fitted); the cool-down ints and the untraced air statuses are guessed (divergence ult.tantan.arm-swap-open) | H |
| min_min | Ultimate | Arm flight: the rope and fist articles, reach, hold on hit, return | PARTIAL | `ult_ft_tantan_art.inc` with reach tables read off the traces (claims ult.tantan.arm-reach, -ram, -megawatt, -fist-box, -ring-flight, -arm-end); the game simulates a spring chain (divergences ult.tantan.arm-articles, -arm-places-open) | H |
| pac_man | Smash 4 | Bonus Fruit cycle and throw statuses | IMPLEMENTED | R8-S4-PACFRUIT: the fruit is an item in his hand, thrown, bouncing, lying, hitting and picked up by others (claims sm4sh.pacman.fruit-*; tests/sm4sh/sp_pacman_fruit_*, sp_pacman_n_*); left: divergence sm4sh.pacman.fruit-rest | H |
| pac_man | Smash 4 | Power Pellet | PARTIAL | start statuses run; the pellet's steering and the chase are not (divergence sm4sh.pacman.trampoline-pellet) | H |
| pac_man | Smash 4 | Pac-Jump | PARTIAL | the rise runs to the apex; no trampoline article (divergence sm4sh.pacman.trampoline-pellet) | H |
| palutena | Smash 4 | Autoreticle | PARTIAL | approximate neutral special; no reticle or shot article (no kSimpleWeapons row) | H |
| piranha_plant | Ultimate | Poison Breath: charge, the cloud's lingering hits, shieldable / reflectable / counterable cloud | PARTIAL | the plant's statuses (charge, end) run on the interpreter and equal the game (sp_packun_hit, sp_packun_s_shield); the cloud weapon (`weapon_kind_packun_poisonbreath`, present in data/ParamLabels.csv) has no article in our code, so nothing lingers, hits, or can be reflected or absorbed. In sp_packun_hit Fox takes no damage in either run | H |
| ridley | Ultimate | Space Pirate Rush: command grab, drag, throw off the ledge | PARTIAL | claims ult.ridley.rush, -rush-hit-stop; sp_ridley_hit to 550; the victim's place on the claw is windowed | H |
| robin | Ultimate | Levin Sword vs Bronze Sword choice | PARTIAL | the sword counter exists and the lua reads it, but no recording covers a breaking or swap (specials_audit_sora_robin_byleth.md); the forward and up smash scenarios part from the game at the hit (ult.w53d.robin-fsmash-spot, ult.w53d.robin-usmash), cause not found | H |
| rosalina | Smash 4 | Luma HP | PARTIAL | `sm4sh_tico.c` uses Ultimate's 40 (kHp); the wiki gives 50 for Smash 4 (claim sm4sh.tico.params) | H |
| rosalina | Ultimate | Luma respawn wait | PARTIAL | `ult_tico.c` tico_out indexes rebirth_wait_frame .. _7 by Luma's KO count; the wiki ties the wait to the number of players (about 10 / 7 / 5 s for 2 / 3 / 4+), which matches the 600 / 420 / 300 values better | H |
| rosalina | Smash 4 | Luma respawn wait | PARTIAL | kRevive uses Ultimate's values (600 first); the wiki gives about 750 frames since 1.0.4 | H |
| rosalina | Smash 4 | Launch Star | PARTIAL | approximate up special | H |
| ryu | Ultimate | Special cancels of jab 1-2, close jab, tilts, down smash, aerials | PARTIAL | the hit check is the real contact flag (ult_lua_nat.c, x->inflicted) and the lua decides, but no recording cancels a normal into a special | H |
| ryu | Smash 4 | Special cancels (jab 1, light / strong up and down tilt) | PARTIAL | his MSC runs; listed open in data/fighters.toml, no recording | H |
| sephiroth | Ultimate | One-Winged Angel end (the "timer": a point filled by damage he deals, drained by damage he takes, +50 per KO) | PARTIAL | `ult_edge_owa.c` deactivate point (claim ult.edge.owa-deactivate, unverified); the KO term is not modelled (no KO credit in the sim) | H |
| sephiroth | Ultimate | Blade Dash direction (the stick picks the angle) | PARTIAL | the decided direction always reads straight up (claim ult.edge.wing-dir, `ult_lua.c`); the neutral-stick rush is verified (sp_edge_wing) | H |
| shulk | Smash 4 | Art choice: each press moves to the next art | PARTIAL | the neutral special runs from his MSC with approximate natives (kApproxSpecials 0xf); whether the cycle and the commit work is not checked | H |
| shulk | Ultimate | Damage and knockback dealt under an art | PARTIAL | ult_shulk_power reads the params by name; not traced (claim ult.shulk.art-damage) | H |
| sora | Ultimate | Aerial Sweep (rises from the floor, links into Sonic Blade near the top) | PARTIAL | the takeoff from the floor isn't modelled (claim ult.trail.sweep-takeoff: the sim falls into FALL a record late) | H |
| steve | Ultimate | Minecart (1 iron, ride, catch with mash-out, jump out, powered rail) | PARTIAL | `s_*` statuses + `ult_pickel_obj.c` cart: flat speed model, no rails placed, ridden / empty hit scripts guessed (divergence ult.pickel.cart-approx); other games' fighters are hit, not caught (ult.pickel.cart-catch) | H |
| steve | Ultimate | Elytra (firework push, glide, crash into a wall, cancel) | PARTIAL | `glide_step`: a simplified flight on the game's params (divergence ult.pickel.glide-approx) | H |
| terry | Ultimate | Command inputs 236 / 214 / 623 with command_power_mul | PARTIAL | ground 236 and 214 equal (claim ult.dolly.command-input; sp_dolly_cmd to 586); the Power Dunk command's ending, the air commands and the command Rising Tackle (nine hits) are unrecorded | H |
| terry | Ultimate | Special cancels (jab 1-2, tilts, nair, uair, dair; supers too in GO!) | PARTIAL | the lua decides on the real contact flag, unrecorded | H |
| villager | Smash 4 | Lloid Rocket: rocket article and ride | PARTIAL | Villager's body equals the game to the rocket's first contact; the rocket article and the ride are not made (divergences sm4sh.murabito.articles-open, .ride-open) | H |
| villager | Smash 4 | Timber | PARTIAL | the plant test and the statuses run (claim sm4sh.murabito.plant-test); seed, sprout, water, tree articles not made (divergence sm4sh.murabito.articles-open) | H |
| wii_fit_trainer | Smash 4 | Sun Salutation | PARTIAL | approximate neutral special with kSimpleWeapons "sunbullet" (straight projectile); no charge carry or heal | H |
| wii_fit_trainer | Smash 4 | Header | PARTIAL | approximate side special; no ball article (kSimpleWeapons has only the sun bullet) | H |
| banjo_and_kazooie | Ultimate | Wonderwing: intangible dash from frame 18, beats nearly everything | IMPLEMENTED | interpreter (SPECIAL_S statuses); claims ult.buddy.beakbomb-hit, ult.buddy.beak-air-gravity; sp_buddy_beakhit, sp_buddy_beak_edge, sp_buddy_airhold_art | H |
| banjo_and_kazooie | Ultimate | Breegull Blaster: hold for repeated shots, walk / jump / turn with Kazooie out, no dash | IMPLEMENTED | the SPECIAL_N_SHOOT statuses on the interpreter; claim ult.buddy.bakyun (missile_num cap 3 via n_art_active_num); sp_buddy_egghit, sp_buddy_blaster (to 417: the second egg's floor contact is open, claim ult.buddy.egg-bound-kind) | H |
| banjo_and_kazooie | Ultimate | Egg Firing (tap) and Egg Throw in the air | IMPLEMENTED | claims ult.buddy.egg-flight, ult.buddy.bakyun; sp_buddy_art, sp_buddy_egg_away; the egg's random spin (divergence ult.buddy.egg-spin-draw) | H |
| banjo_and_kazooie | Ultimate | Rear Egg / Grenade Egg: laid behind, bounces, fuse, explodes on contact | IMPLEMENTED | claim ult.buddy.bomb-bound; sp_buddy_art; the launch angle is the game's RNG, ours draws its own (divergence ult.buddy.bomb) | H |
| bayonetta | Ultimate | Witch Time by the stance (search box, intangibility, attacker at 1/8) | IMPLEMENTED | ult_slow_dodge.c ult_bayo_witch_search, ult_brave.c ult_slow_set (claim ult.bayonetta.witch-search, fitted); sp_bayonetta_wthit, _wtair, _wt40_* | H |
| bayonetta | Ultimate | Bat Within (dodge start, late Witch Time): half damage, no stop, slow on the attacker | IMPLEMENTED | ult_slow_dodge.c ult_bayo_batwithin_hit (claims ult.bayonetta.dodge-bat, .dodge-bat-article, .batwithin-inherit); sp_bayonetta_wtdodge*, _wtroll_*, _wtlaser* | H |
| bayonetta | Ultimate | Witch Twist one use for staleness; ABK up / down, down-ABK connect hop | IMPLEMENTED | claims ult.bayonetta.twist-one-use, .afterburner-* ; sp_bayonetta_twisthit, _abu, _abd, _abha, _abhb | H |
| bayonetta | Ultimate | Bullet Arts on the neutral special (tap, charge, foot guns) | IMPLEMENTED | ult_article.c (claims ult.bayonetta.bullet-fly, .charge-bullet, .bullet-hit, .foot-guns); sp_bayonetta_art, _hold, _airn | H |
| bowser_jr | Ultimate | Clown Cannon (charge, ball flight, two at once) | IMPLEMENTED | claims ult.koopajr.cannonball, ult.koopajr.cannon-start-mul; sp_koopajr_nhit, _nhold. The two-ball limit is not recorded | H |
| bowser_jr | Ultimate | Abandon Ship | IMPLEMENTED | ult_ft_koopajr_art.inc (remain clown); claims ult.koopajr.abandon-start, -remainclown, -remainclown-model; sp_koopajr_uphit2 | H |
| byleth | Ultimate | Weapon per input: Sword of the Creator (neutral, tilts, up moves), Areadbhar (side), Aymr (down), Failnaught (neutral air, neutral special) | IMPLEMENTED | each move's own scripts; the props are model-only items (claim ult.master.arrow-hold); sp_master_ftilt, _dsmash, _fsmash, _usmash | H |
| byleth | Ultimate | Failnaught: charge, shield cancel before the lock, full charge, turnarounds | IMPLEMENTED | interpreter; claims ult.master.arrow-reach, -arrow-hold; sp_master_nhit, _ncharge, _nfull | H |
| byleth | Ultimate | Aymr: the swing, the blade meeting the floor (SPECIAL_LW_HIT at frame 63), the air version | IMPLEMENTED | `ult_ft_master.c` ult_master_axe_main; claims ult.master.axe-ground, ult.master.axe-air-start; sp_master_dhit, sp_master_ground, sp_master_air | H |
| byleth | Ultimate | Sword of the Creator: tether to the ledge, catch, pull and the footstool hop, meteor past 50 % | IMPLEMENTED | claims ult.master.sword-catch, -sword-lying, -sword-pull, -sword-overtake; sp_master_uhit, _uhit_n1, _uhit_f1, _hi_far_g; the pull is a fitted table | H |
| chrom | Ultimate | Even damage along the blade (no tipper / sourspot), down air's meteor sweetspot the exception | IMPLEMENTED | his own game scripts (hitboxes as written); sp_chrom_nrm_tilts / _smash / _air2 | H |
| chrom | Ultimate | Soaring Slash: tall, nearly vertical, ledge snap only on the descent, multi-hit | IMPLEMENTED | lua on the interpreter; sp_chrom_uphit, _ledge, _back. The final hit names a different box than the game's, with equal knockback (specials_audit_swordsmen.md) | H |
| cloud | Ultimate | Limit Gauge filled by damage taken (full at 100%) | IMPLEMENTED | the lua on the interpreter; sp_cloud_gauge (Fox's jabs fill it, then Limit Blade Beam; specials_audit_cloud_ike_simon_corrin.md) | H |
| cloud | Ultimate | Limit Charge (down special held, 335 frames to full since 7.0.0) | IMPLEMENTED | sp_cloud_limit, sp_cloud_ground (Limit Break held, whole) | H |
| cloud | Ultimate | Limit versions: Blade Beam, Cross Slash, Climhazzard, Finishing Touch | IMPLEMENTED | sp_cloud_limit, sp_cloud_limit_hit (claims ult.cloud.wave-*, ult.cloud.limit-air-fall) | H |
| corrin | Ultimate | Dragon Fang Shot charge (speed, life, size, damage, paralysis) | IMPLEMENTED | claims ult.kamui.charge, .shot-reach (verified); sp_kamui_charge, _chargehit, _art | H |
| corrin | Ultimate | Dragon Lunge into the floor / wall: hang, kick left / right, jump off, cancel | IMPLEMENTED | claims ult.kamui.lance-floor, .lance-wall; sp_kamui_w44d_*, sp_kamui_w46d_wall_* (incl. _atkf / _atkb / _jump), whole | H |
| corrin | Ultimate | Counter Surge: window 7-26, x1.2 (min 10), water dragon strike | IMPLEMENTED | claims ult.kamui.counter, .counter-dragon; sp_kamui_counter whole, sp_kamui_ctrsmash windowed | H |
| corrin | Smash 4 | Counter Surge (window 7-24 after 1.1.5, x1.2 min 10 max 50) | IMPLEMENTED | sm4sh_msc_sys_s4l.c kCounter + the row's limits (claim sm4sh.kamui.counter, verified; sp_kamui_lw_hit to 416); the attacker's creep afterwards is divergence sm4sh.kamui.counter-after | H |
| daisy | Ultimate | Float (about 2.5 s), the float's air control | IMPLEMENTED | claim ult.peach.float-energy; sp_daisy_float | H |
| daisy | Ultimate | Vegetable faces drawn from `daikon_N_prob`, with power by face; Daisy's own param group | IMPLEMENTED | `ult_ft_peach_art_veg.inc` p31_veg_make / p31_vgroup; the draw uses our gameplay RNG stream (key ult.peach.veg-face) | H |
| daisy | Ultimate | Daisy Bomber: search sphere, rebound, shield case | IMPLEMENTED | claims ult.peach.bomber-search, -bomber-hitlag, -bomber-shield; sp_daisy_hit | H |
| dark_pit | Ultimate | Silver Bow | IMPLEMENTED | Pit's arrow code with his params (claims ult.pitb.arrow, -arrow-flight); sp_pitb_aim, _steer. The held arrow's pose is not imported | H |
| dark_samus | Ultimate | Charge Shot: one-handed, lower muzzle | IMPLEMENTED | sp_samusd_charge, _chargehit, _store | H |
| dark_samus | Ultimate | Missiles (homing / super), bombs, bomb jump | IMPLEMENTED | claims ult.samusd.bomb, -bomb-jump, -bomb-fall; sp_samusd_homing, _bomb, _bombhit | H |
| duck_hunt | Smash 4 | The duck places the smash attacks' boxes, with a delay | IMPLEMENTED | resident duck weapon (sm4sh_match.c, kind 268); claims sm4sh.duckhunt.resident-item, -smash-duck, -smash-delay, -fsmash-height | H |
| duck_hunt | Ultimate | Trick Shot can (flight, shot, hop, explosion on a shield) | IMPLEMENTED | ult_ft_duckhunt_art.inc; claims ult.duckhunt.can-flight, -can-shot, -air-release, ult.w54b.can-explode; sp_duckhunt_canair whole. Open: the shot also hurting a fighter next to the can (_shoot to 620) | H |
| greninja | Ultimate | Water Shuriken: charge scales size, damage, speed and life; full charge multi-hit | IMPLEMENTED | `ult_article.c` shuriken (charge ratio blend, MAX_SHOT); claims ult.gekkouga.shuriken-*, max-shuriken; sp_gekkouga_art, _half, _charge | H |
| greninja | Ultimate | Shadow Sneak: charge sets the distance, release reappears, the kick chosen by the stick, slow walk while held | IMPLEMENTED | interpreter; claims ult.gekkouga.hold-walk, hold-start, shadow-effect, sneak-air-end; open: divergences ult.gekkouga.hold-brake-rate, air-sneak-gravity | H |
| greninja | Ultimate | Hydro Pump: two jets, aimed, push windbox | IMPLEMENTED | water article (claim ult.gekkouga.water); sp_gekkouga_hydro, _hydrodown | H |
| hero | Ultimate | MP gauge: 100 max, full at the start, spell costs, a refused cast without enough MP | IMPLEMENTED | `ult_brave.c` ult_brave_add_sp / set_sp / spawn; claims ult.brave.sp-start, ult.brave.fullburst-sp; sp_brave_sp, sp_brave_ground | H |
| hero | Ultimate | Critical hit on the three smash attacks (1 in 8, stronger boxes) | IMPLEMENTED | `ult_game.c` FighterSpecializer_Brave::lot_critical on the gameplay RNG; claim ult.brave.critical-lot; sp_brave_crit_f, sp_brave_crit_ud. The slow-motion and zoom cut (param_critical) are not modelled | H |
| hero | Ultimate | Frizz / Zap / Woosh charge tiers and their MP costs | IMPLEMENTED | interpreter; sp_brave_ground, sp_brave_sp (the tiers the recordings reach) | H |
| incineroar | Ultimate | Revenge counter: 0.4 of the hit taken, no reaction, the flame burst | IMPLEMENTED | `ult_damage.c` revenge_hit; `ult_lua_nat.c` n_no_reaction_mode / n_dmg_mul_2nd; claim ult.gaogaen.revenge; sp_gaogaen_counter, _ctr_ftilt | H |
| incineroar | Ultimate | Alolan Whip catch, ropes, rebound | IMPLEMENTED | claims ult.gaogaen.rope-flow, -rope-node, -rope-failure, -whip-catch-model; sp_gaogaen_whip_rope to 431 | H |
| incineroar | Ultimate | Darkest Lariat: early intangibility, arm intangibility, slow drift | IMPLEMENTED | the script's HIT_NODE / WHOLE_HIT go through `ult_hit.c` (ULT_SOP_HURTBOX); sp_gaogaen_hit, _lariat_air whole. No trace hits Incineroar inside the window | H |
| inkling | Ultimate | Ink tank: 150 units, Splattershot 1.5 a shot, Splat Bomb 30, empty tank blocks the special | IMPLEMENTED | `ult_lua_nat.c` n_inkling_ink_work_id / n_inkling_change_ink / ink_param; claim ult.inkling.ink-natives; sp_inkling_ink_empty | H |
| inkling | Ultimate | Refill: holding shield + special, or special on an empty tank (CHARGE_INK) | IMPLEMENTED | the charge status runs from the lua on the interpreter (status_interpreter.md §17d item 5); the empty-tank path is checked by sp_inkling_ink_empty. The shield + special entry has no trace of its own | H |
| inkling | Ultimate | Ink on the victim raises the damage of bullet hits (x(1 + ink/360), cap 1.5) | IMPLEMENTED | `ult_damage.c` (ink_on_me, bullets only); `ult_hit.c` event damage; claim ult.inkling.ink-damage | H |
| inkling | Ultimate | Splat Roller: speed-scaled power, bury on the ground, ink trail, wall stop, turn | IMPLEMENTED | `ult_lua_nat.c` generate_rollerink / check_roller_ground; claims ult.inkling.roller, -power, -ink; trail placement and jostle diverge (ult.inkling.roller-pose, -jostle) | H |
| inkling | Ultimate | Splat Bomb: charge, throw, fuse, one at a time, no throw below the tank line | IMPLEMENTED | claim ult.inkling.splatbomb; sp_inkling_splashbomb; held bomb place diverges (ult.inkling.splatbomb-hold) | H |
| inkling | Ultimate | Splattershot: push without hitstun beyond close range, angled shots, random muzzle height | IMPLEMENTED | claims ult.inkling.ink-bullet, -contact; muzzle RNG uses our own stream (divergence ult.inkling.ink-spread) | H |
| isabelle | Ultimate | Lloid Trap: planted on the floor, launched by a second press, gone after `erase_time` | IMPLEMENTED | `ult_article_tier1.inc` (mrocket, Isabelle's branch); claims ult.shizue.villager-models, -lloid-erase; sp_shizue_down_hit, _down_shield, _down_air whole | H |
| isabelle | Ultimate | Fishing Rod: cast (smash input farther), miss, auto reel, shield stops it | IMPLEMENTED | claims ult.shizue.rod-place, -rod-events, -rod-shield, -rod-reel-empty, -rod-reel-lag | H |
| isabelle | Ultimate | Pocket: catches projectiles and releases them as her own | IMPLEMENTED | claims ult.shizue.pocket-search, ult.murabito.pocket-catch, -pocket-pull, -pocket-takeout, -pocket-whole | H |
| joker | Ultimate | Rebellion Gauge: passive fill (0.00925 a frame while Arsene is away), summon at 100 | IMPLEMENTED | `ult_ft_jack.c` ult_jack_frame / rebel_add / summon_dispatch (lifted FighterSpecializer_Jack::add_rebel_gauge, check_doyle_summon_dispatch); claims ult.jack.rebel-gauge, ult.jack.summon-status; sp_jack_arsene_appear | H |
| joker | Ultimate | Arsene's duration: 1800 frames, minus 16x (2-3 fighters; 10.2 .. 6.3 for more) the percent Joker takes; dismissal | IMPLEMENTED | `ult_ft_jack_art.inc` dy_act / dy_late; claim ult.jack.doyle-damage; sp_jack_arsene_end, sp_jack_arsene_hit | H |
| kazuya | Ultimate | Rage starts when he's hit at 100% or more (param rage_damage; percent alone doesn't start it) | IMPLEMENTED | `ult_ft_demon.c` `ult_demon_damage_taken` (claim ult.demon.rage-start, fitted; sp_demon_w38_rage_hit, _p95) | H |
| kazuya | Ultimate | Rage power 1.1x | IMPLEMENTED | `ult_demon_rage_on` + attack_dmg_mul (claim ult.demon.rage-power, fitted) | H |
| kazuya | Ultimate | Rage Drive (down special, 623 held; grab while raged) | IMPLEMENTED | `ult_ft_demon_hold.c`, `ult_ft_demon.c` (claim ult.demon.rage-drive; sp_demon_w38_rage_lw, _623a / _623b verified); the grab route is unrecorded | H |
| kazuya | Ultimate | 1v1 auto-turn to face the opponent | IMPLEMENTED | n_opponent_lr_1on1 (claims ult.demon.turn-auto verified, -turn-auto-refresh) | H |
| kazuya | Ultimate | Crouch Dash (623, no button) and its follow-ups: Wind God Fist (A), Dragon Uppercut (A held), Spinning Demon (B) | IMPLEMENTED | `ult_cmd.c` demon_commands (claims ult.demon.command-inputs, -command-shapes; sp_demon_cmdw_*) | H |
| ken | Ultimate | Shared Ryu kit (see ryu.md audit) | IMPLEMENTED | claims ult.ryu.* name Ken too; sp_ken_* | H |
| ken | Ultimate | Shoryuken one / two hits by tap speed, Heavy Shoryuken (three flaming hits) by hold | IMPLEMENTED | strength W / M / S (claim ult.ryu.strength-hold); sp_ken_strength, sp_ken_uphit, sp_ken_shoryuair | H |
| ken | Ultimate | Focus Attack (Ken's) | IMPLEMENTED | sp_ken_focus, sp_ken_focustap (windowed from 565: divergence ult.ken.w42f-focus-tap) | H |
| king_k_rool | Ultimate | Gut Check: counter on the belly, 1.5x, chosen side | IMPLEMENTED | `ult_damage.c` (hit_st 495), `ult_hit.c`; claims ult.krool.belly, -belly-end; sp_krool_lw_ctr | H |
| king_k_rool | Ultimate | Crownerang out and back, hits both ways, staleness | IMPLEMENTED | `ult_ft_krool_art.inc`; claims ult.krool.crown, -crown-stale; sp_krool_s_hit2 | H |
| king_k_rool | Ultimate | Blunderbuss: cannonball, one at a time, cooldown | IMPLEMENTED | `ult_article_tier3.h` ironball; claims ult.krool.ironball, -air-ball-spawn; sp_krool_n_hit / _n_hold | H |
| little_mac | Ultimate | KO Punch replaces Straight Lunge when the meter is full | IMPLEMENTED | the KO gauge maximum set in `ult_game.c` fighter_init (claim ult.littlemac.ko-gage-max); the KO Punch equals the game in sp_littlemac_ko3 (status_interpreter.md §50h) | H |
| little_mac | Ultimate | Jolt Haymaker: no helpless in Ultimate, once per airtime, ground intangibility | IMPLEMENTED | sp_littlemac_w42g_sideair_hit, _side_hit, _side_long; claims ult.littlemac.haymaker-hop, haymaker-end-control | H |
| lucina | Smash 4 | No tipper: one damage along the blade | IMPLEMENTED | comes from her own scripts; nrm_lucina_* scenarios | H |
| lucina | Ultimate | No tipper | IMPLEMENTED | her own scripts; sp_lucina_nrm_* | H |
| lucina | Ultimate | Marth's specials with her values | IMPLEMENTED | interpreter; specials_audit_swordsmen.md lists Lucina verified (ground, air, Dancing Blade variants, ledge, shield) | H |
| mega_man | Ultimate | Metal Blade: eight-way throw, one blade at a time | IMPLEMENTED | `ult_article.c` (blade_kind); claims ult.rockman.blade, blade-aim; sp_rockman_blade, _bladedir | H |
| mega_man | Ultimate | Mega Buster pellets (jab, forward tilt, neutral air) | IMPLEMENTED | Rock Buster article (claims ult.rockman.buster-flight, buster-merge, arm-article) | H |
| min_min | Ultimate | Two ARMS: left always the Dragon (attack button), right Ram Ram / Megawatt / Dragon (special button); arm partial motions, the combo stance | IMPLEMENTED | interpreter with the arm partials; claims ult.tantan.arm-partial, -attack-interrupt, -partial-set-root, -arm-partial-first-step; sp_tantan_hit, _downhit, _uphit whole | H |
| min_min | Ultimate | ARMS Jump (ground) intangibility; ARM Hook (air) as a tether to the ledge | IMPLEMENTED | interpreter (sp_tantan_uphit whole); the hook's ledge hang through `ult_cliff.c`'s lasso list (sp_tantan_tether) | H |
| mythra | Ultimate | Swap to Pyra (no cooldown, intangible from frame 6, keeps drift) | IMPLEMENTED | `ult_players.c` (claims ult.elight.enable-change, ult.elight.swap, -swap-slide); sp_elight_art, sp_elight_w42a_swapdash | H |
| mythra | Ultimate | Lightning Buster (charge, extra hits, stalls her fall when it hits in the air) | IMPLEMENTED | claims ult.elight.charge-power, -attack-offset; the air hit's fall terms in `ult_damage.c` (SPECIAL_N FLAG_HIT_ATTACK); sp_elight_hold, sp_elight_w42a_chargehit | H |
| mythra | Ultimate | Photon Edge (clone per slash, extra slashes on repeated presses, helpless in the air) | IMPLEMENTED | claims ult.elight.bunshin-article, -bunshin-lag, -esword-clone-hand; sp_elight_w42a_chain | H |
| mythra | Ultimate | Ray of Punishment (tap: one shot that bursts on the floor) | IMPLEMENTED | claims ult.elight.explosive-shot, -ray-article, -finish-mul; sp_elight_uphit, sp_elight_w42a_airup | H |
| pac_man | Ultimate | Bonus Fruit cycle by charge (cherry to key), hold, cancel, throw, flight and hit | IMPLEMENTED | sp_pacman_art, _hold, _hit verified (specials_audit_banjo_pacman.md; claims ult.pacman.key-throw, key-scale); the fruits held in his hand are not modelled (divergence ult.pacman.fruits-hydrant-trampoline) | H |
| pac_man | Ultimate | Fire Hydrant: fall, stand as a floor, water up or to the sides, one at a time, life | IMPLEMENTED | `ult_article.c` hydrant (claims ult.pacman.hydrant-floor, -shoot, -aim, -end, -search, -one) | H |
| pac_man | Ultimate | Power Pellet: steered dot trail, chase, return, cut | IMPLEMENTED | claims ult.pacman.pellet-article, -steer, -eat, -dots, -cut; the air steering height partial (claim pellet-air-height) | H |
| pac_man | Ultimate | Pac-Jump: three bounces rising higher, the break, attack scaling per bounce | IMPLEMENTED | `ult_article_tier2.inc` trampoline; claims ult.pacman.trampoline, -bounce, -third, bounce-jumps, hi-attack-scale | H |
| palutena | Ultimate | Autoreticle: targets the nearest foe in range, three shots, no fire when blocked or the target is intangible | IMPLEMENTED | reticle and aim bullet articles (`ult_article.c`; claims ult.palutena.target, reticle); the reticle node 0.12 off (divergence ult.palutena.target-node) | H |
| palutena | Ultimate | Explosive Flame (Ultimate side special; a Smash 4 custom) | IMPLEMENTED | flame article (claims ult.palutena.flame, flame-turn); no shield event at a shield (divergence ult.palutena.w42f-flame-shield) | H |
| palutena | Ultimate | Warp: direction, intangible window, helpless after | IMPLEMENTED | claims ult.palutena.warp, warp-air-start, warp-air-stick; sp_palutena_warpdir, _air, _ledge | H |
| piranha_plant | Ultimate | Ptooie: the spike ball rises and hovers while the button is held, falls back into the mouth, is blown by the stick, swallowed on release | IMPLEMENTED | `ult_ft_packun_art.inc` (packun_spikeball START / LOOP / WAIT / SHOOT / HOP), natives n_packun_ball_alive / _pos in `ult_lua_nat.c`; claims ult.packun.ball-model, -start-ride, -wait-limit, -shoot; sp_packun_art, _hold, _blow, _shoot, _shootfwd | H |
| piranha_plant | Ultimate | Long-Stem Strike: charge, early release with attack, the stalk lengthening the neck joints and the hurtboxes with them | IMPLEMENTED | interpreter; `ult_skel.c` / `ult_lua.c` neck translation (claim ult.packun.stalk-neck); sp_packun_uphit to 409, the multi-hit pull open (divergence ult.packun.stalk-weak-pair) | H |
| piranha_plant | Ultimate | Piranhacopter: rise, steerable glide, hits from the leaves | IMPLEMENTED | interpreter (lua first, the template row in `ult_ft_tmpl.c` is not reached); sp_packun_air whole 1260, sp_packun_hi_airhit | H |
| pyra | Ultimate | Swap (down special): the other form wakes, no cooldown, intangible from frame 6 | IMPLEMENTED | `ult_players.c` `ult_can_swap` / `ult_form_swap`, ENABLE_CHANGE each frame (claims ult.elight.enable-change verified, ult.elight.swap); sp_eflame_art, sp_elight_art | H |
| pyra | Ultimate | Blazing End (thrown sword, smash input goes further, spin, return and catch, no actions until the catch) | IMPLEMENTED | interpreted; claims ult.eflame.esword-fly, -esword-back, -esword-rotate; sp_eflame_shit, sp_eflame_w42a_slow (one spin hit 8 ticks late: ult.eflame.rotate-edge) | H |
| pyra | Ultimate | Prominence Revolt (rise, dive, fire pillar on landing) | IMPLEMENTED | claims ult.eflame.firepillar, -fall-boxes; sp_eflame_uphit, sp_eflame_airs | H |
| richter | Ultimate | Shared Simon kit (Axe, Cross, Holy Water, whip tether, Uppercut) | IMPLEMENTED | Richter's weapon kinds in the same code (claims ult.simon.*, ult.tether.whip-air); sp_richter_* mirror Simon's | H |
| ridley | Ultimate | Plasma Breath charge: up to five fireballs, damage rising with the charge | IMPLEMENTED | claim ult.ridley.breath-charge (fitted); sp_ridley_nhold compared to 427 | H |
| ridley | Ultimate | Skewer tip: impale for 45 + 10 and the crumple | IMPLEMENTED | claims ult.ridley.skewer-hit-flow, -release, -throw-hit; sp_ridley_dwnhit | H |
| ridley | Ultimate | Wing Blitz: four directions, wall/ceiling bonk without helplessness | IMPLEMENTED | up, forward and air forms checked (sp_ridley_uphit, _uptoward, _airup); the back/down angles and the bonk run from the same lua and are not traced; FighterSpecializer_Ridley request_special_hi_wall_effect is an effect only (no-op) | H |
| robin | Ultimate | Thunder, Elthunder, Arcthunder by charge | IMPLEMENTED | ult_article.c (reflet_thunder), n_reflet_thunder_num; claims ult.tome.thunder, ult.tome.spark-rehit; sp_reflet_thunder, _thunder_lv, _thunder_hit | H |
| robin | Ultimate | Arcfire (flight, pillar, burst) | IMPLEMENTED | ult_ft_reflet_art.inc; claims ult.reflet.gigafire-*; sp_reflet_fire_hit. Open: no shield events on a shielding target (ult.w53d.robin-shield-events) | H |
| robin | Ultimate | Elwind (two blades, jump) | IMPLEMENTED | n_reflet_hi_jump_speed, ult_article.c; claims ult.reflet.elwind-*; sp_reflet_wind_hit. Open: the air blade's first records (ult.w53d.robin-elwind) | H |
| robin | Ultimate | Nosferatu catch, drain and heal | IMPLEMENTED | ult_catch_special.c (ult_reflet_catch_diff, _drain_box, _drain_rehit), n_reflet_heal_damage; claims ult.reflet.nosferatu-catch, -drain, -heal, -air-capture | H |
| robin | Ultimate | Tomes and sword start full; uses count down | IMPLEMENTED | ult_game.c:2665 sets the five counters from param_private; the lua spends them (sp_reflet_thunder_use8 equal to 800; claim ult.reflet.tome-points-all) | H |
| rosalina | Ultimate | Luma HP (KO at its HP or the blast zone) | IMPLEMENTED | `ult_tico.c` (param_tico hp) | H |
| rosalina | Ultimate | Luma Shot: charge, flight, recall | IMPLEMENTED | sp_rosetta_ground / _luma_hit / _luma_air verified; the full charge partial (divergence ult.tico.charged-speedup) | H |
| rosalina | Ultimate | Launch Star: angle, helpless after | IMPLEMENTED | claims ult.rosetta.launch-kinetic, launch-fall | H |
| ryu | Ultimate | Auto-turn to face the lone opponent (Wait) | IMPLEMENTED | ult_special_command.c TURN_AUTO 484 (claim ult.ryu.turn-auto, fitted; sp_ryu_away) | H |
| ryu | Ultimate | Tap vs hold jab and tilts (light / strong motions) | IMPLEMENTED | ult_ft_ryu.c (claims ult.ryu.weak-branch verified, ult.ryu.weak-window; sp_ryu_w46_*hold, sp_ryu_jab, _ftilt) | H |
| ryu | Smash 4 | Tap vs hold jab and tilts | IMPLEMENTED | his MSC + sm4sh_attack.c (claims sm4sh.ryu.hold-window, .jab-series-recorded, .jab3-window); reaction details are divergences sm4sh.ryu.* | H |
| ryu | Ultimate | Special strength by hold (W / M / S) | IMPLEMENTED | claim ult.ryu.strength-hold (fitted); sp_ryu_strength | H |
| ryu | Smash 4 | Special strength by hold | IMPLEMENTED | sm4sh_msc_sys_s4r.c kHoldLimits (claim sm4sh.ryu.strength-hold, fitted); sp_ryu_n_hold*, _s_hold*, _hi_hold* | H |
| ryu | Ultimate | Command inputs 236 / 214 / 623 (either button, air too) with the stronger power | IMPLEMENTED | claims ult.ryu.command-input, .command-attack, .air-s-command, .air-hi-command; command_power_mul 1.2 / 1.16 / 1.2 from params; sp_ryu_cmd, sp_ryu_w47a_* | H |
| ryu | Ultimate | Focus Attack levels, armor, crumple | IMPLEMENTED | claims ult.ryu.focus-release, .focus-crumple (verified), .focus-kb, .focus-stun; sp_ryu_focus1 / _focus / _focus3 | H |
| ryu | Smash 4 | Focus Attack levels, armor, crumple | IMPLEMENTED | his MSC (sp_ryu_lw_tap, _hold20, _hold60, _armor, _hit, _hit_hold); the armour's one hit at half damage and twice the stop since PB-ARMOR-S4 (claim sm4sh.ryu.focus-armor, sp_ryu_lw_armor_twice); levels beyond the recordings are open (data/fighters.toml) | H |
| ryu | Smash 4 | Rage: knockback x1 at 35% up to x1.15 at 150% (the attacker's own percent), set knockback included | IMPLEMENTED | sm4sh_damage.c sm4sh_rage_mul (common params 163 .. 165) applied after the formula for set knockback too (claim sm4sh.kb.formula); no recording isolates an attacker above 35% | H |
| ryu | Ultimate | Rage: x1 at 35% up to x1.1 at 150%, not on set knockback | IMPLEMENTED | ult_damage.c ult_rage_mul (damage_reaction_mul_*), 1 for a set-knockback box (claim ult.hit.knockback) | H |
| ryu | Ultimate | Lucario's Aura (0.66 / 1 at 65% / 1.67 at 190%) | IMPLEMENTED | ult_article.c ball_aura from param_aurapower, ult_damage.c (claim ult.lucario.aura-power, verified; sp_lucario_w42e_aura40 / _aura150) | H |
| sephiroth | Ultimate | One-Winged Angel trigger (damage against a threshold moved by the stock / damage standing, once per stock) | IMPLEMENTED | `ult_edge_owa.c` (claim ult.edge.owa-activate, fitted; scenarios sp_edge_owa_fx, sp_edge_owa_move) | H |
| sephiroth | Ultimate | Form boosts: 1.3x power, extra jump, light-weight stat table | IMPLEMENTED | `ult_edge_owa_power` (claim ult.edge.owa-power, verified), owa-light-weight, owa-jump | H |
| sephiroth | Ultimate | Flare / Megaflare / Gigaflare charge levels | IMPLEMENTED | interpreted; claims ult.edge.fire-flight, -fire-life; sp_edge_flare_charge verified | H |
| sephiroth | Ultimate | Shadow Flare: one orb orbits the target, then strikes | IMPLEMENTED | `ult_ft_edge_art.inc` (claims ult.edge.flaredummy, -flare2, -flare1-speed; sp_edge_scin_hit) | H |
| sephiroth | Ultimate | Scintilla counter: barrier, damage-scaled burst, attacker slowed | IMPLEMENTED | claims ult.edge.scintilla-counter, -flash-hit, -flash-stop, -counter-slow; sp_edge_ctr_d verified to 380 | H |
| shulk | Ultimate | Art wheel: hold B, stick picks | IMPLEMENTED | ult_shulk.c (ult_shulk_frame, wheel sectors); claims ult.shulk.art-wheel, ult.shulk.menu-held-status, ult.shulk.menu-air; sp_shulk_artsel_* | H |
| shulk | Ultimate | Movement multipliers (Jump, Speed, Shield) | IMPLEMENTED | ult_shulk.c ult_shulk_art_mul; claims ult.shulk.art-params, -jump-art-hops, -shield-air-accel, -art-air-accel, -art-launch-gravity, -jump-art-fall-cap | H |
| shulk | Ultimate | Damage and knockback taken under an art | IMPLEMENTED | ult_shulk_taken_mul / ult_shulk_blown_mul in ult_damage.c; claim ult.shulk.art-damage (verified for the taken side) | H |
| shulk | Ultimate | Art durations | IMPLEMENTED | ult_shulk_entered sets active_time_* x 60, ult_shulk_tick counts down outside hit stop; Jump traced (ult.shulk.jump-art-time), the others read from params | H |
| shulk | Ultimate | Vision counter (1.3x, minimum) | IMPLEMENTED | ult_hit.c counter shield, ult_damage.c 0x1E6 path; claim ult.shulk.vision-counter; sp_shulk_vision_hit_b / _c | H |
| simon | Ultimate | Holy Water: bottle bursts into a flame pillar that traps, one at a time | IMPLEMENTED | `ult_ft_simon_art.inc`; claims ult.simon.holywater-flow, -box, -node, -power, -sink, -lr; sp_simon_water whole | H |
| simon | Ultimate | Axe: high arc, angled by holding forward/back, through terrain | IMPLEMENTED | claims ult.simon.axe, -axe-roll; sp_simon_hit, _art | H |
| simon | Ultimate | Cross: straight throw, returns, Simon catches it, one at a time | IMPLEMENTED | claims ult.simon.cross, -cross-catch, -cross-lr; sp_simon_cross | H |
| simon | Ultimate | Whip aerials as tethers (forward, back, up air) | IMPLEMENTED | `ult_cliff.c` whip_hang; claim ult.tether.whip-air; sp_simon_tether_f | H |
| sora | Ultimate | Magic cycle Fire, Thunder, Blizzard (advances on each cast) | IMPLEMENTED | `ult_lua_nat.c` `n_trail_change_magic` (claim ult.trail.magic-cycle; sp_trail_magic3 verified) | H |
| sora | Ultimate | Thunder (cloud, bolts), Blizzard (shards, freeze) | IMPLEMENTED | claims ult.trail.thunder-*, -ice-*; sp_trail_thun_*, sp_trail_thunder_hit | H |
| sora | Ultimate | Sonic Blade: up to three thrusts, stick redirect | IMPLEMENTED | interpreted; sp_trail_side_a / _b verified | H |
| sora | Ultimate | Floaty air physics (gravity 0.064, fall 1.44) | IMPLEMENTED | fighter_param values through the shared air physics | H |
| steve | Ultimate | Mining "randomness" | IMPLEMENTED | there is no RNG: each dig reads the next entry of a 100-entry table (claim ult.pickel.mining.tables; `dig`); the rare drops are table entries | H |
| steve | Ultimate | Material counts, caps (shared 100, gold 12, redstone 15, diamond 5), start counts, kept across stocks, 3 iron on respawn | IMPLEMENTED | `pk_add_material`, `tools_reset`, start counts in `ult_pickel_frame` (claims ult.pickel.material.*) | H |
| steve | Ultimate | Crafting (make, upgrade, repair order; one charge per material) | IMPLEMENTED | `craft_plan` / `craft_apply` (claim ult.pickel.craft); rare upgrade-versus-repair ties settled cheapest-first (divergence ult.pickel.craft-approx) | H |
| steve | Ultimate | Tool durability per tier and wear per move (once per move, at first contact) | IMPLEMENTED | `init_durability`, `wear`, `ult_pickel_inflicted` (claims ult.pickel.tools, -.durability-row, -.wear; scenario sp_pickel_steve_craft_mined) | H |
| steve | Ultimate | Tool tier changes the move (damage, gold's speed / knockback) | IMPLEMENTED | the scripts read INT_HAVE_CRAFT_WEAPON_MATERIAL_KIND (`held_material`, answered in the work-int hook): each tier's own boxes | H |
| steve | Ultimate | Block cost, 8-block limit (oldest removed), placement cell | IMPLEMENTED | `block_material`, `my_blocks`, `make_block` (claims ult.pickel.block.cost, -.max, ult.pickel.block-cell) | H |
| terry | Ultimate | GO! at 100% enables both super specials (99% does not) | IMPLEMENTED | ENABLE_SUPER_SPECIAL from the percent (claim ult.dolly.super-command; sp_dolly_w48a_buster_p100 / _p99) | H |
| terry | Ultimate | Power Geyser (214214 / 21416 / 23634 forms) | IMPLEMENTED | SUPER_SPECIAL 505 on the lifted lua (claims ult.dolly.super-special-lift, .geyser-rhombus, .burst); sp_dolly_w48a_geyser_* | H |
| terry | Ultimate | Buster Wolf (236236 forms): hit grab, follow-through, flame | IMPLEMENTED | SUPER_SPECIAL2 506 / 507 (claims ult.dolly.buster-catch, .buster-capture, .fire); sp_dolly_w48a_buster_* | H |
| terry | Ultimate | Burn Knuckle (stick forward) vs Crack Shoot (stick back), air reverse | IMPLEMENTED | FighterSpecializer_Dolly::check_special_air_b (ult_lua_nat.c n_dolly_check_air_b, claim ult.dolly.air-b-check); sp_dolly_ground, _hit, _crack, _air; the air Crack Shoot's start gravity is open (ult.dolly.air-lw-start) | H |
| terry | Ultimate | Tap vs hold strength (Power Wave, Burn Knuckle, Power Dunk) | IMPLEMENTED | ult_dolly.c ult_dolly_decide (claim ult.dolly.strength, confirmed) | H |
| terry | Ultimate | Auto-turn to the lone opponent | IMPLEMENTED | update_opponent_lr_1on1 (ult_lua_nat.c) + the lifted Wait (claim ult.dolly.turn-auto-refresh; sp_dolly_nrm_fsmash) | H |
| villager | Ultimate | Pocket: catch a reflectable projectile, store, take out at x1.9 as Villager's own | IMPLEMENTED | `ult_ft_murabito_art_pocket.inc` (search, pull, store, take out); claims ult.murabito.pocket-catch / -pull / -takeout; sp_murabito_pocket, _pocket_mario | H |
| villager | Ultimate | Lloid Rocket: tap flight, contact burst, fall after its flight time, one at a time | IMPLEMENTED | claims ult.murabito.rocket-reach / -fall / -follow / -shield; sp_murabito_* | H |
| villager | Ultimate | Balloon Trip: two balloons, flap, pop, burst on leaving the move | IMPLEMENTED | claims ult.murabito.balloon-pair / -burst / -decel / -start-x | H |
| villager | Ultimate | Timber: plant, water, sprout, tree, chop, fall, bound, stump; opponent chop owns the fall | IMPLEMENTED | claims ult.murabito.plant / sprout-grow / tree-fall / tree-bound / deforest-hit / tree-stale; sp_murabito_timber, _chop, _chopfox2 | H |
| wii_fit_trainer | Ultimate | Deep Breathing: timing window (circle), success / failure, heal | IMPLEMENTED | lua statuses on the interpreter; waza rate and its restore in `ult_game.c` (claims ult.wiifit.waza-rate, waza-restore); sp_wiifit_breath_hit whole | H |
| wii_fit_trainer | Ultimate | Sun Salutation: charge, fire on a second press, a stored full charge carried to the next use | IMPLEMENTED | claims ult.wiifit.sun-ball, sun-shot (the stored full charge makes a new ball); sp_wiifit_sun_hold / _half / _air whole | H |
| wii_fit_trainer | Ultimate | Header: ball item, press B to strike it early at another angle, ball hits on its own | IMPLEMENTED | `ult_article.c` (ULT_WK_WIIFIT_BALL); claims ult.wiifit.ball-fly, ball-heading, ball-power, ball-reflect, ball-life; sp_wiifit_header_* | H |
| banjo_and_kazooie | Ultimate | Breegull Blaster damage falloff (2.4 / 1.6 / 0.8 % by shot count, recovers after a pause) | MISSING | param_bullet bakyun_power_down_*_num exist in the data, nothing in our code reads them | M |
| bayonetta | Smash 4 | Bat Within | MISSING | no code | M |
| bowser_jr | Ultimate | Mechakoopa | MISSING | item 0x92 is not modelled (claims ult.koopajr.mechakoopa, ult.koopajr.articles, open) | M |
| byleth | Ultimate | Aymr: super armour in the grounded start | IMPLEMENTED | PB-ARMOR-U: the generic armour reads his status code's `set_no_reaction_mode_status` (claims ult.armor.*); not recorded | M |
| chrom | Ultimate | Soaring Slash super armour (longer than Roy's) | IMPLEMENTED | PB-ARMOR-U: the scripts' ALWAYS armour (claims ult.armor.*); not recorded | M |
| cloud | Smash 4 | Limit mobility boost | MISSING | no code applies the Limit attributes | M |
| dark_pit | Smash 4 | Guardian Orbitars reflect (faster, stronger) | MISSING | no reflector, as above | M |
| duck_hunt | Smash 4 | Can explodes after its last shot or on a timer | MISSING | no can state | M |
| duck_hunt | Ultimate | Can explodes after its last shot or on a timer | MISSING | only the shield contact bursts it; when its life runs out it just ends | M |
| duck_hunt | both | Second press shoots the pigeon; its fragments | MISSING | no shot at the clay and no fragments in either engine | M |
| duck_hunt | Smash 4 | Wild Gunman (five kinds, own timing, HP, falls when hit) | MISSING | the gunman article (0) is not made (claim sm4sh.articles.duckhunt-article-numbers) | M |
| greninja | Smash 4 | Substitute counter | MISSING | Greninja is not in the counter table (`sm4sh_msc_sys_s4l.c` kCounter), so the approximate status cannot take a hit | M |
| hero | Ultimate | Whack / Thwack instant-KO chance by the target's percent (and Hero's own) | MISSING | the Deathball weapon and its boxes run (claim ult.brave.deathball2), but the death draw was not found (status_interpreter.md, "The Deathball's death draw: not found"): the sim never KOs by chance | M |
| incineroar | Ultimate | Alolan Whip armour (absorbs up to ~12%) | IMPLEMENTED | PB-ARMOR-U: the scripts' DAMAGE_POWER 11.99 (claims ult.armor.*); not recorded | M |
| isabelle | Ultimate | Lloid's 8 HP: destroyed by attacks | MISSING | no damage path for the planted trap | M |
| joker | Ultimate | Rebellion Gauge: the losing boost (x1.625 one stock behind, x1.95 two or more) and the player-count table | MISSING | no stock or player-count term anywhere in `ult_ft_jack.c`; depends on the damage fill above | M |
| joker | Ultimate | Rebellion Gauge after a KO (20 units, more when behind) | MISSING | the gauge float is not reset or set on rebirth in our code; whether the game's lua calls add_rebel_gauge there was not checked | M |
| kazuya | Ultimate | Heavy armour on forward / up / down smash and Heaven's Door | IMPLEMENTED | PB-ARMOR-U (claims ult.armor.*): sp_demon_armor_usmash / _fsmash record the smashes; the down special's 10 is not recorded | M |
| king_k_rool | Ultimate | Missed crown dropped as an item anyone can throw; crown back after 12 s or on touch | MISSING | no dropped state; Ultimate has no item pickup | M |
| mega_man | Ultimate | Forward smash Charge Shot (grows with charge) | MISSING | no rockman charge-shot article in `ult_article.c` | M |
| mii_brawler | Smash 4 | Body height and weight change stats (Smash 4) | MISSING | only the default body is built (sm4sh_model.c, c00/c01); no size input, no scaling of params | M |
| mii_gunner | Smash 4 | Body height and weight change stats (Smash 4) | MISSING | only the default body is built (sm4sh_model.c, c00/c01); no size input, no scaling of params | M |
| mii_gunner | Smash 4 | Charge Blast keeps a stored charge | MISSING | the shot is not made at all, so there is nothing to store | M |
| mii_swordfighter | Smash 4 | Body height and weight change stats (Smash 4) | MISSING | only the default body is built (sm4sh_model.c, c00/c01); no size input, no scaling of params | M |
| min_min | Ultimate | Dragon laser (forward smash held with the Dragon) | MISSING | no beam in the arm articles' code (the wave 32h audit lists the beam statuses as not modelled) | M |
| min_min | Ultimate | Powered-up Dragon ARM for ~20 s after a throw, lost on grab / stun / sleep / untech | MISSING | nothing sets or reads a power-up for the left arm | M |
| min_min | Ultimate | ARMS clank and trade (an attack knocks the arm back), ARMS not reflectable | MISSING | the fist's clank reaction and the DAMAGE status of the punch articles are not modelled | M |
| pac_man | both | Opponent catches the thrown fruit; Pac-Man re-grabbing his fruit continues the cycle; one Z-drop | MISSING | no catch of a thrown fruit found (`FighterUtil::is_valid_auto_catch_item` answers no in `ult_lua_nat.c`) | M |
| pac_man | Ultimate | Fire Hydrant launched by a hit (about 13%), ownership to the hitter, reflect / pocket | MISSING | the hydrant takes no hits in our code | M |
| palutena | Smash 4 | Reflect Barrier (Smash 4 side special, a separate wall that reflects) | MISSING | approximate side special; the Smash 4 reflector is wired only for Mario's Cape and Fox (`sm4sh_game.c` SHIELD_ON hook) | M |
| palutena | Smash 4 | Counter | MISSING | not in the counter table (`sm4sh_msc_sys_s4l.c` kCounter): the approximate status cannot take a hit | M |
| piranha_plant | Ultimate | Long-Stem Strike: super armour in the pot phase, 15 % damage-based armour while charging | IMPLEMENTED | PB-ARMOR-U: the charge's set_no_reaction_mode_status(DAMAGE_POWER, 12) with set_damage_mul_2nd 0.8 (a 15.0 hit is 12 after the share), sp_packun_armor_lw; the pot's script armour (DAMAGE_POWER 12) is not recorded (claims ult.armor.*) | M |
| ridley | Ultimate | Space Pirate Rush: armour from frame 22 | IMPLEMENTED | PB-ARMOR-U: the generic armour reads SPECIAL_S_DRAG_F's `set_no_reaction_mode_status` (claims ult.armor.*); not recorded | M |
| robin | Ultimate | Thoron (full charge) | MISSING | ult_article.c:3110 says TRON0 / TRON1 / TRON_VANISH are not modelled; exit_special_n_tron_hold is a no-op | M |
| rosalina | Ultimate | Luma ignores the 1v1 damage multiplier | MISSING | `ult_damage.c` applies the global damage_taken_mul to every body; no companion exception found | M |
| rosalina | Ultimate | Gravitational Pull: pull projectiles / items, take ownership, auto-equip items | MISSING | only the pointer model is made (claim ult.rosetta.pointer); the pull's effect is not simulated (ult_tico.c header) | M |
| rosalina | Smash 4 | Gravitational Pull | PARTIAL | the status equals the game (sp_rosetta_lw); the field's capture of a shot is not built (divergence sm4sh.rosetta.pull-open) | M |
| ryu | Smash 4 | Shakunetsu Hadoken | MISSING | needs the command input | M |
| sephiroth | Ultimate | Smash attacks' damage-based armour (about 20%) in the form | IMPLEMENTED | PB-ARMOR-U: the smash scripts' DAMAGE_POWER 20 (claims ult.armor.*; the scripts carry it whatever the form); not recorded | M |
| shulk | Smash 4 | Vision window shrinks with repeated use | MISSING | no counter at all | M |
| shulk | Smash 4 | Back Slash bonus on the target's back | MISSING | no rear-hit rule | M |
| shulk | Ultimate | Per-art cooldown after an art ends | MISSING | unavailable_time_* is never read: an art can be picked again at once | M |
| shulk | Ultimate | Back Slash bonus on the target's back | MISSING | the damage log's back_slash key always reads false (ult_lua_nat.c n_sv_damage_log_value); no rear-hit rule. sp_shulk_back_hit hits from the front | M |
| villager | Ultimate | Pocket an item (bob-omb, R.O.B.'s Gyro, K. Rool's crown), blocking the owner's redeploy | MISSING | the search only takes reflectable weapons (`ult_ft_murabito_art_pocket.inc`); items are not candidates | M |
| banjo_and_kazooie | Ultimate | Wonderwing with no feathers left: the failure stumble / fumble | PARTIAL | the lua's failure branch runs when the counter reads 0; not recorded, and reached after 3 uses instead of 5 | M |
| banjo_and_kazooie | Ultimate | Shock Spring Jump: charged height, keeps double jumps, the pad as a falling projectile | PARTIAL | interpreter; the first main of the up special differs (divergence ult.buddy.hi-first-main); sp_buddy_air compares only to 369 | M |
| bayonetta | Ultimate | Witch Time by a projectile (owner not slowed, power x0.7, shorter slow) | PARTIAL | the owner, the 0.7 and the base's -30 are modelled (claims ult.bayonetta.witch-search, .witch-time-duration); the owner's 60-unit distance check is unrecorded | M |
| bayonetta | Ultimate | Landing lag growing with the number of air specials (to about 50) | PARTIAL | one special's lag is right (claim ult.bayonetta.landing-lag, confirmed); the stacked case is unrecorded | M |
| bowser_jr | Smash 4 | Mechakoopa (walks, grabs, explodes) | PARTIAL | the throw motion runs; no Mechakoopa item is made | M |
| chrom | Ultimate | Flare Blade: wind charge, full-charge recoil | PARTIAL | sp_chrom_neutral_charge, sp_chrom_w39b_flare_max (victim flight windowed); the jostle-box blend is open (claim ult.chrom.flare-blade-jostle) | M |
| cloud | Ultimate | 15 s timeout once full | PARTIAL | not recorded; whether the timer is lua (interpreted) or the fighter's C++ is not known | M |
| cloud | Ultimate | Limit mobility (air speed, dash, traction, fall speed, gravity) | PARTIAL | not recorded; no movement scenario runs under Limit | M |
| cloud | Ultimate | Climhazzard ledge snap (rising part from frame 24, Limit any time) | PARTIAL | the common cliff check on the interpreter, unrecorded for Cloud | M |
| cloud | Smash 4 | No timeout, Limit kept indefinitely | PARTIAL | nothing times it out in our code, but the state itself is approximate | M |
| corrin | Ultimate | Dragon Fang Shot bite (pressed again; charges apart from the shot) | PARTIAL | on the interpreter, but no recording isolates the bite or the separate charges | M |
| daisy | Ultimate | Forward throw knockback, tilt launch, smash details | PARTIAL | divergences ult.daisy.throw-kb, -dtilt-launch, -smash-misc | M |
| dark_pit | Smash 4 | Electroshock Arm (electric, sideways launch) | PARTIAL | approximate MSC (kApproxSpecials 0xf); not traced | M |
| dark_pit | Smash 4 | Power of Flight | PARTIAL | approximate MSC | M |
| duck_hunt | Smash 4 | Clay Shooting (pigeon flight; smash vs tilt throw) | PARTIAL | straight simple weapon; no arc, no break | M |
| duck_hunt | Smash 4 | Duck Jump | PARTIAL | approximate MSC; recorded (sp_duckhunt_hi_miss) but not compared | M |
| hero | Ultimate | Psych Up: the next melee hit x1.2 damage and knockback | PARTIAL | the cast (Charge) runs and equals the game (sp_brave_m12 .. m14); the buff is the C++ special_lw_active_command, which has no stand-in for it | M |
| hero | Ultimate | Bounce: a 12 s reflector (x1.5 damage, x1.4 speed) | PARTIAL | the cast equals the game (sp_brave_m8 .. m15); the 12 s reflect buff is not modelled (no reflector for Hero after the cast) | M |
| incineroar | Ultimate | Cross Chop: rise, armour, dive, landing explosion, no helplessness | PARTIAL | the flight and the landing run (claims ult.gaogaen.uphit-gravity, -crosschop-land); the start's DAMAGE_POWER 11.99 armour is in since PB-ARMOR-U (claims ult.armor.*, not recorded) | M |
| inkling | Ultimate | Smash attacks, jab finisher, forward throw and Roller weaker or empty without ink | PARTIAL | only `sub_ink_special_n` / `_lw` are bound; nothing in the engine charges ink for smash attacks or applies their no-ink variants (no claim, no scenario) | M |
| inkling | Ultimate | Roller in the air: once per airtime, no ink cost | PARTIAL | the lua runs, but sp_inkling_roller_air is skipped by the suite (trail place, hit stop) | M |
| inkling | Ultimate | Squid form: lowered hurtbox in dash, dodges and refill | PARTIAL | the squid article runs (claim ult.inkling.dash-squid, divergence ult.inkling.squid-form); hurtboxes come from the motion data, but no trace checks a dodged hit | M |
| isabelle | Ultimate | Balloon Trip: rise on press, cancel with attack (one balloon after), popped balloons leave her helpless | PARTIAL | the balloons attach, detach and fly (claims ult.shizue.swing, -balloon-places, -balloon-detach; sp_shizue_air); popping a balloon with a hit is not traced | M |
| joker | Ultimate | Gun Special (neutral with Arsene) | PARTIAL | sp_jack_arsene_gun equal to 571, the launch after it open (claim ult.jack.doyle-customize) | M |
| joker | Ultimate | Eigaon (side with Arsene) | PARTIAL | the fighter equal to the fire2 article; Arsene's own fire2 script open (specials_audit_joker_hero.md) | M |
| joker | Ultimate | Wings of Rebellion (up with Arsene) | PARTIAL | the fighter equals the game (claim ult.jack.doyle-hi2); the wing article is not modelled | M |
| kazuya | Ultimate | Wavedash (chained Crouch Dashes) | PARTIAL | the shape is recorded (sp_demon_cmdw_wd); the game's stick lag after tick 392 differs | M |
| kazuya | Ultimate | Jab into Flash Punch or the 10-hit combo | PARTIAL | the jab, Flash Punch and the combo's start run on the interpreter (claim ult.demon.flash-punch; sp_demon_jab, sp_demon_jabs verified); the full 10-hit string is unrecorded | M |
| king_k_rool | Ultimate | Gut Check reflecting projectiles | PARTIAL | no scenario sends a projectile into it | M |
| king_k_rool | Ultimate | Crown caught only when K. Rool can take it | PARTIAL | the article always vanishes two frames into the return and is caught only when he stands in WAIT (`ult_ft_krool_art.inc`) | M |
| little_mac | Smash 4 | Slip Counter | PARTIAL | counter table in `sm4sh_msc_sys_s4l.c` with Mac's own damage (claim sm4sh.s4m.counter-own-damage); its timing a tick early (divergence sm4sh.littlemac.counter-timing) | M |
| little_mac | Smash 4 | Rising Uppercut | PARTIAL | ground takeoff equal (claim sm4sh.s4m.rising-uppercut-takeoff); the air root motion differs (divergence sm4sh.littlemac.hi-air-root) | M |
| mega_man | Ultimate | Metal Blade as an item anyone can pick up and throw | IMPLEMENTED | PB-U-ITEMS: a blade thrown down sticks in the floor (ult.rockman.blade-stick) and anyone can pick it up with A (ult.item.pickup-status) and throw it as an item (ult.rockman.blade-item-throw); sp_item_rockman_blade_reach, _pickup. The air catch of a blade in flight is open (ult.item.pickup-open) | M |
| mega_man | Smash 4 | Forward smash Charge Shot | PARTIAL | kSimpleWeapons "chargeshot": an approximate straight projectile | M |
| mii_gunner | Ultimate | Charge Blast keeps a stored charge | PARTIAL | would live in the interpreted lua's instance work, which persists; untraced (no Mii recording) | M |
| mii_swordfighter | Smash 4 | Gale Strike, Shuriken of Light (first set's projectiles) | PARTIAL | straight "simple weapons" (sm4sh_match.c kSimpleWeapons tornadoshot, lightshuriken): guessed speed and life, no curve or slow-down | M |
| mii_swordfighter | Ultimate | Up special from the floor | PARTIAL | the interpreted status left him floating on the floor line (claim ult.mii.swordfighter-hi-ground-fall, unverified) | M |
| min_min | Ultimate | Angling the arms (tilts, forward smash; back air by the smash input) | PARTIAL | the stick reaches the lua; the fitted reach tables cover only the recorded straight shots | M |
| min_min | Ultimate | Charged ARMS by the smash input (flaming Ram Ram, electric Megawatt, stronger laser) | PARTIAL | the held neutral special's short punch is modelled (claim ult.tantan.short-punch); the left fist in the smash hold is not fitted (sp_tantan_smash windowed to 341) | M |
| min_min | Ultimate | Arms have no hurtbox; they bounce off shields, walls and floors | PARTIAL | no hurtbox on the arm articles (as in the game); the BOUND status is only answered to the lua (`ult_ft_tantan_art.inc`), nothing sends a fist into it on a shield or a wall | M |
| min_min | Ultimate | Grab with the arms (an extended grab, not a tether) | PARTIAL | claims ult.tantan.catch-*; the grab's arms are not articles yet (data/fighters.toml note, divergence ult.tantan.arm-articles) | M |
| mythra | Ultimate | Swap in the air | PARTIAL | gravity speed reset at the status start (divergence ult.elight.air-start) | M |
| mythra | Ultimate | Chroma Dust (held / mashed: five spread shots) | PARTIAL | runs on the interpreter but no recording covers the held variant | M |
| pac_man | Ultimate | Trampoline used by other fighters; hurtbox that foes can damage (Ultimate) | PARTIAL | the bounce test takes any fighter falling helpless onto it, but a non-helpless opponent's forced jump and the trampoline's hurtbox are not modelled | M |
| palutena | Ultimate | Reflect Barrier as part of the down special (reflects projectiles at x1.4) | PARTIAL | the body reflector's size is modelled (claim ult.hit.reflector-body); no scenario reflects a projectile | M |
| piranha_plant | Ultimate | Ptooie: the plant's rise while the ball is blown, and the slower launch after a short hold | PARTIAL | `get_special_n_spikeball_speed_mul` answers 1 (divergence ult.packun.spikeball-rise); the short-hold launch factor is the ball's C++ (divergence ult.packun.spikeball-shoot-speed) | M |
| piranha_plant | Ultimate | Ptooie damage: one ball box (14 %), different damage held / blown early / blown late | PARTIAL | the held box is the claimed table row (ult.packun.ball-model); the wiki's early/late blown values were not compared against our shot statuses | M |
| pyra | Ultimate | Swap in the air keeps the fall | PARTIAL | the swap status restarts from a reset gravity speed (divergence ult.elight.air-start) | M |
| ridley | Ultimate | Plasma Breath misfire: a hit to the mouth during the charge hurts Ridley and puts him in recoil | PARTIAL | the charge status runs on the interpreter, but no scenario hits Ridley during the charge and the mouth check is not found in our code | M |
| ridley | Ultimate | Space Pirate Rush: drag along a wall and the wall throw | PARTIAL | the drag statuses (488..493) run from the lua, but no scenario has a wall | M |
| ridley | Ultimate | Space Pirate Rush: drag jump / aerial version | PARTIAL | claim ult.ridley.drag-jump-throw unverified; the air catch whiffs differently (claim ult.ridley.air-rush-grabbable, open) | M |
| ridley | Ultimate | Skewer in the air: weak push, shaft hit | PARTIAL | sp_ridley_airdwn to 407: the attacker's hit stop differs (claim ult.ridley.skewer-catch) | M |
| rosalina | Smash 4 | Luma Shot charge held without limit | PARTIAL | our charge stops at 60 frames (kFullCharge, ours); the wiki gives 80 frames to full and an indefinite hold | M |
| rosalina | Smash 4 | Luma cannot be grabbed | PARTIAL | ours lets Luma be grabbed and thrown (divergence sm4sh.tico.capture, which records the game as allowing it); the wiki says it cannot be grabbed: conflict, no trace | M |
| rosalina | Smash 4 | Star Bits | PARTIAL | approximate side special; Luma plays special_s with its own script | M |
| ryu | Ultimate | Auto-turn out of walk / crouch / dash-back loops, and after a perfect shield (4.0.0) | PARTIAL | Wait only; the walk / crouch variants and the perfect-shield turn are not modelled (ult.ryu.turn-auto notes) | M |
| ryu | Ultimate | Focus Attack dash cancel (double tap) | PARTIAL | the statuses run on the interpreter, but no recording covers the step | M |
| sephiroth | Ultimate | Shadow Flare: orbs per charge, up to 5 on one target, the timer extended by re-hits, reflect / absorb of an orb | PARTIAL | a second dummy and the POWER growth on a second hit are not modelled (claim ult.edge.flaredummy notes) | M |
| sephiroth | Ultimate | Octaslash (held up special) | PARTIAL | the game's statuses run on the interpreter, but no held recording exists and the direction above is fixed | M |
| shulk | Smash 4 | Air Slash follow-up on a second press | PARTIAL | approximate MSC; not traced | M |
| shulk | Ultimate | Vision window shrinks with repeated use, recovers over time | PARTIAL | the shield time is the lua's instance float, which the interpreter keeps; never recorded with repeated use | M |
| shulk | Ultimate | Air Slash and its follow-up | PARTIAL | sp_shulk_air windowed to 556 (the rise's first step), out of a dash the take-off is a record late (divergence ult.shulk.vault-open) | M |
| sora | Ultimate | Air stall on the first air cast of each spell (3 per airtime) | PARTIAL | `ult_lua.c` `trail_air_hop` hops for Fire only (status 484), once per airtime (claim ult.trail.air-hop); Thunder's and Blizzard's air casts follow their own code (sp_trail_airmagic), the 3-stall limit is untested | M |
| sora | Ultimate | Sonic Blade lock-on (special held: aims at the nearest foe) | PARTIAL | the target search diverges from tick 384 of sp_trail_side_c; Sonic Blade in the air next to a fighter is unrecorded | M |
| sora | Ultimate | Counterattack (counter, reflection sent behind him, turns on a hit from behind) | PARTIAL | the game's status code runs on the interpreter, but nothing is recorded (an idle dummy can't trigger it); reflection direction unverified | M |
| steve | Ultimate | Mining picks the material from the ground's class (dirt / sand / ice / wool, wood, stone, iron tables) | PARTIAL | `ult_ft_pickel.c` `dig_table` always answers the stage-common table: right for the Battlefield / Final Destination forms (claim ult.pickel.mining.common-stages), the class tables (ult.pickel.mining.ground-class) are never used | M |
| steve | Ultimate | Mining time by tool and tier; the tool a stage-common dig uses | PARTIAL | `dig_frames` applies the tool multiplier; the common table always times and wears the pickaxe (divergence ult.pickel.mining-tool) | M |
| steve | Ultimate | Crafting table (drops in at 240 frames, 30 HP, re-made with shield + B) | PARTIAL | `recreate_table`, `ult_pickel_obj.c`; the table is a 10 x 10 target, per-stage entry points and its real search area aren't read (divergence ult.pickel.table-approx) | M |
| steve | Ultimate | Block lifetime (decay per frame, faster when stood on and near the build limit) | PARTIAL | `ult_pickel_obj.c` block step: decay and stand multiplier from params; the camera-range multiplier is one fitted constant (claim ult.pickel.block-camera); no head-bonk damage, no hitlag on a block hit, Steve can't mine his own blocks (divergence ult.pickel.block-approx) | M |
| steve | Ultimate | TNT (50 points, redstone trail, pressure plate, blast) | PARTIAL | `lw_bomb_main`, `place_plate`; blast geometry fitted from recordings, no owner credit on the blast (divergence ult.pickel.tnt-approx); the wiki's 20%-damage detonation not checked | M |
| steve | Ultimate | Anvil: down air (1 iron, 120-frame interval) | PARTIAL | `dair_forge`; simplified landing and collision (divergence ult.pickel.forge-approx) | M |
| steve | Ultimate | Anvil: down throw | PARTIAL | the iron is spent and an anvil is shown, but it has no hitbox: the damage is the throw's (divergence ult.pickel.throw-anvil) | M |
| terry | Ultimate | Rising Tackle charged by holding down 24 frames first | PARTIAL | the specials run on the interpreter, but the charge is unrecorded and the counter it reads was not traced | M |
| villager | Ultimate | Balloon Trip: helium refill and the one-balloon case at low helium | PARTIAL | the balloon count picks the gravity and limit (`ult_kinetic.c` Balloon Trip type), but no refill rule was found in our code and no scenario covers a quick reuse | M |
| villager | Ultimate | Down air turnip count (random 1-3) | PARTIAL | the draw is from the fighter random stream; the sim's draw call sites are not matched (divergence ult.murabito.dair-turnip-draw) | M |
| villager | Smash 4 | Down air turnip count | PARTIAL | the ACMD runs; whether its random draw matches the game is unchecked (no claim) | M |
| wii_fit_trainer | Ultimate | Sun Salutation full-charge heal (2%) | PARTIAL | not traced; whether the native heal is applied was not found | M |
| wii_fit_trainer | Smash 4 | Super Hoop | PARTIAL | approximate up special | M |
| banjo_and_kazooie | Ultimate | Grenade Egg: one at a time (a second press makes Kazooie shake her head) | IMPLEMENTED | the lua asks ArticleModule::is_generatable, which answers from the live articles (`ult_lua_nat.c` n_art_is_generatable); no recording presses twice | M |
| chrom | Ultimate | Double-Edge Dance: equal blade damage, no flame finisher | IMPLEMENTED | sp_chrom_dance_up / _dance_dn; the hurtbox index of the down variant is windowed | M |
| chrom | Ultimate | Counter: 1.35x, its own knockback (45 / 100) | IMPLEMENTED | sp_chrom_counter, _counter_early, _ctr_jab whole | M |
| cloud | Ultimate | Any Limit special empties the gauge, hit or miss | IMPLEMENTED | the lua; sp_cloud_limit (each Limit special used in turn) | M |
| corrin | Ultimate | Counter Surge slows the attacker (x9 for 22 frames) | IMPLEMENTED | ult_brave.c slow scheme (claim ult.kamui.counter-slow, fitted) | M |
| corrin | Ultimate | Draconic Ascent (angle, intangibility, multi-hit) | IMPLEMENTED | claim ult.kamui.lance-hop; sp_kamui_uphit (multi-hit pick windowed: ult.hit.sweep-weak-pair), sp_kamui_upair windowed | M |
| corrin | Smash 4 | Limb articles (dragon hand, spear hand, water dragon) | IMPLEMENTED | claims sm4sh.kamui.limb-articles, .limb-joints, .limb-stop | M |
| daisy | Ultimate | Toad counter (guard shield) | IMPLEMENTED | `ult_game.c` shield! with ult_toad_counter; claim ult.peach.toad-counter | M |
| daisy | Ultimate | Parasol ledge grab and glide | IMPLEMENTED | Peach's up special lua under Daisy's motions; sp_daisy_air | M |
| dark_pit | Ultimate | Electroshock Arm | IMPLEMENTED | sp_pitb_hit, sp_pitb_armair equal | M |
| dark_pit | Ultimate | Guardian Orbitars reflect | IMPLEMENTED | reflector multipliers from the params (ult_hit.c), nodes ult.pitb.orbitar-nodes; sp_pitb_reflect, sp_pitb_orbit | M |
| dark_pit | Ultimate | Power of Flight | IMPLEMENTED | sp_pitb_fly | M |
| dark_samus | Ultimate | Electric attributes on her Phazon moves: 1.5x hitlag | IMPLEMENTED | `ult_damage.c` attr_stop_mul (`hitstop_elec_mul`); `ult_hit.c` element table | M |
| dark_samus | Ultimate | Rolls without the Morph Ball, shorter end lag, larger hurtbox | IMPLEMENTED | common ESCAPE statuses on the interpreter with her own motion data; no Dark Samus dodge trace | M |
| dark_samus | Ultimate | Screw Attack: no air shockwave, hovering landing | IMPLEMENTED | claim ult.samusd.screw-first-step; sp_samusd_uphit | M |
| dark_samus | Ultimate | Grab (Z-air tether) | IMPLEMENTED | `ult_ft_grapple.c` air lasso; sp_samusd_m_grab_* | M |
| duck_hunt | Ultimate | Clay Shooting flight | IMPLEMENTED | ult_ft_duckhunt_art.inc; sp_duckhunt_clayhit whole. The smash-throw test is a guess (stick past 0.5, see the code) | M |
| duck_hunt | Ultimate | Wild Gunman | IMPLEMENTED | ult_ft_duckhunt_art_gunman.inc; claims ult.duckhunt.gunman-*; sp_duckhunt_gunman2, _gunkinds_a / _b whole. In play the kind is drawn from our match RNG, since the game's draw cannot be reproduced | M |
| duck_hunt | Ultimate | Duck Jump | IMPLEMENTED | sp_duckhunt_uphit whole | M |
| greninja | Ultimate | Substitute: counter, the kick's direction from the stick (eight ways) | IMPLEMENTED | interpreter; sp_gekkouga_counter equal whole (one direction recorded; the other seven not traced) | M |
| hero | Ultimate | MP regeneration: 1 point every 60 frames, held while the menu or a cast runs | IMPLEMENTED | `ult_brave.c` ult_brave_frame recovery clock; claim ult.brave.sp-clock | M |
| hero | Ultimate | Oomph: x1.6 damage, x1.1 knockback dealt, x1.2 damage taken for 12 s | IMPLEMENTED | `ult_brave.c` attack-up clock and multipliers; claims ult.brave.attack-up, ult.brave.attack-up-taken, ult.brave.attack-up-weapons; sp_brave_buffhit, sp_brave_buffwpn | M |
| hero | Ultimate | Acceleratle (speed up 10 s) | IMPLEMENTED | claims ult.brave.speedup-params, ult.brave.speedup-blown; sp_brave_speed | M |
| hero | Ultimate | Kaclang: metal, immune to damage and knockback, cannot act | IMPLEMENTED | Steel status; claims ult.brave.steel-invincible, ult.brave.steel-jostle; sp_brave_steel, sp_brave_cmd9 | M |
| hero | Ultimate | Snooze: sleep projectile, shorter sleep in the air | IMPLEMENTED | WEAPON_KIND_BRAVE_SLEEP and the victim's DAMAGE_SLEEP; claims ult.brave.sleep, -sleep-victim, -sleep-wake, -sleep-reach; sp_brave_snz, sp_brave_airsnz | M |
| hero | Ultimate | Hocus Pocus: the weighted random effect | IMPLEMENTED | `ult_brave.c` various_draw over lot_prob (claim ult.brave.various-draw, unverified) and the kinds (claims ult.brave.various-*); sp_brave_vk_*. The stage kinds that drop Spycloak are not told apart; the flower item is open | M |
| hero | Ultimate | Kamikazee, Magic Burst, Zoom, Heal, Whack / Thwack, slashes, Sizz / Sizzle, Bang / Kaboom | IMPLEMENTED | the commands' statuses and weapons on the interpreter; claims ult.brave.crash-*, -fullburst*, -zoom-*, -menu-cmd; sp_brave_cmd5 .. 9, sp_brave_crash, sp_brave_fullburst | M |
| inkling | Ultimate | Weak bullets on a low tank (last 24 shots) | IMPLEMENTED | claim ult.inkling.ink-low | M |
| inkling | Ultimate | Ink fading off the victim | IMPLEMENTED | none, which matches the trace: claim ult.inkling.ink-no-wear shows no wear over 900 ticks. The wiki describes a 5–20 s fade, so the probe setup is worth re-checking before anyone adds one | M |
| inkling | Ultimate | Super Jump | IMPLEMENTED | sp_inkling_ground (Inkling's own side equal to 852) | M |
| joker | Ultimate | Summon / dismissal intangibility | IMPLEMENTED | `ult_ft_jack.c` (summon_dispatch_xlu_frame), claim ult.jack.summon-status | M |
| joker | Ultimate | Tetrakarn / Makarakarn (down with Arsene): counter x1.6 (min 12), reflect x1.6 | IMPLEMENTED | `ult_ft_jack.c` ult_jack_guard / ult_jack_reflecting, `ult_hit.c`, `ult_ft_fox.c`; claims ult.jack.guard-counter, -guard-reflect, -guard-end | M |
| joker | Ultimate | Rebel's Guard (no Arsene): held guard, reduced damage, no reaction, the swipe | IMPLEMENTED | interpreter; sp_jack_guard, sp_jack_ground whole. The air start's first gravity step is open (claim ult.jack.guard-air-start) | M |
| kazuya | Ultimate | Command normals: 6N6AB Flash Tornado, 323 + grab Gates of Hell, 4N4 back dash | IMPLEMENTED | claims ult.demon.command-shapes, -walk-back-dash, -catch-command-adjust; sp_demon_cmdw_6n6ab, _323z, sp_demon_w37_4n4 | M |
| ken | Ultimate | Command Hadoken x1.25 (Ryu's x1.2) | IMPLEMENTED | param_hadoken command_power_mul read from Ken's own table (claims ult.ryu.command-input, ult.ken.hadoken) | M |
| ken | Ultimate | Nata Otoshi Geri (632 + A) | IMPLEMENTED | ATTACK_COMMAND1 482 from the CAT4 flag 0x40 (claim ult.ryu.command-attack); sp_ken_w47a_c632 | M |
| ken | Ultimate | Oosoto Mawashi Geri (41236 + A) | IMPLEMENTED | ATTACK_COMMAND2 483 (claim ult.ryu.command-attack); sp_ken_w47a_c41236; with B the 236 inside it gives the command Hadoken (sp_ken_w47a_b41236) | M |
| ken | Ultimate | Inazuma Kick out of Nata Otoshi / Oosoto Mawashi by holding A | IMPLEMENTED | attack_command3 (claim ult.ryu.command3-start); sp_ken_w47a_c632h, _c41236h | M |
| ken | Ultimate | Inazuma Kick as the held far jab | IMPLEMENTED | strong jab with the near flag off (claims ult.ryu.weak-branch, ult.ryu.near-opponent); sp_ken_w46_jabhold | M |
| ken | Ultimate | Command Shoryuken: arm intangibility 1-14, two thirds the landing lag | IMPLEMENTED | the lua's command status SPECIAL_HI_COMMAND 500 (claim ult.ryu.air-hi-command); sp_ken_cmd | M |
| ken | Ultimate | Tatsumaki multi-hit, SDI x0.5 (3.1.0) | IMPLEMENTED | Ken's own scripts; sp_ken_hit, sp_ken_tatsuair (SDI is not simulated for anyone) | M |
| king_k_rool | Ultimate | Propellerpack flight, steering, fast-fall to helpless | IMPLEMENTED | sp_krool_hi_hit, _s_up whole; the backpack article itself is not made, so the fighter's boxes carry the hit (claim ult.krool.backpack open) | M |
| little_mac | Ultimate | KO Uppercut unblockable; air version weaker (blockable in Ultimate) | IMPLEMENTED | from the game scripts (ground and air KO Punch, specials_audit_macnessganonwario_w42g.md) | M |
| little_mac | Ultimate | Slip Counter: window, slide, the attacker slowed (Ultimate), counter damage | IMPLEMENTED | `ult_brave.c` / `ult_damage.c` Slip slow (claim ult.littlemac.slip-slow); sp_littlemac_counter whole; the slowed tilt's motion energy open (divergence ult.littlemac.slip-slow-script) | M |
| little_mac | Ultimate | Rising Uppercut: start intangibility, about half height in the air | IMPLEMENTED | claims ult.littlemac.uppercut-start / -turn / -fall; the fall after a KO open (divergence ult.littlemac.uppercut-fall-death) | M |
| lucina | Smash 4 | Counter (about 1.2x) | IMPLEMENTED | sm4sh_msc_sys_s4l.c counter rules for Marth / Lucina / Roy; sp_lucina_lw_* | M |
| lucina | Ultimate | Counter | IMPLEMENTED | claim ult.counter.hit; sp_lucina_counter, _counter_early, _ctr_ftilt | M |
| mega_man | Ultimate | Leaf Shield restrictions (no shield / grab / ledge while held) | IMPLEMENTED | from the lua statuses and the leaf-shield flag (claim ult.rockman.leafshield-fly); not traced separately | M |
| palutena | Ultimate | Counter (x1.3 on melee) | IMPLEMENTED | claims ult.palutena.counter-hit, counter-air-fall; sp_palutena_counter, _ctrsmash; the grab case differs (divergence ult.palutena.w42f-counter-grab) | M |
| piranha_plant | Ultimate | Head / stem intangible on up tilt, forward smash, up smash, up air; jaws on forward tilt | IMPLEMENTED | ACMD `HIT_NODE` handled as ULT_SOP_HURTBOX (`ult_acmd.c`); sp_packun_m_* scenarios (moveset diffs in divergences ult.w43f.packun-*) | M |
| pyra | Ultimate | Swap keeps a dash / slide's speed | IMPLEMENTED | claim ult.elight.swap-slide; sp_eflame_w42a_swapdash | M |
| pyra | Ultimate | Flame Nova charge (more hits, power by charge) | IMPLEMENTED | claim ult.elight.charge-power (shared path); sp_eflame_hold verified; a charged hit on a fighter is unrecorded | M |
| ridley | Ultimate | Plasma Breath fireball spread (random launch angle) | IMPLEMENTED | claim ult.ridley.breath-angle (our gameplay RNG stream) | M |
| ridley | Ultimate | Down air stall-then-fall, meteor | IMPLEMENTED | claim ult.ridley.dair-gravity | M |
| ridley | Ultimate | Extra jumps (three midair jumps) | IMPLEMENTED | jump count from the fighter's params (common JUMP_AERIAL on the interpreter) | M |
| rosalina | both | Luma out with Rosalina's KO, back on her platform | IMPLEMENTED | `ult_tico.c`, `sm4sh_tico.c` (CO_OUT_LEADER) | M |
| rosalina | Ultimate | Star Bits (three stars from Luma; projectiles in Ultimate, not in Smash 4) | IMPLEMENTED | claim ult.rosetta.starbits; random offsets replayed only by the oracle (divergence ult.rosetta.starbits-random) | M |
| ryu | Ultimate | Near / far jab and forward tilt | IMPLEMENTED | NEAR_OPPONENT flag in ult_ft_ryu.c (claim ult.ryu.near-opponent, fitted from 12 gaps) | M |
| ryu | Ultimate | Shakunetsu Hadoken (41236) | IMPLEMENTED | SPECIAL_N2_COMMAND 492 (claims ult.ryu.shakunetsu, .shakunetsu-strength, fitted); a victim pose draw is divergence ult.ryu.shakunetsu-motion-draw | M |
| ryu | Smash 4 | Focus Attack dash cancel | IMPLEMENTED | his MSC; sp_ryu_lw_dashcancel (the trace shows the step status after the release) | M |
| sephiroth | Ultimate | Down smash pierces the floor (bigger, stronger) | IMPLEMENTED | `ult_game.c` attack_lw4_ray_check (claim ult.edge.lw4-floor) | M |
| simon | Ultimate | Whip aerials angled up or down | IMPLEMENTED | game scripts on the interpreter; sp_simon_m_air_nf / _b / _d whole | M |
| simon | Ultimate | Down tilt slide with the follow-up kick on a second press | IMPLEMENTED | sp_simon_m_tilt_ud (claim ult.input.attack-flag-consumed) | M |
| simon | Ultimate | Uppercut multi-hit | IMPLEMENTED | claim ult.simon.up-air-start; sp_simon_uphit, _airhit_u | M |
| simon | Ultimate | Grab and down-throw catch stop | IMPLEMENTED | claims ult.simon.capture-hi, -catch-stop | M |
| terry | Ultimate | Mirrored super inputs turn him to the opponent first | IMPLEMENTED | the R flags (claim ult.dolly.super-command; _buster_r, _geyser_r) | M |
| terry | Ultimate | Power Wave ground / air | IMPLEMENTED | claim ult.dolly.wave-flight; sp_dolly_art, sp_dolly_wave_near | M |
| villager | Ultimate | Lloid Rocket: ride (hold B), bounce without helpless on a hit | IMPLEMENTED | claim ult.murabito.rocket-ride; the air take-off 0.027 off (divergence ult.murabito.ride-air-takeoff) | M |
| villager | both | Lloid Rocket stops Villager's momentum on firing | IMPLEMENTED (Ult) / PARTIAL (S4) | the status scripts' energies run on the interpreter in Ultimate; in Smash 4 the body's energies equal the trace up to the rocket | M |
| wii_fit_trainer | Ultimate | Header ball hit by other fighters' attacks | IMPLEMENTED | item hurt sphere and re-hit window (claim at claims.toml:7255) | M |
| wii_fit_trainer | Ultimate | Super Hoop: mash to rise, side hitboxes | IMPLEMENTED | interpreter; sp_wiifit_hoop_hit whole | M |
| banjo_and_kazooie | Ultimate | Wonderwing grabbed: the grabber takes 0.25x damage | MISSING | no such rule found in our code | L |
| banjo_and_kazooie | Ultimate | Grenade Egg as an item others can pick up, throw or pocket | MISSING | the egg is an article; item pickup by other fighters is not modelled | L |
| bowser_jr | both | One Mechakoopa at a time | MISSING | follows from the rows above | L |
| byleth | Ultimate | Sword of the Creator on a wall (up to three wall jumps) | MISSING | `ult_lua_nat.c` n_g_is_attachable always answers 0; no recorded stage has such a wall | L |
| daisy | Ultimate | Rare pulls: Mr. Saturn, Bob-omb (Beam Sword) | MISSING | the pull draws only the eight faces; items are not simulated in Ultimate | L |
| dark_pit | Smash 4 | Arm reflects projectiles | MISSING | the Smash 4 reflectors are Mario's and Dr. Mario's Cape and Fox's only (sm4sh_msc_sys_s4n.c, sm4sh_match.c kMscFighters) | L |
| dark_pit | Smash 4 | Orbitars' durability | MISSING | no guard state | L |
| greninja | both | Wall cling | MISSING | `GroundModule::is_attachable` answers no (`ult_lua_nat.c`); nothing in Smash 4 | L |
| incineroar | Ultimate | Revenge glow and Special Zoom on a buffed hit | MISSING | the buff is missing (the belt fire mesh only is listed in `ult_model.c`) | L |
| inkling | Ultimate | Extra freeze frames on inked victims | MISSING | no ink term in the hitlag formula | L |
| isabelle | Ultimate | Pocketing items (into her hand) | MISSING | no item pickup | L |
| joker | Ultimate | Rebellion Gauge: team fills (0.2x a teammate's damage, 4 per ally KO) | MISSING | as above | L |
| joker | Ultimate | Grappling Hook hooking a wall (hang on the wall) | MISSING | `ult_lua_nat.c` n_g_is_attachable always answers 0 (no recorded stage has such a wall); the rope is not modelled | L |
| king_k_rool | Ultimate | Crownerang throw armour | IMPLEMENTED | PB-ARMOR-U: the generic armour reads the status code's `set_no_reaction_mode_status` behind FIGHTER_KROOL_STATUS_SPECIAL_S_FLAG_ENABLE_SUPER_ARMOR (claims ult.armor.*); not recorded | L |
| mega_man | both | Crash Bomber transfer between fighters | MISSING | no transfer rule found in either engine | L |
| mega_man | both | Three-pellet on-screen limit | MISSING | no count limit found | L |
| pac_man | Ultimate | Super armour after eating the pellet | IMPLEMENTED | PB-ARMOR-U: the generic armour reads his status code's `set_no_reaction_mode_status` (claims ult.armor.*); not recorded | L |
| piranha_plant | Ultimate | Footstooled while crouching: an automatic upward bite | MISSING | nothing in `ult_tread.c` or elsewhere reacts to a tread on a squatting plant | L |
| richter | Ultimate | Holy Water flames are aura instead of fire: no bomb detonation, they hurt Red Pikmin, Hotheads grow slower | MISSING | Simon's fire detonation is not modelled either, so the two act the same here; Pikmin elements and Hotheads are not in our sim | L |
| ridley | Ultimate | Skewer on grab-immune targets | MISSING | no grab-immunity rule found for the stab | L |
| robin | Ultimate | Discarded tome / sword as throwable items | MISSING | FighterSpecializer_Reflet::change_grimoire is a no-op (ult_lua_nat.c); no item is made | L |
| robin | Ultimate | Rapid jab (Elwind) | MISSING | the sim stays in Wait where the game starts ATTACK_100 (ult.w53d.robin-jab-100) | L |
| rosalina | Ultimate | Luma takes reduced knockback; 1.5x damage while launched by Luma Shot | MISSING | no damage scaling or hit-stop multiplier for Luma (divergence ult.tico.approx) | L |
| ryu | Smash 4 | Stock Aura (the rank term, clamp 0.6 .. 1.8, humans only) | MISSING | no code | L |
| shulk | Ultimate | Shield art's duration shrinks when hit | MISSING | ult_shulk_tick only counts time | L |
| simon | Ultimate | Holy Water caught mid-flight or picked up and used by an opponent | MISSING | Ultimate has no item pickup (`ult_lua_nat.c` n_item_pickup returns nothing) | L |
| simon | Ultimate | Flames set off Link's, Young Link's and Toon Link's bombs | MISSING | no fire-attribute detonation of explosives in our item code | L |
| simon | Ultimate | Cross / Axe caught by an opponent as items | MISSING | no item pickup (as above) | L |
| steve | Ultimate | Kirby's copy: its own material pool and smaller cap | MISSING | `pk_add_material` notes the copy's cap is not simulated | L |
| villager | Smash 4 | Stored object discarded after ~30 s; teammate projectiles weaker on release | MISSING | nothing can be stored yet | L |
| villager | both | Wood chip / fruit drop from a felled tree | MISSING | no drop item found | L |
| bayonetta | Ultimate | Bullet Climax auto release after 80 frames held | PARTIAL | the lua; SPECIAL_N_END's cancel frame is an open question (claim ult.bayonetta.n-end-cancel) | L |
| byleth | Ultimate | Failnaught full charge as an energy projectile (absorbable, reflectable) and the air push-back | PARTIAL | the arrow article flies and hits; absorb / reflect of it were not recorded | L |
| byleth | Ultimate | Up special cancels all knockback when used in the air | PARTIAL | the status's lua runs; not compared out of hitstun | L |
| cloud | Ultimate | Limit Charge cancels (jump, dodge, shield, 7 frames of lag) and losing the gain when hit | PARTIAL | on the interpreter, unrecorded | L |
| cloud | Ultimate | Gauge kept across a KO | PARTIAL | unrecorded (the fetched page does not say) | L |
| corrin | Ultimate | Dragon Lunge auto release after ~2 s, jump-off lag 30 (8.0.0) | PARTIAL | the hang times out in the wall scenarios; the jump-off lag is the lua's, recorded for the wall only | L |
| corrin | Ultimate | Forward smash charging hitbox | PARTIAL | not in this audit's recordings; the shield-stun x1.6 that applies to every box is an engine quirk we would record, not reproduce | L |
| dark_pit | Ultimate | Orbitars' durability (break after enough damage) and shrink while held | PARTIAL | the nodes draw in as the game's (ult.pitb.orbitar-nodes); the break was never recorded; sp_pitb_orbitfox differs in the set weight (as Pit's) | L |
| dark_samus | Ultimate | Taller, higher shield; arm briefly intangible at shield on/off | PARTIAL | the shield size comes from her params; the arm intangibility at GUARD_ON / OFF is not traced | L |
| duck_hunt | Ultimate | Other fighters hit the can | PARTIAL | the Gunman's shot on the can is fitted (ult.duckhunt.gunman-can); a fighter's attack on it is not recorded | L |
| duck_hunt | Ultimate | Duck Jump cancel into an attack or air dodge | PARTIAL | the lua runs it; no recording | L |
| inkling | Ultimate | Full tank restored on KO | PARTIAL | the ink lives in instance work float 82; a reset on rebirth was not found or traced | L |
| isabelle | Ultimate | Fishing Rod hooking items; tether recovery on a ledge | PARTIAL | no item pickup in Ultimate; the ledge cast is listed whole in data/fighters.toml | L |
| joker | Ultimate | Arsene's drain paused in stuns, sleep, barrels, cutscene Final Smashes | PARTIAL | the life stands still in the fighter's hit stop during a special's stance only; the other pauses are not modelled | L |
| joker | Ultimate | Gun as an indirect attack (passes Link's / Hero's shield, not reflectable) | PARTIAL | the shots are the fighter's boxes, which no reflector turns; the shield-item interaction was not checked | L |
| ken | Ultimate | 632 + A typed slowly out of a run | PARTIAL | the game reads a dash attack, the sim the command (divergence ult.ryu.command-run; sp_ken_w47a_speed632 skipped) | L |
| ken | Ultimate | Held second / third jab | PARTIAL | sp_ken_w47a_jab2h windowed, _jab3h a skipped specification (ult.ken.jab-hold-restart) | L |
| lucina | Ultimate | Counter against a projectile | PARTIAL | no recording (specials_audit_swordsmen.md, "not covered") | L |
| mii_brawler | Ultimate | Suplex grab (side special 3) | PARTIAL | listed among the special catches (ult_match.c, the catch table), but unreachable while the set cannot be chosen; untraced | L |
| min_min | Ultimate | Up smash reflector and leg intangibility | PARTIAL | the intangible nodes come from ACMD HIT_NODE; the reflector was not compared | L |
| mythra | Ultimate | Reflecting or absorbing Explosive Shot | PARTIAL | unrecorded (specials_audit_pyra_mythra_w42a.md) | L |
| pyra | Ultimate | No swap while Blazing End's sword is away | PARTIAL | `ult_can_swap` doesn't look at the sword; whether the game's status code bars it is unrecorded | L |
| ridley | Ultimate | Mash-out from the drag | PARTIAL | `ult_lua_nat.c` n_c_start_clatter keeps the timer; mashing is read only for the catches that have a trace | L |
| sephiroth | Ultimate | Form under stamina, teams, handicap, the last 20% of a timed match, Sudden Death | PARTIAL | not modelled (divergence ult.edge.owa-rules); the sim has none of those rules yet | L |
| sephiroth | Ultimate | Scintilla barrier breaks past 25% absorbed; front-only coverage | PARTIAL | the break path is the game's code but unrecorded; the barrier capsule is tested as a sphere at its middle (claim ult.edge.scintilla-counter) | L |
| sephiroth | Ultimate | Forward air wall cling (up to 3 stabs) | PARTIAL | claim ult.edge.fair-wall (partial): the blade line is fitted, ledge corners / platform sides untested (divergence ult.edge.fair-wall-rays) | L |
| shulk | Ultimate | Activation pose intangible, cancels landing lag | PARTIAL | SPECIAL_N_ACTION runs intangible (divergence ult.shulk.monado-menu); the landing-lag cancel is not recorded | L |
| shulk | Ultimate | Vision's forward-held dash strike | PARTIAL | lua runs it; no recording | L |
| simon | Ultimate | Holy Water reflected / perfect-shielded back | PARTIAL | the item reads `reflect_shield_rot_speed`, but no scenario reflects it | L |
| sora | Ultimate | The spell order kept through a KO | PARTIAL | the instance int is never reset on purpose, but no recording checks it across a rebirth | L |
| terry | Ultimate | GO! in Stamina (30% HP or less) and the GO! gauge itself | PARTIAL | the gauge without 100% is not modelled (ult.dolly.super-command notes); Stamina is not a mode we run | L |
| terry | Ultimate | Buster Wolf skips a shielding / prone / just-released foe; armor on the supers' first frames | PARTIAL | on the lifted lua, unrecorded (_miss covers a whiff only) | L |
| terry | Ultimate | Power Dunk out of the jab | PARTIAL | unrecorded (part of the special-cancel row) | L |
| wii_fit_trainer | Ultimate | Deep Breathing heal not raised by the 1v1 multiplier | PARTIAL | the heal equals in a 1v1 trace (sp_wiifit_breath_hit) but the rule is not separated | L |
| bowser_jr | Smash 4 | Koopalings as costumes (own voice) | IMPLEMENTED | sm4sh_audio.c picks the voice bank by costume | L |
| daisy | Ultimate | Wider idle / run hurtbox | IMPLEMENTED | from her own motion data | L |
| dark_pit | Ultimate | Arm reflects projectiles | IMPLEMENTED | claim ult.pit.reflector-data; sp_pitb_reflect | L |
| dark_pit | Ultimate | attack_mul 0.85 applied after staleness | IMPLEMENTED | claim ult.pitb.attack-mul-order | L |
| duck_hunt | Ultimate | One Gunman at a time | IMPLEMENTED | ult_article.c:1039 | L |
| lucina | both | Size: smaller than Marth in Smash 4, the same in Ultimate | IMPLEMENTED | read from her own model and hurtbox data | L |
| mii_brawler | Ultimate | Body size has no effect (Ultimate) | IMPLEMENTED | nothing to model: one param set per class, which is what the sim reads | L |
| mii_gunner | Ultimate | Body size has no effect (Ultimate) | IMPLEMENTED | nothing to model: one param set per class, which is what the sim reads | L |
| mii_swordfighter | Ultimate | Body size has no effect (Ultimate) | IMPLEMENTED | nothing to model: one param set per class, which is what the sim reads | L |
| richter | Ultimate | Different idle stance, taunts, down-air effect, foot trail | IMPLEMENTED | presentation from his own model and effect files | L |
| robin | Ultimate | Third jab needs Arcfire points | IMPLEMENTED | claim ult.reflet.jab-tome | L |
| ryu | Ultimate | Per-move hitstun additions (light down tilt +1, Shakunetsu hits) | IMPLEMENTED | set_add_reaction_frame read for fighters' hitboxes (ult_damage.c, ult_hit_react_add; claim ult.hit.add-reaction); Ryu's own value is not isolated by a recording | L |
| ryu | both | One Hadoken on screen | IMPLEMENTED | Ultimate: the lua's article check; Smash 4: ArticleModule is_exist in sm4sh_msc_sys_s4r.c | L |
| ryu | Ultimate | Rage boosts Terry's supers | IMPLEMENTED | through the same multiplier (no special case needed) | L |
| banjo_and_kazooie | Ultimate | The Mighty Jinjonator (Final Smash) | N/A | Final Smash (PORTING §9.1) | L |
| bayonetta | both | Ladder combos | N/A | not a rule: they come from the aerials' knockback and the jump / Witch Twist resets | L |
| bayonetta | both | Infernal Climax | N/A | Final Smash | L |
| bowser_jr | both | Final Smash | N/A | out of scope (docs/PORTING.md §9.1) | L |
| byleth | Ultimate | Progenitor God Kick (Final Smash) | N/A | Final Smash (PORTING §9.1) | L |
| chrom | Ultimate | Awakening Aether | N/A | Final Smash | L |
| cloud | both | Omnislash | N/A | Final Smash | L |
| corrin | both | Torrential Roar | N/A | Final Smash | L |
| daisy | Ultimate | Daisy Blossom | N/A | Final Smash | L |
| dark_pit | both | Final Smash | N/A | out of scope (docs/PORTING.md §9.1) | L |
| dark_samus | Ultimate | Electric hits can't set off bombs; Pikmin element interactions | N/A | our sim has no fire-sets-off-bombs rule and no Pikmin elements | L |
| dark_samus | Ultimate | Phazon Laser | N/A | Final Smash | L |
| duck_hunt | both | Final Smash | N/A | out of scope (docs/PORTING.md §9.1) | L |
| hero | Ultimate | Gigaslash (Final Smash) | N/A | Final Smash (PORTING §9.1) | L |
| incineroar | Ultimate | Taunt / pose crowd cheers | N/A | presentation (crowd audio) | L |
| incineroar | Ultimate | Max Malicious Moonsault | N/A | Final Smash | L |
| inkling | Ultimate | Killer Wail | N/A | Final Smash (PORTING §9.1) | L |
| isabelle | Ultimate | Dream Town Hall | N/A | Final Smash | L |
| joker | Ultimate | All-Out Attack | N/A | Final Smash (PORTING §9.1) | L |
| ken | Ultimate | Shinryuken | N/A | not a Shoryuken variant: Ken's Final Smash (with Shippu Jinraikyaku at point blank) | L |
| king_k_rool | Ultimate | Blast-o-Matic | N/A | Final Smash | L |
| little_mac | both | Giga Mac / Final Smash | N/A | Final Smashes are out of scope (PORTING §9.1) | L |
| lucina | both | Final Smash | N/A | out of scope (docs/PORTING.md §9.1) | L |
| mii_brawler | both | Final Smash | N/A | out of scope (docs/PORTING.md §9.1) | L |
| mii_gunner | both | Final Smash | N/A | out of scope (docs/PORTING.md §9.1) | L |
| mii_swordfighter | both | Final Smash | N/A | out of scope (docs/PORTING.md §9.1) | L |
| min_min | Ultimate | ARMS Rush (Final Smash) | N/A | Final Smash (PORTING §9.1) | L |
| palutena | Smash 4 | Smash 4 custom specials | N/A | customs are off in normal play | L |
| piranha_plant | Ultimate | Petey Piranha (Final Smash) | N/A | Final Smash (PORTING §9.1) | L |
| richter | Ultimate | Slightly different barrel-cannon exit | N/A | stage hazard, not in our stages | L |
| richter | Ultimate | Grand Cross | N/A | Final Smash | L |
| ridley | Ultimate | Plasma Scream | N/A | Final Smash | L |
| robin | both | Final Smash | N/A | out of scope (docs/PORTING.md §9.1) | L |
| ryu | Smash 4 | "True combo" bonus | N/A | no such rule: the pages describe combos that work, not a damage or hitstun bonus | L |
| ryu | both | Shin Shoryuken / Shinku Hadoken | N/A | Final Smash | L |
| shulk | both | Final Smash | N/A | out of scope (docs/PORTING.md §9.1) | L |
| simon | Ultimate | Grand Cross | N/A | Final Smash | L |
| terry | Ultimate | Triple Wolf | N/A | Final Smash | L |
| villager | Ultimate | Pocket icon by the damage meter | N/A | HUD presentation, not sim | L |
| kazuya | Ultimate | Attack cancels | N/A | unlike Ryu, Ken and Terry he has none (wiki) | - |
| kazuya | Ultimate | Heat / health regained through a grab | N/A | not a mechanic of the game (nothing on the wiki); the 2026 brief's "Rage at 60%" is likewise not the game's figure: rage_damage is 100 | - |
| sora | Ultimate | Air dodge differences | N/A | the wiki lists none; his air dodge is the universal one | - |
